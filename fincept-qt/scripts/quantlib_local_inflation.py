"""Dated monthly CPI fixing, seasonal factors, and zero-coupon swap curves."""

from bisect import bisect_left
from calendar import monthrange
from dataclasses import dataclass
from datetime import date
import math
import sys

from quantlib_local_analytics import _finite, _series


_MIN_LOG_CPI = math.log(math.ulp(0.0))
_MAX_LOG_CPI = math.log(sys.float_info.max)


def _iso_date(value, name):
    try:
        parsed = date.fromisoformat(value)
    except (TypeError, ValueError) as error:
        raise ValueError(f"{name} must use valid YYYY-MM-DD dates.") from error
    if parsed.isoformat() != value:
        raise ValueError(f"{name} must use valid YYYY-MM-DD dates.")
    return parsed


def _month(point):
    return (point.year - 1) * 12 + point.month - 1


def _month_string(month):
    return f"{month // 12 + 1:04d}-{month % 12 + 1:02d}"


def _month_input(value, field):
    try:
        return _month(_iso_date(f"{value}-01", field))
    except ValueError as error:
        raise ValueError(f"{field} must use valid YYYY-MM months.") from error


def _array(params, field, size):
    values = params.get(field)
    if not isinstance(values, list) or len(values) != size:
        raise ValueError(f"{field} must contain exactly {size} entries.")
    return values


def _history(params):
    cpi = _series(params, "historical_cpi", 1, 1200)
    months = [_month_input(value, "historical_months")
              for value in _array(params, "historical_months", len(cpi))]
    if len(months) != len(set(months)):
        raise ValueError("historical_months must be distinct.")
    if min(cpi) <= 0:
        raise ValueError("historical_cpi levels must be positive.")
    return dict(zip(months, cpi))


def _seasonality(params):
    factors = _series(params, "seasonality_factors", 12, 12)
    if min(factors) <= 0:
        raise ValueError("seasonality_factors must be positive January-to-December CPI level factors.")
    return factors


@dataclass(frozen=True)
class _CpiConvention:
    lag: int
    linear: bool

    @classmethod
    def from_params(cls, params):
        lag = _finite(params.get("observation_lag_months"), "observation_lag_months")
        if lag < 0 or not lag.is_integer():
            raise ValueError("observation_lag_months must be a nonnegative integer.")
        interpolation = params.get("interpolation")
        if interpolation not in ("flat", "linear"):
            raise ValueError("interpolation must be flat or linear.")
        return cls(int(lag), interpolation == "linear")

    def weights(self, point):
        first = _month(point) - self.lag
        if first < 0:
            raise ValueError("The lagged CPI month is outside the supported date range.")
        if not self.linear or point.day == 1:
            return ((first, 1.0),)
        if first + 1 >= 9999 * 12:
            raise ValueError("The next lagged CPI month is outside the supported date range.")
        second_weight = (point.day - 1) / monthrange(point.year, point.month)[1]
        return ((first, 1 - second_weight), (first + 1, second_weight))


def _require_fixing(history, month):
    if month not in history:
        raise ValueError(f"Missing published CPI fixing for {_month_string(month)}.")
    return history[month]


def _fixing_rows(history, weights):
    return [{"reference_month": _month_string(month), "weight": weight,
             "monthly_cpi": _require_fixing(history, month), "source": "historical"} for month, weight in weights]


def cpi_lagged_fixing(params):
    convention = _CpiConvention.from_params(params)
    observation = _iso_date(params.get("observation_date"), "observation_date")
    rows = _fixing_rows(_history(params), convention.weights(observation))
    return {"reference_cpi": math.fsum(row["weight"] * row["monthly_cpi"] for row in rows), "fixings": rows}


def cpi_seasonality_adjustment(params):
    factors = _seasonality(params)
    base = _month_input(params.get("base_month"), "base_month")
    trend = _series(params, "trend_cpi", 1, 1200)
    if min(trend) <= 0:
        raise ValueError("trend_cpi levels must be positive.")
    months = [_month_input(value, "target_months") for value in _array(params, "target_months", len(trend))]
    rows = []
    for month, level in zip(months, trend):
        multiplier = _finite(factors[month % 12] / factors[base % 12], "seasonal multiplier")
        adjusted = _finite(level * multiplier, "seasonally adjusted CPI")
        if adjusted <= 0:
            raise ValueError("The seasonally adjusted CPI is outside the supported numeric range.")
        rows.append({"month": _month_string(month), "trend_cpi": level,
                     "seasonal_multiplier": multiplier, "adjusted_cpi": adjusted})
    return {"rows": rows}


@dataclass
class _MonthlyCurve:
    history: dict
    seasonal_logs: tuple
    months: list
    trend_logs: list

    @classmethod
    def from_history(cls, history, factors):
        anchor = max(history)
        seasonal_logs = tuple(math.log(value) for value in factors)
        return cls(history, seasonal_logs, [anchor], [math.log(history[anchor]) - seasonal_logs[anchor % 12]])

    def add(self, month, log_cpi):
        self.months.append(month)
        self.trend_logs.append(log_cpi - self.seasonal_logs[month % 12])

    def log_cpi(self, month):
        if month <= self.months[0]:
            return math.log(_require_fixing(self.history, month))
        upper = bisect_left(self.months, month)
        if upper == len(self.months):
            raise ValueError(f"The CPI month {_month_string(month)} is beyond the quoted curve.")
        ratio = (month - self.months[upper - 1]) / (self.months[upper] - self.months[upper - 1])
        trend = (1 - ratio) * self.trend_logs[upper - 1] + ratio * self.trend_logs[upper]
        return trend + self.seasonal_logs[month % 12]


def _log_weighted_pair(first, second, first_weight, second_weight):
    left, right = first + math.log(first_weight), second + math.log(second_weight)
    larger, smaller = max(left, right), min(left, right)
    return larger + math.log1p(math.exp(smaller - larger))


def _log_reference(curve, weights):
    first, first_weight = weights[0]
    if len(weights) == 1:
        return curve.log_cpi(first)
    second, second_weight = weights[1]
    return _log_weighted_pair(curve.log_cpi(first), curve.log_cpi(second), first_weight, second_weight)


def _calibrate_month(curve, weights, target_log):
    """Solve the newest monthly level so the contract-weighted fixing matches its quote."""
    if not _MIN_LOG_CPI <= target_log < _MAX_LOG_CPI:
        raise ValueError("The quoted CPI is outside the supported numeric range.")
    month = weights[-1][0]
    if month <= curve.months[-1]:
        raise ValueError("Each quote must constrain a new monthly CPI pillar beyond the previous pillar.")
    if len(weights) == 1:
        return target_log
    first, first_weight = weights[0]
    second_weight = weights[1][1]
    prior = curve.months[-1]
    if first <= prior:
        left_log = curve.log_cpi(first)
        ratio = 0
    else:
        ratio = (first - prior) / (month - prior)
        left_log = ((1 - ratio) * curve.trend_logs[-1] + curve.seasonal_logs[first % 12]
                    - ratio * curve.seasonal_logs[month % 12])

    def difference(newest):
        return _log_weighted_pair(left_log + ratio * newest, newest, first_weight, second_weight) - target_log

    low, high = _MIN_LOG_CPI, _MAX_LOG_CPI
    if difference(low) > 0 or difference(high) < 0:
        raise ValueError(f"The quote cannot imply a positive CPI for {_month_string(month)} in the supported range.")
    for _ in range(70):
        middle = (low + high) / 2
        if difference(middle) < 0:
            low = middle
        else:
            high = middle
    return (low + high) / 2


def _bootstrap(curve, convention, start, log_base, maturities, rates):
    rows = []
    for maturity, rate in zip(maturities, rates):
        term = (maturity - start).days / 365
        weights = convention.weights(maturity)
        month = weights[-1][0]
        log_cpi = _calibrate_month(curve, weights, log_base + term * math.log1p(rate))
        curve.add(month, log_cpi)
        log_fixed = _log_reference(curve, weights)
        implied = math.expm1((log_fixed - log_base) / term)
        rows.append({"maturity_date": maturity.isoformat(), "node_month": _month_string(month),
                     "node_cpi": math.exp(log_cpi), "reference_cpi": math.exp(log_fixed),
                     "quote_fixed_rate": rate, "reprice_error_bps": (implied - rate) * 10000})
    return rows


def dated_inflation_swap_curve(params):
    convention = _CpiConvention.from_params(params)
    start = _iso_date(params.get("start_date"), "start_date")
    target = _iso_date(params.get("target_maturity_date"), "target_maturity_date")
    history = _history(params)
    if max(history) > _month(start):
        raise ValueError("Use only published CPI history available at start_date.")
    rates = _series(params, "inflation_swap_rates", 1, 200)
    maturities = [_iso_date(value, "quote_maturities")
                  for value in _array(params, "quote_maturities", len(rates))]
    if maturities[0] <= start or any(right <= left for left, right in zip(maturities, maturities[1:])):
        raise ValueError("quote_maturities must be strictly increasing and after start_date.")
    if min(rates) <= -1:
        raise ValueError("Each annual fixed quote must be above -100%.")
    if not start < target <= maturities[-1]:
        raise ValueError("target_maturity_date must be after start_date and within the quoted curve.")
    notional = _finite(params.get("notional"), "notional")
    discount = _finite(params.get("discount_factor"), "discount_factor")
    fixed_rate = _finite(params.get("fixed_rate"), "fixed_rate")
    if min(notional, discount) <= 0 or fixed_rate <= -1:
        raise ValueError("Supply a positive notional and discount_factor and a fixed_rate above -100%.")

    base_fixings = _fixing_rows(history, convention.weights(start))
    base = math.fsum(row["weight"] * row["monthly_cpi"] for row in base_fixings)
    log_base = math.log(base)
    factors = _seasonality(params) if "seasonality_factors" in params else [1.0] * 12
    curve = _MonthlyCurve.from_history(history, factors)
    nodes = _bootstrap(curve, convention, start, log_base, maturities, rates)
    target_weights = convention.weights(target)
    log_target = _log_reference(curve, target_weights)
    target_fixings = [{"reference_month": _month_string(month), "weight": weight,
                       "monthly_cpi": history[month] if month in history else math.exp(curve.log_cpi(month)),
                       "source": "historical" if month in history else "curve"}
                      for month, weight in target_weights]
    term = (target - start).days / 365
    floating_return = math.expm1(log_target - log_base)
    fixed_return = math.expm1(term * math.log1p(fixed_rate))
    discounted_notional = _finite(notional * discount, "discounted notional")
    inflation_pv = _finite(discounted_notional * floating_return, "inflation leg present value")
    fixed_pv = _finite(discounted_notional * fixed_return, "fixed leg present value")
    npv = _finite(discounted_notional * (floating_return - fixed_return), "net present value")
    return {"base_cpi": base, "target_cpi": math.exp(log_target), "year_fraction": term,
            "par_fixed_rate": math.expm1((log_target - log_base) / term),
            "inflation_leg_pv": inflation_pv, "fixed_leg_pv": fixed_pv, "receive_inflation_npv": npv,
            "pay_inflation_npv": -npv, "base_fixings": base_fixings, "target_fixings": target_fixings, "nodes": nodes}


CALCULATORS = {
    "local/cpi-lagged-fixing": cpi_lagged_fixing,
    "local/dated-inflation-swap-curve": dated_inflation_swap_curve,
    "local/cpi-seasonality-adjustment": cpi_seasonality_adjustment,
}
