"""Curve construction using supplied market quotes and aligned settlement dates."""

import math

from quantlib_local_analytics import _finite, _log_discount, _series


def _tenors(params):
    tenors = _series(params, "tenors", 1, 200)
    if tenors[0] <= 0 or any(right <= left for left, right in zip(tenors, tenors[1:])):
        raise ValueError("tenors must be positive and strictly increasing.")
    return tenors


def _fx_inputs(params):
    spot = _finite(params.get("spot_fx"), "spot_fx")
    tenors = _tenors(params)
    discounts = _series(params, "domestic_discount_factors", 1, 200)
    forwards = _series(params, "fx_forwards", 1, 200)
    if (len(tenors) != len(discounts) or len(tenors) != len(forwards)
            or min(spot, *discounts, *forwards) <= 0):
        raise ValueError("Use positive spot, discount factors and FX forwards, with one quote of each per tenor.")
    return spot, tenors, discounts, forwards


def fx_curve(params):
    spot, tenors, discounts, forwards = _fx_inputs(params)
    nodes = []
    for tenor, discount, forward in zip(tenors, discounts, forwards):
        log_foreign_discount = math.log(discount) + math.log(forward) - math.log(spot)
        nodes.append({"tenor": tenor, "foreign_discount_factor": math.exp(log_foreign_discount),
                      "foreign_continuous_zero_rate": _finite(-log_foreign_discount / tenor, "foreign zero rate")})
    return {"node_count": len(nodes), "nodes": nodes}


def cross_currency_swap(params):
    spot, tenors, discounts, forwards = _fx_inputs(params)
    foreign_notional = _finite(params.get("foreign_notional"), "foreign_notional")
    foreign_coupon = _finite(params.get("foreign_coupon_rate"), "foreign_coupon_rate")
    domestic_coupon = _finite(params.get("domestic_coupon_rate"), "domestic_coupon_rate")
    if foreign_notional <= 0:
        raise ValueError("foreign_notional must be positive.")
    accruals = [right - left for left, right in zip([0.0, *tenors], tenors)]
    domestic_notional = spot * foreign_notional
    domestic_annuity = math.fsum(dt * df for dt, df in zip(accruals, discounts))
    foreign_annuity = math.fsum(dt * df * fx for dt, df, fx in zip(accruals, discounts, forwards))
    foreign_pv = foreign_notional * (foreign_coupon * foreign_annuity + discounts[-1] * forwards[-1])
    domestic_pv = domestic_notional * (domestic_coupon * domestic_annuity + discounts[-1])
    return {"domestic_npv": foreign_pv - domestic_pv, "foreign_leg_pv_in_domestic_currency": foreign_pv,
            "domestic_leg_pv": domestic_pv,
            "par_domestic_coupon_rate": (foreign_pv / domestic_notional - discounts[-1]) / domestic_annuity}


def inflation_curve(params):
    base = _finite(params.get("base_cpi"), "base_cpi")
    tenors = _tenors(params)
    rates = _series(params, "inflation_swap_rates", 1, 200)
    target = _finite(params.get("target_tenor"), "target_tenor")
    if base <= 0 or len(tenors) != len(rates) or min(rates) <= -1:
        raise ValueError("Use positive base CPI and one annual-compounded inflation quote above -100% per tenor.")
    if not 0 < target <= tenors[-1]:
        raise ValueError("target_tenor must be positive and within the quoted curve.")
    log_growth = [0.0, *(_finite(t * math.log1p(r), "log CPI growth") for t, r in zip(tenors, rates))]
    target_growth, _ = _log_discount([0.0, *tenors], log_growth, target)
    return {"projected_cpi": base * math.exp(target_growth), "annual_inflation_rate": math.expm1(target_growth / target),
            "nodes": [{"tenor": t, "annual_inflation_rate": r,
                       "projected_cpi": _finite(base * math.exp(g), "projected CPI")}
                      for t, r, g in zip(tenors, rates, log_growth[1:])]}


CALCULATORS = {"local/fx-implied-discount-curve": fx_curve, "local/cross-currency-fixed-swap": cross_currency_swap,
               "local/zero-coupon-inflation-curve": inflation_curve}
