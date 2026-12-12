"""Read-through history cache for broker-specific keys, optionally sharded by month."""
import calendar
import json
import math
import os
from datetime import date, timedelta
from pathlib import Path
from tempfile import NamedTemporaryFile

_DAY = timedelta(days=1)
_MISS = {"code": "cache_miss", "error": "Longbridge offline cache does not cover the requested minute history."}
_EMPTY = {"code": "no_data", "error": "Longbridge returned no data for this security."}


def offline_mode():
    return os.getenv("FINCEPT_LONGBRIDGE_OFFLINE", "").strip().lower() in {"1", "true", "yes"}


def _valid(row):
    return (isinstance(row["timestamp"], int) and row["timestamp"] > 0
            and all(math.isfinite(row[key]) for key in ("open", "high", "low", "close"))
            and (row.get("volume") is None or math.isfinite(row["volume"])))


def _read(file, month):
    try:
        data = json.loads(file.read_text(encoding="utf-8"))
        days = {date.fromisoformat(day) for day in data["days"]}
        tentative = {date.fromisoformat(day) for day in data["tentative"]}
        rows = data["rows"]
        if (not tentative <= days or not isinstance(rows, list)
                or any(not day.isoformat().startswith(month) for day in days)
                or any(not _valid(row) or date.fromisoformat(row["trading_date"]) not in days for row in rows)):
            return set(), set(), []
        return days, tentative, rows
    except (OSError, ValueError, TypeError, KeyError, OverflowError):
        return set(), set(), []


def _save(file, days, tentative, rows):
    temporary = None
    try:
        file.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        with NamedTemporaryFile("w", encoding="utf-8", dir=file.parent, delete=False) as stream:
            temporary = Path(stream.name)
            json.dump({"days": sorted(map(str, days)), "tentative": sorted(map(str, tentative)), "rows": rows},
                      stream, separators=(",", ":"), allow_nan=False)
        temporary.replace(file)
    except (OSError, ValueError):
        # A read-only cache should not discard a successful market response.
        if temporary:
            try:
                temporary.unlink(missing_ok=True)
            except OSError:
                pass


def _runs(days):
    start = last = None
    for day in sorted(days):
        if last and day - last > _DAY:
            yield start, last
            start = None
        start = start or day
        last = day
    if start:
        yield start, last


def _days(first, last):
    return {first + i * _DAY for i in range((last - first).days + 1)}


def _read_window(file, first, last, refresh_from, download, offline, shard):
    days, tentative, rows = _read(file, shard)
    wanted = _days(first, last)
    if offline and not wanted <= days:
        return _MISS
    refresh = {day for day in wanted if day >= refresh_from}
    missing = set() if offline else wanted - (days - tentative - refresh)
    by_time = {row["timestamp"]: row for row in rows}
    changed = False
    for start, finish in _runs(missing):
        response = download(start, finish)
        if isinstance(response, dict):
            if response.get("code") == "no_data":
                continue
            return response
        if not response:
            continue
        batch_days = _days(start, finish)
        records = [row for row in response if start.isoformat() <= row["trading_date"] <= finish.isoformat()]
        if not records:
            continue
        by_time.update((row["timestamp"], row) for row in records)
        days |= batch_days
        tentative = (tentative - batch_days) | (batch_days & refresh)
        changed = True
    ordered = [by_time[key] for key in sorted(by_time)]
    if changed:
        _save(file, days, tentative, ordered)
    lo, hi = first.isoformat(), last.isoformat()
    return [row for row in ordered if lo <= row["trading_date"] <= hi]


def cached_history(path, first, end, download, *, offline=None, monthly=True, refresh_from=None):
    """Fetch inclusive trading dates. Offline reads require complete cached coverage."""
    offline = offline_mode() if offline is None else offline
    if path is None:
        return _MISS if offline else download(first, end)
    rows = []
    while first <= end:
        last = min(end, first.replace(day=calendar.monthrange(first.year, first.month)[1])) if monthly else end
        shard = first.strftime("%Y-%m") if monthly else ""
        file = path.with_suffix(".minutes") / (shard + ".json") if monthly else path
        chunk = _read_window(file, first, last, refresh_from or end, download, offline, shard)
        if isinstance(chunk, dict):
            return chunk
        rows.extend(chunk)
        if last == end:
            break
        first = last + _DAY
    return rows or _EMPTY
