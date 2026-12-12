from datetime import date, timedelta
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch


def load_market():
    path = Path(__file__).resolve().parents[1] / "scripts" / "derivatives" / "deriv_market.py"
    spec = spec_from_file_location("deriv_market", path)
    market = module_from_spec(spec)
    spec.loader.exec_module(market)
    return market


def test_cboe_chain_distinguishes_missing_open_interest_from_zero():
    market = load_market()
    quotes = [
        {"option": "SPY271217C00100000"},
        {"option": "SPY271217C00101000", "open_interest": 0},
        {"option": "SPY271217C00102000", "open_interest": 30},
        {"option": "SPY271217C00103000", "open_interest": -3},
        {"option": "SPYW271217C00100000", "open_interest": 0},
        {"option": "SPY271217C00104000"},
        {"option": "SPY271217C00105000", "open_interest": 4.00001},
    ]
    body = {"data": {"last_trade_time": "2027-12-15T12:00:00", "options": quotes}}
    provider = SimpleNamespace(get=lambda *args, **kwargs: SimpleNamespace(status_code=200, json=lambda: body))

    with patch.dict("sys.modules", {"requests": provider}):
        chain = market.cboe_chain("SPY")

    interest = chain["columns"].index("oi")
    assert chain["open_interest_nullable"] is True
    assert [row[interest] for row in chain["rows"]] == [0, 0, 30, None, None, None]


def test_yahoo_chain_preserves_explicit_zero_and_missing_oi():
    market = load_market()
    quotes = [
        {"strike": 100, "openInterest": float("nan")},
        {"strike": 101, "openInterest": 0},
        {"strike": 102, "openInterest": 41},
    ]
    frame = SimpleNamespace(to_dict=lambda shape: quotes)
    options = SimpleNamespace(options=[(date.today() + timedelta(days=30)).isoformat()],
                              option_chain=lambda expiry: SimpleNamespace(calls=frame, puts=None))

    with patch.dict("sys.modules", {"yfinance": SimpleNamespace(Ticker=lambda symbol: options)}):
        chain = market.yahoo_chain("SPY", 1)

    interest = chain["columns"].index("oi")
    assert chain["open_interest_nullable"] is True
    assert [row[interest] for row in chain["rows"]] == [None, 0, 41]
