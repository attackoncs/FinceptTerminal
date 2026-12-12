import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))

import frankfurter_market_data as feed


class FrankfurterMarketDataTest(unittest.TestCase):
    def test_yahoo_shorthand_preserves_fx_direction_and_ignores_other_pairs(self):
        with patch.object(feed.requests, "get") as request:
            request.return_value.json.return_value = [
                {"base": "USD", "quote": "JPY", "date": "2026-12-10", "rate": 150},
                {"base": "JPY", "quote": "USD", "date": "2026-12-10", "rate": 0.0067},
                {"base": "USD", "quote": "JPY", "date": "2026-12-09", "rate": 149},
            ]
            result = feed.fetch("quote", "JPY=X")
        self.assertEqual(request.call_args.kwargs["params"]["base"], "USD")
        self.assertEqual(result["symbol"], "JPY=X")
        self.assertEqual(result["price"], 150)
        self.assertEqual(result["previous_close"], 149)

    def test_unsupported_index_and_intraday_never_call_reference_api(self):
        with patch.object(feed.requests, "get") as request:
            self.assertEqual(feed.fetch("quote", "DX-Y.NYB")["code"], "unsupported")
            self.assertEqual(feed.fetch("historical_period", "EURUSD=X", "5d", "1h")["code"], "unsupported")
        request.assert_not_called()
