"""Regression and CLI tests for the dependency-free local calculators."""

import json
import math
from pathlib import Path
import subprocess
import sys
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / "scripts" / "quantlib_local.py"
OPTION = {"spot": 100, "strike": 100, "risk_free_rate": 0.05, "volatility": 0.2,
          "time_to_maturity": 1, "option_type": "call"}
BOND = {"face_value": 1000, "coupon_rate": 0.05, "yield_to_maturity": 0.04,
        "years_to_maturity": 5, "coupon_frequency": 2}


def test_forward_options_match_at_the_money_formulae():
    forward = {"forward": 100, "strike": 100, "risk_free_rate": 0.05,
               "time_to_maturity": 1, "option_type": "call", "volatility": 0.2}
    black = run("local/black76", forward)
    assert math.isclose(black["price"], 7.5770821464, rel_tol=1e-9)
    normal = run("local/bachelier", {**forward, "forward": -0.01, "strike": -0.01, "volatility": 0.01})
    assert math.isclose(normal["price"], math.exp(-0.05) * 0.01 / math.sqrt(2 * math.pi))


def test_binomial_american_put_includes_early_exercise():
    inputs = {**OPTION, "steps": 401, "option_type": "put"}
    result = run("local/american-option", inputs)
    assert 6.08 < result["price"] < 6.10
    assert result["european_price"] < result["price"]
    assert math.isclose(result["early_exercise_premium"], result["price"] - result["european_price"])


def test_bond_yield_risk_matches_the_zero_coupon_price_derivatives():
    result = run("local/bond-yield-risk", {**BOND, "coupon_rate": 0})
    assert math.isclose(result["dv01"], 0.0001 * 5000 / 1.02**11, rel_tol=1e-6)
    assert math.isclose(result["yield_convexity"], 10 * 11 / (4 * 1.02**2), rel_tol=1e-6)
    assert result["price_yield_down"] > result["price"] > result["price_yield_up"]


def test_expected_credit_loss_validates_same_horizon_inputs():
    inputs = {"probability_of_default": 0.02, "loss_given_default": 0.4, "exposure_at_default": 100000}
    result = run("local/expected-credit-loss", inputs)
    assert math.isclose(result["expected_loss"], 800)
    assert math.isclose(result["expected_loss_rate"], 0.008)
    assert "error" in run("local/expected-credit-loss", {**inputs, "probability_of_default": 2})
    assert run("local/expected-credit-loss", {**inputs, "exposure_at_default": 0})["expected_loss"] == 0


def test_regulatory_capital_ratios_use_adjusted_capital_and_positive_rwa():
    inputs = {"cet1_capital": 120, "tier1_capital": 140, "total_capital": 180, "risk_weighted_assets": 1000}
    result = run("local/bank-capital-ratios", inputs)
    assert result == {"cet1_ratio": 0.12, "tier1_ratio": 0.14, "total_capital_ratio": 0.18}
    negative = run("local/bank-capital-ratios", {**inputs, "cet1_capital": -10})
    assert negative["cet1_ratio"] == -0.01
    assert "error" in run("local/bank-capital-ratios", {**inputs, "tier1_capital": 110})
    assert "error" in run("local/bank-capital-ratios", {**inputs, "risk_weighted_assets": 0})


def run(endpoint, params, *, on_stdin=True):
    body = json.dumps(params)
    args = [sys.executable, str(SCRIPT), endpoint]
    if not on_stdin:
        args.append(body)
    completed = subprocess.run(args, input=body if on_stdin else "", capture_output=True,
                               text=True, check=True, timeout=10)
    return json.loads(completed.stdout)


class LocalQuantLibTests(unittest.TestCase):
    def test_leap_year_day_count_uses_the_requested_denominator(self):
        params = {"start_date": "2024-01-01", "end_date": "2024-07-01"}
        for convention, denominator in (("ACT/365", 365), ("ACT/360", 360)):
            with self.subTest(convention=convention):
                quote = run("local/day-count-fraction", {**params, "convention": convention})
                self.assertEqual(quote["days"], 182)
                self.assertAlmostEqual(quote["day_count_fraction"], 182 / denominator)

    def test_day_count_understands_act_365_fixed_and_rejects_unknown_convention(self):
        params = {"start_date": "2024-02-29", "end_date": "2024-03-01"}
        self.assertAlmostEqual(run("local/day-count-fraction", {**params, "convention": "ACT/365 Fixed"})
                               ["day_count_fraction"], 1 / 365)
        self.assertIn("error", run("local/day-count-fraction", {**params, "convention": "ACT/364"}))

    def test_actual_actual_splits_leap_year_and_30e_uses_adjusted_days(self):
        year_end = run("local/day-count-fraction", {"start_date": "2023-12-31", "end_date": "2024-01-02",
                                                     "convention": "ACT/ACT ISDA"})
        self.assertAlmostEqual(year_end["day_count_fraction"], 1 / 365 + 1 / 366)
        end_of_month = run("local/day-count-fraction", {"start_date": "2024-01-31", "end_date": "2024-03-31",
                                                         "convention": "30E/360"})
        self.assertEqual(end_of_month["days"], 60)

    def test_zero_variance_price_handles_expiry_and_deterministic_forward(self):
        expired = run("local/option-price", {**OPTION, "strike": 90, "time_to_maturity": 0})
        self.assertEqual(expired["price"], 10)
        deterministic = run("local/option-price", {**OPTION, "volatility": 0})
        self.assertAlmostEqual(deterministic["price"], 100 - 100 * math.exp(-0.05))
        self.assertIn("error", run("local/option-greeks", {**OPTION, "volatility": 0}))

    def test_european_prices_match_benchmark_and_dividend_put_call_parity(self):
        call = run("local/option-price", OPTION, on_stdin=False)
        self.assertAlmostEqual(call["price"], 10.450583572185565)
        dividend_option = {**OPTION, "dividend_yield": 0.03}
        call = run("local/option-price", dividend_option)["price"]
        put = run("local/option-price", {**dividend_option, "option_type": "put"})["price"]
        self.assertAlmostEqual(call - put, 100 * math.exp(-0.03) - 100 * math.exp(-0.05))

    def test_greeks_match_standard_black_scholes_example(self):
        actual = run("local/option-greeks", OPTION)
        expected = {"delta": 0.6368306511756191, "gamma": 0.018762017345846895,
                    "theta": -6.414027546438197, "vega": 37.52403469169379,
                    "rho": 53.232481545376345}
        for greek, value in expected.items():
            self.assertAlmostEqual(actual[greek], value)

    def test_implied_volatility_recovers_the_price_for_calls_and_puts(self):
        for option_type in ("call", "put"):
            params = {**OPTION, "option_type": option_type, "dividend_yield": 0.03, "volatility": 0.35}
            market_price = run("local/option-price", params)["price"]
            params.pop("volatility")
            result = run("local/option-implied-vol", {**params, "market_price": market_price})
            self.assertAlmostEqual(result["implied_volatility"], 0.35)
            self.assertAlmostEqual(result["model_price"], market_price)

    def test_implied_volatility_enforces_discounted_price_bounds(self):
        params = {key: value for key, value in OPTION.items() if key != "volatility"}
        lower = 100 - 100 * math.exp(-0.05)
        result = run("local/option-implied-vol", {**params, "market_price": lower})
        self.assertEqual(result["implied_volatility"], 0)
        self.assertIn("error", run("local/option-implied-vol", {**params, "market_price": lower - 0.01}))
        self.assertIn("error", run("local/option-implied-vol", {**params, "market_price": 100}))

    def test_fixed_rate_bond_matches_discounted_cash_flows(self):
        bond = run("local/fixed-rate-bond", BOND)
        self.assertAlmostEqual(bond["price"], 1044.912925031211)
        self.assertAlmostEqual(bond["macaulay_duration"], 4.4989036447)
        self.assertAlmostEqual(bond["modified_duration"], bond["macaulay_duration"] / 1.02)
        self.assertEqual(bond["accrued_interest"], 0)

    def test_zero_coupon_bond_supports_negative_annual_yield(self):
        bond = run("local/fixed-rate-bond", {**BOND, "coupon_rate": 0, "yield_to_maturity": -0.02})
        self.assertAlmostEqual(bond["price"], 1000 / 0.99 ** 10)
        self.assertAlmostEqual(bond["macaulay_duration"], 5)

    def test_invalid_parameters_report_json_errors(self):
        invalid_cases = (
            ("local/option-price", {**OPTION, "volatility": -0.1}),
            ("local/option-price", {**OPTION, "spot": True}),
            ("local/option-greeks", {**OPTION, "time_to_maturity": float("inf")}),
            ("local/fixed-rate-bond", {**BOND, "years_to_maturity": 5.2}),
            ("local/day-count-fraction", {"start_date": "2024-02-30", "end_date": "2024-03-01",
                                          "convention": "ACT/360"}),
            ("local/option-price", []),
            ("local/nonexistent", {}),
        )
        for endpoint, params in invalid_cases:
            with self.subTest(endpoint=endpoint, params=params):
                self.assertIsInstance(run(endpoint, params)["error"], str)
