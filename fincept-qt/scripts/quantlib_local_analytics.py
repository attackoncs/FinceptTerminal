"""Cash-flow valuation and descriptive historical risk from explicit inputs."""

from bisect import bisect_left
from datetime import date
from itertools import groupby
import math
from statistics import StatisticsError, fmean, linear_regression, stdev


def _finite(value, field):
    if type(value) not in (int, float) or not math.isfinite(value):
        raise ValueError(f"{field} must be a finite number.")
    return float(value)


def _series(params, field, minimum, maximum):
    values = params.get(field)
    if not isinstance(values, list) or not minimum <= len(values) <= maximum:
        raise ValueError(f"{field} must contain {minimum} to {maximum} numbers.")
    return [_finite(value, field) for value in values]


def dcf(params):
    flows = _series(params, "cash_flows", 1, 100)
    rate = _finite(params.get("discount_rate"), "discount_rate")
    growth = _finite(params.get("terminal_growth"), "terminal_growth")
    debt = _finite(params.get("net_debt", 0), "net_debt")
    if not -1 < growth < rate:
        raise ValueError("discount_rate must exceed terminal_growth, and terminal_growth must exceed -1.")
    if flows[-1] <= 0:
        raise ValueError("The last cash flow must be positive for perpetual-growth terminal value.")

    terminal = flows[-1] * (1 + growth) / (rate - growth)
    periods = range(1, len(flows) + 1)
    discount = math.log1p(rate)
    pv_flows = math.fsum(flow * math.exp(-year * discount) for year, flow in zip(periods, flows))
    pv_terminal = terminal * math.exp(-len(flows) * discount)
    enterprise = pv_flows + pv_terminal
    return {"enterprise_value": enterprise, "equity_value": enterprise - debt,
            "present_value_cash_flows": pv_flows, "present_value_terminal": pv_terminal,
            "terminal_value": terminal}


def historical_risk(params):
    returns = _series(params, "returns", 2, 10000)
    confidence = _finite(params.get("confidence"), "confidence")
    periods = _finite(params.get("periods_per_year"), "periods_per_year")
    if any(value < -1 for value in returns):
        raise ValueError("returns must be decimal simple returns greater than or equal to -1.")
    if not 0 < confidence < 1 or periods <= 0:
        raise ValueError("confidence must lie between 0 and 1 and periods_per_year must be positive.")

    ordered = sorted(returns)
    rank = (1 - confidence) * (len(ordered) - 1)
    lower, upper = math.floor(rank), math.ceil(rank)
    quantile = ordered[lower] + (rank - lower) * (ordered[upper] - ordered[lower])
    tail_mass = (1 - confidence) * len(ordered)
    count = min(math.floor(tail_mass), len(ordered) - 1)
    shortfall = (math.fsum(ordered[:count]) + (tail_mass - count) * ordered[count]) / tail_mass

    # Work relative to the last wealth peak without accumulating large products.
    relative_wealth, drawdown = 1.0, 0.0
    for value in returns:
        relative_wealth = min(1.0, relative_wealth * (1 + value))
        drawdown = max(drawdown, 1 - relative_wealth)
    return {"historical_var": -quantile, "historical_expected_shortfall": -shortfall,
            "annualized_volatility": stdev(returns) * math.sqrt(periods), "max_drawdown": drawdown,
            "sample_count": len(returns)}


def _zero_nodes(params, prefix=""):
    tenors = _series(params, prefix + "tenors", 1, 200)
    rates = _series(params, prefix + "zero_rates", 1, 200)
    if (len(tenors) != len(rates) or tenors[0] <= 0 or
            any(right <= left for left, right in zip(tenors, tenors[1:]))):
        raise ValueError(f"{prefix}tenors must be positive, strictly increasing, and paired with {prefix}zero_rates.")
    return [0.0, *tenors], [0.0, *(-t * r for t, r in zip(tenors, rates))]


def _log_discount(tenors, log_discounts, target):
    if target == 0:
        return 0.0, (log_discounts[0] - log_discounts[1]) / tenors[1]
    upper = bisect_left(tenors, target)
    end, end_log_discount = tenors[upper], log_discounts[upper]
    start, start_log_discount = tenors[upper - 1], log_discounts[upper - 1]
    forward = (start_log_discount - end_log_discount) / (end - start)
    return start_log_discount - forward * (target - start), forward


def zero_curve(params):
    tenors, logs = _zero_nodes(params)
    target = _finite(params.get("target_tenor"), "target_tenor")
    if not 0 < target <= tenors[-1]:
        raise ValueError("target_tenor must be positive and at or below the last tenor.")
    log_discount, forward = _log_discount(tenors, logs, target)
    return {"discount_factor": math.exp(log_discount), "zero_rate": -log_discount / target,
            "segment_forward_rate": forward, "target_tenor": target}


def curve_forward_rate(params):
    tenors, log_discounts = _zero_nodes(params)
    start = _finite(params.get("start_tenor"), "start_tenor")
    end = _finite(params.get("end_tenor"), "end_tenor")
    if not 0 <= start < end <= tenors[-1]:
        raise ValueError("Use 0 <= start_tenor < end_tenor within the input curve.")
    log_ratio = _log_discount(tenors, log_discounts, start)[0] - _log_discount(tenors, log_discounts, end)[0]
    return {"continuous_forward_rate": log_ratio / (end - start),
            "simple_forward_rate": math.expm1(log_ratio) / (end - start),
            "forward_discount_factor": math.exp(-log_ratio)}


def zero_curve_scenario(params):
    tenors, logs = _zero_nodes(params)
    shock_tenors = _series(params, "shock_tenors", 1, 200)
    shocks = _series(params, "shock_bps", 1, 200)
    if (len(shock_tenors) != len(shocks) or not 0 < shock_tenors[0] <= shock_tenors[-1] <= tenors[-1]
            or any(right <= left for left, right in zip(shock_tenors, shock_tenors[1:]))):
        raise ValueError("Pair each shock with strictly increasing positive shock_tenors within the input curve.")
    targets = sorted(set(tenors[1:]) | set(shock_tenors))
    rows = []
    for tenor in targets:
        upper = bisect_left(shock_tenors, tenor)
        if upper == 0 or upper == len(shocks):
            shock = shocks[min(upper, len(shocks) - 1)]
        else:
            weight = (tenor - shock_tenors[upper - 1]) / (shock_tenors[upper] - shock_tenors[upper - 1])
            shock = (1 - weight) * shocks[upper - 1] + weight * shocks[upper]
        base = -_log_discount(tenors, logs, tenor)[0] / tenor
        stressed = _finite(base + shock / 10000, "shocked zero rate")
        rows.append({"tenor": tenor, "base_zero_rate": base, "shock_bps": shock,
                     "shocked_zero_rate": stressed, "shocked_discount_factor": math.exp(-stressed * tenor)})

    base_forward = curve_forward_rate(params)["continuous_forward_rate"]
    shocked_tenors = [0.0, *targets]
    shocked_logs = [0.0, *(-row["shocked_zero_rate"] * row["tenor"] for row in rows)]
    start, end = params["start_tenor"], params["end_tenor"]
    shocked_forward = (_log_discount(shocked_tenors, shocked_logs, start)[0]
                       - _log_discount(shocked_tenors, shocked_logs, end)[0]) / (end - start)
    return {"base_continuous_forward_rate": base_forward, "shocked_continuous_forward_rate": shocked_forward,
            "continuous_forward_change_bps": (shocked_forward - base_forward) * 10000, "nodes": rows}


def _swap_terms(params):
    notional = _finite(params.get("notional"), "notional")
    fixed_rate = _finite(params.get("fixed_rate"), "fixed_rate")
    maturity = _finite(params.get("years_to_maturity"), "years_to_maturity")
    frequency = _finite(params.get("payment_frequency"), "payment_frequency")
    if notional <= 0 or maturity <= 0 or frequency not in (1, 2, 4, 12):
        raise ValueError("Use positive notional and maturity, and payment_frequency of 1, 2, 4 or 12.")
    periods = round(maturity * frequency)
    if not 1 <= periods <= 12000 or not math.isclose(maturity * frequency, periods, rel_tol=0, abs_tol=1e-9):
        raise ValueError("Maturity must contain 1 to 12,000 whole payment periods.")
    return notional, fixed_rate, frequency, periods


def vanilla_swap(params):
    notional, fixed_rate, frequency, periods = _swap_terms(params)
    rate = _finite(params.get("discount_rate"), "discount_rate")
    annuity = math.fsum(math.exp(-rate * i / frequency) / frequency for i in range(1, periods + 1))
    floating = -math.expm1(-rate * periods / frequency)
    par = floating / annuity
    pay_fixed = notional * (floating - fixed_rate * annuity)
    return {"pay_fixed_npv": pay_fixed, "receive_fixed_npv": -pay_fixed,
            "par_fixed_rate": par, "fixed_leg_pv01": notional * annuity / 10000}


def dual_curve_swap(params):
    notional, fixed_rate, frequency, periods = _swap_terms(params)
    discount_tenors, discount_logs = _zero_nodes(params, "discount_")
    projection_tenors, projection_logs = _zero_nodes(params, "projection_")
    if periods / frequency > min(discount_tenors[-1], projection_tenors[-1]):
        raise ValueError("Provide both curves through the swap maturity.")

    timings = [i / frequency for i in range(1, periods + 1)]
    discount = [math.exp(_log_discount(discount_tenors, discount_logs, t)[0]) for t in timings]
    projection = [0.0, *(_log_discount(projection_tenors, projection_logs, t)[0] for t in timings)]
    annuity = math.fsum(discount) / frequency
    floating = math.fsum(df * math.expm1(left - right)
                         for df, left, right in zip(discount, projection[:-1], projection[1:]))
    net = notional * (floating - fixed_rate * annuity)
    return {"pay_fixed_npv": net, "receive_fixed_npv": -net, "floating_leg_pv": notional * floating,
            "fixed_leg_pv": notional * fixed_rate * annuity, "par_fixed_rate": floating / annuity,
            "fixed_leg_pv01": notional * annuity / 10000}


def _cashflow_return(schedule):
    terms = [(time, value) for time, value in schedule if value != 0]
    changes = sum((x < 0) != (y < 0) for (_, x), (_, y) in zip(terms, terms[1:]))
    if changes != 1:
        raise ValueError("Nonzero cash flows must have exactly one sign change.")
    base_time = terms[0][0]
    scaled_terms = [(time - base_time, math.log(abs(value)), math.copysign(1, value)) for time, value in terms]

    def npv_sign(log_rate):
        weighted = [(log_value - time * log_rate, sign) for time, log_value, sign in scaled_terms]
        scale = max(value for value, _ in weighted)
        return math.fsum(sign * math.exp(value - scale) for value, sign in weighted)

    low, high = -36.0, 700.0
    low_value, high_value = npv_sign(low), npv_sign(high)
    if low_value == 0:
        return math.expm1(low)
    if high_value == 0:
        return math.expm1(high)
    if (low_value < 0) == (high_value < 0):
        raise ValueError("The return could not be bracketed in the supported numeric range.")
    for _ in range(120):
        middle = (low + high) / 2
        value = npv_sign(middle)
        if value == 0 or high - low < 1e-14:
            return math.expm1(middle)
        if (value < 0) == (low_value < 0):
            low = middle
        else:
            high = middle
    return math.expm1((low + high) / 2)


def periodic_irr(params):
    return {"irr_per_period": _cashflow_return(enumerate(_series(params, "cashflows", 2, 1000)))}


def dated_irr(params):
    cashflows = _series(params, "cashflows", 2, 1000)
    dates = params.get("dates")
    if not isinstance(dates, list) or len(dates) != len(cashflows):
        raise ValueError("Supply one date per cash flow.")
    try:
        parsed = [date.fromisoformat(value) for value in dates]
        if any(point.isoformat() != value for point, value in zip(parsed, dates)):
            raise ValueError
    except (TypeError, ValueError) as error:
        raise ValueError("Dates must be valid YYYY-MM-DD dates.") from error
    ordered = sorted(zip(parsed, cashflows))
    origin = ordered[0][0]
    net_by_day = [((point - origin).days / 365, math.fsum(value for _, value in grouped))
                  for point, grouped in groupby(ordered, key=lambda row: row[0])]
    return {"xirr": _cashflow_return(net_by_day)}


def par_curve_bootstrap(params):
    tenors = _series(params, "tenors", 1, 200)
    par_rates = _series(params, "par_rates", 1, 200)
    frequency = _finite(params.get("payment_frequency"), "payment_frequency")
    if len(tenors) != len(par_rates) or frequency not in (1, 2, 4, 12):
        raise ValueError("Pair each tenor with a par rate and use 1, 2, 4 or 12 payments per year.")
    if not 0 < min(tenors) <= max(tenors) <= 600 / frequency:
        raise ValueError("Tenors must cover 1 to 600 whole payment periods.")
    periods = [round(tenor * frequency) for tenor in tenors]
    if (not periods[0] or any(right <= left for left, right in zip(periods, periods[1:]))
            or any(not math.isclose(tenor * frequency, period, rel_tol=0, abs_tol=1e-9)
                   for tenor, period in zip(tenors, periods))):
        raise ValueError("Tenors must be strictly increasing and fall on whole payment periods.")

    nodes, sum_discounts = [], 0.0
    for period in range(1, periods[-1] + 1):
        upper = bisect_left(periods, period)
        quoted = periods[upper] == period
        rate = par_rates[upper]
        if upper and not quoted:
            weight = (period - periods[upper - 1]) / (periods[upper] - periods[upper - 1])
            rate = (1 - weight) * par_rates[upper - 1] + weight * rate
        coupon = rate / frequency
        if coupon <= -1:
            raise ValueError("Each par rate must imply a coupon greater than -100% per payment period.")
        discount = (1 - coupon * sum_discounts) / (1 + coupon)
        if not math.isfinite(discount) or discount <= 0:
            raise ValueError(f"Par rates imply an invalid discount factor in payment period {period}.")
        tenor = period / frequency
        nodes.append({"tenor": tenor, "par_rate": rate, "discount_factor": discount,
                      "zero_rate": -math.log(discount) / tenor, "quoted": quoted})
        sum_discounts += discount
    return {"node_count": len(nodes), "nodes": nodes}


def vasicek_historical_fit(params):
    rates = _series(params, "short_rates", 5, 10000)
    step = _finite(params.get("step_years"), "step_years")
    if step <= 0:
        raise ValueError("step_years must be positive.")
    previous, next_rates = rates[:-1], rates[1:]
    try:
        persistence, intercept = linear_regression(previous, next_rates)
    except StatisticsError as error:
        raise ValueError("The short-rate series needs variation for a historical fit.") from error
    if not 0 < persistence < 1 - 4 * math.ulp(1.0):
        raise ValueError("The sample does not fit a mean-reverting Vasicek process.")

    log_persistence = math.log(persistence)
    speed = -log_persistence / step
    # Conditional innovation variance uses the maximum likelihood divisor N.
    innovation_variance = math.fsum((y - intercept - persistence * x)**2
                                   for x, y in zip(previous, next_rates)) / len(previous)
    volatility = math.sqrt(innovation_variance * (2 * speed / -math.expm1(2 * log_persistence)))
    return {"mean_reversion_speed": speed, "long_run_rate": intercept / (1 - persistence),
            "annual_volatility": volatility, "observation_count": len(rates)}


def _nelson_siegel_loadings(tenor, decay):
    x = tenor / decay
    if x == 0:
        return 1.0, 0.0
    slope = -math.expm1(-x) / x
    # Avoid cancellation of two terms close to 1 at short maturities.
    curvature = x * (0.5 - x / 3) if x < 1e-6 else slope - math.exp(-x)
    return slope, curvature


def _dot(left, right):
    return math.fsum(x * y for x, y in zip(left, right))


def nelson_siegel_fit(params):
    tenors = _series(params, "tenors", 3, 200)
    yields = _series(params, "zero_rates", 3, 200)
    decay = _finite(params.get("decay_years"), "decay_years")
    target = _finite(params.get("target_tenor"), "target_tenor")
    if (len(tenors) != len(yields) or tenors[0] <= 0
            or any(right <= left for left, right in zip(tenors, tenors[1:]))):
        raise ValueError("Pair the zero rates with positive, strictly increasing tenors.")
    if decay <= 0 or not tenors[0] <= target <= tenors[-1]:
        raise ValueError("Use positive decay_years and a target_tenor inside the observed range.")

    slopes, curvatures = zip(*(_nelson_siegel_loadings(tenor, decay) for tenor in tenors))
    mean_slope, mean_curvature, mean_yield = fmean(slopes), fmean(curvatures), fmean(yields)
    slope_terms = [value - mean_slope for value in slopes]
    curvature_terms = [value - mean_curvature for value in curvatures]
    centered_yields = [value - mean_yield for value in yields]
    slope_energy = _dot(slope_terms, slope_terms)
    if slope_energy <= 1e-24:
        raise ValueError("The selected decay and maturities do not give independent shape factors.")
    projection = _dot(slope_terms, curvature_terms) / slope_energy
    independent_curvature = [c - projection * s for s, c in zip(slope_terms, curvature_terms)]
    curvature_energy = _dot(independent_curvature, independent_curvature)
    if curvature_energy <= 1e-24:
        raise ValueError("The selected decay and maturities do not give independent shape factors.")

    curvature = _dot(independent_curvature, centered_yields) / curvature_energy
    slope = _dot(slope_terms, centered_yields) / slope_energy - projection * curvature
    level = mean_yield - slope * mean_slope - curvature * mean_curvature
    target_slope, target_curvature = _nelson_siegel_loadings(target, decay)
    errors = [(level + slope * s + curvature * c - y)**2 for s, c, y in zip(slopes, curvatures, yields)]
    return {"level": level, "slope": slope, "curvature": curvature, "decay_years": decay,
            "target_tenor": target, "target_zero_rate": level + slope * target_slope + curvature * target_curvature,
            "fit_rmse": math.sqrt(fmean(errors))}


CALCULATORS = {"local/dcf": dcf, "local/historical-risk": historical_risk,
               "local/zero-curve": zero_curve, "local/interest-rate-swap": vanilla_swap,
               "local/par-curve-bootstrap": par_curve_bootstrap,
               "local/vasicek-historical-fit": vasicek_historical_fit,
               "local/nelson-siegel-fit": nelson_siegel_fit, "local/dual-curve-swap": dual_curve_swap,
               "local/curve-forward-rate": curve_forward_rate, "local/irr": periodic_irr,
               "local/xirr": dated_irr, "local/zero-curve-scenario": zero_curve_scenario}
