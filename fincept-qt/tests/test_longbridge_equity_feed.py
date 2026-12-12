"""Contract tests for the Longbridge adapter with the SDK response mocked."""

import sys
import unittest
from tempfile import TemporaryDirectory
from datetime import date, datetime, timezone
from decimal import Decimal
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import longbridge_equity_feed as feed


def quote(symbol):
    return SimpleNamespace(symbol=symbol, last_done=Decimal("15"), prev_close=Decimal("12"),
                           timestamp=datetime(2025, 1, 2, 14, 30, tzinfo=timezone.utc),
                           open=Decimal("13"), high=Decimal("16"), low=Decimal("11"), volume=1000)


class LongbridgeAdapterTest(unittest.TestCase):
    def test_mappings_keep_exact_market(self):
        symbols = {"00700.HK": "700.HK", "600519.SS": "600519.SH", "000001.SZ": "000001.SZ",
                   "BRK-B": "BRK.B.US", "AAPL": "AAPL.US", "^GSPC": ".SPX.US", "^HSI": "HSI.HK",
                   "^NDX": ".NDX.US", "^VIX": ".VIX.US"}
        for original, native in symbols.items():
            self.assertEqual(feed.instrument_symbol(original), native)
        for unsupported in ("SHOP.TO", "CL=F", "EURUSD=X", "^TNX", "D05.SG"):
            self.assertIsNone(feed.instrument_symbol(unsupported))

    def test_supported_requests_report_missing_key_without_import_or_network(self):
        with patch.dict("os.environ", {}, clear=True), patch.object(feed.importlib, "import_module") as module:
            self.assertEqual(feed.fetch("AAPL", "quote")["code"], "missing_key")
        module.assert_not_called()

    def test_quote_batch_deduplicates_aliases_and_returns_original_symbols(self):
        context = Mock()
        context.quote.return_value = [quote(".SPX.US"), quote("700.HK")]
        with patch.object(feed, "_connection", return_value=(None, context)):
            results = feed.quote_batch(["^GSPC", "0700.HK", "700.HK", "MSFT", "EURUSD=X"])
        context.quote.assert_called_once_with([".SPX.US", "700.HK", "MSFT.US"])
        self.assertEqual(results["^GSPC"]["quote_type"], "INDEX")
        self.assertEqual(results["0700.HK"]["symbol"], "0700.HK")
        self.assertEqual(results["700.HK"]["currency"], "HKD")
        self.assertEqual(results["700.HK"]["change_percent"], 25)
        self.assertEqual(results["700.HK"]["timestamp"], 1735828200)
        self.assertEqual(results["MSFT"]["code"], "no_data")
        self.assertEqual(results["EURUSD=X"]["code"], "unsupported")

    def test_permission_error_does_not_echo_exception_text(self):
        class Denied(Exception):
            code = 301604

        with patch.object(feed, "_connection", side_effect=Denied("internal exception detail")):
            result = feed.fetch("MSFT", "quote")
        self.assertEqual(result["code"], "permission_denied")
        self.assertIn("301604", result["error"])
        self.assertNotIn("internal exception detail", result["error"])

    def test_authorization_errors_keep_numeric_code_and_explain_cause(self):
        for code, wording in ((-401003, "expired"), (403201, "signature"), (403205, "allowlist")):
            with self.subTest(code=code):
                error = Exception("private credential")
                error.code = code
                result = feed._provider_error(error)
                self.assertEqual(result["code"], "auth_failed")
                self.assertIn(str(code), result["error"])
                self.assertIn(wording, result["error"])
                self.assertNotIn("private credential", result["error"])

    def test_sdk_selects_official_region_with_no_endpoint_override(self):
        sdk = Mock()
        values = dict(zip(feed._CREDENTIALS, ("key", "secret", "token")))
        with patch.dict("os.environ", values, clear=True), patch.object(feed.importlib, "import_module", return_value=sdk):
            feed._connection()
        sdk.Config.from_apikey.assert_called_once_with("key", "secret", "token", enable_print_quote_packages=False)

    def test_profile_rejects_data_for_other_listing(self):
        context = Mock()
        context.static_info.return_value = [
            SimpleNamespace(symbol="MSFT.US", name_cn="Wrong", name_hk="Wrong", name_en="Wrong"),
            SimpleNamespace(symbol="700.HK", name_cn="腾讯控股", name_hk="騰訊控股", name_en="Tencent",
                            exchange="SEHK", currency="HKD", total_shares=100),
        ]
        with patch.object(feed, "_connection", return_value=(None, context)):
            profile = feed.fetch("0700.HK", "info")
        self.assertEqual(profile["company_name"], "腾讯控股")
        self.assertEqual(profile["symbol"], "0700.HK")

    def test_history_paginates_backwards_and_preserves_raw_ohlcv(self):
        context = Mock()
        sdk = SimpleNamespace(Period=SimpleNamespace(Day="day"), AdjustType=SimpleNamespace(NoAdjust="raw"))
        a = SimpleNamespace(timestamp=datetime(2024, 2, 5, 14, tzinfo=timezone.utc),
                            open=10, high=12, low=7, close=11, volume=80)
        b = SimpleNamespace(timestamp=datetime(2024, 2, 6, 14, tzinfo=timezone.utc),
                            open=11, high=13, low=8, close=12, volume=90)
        context.history_candlesticks_by_date.side_effect = [[b, a], [a]]
        with patch.object(feed, "_connection", return_value=(sdk, context)), patch.object(feed, "_PAGE_SIZE", 2):
            result = feed.fetch("AAPL", "historical_period", "max", "1d")
        calls = context.history_candlesticks_by_date.call_args_list
        self.assertEqual(calls[0].args[:3], ("AAPL.US", "day", "raw"))
        self.assertEqual(calls[1].args[4].isoformat(), "2024-02-05")
        self.assertEqual([row["close"] for row in result], [11, 12])

    def test_daily_cache_refreshes_tail_and_extends_left_for_same_account_only(self):
        context = Mock()
        sdk = SimpleNamespace(Period=SimpleNamespace(Day="day"), AdjustType=SimpleNamespace(NoAdjust="raw"))
        def bars(*days):
            return [SimpleNamespace(timestamp=datetime(2025, 1, day, tzinfo=timezone.utc),
                                    open=1, high=10, low=1, close=day, volume=1) for day in days]

        first, middle, last = [date(2025, 1, d) for d in (1, 2, 4)]
        fetch = context.history_candlesticks_by_date
        fetch.side_effect = [bars(2, 3, 4), bars(4), bars(1), bars(4), bars(1, 2), bars(3)]
        env = dict(zip(feed._CREDENTIALS, ("key", "secret", "private-token")))
        with TemporaryDirectory() as tmp, patch.dict("os.environ", dict(env, FINCEPT_DATA_DIR=tmp)), \
                patch.object(feed, "_connection", return_value=(sdk, context)):
            feed.history_range("AAPL", middle, last, "1d")
            result = feed.history_range("AAPL", first, last, "1d")
            self.assertEqual([r["close"] for r in result], [1, 2, 3, 4])
            self.assertEqual([c.args[3:] for c in fetch.call_args_list], [(middle, last), (last, last), (first, first)])
            feed.history_range("AAPL", first, last, "1d")
            self.assertEqual(fetch.call_args.args[3:], (last, last))
            with patch.dict("os.environ", LONGBRIDGE_ACCESS_TOKEN="other"):
                self.assertEqual(len(feed.history_range("AAPL", first, last, "1d")), 2)
                self.assertEqual(fetch.call_args.args[3:], (first, last))
            self.assertEqual(len(feed.history_range("700.HK", first, last, "1d")), 1)
            self.assertEqual(fetch.call_args.args[3:], (first, last))
            for path in Path(tmp).rglob("*.json"):
                self.assertNotIn("private-token", path.read_text())
                path.write_text("corrupt")
            fetch.side_effect = [bars(1, 2), TimeoutError()]
            feed.history_range("AAPL", first, last, "1d")
            self.assertEqual(fetch.call_args.args[3:], (first, last))
            self.assertEqual(feed.history_range("AAPL", first, last, "1d")["code"], "network")

    def test_invalid_operation_does_not_open_a_connection(self):
        with patch.object(feed, "_connection") as connection:
            self.assertEqual(feed.fetch("AAPL", "quote", "wrong")["code"], "unsupported")
            self.assertEqual(feed.fetch("AAPL", "historical_period", "wrong", "1d")["code"], "unsupported")
        connection.assert_not_called()


if __name__ == "__main__":
    unittest.main()
