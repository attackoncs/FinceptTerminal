import math
from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from quantlib_local_basel_risk import basel_operational_sma, basel_saccr, basel_saccr_margined


def fx(pair="EUR/USD", notional=100_000, direction=1, maturity=0.5, value=0):
    return {"asset_class": "fx", "currency_pair": pair, "notional": notional, "direction": direction,
            "maturity_years": maturity, "market_value": value}


def rate(end, direction=1, maturity=None, start=0, currency="USD"):
    return {"asset_class": "interest_rate", "currency": currency, "notional": 100_000,
            "direction": direction, "maturity_years": end if maturity is None else maturity,
            "start_years": start, "end_years": end, "market_value": 0}


def ead(*trades, **inputs):
    return basel_saccr({"reporting_currency": "USD", "trades": list(trades), **inputs})


def test_fx_canonicalizes_pair_direction_and_nets_only_within_each_pair():
    result = ead(fx(), fx("USD/EUR"), fx("GBP/USD", maturity=0.01), fx("JPY/USD", maturity=3))
    assert result["fx_add_on"] == pytest.approx(800 + 4000)
    assert result["potential_future_exposure"] == pytest.approx(4800)
    assert result["ead"] == pytest.approx(6720)
    assert {row["hedging_set"]: row["add_on"] for row in result["hedging_sets"]} == pytest.approx({
        "EUR/USD": 0, "GBP/USD": 800, "JPY/USD": 4000,
    })


def test_interest_rate_uses_end_date_for_buckets_and_recognizes_partial_offsets():
    result = ead(rate(0.5), rate(1, direction=-1, maturity=0.5, start=0.5), rate(6), rate(5, currency="EUR"))
    durations = [100_000 * (math.exp(-0.05 * s) - math.exp(-0.05 * t)) / 0.05
                 for s, t in [(0, 0.5), (0.5, 1), (0, 6), (0, 5)]]
    a, b, c, d = durations[0] * math.sqrt(0.5), -durations[1] * math.sqrt(0.5), *durations[2:]
    usd_add_on = 0.005 * math.sqrt(a*a + b*b + c*c + 1.4*a*b + 1.4*b*c + 0.6*a*c)
    assert result["interest_rate_add_on"] == pytest.approx(usd_add_on + d * 0.005)
    assert result["trade_details"][1]["bucket"] == "1_to_5_years"
    assert [row["add_on"] for row in result["hedging_sets"]] == pytest.approx([d * 0.005, usd_add_on])
    no_offset = ead(rate(0.5), rate(1, direction=-1, maturity=0.5, start=0.5), rate(6),
                    recognize_interest_rate_bucket_offsets=False)
    assert no_offset["interest_rate_add_on"] == pytest.approx(0.005 * (abs(a) + abs(b) + abs(c)))


def test_usd_hedging_set_from_basel_annex_4a_example_1():
    # The separate EUR swaption in the example does not affect the USD set.
    swaps = [{**rate(10), "notional": 10_000, "market_value": 30},
             {**rate(4, direction=-1), "notional": 10_000, "market_value": -20}]
    result = ead(*swaps)
    assert result["hedging_sets"][0]["effective_notional"] == pytest.approx(59_270, abs=0.5)
    assert result["interest_rate_add_on"] == pytest.approx(296.35, abs=0.005)
    assert result["replacement_cost"] == 10


def test_replacement_cost_collateral_multiplier_and_discontinuous_boundary():
    positive = ead(fx(maturity=2, value=5500), collateral=500)
    assert positive["replacement_cost"] == 5000
    assert positive["pfe_multiplier"] == 1
    assert positive["ead"] == pytest.approx(1.4 * 9000)
    negative = ead(fx(maturity=2, value=-3000), collateral=1000)
    assert negative["replacement_cost"] == 0
    assert negative["pfe_multiplier"] == pytest.approx(0.05 + 0.95 * math.exp(-4000 / 7600))
    floor = ead(fx(value=-1e80))
    assert floor["pfe_multiplier"] == pytest.approx(0.05)
    assert ead(fx(value=500), fx(direction=-1))["ead"] == pytest.approx(700)


@pytest.mark.parametrize("trade,match", [
    ({**fx(), "asset_class": "credit"}, "asset_class"),
    (fx("EUR/EUR"), "currency_pair"),
    (fx(direction=True), "direction"),
    (fx(maturity=0), "maturity_years"),
    ({**fx(), "instrument_type": "option"}, "instrument_type"),
    (rate(2, maturity=3), "maturity_years"),
])
def test_saccr_validates_scope_and_trade_inputs(trade, match):
    with pytest.raises(ValueError, match=match):
        ead(trade)


def test_saccr_uses_rate_duration_floor():
    result = ead(rate(0.001))
    assert result["trade_details"][0]["supervisory_duration"] == 0.04
    assert result["trade_details"][0]["maturity_factor"] == pytest.approx(0.2)
    assert result["interest_rate_add_on"] == pytest.approx(4)


def test_margined_saccr_uses_nica_threshold_and_haircut_collateral_once():
    margin = {"effective_mpor_business_days": 10, "threshold": 1000, "minimum_transfer_amount": 100,
              "nica": 200, "variation_margin": 1300, "unmargined_collateral": 190}
    result = basel_saccr_margined({"reporting_currency": "USD", "margin": margin, "trades": [fx(value=1500)]})
    assert result["collateral"] == 1500
    assert result["replacement_cost"] == 900
    assert result["trade_details"][0]["maturity_factor"] == pytest.approx(1.5 * math.sqrt(10 / 250))
    assert result["potential_future_exposure"] == pytest.approx(1200)
    assert result["ead"] == pytest.approx(2940)
    assert not result["ead_cap_applied"]


def test_margined_saccr_caps_at_same_short_set_calculated_as_unmargined():
    margin = {"effective_mpor_business_days": 10, "threshold": 0, "minimum_transfer_amount": 0,
              "nica": 0, "variation_margin": 0, "unmargined_collateral": 0}
    result = ead(fx(maturity=0.01), margining="margined", margin=margin)
    assert result["uncapped_margined_ead"] == pytest.approx(1680)
    assert result["unmargined_ead_cap"] == pytest.approx(1120)
    assert result["ead"] == pytest.approx(1120)
    assert result["ead_cap_applied"]
    with pytest.raises(ValueError, match="collateral"):
        ead(fx(), margining="margined", margin=margin, collateral=900)
    with pytest.raises(ValueError, match="10"):
        ead(fx(), margining="margined", margin={**margin, "effective_mpor_business_days": 5})
    with pytest.raises(ValueError, match="20"):
        ead(*([fx()] * 5001), margining="margined", margin=margin)


def test_operational_sma_matches_bis_marginal_example_and_optional_fixed_multiplier():
    result = basel_operational_sma({"business_indicator_eur_bn": 35, "ilm_mode": "fixed_one"})
    assert result["bic_eur_bn"] == pytest.approx(5.37)
    assert result["ilm"] == 1
    assert result["operational_risk_rwa_eur_bn"] == pytest.approx(67.125)
    assert basel_operational_sma({"business_indicator_eur_bn": 1, "ilm_mode": "fixed_one"})["bic_eur_bn"] == 0.12
    assert basel_operational_sma({"business_indicator_eur_bn": 30, "ilm_mode": "fixed_one"})["bic_eur_bn"] == pytest.approx(4.47)


def test_operational_sma_loss_multiplier_uses_net_losses_and_tracks_losses_equal_to_bic():
    values = {"business_indicator_eur_bn": 35, "ilm_mode": "loss_based"}
    base = basel_operational_sma({**values, "annual_net_losses_eur_bn": [5.37 / 15] * 10})
    assert base["loss_component_eur_bn"] == pytest.approx(5.37)
    assert base["ilm"] == pytest.approx(1)
    high = basel_operational_sma({**values, "annual_net_losses_eur_bn": [1] * 10})
    assert high["ilm"] == pytest.approx(math.log(math.e - 1 + (15 / 5.37)**0.8))
    assert high["operational_risk_capital_eur_bn"] == pytest.approx(5.37 * high["ilm"])
    with pytest.raises(ValueError, match="10"):
        basel_operational_sma({**values, "annual_net_losses_eur_bn": [0.3] * 5})
    with pytest.raises(ValueError, match="nonnegative"):
        basel_operational_sma({**values, "annual_net_losses_eur_bn": [-0.3] * 10})
