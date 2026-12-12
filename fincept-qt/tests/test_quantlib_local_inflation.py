"""Verification of dated CPI fixing, curve bootstrap, and swap conventions."""

from datetime import date
from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))

from quantlib_local_inflation import CALCULATORS


FIXING = CALCULATORS["local/cpi-lagged-fixing"]
CURVE = CALCULATORS["local/dated-inflation-swap-curve"]
SEASONALITY = CALCULATORS["local/cpi-seasonality-adjustment"]

HISTORY = {
    "observation_lag_months": 3, "interpolation": "linear",
    "historical_months": ["2025-01", "2025-02"], "historical_cpi": [300, 303],
}
CURVE_INPUTS = {
    **HISTORY, "start_date": "2025-04-16", "quote_maturities": ["2026-04-16", "2027-04-16", "2029-04-16"],
    "inflation_swap_rates": [0.025, 0.027, 0.029], "target_maturity_date": "2028-04-16",
    "fixed_rate": 0.028, "notional": 1_000_000, "discount_factor": 0.9,
}
FACTORS = [1.01, 1.02, 1, 1, 1, 1, 0.99, 1, 1, 1, 1, 0.98]


def test_month_end_uses_unlagged_calendar_month_for_linear_weight():
    result = FIXING({**HISTORY, "observation_date": "2025-03-31", "observation_lag_months": 1,
                     "historical_months": ["2025-02", "2025-03"], "historical_cpi": [300, 303]})
    assert result["reference_cpi"] == pytest.approx(300 + 3 * 30 / 31)
    assert [row["reference_month"] for row in result["fixings"]] == ["2025-02", "2025-03"]


def test_day_one_and_flat_require_only_the_first_lagged_month():
    one_month = {**HISTORY, "historical_months": ["2025-01"], "historical_cpi": [300]}
    assert FIXING({**one_month, "observation_date": "2025-04-01"})["reference_cpi"] == pytest.approx(300)
    assert FIXING({**one_month, "observation_date": "2025-04-30",
                   "interpolation": "flat"})["reference_cpi"] == pytest.approx(300)
    with pytest.raises(ValueError, match="2025-02"):
        FIXING({**one_month, "observation_date": "2025-04-02"})


def test_seasonality_uses_level_ratios_and_cancels_in_same_calendar_month():
    result = SEASONALITY({"base_month": "2025-01", "target_months": ["2025-02", "2026-01", "2025-12"],
                          "trend_cpi": [300, 310, 305], "seasonality_factors": FACTORS})
    assert [row["seasonal_multiplier"] for row in result["rows"]] == pytest.approx([1.02 / 1.01, 1, 0.98 / 1.01])
    assert result["rows"][1]["adjusted_cpi"] == 310


def test_dated_linear_and_seasonal_curve_reprices_all_quotes():
    result = CURVE({**CURVE_INPUTS, "seasonality_factors": FACTORS, "target_maturity_date": "2027-04-16",
                    "fixed_rate": 0.027})
    assert result["base_cpi"] == pytest.approx(301.5)
    assert result["target_cpi"] == pytest.approx(301.5 * 1.027**2)
    assert result["par_fixed_rate"] == pytest.approx(0.027)
    assert result["receive_inflation_npv"] == pytest.approx(0, abs=1e-7)
    assert result["pay_inflation_npv"] == pytest.approx(0, abs=1e-7)
    assert [node["node_month"] for node in result["nodes"]] == ["2026-02", "2027-02", "2029-02"]
    assert [row["source"] for row in result["base_fixings"]] == ["historical", "historical"]
    assert [row["source"] for row in result["target_fixings"]] == ["curve", "curve"]
    assert max(abs(node["reprice_error_bps"]) for node in result["nodes"]) < 1e-6
    assert any(node["node_cpi"] != node["reference_cpi"] for node in result["nodes"])


def test_flat_interpolation_prices_negative_rates_and_exact_day_count():
    result = CURVE({**CURVE_INPUTS, "interpolation": "flat", "start_date": "2024-04-01",
                    "historical_months": ["2024-01"], "historical_cpi": [300],
                    "quote_maturities": ["2025-04-01"], "inflation_swap_rates": [-0.02],
                    "target_maturity_date": "2025-04-01", "fixed_rate": -0.01})
    assert result["target_cpi"] == pytest.approx(294)
    assert result["receive_inflation_npv"] == pytest.approx(-9000)
    assert result["nodes"][0]["node_month"] == "2025-01"

    leap_year = CURVE({**CURVE_INPUTS, "start_date": "2023-04-16",
                       "historical_months": ["2023-01", "2023-02"], "quote_maturities": ["2024-04-16"],
                       "inflation_swap_rates": [0.025], "target_maturity_date": "2024-04-16"})
    assert (date(2024, 4, 16) - date(2023, 4, 16)).days == 366
    assert leap_year["target_cpi"] == pytest.approx(301.5 * 1.025**(366 / 365))


def test_known_first_fixing_can_constrain_a_partial_month_quote():
    inputs = {**CURVE_INPUTS, "start_date": "2025-04-01", "quote_maturities": ["2025-05-16"],
              "target_maturity_date": "2025-05-16", "inflation_swap_rates": [0.05]}
    result = CURVE(inputs)
    assert result["par_fixed_rate"] == pytest.approx(0.05)
    assert result["nodes"][0]["node_month"] == "2025-03"
    with pytest.raises(ValueError, match="cannot imply a positive CPI"):
        CURVE({**inputs, "inflation_swap_rates": [-0.9999]})


def test_target_between_quotes_is_sensitive_to_seasonal_factors():
    inputs = {**CURVE_INPUTS, "target_maturity_date": "2028-09-16"}
    neutral = CURVE(inputs)
    seasonal = CURVE({**inputs, "seasonality_factors": FACTORS})
    assert neutral["target_cpi"] != pytest.approx(seasonal["target_cpi"])
    assert [row["reference_cpi"] for row in seasonal["nodes"]] == pytest.approx(
        [row["reference_cpi"] for row in neutral["nodes"]]
    )


@pytest.mark.parametrize(
    ("overrides", "message"),
    [
        ({"historical_cpi": [300]}, "historical_months"),
        ({"historical_months": ["2025-01", "2025-01"]}, "distinct"),
        ({"historical_months": ["2025-01", "2025-2"]}, "YYYY-MM"),
        ({"historical_cpi": [300, -1]}, "positive"),
        ({"observation_lag_months": 3.5}, "observation_lag_months"),
        ({"interpolation": "unknown"}, "interpolation"),
        ({"quote_maturities": ["2025-04-16", "2027-04-16", "2029-04-16"]}, "after start_date"),
        ({"quote_maturities": ["2026-04-16", "2026-04-17", "2029-04-16"]}, "new monthly CPI pillar"),
        ({"inflation_swap_rates": [-1, 0.03, 0.03]}, "above -100%"),
        ({"target_maturity_date": "2030-04-16"}, "within the quoted curve"),
        ({"discount_factor": 0}, "discount_factor"),
        ({"historical_months": ["2025-01", "2025-05"]}, "published CPI history"),
        ({"seasonality_factors": [1] * 11 + [0]}, "seasonality_factors"),
    ],
)
def test_invalid_curve_inputs_fail_explicitly(overrides, message):
    with pytest.raises(ValueError, match=message):
        CURVE({**CURVE_INPUTS, **overrides})
