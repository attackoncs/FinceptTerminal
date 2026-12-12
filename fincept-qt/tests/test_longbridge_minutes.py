import os
import sys
import unittest
from datetime import date, datetime, timedelta, timezone
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import longbridge_equity_feed as feed
from broker_history_budget import _reserve_request


def bar(day):
    return SimpleNamespace(timestamp=datetime(day.year, day.month, day.day, 15, tzinfo=timezone.utc),
                           open=1, high=2, low=1, close=2, volume=10)


class Minutes(unittest.TestCase):
    def setUp(self):
        self.ctx = Mock()
        self.get = self.ctx.history_candlesticks_by_date
        self.get.side_effect = lambda symbol, period, adjust, first, last: [bar(first), bar(last)]
        sdk = SimpleNamespace(Period=SimpleNamespace(Min_1=1, Min_60=60),
                              AdjustType=SimpleNamespace(NoAdjust=0))
        for item in (patch.object(feed, "_connection", return_value=(sdk, self.ctx)),
                     patch.dict(os.environ, {}, clear=True)):
            item.start()
            self.addCleanup(item.stop)

    def test_long_intervals(self):
        for period in ("3mo", "3y", "8y", "max"):
            rows = feed.fetch("AVGO", "historical_period", period, "1h")
            self.assertIsInstance(rows, list)
            first, last = self.get.call_args.args[-2:]
            self.assertGreater((last-first).days, 60)
            if period != "3mo":
                self.assertEqual(first, last.replace(day=1, year=last.year-(8 if period=="8y" else 3)))

    def test_page_boundary_and_invalid(self):
        today = datetime.now(feed.ZoneInfo("America/New_York")).date()
        for years in (3, 8):
            month = today.replace(year=today.year-years, day=1)
            end = month + timedelta(days=2)
            feed.fetch("AVGO", "historical_period", end.strftime("lb%Y%m%d"), "1m")
            self.assertEqual(self.get.call_args.args[-2:], (month, end))
        for period in ("lb20260230", "lb30", "lb29990101"):
            self.assertEqual(feed.fetch("AVGO","historical_period",period,"1m")["code"],"unsupported")

    def test_many_pages(self):
        end = date(2025, 10, 1)
        self.get.side_effect = lambda s,p,a,f,e: [bar(e),bar(e-timedelta(days=1))] if e>f else [bar(e)]
        with patch.object(feed, "_PAGE_SIZE", 2):
            result = feed.history_range("AVGO", end-timedelta(days=30), end, "1m")
        self.assertEqual(len(result), 31)

    def test_cached_offline_range(self):
        with TemporaryDirectory() as tmp, patch.dict(os.environ, dict.fromkeys(feed._CREDENTIALS,"test"),
                                                      FINCEPT_DATA_DIR=tmp):
            args = ("AVGO",date(2025,1,2),date(2025,1,7),"1m")
            rows = feed.history_range(*args)
            self.assertIsInstance(rows,list)
            with patch.dict(os.environ, FINCEPT_LONGBRIDGE_OFFLINE="1"), patch.object(feed,"_connection") as sdk:
                self.assertEqual(feed.history_range(*args), rows)
                sdk.assert_not_called()

    def test_shared_budget(self):
        with TemporaryDirectory() as tmp, patch.dict(os.environ, FINCEPT_DATA_DIR=tmp):
            for i in range(60):
                self.assertEqual(_reserve_request(Path(tmp), 100.0), 0)
            self.assertGreater(_reserve_request(Path(tmp), 105.0), 25)
            self.assertEqual(_reserve_request(Path(tmp), 131.0), 0)

    def test_end_of_month_closed_at_entitlement_boundary(self):
        today = datetime.now(feed.ZoneInfo("America/New_York")).date()
        month = today.replace(year=today.year-3, day=1)
        self.get.side_effect = [[], [bar(month-timedelta(days=1))]]
        rows = feed.fetch("AVGO", "historical_period", month.strftime("lb%Y%m%d"), "1m")
        self.assertIsInstance(rows, list)
        self.assertEqual(self.get.call_args.args[-1], month-timedelta(days=1))

    def test_chart_cli_joins_overlapping_pages_and_replays_offline(self):
        from contextlib import redirect_stdout
        import io
        import json
        import equity_market_data

        def get_rows(symbol, period, adjust, first, last):
            stamps = [datetime.combine(first + timedelta(days=d), datetime.min.time(), timezone.utc)
                      + timedelta(hours=14, minutes=i)
                      for d in range((last-first).days+1) for i in range(390)]
            return [SimpleNamespace(timestamp=t, open=2, high=3, low=1, close=2, volume=10)
                    for t in stamps[-1000:]]

        def run():
            with redirect_stdout(io.StringIO()) as out:
                equity_market_data.main(["--shared", "longbridge", "historical_period", "AVGO", "lb20250206", "1m"])
            return json.loads(out.getvalue())

        self.get.side_effect = get_rows
        with TemporaryDirectory() as tmp, patch.dict(os.environ, dict.fromkeys(feed._CREDENTIALS,"test"),
                                                      FINCEPT_DATA_DIR=tmp):
            rows = run()
            self.assertGreater(self.get.call_count, 2)
            stamps = [r["timestamp"] for r in rows]
            self.assertEqual(stamps, sorted(set(stamps)))
            self.assertEqual(len(stamps), 14 * 390)
            self.get.reset_mock()
            with patch.dict(os.environ, FINCEPT_LONGBRIDGE_OFFLINE="1"):
                self.assertEqual(run(), rows)
                self.get.assert_not_called()
