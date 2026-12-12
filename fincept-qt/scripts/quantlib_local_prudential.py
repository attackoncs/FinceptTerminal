"""Selected Basel and IFRS 9 calculations using preclassified input data."""

import math

from quantlib_local_analytics import _finite
from quantlib_local_ifrs9 import stage_assessment


def _number(params, field, minimum=None, default=None):
    value = _finite(params.get(field, default), field)
    if minimum is not None and value < minimum:
        raise ValueError(f"{field} must be at least {minimum}.")
    return value


def operational_risk(params):
    bi = _number(params, "business_indicator_eur_bn", 0)
    use_ilm = params.get("apply_internal_loss_multiplier")
    if type(use_ilm) is not bool:
        raise ValueError("apply_internal_loss_multiplier must be true or false under the applicable rules.")
    bic = 0.12 * min(bi, 1) + 0.15 * min(max(bi - 1, 0), 29) + 0.18 * max(bi - 30, 0)
    loss_component = 15 * _number(params, "average_annual_operational_losses_eur_bn", 0) if use_ilm else 0
    if use_ilm and bic <= 0:
        raise ValueError("A positive business indicator is required to apply the internal loss multiplier.")
    ilm = math.log(math.e - 1 + (loss_component / bic)**0.8) if use_ilm else 1.0
    capital = bic * ilm
    return {"business_indicator_component_eur_bn": bic, "internal_loss_multiplier": ilm,
            "operational_capital_eur_bn": capital, "operational_rwa_eur_bn": 12.5 * capital}


def saccr_ead(params):
    value = _number(params, "net_market_value")
    collateral = _number(params, "haircut_net_collateral")
    add_on = _number(params, "aggregate_add_on", 0)
    margined = params.get("margined")
    if type(margined) is not bool:
        raise ValueError("margined must be true or false.")
    surplus = value - collateral
    replacement = max(surplus, 0)
    if margined:
        threshold = _number(params, "threshold", 0)
        minimum = _number(params, "minimum_transfer_amount", 0)
        nica = _number(params, "nica")
        replacement = max(replacement, threshold + minimum - nica)
    multiplier = (0.05 + 0.95 * math.exp((surplus / add_on) / 1.9)) if add_on > 0 and surplus < 0 else 1
    future = multiplier * add_on
    uncapped = 1.4 * (replacement + future)
    ead = min(uncapped, _number(params, "unmargined_ead", 0)) if margined else uncapped
    return {"replacement_cost": replacement, "pfe_multiplier": multiplier, "potential_future_exposure": future,
            "uncapped_exposure_at_default": uncapped, "exposure_at_default": ead}


def _scenario_loss(scenario, stage, log_rate):
    if not isinstance(scenario, dict) or not isinstance(scenario.get("losses"), list):
        raise ValueError("Every scenario must specify a weight and a losses array.")
    if len(scenario["losses"]) > 500:
        raise ValueError("Use up to 500 default events per scenario.")
    weight = _number(scenario, "weight", 0)
    payments, probabilities = [], []
    for row in scenario["losses"]:
        if not isinstance(row, dict):
            raise ValueError("Each loss must be an object.")
        default = _number(row, "default_year", 0)
        loss_time = _number(row, "loss_year", default)
        pd = _number(row, "marginal_default_probability", 0)
        shortfall = _number(row, "cash_shortfall", 0)
        probabilities.append(pd)
        if (stage != 1 or default <= 1) and pd > 0 and shortfall > 0:
            payments.append(pd * shortfall * math.exp(-loss_time * log_rate))
    if math.fsum(probabilities) > 1 + 1e-12:
        raise ValueError("Unconditional default probabilities in each scenario must sum to at most one.")
    return weight, _finite(math.fsum(payments), "scenario loss")


def weighted_ecl(params):
    evidence = params.get("stage_assessment")
    assessment = None
    if evidence in (None, {}):
        stage = _number(params, "stage")
    else:
        if not isinstance(evidence, dict):
            raise ValueError("stage_assessment must be an object.")
        assessment = stage_assessment(evidence)
        stage = assessment["stage"]
        if stage is None:
            raise ValueError(f"Stage assessment requires review: {assessment['reason']}.")
        if params.get("stage") is not None and _number(params, "stage") != stage:
            raise ValueError("Enter an explicit stage or matching stage assessment evidence.")
    rate = _number(params, "effective_interest_rate")
    scenarios = params.get("scenarios")
    if stage not in (1, 2, 3) or rate <= -1 or not isinstance(scenarios, list) or not 1 <= len(scenarios) <= 50:
        raise ValueError("Supply stage 1, 2 or 3, a rate above -100%, and 1 to 50 scenarios.")
    rows = [_scenario_loss(scenario, stage, math.log1p(rate)) for scenario in scenarios]
    if not math.isclose(math.fsum(weight for weight, _ in rows), 1, rel_tol=0, abs_tol=1e-10):
        raise ValueError("Scenario weights must sum to one.")
    return {"expected_credit_loss": math.fsum(weight * loss for weight, loss in rows),
            "scenarios": [{"weight": weight, "discounted_expected_loss": loss} for weight, loss in rows],
            **({"stage_assessment": assessment} if assessment else {})}


CALCULATORS = {"local/basel-operational-rwa": operational_risk, "local/basel-saccr-ead": saccr_ead,
               "local/ifrs9-weighted-ecl": weighted_ecl}
