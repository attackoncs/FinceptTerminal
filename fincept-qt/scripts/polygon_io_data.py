"""
Polygon.io Data Fetcher
US stocks OHLCV, trades, quotes, market-wide aggregates, options, crypto,
and forex data via the Polygon.io REST API.
"""
import sys
import json
import os
import re
from datetime import date, datetime, timedelta, timezone
from urllib.parse import parse_qsl, urlsplit
from zoneinfo import ZoneInfo
import requests
from typing import Dict, Any, Optional, List

import fincept_connector as fc

API_KEY = os.environ.get('POLYGON_API_KEY', '')
BASE_URL = "https://api.polygon.io/v2"

SERVICE = "Polygon.io"
KEY_ENV = "POLYGON_API_KEY"

session = fc.http_session()


def _make_request(endpoint: str, params: Dict = None) -> Any:
    """GET `endpoint` (relative to /v2, or an absolute URL) with the API key."""
    if not API_KEY:
        return fc.missing_key(SERVICE, "https://polygon.io/dashboard/signup", KEY_ENV)
    url = f"{BASE_URL}/{endpoint}" if not endpoint.startswith('http') else endpoint
    if params is None:
        params = {}
    params["apiKey"] = API_KEY
    try:
        response = session.get(url, params=params, timeout=30)
        response.raise_for_status()
        data = response.json()
    except requests.exceptions.RequestException as e:
        error = {"error": fc.request_error(SERVICE, e, KEY_ENV, API_KEY)}
        status = e.response.status_code if e.response is not None else None
        if status == 429:
            error["code"] = "rate_limited"
        elif status == 404:
            error["code"] = "not_found"
        elif isinstance(e, (requests.exceptions.ConnectionError, requests.exceptions.Timeout)):
            error["code"] = "network"
        return error
    except ValueError:
        return {"error": f"{SERVICE} returned a response that is not JSON"}
    # Polygon reports some failures (e.g. plan limits) as 200 + status "ERROR".
    if isinstance(data, dict) and str(data.get("status", "")).upper() in {"ERROR", "NOT_AUTHORIZED", "NOT_FOUND"}:
        return {"error": f"{SERVICE}: {fc.scrub(data.get('error') or data.get('message') or 'request failed', API_KEY)}"}
    return data


def _make_request_v3(endpoint: str, params: Dict = None) -> Any:
    return _make_request(f"https://api.polygon.io/v3/{endpoint}", params)


def get_aggregates(ticker: str, multiplier: str = "1", timespan: str = "day", from_date: str = "2024-01-01", to_date: str = "2024-12-31") -> Any:
    endpoint = f"aggs/ticker/{ticker.upper()}/range/{multiplier}/{timespan}/{from_date}/{to_date}"
    return _make_request(endpoint, {"adjusted": "true", "sort": "asc", "limit": 5000})


def get_daily_open_close(ticker: str, date: str) -> Any:
    endpoint = f"aggs/open-close/{ticker.upper()}/{date}"
    return _make_request(endpoint, {"adjusted": "true"})


def get_grouped_daily(date: str) -> Any:
    endpoint = f"aggs/grouped/locale/us/market/stocks/{date}"
    return _make_request(endpoint, {"adjusted": "true"})


def get_ticker_details(ticker: str) -> Any:
    return _make_request_v3(f"reference/tickers/{ticker.upper()}")


def get_market_status() -> Any:
    return _make_request("https://api.polygon.io/v1/marketstatus/now")


def get_crypto_daily(ticker: str, date: str) -> Any:
    endpoint = f"aggs/open-close/crypto/{ticker.upper()}/{date}"
    return _make_request(endpoint)


# Equity Research consumes the same quote/info/candle JSON shape for every provider.
_MASSIVE = "https://api.massive.com"
_NO_DATA = {"error": "Massive returned no data for this symbol and request.", "code": "no_data"}
_INTERVALS = {
    "1m": (1, "minute"), "5m": (5, "minute"), "15m": (15, "minute"),
    "30m": (30, "minute"), "1h": (1, "hour"),
    "1d": (1, "day"), "1wk": (1, "week"), "1mo": (1, "month"),
}
_DAYS = {
    "1d": 1, "5d": 5, "1mo": 31, "3mo": 92, "6mo": 183,
    "1y": 365, "2y": 730, "5y": 1826, "10y": 3652,
}
_SHARED_INDICES = {
    "^GSPC": "I:SPX",
    "^IXIC": "I:COMP",
    "^DJI": "I:DJI",
    "^NDX": "I:NDX",
    "^VIX": "I:VIX",
}


def _research_ticker(symbol):
    # Reject Yahoo venue suffixes, indices and currency/crypto pairs explicitly.
    # US share classes such as BRK-B are represented as BRK.B at Massive.
    ticker = symbol.upper().replace("-", ".")
    if re.fullmatch(r"[A-Z][A-Z0-9]*(?:\.[AB])?", ticker):
        return ticker
    return None


def _research_quote(symbol, ticker):
    response = _make_request(f"{_MASSIVE}/v2/snapshot/locale/us/markets/stocks/tickers/{ticker}")
    if "error" in response:
        return response
    snapshot = response.get("ticker") or {}
    trade, minute = snapshot.get("lastTrade") or {}, snapshot.get("min") or {}
    day, previous = snapshot.get("day") or {}, snapshot.get("prevDay") or {}
    price = trade.get("p") or minute.get("c") or day.get("c")
    timestamp = (trade.get("t") or 0) // 1_000_000_000 or (minute.get("t") or 0) // 1000
    if not price:
        # A cleared snapshot can still carry the last completed session.
        price, timestamp = previous.get("c"), (previous.get("t") or 0) // 1000
        day = {}
    if not price:
        return _NO_DATA
    close = previous.get("c") or 0
    change = price - close if close else 0
    return {
        "symbol": symbol, "price": price, "timestamp": timestamp,
        "change": change, "change_percent": 100 * change / close if close else 0,
        "open": day.get("o"), "high": day.get("h"), "low": day.get("l"),
        "volume": day.get("v"), "previous_close": close,
    }


def _research_info(symbol, ticker):
    response = _make_request(f"{_MASSIVE}/v3/reference/tickers/{ticker}")
    if "error" in response:
        return response
    info = response.get("results") or {}
    if not info:
        return _NO_DATA
    return {
        "symbol": symbol, "company_name": info.get("name"), "description": info.get("description"),
        "currency": (info.get("currency_name") or "").upper(), "exchange": info.get("primary_exchange"),
        "website": info.get("homepage_url"), "industry": info.get("sic_description"),
        "market_cap": info.get("market_cap"), "employees": info.get("total_employees"),
        "shares_outstanding": info.get("weighted_shares_outstanding"),
    }


def _research_history(ticker, period, interval, date_range=None):
    if interval not in _INTERVALS or (date_range is None and period not in _DAYS and period != "max"):
        return {"error": "Unsupported Massive history period or interval."}
    multiplier, timespan = _INTERVALS[interval]
    today = date.today()
    if date_range is not None:
        start, today = date_range
        starts = [start]
    elif timespan in ("minute", "hour"):
        # Preserve the export dialog's 60-day intraday bound. Widen the initial
        # 1D/5D request to cover weekends, then keep the latest available sessions.
        cap = 60
        lookback = {"1d": 7, "5d": 15}.get(period, min(_DAYS.get(period, cap), cap))
        starts = [today - timedelta(days=lookback)]
    elif period == "max":
        # Retry with shorter ranges only when the plan rejects the requested timeframe.
        starts = [date(1900, 1, 1), *(today - timedelta(days=days) for days in (7300, 3650, 1825, 729))]
    else:
        starts = [today - timedelta(days=_DAYS[period])]
    for start in starts:
        path = f"/v2/aggs/ticker/{ticker}/range/{multiplier}/{timespan}/{start}/{today}"
        response = _make_request(_MASSIVE + path, {"adjusted": "false" if date_range else "true",
                                                  "sort": "asc", "limit": 50000})
        if "timeframe" not in response.get("error", "").lower():
            break
    rows = []
    seen_cursors = set()
    while True:
        if "error" in response:
            return response
        rows.extend(response.get("results") or [])
        if not response.get("next_url"):
            break
        next_url = urlsplit(response["next_url"])
        cursor = dict(parse_qsl(next_url.query)).get("cursor")
        if next_url.path != path or not cursor or cursor in seen_cursors or len(seen_cursors) >= 50:
            return {"error": "Massive returned an invalid history cursor."}
        seen_cursors.add(cursor)
        response = _make_request(_MASSIVE + path, {"cursor": cursor})
    if not rows:
        return _NO_DATA
    if period in ("1d", "5d") and timespan in ("minute", "hour"):
        exchange_tz = ZoneInfo("America/New_York")
        sessions = [
            datetime.fromtimestamp(bar["t"] / 1000, timezone.utc).astimezone(exchange_tz).date()
            for bar in rows
        ]
        keep = set(sorted(set(sessions))[-_DAYS[period]:])
        rows = [bar for bar, session in zip(rows, sessions) if session in keep]
    return [
        {"timestamp": bar["t"] // 1000, "open": bar["o"], "high": bar["h"],
         "low": bar["l"], "close": bar["c"], "volume": bar.get("v", 0)}
        for bar in rows
    ]


def history_range(symbol, start, end, interval):
    ticker = _SHARED_INDICES.get(symbol) or _research_ticker(symbol)
    if not ticker:
        return {"error": "Massive does not cover this symbol.", "code": "unsupported"}
    return _research_history(ticker, "range", interval, (start, end))


def _research_data(command, symbol, *args):
    ticker = _research_ticker(symbol)
    if not ticker:
        return {"error": "Massive Stocks supports US-listed securities. Use Yahoo Finance for this symbol.",
                "code": "unsupported"}
    if command == "research_quote":
        return _research_quote(symbol, ticker)
    if command == "research_info":
        return _research_info(symbol, ticker)
    if command == "research_historical_period":
        return _research_history(ticker, *args)
    return {"error": f"Unknown research command: {command}"}


def _shared_market_data(command, symbol, *args):
    ticker = _SHARED_INDICES.get(symbol)
    if ticker is None:
        return _research_data("research_" + command, symbol, *args)
    if command == "historical_period":
        return _research_history(ticker, *args)
    if command == "info":
        return _research_info(symbol, ticker)
    if command != "quote":
        return {"error": "Unsupported Massive index operation.", "code": "unsupported"}
    response = _make_request(f"{_MASSIVE}/v3/snapshot/indices", {"ticker": ticker})
    if "error" in response:
        return response
    for item in response.get("results") or []:
        if item.get("ticker") != ticker or not isinstance(item.get("value"), (int, float)):
            continue
        session = item.get("session") or {}
        return {
            "symbol": symbol, "name": item.get("name"), "quote_type": "INDEX",
            "price": item["value"], "timestamp": (item.get("last_updated") or 0) // 1_000_000_000,
            "open": session.get("open"), "high": session.get("high"), "low": session.get("low"),
            "change": session.get("change"), "change_percent": session.get("change_percent"),
            "previous_close": session.get("previous_close"),
        }
    return _NO_DATA


def main(args=None):
    if args is None:
        args = sys.argv[1:]
    if not args:
        print(json.dumps({"error": "No command provided"}))
        return
    command = args[0]
    result = {"error": f"Unknown command: {command}"}

    if command.startswith("shared_"):
        result = _shared_market_data(command.removeprefix("shared_"), *args[1:])
    elif command.startswith("research_"):
        result = _research_data(*args)
    elif command == "aggregates":
        ticker = args[1] if len(args) > 1 else "AAPL"
        multiplier = args[2] if len(args) > 2 else "1"
        timespan = args[3] if len(args) > 3 else "day"
        from_date = args[4] if len(args) > 4 else "2024-01-01"
        to_date = args[5] if len(args) > 5 else "2024-12-31"
        result = get_aggregates(ticker, multiplier, timespan, from_date, to_date)
    elif command == "daily":
        ticker = args[1] if len(args) > 1 else "AAPL"
        date = args[2] if len(args) > 2 else "2024-01-02"
        result = get_daily_open_close(ticker, date)
    elif command == "grouped":
        date = args[1] if len(args) > 1 else "2024-01-02"
        result = get_grouped_daily(date)
    elif command == "details":
        ticker = args[1] if len(args) > 1 else "AAPL"
        result = get_ticker_details(ticker)
    elif command == "status":
        result = get_market_status()
    elif command == "crypto":
        ticker = args[1] if len(args) > 1 else "BTC-USD"
        date = args[2] if len(args) > 2 else "2024-01-02"
        result = get_crypto_daily(ticker, date)

    print(json.dumps(result))


if __name__ == "__main__":
    main()
