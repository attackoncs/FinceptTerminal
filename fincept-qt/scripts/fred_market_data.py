"""Daily index closes and Treasury benchmark yields published by FRED."""

import csv
from datetime import date, datetime, time, timedelta, timezone
import io
import math
import sys

import requests

import fincept_json
from equity_market_data import _PERIOD_DAYS


SERIES = {
    "^GSPC": ("SP500", "S&P 500"),
    "^DJI": ("DJIA", "Dow Jones Industrial Average"),
    "^NDX": ("NASDAQ100", "Nasdaq 100"),
    "^IXIC": ("NASDAQCOM", "Nasdaq Composite"),
    "^VIX": ("VIXCLS", "CBOE Volatility Index"),
    "^TNX": ("DGS10", "10-Year Treasury Constant Maturity Yield"),
}


def fetch(operation, symbol, *args):
    if symbol not in SERIES:
        return {"code": "unsupported", "error": "FRED does not cover this benchmark."}
    if operation == "quote" and not args:
        lookback = 30
    elif operation == "historical_period" and len(args) == 2 and args[1] == "1d":
        lookback = {"1d": 14, "5d": 14, "max": None}.get(args[0], _PERIOD_DAYS.get(args[0], 0))
        if lookback == 0:
            return {"code": "unsupported", "error": "Unsupported FRED history period."}
    else:
        return {"code": "unsupported", "error": "FRED only publishes daily observations for this benchmark."}

    series_id, name = SERIES[symbol]
    cutoff = date.today() - timedelta(days=lookback) if lookback else date.min
    try:
        reply = requests.get("https://fred.stlouisfed.org/graph/fredgraph.csv", params={"id": series_id}, timeout=15)
        reply.raise_for_status()
    except requests.RequestException:
        return {"code": "network", "error": "Could not load FRED's daily observations."}

    observations = {}
    for row in csv.DictReader(io.StringIO(reply.text.lstrip("\ufeff"))):
        try:
            day = date.fromisoformat(row.get("observation_date") or row["DATE"])
            value = float(row[series_id])
        except (KeyError, TypeError, ValueError):
            continue
        if day >= cutoff and math.isfinite(value):
            observations[day] = value
    values = sorted(observations.items())
    if not values:
        return {"code": "no_data", "error": "No daily FRED observations were available in this period."}
    if operation == "quote":
        day, value = values[-1]
        previous = values[-2][1] if len(values) > 1 else None
        return {
            "symbol": symbol, "name": name, "price": value, "previous_close": previous,
            "change_percent": 100 * (value - previous) / previous if previous else None,
            "market_date": day.isoformat(), "quote_type": "INDEX", "market_state": "CLOSED",
        }
    if args[0] in ("1d", "5d"):
        values = values[-int(args[0][:-1]):]
    # Daily observations are plotted as zero-range bars, without an implied volume.
    return [{"timestamp": int(datetime.combine(day, time(), timezone.utc).timestamp()),
             "open": value, "high": value, "low": value, "close": value, "volume": None}
            for day, value in values]


if __name__ == "__main__":
    arguments = sys.argv[1:]
    fincept_json.emit(fetch(*arguments) if len(arguments) >= 2 else
                      {"code": "bad_args", "error": "Missing FRED operation or symbol."})
