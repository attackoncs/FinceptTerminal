"""Read-only market data through the official Longbridge OpenAPI SDK."""

import hashlib
import importlib
import json
import math
import os
import re
from broker_history_budget import pace_history
from collections import deque
from datetime import date, datetime, timedelta, timezone
from pathlib import Path
from tempfile import NamedTemporaryFile
from zoneinfo import ZoneInfo

_CREDENTIALS = ("LONGBRIDGE_APP_KEY", "LONGBRIDGE_APP_SECRET", "LONGBRIDGE_ACCESS_TOKEN")
_INDICES = {
    "^GSPC": ".SPX.US",
    "^IXIC": ".IXIC.US",
    "^NDX": ".NDX.US",
    "^VIX": ".VIX.US",
    "^DJI": ".DJI.US",
    "^HSI": "HSI.HK",
    "^HSCE": "HSCEI.HK",
    "^HSTECH": "HSTECH.HK",
}
_HK_INDICES = {"HSI.HK", "HSCEI.HK", "HSTECH.HK"}
_STOCK = r"[A-Z][A-Z0-9]{0,14}"
_TIMEZONES = {"US": "America/New_York", "HK": "Asia/Hong_Kong", "SH": "Asia/Shanghai", "SZ": "Asia/Shanghai"}
_CURRENCIES = {"US": "USD", "HK": "HKD", "SH": "CNY", "SZ": "CNY"}
_PERIODS = {"1d": 1, "5d": 5, "1mo": 31, "3mo": 92, "6mo": 183, "1y": 365,
            "2y": 730, "5y": 1826, "10y": 3652}
_INTERVALS = {"1m": "Min_1", "2m": "Min_2", "5m": "Min_5", "15m": "Min_15", "30m": "Min_30",
              "60m": "Min_60", "1h": "Min_60", "2h": "Min_120", "4h": "Min_240",
              "1d": "Day", "1wk": "Week", "1mo": "Month"}
_PAGE_SIZE = 1000
_REQUESTS = deque()
_PAGE_DAYS = {"1m": 14, "2m": 28, "5m": 60, "15m": 120, "30m": 180}


def _error(message, code):
    return {"error": message, "code": code}


_NO_DATA = _error("Longbridge returned no data for this security.", "no_data")
_UNSUPPORTED = _error("Longbridge supports US, Hong Kong and mainland China securities and selected indices.",
                      "unsupported")


class _FeedError(Exception):
    def __init__(self, message, code):
        super().__init__(message)
        self.code = code


def instrument_symbol(symbol):
    """Map only symbols whose listing can be preserved."""
    symbol = symbol.strip().upper()
    if symbol in _INDICES:
        return _INDICES[symbol]
    if symbol in _INDICES.values():
        return symbol
    if re.fullmatch(r"[0-9]{1,5}\.HK", symbol):
        return f"{int(symbol.split('.')[0])}.HK"
    if re.fullmatch(r"[0-9]{6}\.(SH|SS|SZ)", symbol):
        return symbol.removesuffix(".SS") + ".SH" if symbol.endswith(".SS") else symbol
    if re.fullmatch(rf"{_STOCK}(?:[-.][AB])?(?:\.US)?", symbol):
        ticker = symbol.removesuffix(".US").replace("-", ".")
        return f"{ticker}.US"
    return None


def _connection():
    values = [os.environ.get(key, "").strip() for key in _CREDENTIALS]
    if not all(values):
        raise _FeedError("Configure the Longbridge App Key, App Secret and Access Token in Settings > Credentials.",
                         "missing_key")
    try:
        sdk = importlib.import_module("longbridge.openapi")
    except ImportError:
        raise _FeedError("The Longbridge Python SDK is unavailable. Install longbridge in Fincept's Python environment.",
                         "missing_dependency") from None
    config = sdk.Config.from_apikey(
        *values,
        enable_print_quote_packages=False,
    )
    return sdk, sdk.QuoteContext(config)


def _provider_error(exc):
    if isinstance(exc, _FeedError):
        return _error(str(exc), exc.code)
    raw_code = str(getattr(exc, "code", ""))
    code = raw_code.lstrip("-") if re.fullmatch(r"-?[0-9]{3,6}", raw_code) else ""
    tag = f" (Longbridge {raw_code})" if code else ""
    if code == "301604":
        return _error("Your Longbridge OpenAPI account has no quote permission for this security or market." + tag,
                      "permission_denied")
    if code == "401003":
        return _error("The Longbridge Access Token has expired. Renew it in the developer center." + tag, "auth_failed")
    if code in {"403201", "403203"}:
        return _error("Longbridge rejected the App Key or signature. Check the App Key and its matching App Secret."
                      + tag, "auth_failed")
    if code == "403205":
        return _error("Longbridge rejected this connection's IP. Check the App Key's IP allowlist." + tag, "auth_failed")
    if code in {"401", "403", "403308"} or code.startswith(("401", "403")):
        return _error("Longbridge rejected authorization. Check the three credentials from the same OpenAPI app "
                      "and its permissions." + tag, "auth_failed")
    if code in {"429", "429001", "429002", "301606"}:
        return _error("Longbridge is rate limiting requests." + tag, "rate_limited")
    if code == "301607":
        return _error("Longbridge rejected the request size or the account's market data quota was exceeded.",
                      "rate_limited")
    if code == "301603":
        return _NO_DATA
    # Inspect SDK details locally for classification. Never return its raw messages,
    # since an error might include a request URL or authorization material.
    raw = str(exc).lower()
    if any(word in raw for word in ("token", "authentication", "signature", "permission", "app key")):
        return _error("Longbridge reported an authorization error. Check OpenAPI credentials and quote permissions."
                      + tag, "auth_failed")
    if isinstance(exc, (ConnectionError, TimeoutError)) or any(word in raw for word in ("timeout", "connect", "network")):
        return _error("Could not connect to Longbridge OpenAPI.", "network")
    return _error("Longbridge could not return market data. Check the symbol and OpenAPI access." + tag, "upstream_down")


def _number(value):
    try:
        result = float(value)
    except (TypeError, ValueError, OverflowError):
        return None
    return result if math.isfinite(result) else None


def _epoch(value):
    if isinstance(value, datetime):
        if value.tzinfo is None:
            value = value.replace(tzinfo=timezone.utc)
        value = value.timestamp()
    stamp = _number(value)
    return int(stamp) if stamp is not None and stamp > 0 else None


def _quote(symbol, native, row):
    last = _number(row.last_done)
    if last is None or last <= 0:
        return _NO_DATA
    previous = _number(row.prev_close)
    change = last - previous if previous is not None and previous > 0 else None
    market = native.rsplit(".", 1)[-1]
    quote = {
        "symbol": symbol, "price": last, "timestamp": _epoch(row.timestamp),
        "currency": _CURRENCIES[market], "exchange_timezone": _TIMEZONES[market],
        "previous_close": previous, "change": change,
        "change_percent": change / previous * 100 if change is not None else None,
        "open": _number(row.open), "high": _number(row.high), "low": _number(row.low),
        "volume": _number(row.volume),
    }
    if native.startswith(".") or native in _HK_INDICES:
        quote["quote_type"] = "INDEX"
    return quote


def quote_batch(symbols):
    """Return a quote or a normalized error per original symbol."""
    requested = {symbol: instrument_symbol(symbol) for symbol in symbols}
    results = {symbol: _UNSUPPORTED for symbol, code in requested.items() if code is None}
    supported = {symbol: code for symbol, code in requested.items() if code is not None}
    if not supported:
        return results
    try:
        _, context = _connection()
        codes = list(dict.fromkeys(supported.values()))
        by_code = {}
        for start in range(0, len(codes), 500):
            response = context.quote(codes[start:start + 500])
            by_code.update((instrument_symbol(row.symbol), row) for row in response)
        results.update((symbol, _quote(symbol, code, by_code[code]) if code in by_code else _NO_DATA)
                       for symbol, code in supported.items())
    except Exception as exc:
        results.update(dict.fromkeys(supported, _provider_error(exc)))
    return results


def _profile(context, symbol, native):
    for record in context.static_info([native]):
        if instrument_symbol(record.symbol) != native:
            continue
        name = record.name_cn or record.name_hk or record.name_en
        if not name:
            return _NO_DATA
        return {"symbol": symbol, "company_name": name, "exchange": record.exchange,
                "currency": record.currency, "shares_outstanding": _number(record.total_shares)}
    return _NO_DATA


def _minute_window(today, period, interval):
    # Probe older months separately: a rejected extension must not hide
    # the accessible portion of a page straddling the entitlement boundary.
    if period.startswith("lb"):
        end = datetime.strptime(period[2:], "%Y%m%d").date()
        if end >= today:
            raise ValueError("Invalid history cursor")
        first = end - timedelta(days=_PAGE_DAYS.get(interval, 365) - 1)
        for years in (3, 8):
            boundary = today.replace(year=today.year - years, day=1)
            if first < boundary <= end:
                first = boundary
        return first, end
    if period in {"max", "3y", "8y"}:
        years = 8 if period == "8y" else 3
        return today.replace(year=today.year - years, day=1), today
    return today - timedelta(days={"1d": 10, "5d": 20}.get(period, _PERIODS[period])), today


def _history(context, sdk, native, period, interval, date_range=None):
    market_tz = ZoneInfo(_TIMEZONES[native.rsplit(".", 1)[-1]])
    today = datetime.now(market_tz).date()
    intraday = _INTERVALS[interval].startswith("Min")
    if date_range is not None:
        first, end = date_range
    elif intraday:
        try:
            first, end = _minute_window(today, period, interval)
        except (ValueError, OverflowError):
            return _UNSUPPORTED
    else:
        days = {"1d": 10, "5d": 20}.get(period, _PERIODS.get(period))
        first, end = today - timedelta(days=days) if days else date(1900, 1, 1), today

    def download(start, finish):
        nonlocal sdk, context
        if context is None:
            sdk, context = _connection()
        return _download(context, sdk, native, interval, start, finish, market_tz, intraday)

    path = _cache_path(native, interval)
    if intraday:
        from longbridge_intraday_cache import cached_history
        ordered = cached_history(path, first, end, download)
        # The first calendar days of the entitlement month can be holidays.
        if (period.startswith("lb") and isinstance(ordered, dict) and ordered.get("code") == "no_data"
                and first in (today.replace(year=today.year - n, day=1) for n in (3, 8))):
            prior = (first - timedelta(days=1)).strftime("lb%Y%m%d")
            start, finish = _minute_window(today, prior, interval)
            ordered = cached_history(path, start, finish, download)
    else:
        ordered = _cached_history(path, first, end, download) if path else download(first, end)
    if not isinstance(ordered, list):
        return ordered
    if date_range is None or intraday:
        ordered = [{k: v for k, v in row.items() if k != "trading_date"} for row in ordered]
    if period in {"1d", "5d"}:
        # Daily bars are trading-date labels and can be midnight UTC;
        # intraday bars use the exchange's trading day.
        day_tz = market_tz if intraday else timezone.utc
        dates = [datetime.fromtimestamp(b["timestamp"], day_tz).date() for b in ordered]
        keep = set(sorted(set(dates))[-_PERIODS[period]:])
        ordered = [bar for bar, day in zip(ordered, dates) if day in keep]
    return ordered or _NO_DATA


def _cache_path(native, interval):
    root = os.getenv("FINCEPT_DATA_DIR")
    credentials = [os.getenv(key, "").strip() for key in _CREDENTIALS]
    if not root or not all(credentials) or interval == "1mo":
        return None
    key = json.dumps([native, interval, *credentials]).encode()
    return Path(root) / "cache" / "longbridge" / (hashlib.sha256(key).hexdigest() + ".json")


def _read_cache(path):
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
        first = date.fromisoformat(data["first"])
        rows = data["rows"]
        if not isinstance(rows, list) or not rows:
            return None
        for row in rows:
            if not isinstance(row["timestamp"], int) or date.fromisoformat(row["trading_date"]) < first:
                return None
            if any(not math.isfinite(row[field]) for field in ("open", "high", "low", "close")):
                return None
        return first, rows
    except (OSError, TypeError, ValueError, KeyError, OverflowError):
        return None


def _save_cache(path, first, rows):
    # Multiple chart and research requests may complete concurrently.
    temporary = None
    try:
        path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        with NamedTemporaryFile("w", dir=path.parent, delete=False, encoding="utf-8") as stream:
            temporary = stream.name
            json.dump({"first": first.isoformat(), "rows": rows}, stream, allow_nan=False)
        os.replace(stream.name, path)
    except (OSError, ValueError):
        # Read-only or full cache storage must not break a successful SDK call.
        if temporary:
            try:
                os.unlink(temporary)
            except OSError:
                pass


def _cached_history(path, first, end, download):
    # Always revalidate the latest bar with the live account, including weekly bars.
    cached = _read_cache(path)
    if cached:
        start, rows = cached
        latest = date.fromisoformat(rows[-1]["trading_date"])
        if first <= latest <= end:
            tail = download(latest, end)
            if not isinstance(tail, list):
                return tail
            prefix = download(first, start - timedelta(days=1)) if first < start else []
            if prefix == _NO_DATA:
                prefix = []
            if not isinstance(prefix, list):
                return prefix
            merged = {row["trading_date"]: row for row in (*prefix, *rows, *tail)}
            result = [merged[t] for t in sorted(merged)]
            _save_cache(path, min(start, first), result)
            return [row for row in result if first.isoformat() <= row["trading_date"] <= end.isoformat()] or _NO_DATA

    result = download(first, end)
    if isinstance(result, list) and result:
        _save_cache(path, first, result)
    return result


def _download(context, sdk, native, interval, first, end, market_tz, intraday):
    bars = {}
    while first <= end:
        pace_history("longbridge", _REQUESTS)
        response = context.history_candlesticks_by_date(
            native, getattr(sdk.Period, _INTERVALS[interval]), sdk.AdjustType.NoAdjust, first, end)
        timestamps = []
        for row in response:
            stamp = _epoch(row.timestamp)
            fields = {key: _number(getattr(row, key)) for key in ("open", "high", "low", "close", "volume")}
            if stamp is None:
                continue
            timestamps.append(stamp)
            if all(fields[k] is not None for k in ("open", "high", "low", "close")):
                bars[stamp] = {"timestamp": stamp, **fields}
                utc = datetime.fromtimestamp(stamp, timezone.utc)
                midnight = utc.hour == utc.minute == utc.second == 0
                day = utc.date() if not intraday and midnight else utc.astimezone(market_tz).date()
                bars[stamp]["trading_date"] = day.isoformat()
        if len(response) < _PAGE_SIZE or not timestamps:
            break
        oldest = datetime.fromtimestamp(min(timestamps), market_tz).date()
        if not intraday and min(timestamps) in bars:
            oldest = date.fromisoformat(bars[min(timestamps)]["trading_date"])
        # Re-query the oldest day to retain its full intraday session. The
        # overlapping bars are deduplicated by their timestamp.
        if oldest > end:
            return _error("Longbridge returned a page outside the requested dates.", "upstream_down")
        if oldest == end and intraday and len(set(timestamps)) >= _PAGE_SIZE:
            return _error("A single day fills the Longbridge page. Choose a larger interval.", "unsupported")
        end = oldest if oldest < end else end - timedelta(days=1)
    ordered = [bar for _, bar in sorted(bars.items())]
    return ordered or _NO_DATA


def history_range(symbol, start, end, interval):
    native = instrument_symbol(symbol)
    if not native or interval not in _INTERVALS:
        return _UNSUPPORTED
    try:
        return _history(None, None, native, "range", interval, (start, end))
    except Exception as exc:
        return _provider_error(exc)


def fetch(symbol, operation, *args):
    native = instrument_symbol(symbol)
    if native is None:
        return _UNSUPPORTED
    if operation == "quote" and not args:
        return quote_batch([symbol])[symbol]
    if operation == "historical_period":
        if len(args) != 2 or args[1] not in _INTERVALS:
            return _UNSUPPORTED
        minute_period = _INTERVALS[args[1]].startswith("Min") and (
            args[0] in {"3y", "8y"} or re.fullmatch(r"lb[0-9]{8}", args[0]))
        if args[0] not in _PERIODS and args[0] != "max" and not minute_period:
            return _error("Longbridge does not support this history range or interval.", "unsupported")
    elif operation != "info" or args:
        return _error("Unsupported Longbridge market data operation.", "unsupported")
    try:
        if operation == "info":
            sdk, context = _connection()
            return _profile(context, symbol, native)
        return _history(None, None, native, *args)
    except Exception as exc:
        return _provider_error(exc)
