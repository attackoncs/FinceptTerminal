"""Daily FX reference rates from Frankfurter's public API."""

from datetime import date, datetime, timedelta, timezone
import math
import re
import sys

import requests

from equity_market_data import _PERIOD_DAYS
import fincept_json


def _error(message, code):
    return {"error": message, "code": code}


def fetch(operation, symbol, *args):
    pair = re.fullmatch(r"([A-Z]{3})([A-Z]{3})?=X", symbol)
    if not pair:
        return _error("Frankfurter covers currency pairs and daily reference rates.", "unsupported")
    first, second = pair.groups()
    base, quote = (first, second) if second else ("USD", first)
    if operation == "quote" and not args:
        days = 14
    elif operation == "historical_period" and len(args) == 2 and args[1] == "1d":
        days = _PERIOD_DAYS.get(args[0], 3652 if args[0] == "max" else 0)
        if not days:
            return _error("Unsupported Frankfurter history range.", "unsupported")
    else:
        return _error("Frankfurter only has daily reference rates.", "unsupported")
    end = date.today()
    params = {"base": base, "quotes": quote, "from": (end - timedelta(days=days)).isoformat(), "to": end.isoformat()}
    try:
        response = requests.get("https://api.frankfurter.dev/v2/rates", params=params, timeout=15)
        if response.status_code == 429:
            return _error("Frankfurter is rate limiting requests.", "rate_limited")
        if response.status_code in (404, 422):
            return _error(f"Frankfurter does not cover {base}/{quote}.", "unsupported")
        response.raise_for_status()
        payload = response.json()
    except (requests.RequestException, ValueError):
        return _error("Could not retrieve Frankfurter FX reference rates.", "network")
    rates = {}
    for row in payload if isinstance(payload, list) else ():
        if not isinstance(row, dict) or (row.get("base"), row.get("quote")) != (base, quote):
            continue
        try:
            stamp = int(datetime.combine(date.fromisoformat(row["date"]), datetime.min.time(), timezone.utc).timestamp())
            rate = float(row["rate"])
        except (KeyError, TypeError, ValueError, OverflowError):
            continue
        if math.isfinite(rate) and rate > 0:
            rates[stamp] = rate
    values = sorted(rates.items())
    if not values:
        return _error(f"No Frankfurter reference rate returned for {base}/{quote}.", "no_data")
    if operation == "quote":
        stamp, rate = values[-1]
        prev = values[-2][1] if len(values) > 1 else None
        return {"symbol": symbol, "name": f"{base}/{quote} (daily reference rate)", "timestamp": stamp,
                "market_date": datetime.fromtimestamp(stamp, timezone.utc).date().isoformat(),
                "price": rate, "currency": quote, "quote_type": "CURRENCY", "previous_close": prev,
                "change_percent": 100 * (rate - prev) / prev if prev else None}
    # There is one published observation per day. Draw it as a zero-range bar.
    return [{"timestamp": stamp, "open": rate, "high": rate, "low": rate, "close": rate, "volume": None}
            for stamp, rate in values]


if __name__ == "__main__":
    args = sys.argv[1:]
    fincept_json.emit(fetch(*args) if len(args) >= 2 else _error("Missing FX operation or symbol.", "bad_args"))
