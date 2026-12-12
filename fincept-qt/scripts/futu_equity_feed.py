"""Read-only Futu market data via a user-managed local OpenD gateway."""
from concurrent.futures import Future
from contextlib import contextmanager
from datetime import date, datetime, timedelta
from collections import deque
from pathlib import Path
from broker_history_budget import pace_history
from importlib import import_module
import math
import os
import re
from threading import Thread
from zoneinfo import ZoneInfo

_HOST = "127.0.0.1"
_PORT_ENV = "FINCEPT_FUTU_OPEND_PORT"
_SNAPSHOT_LIMIT = 400
_REQUESTS = deque()
_PAGE_DAYS = {"1m": 14, "5m": 60, "15m": 120, "30m": 180, "1h": 365,
              "1d": 1095, "1wk": 3650, "1mo": 7300}
_ZONES = {"US": "America/New_York", "HK": "Asia/Hong_Kong", "SH": "Asia/Shanghai", "SZ": "Asia/Shanghai"}
_PERIOD_DAYS = {"1d": 1, "5d": 5, "1mo": 31, "3mo": 92, "6mo": 183, "1y": 365,
                "2y": 730, "5y": 1826, "10y": 3652}
_INTERVALS = {"1m": "K_1M", "5m": "K_5M", "15m": "K_15M", "30m": "K_30M",
              "1h": "K_60M", "1d": "K_DAY", "1wk": "K_WEEK", "1mo": "K_MON"}
_INTRADAY = {"1m", "5m", "15m", "30m", "1h"}


class _FeedError(Exception):
    def __init__(self, code, message):
        self.payload = {"error": message, "code": code}
        super().__init__(message)


def provider_symbol(symbol):
    """Return an exact Futu code, or None for unsupported instrument symbols."""
    symbol = symbol.strip().upper()
    if symbol == "^HSI":
        return "HK.800000"
    if re.fullmatch(r"[A-Z][A-Z0-9]{0,14}", symbol):
        return "US." + symbol
    if re.fullmatch(r"US\.[A-Z][A-Z0-9]{0,14}|(?:SH|SZ)\.[0-9]{6}|HK\.[0-9]{1,6}", symbol):
        market, code = symbol.split(".")
        return f"HK.{code.zfill(5)}" if market == "HK" else symbol
    if re.fullmatch(r"[0-9]{1,5}\.HK", symbol):
        return f"HK.{symbol.split('.')[0].zfill(5)}"
    if re.fullmatch(r"[0-9]{6}\.(?:SS|SZ)", symbol):
        code, market = symbol.split(".")
        return f"{'SH' if market == 'SS' else 'SZ'}.{code}"
    return None


def _port():
    value = os.environ.get(_PORT_ENV, "11111").strip() or "11111"
    if re.fullmatch(r"[0-9]{1,5}", value) and 1 <= int(value) <= 65535:
        return int(value)
    raise _FeedError("invalid_config", f"Set {_PORT_ENV} to a local port between 1 and 65535.")


@contextmanager
def _quote_context():
    port = _port()
    try:
        sdk = import_module("futu")
    except ImportError:
        raise _FeedError("missing_dependency", "Install futu-api in the Fincept Python environment.") from None
    try:
        # Keep the SDK's callbacks from holding open a one-shot subprocess
        # after an asynchronous startup failure. Keep stdout for the JSON reply.
        sdk.SysConfig.set_all_thread_daemon(True)
        sdk.SysConfig.enable_console_log(False)
        # The default synchronous constructor retries forever if OpenD is offline.
        context = sdk.OpenQuoteContext(host=_HOST, port=port, is_async_connect=True)
    except (OSError, RuntimeError):
        raise _FeedError("network", f"Start and sign in to Futu OpenD on {_HOST}:{port}.") from None
    try:
        context.set_sync_query_connect_timeout(3)
        yield sdk, context
    finally:
        context.close()


def _with_gateway(call, timeout):
    result = Future()

    def run():
        try:
            with _quote_context() as (sdk, context):
                value = call(sdk, context)
            result.set_result(value)
        except Exception as error:
            result.set_exception(error)

    # OpenD's SDK starts network/reconnect threads that inherit their creator's
    # daemon flag and can remain alive even after OpenQuoteContext.close().
    Thread(target=run, daemon=True, name="fincept-futu-market-data").start()
    try:
        return result.result(timeout=timeout)
    except TimeoutError:
        raise _FeedError("network", "Timed out waiting for the local Futu OpenD gateway.") from None


def _check(sdk, status, reply):
    if status == sdk.RET_OK:
        return
    hint = str(reply).lower()
    if any(word in hint for word in ("rate limit", "too frequent", "too many requests", "quota", "频率", "频繁", "额度")):
        raise _FeedError("rate_limited", "Futu OpenD rejected the request because a request limit or history quota was reached.")
    if any(word in hint for word in ("permission", "entitle", "authority", "权限", "无权")):
        raise _FeedError("permission_denied", "Check the Futu OpenAPI market data permissions for this instrument.")
    if any(word in hint for word in ("connect", "login", "timeout", "opend", "连接", "登录", "超时")):
        raise _FeedError("network", "Check that the local Futu OpenD gateway is running and signed in.")
    if any(word in hint for word in ("invalid code", "not found", "not exist", "不存在", "无效代码")):
        raise _FeedError("not_found", "Futu OpenD did not find the requested instrument.")
    # SDK diagnostics can contain account details. Only report normalized messages.
    raise _FeedError("upstream_down", "Futu OpenD rejected the market data request.")


def _records(frame):
    return frame.to_dict("records")


def _number(value):
    try:
        result = float(value)
    except (TypeError, ValueError, OverflowError):
        return None
    return result if math.isfinite(result) else None


def _text(value):
    return value.strip() if isinstance(value, str) else ""


def _timestamp(value, market):
    try:
        instant = datetime.fromisoformat(_text(value))
    except ValueError:
        return None
    if instant.tzinfo is None:
        instant = instant.replace(tzinfo=ZoneInfo(_ZONES[market]))
    return int(instant.timestamp())


def _currency(code):
    market, ticker = code.split(".")
    if market == "US":
        return "USD"
    if market == "SH":
        return "USD" if ticker.startswith("900") else "CNY"
    if market == "SZ":
        return "HKD" if ticker.startswith("200") else "CNY"
    # OpenD snapshots don't return currency. HKEX equities under its dual
    # counter model have 0-prefixed HKD and 8-prefixed RMB codes.
    if len(ticker) == 5:
        if ticker.startswith("0"):
            return "HKD"
        if ticker.startswith("8"):
            return "CNY"
    return ""


def _normalize_quote(row, symbol, code):
    market = code.split(".")[0]
    price = _number(row.get("last_price"))
    previous = _number(row.get("prev_close_price"))
    if price is None or price <= 0:
        return _no_data()
    change = price - previous if previous is not None and previous > 0 else None
    timestamp = _timestamp(row.get("update_time"), market)
    return {
        "symbol": symbol, "name": _text(row.get("name")), "currency": _currency(code),
        "price": price, "change": change, "change_percent": 100 * change / previous if change is not None else None,
        "timestamp": timestamp, "open": _number(row.get("open_price")), "high": _number(row.get("high_price")),
        "low": _number(row.get("low_price")), "previous_close": previous, "volume": _number(row.get("volume")),
    }


def _no_data():
    return {"error": "Futu OpenD returned no data for this instrument and request.", "code": "no_data"}


def _error_for_exception(error):
    if isinstance(error, _FeedError):
        return error.payload
    return {"error": "Futu OpenD returned an unexpected market data response.", "code": "upstream_down"}


def quote_batch(symbols):
    """Fetch one snapshot request for up to 400 unique Futu instruments."""
    results, codes = {}, {}
    for symbol in dict.fromkeys(symbols):
        code = provider_symbol(symbol)
        if code is None:
            results[symbol] = {"error": "Futu OpenD does not support this symbol format.", "code": "unsupported"}
        else:
            codes[symbol] = code
    if not codes:
        return results
    distinct_codes = list(dict.fromkeys(codes.values()))
    if len(distinct_codes) > _SNAPSHOT_LIMIT:
        failure = {"error": "Futu OpenD accepts up to 400 unique symbols per snapshot.", "code": "invalid_request"}
        return {**results, **dict.fromkeys(codes, failure)}
    def snapshot(sdk, context):
        status, frame = context.get_market_snapshot(distinct_codes)
        _check(sdk, status, frame)
        return {row.get("code"): row for row in _records(frame)}

    try:
        rows = _with_gateway(snapshot, 22)
        return {**results, **{symbol: _normalize_quote(rows.get(code, {}), symbol, code)
                              for symbol, code in codes.items()}}
    except (_FeedError, AttributeError, KeyError, TypeError, ValueError, OSError, RuntimeError) as error:
        return {**results, **dict.fromkeys(codes, _error_for_exception(error))}


def _profile(sdk, context, symbol, code):
    market = code.split(".")[0]
    status, frame = context.get_stock_basicinfo(getattr(sdk.Market, market), code_list=[code])
    _check(sdk, status, frame)
    for row in _records(frame):
        if row.get("code") == code and _text(row.get("name")):
            return {"symbol": symbol, "company_name": _text(row["name"]), "currency": _currency(code),
                    "exchange": _text(row.get("exchange_type")), "quote_type": _text(row.get("stock_type"))}
    return _no_data()


def _history_dates(period, interval, market):
    today = datetime.now(ZoneInfo(_ZONES[market])).date()
    years = 8 if interval in _INTRADAY else 20 if interval == "1d" else None
    floor = date(1900, 1, 1)
    if years:
        try:
            floor = today.replace(year=today.year - years)
        except ValueError:  # leap day
            floor = today.replace(year=today.year - years, day=28)
    end = today
    if period.startswith("ft"):
        try:
            end = datetime.strptime(period[2:], "%Y%m%d").date()
        except ValueError:
            raise _FeedError("unsupported", "Invalid Futu history cursor.") from None
        if end >= today:
            raise _FeedError("unsupported", "Futu history cursor must precede today.")
        if end < floor:
            raise _FeedError("no_data", "Reached the Futu history boundary.")
        start = max(floor, end - timedelta(days=_PAGE_DAYS[interval] - 1))
    elif period == "max":
        start = floor
    else:
        days = {"1d": 7, "5d": 15}.get(period, _PERIOD_DAYS[period])
        start = max(floor, end - timedelta(days=days))
    if interval == "1wk":
        start -= timedelta(days=start.weekday())
    if interval == "1mo":
        start = start.replace(day=1)
    return start.isoformat(), end.isoformat()


def _download(sdk, context, code, interval, first, last):
    market = code.split(".")[0]
    zone = ZoneInfo(_ZONES[market])
    start, end = first.isoformat(), last.isoformat()
    options = {"start": start, "end": end, "ktype": getattr(sdk.KLType, _INTERVALS[interval]),
               "autype": sdk.AuType.NONE, "max_count": 1000}
    rows, cursors, cursor = {}, set(), None
    pace_history("futu", _REQUESTS)  # Only the initial request counts against the frequency limit.
    while True:
        status, frame, cursor = context.request_history_kline(code, page_req_key=cursor, **options)
        _check(sdk, status, frame)
        for row in _records(frame):
            if row.get("code") != code:
                continue
            timestamp = _timestamp(row.get("time_key"), market)
            ohlc = {key: _number(row.get(key)) for key in ("open", "high", "low", "close")}
            if timestamp is not None and all(value is not None for value in ohlc.values()):
                rows[timestamp] = {"timestamp": timestamp, **ohlc, "volume": _number(row.get("volume"))}
                rows[timestamp]["trading_date"] = datetime.fromtimestamp(timestamp, zone).date().isoformat()
        if cursor is None:
            break
        if cursor in cursors:
            raise _FeedError("upstream_down", "Futu OpenD repeated a historical data cursor.")
        cursors.add(cursor)
    return [rows[ts] for ts in sorted(rows)] or _no_data()


def _history(code, period, interval, date_range=None):
    from longbridge_intraday_cache import cached_history

    market = code.split(".")[0]
    first, last = date_range or tuple(map(date.fromisoformat, _history_dates(period, interval, market)))
    offline = os.getenv("FINCEPT_FUTU_OFFLINE", "").lower().strip() in ("1", "yes", "true")
    root = os.getenv("FINCEPT_DATA_DIR")
    path = Path(root) / "cache" / "futu" / str(_port()) / f"{code}-{interval}-raw.json" if root else None

    def load(sdk, context):
        def download(start, end):
            return _download(sdk, context, code, interval, start, end)

        # OpenD may stamp an unfinished weekly/monthly bar at the start of its period.
        refresh = datetime.now(ZoneInfo(_ZONES[market])).date()
        if interval == "1wk":
            refresh -= timedelta(days=refresh.weekday())
        elif interval == "1mo":
            refresh = refresh.replace(day=1)
        return cached_history(path, first, last, download, offline=offline,
                              monthly=interval in _INTRADAY, refresh_from=refresh)

    rows = load(None, None) if offline else _with_gateway(load, 80)
    if isinstance(rows, dict):
        if rows.get("code") == "cache_miss":
            return {"code": "cache_miss", "error": "Futu offline cache does not cover this history range."}
        return _no_data() if rows.get("code") == "no_data" else rows
    if period in ("1d", "5d"):
        keep = set(sorted({r["trading_date"] for r in rows})[-_PERIOD_DAYS[period]:])
        rows = [r for r in rows if r["trading_date"] in keep]
    if date_range is None or interval in _INTRADAY:
        return [{k: v for k, v in row.items() if k != "trading_date"} for row in rows]
    return rows


def history_range(symbol, start, end, interval):
    code = provider_symbol(symbol)
    if code is None or interval not in _INTERVALS:
        return {"error": "Futu OpenD does not support this symbol or interval.", "code": "unsupported"}
    try:
        return _history(code, "range", interval, (start, end))
    except (_FeedError, AttributeError, KeyError, TypeError, ValueError, OSError, RuntimeError) as error:
        return _error_for_exception(error)


def fetch(symbol, operation, *args):
    if operation == "quote" and not args:
        return quote_batch([symbol])[symbol]
    code = provider_symbol(symbol)
    if code is None:
        return {"error": "Futu OpenD does not support this symbol format.", "code": "unsupported"}
    if operation == "historical_period":
        if len(args) != 2 or args[1] not in _INTERVALS or (args[0] not in _PERIOD_DAYS and args[0] != "max"
                and not re.fullmatch(r"ft[0-9]{8}", args[0])):
            return {"error": "Futu OpenD does not support this history range or interval.", "code": "unsupported"}
    elif operation != "info" or args:
        return {"error": "Unsupported Futu OpenD operation.", "code": "unsupported"}
    try:
        if operation == "info":
            return _with_gateway(lambda sdk, context: _profile(sdk, context, symbol, code), 22)
        return _history(code, *args)
    except (_FeedError, AttributeError, KeyError, TypeError, ValueError, OSError, RuntimeError) as error:
        return _error_for_exception(error)
