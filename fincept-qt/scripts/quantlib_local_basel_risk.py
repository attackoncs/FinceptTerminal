"""Basel CRE52 linear derivative netting sets and OPE25 operational risk."""

import math
import re

from quantlib_local_analytics import _finite, _series


_SA_CCR_ALPHA = 1.4
_PFE_MULTIPLIER_FLOOR = 0.05
_TEN_BUSINESS_DAYS = 10 / 250
_IR_SUPERVISORY_FACTOR = 0.005
_FX_SUPERVISORY_FACTOR = 0.04
_BUCKETS = ("under_1_year", "1_to_5_years", "over_5_years")
_SUPPORTED_INSTRUMENTS = {"fx": ("fx_forward",), "interest_rate": ("fixed_float_swap", "fra")}


def _currency(value, field):
    if not isinstance(value, str) or not re.fullmatch(r"[A-Za-z]{3}", value):
        raise ValueError(f"{field} must be a three-letter currency code.")
    return value.upper()


def _fx_key(pair, direction):
    if not isinstance(pair, str) or not re.fullmatch(r"[A-Za-z]{3}/[A-Za-z]{3}", pair):
        raise ValueError("currency_pair must use the format AAA/BBB.")
    left, right = pair.upper().split("/")
    if left == right:
        raise ValueError("currency_pair must contain two different currencies.")
    # For linear forwards, opposite pair order reverses the supervisory delta.
    return (pair.upper(), direction) if left < right else (f"{right}/{left}", -direction)


def _interest_rate_terms(trade, maturity):
    start = _finite(trade.get("start_years"), "start_years")
    end = _finite(trade.get("end_years"), "end_years")
    if not 0 <= start < end or not start <= maturity <= end:
        raise ValueError("Interest-rate trades require 0 <= start_years < end_years and "
                         "maturity_years between the start and end dates.")
    duration = math.exp(-0.05 * start) * -math.expm1(-0.05 * (end - start)) / 0.05
    bucket = _BUCKETS[0 if end < 1 else 1 if end <= 5 else 2]
    return _currency(trade.get("currency"), "currency"), max(duration, _TEN_BUSINESS_DAYS), bucket


def _trade_detail(trade, number):
    if not isinstance(trade, dict):
        raise ValueError("Each trade must be an object.")
    asset = trade.get("asset_class")
    if asset not in ("fx", "interest_rate"):
        raise ValueError("asset_class must be fx or interest_rate.")
    if trade.get("instrument_type", _SUPPORTED_INSTRUMENTS[asset][0]) not in _SUPPORTED_INSTRUMENTS[asset]:
        raise ValueError("Unsupported instrument_type. Use a linear FX forward, fixed–float rate swap, or FRA.")
    direction = _finite(trade.get("direction"), "direction")
    notional = _finite(trade.get("notional"), "notional")
    maturity = _finite(trade.get("maturity_years"), "maturity_years")
    market_value = _finite(trade.get("market_value"), "market_value")
    if direction not in (-1, 1):
        raise ValueError("direction must be +1 or -1.")
    if notional <= 0 or maturity <= 0:
        raise ValueError("notional and maturity_years must be positive.")
    maturity_factor = math.sqrt(min(1, max(maturity, _TEN_BUSINESS_DAYS)))
    if asset == "fx":
        key, delta = _fx_key(trade.get("currency_pair"), direction)
        duration, bucket = 1.0, None
    else:
        key, duration, bucket = _interest_rate_terms(trade, maturity)
        delta = direction
    adjusted_notional = _finite(notional * duration, "adjusted notional")
    return {"trade": number, "asset_class": asset, "hedging_set": key, "bucket": bucket,
            "supervisory_duration": duration if bucket else None, "adjusted_notional": adjusted_notional,
            "maturity_factor": maturity_factor, "supervisory_delta": delta,
            "effective_notional": delta * adjusted_notional * maturity_factor, "market_value": market_value}


def _ir_effective_notional(buckets, cross_bucket_offsets):
    if not cross_bucket_offsets:
        return math.fsum(map(abs, buckets))
    scale = max(map(abs, buckets))
    if scale == 0:
        return 0.0
    a, b, c = (value / scale for value in buckets)
    return scale * math.sqrt(math.fsum((a*a, b*b, c*c, 1.4*a*b, 1.4*b*c, 0.6*a*c)))


def _hedging_sets(trades, cross_bucket_offsets):
    groups = {}
    for trade in trades:
        key = (trade["asset_class"], trade["hedging_set"])
        groups.setdefault(key, {}).setdefault(trade["bucket"], []).append(trade["effective_notional"])

    rows = []
    for (asset, key), group in sorted(groups.items()):
        if asset == "fx":
            amount = math.fsum(group[None])
            addon = abs(amount) * _FX_SUPERVISORY_FACTOR
            row = {"effective_notional": amount}
        else:
            bucket_values = [math.fsum(group.get(bucket, ())) for bucket in _BUCKETS]
            amount = _ir_effective_notional(bucket_values, cross_bucket_offsets)
            addon = amount * _IR_SUPERVISORY_FACTOR
            row = {"effective_notional": amount, **dict(zip(_BUCKETS, bucket_values))}
        rows.append({"asset_class": asset, "hedging_set": key, **row, "add_on": addon})
    return rows


def _netting_set_exposure(trades, value, collateral, cross_bucket_offsets, replacement_floor=0):
    sets = _hedging_sets(trades, cross_bucket_offsets)
    fx = math.fsum(row["add_on"] for row in sets if row["asset_class"] == "fx")
    ir = math.fsum(row["add_on"] for row in sets if row["asset_class"] == "interest_rate")
    aggregate_add_on = fx + ir
    net_value = _finite(value - collateral, "net market value after collateral")
    replacement_cost = max(net_value, replacement_floor, 0.0)
    multiplier = 1.0
    if net_value < 0 and aggregate_add_on > 0:
        exponent = (net_value / aggregate_add_on) / (2 * (1 - _PFE_MULTIPLIER_FLOOR))
        multiplier = _PFE_MULTIPLIER_FLOOR + (1 - _PFE_MULTIPLIER_FLOOR) * math.exp(exponent)
    pfe = aggregate_add_on * multiplier
    return {"collateral": collateral, "replacement_cost": replacement_cost, "fx_add_on": fx, "interest_rate_add_on": ir,
            "aggregate_add_on": aggregate_add_on, "pfe_multiplier": multiplier,
            "potential_future_exposure": pfe, "alpha": _SA_CCR_ALPHA,
            "ead": _finite(_SA_CCR_ALPHA * (replacement_cost + pfe), "EAD"),
            "hedging_sets": sets, "trade_details": trades}


def _margined_exposure(params, trades, value, cross_bucket_offsets):
    if "collateral" in params:
        raise ValueError("For a margined set supply NICA and variation margin instead of top-level collateral.")
    margin = params.get("margin")
    if not isinstance(margin, dict):
        raise ValueError("Supply a margin object for one eligible bilateral variation margin agreement.")
    mpor = _finite(margin.get("effective_mpor_business_days"), "effective_mpor_business_days")
    minimum_mpor = 20 if len(trades) > 5000 else 10
    if mpor < minimum_mpor or not mpor.is_integer():
        raise ValueError(f"effective_mpor_business_days must be at least {minimum_mpor} whole business days, "
                         "and meet any higher applicable floor.")
    threshold = _finite(margin.get("threshold"), "threshold")
    mta = _finite(margin.get("minimum_transfer_amount"), "minimum_transfer_amount")
    if threshold < 0 or mta < 0:
        raise ValueError("threshold and minimum_transfer_amount must be nonnegative.")
    nica = _finite(margin.get("nica"), "nica")
    vm = _finite(margin.get("variation_margin"), "variation_margin")
    cap_collateral = _finite(margin.get("unmargined_collateral"), "unmargined_collateral")
    collateral = _finite(nica + vm, "margined collateral")
    replacement_floor = _finite(math.fsum((threshold, mta, -nica)), "margined replacement cost floor")
    factor = 1.5 * math.sqrt(mpor / 250)
    adjusted = [{**trade, "maturity_factor": factor,
                 "effective_notional": _finite(trade["supervisory_delta"] * trade["adjusted_notional"] * factor,
                                               "margined effective notional")} for trade in trades]
    margined = _netting_set_exposure(adjusted, value, collateral, cross_bucket_offsets, replacement_floor)
    cap = _netting_set_exposure(trades, value, cap_collateral, cross_bucket_offsets)["ead"]
    uncapped = margined["ead"]
    return {**margined, "effective_mpor_business_days": mpor, "uncapped_margined_ead": uncapped,
            "unmargined_ead_cap": cap, "ead_cap_applied": cap < uncapped, "ead": min(cap, uncapped)}


def basel_saccr(params):
    """Calculate one legally eligible netting set of supported linear trades.

    All notionals and values must already be in reporting currency. FX notionals
    are adjusted values per CRE52.35. Collateral, NICA and VM are supplied net
    of applicable haircuts, signed positive when held. For a margined set,
    report collateral eligible under the unmargined cap separately, using the
    corresponding haircuts. Day conversion uses 250 business days per year.
    """
    currency = _currency(params.get("reporting_currency"), "reporting_currency")
    mode = params.get("margining", "unmargined")
    if mode not in ("unmargined", "margined"):
        raise ValueError("margining must be unmargined or margined.")
    cross_bucket_offsets = params.get("recognize_interest_rate_bucket_offsets", True)
    if type(cross_bucket_offsets) is not bool:
        raise ValueError("recognize_interest_rate_bucket_offsets must be true or false.")
    input_trades = params.get("trades")
    if not isinstance(input_trades, list) or not 1 <= len(input_trades) <= 10_000:
        raise ValueError("trades must contain 1 to 10000 trades from one netting set.")
    trades = []
    for number, trade in enumerate(input_trades, 1):
        try:
            trades.append(_trade_detail(trade, number))
        except ValueError as error:
            raise ValueError(f"Trade {number}: {error}") from error
    value = math.fsum(trade["market_value"] for trade in trades)
    if mode == "margined":
        exposure = _margined_exposure(params, trades, value, cross_bucket_offsets)
    else:
        if "margin" in params:
            raise ValueError("An unmargined set uses top-level collateral without a margin object.")
        collateral = _finite(params.get("collateral", 0), "collateral")
        exposure = _netting_set_exposure(trades, value, collateral, cross_bucket_offsets)
    return {"reporting_currency": currency, "margining": mode, "net_market_value": value, **exposure}


def basel_saccr_margined(params):
    if params.get("margining", "margined") != "margined":
        raise ValueError("The margined calculator requires margining=margined.")
    return basel_saccr({**params, "margining": "margined"})


def basel_operational_sma(params):
    """Apply OPE25 to a preclassified BI and eligible annual net losses in EUR billions."""
    bi = _finite(params.get("business_indicator_eur_bn"), "business_indicator_eur_bn")
    if bi < 0:
        raise ValueError("business_indicator_eur_bn must be nonnegative.")
    bic = 0.12 * min(bi, 1.0) + 0.15 * min(max(bi - 1.0, 0.0), 29.0) + 0.18 * max(bi - 30.0, 0.0)
    mode = params.get("ilm_mode")
    if mode not in ("fixed_one", "loss_based"):
        raise ValueError("ilm_mode must be fixed_one or loss_based, according to the applicable supervision.")
    loss_component = None
    ilm = 1.0
    if mode == "loss_based":
        if bic == 0:
            raise ValueError("The loss-based ILM requires a positive Business Indicator Component.")
        losses = _series(params, "annual_net_losses_eur_bn", 10, 10)
        loss_component = _finite(math.fsum(value / 10 for value in losses) * 15, "loss component")
        if loss_component < 0:
            raise ValueError("The ten-year average of eligible net losses must be nonnegative.")
        if loss_component == 0:
            ilm = math.log(math.e - 1)
        else:
            # Evaluate log(e - 1 + (LC/BIC)^0.8) without overflowing LC/BIC.
            log_base = math.log(math.e - 1)
            log_ratio = 0.8 * (math.log(loss_component) - math.log(bic))
            high, low = max(log_base, log_ratio), min(log_base, log_ratio)
            ilm = high + math.log1p(math.exp(low - high))
    capital = bic * ilm
    return {"business_indicator_eur_bn": bi, "bic_eur_bn": bic, "loss_component_eur_bn": loss_component,
            "ilm_mode": mode, "ilm": ilm, "operational_risk_capital_eur_bn": capital,
            "operational_risk_rwa_eur_bn": _finite(12.5 * capital, "operational risk RWA")}


BASEL_RISK_CALCULATORS = {
    "local/basel-saccr": basel_saccr,
    "local/basel-saccr-margined": basel_saccr_margined,
    "local/basel-operational-sma": basel_operational_sma,
}
