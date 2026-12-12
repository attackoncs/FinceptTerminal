"""Dependency-free financial calculators using explicit market conventions."""

from calendar import isleap
from dataclasses import dataclass
from datetime import date
import json
import math
import sys

import fincept_json
from quantlib_local_analytics import CALCULATORS as ANALYTICS_CALCULATORS
from quantlib_local_basel_risk import BASEL_RISK_CALCULATORS
from quantlib_local_cross_currency import CALCULATORS as CROSS_CURRENCY_CALCULATORS
from quantlib_local_exotics import CALCULATORS as EXOTICS_CALCULATORS
from quantlib_local_ifrs9 import IFRS9_CALCULATORS
from quantlib_local_inflation import CALCULATORS as INFLATION_CALCULATORS
from quantlib_local_macro_curves import CALCULATORS as MACRO_CALCULATORS
from quantlib_local_models import CALCULATORS as MODEL_CALCULATORS
from quantlib_local_prudential import CALCULATORS as PRUDENTIAL_CALCULATORS
from quantlib_local_regulatory import CALCULATORS as REGULATORY_CALCULATORS
from quantlib_local_volatility import VOLATILITY_CALCULATORS


def _number(params, key, minimum=None, default=None):
    value = params.get(key, default)
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError(f"{key} must be a finite number.")
    if minimum is not None and value < minimum:
        raise ValueError(f"{key} must be at least {minimum:g}.")
    return float(value)


def _date(params, key):
    value = params.get(key)
    try:
        parsed = date.fromisoformat(value)
        if parsed.isoformat() == value:
            return parsed
    except (TypeError, ValueError):
        pass
    raise ValueError(f"{key} must be a valid date in YYYY-MM-DD format.")


def _actual_actual(start, end):
    if end < start:
        return -_actual_actual(end, start)
    if start.year == end.year:
        return (end - start).days / (365 + isleap(start.year))
    first_year = (date(start.year + 1, 1, 1) - start).days / (365 + isleap(start.year))
    final_year = (end - date(end.year, 1, 1)).days / (365 + isleap(end.year))
    return first_year + end.year - start.year - 1 + final_year


def _day_count(params):
    start = _date(params, "start_date")
    end = _date(params, "end_date")
    convention = " ".join(str(params.get("convention", "")).upper().split())
    days = (end - start).days
    if convention in {"ACT/365", "ACT/365F", "ACT/365 FIXED", "ACT/365 (FIXED)"}:
        canonical, fraction = "ACT/365 Fixed", days / 365
    elif convention == "ACT/360":
        canonical, fraction = "ACT/360", days / 360
    elif convention in {"ACT/ACT ISDA", "ACT/ACT (ISDA)"}:
        canonical, fraction = "ACT/ACT ISDA", _actual_actual(start, end)
    elif convention == "30E/360":
        canonical = convention
        days = 360 * (end.year - start.year) + 30 * (end.month - start.month) + min(end.day, 30) - min(start.day, 30)
        fraction = days / 360
    else:
        raise ValueError("Choose ACT/365 Fixed, ACT/360, ACT/ACT ISDA, or 30E/360.")
    return {"day_count_fraction": fraction, "days": days, "convention": canonical}


def _normal_cdf(value):
    return math.erfc(-value / math.sqrt(2)) / 2


def _option_sign(params):
    option_type = str(params.get("option_type", "")).strip().lower()
    if option_type not in {"call", "put"}:
        raise ValueError("option_type must be call or put.")
    return 1 if option_type == "call" else -1


def _forward_option(params, normal):
    forward = _number(params, "forward")
    strike = _number(params, "strike")
    time = _number(params, "time_to_maturity", 0)
    rate = _number(params, "risk_free_rate")
    deviation = _number(params, "volatility", 0) * math.sqrt(time)
    sign = _option_sign(params)
    if not normal and min(forward, strike) <= 0:
        raise ValueError("Black-76 requires positive forward and strike.")
    if not math.isfinite(deviation):
        raise ValueError("The calculation is outside the supported numeric range.")
    intrinsic = max(sign * (forward - strike), 0)
    if deviation == 0:
        value = intrinsic
    elif normal:
        difference = sign * (forward - strike)
        z = difference / deviation
        density = math.exp(-0.5 * z * z) / math.sqrt(2 * math.pi)
        value = difference * _normal_cdf(z) + deviation * density
    else:
        moneyness = (math.log(forward) - math.log(strike)) / deviation
        d1 = moneyness + deviation / 2
        d2 = moneyness - deviation / 2
        value = sign * (forward * _normal_cdf(sign * d1) - strike * _normal_cdf(sign * d2))
    return {"price": math.exp(-rate * time) * max(value, intrinsic)}


@dataclass(frozen=True)
class _EuropeanOption:
    spot: float
    strike: float
    time: float
    rate: float
    dividend: float
    sign: int

    @classmethod
    def from_params(cls, params):
        spot = _number(params, "spot", 0)
        strike = _number(params, "strike", 0)
        time = _number(params, "time_to_maturity", 0)
        rate = _number(params, "risk_free_rate")
        dividend = _number(params, "dividend_yield", default=0)
        if spot == 0 or strike == 0:
            raise ValueError("spot and strike must be positive.")
        return cls(spot, strike, time, rate, dividend, _option_sign(params))

    def discounted_values(self):
        return self.spot * math.exp(-self.dividend * self.time), self.strike * math.exp(-self.rate * self.time)

    def terms(self, deviation):
        log_moneyness = math.log(self.spot) - math.log(self.strike) + (self.rate - self.dividend) * self.time
        if not math.isfinite(log_moneyness):
            raise ValueError("The calculation is outside the supported numeric range.")
        d1 = log_moneyness / deviation + deviation / 2
        d2 = d1 - deviation
        return d1, _normal_cdf(self.sign * d1), _normal_cdf(self.sign * d2)


def _option(params, greeks):
    option = _EuropeanOption.from_params(params)
    volatility = _number(params, "volatility", 0)
    discounted_spot, discounted_strike = option.discounted_values()
    root_time = math.sqrt(option.time)
    deviation = volatility * root_time
    if deviation == 0:
        if greeks:
            raise ValueError("Greeks require positive time_to_maturity and volatility.")
        return {"price": max(option.sign * (discounted_spot - discounted_strike), 0)}
    if not math.isfinite(deviation):
        raise ValueError("The calculation is outside the supported numeric range.")
    d1, prob_asset, prob_cash = option.terms(deviation)
    price = max(option.sign * (discounted_spot * prob_asset - discounted_strike * prob_cash), 0)
    if not greeks:
        return {"price": price}

    density = math.exp(-d1 * d1 / 2) / math.sqrt(2 * math.pi)
    spot_discount = math.exp(-option.dividend * option.time)
    return {
        "price": price,
        "delta": option.sign * spot_discount * prob_asset,
        "gamma": spot_discount * density / (option.spot * deviation),
        # Theta is per year of calendar time. Vega and rho are per unit change
        # of the decimal input (divide by 100 for one percentage point).
        "theta": -(discounted_spot * density * volatility) / (2 * root_time)
                 - option.sign * option.rate * discounted_strike * prob_cash
                 + option.sign * option.dividend * discounted_spot * prob_asset,
        "vega": discounted_spot * density * root_time,
        "rho": option.sign * option.time * discounted_strike * prob_cash,
    }


def _implied_volatility(params):
    option = _EuropeanOption.from_params(params)
    market_price = _number(params, "market_price", 0)
    if option.time == 0:
        raise ValueError("Implied volatility requires positive time_to_maturity.")
    discounted_spot, discounted_strike = option.discounted_values()
    lower_bound = max(option.sign * (discounted_spot - discounted_strike), 0)
    upper_bound = discounted_spot if option.sign == 1 else discounted_strike
    if not math.isfinite(lower_bound) or not math.isfinite(upper_bound):
        raise ValueError("The calculation is outside the supported numeric range.")
    if market_price < lower_bound or market_price >= upper_bound:
        raise ValueError(f"market_price must be at least {lower_bound:.10g} and less than {upper_bound:.10g}.")
    if market_price == lower_bound:
        return {"implied_volatility": 0, "market_price": market_price, "model_price": lower_bound}

    def price_at(deviation):
        _, prob_asset, prob_cash = option.terms(deviation)
        return option.sign * (discounted_spot * prob_asset - discounted_strike * prob_cash)

    # Bracket volatility times sqrt(T), so short maturities do not set an
    # arbitrary upper bound on the annualised implied volatility.
    low, high = 0, 1
    while price_at(high) < market_price:
        high *= 2
        if high > 128:
            raise ValueError("Could not bracket an implied volatility for market_price.")
    for _ in range(200):
        midpoint = (low + high) / 2
        model_price = price_at(midpoint)
        if math.isclose(model_price, market_price, rel_tol=1e-12, abs_tol=1e-15):
            return {"implied_volatility": midpoint / math.sqrt(option.time),
                    "market_price": market_price, "model_price": model_price}
        if midpoint == low or midpoint == high:
            break
        if model_price < market_price:
            low = midpoint
        else:
            high = midpoint
    raise ValueError("Could not resolve the implied volatility to numerical precision.")


def _american_option(params):
    option = _EuropeanOption.from_params(params)
    volatility = _number(params, "volatility", 0)
    steps = _number(params, "steps", 1)
    if steps > 1000 or not steps.is_integer():
        raise ValueError("steps must be an integer between 1 and 1,000.")
    if option.time == 0:
        price = max(option.sign * (option.spot - option.strike), 0)
        return {"price": price, "european_price": price, "early_exercise_premium": 0}
    if volatility == 0:
        raise ValueError("The binomial tree requires positive volatility.")
    steps = int(steps)
    dt = option.time / steps
    width = volatility * math.sqrt(dt)
    carry = (option.rate - option.dividend) * dt
    if not -width < carry < width:
        raise ValueError("The tree has no valid risk-neutral probability. Increase steps or review the inputs.")
    probability = math.expm1(carry + width) / math.expm1(2 * width)
    discount = math.exp(-option.rate * dt)
    log_spot = math.log(option.spot)

    def exercise(level, ups):
        spot = math.exp(log_spot + (2 * ups - level) * width)
        return max(option.sign * (spot - option.strike), 0)

    american = [exercise(steps, j) for j in range(steps + 1)]
    european = american.copy()
    for level in range(steps - 1, -1, -1):
        for j in range(level + 1):
            continuation = discount * ((1 - probability) * american[j] + probability * american[j + 1])
            american[j] = max(exercise(level, j), continuation)
            european[j] = discount * ((1 - probability) * european[j] + probability * european[j + 1])
    return {"price": american[0], "european_price": european[0],
            "early_exercise_premium": american[0] - european[0]}


def _bond(params):
    face = _number(params, "face_value", 0)
    coupon = _number(params, "coupon_rate", 0)
    yield_rate = _number(params, "yield_to_maturity")
    maturity = _number(params, "years_to_maturity", 0)
    frequency = _number(params, "coupon_frequency")
    if face == 0 or maturity == 0:
        raise ValueError("face_value and years_to_maturity must be positive.")
    if frequency not in {1, 2, 4, 12}:
        raise ValueError("coupon_frequency must be 1, 2, 4, or 12 payments per year.")
    periods = round(maturity * frequency)
    if not 1 <= periods <= 12_000 or not math.isclose(maturity * frequency, periods, rel_tol=0, abs_tol=1e-9):
        raise ValueError("Maturity must contain 1 to 12,000 whole coupon periods.")
    periodic_yield = yield_rate / frequency
    if periodic_yield <= -1:
        raise ValueError("The periodic yield must be greater than -100%.")

    coupon_payment = face * (coupon / frequency)
    log_discount = -math.log1p(periodic_yield)
    discounts = (math.exp(log_discount * index) for index in range(1, periods + 1))
    discounted_flows = [
        (coupon_payment + (face if index == periods else 0)) * discount
        for index, discount in enumerate(discounts, start=1)
    ]
    price = math.fsum(discounted_flows)
    duration = math.fsum(index / frequency * (value / price)
                         for index, value in enumerate(discounted_flows, start=1))
    # Valuation is on a coupon date. Cash flows start one regular period later
    # and principal is redeemed at par, so clean and dirty prices coincide.
    return {"price": price, "macaulay_duration": duration,
            "modified_duration": duration / (1 + periodic_yield), "accrued_interest": 0}


def _bond_yield_risk(params):
    price = _bond(params)["price"]
    yield_rate = _number(params, "yield_to_maturity")
    bump = 0.0001
    price_down = _bond({**params, "yield_to_maturity": yield_rate - bump})["price"]
    price_up = _bond({**params, "yield_to_maturity": yield_rate + bump})["price"]
    return {"price": price, "price_yield_down": price_down, "price_yield_up": price_up,
            "dv01": (price_down - price_up) / 2,
            "yield_convexity": ((price_down - price) + (price_up - price)) / price / bump**2}


def _expected_credit_loss(params):
    probability = _number(params, "probability_of_default", 0)
    loss_given_default = _number(params, "loss_given_default", 0)
    exposure = _number(params, "exposure_at_default", 0)
    if probability > 1 or loss_given_default > 1:
        raise ValueError("probability_of_default and loss_given_default must be decimals between 0 and 1.")
    loss_rate = probability * loss_given_default
    return {"expected_loss": exposure * loss_rate, "expected_loss_rate": loss_rate}


def _bank_capital_ratios(params):
    cet1 = _number(params, "cet1_capital")
    tier1 = _number(params, "tier1_capital")
    total = _number(params, "total_capital")
    rwa = _number(params, "risk_weighted_assets")
    if rwa <= 0:
        raise ValueError("risk_weighted_assets must be positive.")
    if not cet1 <= tier1 <= total:
        raise ValueError("Adjusted capital must be ordered CET1 <= Tier 1 <= total capital.")
    return {"cet1_ratio": cet1 / rwa, "tier1_ratio": tier1 / rwa, "total_capital_ratio": total / rwa}


CALCULATORS = {
    "local/day-count-fraction": _day_count,
    "local/option-price": lambda params: _option(params, greeks=False),
    "local/option-greeks": lambda params: _option(params, greeks=True),
    "local/option-implied-vol": _implied_volatility,
    "local/fixed-rate-bond": _bond,
    "local/black76": lambda params: _forward_option(params, normal=False),
    "local/bachelier": lambda params: _forward_option(params, normal=True),
    "local/american-option": _american_option,
    "local/bond-yield-risk": _bond_yield_risk,
    "local/expected-credit-loss": _expected_credit_loss,
    "local/bank-capital-ratios": _bank_capital_ratios,
    **ANALYTICS_CALCULATORS,
    **BASEL_RISK_CALCULATORS,
    **CROSS_CURRENCY_CALCULATORS,
    **EXOTICS_CALCULATORS,
    **IFRS9_CALCULATORS,
    **INFLATION_CALCULATORS,
    **MACRO_CALCULATORS,
    **MODEL_CALCULATORS,
    **PRUDENTIAL_CALCULATORS,
    **REGULATORY_CALCULATORS,
    **VOLATILITY_CALCULATORS,
}


def calculate(endpoint, params):
    if not isinstance(params, dict):
        raise ValueError("Parameters must be a JSON object.")
    handler = CALCULATORS.get(endpoint)
    if handler is None:
        raise ValueError("Unknown local calculation.")
    result = handler(params)
    if not all(math.isfinite(value) for value in result.values() if isinstance(value, (float, int))):
        raise ValueError("The calculation is outside the supported numeric range.")
    return result


def main():
    try:
        if len(sys.argv) not in {2, 3}:
            raise ValueError("Expected a local calculation name and a JSON object.")
        payload = sys.argv[2] if len(sys.argv) == 3 else sys.stdin.read()
        result = calculate(sys.argv[1], json.loads(payload))
    except json.JSONDecodeError:
        result = {"error": "Parameters must be valid JSON."}
    except ValueError as error:
        result = {"error": str(error)}
    except ArithmeticError:
        result = {"error": "The calculation is outside the supported numeric range."}
    except RuntimeError as error:
        result = {"error": str(error)}
    fincept_json.emit(result)


if __name__ == "__main__":
    main()
