from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from quantlib_local_regulatory import CALCULATORS


def test_capital_stress_projects_balances_and_finds_the_worst_period():
    result = CALCULATORS["local/capital-stress-projection"]({
        "initial_capital": 120, "initial_rwa": 1000,
        "net_capital_flows": [-15, -10, 5], "rwa_changes": [50, 50, -25],
    })
    assert result["initial_capital_ratio"] == pytest.approx(0.12)
    assert result["minimum_projected_capital_ratio"] == pytest.approx(95 / 1100)
    assert result["minimum_projected_period"] == 2
    assert result["final_capital_ratio"] == pytest.approx(100 / 1075)
    assert [period["capital"] for period in result["projection"]] == [105, 95, 100]
    assert [period["risk_weighted_assets"] for period in result["projection"]] == [1050, 1100, 1075]


def test_capital_stress_checks_period_alignment_and_rwa_but_allows_negative_capital():
    calculate = CALCULATORS["local/capital-stress-projection"]
    inputs = {"initial_capital": 10, "initial_rwa": 100, "net_capital_flows": [-20], "rwa_changes": [0]}
    assert calculate(inputs)["final_capital_ratio"] == pytest.approx(-0.1)
    with pytest.raises(ValueError, match="same number of periods"):
        calculate({**inputs, "rwa_changes": [0, 0]})
    with pytest.raises(ValueError, match="RWA must stay positive in period 1"):
        calculate({**inputs, "rwa_changes": [-100]})
    with pytest.raises(ValueError, match="initial_rwa must be positive"):
        calculate({**inputs, "initial_rwa": 0})


@pytest.mark.parametrize("endpoint,numerator,denominator,ratio", [
    ("local/liquidity-coverage-ratio", "adjusted_hqla", "net_cash_outflows_30d", "liquidity_coverage_ratio"),
    ("local/net-stable-funding-ratio", "available_stable_funding", "required_stable_funding",
     "net_stable_funding_ratio"),
])
def test_liquidity_ratios_are_decimal_quotients_of_input_balances(endpoint, numerator, denominator, ratio):
    calculate = CALCULATORS[endpoint]
    assert calculate({numerator: 120, denominator: 100})[ratio] == pytest.approx(1.2)
    assert calculate({numerator: 0, denominator: 100})[ratio] == 0
    with pytest.raises(ValueError, match=denominator):
        calculate({numerator: 120, denominator: 0})
    with pytest.raises(ValueError, match=numerator):
        calculate({numerator: -1, denominator: 100})
    with pytest.raises(ValueError, match=numerator):
        calculate({numerator: True, denominator: 100})


def test_lifetime_ecl_uses_period_specific_amortizing_exposure_and_year_fractions():
    result = CALCULATORS["local/lifetime-ecl-scenario"]({
        "period_end_years": [0.5, 1, 2], "marginal_default_probabilities": [0.02, 0.03, 0.04],
        "exposures_at_default": [1000, 700, 400], "loss_given_default": 0.4, "effective_interest_rate": 0.05,
    })
    unrecovered = [8, 8.4, 6.4]
    assert result["undiscounted_expected_loss"] == pytest.approx(sum(unrecovered))
    assert result["lifetime_expected_credit_loss"] == pytest.approx(
        unrecovered[0] / (1.05 ** 0.5) + unrecovered[1] / 1.05 + unrecovered[2] / 1.05**2
    )
    assert result["cumulative_default_probability"] == pytest.approx(0.09)
    assert result["loss_schedule"][2]["discounted_expected_loss"] == pytest.approx(6.4 / 1.05**2)


def test_lifetime_ecl_rejects_conflicting_schedules_and_invalid_probabilities():
    calculate = CALCULATORS["local/lifetime-ecl-scenario"]
    inputs = {"period_end_years": [1, 2], "marginal_default_probabilities": [0.2, 0.2],
              "exposures_at_default": [200, 100], "loss_given_default": 0.5, "effective_interest_rate": -0.02}
    assert calculate(inputs)["lifetime_expected_credit_loss"] > 30
    zero_loss = calculate({**inputs, "marginal_default_probabilities": [0, 1], "exposures_at_default": [200, 0]})
    assert zero_loss["lifetime_expected_credit_loss"] == 0
    assert zero_loss["cumulative_default_probability"] == 1
    with pytest.raises(ValueError, match="sum to at most 1"):
        calculate({**inputs, "marginal_default_probabilities": [0.8, 0.4]})
    with pytest.raises(ValueError, match="Each marginal default probability"):
        calculate({**inputs, "marginal_default_probabilities": [0.2, -0.2]})
    with pytest.raises(ValueError, match="strictly increasing"):
        calculate({**inputs, "period_end_years": [1, 1]})
    with pytest.raises(ValueError, match="same number of periods"):
        calculate({**inputs, "exposures_at_default": [200]})
    with pytest.raises(ValueError, match="exposures_at_default"):
        calculate({**inputs, "exposures_at_default": [200, -100]})
    with pytest.raises(ValueError, match="loss_given_default"):
        calculate({**inputs, "loss_given_default": 1.01})
    with pytest.raises(ValueError, match="effective_interest_rate"):
        calculate({**inputs, "effective_interest_rate": -1})
