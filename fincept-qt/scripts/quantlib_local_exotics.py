"""European digital and discrete geometric-average Asian option calculators."""

from dataclasses import dataclass
import math

from quantlib_local_analytics import _finite, _series


@dataclass(frozen=True)
class _OptionTerms:
    spot: float
    strike: float
    time: float
    rate: float
    dividend: float
    volatility: float
    sign: int

    @classmethod
    def from_params(cls, params):
        spot = _finite(params.get("spot"), "spot")
        strike = _finite(params.get("strike"), "strike")
        time = _finite(params.get("time_to_maturity"), "time_to_maturity")
        rate = _finite(params.get("risk_free_rate"), "risk_free_rate")
        dividend = _finite(params.get("dividend_yield", 0), "dividend_yield")
        volatility = _finite(params.get("volatility"), "volatility")
        if min(spot, strike) <= 0:
            raise ValueError("spot and strike must be positive.")
        if min(time, volatility) < 0:
            raise ValueError("time_to_maturity and volatility must be nonnegative.")
        option_type = str(params.get("option_type", "")).strip().lower()
        if option_type not in {"call", "put"}:
            raise ValueError("option_type must be call or put.")
        return cls(spot, strike, time, rate, dividend, volatility, 1 if option_type == "call" else -1)


def _normal_cdf(value):
    return math.erfc(-value / math.sqrt(2)) / 2


def _log_moneyness(spot, strike):
    difference = spot - strike
    if abs(difference) < strike / 2:
        return math.log1p(difference / strike)
    return math.log(spot) - math.log(strike)


def digital_option(params):
    """Value cash or one unit of the underlying paid strictly in the money."""
    option = _OptionTerms.from_params(params)
    payoff_type = str(params.get("payoff_type", "")).strip().lower()
    if payoff_type not in {"cash", "asset"}:
        raise ValueError("payoff_type must be cash or asset.")
    cash_payoff = _finite(params.get("cash_payoff"), "cash_payoff") if payoff_type == "cash" else 0
    if cash_payoff < 0:
        raise ValueError("cash_payoff must be nonnegative.")
    deviation = option.volatility * math.sqrt(option.time)
    carry = (option.rate - option.dividend) * option.time if option.time else 0
    forward_moneyness = _log_moneyness(option.spot, option.strike) + carry
    if not math.isfinite(deviation) or not math.isfinite(forward_moneyness):
        raise ValueError("The calculation is outside the supported numeric range.")
    if deviation == 0:
        cash_weight = asset_weight = float(option.sign * forward_moneyness > 0)
    else:
        standardized = forward_moneyness / deviation
        cash_weight = _normal_cdf(option.sign * (standardized - deviation / 2))
        asset_weight = _normal_cdf(option.sign * (standardized + deviation / 2))
    if payoff_type == "cash":
        price = 0 if cash_weight == 0 or cash_payoff == 0 else (
            cash_payoff * cash_weight * math.exp(-option.rate * option.time))
    else:
        price = 0 if asset_weight == 0 else option.spot * asset_weight * math.exp(-option.dividend * option.time)
    return {"price": price, "in_the_money_probability": cash_weight}


def _geometric_log_moments(option, times, realized):
    count = len(times) + len(realized)
    mean = math.fsum(math.log(price) / count for price in realized)
    mean += len(times) / count * math.log(option.spot)
    if times:
        average_time = math.fsum(time / count for time in times)
        if average_time != 0:
            drift = option.rate - option.dividend - option.volatility**2 / 2
            mean += drift * average_time
    # A Brownian increment at one fixing also contributes to every later fixing.
    variance_time = math.fsum((current - previous) * ((len(times) - index) / count)**2
                              for index, (previous, current) in enumerate(zip([0, *times], times)))
    deviation = option.volatility * math.sqrt(variance_time)
    return mean, deviation


def geometric_asian_option(params):
    """Value a fixed-strike payoff on equally weighted observed and future prices."""
    option = _OptionTerms.from_params(params)
    times = _series(params, "fixing_times", 0, 4096)
    realized = _series({**params, "past_fixings": params.get("past_fixings", [])}, "past_fixings", 0, 4096)
    if not times and not realized:
        raise ValueError("At least one fixing is required.")
    if times and (times[0] < 0 or times[-1] > option.time):
        raise ValueError("fixing_times must lie between zero and time_to_maturity.")
    if any(right <= left for left, right in zip(times, times[1:])):
        raise ValueError("fixing_times must be strictly increasing.")
    if any(price <= 0 for price in realized):
        raise ValueError("past_fixings must contain positive observed prices.")

    mean, deviation = _geometric_log_moments(option, times, realized)
    log_forward = mean + deviation**2 / 2
    if not math.isfinite(log_forward):
        raise ValueError("The calculation is outside the supported numeric range.")
    forward = math.exp(log_forward)
    if deviation == 0:
        payoff = max(option.sign * (forward - option.strike), 0)
    else:
        d2 = (mean - math.log(option.strike)) / deviation
        d1 = d2 + deviation
        payoff = max(option.sign * (
            forward * _normal_cdf(option.sign * d1) - option.strike * _normal_cdf(option.sign * d2)), 0)
    discount = math.exp(-option.rate * option.time)
    return {"price": discount * payoff, "geometric_average_forward": forward, "log_average_stddev": deviation}


CALCULATORS = {
    "local/digital-option": digital_option,
    "local/geometric-asian-option": geometric_asian_option,
}
