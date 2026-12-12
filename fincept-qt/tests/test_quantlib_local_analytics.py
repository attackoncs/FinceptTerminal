from pathlib import Path
import math
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from quantlib_local_analytics import CALCULATORS, dcf, historical_risk, vanilla_swap, zero_curve


def test_dcf_uses_end_of_year_discounting():
    result = dcf({"cash_flows": [100], "discount_rate": 0.10, "terminal_growth": 0, "net_debt": 50})
    assert result["enterprise_value"] == pytest.approx(1000)
    assert result["equity_value"] == pytest.approx(950)


def test_dcf_rejects_invalid_terminal_growth():
    with pytest.raises(ValueError, match="discount_rate"):
        dcf({"cash_flows": [100], "discount_rate": 0.1, "terminal_growth": 0.1})


def test_historical_risk_preserves_input_order_for_drawdown_and_uses_loss_tail():
    result = historical_risk({"returns": [0.10, -0.10, 0.05, -0.20], "confidence": 0.75,
                              "periods_per_year": 4})
    assert result["historical_expected_shortfall"] == pytest.approx(0.20)
    assert result["historical_var"] == pytest.approx(0.125)
    assert result["max_drawdown"] == pytest.approx(0.244)


def test_historical_risk_rejects_returns_below_total_loss():
    with pytest.raises(ValueError, match="returns"):
        historical_risk({"returns": [0, -1.1], "confidence": 0.95, "periods_per_year": 252})


def test_zero_curve_interpolates_log_discount_factors():
    result = zero_curve({"tenors": [1, 3], "zero_rates": [0.02, 0.04], "target_tenor": 2})
    assert result["zero_rate"] == pytest.approx(0.035)
    assert result["discount_factor"] == pytest.approx(0.9323938199059483)
    assert result["segment_forward_rate"] == pytest.approx(0.05)


def test_swap_is_at_par_using_its_calculated_fixed_rate():
    inputs = {"notional": 1000000, "fixed_rate": 0.04, "years_to_maturity": 5,
              "payment_frequency": 2, "discount_rate": 0.04}
    par_rate = vanilla_swap(inputs)["par_fixed_rate"]
    assert par_rate == pytest.approx(0.04040268005351162)
    result = vanilla_swap({**inputs, "fixed_rate": par_rate})
    assert result["pay_fixed_npv"] == pytest.approx(0, abs=1e-8)
    assert result["receive_fixed_npv"] == pytest.approx(0, abs=1e-8)


def test_par_curve_recovers_discounts_and_reprices_input_quotes():
    curve = CALCULATORS["local/par-curve-bootstrap"](
        {"tenors": [1, 3], "par_rates": [0.02, 0.04], "payment_frequency": 1})
    nodes = curve["nodes"]
    discounts = [node["discount_factor"] for node in nodes]
    assert discounts[0] == pytest.approx(1 / 1.02)
    assert discounts[1] == pytest.approx((1 - 0.03 * discounts[0]) / 1.03)
    assert discounts[2] + 0.04 * sum(discounts) == pytest.approx(1)
    assert [node["quoted"] for node in nodes] == [True, False, True]


def test_par_curve_accepts_negative_rates_and_rejects_inconsistent_quotes():
    bootstrap = CALCULATORS["local/par-curve-bootstrap"]
    inputs = {"tenors": [0.5, 1], "par_rates": [-0.02, -0.01], "payment_frequency": 2}
    assert bootstrap(inputs)["nodes"][0]["discount_factor"] == pytest.approx(1 / 0.99)
    with pytest.raises(ValueError, match="discount factor"):
        bootstrap({**inputs, "par_rates": [0.02, 5.0]})
    with pytest.raises(ValueError, match="payment periods"):
        bootstrap({**inputs, "tenors": [0.4, 1]})


def test_vasicek_recovers_mean_reversion_from_a_known_path():
    calibrate = CALCULATORS["local/vasicek-historical-fit"]
    result = calibrate({"short_rates": [0.1, 0.07, 0.055, 0.0475, 0.04375], "step_years": 0.5})
    assert result["mean_reversion_speed"] == pytest.approx(2 * math.log(2))
    assert result["long_run_rate"] == pytest.approx(0.04)
    assert result["annual_volatility"] == pytest.approx(0, abs=1e-12)


def test_vasicek_requires_positive_mean_reversion_and_valid_spacing():
    calibrate = CALCULATORS["local/vasicek-historical-fit"]
    with pytest.raises(ValueError, match="mean-reverting"):
        calibrate({"short_rates": [0.02, 0.03, 0.04, 0.05, 0.06], "step_years": 0.5})
    with pytest.raises(ValueError, match="step_years"):
        calibrate({"short_rates": [0.02] * 5, "step_years": 0})


def test_nelson_siegel_recovers_level_slope_and_curvature_at_fixed_decay():
    fit = CALCULATORS["local/nelson-siegel-fit"]
    tenors = [0.25, 1, 2, 5, 10, 30]
    decay = 2.5

    def observed_yield(tenor):
        x = tenor / decay
        exponential = math.exp(-x)
        slope = (1 - exponential) / x
        return 0.040 - 0.018 * slope + 0.012 * (slope - exponential)

    result = fit({"tenors": tenors, "zero_rates": [observed_yield(t) for t in tenors],
                  "decay_years": decay, "target_tenor": 7})
    assert (result["level"], result["slope"], result["curvature"]) == pytest.approx((0.04, -0.018, 0.012))
    assert result["target_zero_rate"] == pytest.approx(observed_yield(7))
    assert result["fit_rmse"] == pytest.approx(0, abs=1e-12)
    with pytest.raises(ValueError, match="independent shape factors"):
        fit({"tenors": tenors, "zero_rates": [0.03] * len(tenors),
             "decay_years": 1e-300, "target_tenor": 7})


def test_dual_curve_swap_prices_projection_and_discount_legs_separately():
    swap = CALCULATORS["local/dual-curve-swap"]
    inputs = {"notional": 1000, "fixed_rate": 0.04, "years_to_maturity": 2, "payment_frequency": 1,
              "discount_tenors": [1, 2], "discount_zero_rates": [0.02, 0.03],
              "projection_tenors": [1, 2], "projection_zero_rates": [0.035, 0.04]}
    report = swap(inputs)
    floating_pv = 1000 * (math.exp(-0.02) * math.expm1(0.035)
                          + math.exp(-0.06) * math.expm1(0.045))
    assert report["floating_leg_pv"] == pytest.approx(floating_pv)
    assert swap({**inputs, "fixed_rate": report["par_fixed_rate"]})["pay_fixed_npv"] == pytest.approx(0, abs=1e-10)
    with pytest.raises(ValueError, match="both curves"):
        swap({**inputs, "years_to_maturity": 3})


def test_forward_rate_uses_discount_factor_ratio_and_explicit_compounding():
    forward = CALCULATORS["local/curve-forward-rate"](
        {"tenors": [1, 2], "zero_rates": [0.02, 0.03], "start_tenor": 0.5, "end_tenor": 2})
    assert forward["continuous_forward_rate"] == pytest.approx(0.05 / 1.5)
    assert forward["simple_forward_rate"] == pytest.approx(math.expm1(0.05) / 1.5)


def test_xirr_sorts_dates_nets_same_day_and_handles_negative_returns():
    xirr = CALCULATORS["local/xirr"]
    assert xirr({"cashflows": [108, -110, 10],
                 "dates": ["2024-12-31", "2024-01-01", "2024-01-01"]})["xirr"] == pytest.approx(0.08)
    assert xirr({"cashflows": [-100, 80], "dates": ["2023-01-01", "2024-01-01"]})["xirr"] == pytest.approx(-0.2)
    with pytest.raises(ValueError, match="sign change"):
        xirr({"cashflows": [-100, 230, -132], "dates": ["2021-01-01", "2022-01-01", "2023-01-01"]})


def test_irr_solves_one_sign_change_per_payment_period():
    irr = CALCULATORS["local/irr"]
    assert irr({"cashflows": [-100, 0, 121]})["irr_per_period"] == pytest.approx(0.1)
    with pytest.raises(ValueError, match="sign change"):
        irr({"cashflows": [0, -100, -130]})


def test_curve_scenario_preserves_nodes_applies_bps_and_exposes_forward_changes():
    scenario = CALCULATORS["local/zero-curve-scenario"]
    inputs = {"tenors": [1, 2, 5], "zero_rates": [0.02, 0.03, 0.04], "shock_tenors": [1, 5],
              "shock_bps": [-10, 30], "start_tenor": 1, "end_tenor": 2}
    result = scenario(inputs)
    assert [row["shock_bps"] for row in result["nodes"]] == pytest.approx([-10, 0, 30])
    assert [row["shocked_zero_rate"] for row in result["nodes"]] == pytest.approx([0.019, 0.03, 0.043])
    assert result["continuous_forward_change_bps"] == pytest.approx(10)
    assert result["nodes"][-1]["shocked_discount_factor"] == pytest.approx(math.exp(-0.215))
    with pytest.raises(ValueError, match="shock_tenors"):
        scenario({**inputs, "shock_tenors": [5, 1]})
