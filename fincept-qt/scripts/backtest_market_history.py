"""Fetch exact date ranges from the selected read-only market data source."""

from datetime import date, datetime, time, timedelta, timezone
import importlib
import json
import os
from pathlib import Path
import subprocess
import sys
from zoneinfo import ZoneInfo

import fincept_json


_BROKER_MODULES = {"longbridge": "longbridge_equity_feed", "futu": "futu_equity_feed", "massive": "polygon_io_data"}
_VENV2 = {"longbridge", "futu"}
_CALENDAR_INTERVALS = {"1d", "1wk", "1mo"}
_INTERVALS = _CALENDAR_INTERVALS | {"1m", "2m", "5m", "15m", "30m", "1h", "2h", "4h"}


def _error(message, code):
    return {"error": message, "code": code}


def _exchange_zone(symbol):
    if symbol.endswith(".HK") or symbol.startswith("HK.") or symbol in {"^HSI", "^HSCE", "^HSTECH"}:
        return "Asia/Hong_Kong"
    if symbol.endswith((".SH", ".SS", ".SZ")) or symbol.startswith(("SH.", "SZ.")):
        return "Asia/Shanghai"
    if symbol.endswith("=X") or "-" in symbol and symbol.rsplit("-", 1)[-1] in {"USD", "USDT", "USDC", "EUR"}:
        return "UTC"
    return "America/New_York"


def _via_managed_python(python, provider, symbol, start, end, interval):
    try:
        result = subprocess.run([python, str(Path(__file__).resolve()), provider, symbol, start, end, interval],
                                capture_output=True, text=True, encoding="utf-8", timeout=150, check=False)
        for line in reversed(result.stdout.splitlines()):
            try:
                body = json.loads(line)
            except ValueError:
                continue
            if isinstance(body, (dict, list)):
                return body
    except (OSError, subprocess.SubprocessError, UnicodeError):
        pass
    return _error("Could not load this provider using Fincept's analytics Python environment.", "upstream_down")


def _normalize(rows, symbol, start, end, interval, provider):
    exchange_timezone = _exchange_zone(symbol)
    exchange_zone = ZoneInfo(exchange_timezone)
    calendar = interval in _CALENDAR_INTERVALS
    bars = {}
    for row in rows:
        stamp = row.get("timestamp")
        if not isinstance(stamp, (int, float)):
            continue
        try:
            instant = datetime.fromtimestamp(stamp, timezone.utc)
            if calendar and row.get("trading_date"):
                day = date.fromisoformat(row["trading_date"])
            elif calendar and provider != "massive":
                day = instant.date()
            else:
                day = instant.astimezone(exchange_zone).date()
        except (ValueError, OverflowError, OSError):
            continue
        if not start <= day < end:
            continue
        if calendar:
            stamp = int(datetime.combine(day, time.min, timezone.utc).timestamp())
        bars[stamp] = {**row, "timestamp": stamp, "trading_date": day.isoformat(),
                       "exchange_timezone": exchange_timezone}
    if not bars:
        return _error(f"{provider}: no {interval} bars for {symbol} in the requested date range.", "no_data")
    result = [bar for _, bar in sorted(bars.items())]
    actual_start = date.fromisoformat(result[0]["trading_date"])
    actual_end = date.fromisoformat(result[-1]["trading_date"])
    slack = timedelta(days={"1mo": 35, "1wk": 14}.get(interval, 10))
    expected_end = min(end - timedelta(days=1), datetime.now(exchange_zone).date())
    if actual_start - start > slack or expected_end - actual_end > slack:
        return _error(f"{provider} returned {symbol} only from {actual_start} to {actual_end}. "
                      "Choose a date range covered by this source or select a different history source.", "partial_history")
    return result


def fetch_history(provider, symbol, start, end, interval):
    """Return normalized OHLCV, or an error for the selected provider only.

    Both date arguments are ISO dates. Start is inclusive, end is exclusive.
    Daily bars retain the provider's trading date at midnight UTC.
    """
    symbol = symbol.strip().upper()
    interval = {"60m": "1h", "1w": "1wk"}.get(interval, interval)
    try:
        first, stop = date.fromisoformat(start), date.fromisoformat(end)
    except (TypeError, ValueError):
        return _error("Backtest dates must be valid ISO dates.", "bad_args")
    if not symbol or stop <= first or interval not in _INTERVALS:
        return _error("Invalid backtest symbol, date range, or interval.", "bad_args")
    managed_python = os.environ.get("FINCEPT_BACKTEST_HISTORY_PYTHON")
    if provider in _VENV2 and managed_python:
        if Path(managed_python).parent.parent.resolve() != Path(sys.prefix).resolve():
            return _via_managed_python(managed_python, provider, symbol, start, end, interval)
    last = stop - timedelta(days=1)
    try:
        if provider in _BROKER_MODULES:
            feed = importlib.import_module(_BROKER_MODULES[provider])
            rows = feed.history_range(symbol, first, last, interval)
        else:
            import equity_market_data
            rows = equity_market_data.history_range(provider, symbol, first, last, interval)
        if isinstance(rows, dict):
            return rows
        return _normalize(rows, symbol, first, stop, interval, provider)
    except (ImportError, AttributeError, KeyError, TypeError, ValueError, OSError):
        return _error(f"{provider} could not return historical data for {symbol}.", "upstream_down")


if __name__ == "__main__":
    args = sys.argv[1:]
    result = fetch_history(*args) if len(args) == 5 else _error("Expected provider, symbol, start, end and interval.", "bad_args")
    fincept_json.emit(result)
