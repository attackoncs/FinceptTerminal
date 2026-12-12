from datetime import date, timedelta
from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from local_portfolio_risk import compute


def daily_prices(day_count, factor=1.0):
    dates = [date(2025, 1, 1) + timedelta(days=i) for i in range(day_count)]
    return {d.isoformat(): factor * (110 + i + 3 * (-1) ** i) for i, d in enumerate(dates)}


def test_portfolio_uses_shared_dates_and_normalizes_weights():
    first = daily_prices(35)
    second = daily_prices(37, 2)
    del second["2025-01-09"]
    report = compute({"closes": {"AAA": first, "BBB": second}, "weights": {"AAA": 70, "BBB": 30}})
    assert report["observations"] == 33
    assert report["holdings"]["AAA"]["weight"] == pytest.approx(0.7)
    assert report["holdings"]["BBB"]["weight"] == pytest.approx(0.3)
    assert report["correlation"]["AAA"]["BBB"] == pytest.approx(1)
    assert report["volatility"] > 0
    assert report["drawdown"] > 0
    assert report["var_95"] > 0
    assert report["expected_shortfall_95"] >= report["var_95"]


def test_errors_on_short_history_and_invalid_weights():
    short = {"closes": {"AAA": daily_prices(29)}}
    with pytest.raises(ValueError, match="30"):
        compute(short)
    nonfinite = {"closes": {"AAA": daily_prices(31)}, "weights": {"AAA": float("inf")}}
    with pytest.raises(ValueError, match="weight"):
        compute(nonfinite)


def test_flat_prices_have_defined_risk_and_no_correlation():
    flat = {d: 100 for d in daily_prices(31)}
    result = compute({"closes": {"AAA": flat, "BBB": flat}})
    assert result["volatility"] == 0
    assert result["drawdown"] == 0
    assert result["var_95"] == 0
    assert result["correlation"]["AAA"]["BBB"] is None
