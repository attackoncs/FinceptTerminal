import math
from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from quantlib_local_cross_currency import CALCULATORS


BOOTSTRAP = CALCULATORS["local/cross-currency-basis-bootstrap"]
SWAP = CALCULATORS["local/cross-currency-floating-swap"]

QUOTES = {"spot_fx": 1.1, "tenors": [0.5, 1, 1.5, 2],
          "domestic_discount_factors": [0.98, 0.96, 0.94, 0.92],
          "domestic_forward_rates": [0.041, 0.04, 0.039, 0.038],
          "foreign_forward_rates": [0.029, 0.03, 0.031, 0.032],
          "foreign_par_basis_bps": [-10, -8, -6, -4]}


def test_bootstrap_first_node_and_fx_orientation():
    node = BOOTSTRAP(QUOTES)["nodes"][0]
    expected = 0.98 * (1 + 0.041 / 2) / (1 + (0.029 - 0.001) / 2)
    assert node["foreign_discount_factor"] == pytest.approx(expected)
    assert node["foreign_continuous_zero_rate"] == pytest.approx(-2 * math.log(expected))
    assert node["implied_fx_forward"] == pytest.approx(1.1 * expected / 0.98)


def test_bootstrapped_curve_reprices_all_basis_quotes_to_par():
    nodes = BOOTSTRAP(QUOTES)["nodes"]
    for index in range(len(nodes)):
        discount = [node["foreign_discount_factor"] for node in nodes[:index + 1]]
        inputs = {key: values[:index + 1] if isinstance(values, list) else values for key, values in QUOTES.items()}
        result = SWAP({**inputs, "foreign_notional": 1e6, "foreign_discount_factors": discount,
                       "foreign_basis_bps": QUOTES["foreign_par_basis_bps"][index]})
        assert result["domestic_npv"] == pytest.approx(0, abs=1e-8)
        assert result["fair_foreign_basis_bps"] == pytest.approx(QUOTES["foreign_par_basis_bps"][index])


def test_floating_swap_prices_coupon_and_principal_using_each_curve():
    result = SWAP({"spot_fx": 1.2, "foreign_notional": 100, "tenors": [1, 3],
                   "domestic_discount_factors": [0.95, 0.85], "foreign_discount_factors": [0.92, 0.82],
                   "domestic_forward_rates": [0.03, 0.05], "foreign_forward_rates": [0.02, 0.04],
                   "foreign_basis_bps": 20})
    domestic_leg = 120 * (0.03 * 0.95 + (1 + 2 * 0.05) * 0.85 - 1)
    foreign_leg = 120 * (0.022 * 0.92 + (1 + 2 * 0.042) * 0.82 - 1)
    assert result["domestic_leg_net_pv"] == pytest.approx(domestic_leg)
    assert result["foreign_leg_net_pv_in_domestic_currency"] == pytest.approx(foreign_leg)
    assert result["domestic_npv"] == pytest.approx(foreign_leg - domestic_leg)
    assert result["foreign_basis_pv01_in_domestic_currency"] == pytest.approx(120 * (0.92 + 2 * 0.82) / 10000)


def test_equal_forward_rates_and_curves_give_zero_basis():
    result = BOOTSTRAP({**QUOTES, "foreign_forward_rates": QUOTES["domestic_forward_rates"],
                        "foreign_par_basis_bps": [0, 0, 0, 0]})
    assert [node["foreign_discount_factor"] for node in result["nodes"]] == pytest.approx(
        QUOTES["domestic_discount_factors"])


def test_floating_swap_spread_pv01_agrees_with_revaluation():
    inputs = {**QUOTES, "foreign_notional": 1e6, "foreign_discount_factors": [0.991, 0.982, 0.971, 0.962],
              "foreign_basis_bps": -12}
    before = SWAP(inputs)
    after = SWAP({**inputs, "foreign_basis_bps": -11})
    assert after["domestic_npv"] - before["domestic_npv"] == pytest.approx(
        before["foreign_basis_pv01_in_domestic_currency"])


def test_negative_projected_rates_and_discount_factors_above_one_are_supported():
    inputs = {**QUOTES, "tenors": [1], "domestic_discount_factors": [1.01],
              "domestic_forward_rates": [-0.005], "foreign_forward_rates": [-0.01],
              "foreign_par_basis_bps": [-10]}
    node = BOOTSTRAP(inputs)["nodes"][0]
    assert node["foreign_discount_factor"] == pytest.approx(1.01 * 0.995 / 0.989)
    assert node["foreign_continuous_zero_rate"] < 0


def test_floating_swap_rejects_invalid_foreign_curve_and_spot():
    inputs = {**QUOTES, "foreign_notional": 1e6, "foreign_discount_factors": [0.99, 0.98, 0.97, 0.96],
              "foreign_basis_bps": 0}
    with pytest.raises(ValueError, match="positive"):
        SWAP({**inputs, "foreign_discount_factors": [-0.99, 0.98, 0.97, 0.96]})
    with pytest.raises(ValueError, match="spot_fx"):
        SWAP({**inputs, "spot_fx": 0})


@pytest.mark.parametrize(("change", "message"), [
    ({"tenors": [0.5, 1, 1, 2]}, "increasing"),
    ({"foreign_forward_rates": [0.03]}, "per tenor"),
    ({"domestic_discount_factors": [0, 0.96, 0.94, 0.92]}, "positive"),
    ({"domestic_forward_rates": [-3, 0.04, 0.039, 0.038]}, "gross accrual"),
    ({"foreign_par_basis_bps": [-30000, -8, -6, -4]}, "gross accrual"),
    ({"foreign_par_basis_bps": [-10, 300000, -6, -4]}, "nonpositive foreign discount"),
])
def test_bootstrap_rejects_invalid_or_inconsistent_quotes(change, message):
    with pytest.raises(ValueError, match=message):
        BOOTSTRAP({**QUOTES, **change})
