from datetime import date, datetime, timezone
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))

import backtest_market_history as history


def candle(day):
    stamp = int(datetime.fromisoformat(day).replace(tzinfo=timezone.utc).timestamp())
    return {"timestamp": stamp, "open": 3, "high": 5, "low": 2, "close": 4, "volume": 1000}


class BacktestMarketHistoryTest(unittest.TestCase):
    def test_longbridge_preserves_shanghai_date_and_excludes_end(self):
        rows = [{**candle("2021-12-09"), "trading_date": "2021-12-10"},
                {**candle("2021-12-10"), "trading_date": "2021-12-11"}]
        with patch("longbridge_equity_feed.history_range", return_value=rows) as fetch:
            result = history.fetch_history("longbridge", "000001.SS", "2021-12-10", "2021-12-11", "1d")
        fetch.assert_called_once_with("000001.SS", date(2021, 12, 10), date(2021, 12, 10), "1d")
        self.assertEqual(len(result), 1)
        self.assertEqual(result[0]["timestamp"], candle("2021-12-10")["timestamp"])
        self.assertEqual(result[0]["exchange_timezone"], "Asia/Shanghai")

    def test_eodhd_fetches_the_requested_window_not_a_rolling_period(self):
        with patch("eodhd_data.get_eod_data", return_value=[
            {"date": "2022-04-01", "open": 3, "high": 5, "low": 2, "close": 4, "volume": 1000}
        ]) as request:
            rows = history.fetch_history("eod-historical", "SPY", "2022-04-01", "2022-04-04", "1d")
        request.assert_called_once_with("SPY", exchange="US", from_date="2022-04-01", to_date="2022-04-03")
        self.assertEqual(rows[0]["trading_date"], "2022-04-01")

    def test_partial_history_cannot_silently_run(self):
        with patch("equity_market_data.history_range", return_value=[candle("2024-01-09")]):
            result = history.fetch_history("eod-historical", "SPY", "2021-01-01", "2024-01-10", "1d")
        self.assertEqual(result["code"], "partial_history")

    def test_provider_auth_failure_is_returned_without_switching_source(self):
        denied = {"error": "No OpenAPI permission", "code": "permission_denied"}
        with patch("longbridge_equity_feed.history_range", return_value=denied):
            self.assertEqual(history.fetch_history("longbridge", "AAPL", "2024-01-01", "2024-02-01", "1d"), denied)

    def test_hour_alias_reaches_provider_as_one_hour(self):
        with patch("longbridge_equity_feed.history_range", return_value=[candle("2024-01-11")]) as request:
            rows = history.fetch_history("longbridge", "SPY", "2024-01-10", "2024-01-12", "60m")
        self.assertEqual(request.call_args.args[-1], "1h")
        self.assertEqual(rows[0]["trading_date"], "2024-01-10")

    def test_massive_requests_raw_bars_for_backtest(self):
        row = {"t": 1711989000000, "o": 3, "h": 5, "l": 2, "c": 4, "v": 1000}
        with patch("polygon_io_data._make_request", return_value={"results": [row]}) as request:
            result = history.fetch_history("massive", "SPY", "2024-04-01", "2024-04-03", "1d")
        self.assertTrue(isinstance(result, list))
        self.assertEqual(request.call_args.args[1]["adjusted"], "false")
        self.assertTrue(request.call_args.args[0].endswith("/2024-04-01/2024-04-02"))
