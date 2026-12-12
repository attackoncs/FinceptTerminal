"""Daily technical indicators from the closes supplied by the terminal."""

from datetime import date
import json
import math
from statistics import fmean
import sys

from Analytics.technical_analysis.momentum_indicators import wilder_rsi


def compute(payload):
    if not isinstance(payload, dict) or not isinstance(payload.get("closes"), dict) or len(payload["closes"]) != 1:
        raise ValueError("Supply one closing-price series.")
    symbol, raw = next(iter(payload["closes"].items()))
    closes = sorted((date.fromisoformat(day), value) for day, value in raw.items()
                    if math.isfinite(value) and value > 0)
    if len(closes) < 20:
        raise ValueError("At least 20 daily closes are required.")
    prices = [value for _, value in closes]
    rsi = 50.0 if all(value == prices[-1] for value in prices) else float(wilder_rsi(prices).iloc[-1])
    return {
        "symbol": symbol,
        "end": closes[-1][0].isoformat(),
        "observations": len(prices),
        "close": prices[-1],
        "rsi_14": rsi,
        **{f"sma_{period}": fmean(prices[-period:]) if len(prices) >= period else None
           for period in (20, 50, 200)},
    }


if __name__ == "__main__":
    try:
        print(json.dumps(compute(json.load(sys.stdin)), allow_nan=False))
    except (ValueError, TypeError, KeyError, AttributeError, OverflowError) as error:
        print(json.dumps({"error": str(error)}))
        sys.exit(1)
