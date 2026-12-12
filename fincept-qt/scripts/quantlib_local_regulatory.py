"""Capital and liquidity scenarios using supplied regulatory inputs."""

import math

from quantlib_local_analytics import _finite, _series


def capital_stress_projection(params):
    capital = _finite(params.get("initial_capital"), "initial_capital")
    rwa = _finite(params.get("initial_rwa"), "initial_rwa")
    net_flows = _series(params, "net_capital_flows", 1, 120)
    rwa_changes = _series(params, "rwa_changes", 1, 120)
    if rwa <= 0:
        raise ValueError("initial_rwa must be positive.")
    if len(net_flows) != len(rwa_changes):
        raise ValueError("net_capital_flows and rwa_changes must cover the same number of periods.")

    initial_ratio = _finite(capital / rwa, "initial capital ratio")
    projection = []
    for period, (flow, rwa_change) in enumerate(zip(net_flows, rwa_changes), start=1):
        capital = _finite(capital + flow, f"capital in period {period}")
        rwa = _finite(rwa + rwa_change, f"RWA in period {period}")
        if rwa <= 0:
            raise ValueError(f"RWA must stay positive in period {period}.")
        projection.append({"period": period, "capital": capital, "risk_weighted_assets": rwa,
                           "capital_ratio": _finite(capital / rwa, f"capital ratio in period {period}")})

    minimum = min(projection, key=lambda row: row["capital_ratio"])
    return {"initial_capital_ratio": initial_ratio, "final_capital_ratio": projection[-1]["capital_ratio"],
            "minimum_projected_capital_ratio": minimum["capital_ratio"],
            "minimum_projected_period": minimum["period"], "projection": projection}


def _funding_ratio(params, numerator_name, denominator_name, ratio_name):
    numerator = _finite(params.get(numerator_name), numerator_name)
    denominator = _finite(params.get(denominator_name), denominator_name)
    if numerator < 0:
        raise ValueError(f"{numerator_name} must be nonnegative.")
    if denominator <= 0:
        raise ValueError(f"{denominator_name} must be positive.")
    return {ratio_name: _finite(numerator / denominator, ratio_name),
            numerator_name: numerator, denominator_name: denominator}


def liquidity_coverage_ratio(params):
    return _funding_ratio(params, "adjusted_hqla", "net_cash_outflows_30d", "liquidity_coverage_ratio")


def net_stable_funding_ratio(params):
    return _funding_ratio(params, "available_stable_funding", "required_stable_funding",
                          "net_stable_funding_ratio")


def lifetime_ecl_scenario(params):
    """Estimate one scenario using unconditional period PDs and end-of-period losses."""
    periods = _series(params, "period_end_years", 1, 600)
    probabilities = _series(params, "marginal_default_probabilities", 1, 600)
    exposures = _series(params, "exposures_at_default", 1, 600)
    lgd = _finite(params.get("loss_given_default"), "loss_given_default")
    interest = _finite(params.get("effective_interest_rate"), "effective_interest_rate")
    if not len(periods) == len(probabilities) == len(exposures):
        raise ValueError("Period ends, default probabilities and exposures must cover the same number of periods.")
    if periods[0] <= 0 or any(right <= left for left, right in zip(periods, periods[1:])):
        raise ValueError("period_end_years must be positive and strictly increasing.")
    if any(not 0 <= probability <= 1 for probability in probabilities):
        raise ValueError("Each marginal default probability must be in [0, 1].")
    cumulative_pd = math.fsum(probabilities)
    if cumulative_pd > 1:
        raise ValueError("Marginal default probabilities must be in [0, 1] and sum to at most 1.")
    if any(exposure < 0 for exposure in exposures):
        raise ValueError("exposures_at_default must be nonnegative.")
    if not 0 <= lgd <= 1:
        raise ValueError("loss_given_default must be in [0, 1].")
    if interest <= -1:
        raise ValueError("effective_interest_rate must exceed -1.")

    log_rate = math.log1p(interest)
    rows = []
    for years, probability, exposure in zip(periods, probabilities, exposures):
        expected_loss = (probability * lgd) * exposure
        discounted = expected_loss * math.exp(-years * log_rate) if expected_loss else 0.0
        rows.append({"period_end_years": years, "marginal_default_probability": probability,
                     "exposure_at_default": exposure, "expected_loss": expected_loss,
                     "discounted_expected_loss": _finite(discounted, "discounted expected loss")})

    return {"lifetime_expected_credit_loss": math.fsum(row["discounted_expected_loss"] for row in rows),
            "undiscounted_expected_loss": math.fsum(row["expected_loss"] for row in rows),
            "cumulative_default_probability": cumulative_pd, "loss_schedule": rows}


CALCULATORS = {
    "local/capital-stress-projection": capital_stress_projection,
    "local/liquidity-coverage-ratio": liquidity_coverage_ratio,
    "local/net-stable-funding-ratio": net_stable_funding_ratio,
    "local/lifetime-ecl-scenario": lifetime_ecl_scenario,
}
