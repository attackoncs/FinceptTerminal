from pathlib import Path
import math
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from quantlib_local import calculate


def test_fx_curve_and_swap_are_consistent_with_forward_cashflows():
    inputs = {"spot_fx": 1.1, "tenors": [1, 2], "domestic_discount_factors": [0.98, 0.95],
              "fx_forwards": [1.12, 1.14]}
    curve = calculate("local/fx-implied-discount-curve", inputs)
    assert curve["nodes"][1]["foreign_discount_factor"] == pytest.approx(0.95 * 1.14 / 1.1)
    swap = {"foreign_notional": 100, "foreign_coupon_rate": 0.03, "domestic_coupon_rate": 0.04}
    result = calculate("local/cross-currency-fixed-swap", {**inputs, **swap})
    assert result["domestic_npv"] == pytest.approx(
        0.98 * (1.12 * 3 - 4.4) + 0.95 * (1.14 * 103 - 114.4))
    par = calculate("local/cross-currency-fixed-swap",
                    {**inputs, **swap, "domestic_coupon_rate": result["par_domestic_coupon_rate"]})
    assert par["domestic_npv"] == pytest.approx(0, abs=1e-10)


def test_inflation_curve_reprices_nodes_and_interpolates_log_cpi():
    result = calculate("local/zero-coupon-inflation-curve",
                       {"base_cpi": 100, "tenors": [1, 3], "inflation_swap_rates": [0.02, 0.04],
                        "target_tenor": 2})
    assert result["nodes"][1]["projected_cpi"] == pytest.approx(100 * 1.04**3)
    assert result["projected_cpi"] == pytest.approx(math.sqrt(102 * 100 * 1.04**3))
    with pytest.raises(ValueError, match="target_tenor"):
        calculate("local/zero-coupon-inflation-curve",
                  {"base_cpi": 100, "tenors": [1], "inflation_swap_rates": [0.02], "target_tenor": 2})


def test_basel_operational_risk_marginal_buckets_and_saccr():
    result = calculate("local/basel-operational-rwa",
                       {"business_indicator_eur_bn": 35, "apply_internal_loss_multiplier": True,
                        "average_annual_operational_losses_eur_bn": 0.4})
    bic = 1 * 0.12 + 29 * 0.15 + 5 * 0.18
    assert result["business_indicator_component_eur_bn"] == pytest.approx(bic)
    assert result["operational_rwa_eur_bn"] == pytest.approx(12.5 * bic * math.log(math.e - 1 + (6 / bic)**0.8))
    params = {"net_market_value": 8, "haircut_net_collateral": 12, "aggregate_add_on": 10,
              "margined": True, "threshold": 4, "minimum_transfer_amount": 1, "nica": 2, "unmargined_ead": 20}
    assert calculate("local/basel-saccr-ead", params)["exposure_at_default"] == pytest.approx(
        1.4 * (3 + 10 * (0.05 + 0.95 * math.exp(-4 / 19))))
    assert calculate("local/basel-saccr-ead", {**params, "unmargined_ead": 5})["exposure_at_default"] == 5


def test_ifrs9_12_month_ecl_uses_default_date_not_recovery_date():
    row = {"default_year": 0.75, "loss_year": 2, "marginal_default_probability": 0.1, "cash_shortfall": 100}
    later = {**row, "default_year": 1.5, "loss_year": 3}
    scenarios = [{"weight": 0.25, "losses": [row, later]}, {"weight": 0.75, "losses": []}]
    params = {"stage": 1, "effective_interest_rate": 0.05, "scenarios": scenarios}
    assert calculate("local/ifrs9-weighted-ecl", params)["expected_credit_loss"] == pytest.approx(2.5 / 1.05**2)
    assert calculate("local/ifrs9-weighted-ecl", {**params, "stage": 2})["expected_credit_loss"] == pytest.approx(
        2.5 / 1.05**2 + 2.5 / 1.05**3)
    assessment = {"days_past_due":35, "qualitative_sicr":False, "qualitative_default":False, "credit_impaired":False}
    result = calculate("local/ifrs9-weighted-ecl", {**params, "stage": None, "stage_assessment": assessment})
    assert result["stage_assessment"]["stage"] == 2
    assert result["expected_credit_loss"] == pytest.approx(2.5 / 1.05**2 + 2.5 / 1.05**3)
    with pytest.raises(ValueError, match="review"):
        calculate("local/ifrs9-weighted-ecl",
                  {**params, "stage": None, "stage_assessment": {**assessment, "days_past_due": 90}})


def test_heston_pricing_and_calibration_reprice_synthetic_market_prices():
    pytest.importorskip("QuantLib")
    pytest.importorskip("scipy")
    model = {"spot": 100, "risk_free_rate": 0.05, "dividend_yield": 0.02}
    parameters = {"initial_variance": 0.04, "mean_reversion": 1.7, "long_run_variance": 0.05,
                  "vol_of_vol": 0.35, "correlation": -0.65}
    quotes = []
    for days in (180, 365, 730):
        for strike in (90, 100, 110):
            quote = {"expiry_days": days, "strike": strike, "option_type": "call"}
            price = calculate("local/heston-price", {**model, **parameters, **quote})["price"]
            put = calculate("local/heston-price", {**model, **parameters, **quote, "option_type": "put"})["price"]
            assert price - put == pytest.approx(100 * math.exp(-0.02 * days / 365)
                                               - strike * math.exp(-0.05 * days / 365))
            quotes.append({**quote, "market_price": price})
    result = calculate("local/heston-calibrate", {**model, "quotes": quotes})
    assert result["price_rmse"] < 1e-4
    for name, value in parameters.items():
        assert result[name] == pytest.approx(value, rel=0.025)


def test_hull_white_bond_option_matches_closed_form_and_calibrates():
    pytest.importorskip("QuantLib")
    pytest.importorskip("scipy")
    curve = {"curve_days": [365, 730, 1825, 3650], "zero_rates": [0.03] * 4}
    params = {"mean_reversion": 0.08, "volatility": 0.012}
    cdf = lambda x: 0.5 * math.erfc(-x / math.sqrt(2))
    quotes = []
    for expiry, maturity in ((1, 2), (1, 5), (2, 5), (2, 10), (5, 10)):
        strike = math.exp(-0.03 * (maturity - expiry))
        deviation = (0.012 * -math.expm1(-0.08 * (maturity - expiry)) / 0.08
                     * math.sqrt(-math.expm1(-0.16 * expiry) / 0.16))
        expected = math.exp(-0.03 * maturity) * (cdf(deviation / 2) - cdf(-deviation / 2))
        quote = {"expiry_days": expiry * 365, "bond_maturity_days": maturity * 365,
                 "strike": strike, "option_type": "call"}
        assert calculate("local/hull-white-bond-option", {**curve, **params, **quote})["price"] == pytest.approx(expected)
        quotes.append({**quote, "market_price": expected})
    result = calculate("local/hull-white-calibrate", {**curve, "quotes": quotes})
    assert result["mean_reversion"] == pytest.approx(0.08, rel=1e-4)
    assert result["volatility"] == pytest.approx(0.012, rel=1e-4)


def test_hull_white_swaption_single_coupon_equals_bond_option_and_reprices():
    pytest.importorskip("QuantLib")
    pytest.importorskip("scipy")
    curve = {"curve_days": [365, 730, 1825, 3650], "zero_rates": [0.03] * 4}
    params = {"mean_reversion": 0.08, "volatility": 0.012}
    swaption = {"expiry_days": 365, "payment_days": [730], "fixed_rate": 0.04, "side": "payer"}
    bond = {"expiry_days": 365, "bond_maturity_days": 730, "strike": 1 / 1.04, "option_type": "put"}
    price = calculate("local/hull-white-swaption", {**curve, **params, **swaption})["price"]
    assert price == pytest.approx(1.04 * calculate("local/hull-white-bond-option", {**curve, **params, **bond})["price"])
    quotes = []
    for expiry, schedule in ((365, [730]), (365, [730, 1095, 1460]), (730, [1095, 1460, 1825, 2190])):
        quote = {"expiry_days": expiry, "payment_days": schedule, "fixed_rate": 0.035, "side": "payer"}
        quotes.append({**quote, "market_price": calculate("local/hull-white-swaption", {**curve, **params, **quote})["price"]})
    fit = calculate("local/hull-white-swaption-calibrate", {**curve, "quotes": quotes})
    assert fit["mean_reversion"] == pytest.approx(0.08, rel=1e-4)
    assert fit["volatility"] == pytest.approx(0.012, rel=1e-4)


def test_hull_white_dual_curve_matches_same_curve_and_prices_cash_conventions():
    pytest.importorskip("QuantLib")
    pytest.importorskip("scipy")
    common = {"curve_days": [365, 730, 1095, 1825], "zero_rates": [0.03] * 4,
              "expiry_days": 365, "payment_days": [730], "fixed_rate": 0.04,
              "mean_reversion": 0.08, "volatility": 0.012, "side": "payer"}
    price = lambda **overrides: calculate("local/hull-white-swaption", {**common, **overrides})["price"]
    original = price()
    assert price(projection_curve_days=common["curve_days"], projection_zero_rates=[0.03] * 4) == pytest.approx(original)
    assert price(settlement_method="cash_collateralized") == pytest.approx(original)
    assert price(settlement_method="cash_par_yield", cash_compounding_frequency=1) == pytest.approx(original)

    dual = {"projection_curve_days": common["curve_days"], "projection_zero_rates": [0.05] * 4}
    payer, receiver = price(**dual), price(**dual, side="receiver")
    assert payer > original
    assert payer - receiver == pytest.approx(math.exp(-0.06) * (math.expm1(0.05) - common["fixed_rate"]))
    cash = price(**dual, settlement_method="cash_par_yield", cash_compounding_frequency=1)
    assert cash < payer
    assert price(**dual, settlement_method="cash_collateralized", cash_settlement_days=400) < payer
    payer_360 = price(**dual, fixed_day_count_basis=360)
    receiver_360 = price(**dual, fixed_day_count_basis=360, side="receiver")
    assert payer_360 - receiver_360 == pytest.approx(math.exp(-0.06) * (math.expm1(0.05) - 0.04 * 365 / 360))


def test_hull_white_accepts_distinct_leg_schedules_and_calibrates_liquidation_prices():
    pytest.importorskip("QuantLib")
    pytest.importorskip("scipy")
    curve = {"curve_days": [365, 730, 1095, 1825], "zero_rates": [0.03] * 4,
             "projection_curve_days": [365, 730, 1095, 1825], "projection_zero_rates": [0.04] * 4}
    model = {"mean_reversion": 0.08, "volatility": 0.012}
    quotes = []
    for expiry, payments in ((365, [730]), (730, [1095, 1460]), (1095, [1460, 1825])):
        quote = {"expiry_days": expiry, "payment_days": payments, "side": "payer", "fixed_rate": 0.04,
                 "floating_payment_days": [expiry + 180, *payments], "settlement_method": "cash_par_yield",
                 "cash_compounding_frequency": 1}
        quotes.append({**quote, "market_price": calculate("local/hull-white-swaption", {**curve, **model, **quote})["price"]})
    fit = calculate("local/hull-white-swaption-calibrate", {**curve, "quotes": quotes})
    assert fit["mean_reversion"] == pytest.approx(0.08, rel=1e-4)
    assert fit["volatility"] == pytest.approx(0.012, rel=1e-4)
    with pytest.raises(ValueError, match="same maturity"):
        calculate("local/hull-white-swaption", {**curve, **quotes[0], "floating_payment_days": [700]})
