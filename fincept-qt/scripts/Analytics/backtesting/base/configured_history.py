"""Run-scoped raw price adapter for the terminal's configured historical feed."""

from contextvars import ContextVar
from datetime import date, timedelta
from functools import wraps
from zoneinfo import ZoneInfo, ZoneInfoNotFoundError


_history_run = ContextVar("backtest_history_run", default=None)
_RAW_DISCLOSURE = "Unadjusted OHLCV. Splits, dividends and total-return adjustments are unavailable from this feed."


def selected_history_source():
    run = _history_run.get()
    return run["provider"] if run else None


def worker_history_selection():
    run = _history_run.get()
    return (run["provider"], run["name"]) if run else None


def bind_worker_history(selection):
    if selection:
        provider, name = selection
        _history_run.set(_new_run(provider, name))


def _new_run(provider, name):
    return {"provider": provider, "name": name, "memo": {}}


def use_configured_history(dispatch):
    """Pin one provider for the entire command, including auxiliary series and benchmarks."""
    @wraps(dispatch)
    def run(command, args):
        provider = args.get("historyDataSource") if isinstance(args, dict) else None
        if not isinstance(provider, str) or provider in ("", "yahoo"):
            return dispatch(command, args)
        state = _new_run(provider, str(args.get("historyDataSourceName") or provider))
        token = _history_run.set(state)
        try:
            result = dispatch(command, args)
            if isinstance(result, dict) and result.get("success") and state["memo"]:
                _annotate_result(result.get("data"), state, args)
            return result
        finally:
            _history_run.reset(token)
    return run


def _annotate_result(result, state, args):
    if not isinstance(result, dict) or result.get("usingSyntheticData"):
        return
    assumptions = result.get("assumptions")
    provenance = result.get("provenance")
    if isinstance(assumptions, dict):
        assumptions["dataSource"] = f'{state["name"]}: {_RAW_DISCLOSURE}'
    if isinstance(provenance, dict):
        provenance.update(dataSource=state["provider"], adjustment="none")
        result.setdefault("warnings", []).append({
            "code": "UNADJUSTED_PROVIDER_PRICES", "severity": "warn", "symbol": None,
            "message": _RAW_DISCLOSURE + " Corporate actions can distort reported returns."
        })
    benchmark = result.get("benchmark")
    benchmark_symbol = args.get("benchmarkSymbol") or args.get("benchmark")
    if isinstance(benchmark, dict) and benchmark_symbol:
        warning = {"code": "BENCHMARK_PRICE_RETURN", "severity": "info", "symbol": str(benchmark_symbol),
                   "message": "The benchmark uses unadjusted prices. Its returns exclude dividends and can reflect splits."}
        result.setdefault("warnings", []).append(warning)


def _frame_for_rows(rows, interval):
    import pandas as pd
    from base.price_store import is_intraday

    ticks = pd.to_datetime([r["timestamp"] for r in rows], unit="s", utc=True)
    if is_intraday(interval):
        zone = rows[0].get("exchange_timezone")
        if zone:
            try:
                ticks = ticks.tz_convert(ZoneInfo(zone))
            except (ValueError, ZoneInfoNotFoundError):
                pass
        ticks = ticks.tz_localize(None)
    else:
        ticks = pd.DatetimeIndex([r.get("trading_date") or ts.date() for r, ts in zip(rows, ticks)])
    frame = pd.DataFrame({key.title(): [r.get(key) for r in rows]
                          for key in ("open", "high", "low", "close", "volume")}, index=ticks, dtype=float)
    frame["Volume"] = frame["Volume"].fillna(0.0)
    frame = frame.dropna(subset=["Open", "High", "Low", "Close"])
    return frame.loc[~frame.index.duplicated(keep="last")].sort_index()


def configured_bars(symbols, start, end, interval, refresh=False):
    """Return None for the legacy path. Otherwise serve only the pinned source."""
    state = _history_run.get()
    if state is None:
        return None
    import pandas as pd
    from base.price_store import (BarsResult, PriceDataError, _to_date, currency_for_symbol,
                                  normalize_interval, normalize_symbol)
    from backtest_market_history import fetch_history

    first, last = _to_date(start), _to_date(end)
    if last < first or last == date.max:
        raise ValueError("Invalid date range. Start must be on or before end.")
    iv = normalize_interval(interval)
    result = BarsResult(interval=iv, adjust="none")
    bounds = (pd.Timestamp(first), pd.Timestamp(last + timedelta(days=1)))
    for symbol in dict.fromkeys(normalize_symbol(s) for s in symbols):
        key = (symbol, first, last, iv)
        cached = key in state["memo"] and not refresh
        if cached:
            frame = state["memo"][key]
        else:
            result.network_calls += 1
            payload = fetch_history(state["provider"], symbol, first.isoformat(), bounds[1].date().isoformat(), iv)
            if isinstance(payload, dict):
                result.errors[symbol] = PriceDataError(
                    symbol, str(payload.get("code") or "NETWORK").upper(),
                    f'{state["name"]}: {payload.get("error") or "History request failed."}')
                continue
            try:
                frame = _frame_for_rows(payload, iv)
            except (IndexError, KeyError, TypeError, ValueError, OverflowError):
                result.errors[symbol] = PriceDataError(symbol, "NO_DATA_IN_RANGE",
                    f'{state["name"]} returned no usable {iv} bars for {symbol}.')
                continue
            frame = frame.loc[(frame.index >= bounds[0]) & (frame.index < bounds[1])]
            if frame.empty:
                result.errors[symbol] = PriceDataError(symbol, "NO_DATA_IN_RANGE",
                    f'{state["name"]} returned no {iv} bars for {symbol} in the selected dates.')
                continue
            state["memo"][key] = frame
        result.frames[symbol] = frame.copy()
        result.provenance[symbol] = {"symbol": symbol, "source": state["provider"], "interval": iv,
            "adjustment": "none", "bars": len(frame), "firstBar": frame.index[0].isoformat(),
            "lastBar": frame.index[-1].isoformat(), "requestedStart": first.isoformat(),
            "requestedEnd": last.isoformat(), "currency": currency_for_symbol(symbol), "fromCache": cached}
    return result
