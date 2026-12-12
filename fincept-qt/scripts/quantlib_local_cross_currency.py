"""Spot-start, non-resetting floating cross-currency swaps on aligned schedules."""

import math

from quantlib_local_analytics import _finite, _series
from quantlib_local_macro_curves import _tenors


def _vector(params, field, tenors):
    values = _series(params, field, 1, 200)
    if len(values) != len(tenors):
        raise ValueError(f"Supply one {field} value per tenor.")
    return values


def _discounts(params, field, tenors):
    values = _vector(params, field, tenors)
    if min(values) <= 0:
        raise ValueError(f"{field} must be positive.")
    return values


def _coupon_fractions(rates, accruals):
    coupons = [rate * accrual for rate, accrual in zip(rates, accruals)]
    if any(not math.isfinite(coupon) or coupon <= -1 for coupon in coupons):
        raise ValueError("Each projected gross accrual factor must be positive and finite.")
    return coupons


def _terms(params):
    spot = _finite(params.get("spot_fx"), "spot_fx")
    if spot <= 0:
        raise ValueError("spot_fx must be positive in domestic currency units per foreign currency unit.")
    tenors = _tenors(params)
    accruals = [end - start for start, end in zip([0.0, *tenors], tenors)]
    domestic = _discounts(params, "domestic_discount_factors", tenors)
    domestic_rates = _vector(params, "domestic_forward_rates", tenors)
    foreign_rates = _vector(params, "foreign_forward_rates", tenors)
    return spot, tenors, accruals, domestic, domestic_rates, foreign_rates


def floating_swap(params):
    """Receive foreign forward coupons plus basis, pay domestic forward coupons."""
    spot, tenors, accruals, domestic, domestic_rates, foreign_rates = _terms(params)
    foreign = _discounts(params, "foreign_discount_factors", tenors)
    foreign_notional = _finite(params.get("foreign_notional"), "foreign_notional")
    basis = _finite(params.get("foreign_basis_bps"), "foreign_basis_bps") / 10000.0
    if foreign_notional <= 0:
        raise ValueError("foreign_notional must be positive.")

    domestic_notional = _finite(spot * foreign_notional, "domestic_notional")
    domestic_coupons = _coupon_fractions(domestic_rates, accruals)
    foreign_coupons = _coupon_fractions([rate + basis for rate in foreign_rates], accruals)
    foreign_base_coupons = _coupon_fractions(foreign_rates, accruals)
    # Spot-equivalent initial principal exchanges cancel on the combined trade.
    domestic_net = math.fsum([domestic[-1], -1, *(df * c for df, c in zip(domestic, domestic_coupons))])
    foreign_net = math.fsum([foreign[-1], -1, *(df * c for df, c in zip(foreign, foreign_coupons))])
    foreign_base = math.fsum([foreign[-1], -1, *(df * c for df, c in zip(foreign, foreign_base_coupons))])
    annuity = math.fsum(df * accrual for df, accrual in zip(foreign, accruals))
    if annuity <= 0 or not math.isfinite(annuity):
        raise ValueError("The foreign annuity is outside the supported numeric range.")
    return {"domestic_npv": domestic_notional * (foreign_net - domestic_net),
            "domestic_leg_net_pv": domestic_notional * domestic_net,
            "foreign_leg_net_pv_in_domestic_currency": domestic_notional * foreign_net,
            "fair_foreign_basis_bps": ((domestic_net - foreign_base) / annuity) * 10000,
            "foreign_basis_pv01_in_domestic_currency": (domestic_notional / 10000) * annuity}


def basis_bootstrap(params):
    """Use a par foreign-leg basis quote for each prefix of the payment schedule."""
    spot, tenors, accruals, domestic, domestic_rates, foreign_rates = _terms(params)
    quotes = _vector(params, "foreign_par_basis_bps", tenors)
    domestic_coupons = _coupon_fractions(domestic_rates, accruals)
    foreign_coupons = _coupon_fractions(foreign_rates, accruals)
    rows = []
    domestic_pv_coupons = foreign_pv_coupons = foreign_pv_accruals = 0.0
    for tenor, accrual, df_dom, coupon_dom, coupon_for, quote in zip(
            tenors, accruals, domestic, domestic_coupons, foreign_coupons, quotes):
        basis = quote / 10000
        gross_foreign = math.fsum([1, coupon_for, basis * accrual])
        if gross_foreign <= 0 or not math.isfinite(gross_foreign):
            raise ValueError("Each projected gross accrual factor including basis must be positive and finite.")

        # Each instrument uses its own par basis across its entire foreign coupon leg.
        domestic_pv_coupons += coupon_dom * df_dom
        remaining_pv = math.fsum([df_dom, domestic_pv_coupons, -foreign_pv_coupons, -basis * foreign_pv_accruals])
        df_for = remaining_pv / gross_foreign
        if not math.isfinite(df_for) or df_for <= 0:
            raise ValueError(f"Basis quotes imply a nonpositive foreign discount factor at tenor {tenor:g} "
                             "or exceed the supported numeric range.")
        log_foreign = math.log(df_for)
        implied_fx = math.exp(math.fsum([math.log(spot), log_foreign, -math.log(df_dom)]))
        rows.append({"tenor": tenor, "quoted_foreign_basis_bps": quote,
                     "foreign_discount_factor": df_for,
                     "foreign_continuous_zero_rate": _finite(-log_foreign / tenor, "foreign zero rate"),
                     "implied_fx_forward": implied_fx})
        foreign_pv_coupons += df_for * coupon_for
        foreign_pv_accruals += df_for * accrual
    return {"node_count": len(rows), "nodes": rows}


CALCULATORS = {"local/cross-currency-floating-swap": floating_swap,
               "local/cross-currency-basis-bootstrap": basis_bootstrap}
