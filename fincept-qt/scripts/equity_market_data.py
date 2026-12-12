"""Normalize stock-market connector responses for Equity Research."""
from datetime import date, datetime, timedelta, timezone
import importlib
import math
import os
import re
import sys

import requests

import fincept_connector as fc
import fincept_json

_PERIOD_DAYS = {"1d": 1, "5d": 5, "1mo": 31, "3mo": 92, "6mo": 183,
                "1y": 365, "2y": 730, "5y": 1826, "10y": 3652}
_TWELVE_INTERVALS = {"1m": "1min", "5m": "5min", "15m": "15min",
                     "30m": "30min", "1h": "1h", "1d": "1day",
                     "1wk": "1week", "1mo": "1month"}
_TWELVE_PAGE_SIZE = 5000
_BAR_FIELDS = ("open", "high", "low", "close", "volume")
_QUOTE_FIELDS = ("price", "change", "change_percent", "open", "high", "low",
                 "previous_close", "volume")
_NO_DATA = {"error": "The selected provider returned no data for this symbol and request.",
            "code": "no_data"}
_US_MICS = {"XNAS", "XNYS", "XASE", "ARCX", "BATS", "IEXG", "XNGS", "XNMS", "XNCM",
            "XOTC", "OOTC", "OTCM", "PINX"}
_EODHD_INDICES = {"^GSPC": ("GSPC", "USD"), "^VIX": ("VIX", "USD"), "^IXIC": ("IXIC", "USD"),
                  "^DJI": ("DJI", "USD"), "^STOXX50E": ("STOXX50E", "EUR"), "^N225": ("N225", "JPY")}
_EODHD_FRONT_FUTURES = {"GC=F", "SI=F", "HG=F", "CL=F", "RB=F", "ZC=F", "BZ=F", "NG=F"}


def _unsupported(message):
    return {"error": message, "code": "unsupported"}


def _number(value):
    try:
        number = float(str(value).removesuffix("%"))
    except (TypeError, ValueError, OverflowError):
        return None
    return number if math.isfinite(number) else None


def _timestamp(value):
    if isinstance(value, (int, float)):
        return int(value) if math.isfinite(value) and value > 0 else None
    try:
        parsed = datetime.fromisoformat(value.replace("Z", "+00:00"))
    except (AttributeError, ValueError):
        return None
    if parsed.tzinfo is None:
        parsed = parsed.replace(tzinfo=timezone.utc)
    return int(parsed.timestamp())


def _quote(symbol, row, source_keys, timestamp):
    values = {field: _number(row.get(key)) for field, key in zip(_QUOTE_FIELDS, source_keys)}
    price = values["price"]
    if price is None or price <= 0:
        return _NO_DATA
    return {"symbol": symbol, "timestamp": _timestamp(timestamp), **values}


def _candles(rows, timestamp_key, source_keys=_BAR_FIELDS):
    candles = {}
    for row in rows:
        if not isinstance(row, dict):
            continue
        timestamp = _timestamp(row.get(timestamp_key))
        values = {field: _number(row.get(key)) for field, key in zip(_BAR_FIELDS, source_keys)}
        if timestamp is None or any(values[field] is None for field in _BAR_FIELDS[:4]):
            continue
        candles[timestamp] = {"timestamp": timestamp, **values}
    return sorted(candles.values(), key=lambda bar: bar["timestamp"])


def _history_dates(period, interval):
    today = datetime.now(timezone.utc).date()
    if period == "max":
        return date(1900, 1, 1), today
    days = _PERIOD_DAYS[period]
    if period in ("1d", "5d"):
        days = 7 if period == "1d" else 15
    if interval in ("1m", "5m", "15m", "30m", "1h"):
        days = min(days, 60)
    return today - timedelta(days=days), today


def _trim_sessions(candles, period):
    if period not in ("1d", "5d"):
        return candles
    sessions = [_session_date(bar["timestamp"]) for bar in candles]
    keep = set(sorted(set(sessions))[-_PERIOD_DAYS[period]:])
    return [bar for bar, session in zip(candles, sessions) if session in keep]


def _session_date(timestamp):
    return datetime.fromtimestamp(timestamp, timezone.utc).date()


def _error(payload, secret):
    if not isinstance(payload, dict) or "error" not in payload:
        return None
    hint = payload.get("code")
    message = fc.scrub(payload["error"], secret)
    code = {"429": "rate_limited", "401": "auth_failed", "403": "auth_failed",
            "404": "no_data", "unsupported": "unsupported"}.get(str(hint), fc.classify_error(message, hint))
    return {"error": message, "code": code}


def _finnhub(module, symbol, operation):
    payload = module.get_quote(symbol) if operation == "quote" else module.get_company_profile(symbol)
    error = _error(payload, module.API_KEY)
    if error:
        return error
    if operation == "quote":
        return _quote(symbol, payload, ("c", "d", "dp", "o", "h", "l", "pc", "volume"), payload.get("t"))
    if not payload.get("name"):
        return _NO_DATA
    market_cap = _number(payload.get("marketCapitalization"))
    return {"symbol": symbol, "company_name": payload["name"], "industry": payload.get("finnhubIndustry"),
            "website": payload.get("weburl"), "country": payload.get("country"), "currency": payload.get("currency"),
            "exchange": payload.get("exchange"), "market_cap": market_cap * 1_000_000 if market_cap else None}


def _twelve(module, symbol, operation, *args, market_pair=None, date_range=None):
    query = {"symbol": market_pair or symbol, "apikey": module.API_KEY}
    if market_pair is None:
        query["country"] = "United States"
    if operation == "quote":
        payload = module._make_request("quote", query)
        error = _error(payload, module.API_KEY)
        if error:
            return error
        quote = _quote(symbol, payload, ("close", "change", "percent_change", "open", "high", "low",
                                         "previous_close", "volume"),
                       payload.get("timestamp") or payload.get("datetime"))
        if "error" in quote:
            return quote
        return {**quote, "exchange": payload.get("exchange"), "currency": payload.get("currency"),
                "name": payload.get("name")}
    period, interval = args
    start, end = date_range or _history_dates(period, interval)
    intraday = interval in ("1m", "5m", "15m", "30m", "1h")
    if intraday and period == "max":
        start = end - timedelta(days=60)
    query = {**query, "interval": _TWELVE_INTERVALS[interval], "start_date": start.isoformat(),
             "end_date": f"{end} 23:59:59" if intraday else (end + timedelta(days=1)).isoformat(),
             "timezone": "UTC", "outputsize": _TWELVE_PAGE_SIZE, "adjust": "none", "order": "desc"}
    rows = []
    for _ in range(8):
        payload = module._make_request("time_series", query)
        error = _error(payload, module.API_KEY)
        if error:
            return error
        series = payload.get("values") or []
        rows.extend(series)
        if len(series) < _TWELVE_PAGE_SIZE:
            return _trim_sessions(_candles(rows, "datetime"), period)
        oldest = min(row["datetime"] for row in series)
        if oldest >= query["end_date"]:
            return {"error": "Twelve Data returned an invalid history page.", "code": "upstream_down"}
        query = {**query, "end_date": oldest}
    return _unsupported("Twelve Data returned too many rows. Choose a shorter history range.")


def _alpha(module, symbol, operation, *args, date_range=None):
    params = {"symbol": symbol, "apikey": module.API_KEY}
    if operation == "quote":
        payload = module._make_request(module.BASE_URL, {**params, "function": "GLOBAL_QUOTE"})
        error = _error(payload, module.API_KEY)
        if error:
            return error
        quote = payload.get("Global Quote") or {}
        return _quote(symbol, quote, ("05. price", "09. change", "10. change percent", "02. open", "03. high",
                                      "04. low", "08. previous close", "06. volume"),
                      quote.get("07. latest trading day"))
    period, interval = args
    start, _ = date_range or _history_dates(period, interval)
    payload = module._make_request(module.BASE_URL, {**params, "function": "TIME_SERIES_DAILY",
                                                     "outputsize": "full" if date_range is not None else "compact"})
    error = _error(payload, module.API_KEY)
    if error:
        return error
    rows = ({"date": day, **row} for day, row in (payload.get("Time Series (Daily)") or {}).items()
            if day >= start.isoformat())
    return _trim_sessions(_candles(rows, "date", ("1. open", "2. high", "3. low", "4. close", "5. volume")), period)


def _marketstack_rows(module, symbol, start, end):
    url = "https://api.marketstack.com/v2/eod"
    query = {"access_key": module.API_KEY, "symbols": symbol, "limit": 1000,
             "date_from": start, "date_to": end}
    offset = 0
    rows = []
    while True:
        payload = module._make_request(url, {**query, "offset": offset})
        error = _error(payload, module.API_KEY)
        if error:
            return error
        batch = payload.get("data") or []
        rows.extend(row for row in batch if row.get("exchange") in _US_MICS)
        offset += len(batch)
        total = (payload.get("pagination") or {}).get("total") or offset
        if not batch or offset >= total:
            break
        if offset >= 10_000:
            return _unsupported("Marketstack returned too many rows. Choose a shorter history range.")
    venues = {row["exchange"] for row in rows}
    if len(venues) > 1:
        return _unsupported("Marketstack returned multiple listings for this symbol.")
    return rows


def _eod(module, symbol, operation, *args, instrument=None, date_range=None):
    provider = module.__name__
    if operation == "info":
        payload = module.get_ticker_metadata(symbol)
        error = _error(payload, module.API_KEY)
        if error:
            return error
        if not payload.get("name"):
            return _NO_DATA
        return {"symbol": symbol, "company_name": payload["name"], "description": payload.get("description"),
                "exchange": payload.get("exchangeCode")}
    period, interval = ("5d", "1d") if operation == "quote" else args
    start, end = date_range or _history_dates(period, interval)
    if period == "max" and provider in {"eodhd_data", "marketstack_data"}:
        # Max uses the documented free depth. Explicit wider ranges are sent as
        # requested so an entitled account can still use its deeper history.
        start = end - timedelta(days=365)
    if provider == "eodhd_data":
        ticker, exchange = instrument[:2] if instrument is not None else (symbol, "US")
        payload = module.get_eod_data(ticker, exchange=exchange, from_date=start.isoformat(), to_date=end.isoformat())
    elif provider == "tiingo_data":
        payload = module.get_daily_prices(symbol, start_date=start.isoformat(), end_date=end.isoformat())
    elif provider == "intrinio_data":
        payload = _intrinio_rows(module, symbol, start, end, operation == "quote")
    else:
        payload = _marketstack_rows(module, symbol, start.isoformat(), end.isoformat())
    error = _error(payload, module.API_KEY)
    if error:
        return error
    candles = _trim_sessions(_candles(payload, "date"), period)
    if operation != "quote" or not candles:
        return candles
    previous = candles[-2]["close"] if len(candles) > 1 else None
    latest = candles[-1]
    price = latest["close"]
    change = price - previous if previous else None
    row = {**latest, "previous_close": previous, "price": price, "change": change,
           "change_percent": change * 100 / previous if previous else None}
    quote = _quote(symbol, row, _QUOTE_FIELDS, latest["timestamp"])
    if instrument is not None and "error" not in quote:
        quote.update({"quote_type": instrument[2], "currency": instrument[3],
                      "market_date": _session_date(latest["timestamp"]).isoformat()})
    return quote


def _eodhd_shared_instrument(symbol):
    if symbol == "^TNX":
        return "US10Y", "GBOND", "YIELD", None
    if symbol in _EODHD_INDICES:
        ticker, currency = _EODHD_INDICES[symbol]
        return ticker, "INDX", "INDEX", currency
    if symbol in _EODHD_FRONT_FUTURES:
        return symbol[:-2], "COMM", "FUTURE", "USD"
    if re.fullmatch(r"[A-Z]{3}(?:[A-Z]{3})?=X", symbol):
        ticker = symbol[:-2]
        if len(ticker) == 3:
            ticker = "USD" + ticker
        return ticker, "FOREX", "CURRENCY", ticker[-3:]
    return None


def _fetch_shared_eodhd(operation, symbol, *args):
    instrument = _eodhd_shared_instrument(symbol)
    if instrument is None:
        return fetch("eod-historical", operation, symbol, *args)
    if not ((operation == "quote" and not args) or (
        operation == "historical_period" and len(args) == 2
        and (args[0] in _PERIOD_DAYS or args[0] == "max") and args[1] == "1d"
    )):
        return _unsupported("EODHD provides end-of-day quotes and daily history for this instrument.")
    try:
        return _eod(importlib.import_module("eodhd_data"), symbol, operation, *args, instrument=instrument) or _NO_DATA
    except (AttributeError, KeyError, TypeError, ValueError, OverflowError):
        return {"error": "EODHD returned an unexpected response.", "code": "upstream_down"}


def _intrinio_rows(module, symbol, start, end, quote):
    path = f"securities/{symbol}/prices"
    query = {"api_key": module.API_KEY, "page_size": 100 if quote else 1000, "start_date": start.isoformat(),
             "end_date": end.isoformat()}
    rows = []
    cursors = set()
    while True:
        payload = module._make_request(path, query)
        error = _error(payload, module.API_KEY)
        if error:
            return error
        security = payload.get("security") or {}
        mic = security.get("exchange_mic") or security.get("exchange")
        if mic and mic not in _US_MICS:
            return _unsupported("Intrinio returned a non-US listing for this symbol.")
        rows.extend(row for row in (payload.get("stock_prices") or []) if not row.get("intraperiod"))
        cursor = payload.get("next_page")
        if not cursor or (quote and len(rows) >= 2):
            return rows
        if cursor in cursors or len(cursors) >= 20:
            return {"error": "Intrinio returned an invalid or excessive history cursor.", "code": "upstream_down"}
        cursors.add(cursor)
        query = {**query, "next_page": cursor}


_FINAGE_INTERVALS = {"1m": (1, "minute"), "5m": (5, "minute"), "15m": (15, "minute"),
                     "30m": (30, "minute"), "1h": (1, "hour"), "1d": (1, "day"),
                     "1wk": (1, "week"), "1mo": (1, "month")}
_finage_session = fc.http_session()


def _finage_request(path, params):
    key_env = "FINAGE_API_KEY"
    key = os.environ.get(key_env, "")
    if not key:
        return fc.missing_key("Finage", "https://finage.co.uk/", key_env)
    try:
        response = _finage_session.get(f"https://api.finage.co.uk/{path}",
                                       params={**params, "apikey": key}, timeout=30)
        response.raise_for_status()
        payload = response.json()
    except requests.exceptions.RequestException as exc:
        return {"error": fc.request_error("Finage", exc, key_env, key)}
    except ValueError:
        return {"error": "Finage returned invalid JSON.", "code": "upstream_down"}
    return _error(payload, key) or payload


def _finage(_module, symbol, operation, *args, date_range=None):
    if operation == "quote":
        quote = _finage_request(f"last/trade/stock/{symbol}", {})
        if "error" in quote:
            return quote
        millis = _number(quote.get("timestamp"))
        return _quote(symbol, quote, ("price",), millis / 1000 if millis is not None else None)
    period, interval = args
    multiplier, timespan = _FINAGE_INTERVALS[interval]
    start, end = date_range or _history_dates(period, interval)
    if period == "max" and timespan in {"minute", "hour"}:
        start = end - timedelta(days=60)
    payload = _finage_request(f"agg/stock/{symbol}/{multiplier}/{timespan}/{start}/{end}",
                               {"limit": 50000, "sort": "asc"})
    if "error" in payload:
        return payload
    rows = ({**row, "timestamp": millis / 1000}
            for row in (payload.get("results") or []) if (millis := _number(row.get("t"))) is not None)
    return _trim_sessions(_candles(rows, "timestamp", ("o", "h", "l", "c", "v")), period)


_PROVIDERS = {
    "finnhub": ("finnhub_data", _finnhub, {"quote", "info"}),
    "twelve-data": ("twelve_data", _twelve, {"quote", "historical_period"}),
    "alpha-vantage": ("alpha_vantage_extra_data", _alpha, {"quote", "historical_period"}),
    "eod-historical": ("eodhd_data", _eod, {"quote", "historical_period"}),
    "marketstack": ("marketstack_data", _eod, {"quote", "historical_period"}),
    "tiingo": ("tiingo_data", _eod, {"quote", "info", "historical_period"}),
    "intrinio": ("intrinio_data", _eod, {"quote", "historical_period"}),
    "finage": (None, _finage, {"quote", "historical_period"}),
}

_BROKER_FEEDS = {"longbridge": "longbridge_equity_feed", "futu": "futu_equity_feed"}


def fetch(provider, operation, symbol, *args):
    if provider in _BROKER_FEEDS:
        feed = importlib.import_module(_BROKER_FEEDS[provider])
        return feed.fetch(symbol, operation, *args)
    if provider not in _PROVIDERS:
        return _unsupported("Unknown Equity Research market data provider.")
    module_name, adapter, operations = _PROVIDERS[provider]
    if operation not in operations:
        return _unsupported("The selected provider does not offer this data in Equity Research.")
    symbol = symbol.strip().upper()
    # An explicit foreign suffix remains an error. Dropping it could return the same
    # ticker from another exchange and silently change the investment being analyzed.
    if not re.fullmatch(r"[A-Z][A-Z0-9]{0,14}", symbol):
        return _unsupported("This provider entry accepts US-listed stock symbols without exchange suffixes.")
    if operation == "historical_period":
        intervals = {"twelve-data": _TWELVE_INTERVALS, "finage": _FINAGE_INTERVALS}.get(provider, {"1d"})
        if len(args) != 2 or (args[0] not in _PERIOD_DAYS and args[0] != "max") or args[1] not in intervals:
            return _unsupported("The selected provider does not support this history range or interval.")
    elif args:
        return _unsupported("Unexpected arguments for the selected operation.")
    module = importlib.import_module(module_name) if module_name else None
    try:
        return adapter(module, symbol, operation, *args) or _NO_DATA
    except (AttributeError, KeyError, TypeError, ValueError, OverflowError):
        # Service payloads can change without notice. Do not emit the faulty payload
        # or the exception text, which may carry a request URL or a credential.
        return {"error": "The selected provider returned an unexpected response.", "code": "upstream_down"}


def _twelve_market_pair(symbol):
    if re.fullmatch(r"[A-Z]{6}=X", symbol):
        return f"{symbol[:3]}/{symbol[3:6]}"
    if re.fullmatch(r"[A-Z]{3}=X", symbol):
        return f"USD/{symbol[:3]}"
    if re.fullmatch(r"[A-Z0-9]{2,12}-(USD|EUR|GBP|JPY|USDT|USDC)", symbol):
        return symbol.replace("-", "/")
    return None


def fetch_shared(provider, operation, symbol, *args):
    if provider == "eod-historical":
        return _fetch_shared_eodhd(operation, symbol, *args)
    if provider != "twelve-data":
        return fetch(provider, operation, symbol, *args)
    pair = _twelve_market_pair(symbol)
    if pair is None:
        return fetch(provider, operation, symbol, *args)
    if (operation == "quote" and not args) or (
        operation == "historical_period" and len(args) == 2
        and (args[0] in _PERIOD_DAYS or args[0] == "max") and args[1] in _TWELVE_INTERVALS
    ):
        try:
            return _twelve(importlib.import_module("twelve_data"), symbol, operation, *args, market_pair=pair) or _NO_DATA
        except (AttributeError, KeyError, TypeError, ValueError, OverflowError):
            return {"error": "Twelve Data returned an unexpected response.", "code": "upstream_down"}
    return _unsupported("Twelve Data does not support this request for a currency pair.")


def history_range(provider, symbol, start, end, interval):
    entry = _PROVIDERS.get(provider)
    intervals = {"twelve-data": _TWELVE_INTERVALS, "finage": _FINAGE_INTERVALS}.get(provider, {"1d"})
    if not entry or "historical_period" not in entry[2] or interval not in intervals:
        return _unsupported("The selected provider does not support this backtest interval.")
    kwargs = {"date_range": (start, end)}
    if provider == "twelve-data":
        kwargs["market_pair"] = _twelve_market_pair(symbol)
    elif provider == "eod-historical":
        kwargs["instrument"] = _eodhd_shared_instrument(symbol)
    if not any(v for k, v in kwargs.items() if k != "date_range") and not re.fullmatch(r"[A-Z][A-Z0-9]{0,14}", symbol):
        return _unsupported("The selected provider does not cover this exact symbol.")
    module_name, adapter, _ = entry
    try:
        module = importlib.import_module(module_name) if module_name else None
        return adapter(module, symbol, "historical_period", "range", interval, **kwargs) or _NO_DATA
    except (AttributeError, KeyError, TypeError, ValueError, OverflowError):
        return _error({"error": "The selected provider returned an unexpected historical response."}, "")


def main(args=None):
    args = sys.argv[1:] if args is None else args
    dispatch = fetch_shared if args and args[0] == "--shared" else fetch
    if dispatch is fetch_shared:
        args = args[1:]
    if len(args) >= 3 and args[0] in _BROKER_FEEDS and args[1] == "batch_quotes":
        result = {"quotes_by_symbol": importlib.import_module(_BROKER_FEEDS[args[0]]).quote_batch(args[2:])}
    else:
        result = dispatch(*args) if len(args) >= 3 else _unsupported("Missing provider, operation, or symbol.")
    fincept_json.emit(result)


if __name__ == "__main__":
    main()
