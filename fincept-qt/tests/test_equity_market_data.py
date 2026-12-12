"""Mocked contract tests for the Equity Research provider adapter."""
from datetime import date
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))

import equity_market_data as equity
import polygon_io_data as massive


class EquityMarketDataTest(unittest.TestCase):
    def test_broker_uses_same_dispatch_in_equity_and_shared_market_views(self):
        for provider in ("longbridge", "futu"):
            with self.subTest(provider=provider), patch(f"{provider}_equity_feed.fetch", return_value={"price": 7}) as fetch:
                self.assertEqual(equity.fetch(provider, "quote", "0700.HK"), {"price": 7})
                self.assertEqual(equity.fetch_shared(provider, "quote", "0700.HK"), {"price": 7})
                fetch.assert_called_with("0700.HK", "quote")

    def test_broker_batch_emits_original_symbol_keys(self):
        quote = {"symbol": "AAPL", "price": 7}
        with patch("futu_equity_feed.quote_batch", return_value={"AAPL": quote}) as batch, patch("fincept_json.emit") as emit:
            equity.main(["--shared", "futu", "batch_quotes", "AAPL"])
        batch.assert_called_once_with(["AAPL"])
        emit.assert_called_once_with({"quotes_by_symbol": {"AAPL": quote}})

    def test_shared_forex_preserves_dashboard_symbol_and_uses_provider_pair(self):
        with patch("twelve_data._make_request", return_value={"close": "157.25"}) as request:
            result = equity.fetch_shared("twelve-data", "quote", "JPY=X")
        self.assertEqual(result["symbol"], "JPY=X")
        self.assertEqual(result["price"], 157.25)
        self.assertEqual(request.call_args.args[1]["symbol"], "USD/JPY")
        self.assertNotIn("country", request.call_args.args[1])

    def test_shared_crypto_maps_pair_without_changing_quote_currency(self):
        with patch("twelve_data._make_request", return_value={"close": "2100", "currency": "EUR"}) as request:
            result = equity.fetch_shared("twelve-data", "quote", "ETH-EUR")
        self.assertEqual(result["currency"], "EUR")
        self.assertEqual(request.call_args.args[1]["symbol"], "ETH/EUR")

    def test_shared_does_not_map_index_to_proxy(self):
        with patch("twelve_data._make_request") as request:
            result = equity.fetch_shared("twelve-data", "quote", "^GSPC")
        self.assertEqual(result["code"], "unsupported")
        request.assert_not_called()

    def test_massive_uses_matching_index_instead_of_etf_proxy(self):
        payload = {"results": [{"ticker": "I:COMP", "value": 1}, {"ticker": "I:SPX", "value": 4500,
                    "last_updated": 1763928807660000000, "session": {"previous_close": 4450}}]}
        with patch("polygon_io_data._make_request", return_value=payload) as request:
            result = massive._shared_market_data("quote", "^GSPC")
        self.assertEqual(result["symbol"], "^GSPC")
        self.assertEqual(result["price"], 4500)
        self.assertEqual(result["timestamp"], 1763928807)
        self.assertEqual(request.call_args.args[1], {"ticker": "I:SPX"})

    def test_rejects_foreign_listing_without_request(self):
        with patch("finnhub_data.get_quote") as request:
            result = equity.fetch("finnhub", "quote", "SHOP.TO")
        self.assertEqual(result["code"], "unsupported")
        request.assert_not_called()

    def test_rejects_unsupported_operation(self):
        self.assertEqual(equity.fetch("finnhub", "historical_period", "AAPL", "1mo", "1d")["code"],
                         "unsupported")

    def test_finnhub_quote_and_info(self):
        with patch("finnhub_data.get_quote", return_value={"c": 51.2, "dp": 2.4, "t": 1001}):
            result = equity.fetch("finnhub", "quote", "AAPL")
        self.assertEqual(result["price"], 51.2)
        self.assertEqual(result["timestamp"], 1001)
        self.assertEqual(result["change_percent"], 2.4)
        with patch("finnhub_data.get_company_profile", return_value={"name": "Apple", "marketCapitalization": 123}):
            result = equity.fetch("finnhub", "info", "AAPL")
        self.assertEqual(result["company_name"], "Apple")
        self.assertEqual(result["market_cap"], 123_000_000)

    def test_twelve_sorts_bars_and_preserves_missing_volume(self):
        today = date.today().isoformat()
        newest = {"datetime": f"{today} 16:15:00", "open": "1", "high": "2", "low": "1", "close": "2"}
        earlier = {**newest, "datetime": f"{today} 16:10:00", "volume": "104"}
        with patch("twelve_data._make_request", return_value={"values": [newest, earlier]}) as request:
            result = equity.fetch("twelve-data", "historical_period", "AAPL", "1d", "5m")
        self.assertEqual(request.call_args.args[1]["timezone"], "UTC")
        self.assertEqual(result[1]["timestamp"] - result[0]["timestamp"], 300)
        self.assertEqual(result[0]["volume"], 104)
        self.assertIsNone(result[1]["volume"])

    def test_marketstack_http_v2_end_of_day_quote(self):
        previous = {"date": "2026-01-03", "open": 9, "high": 12, "low": 8, "close": 10, "exchange": "XNAS"}
        latest = {**previous, "date": "2026-01-04", "close": 11}
        with patch("marketstack_data._make_request", return_value={"data": [latest, previous]}) as request:
            result = equity.fetch("marketstack", "quote", "AAPL")
        self.assertIn("/v2/eod", request.call_args.args[0])
        self.assertEqual(result["price"], 11)
        self.assertEqual(result["change_percent"], 10)

    def test_alpha_errors_keep_quota_classification(self):
        with patch("alpha_vantage_extra_data._make_request", return_value={"error": "API rate limit reached"}):
            result = equity.fetch("alpha-vantage", "quote", "AAPL")
        self.assertEqual(result["code"], "rate_limited")

    def test_eod_history_never_mixes_adjusted_close_with_raw_ohlc(self):
        row = {"date": date.today().isoformat(), "open": 10, "high": 12, "low": 9, "close": 11, "adjusted_close": 5}
        with patch("eodhd_data.get_eod_data", return_value=[row]):
            result = equity.fetch("eod-historical", "historical_period", "AAPL", "1mo", "1d")
        self.assertEqual(result[0]["close"], 11)

    def test_tiingo_empty_quote_is_not_data(self):
        with patch("tiingo_data.get_daily_prices", return_value=[]):
            result = equity.fetch("tiingo", "quote", "AAPL")
        self.assertEqual(result["code"], "no_data")


    def test_intrinio_history_follows_cursor_and_drops_incomplete_session(self):
        row = {"date": "2026-01-03", "open": 9, "high": 12, "low": 8, "close": 10}
        page_one = {"stock_prices": [{**row, "intraperiod": True}], "next_page": "page-2"}
        page_two = {"stock_prices": [row]}
        with patch("intrinio_data._make_request", side_effect=[page_one, page_two]) as request:
            result = equity.fetch("intrinio", "historical_period", "AAPL", "max", "1d")
        self.assertEqual(len(result), 1)
        self.assertEqual(request.call_args.args[1]["next_page"], "page-2")

    def test_marketstack_max_starts_with_free_range(self):
        row = {"exchange": "XNAS", "date": "2026-02-03", "open": 9, "high": 12, "low": 8, "close": 10}
        with patch("marketstack_data._make_request", return_value={"data": [row]}) as request:
            equity.fetch("marketstack", "historical_period", "AAPL", "max", "1d")
        params = request.call_args.args[1]
        self.assertLessEqual((date.fromisoformat(params["date_to"]) - date.fromisoformat(params["date_from"])).days, 365)

    def test_finage_trade_timestamp_is_normalized(self):
        with patch.dict("os.environ", {"FINAGE_API_KEY": "dummy-test-key"}), patch(
            "equity_market_data._finage_session.get"
        ) as request:
            request.return_value.json.return_value = {"symbol": "AAPL", "price": 51, "timestamp": 1763928807660}
            result = equity.fetch("finage", "quote", "AAPL")
        self.assertEqual(result["timestamp"], 1763928807)
        self.assertIn("/last/trade/stock/AAPL", request.call_args.args[0])


    def test_twelve_pages_older_rows_when_request_limit_is_reached(self):
        today = date.today().isoformat()
        row = {"datetime": f"{today} 16:10:00", "open": "1", "high": "2", "low": "1", "close": "2"}
        next_row = {**row, "datetime": f"{today} 16:05:00"}
        with patch("equity_market_data._TWELVE_PAGE_SIZE", 1, create=True), patch(
            "twelve_data._make_request", side_effect=[{"values": [row]}, {"values": [next_row]}, {"values": []}]
        ) as request:
            result = equity.fetch("twelve-data", "historical_period", "AAPL", "1d", "5m")
        self.assertEqual(len(result), 2)
        self.assertEqual(request.call_args_list[1].args[1]["end_date"], row["datetime"])

    def test_intrinio_never_uses_foreign_listing(self):
        payload = {"security": {"exchange_mic": "XTSE"}, "stock_prices": []}
        with patch("intrinio_data._make_request", return_value=payload):
            result = equity.fetch("intrinio", "quote", "AAPL")
        self.assertEqual(result["code"], "unsupported")

    def test_finage_does_not_expose_api_key_in_errors(self):
        sentinel = "dummy-test-key"
        with patch.dict("os.environ", {"FINAGE_API_KEY": sentinel}), patch(
            "equity_market_data._finage_session.get"
        ) as request:
            request.return_value.json.return_value = {"error": f"Forbidden, rejected key {sentinel}", "code": 403}
            result = equity.fetch("finage", "quote", "AAPL")
        self.assertEqual(result["code"], "auth_failed")
        self.assertNotIn(sentinel, result["error"])


    def test_tiingo_metadata_and_invalid_bar(self):
        with patch("tiingo_data.get_ticker_metadata", return_value={"name": "Apple", "exchangeCode": "NASDAQ"}):
            result = equity.fetch("tiingo", "info", "AAPL")
        self.assertEqual(result["exchange"], "NASDAQ")
        with patch("tiingo_data.get_daily_prices", return_value=[{"date": "2026-02-03", "close": "NaN"}]):
            result = equity.fetch("tiingo", "historical_period", "AAPL", "max", "1d")
        self.assertEqual(result["code"], "no_data")

    def test_alpha_quote_and_history_contract(self):
        with patch("alpha_vantage_extra_data._make_request", return_value={
            "Global Quote": {"05. price": "100.23", "10. change percent": "1.45%", "07. latest trading day": "2026-02-03"}
        }):
            result = equity.fetch("alpha-vantage", "quote", "AAPL")
        self.assertEqual(result["change_percent"], 1.45)
        with patch("alpha_vantage_extra_data._make_request", return_value={
            "Time Series (Daily)": {"2026-02-03": {"1. open": "3", "2. high": "5", "3. low": "2", "4. close": "3.4",
                                                    "5. volume": "23"}}
        }):
            result = equity.fetch("alpha-vantage", "historical_period", "AAPL", "max", "1d")
        self.assertEqual(result[0]["close"], 3.4)
        self.assertEqual(result[0]["volume"], 23)

    def test_twelve_quote_uses_percentage_not_absolute_change(self):
        payload = {"exchange": "NASDAQ", "close": "10", "change": "1", "percent_change": "11.11",
                   "datetime": "2026-02-03", "volume": "43"}
        with patch("twelve_data._make_request", return_value=payload):
            result = equity.fetch("twelve-data", "quote", "AAPL")
        self.assertEqual(result["price"], 10)
        self.assertEqual(result["change_percent"], 11.11)
        self.assertEqual(result["exchange"], "NASDAQ")

    def test_finage_aggregate_uses_millisecond_timestamps(self):
        with patch.dict("os.environ", {"FINAGE_API_KEY": "dummy-test-key"}), patch(
            "equity_market_data._finage_session.get"
        ) as request:
            request.return_value.json.return_value = {
                "results": [{"o": 1.1, "h": 1.2, "l": 0.9, "c": 1.0, "t": 1763928807660, "v": 60}]
            }
            result = equity.fetch("finage", "historical_period", "AAPL", "1mo", "15m")
        self.assertEqual(result[0]["timestamp"], 1763928807)
        self.assertIn("/agg/stock/AAPL/15/minute", request.call_args.args[0])

    def test_finnhub_http_and_missing_key_failures(self):
        payloads = [({"error": "key missing", "code": "missing_key"}, "missing_key"),
                    ({"error": "HTTP 429"}, "rate_limited")]
        for payload, code in payloads:
            with self.subTest(code=code), patch("finnhub_data.get_quote", return_value=payload):
                self.assertEqual(equity.fetch("finnhub", "quote", "AAPL")["code"], code)


if __name__ == "__main__":
    unittest.main()
