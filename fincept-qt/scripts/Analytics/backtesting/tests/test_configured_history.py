import importlib
import sys
from types import SimpleNamespace

import pandas as pd
import pytest

from base.configured_history import selected_history_source, use_configured_history
from base.price_store import get_bars


@pytest.fixture
def provider_calls(monkeypatch):
    calls = []

    def fetch_history(provider, symbol, start, end, interval):
        calls.append((provider, symbol, start, end, interval))
        if symbol == "MISSING":
            return {"code": "unsupported", "error": "Symbol unavailable"}
        dates = pd.bdate_range(start, end, inclusive="left", tz="UTC")
        return [
            {"timestamp": d.timestamp(), "trading_date": d.date().isoformat(),
             "open": 100 + n, "high": 102 + n, "low": 99 + n, "close": 101 + n,
             "volume": 1000}
            for n, d in enumerate(dates)
        ]

    def unexpected_yahoo(*args, **kwargs):
        pytest.fail("An explicitly selected alternative must not read the Yahoo store")

    monkeypatch.setitem(sys.modules, "backtest_market_history", SimpleNamespace(fetch_history=fetch_history))
    monkeypatch.setattr("base.price_store.PriceStore.get", unexpected_yahoo)
    return calls


def test_shared_prices_pin_one_source_and_memoize(provider_calls):
    @use_configured_history
    def dispatch(command, args):
        first = get_bars(["000001.SS", "MISSING"], "2023-01-03", "2023-01-05")
        assert first.adjust == "none"
        assert list(first.frames["000001.SS"].index.day) == [3, 4, 5]
        assert first.provenance["000001.SS"]["source"] == "longbridge"
        assert first.errors["MISSING"].code == "UNSUPPORTED"
        first.frames["000001.SS"].loc["2023-01-03", "Close"] = 0
        repeat = get_bars(["000001.SS"], "2023-01-03", "2023-01-05")
        assert repeat.frames["000001.SS"].loc["2023-01-03", "Close"] == 101
        assert repeat.provenance["000001.SS"]["fromCache"]

    dispatch("test", {"historyDataSource": "longbridge"})
    assert selected_history_source() is None
    assert provider_calls == [
        ("longbridge", "000001.SS", "2023-01-03", "2023-01-06", "1d"),
        ("longbridge", "MISSING", "2023-01-03", "2023-01-06", "1d"),
    ]


def test_vectorbt_dispatch_uses_selected_history_for_symbol_and_benchmark(provider_calls):
    dispatch = importlib.import_module("vectorbt.vectorbt_provider").dispatch
    result = dispatch("run_backtest", {
        "symbols": ["000001.SS"],
        "benchmarkSymbol": "000300.SS",
        "historyDataSource": "longbridge",
        "historyDataSourceName": "Longbridge",
        "startDate": "2023-01-03",
        "endDate": "2023-06-30",
        "interval": "1d",
        "initialCapital": 100000,
        "riskFreeSource": "rate",
        "strategy": {"type": "sma_crossover", "params": {"fastPeriod": 3, "slowPeriod": 5}},
    })
    assert result["success"], result
    data = result["data"]
    assert not data["usingSyntheticData"]
    assert data["provenance"]["dataSource"] == "longbridge"
    assert data["provenance"]["adjustment"] == "none"
    assert any(w["code"] == "UNADJUSTED_PROVIDER_PRICES" for w in data["warnings"])
    assert {call[1] for call in provider_calls} == {"000001.SS", "000300.SS"}
    assert {call[0] for call in provider_calls} == {"longbridge"}


@pytest.mark.parametrize("engine", ["vectorbt", "fincept", "backtestingpy", "bt", "zipline"])
def test_historical_data_dispatch_uses_selected_provider(provider_calls, engine):
    dispatch = importlib.import_module(f"{engine}.{engine}_provider").dispatch
    result = dispatch("get_historical_data", {
        "symbols": ["000001.SS"],
        "historyDataSource": "longbridge",
        "startDate": "2023-01-03",
        "endDate": "2023-01-05",
        "interval": "1d",
    })
    assert result["success"], result
    assert len(result["data"][0]["data"]) == 3
    assert provider_calls == [("longbridge", "000001.SS", "2023-01-03", "2023-01-06", "1d")]
