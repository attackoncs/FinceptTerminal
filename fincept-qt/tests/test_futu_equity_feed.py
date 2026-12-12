"""Contract tests for the read-only Futu OpenD adapter with no live account."""
from contextlib import contextmanager
from datetime import date, datetime, timezone, timedelta
from tempfile import TemporaryDirectory
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import MagicMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import futu_equity_feed as futu


def frame(*rows):
    return SimpleNamespace(to_dict=lambda orient: list(rows) if orient == "records" else None)


class FutuEquityFeedTests(unittest.TestCase):
    def setUp(self):
        self.context = MagicMock()
        self.sdk = SimpleNamespace(RET_OK=0, Market=SimpleNamespace(HK="HK"),
                                   KLType=SimpleNamespace(K_15M="15m", K_DAY="day"),
                                   AuType=SimpleNamespace(NONE="none"))

        @contextmanager
        def fake_quote_context():
            yield self.sdk, self.context

        fake = patch.object(futu, "_quote_context", fake_quote_context)
        fake.start()
        self.addCleanup(fake.stop)

    def test_exact_supported_symbols_only(self):
        for source, target in (("aapl", "US.AAPL"), ("0700.HK", "HK.00700"), ("HK.700", "HK.00700"),
                               ("600519.SS", "SH.600519"), ("000001.SZ", "SZ.000001"),
                               ("000001.SS", "SH.000001"), ("^HSI", "HK.800000")):
            with self.subTest(source=source):
                self.assertEqual(futu.provider_symbol(source), target)
        for symbol in ("^GSPC", "^IXIC", "BTC-USD", "EURUSD=X", "SHOP.TO", "BRK-B"):
            with self.subTest(symbol=symbol):
                self.assertIsNone(futu.provider_symbol(symbol))

    def test_batch_preserves_exact_symbols_and_fetches_once(self):
        self.context.get_market_snapshot.return_value = (0, frame(
            {"code": "HK.00700", "name": "Tencent", "last_price": 310, "prev_close_price": 300},
            {"code": "US.AAPL", "name": "Apple", "last_price": 201, "prev_close_price": 200,
             "update_time": "2026-07-01 10:15:00"}))
        results = futu.quote_batch(["AAPL", "US.AAPL", "0700.HK", "^GSPC"])
        self.context.get_market_snapshot.assert_called_once_with(["US.AAPL", "HK.00700"])
        self.assertEqual(results["US.AAPL"]["symbol"], "US.AAPL")
        self.assertEqual(results["0700.HK"]["currency"], "HKD")
        self.assertAlmostEqual(results["AAPL"]["change_percent"], 0.5)
        expected = int(datetime(2026, 7, 1, 14, 15, tzinfo=timezone.utc).timestamp())
        self.assertEqual(results["AAPL"]["timestamp"], expected)
        self.assertEqual(results["^GSPC"]["code"], "unsupported")

    def test_missing_snapshot_does_not_substitute_wrong_instrument(self):
        self.context.get_market_snapshot.return_value = (0, frame({"code": "US.MSFT", "last_price": 200}))
        self.assertEqual(futu.fetch("AAPL", "quote")["code"], "no_data")

    def test_batch_preserves_the_hk_rmb_counter_currency(self):
        self.context.get_market_snapshot.return_value = (0, frame({"code": "HK.80700", "last_price": 200}))
        self.assertEqual(futu.fetch("HK.80700", "quote")["currency"], "CNY")

    def test_provider_error_classification_does_not_echo_diagnostic(self):
        self.context.get_market_snapshot.return_value = (-1, "NO permission for confidential account '1234'")
        result = futu.fetch("AAPL", "quote")
        self.assertEqual(result["code"], "permission_denied")
        self.assertNotIn("1234", result["error"])

    def test_static_profile_is_not_a_quote_or_guessed_company_data(self):
        self.context.get_stock_basicinfo.return_value = (0, frame({
            "code": "HK.00700", "name": "Tencent", "exchange_type": "HKEX", "stock_type": "STOCK"}))
        result = futu.fetch("0700.HK", "info")
        self.assertEqual(result["company_name"], "Tencent")
        self.assertNotIn("industry", result)
        self.context.get_stock_basicinfo.assert_called_once_with("HK", code_list=["HK.00700"])

    def test_history_uses_cursor_unadjusted_and_market_timezone(self):
        bar = {"code": "US.AAPL", "open": 10, "high": 12, "low": 9, "close": 11, "volume": 123}
        self.context.request_history_kline.side_effect = [
            (0, frame({**bar, "time_key": "2026-07-02 09:45:00"}), b"page-two"),
            (0, frame({**bar, "time_key": "2026-07-02 09:30:00"}), None),
        ]
        rows = futu.fetch("AAPL", "historical_period", "1d", "15m")
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[1]["timestamp"] - rows[0]["timestamp"], 900)
        self.assertEqual(rows[0]["volume"], 123)
        self.assertEqual(self.context.request_history_kline.call_args_list[0].kwargs["autype"], "none")
        self.assertEqual(self.context.request_history_kline.call_args_list[1].kwargs["page_req_key"], b"page-two")

    def test_repeated_cursor_fails_explicitly_without_silent_truncation(self):
        self.context.request_history_kline.return_value = (0, frame(), b"page")
        result = futu.fetch("AAPL", "historical_period", "1mo", "1d")
        self.assertEqual(result["code"], "upstream_down")
        self.assertEqual(self.context.request_history_kline.call_count, 2)

    def test_unknown_interval_is_rejected_before_request(self):
        self.assertEqual(futu.fetch("AAPL", "historical_period", "1mo", "2m")["code"], "unsupported")
        self.context.request_history_kline.assert_not_called()


    def test_browse_all_periods(self):
        today = datetime.now(futu.ZoneInfo("America/New_York")).date()
        end = today - timedelta(days=120)
        cursor = end.strftime("ft%Y%m%d")
        for interval in futu._INTERVALS:
            start, last = futu._history_dates(cursor, interval, "US")
            self.assertEqual(last, end.isoformat())
            self.assertLess(start, last)
            if interval == "1wk":
                self.assertEqual(date.fromisoformat(start).weekday(), 0)
        self.assertLess(futu._history_dates("max", "1m", "US")[0], (today-timedelta(days=2800)).isoformat())
        self.assertLess(futu._history_dates("max", "1d", "US")[0], (today-timedelta(days=7000)).isoformat())
        for invalid in ("ft20230230", "ft29990101", "ftXYZ"):
            self.assertEqual(futu.fetch("AAPL", "historical_period", invalid, "1d")["code"], "unsupported")
        self.context.request_history_kline.assert_not_called()

    def test_over_thirty_pages(self):
        bar = dict(code="US.AAPL", open=1, high=3, low=1, close=2, volume=10)
        self.context.request_history_kline.side_effect = [
            (0, frame(dict(bar, time_key=f"2025-01-02 10:{i:02}:00")), bytes([i]) if i < 32 else None)
            for i in range(33)]
        with patch.dict("os.environ", {}, clear=True):
            rows = futu.fetch("AAPL", "historical_period", "ft20250102", "15m")
        self.assertEqual(len(rows), 33)
        self.assertEqual(self.context.request_history_kline.call_args.kwargs["end"], "2025-01-02")

    def test_range_and_offline(self):
        row = dict(code="US.AAPL", open=1, high=3, low=1, close=2, volume=10, time_key="2025-01-02 10:00:00")
        self.context.request_history_kline.return_value = (0, frame(row), None)
        with TemporaryDirectory() as tmp, patch.dict("os.environ", {"FINCEPT_DATA_DIR": tmp}, clear=True):
            args = ("AAPL", date(2025,1,2), date(2025,1,3), "15m")
            rows = futu.history_range(*args)
            self.assertEqual(len(rows), 1)
            with patch.dict("os.environ", FINCEPT_FUTU_OFFLINE="1"), patch.object(futu, "_quote_context") as gateway:
                self.assertEqual(futu.history_range(*args), rows)
                with patch.dict("os.environ", FINCEPT_FUTU_OPEND_PORT="12345"):
                    self.assertEqual(futu.history_range(*args)["code"], "cache_miss")
                gateway.assert_not_called()


    def test_weekly_reloads_current_week(self):
        self.sdk.KLType.K_WEEK = "week"
        today = datetime.now(futu.ZoneInfo("America/New_York")).date()
        monday = today - timedelta(days=today.weekday())
        bar = dict(code="US.AAPL", open=1, high=3, low=1, close=2, volume=10, time_key=monday.isoformat())
        self.context.request_history_kline.side_effect = [(0, frame(bar), None), (0, frame(dict(bar, close=3)), None)]
        with TemporaryDirectory() as tmp, patch.dict("os.environ", {"FINCEPT_DATA_DIR": tmp}, clear=True):
            for price in (2, 3):
                rows = futu.fetch("AAPL", "historical_period", "5y", "1wk")
                self.assertEqual(rows[-1]["close"], price)
            self.assertEqual(self.context.request_history_kline.call_args.kwargs["start"], monday.isoformat())


class FutuGatewayTests(unittest.TestCase):
    def test_connects_to_loopback_and_always_closes(self):
        sdk = MagicMock()
        with patch.object(futu, "import_module", return_value=sdk), patch.dict(
            "os.environ", {futu._PORT_ENV: "12000"}
        ):
            with self.assertRaisesRegex(RuntimeError, "test error"):
                with futu._quote_context():
                    raise RuntimeError("test error")
        sdk.OpenQuoteContext.assert_called_once_with(host="127.0.0.1", port=12000, is_async_connect=True)
        sdk.SysConfig.set_all_thread_daemon.assert_called_once_with(True)
        sdk.SysConfig.enable_console_log.assert_called_once_with(False)
        sdk.OpenQuoteContext.return_value.set_sync_query_connect_timeout.assert_called_once_with(3)
        sdk.OpenQuoteContext.return_value.close.assert_called_once_with()

    def test_invalid_port_rejected_without_importing_sdk(self):
        with patch.object(futu, "import_module") as loader, patch.dict("os.environ", {futu._PORT_ENV: "invalid"}):
            result = futu.fetch("AAPL", "quote")
        self.assertEqual(result["code"], "invalid_config")
        loader.assert_not_called()


if __name__ == "__main__":
    unittest.main()
