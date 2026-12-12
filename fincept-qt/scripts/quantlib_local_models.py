"""Local QuantLib European option pricing and bounded price calibration."""

from dataclasses import dataclass
import math

from quantlib_local_analytics import _finite, _series
from quantlib_local_swaption_conventions import price_with_conventions


HESTON_PARAMETERS = ("initial_variance", "mean_reversion", "long_run_variance", "vol_of_vol", "correlation")
HESTON_SEED = (0.04, 1.5, 0.04, 0.4, -0.5)
HESTON_BOUNDS = ((1e-5, 0.01, 1e-5, 0.005, -0.995), (4, 30, 4, 5, 0.995))
HULL_PARAMETERS = ("mean_reversion", "volatility")
HULL_SEED = (0.1, 0.01)
HULL_BOUNDS = ((0.0001, 0.00001), (5, 1))


def _library():
    try:
        import QuantLib
    except ImportError as error:
        raise ValueError("This calculation requires QuantLib in the local analytics environment.") from error
    return QuantLib


def _positive(params, field):
    value = _finite(params.get(field), field)
    if value <= 0:
        raise ValueError(f"{field} must be positive.")
    return value


def _days(value, name):
    number = _finite(value, name)
    if not number.is_integer() or not 1 <= number <= 36500:
        raise ValueError(f"{name} must be a whole number of days between 1 and 36500.")
    return int(number)


def _option(ql, quote):
    expiry = _days(quote.get("expiry_days"), "expiry_days")
    strike = _positive(quote, "strike")
    kind = quote.get("option_type")
    if kind not in ("call", "put"):
        raise ValueError("option_type must be call or put.")
    return expiry, strike, ql.Option.Call if kind == "call" else ql.Option.Put


def _parameters(params, names, defaults, bounds):
    values = [_finite(params.get(name, default), name) for name, default in zip(names, defaults)]
    if any(not lower <= value <= upper for value, lower, upper in zip(values, *bounds)):
        raise ValueError("Model parameters are outside the supported bounds.")
    return values


def _heston(ql, params, quotes):
    date = ql.Settings.instance().evaluationDate
    day_count = ql.Actual365Fixed()
    spot = ql.QuoteHandle(ql.SimpleQuote(_positive(params, "spot")))
    rates = ql.YieldTermStructureHandle(ql.FlatForward(date, _finite(params.get("risk_free_rate"), "risk_free_rate"),
                                                     day_count))
    dividends = ql.YieldTermStructureHandle(ql.FlatForward(
        date, _finite(params.get("dividend_yield", 0), "dividend_yield"), day_count))
    process = ql.HestonProcess(rates, dividends, spot, *HESTON_SEED)
    model = ql.HestonModel(process)
    engine = ql.AnalyticHestonEngine(model, 96)
    options = []
    for expiry, strike, kind in quotes:
        option = ql.VanillaOption(ql.PlainVanillaPayoff(kind, strike), ql.EuropeanExercise(date + expiry))
        option.setPricingEngine(engine)
        options.append(option)

    def prices(values):
        initial, speed, level, vol, rho = values
        # QuantLib takes a different order on the calibrated model than on the process.
        model.setParams(ql.Array([float(x) for x in (level, speed, vol, rho, initial)]))
        return [option.NPV() for option in options]
    return prices


def _hull_curve(ql, params, last_payment, prefix=""):
    day_key, rate_key = prefix + "curve_days", prefix + "zero_rates"
    days = [_days(value, day_key) for value in _series(params, day_key, 1, 200)]
    rates = _series(params, rate_key, 1, 200)
    if len(days) != len(rates) or any(b <= a for a, b in zip(days, days[1:])):
        raise ValueError(f"Pair {rate_key} with strictly increasing {day_key}.")
    if last_payment > days[-1]:
        raise ValueError(f"{day_key} must cover all payment and maturity dates.")
    ref = ql.Settings.instance().evaluationDate
    curve = ql.DiscountCurve([ref, *(ref + day for day in days)],
                             [1.0, *(math.exp(-r * day / 365) for r, day in zip(rates, days))],
                             ql.Actual365Fixed())
    return ql.YieldTermStructureHandle(curve)


def _hull_white(ql, params, quotes):
    handle = _hull_curve(ql, params, max(quote[3] for quote in quotes))

    def prices(values):
        model = ql.HullWhite(handle, float(values[0]), float(values[1]))
        return [model.discountBondOption(kind, strike, expiry / 365, bond_days / 365)
                for expiry, strike, kind, bond_days in quotes]
    return prices


def _bond_option(ql, params):
    expiry, strike, kind = _option(ql, params)
    maturity = _days(params.get("bond_maturity_days"), "bond_maturity_days")
    if maturity <= expiry:
        raise ValueError("bond_maturity_days must exceed expiry_days.")
    return expiry, strike, kind, maturity


@dataclass(frozen=True)
class _Swaption:
    expiry: int
    start: int
    strike: float
    direction: int
    fixed_days: tuple
    floating_days: tuple
    float_spread: float
    settlement: str
    settlement_day: int
    cash_frequency: int
    fixed_basis: int
    float_basis: int


def _payment_days(params, field, start):
    payments = tuple(_days(value, field) for value in _series(params, field, 1, 100))
    if payments[0] <= start or any(right <= left for left, right in zip(payments, payments[1:])):
        raise ValueError(f"{field} must be strictly increasing after swap start.")
    return payments


def _swaption(_ql, params):
    expiry = _days(params.get("expiry_days"), "expiry_days")
    start_day = params.get("swap_start_days")
    start = expiry if start_day is None else _days(start_day, "swap_start_days")
    if start < expiry:
        raise ValueError("swap_start_days must be at or after expiry_days.")
    payments = _payment_days(params, "payment_days", start)
    floating = (_payment_days(params, "floating_payment_days", start)
                if params.get("floating_payment_days") not in (None, []) else payments)
    if floating[-1] != payments[-1]:
        raise ValueError("Fixed and floating schedules must have the same maturity.")
    fixed = _finite(params.get("fixed_rate"), "fixed_rate")
    side = params.get("side")
    if side not in ("payer", "receiver"):
        raise ValueError("side must be payer or receiver.")
    settlement = params.get("settlement_method", "physical")
    if settlement not in ("physical", "cash_par_yield", "cash_collateralized"):
        raise ValueError("Use settlement_method physical, cash_par_yield or cash_collateralized.")
    cash_day = params.get("cash_settlement_days")
    day = expiry if cash_day is None or settlement == "physical" else _days(cash_day, "cash_settlement_days")
    if not expiry <= day <= payments[-1]:
        raise ValueError("cash_settlement_days must be between expiry and maturity.")
    frequency = _finite(params.get("cash_compounding_frequency", 1), "cash_compounding_frequency")
    if frequency not in (1, 2, 4, 12):
        raise ValueError("cash_compounding_frequency must be 1, 2, 4 or 12.")
    fixed_basis = _finite(params.get("fixed_day_count_basis", 365), "fixed_day_count_basis")
    float_basis = _finite(params.get("floating_day_count_basis", 365), "floating_day_count_basis")
    if fixed_basis not in (360, 365) or float_basis not in (360, 365):
        raise ValueError("Fixed and floating day count bases must be 360 or 365.")
    return _Swaption(expiry, start, fixed, 1 if side == "payer" else -1, payments, floating,
                     _finite(params.get("floating_spread", 0), "floating_spread"),
                     settlement, day, int(frequency), int(fixed_basis), int(float_basis))


def _hull_swaptions(ql, params, quotes):
    last_payment = max(quote.fixed_days[-1] for quote in quotes)
    handle = _hull_curve(ql, params, last_payment)
    separate = any(params.get(field) not in (None, []) for field in ("projection_curve_days", "projection_zero_rates"))
    projection = _hull_curve(ql, params, last_payment, "projection_") if separate else handle
    numerical = [separate or q.settlement != "physical" or q.start != q.expiry or q.strike < 0
                 or q.float_spread != 0 for q in quotes]
    if any(numerical):
        try:
            from scipy.integrate import quad
        except ImportError as error:
            raise ValueError("These swaption conventions require SciPy in the local analytics environment.") from error

    def prices(values):
        model = ql.HullWhite(handle, float(values[0]), float(values[1]))
        results = []
        for quote, use_grid in zip(quotes, numerical):
            if use_grid:
                results.append(price_with_conventions(handle, projection, quote, values, quad))
                continue
            expiry = quote.expiry / 365
            kind = ql.Option.Put if quote.direction == 1 else ql.Option.Call
            payments = [day / 365 for day in quote.fixed_days]
            amounts = [quote.strike * (right - left) / quote.fixed_basis
                       for left, right in zip((quote.expiry, *quote.fixed_days), quote.fixed_days)]
            amounts[-1] += 1.0
            # Single-curve floating leg starts at expiry. The positive fixed cash flows
            # share one exercise threshold in the one-factor Hull–White model.
            def exercise_boundary(short_rate):
                return 1 - math.fsum(amount * model.discountBond(expiry, day, short_rate)
                                     for amount, day in zip(amounts, payments))
            solver = ql.Brent()
            solver.setLowerBound(-10.0)
            solver.setUpperBound(10.0)
            boundary = solver.solve(exercise_boundary, 1e-10, 0.03, 0.05)
            results.append(math.fsum(amount * model.discountBondOption(
                kind, model.discountBond(expiry, day, boundary), expiry, day)
                for amount, day in zip(amounts, payments)))
        return results
    return prices


def _calibrate(params, ql, builder, parse, names, seed, bounds):
    try:
        from numpy.linalg import matrix_rank
        from scipy.optimize import least_squares
    except ImportError as error:
        raise ValueError("Model calibration requires SciPy in the local analytics environment.") from error
    quotes = params.get("quotes")
    if not isinstance(quotes, list) or not len(names) <= len(quotes) <= 100:
        raise ValueError(f"Supply {len(names)} to 100 distinct option quotes.")
    if any(not isinstance(quote, dict) for quote in quotes):
        raise ValueError("Each quote must be an object.")
    contracts = [parse(ql, quote) for quote in quotes]
    expiries = {row.expiry if isinstance(row, _Swaption) else row[0] for row in contracts}
    if len(set(contracts)) != len(quotes) or len(expiries) < 2:
        raise ValueError("Supply distinct option quotes across at least two expiries.")
    market = [_positive(quote, "market_price") for quote in quotes]
    prices = builder(ql, params, contracts)
    scale = max(market)

    def residuals(values):
        try:
            errors = [(actual - observed) / scale for actual, observed in zip(prices(values), market)]
            if all(math.isfinite(v) for v in errors):
                return errors
        except (ArithmeticError, RuntimeError, ValueError):
            pass
        return [1000.0] * len(market)

    fit = least_squares(residuals, seed, bounds=bounds, x_scale="jac", max_nfev=250, gtol=1e-11)
    if not fit.success or matrix_rank(fit.jac) != len(names):
        raise ValueError("Calibration failed to identify all model parameters from these quotes.")
    model_prices = prices(fit.x)
    errors = [actual - observed for actual, observed in zip(model_prices, market)]
    return {**dict(zip(names, map(float, fit.x))), "price_rmse": math.sqrt(math.fsum(x*x for x in errors) / len(errors)),
            "bounds_reached": any(fit.active_mask),
            "fit_rows": [{**quote, "model_price": actual, "price_error": error}
                         for quote, actual, error in zip(quotes, model_prices, errors)]}


def heston_price(params):
    ql = _library()
    return {"price": _heston(ql, params, [_option(ql, params)])(
        _parameters(params, HESTON_PARAMETERS, HESTON_SEED, HESTON_BOUNDS))[0]}


def hull_white_price(params):
    ql = _library()
    return {"price": _hull_white(ql, params, [_bond_option(ql, params)])(
        _parameters(params, HULL_PARAMETERS, HULL_SEED, HULL_BOUNDS))[0]}


def heston_calibrate(params):
    return _calibrate(params, _library(), _heston, _option, HESTON_PARAMETERS, HESTON_SEED, HESTON_BOUNDS)


def hull_white_calibrate(params):
    return _calibrate(params, _library(), _hull_white, _bond_option, HULL_PARAMETERS, HULL_SEED, HULL_BOUNDS)


def hull_white_swaption_price(params):
    ql = _library()
    return {"price": _hull_swaptions(ql, params, [_swaption(ql, params)])(
        _parameters(params, HULL_PARAMETERS, HULL_SEED, HULL_BOUNDS))[0]}


def hull_white_swaption_calibrate(params):
    return _calibrate(params, _library(), _hull_swaptions, _swaption, HULL_PARAMETERS, HULL_SEED, HULL_BOUNDS)


CALCULATORS = {"local/heston-price": heston_price, "local/heston-calibrate": heston_calibrate,
               "local/hull-white-bond-option": hull_white_price, "local/hull-white-calibrate": hull_white_calibrate,
               "local/hull-white-swaption": hull_white_swaption_price,
               "local/hull-white-swaption-calibrate": hull_white_swaption_calibrate}
