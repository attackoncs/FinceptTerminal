"""Local fixed-weight risk metrics from the closes supplied by the terminal."""

from datetime import date
import json
import math
import sys

import numpy as np
import pandas as pd

from portfolio_metrics import MIN_RISK_OBS, risk_block


def compute(payload):
    if not isinstance(payload, dict) or not isinstance(payload.get("closes"), dict) or not payload["closes"]:
        raise ValueError("Supply at least one closing-price series.")
    closes = payload["closes"]
    weights = payload.get("weights", {})
    if not weights:
        weights = dict.fromkeys(closes, 1.0)
    if not isinstance(weights, dict) or set(weights) != set(closes):
        raise ValueError("Supply one weight for each holding.")
    if any(not math.isfinite(w) or w < 0 for w in weights.values()) or not any(weights.values()):
        raise ValueError("Portfolio weights must be finite and nonnegative with a positive total.")
    largest = max(weights.values())
    normalized = pd.Series({symbol: w / largest for symbol, w in weights.items() if w > 0})
    normalized /= normalized.sum()

    series = {}
    for symbol in normalized.index:
        levels = {
            date.fromisoformat(day): value
            for day, value in closes[symbol].items()
            if math.isfinite(value) and value > 0
        }
        series[symbol] = pd.Series(levels, dtype=float)
    paired = pd.concat(series, axis=1, join="inner").sort_index()
    if len(paired) <= MIN_RISK_OBS:
        raise ValueError(f"At least {MIN_RISK_OBS} common return observations are required. Found {max(0, len(paired) - 1)}.")
    returns = paired.pct_change(fill_method=None).iloc[1:]
    if not np.isfinite(returns.to_numpy()).all():
        raise ValueError("The closing prices produced a return outside the supported numeric range.")

    metrics, _, holdings = risk_block(returns, normalized, None, 252, [0.95], 1, 0, None)
    equity = (1 + returns.dot(normalized)).cumprod()
    peak = equity.cummax().clip(lower=1.0)
    drawdown = float((1 - equity / peak).max())
    correlation = returns.corr().to_dict()
    return {
        "start": paired.index[0].isoformat(),
        "end": paired.index[-1].isoformat(),
        "observations": len(returns),
        "volatility": metrics["ann_vol"],
        "drawdown": drawdown if math.isfinite(drawdown) else None,
        "var_95": metrics["var_95_1d"],
        "expected_shortfall_95": metrics["cvar_95_1d"],
        "diversification": metrics["diversification_ratio"],
        "holdings": holdings,
        "correlation": {
            symbol: {other: value if math.isfinite(value) else None for other, value in row.items()}
            for symbol, row in correlation.items()
        },
    }


if __name__ == "__main__":
    try:
        print(json.dumps(compute(json.load(sys.stdin)), allow_nan=False))
    except (ValueError, TypeError, KeyError, AttributeError, OverflowError) as error:
        print(json.dumps({"error": str(error)}))
        sys.exit(1)
