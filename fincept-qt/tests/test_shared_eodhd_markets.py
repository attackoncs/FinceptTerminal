"""Provider routing and normalization for EODHD's non-stock daily markets."""

from datetime import date
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import equity_market_data as equity


class TestSharedEodhdMarkets(unittest.TestCase):
    def test_exact_risk_and_dashboard_instruments(self):
        for symbol, ticker, exchange, asset_type in (
            ("^GSPC", "GSPC", "INDX", "INDEX"),
            ("^VIX", "VIX", "INDX", "INDEX"),
            ("^N225", "N225", "INDX", "INDEX"),
            ("^TNX", "US10Y", "GBOND", "YIELD"),
            ("AUDJPY=X", "AUDJPY", "FOREX", "CURRENCY"),
            ("JPY=X", "USDJPY", "FOREX", "CURRENCY"),
            ("HG=F", "HG", "COMM", "FUTURE"),
            ("GC=F", "GC", "COMM", "FUTURE"),
            ("SI=F", "SI", "COMM", "FUTURE"),
            ("CL=F", "CL", "COMM", "FUTURE"),
            ("BZ=F", "BZ", "COMM", "FUTURE"),
            ("NG=F", "NG", "COMM", "FUTURE"),
        ):
            with self.subTest(symbol=symbol), patch("eodhd_data.get_eod_data") as get_eod:
                get_eod.return_value = [{
                    "date": date.today().isoformat(), "open": 3, "high": 5, "low": 3, "close": 4,
                    "adjusted_close": 0.5,
                }]
                quote = equity.fetch_shared("eod-historical", "quote", symbol)
                self.assertEqual(get_eod.call_args.args, (ticker,))
                self.assertEqual(get_eod.call_args.kwargs["exchange"], exchange)
                self.assertEqual(quote["symbol"], symbol)
                self.assertEqual(quote["price"], 4)
                self.assertEqual(quote["quote_type"], asset_type)

    def test_risk_series_uses_daily_unadjusted_close(self):
        with patch("eodhd_data.get_eod_data", return_value=[
            {"date": "2026-02-02", "open": 1, "high": 5, "low": 1, "close": 3, "adjusted_close": 50},
            {"date": "2026-02-01", "open": 1, "high": 3, "low": 1, "close": 2, "adjusted_close": 30},
        ]):
            bars = equity.fetch_shared("eod-historical", "historical_period", "HG=F", "1y", "1d")
        self.assertEqual([bar["close"] for bar in bars], [2, 3])

    def test_does_not_guess_futures_or_request_an_intraday_series(self):
        with patch("eodhd_data.get_eod_data") as get_eod:
            for operation, symbol, args in (
                ("quote", "UNVERIFIED=F", ()),
                ("historical_period", "GC=F", ("5d", "1h")),
                ("info", "^GSPC", ()),
                ("quote", "DX-Y.NYB", ()),
            ):
                with self.subTest(symbol=symbol, operation=operation):
                    self.assertEqual(equity.fetch_shared("eod-historical", operation, symbol, *args)["code"],
                                     "unsupported")
            get_eod.assert_not_called()

    def test_passes_through_quota_error(self):
        with patch("eodhd_data.get_eod_data", return_value={"error": "HTTP 429: Too Many Requests"}):
            result = equity.fetch_shared("eod-historical", "quote", "^GSPC")
        self.assertEqual(result["code"], "rate_limited")


if __name__ == "__main__":
    unittest.main()
