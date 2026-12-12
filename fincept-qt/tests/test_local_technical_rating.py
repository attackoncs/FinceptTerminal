from datetime import date, timedelta
from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from local_technical_rating import compute


def closes(prices):
    return {
        str(date(2025, 1, 1) + timedelta(days=index)): price
        for index, price in enumerate(prices)
    }


def test_rising_series_returns_expected_smas_and_rsi():
    report = compute({"closes": {"AAA": closes(range(1, 202))}})
    assert report["close"] == 201
    assert report["sma_20"] == 191.5
    assert report["sma_50"] == 176.5
    assert report["sma_200"] == 101.5
    assert report["rsi_14"] == 100


def test_falling_and_flat_series_do_not_divide_by_zero():
    assert compute({"closes": {"AAA": closes(range(30, 0, -1))}})["rsi_14"] == 0
    assert compute({"closes": {"AAA": closes([50] * 30)}})["rsi_14"] == 50


def test_insufficient_indicator_warmup_is_reported():
    report = compute({"closes": {"AAA": closes(range(1, 21))}})
    assert report["sma_20"] == 10.5
    assert report["sma_50"] is None
    assert report["sma_200"] is None
    assert report["observations"] == 20
    with pytest.raises(ValueError, match="20"):
        compute({"closes": {"AAA": closes([50] * 19)}})
