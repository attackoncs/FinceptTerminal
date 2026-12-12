"""Local-only tests for the Longbridge minute history cache."""
import os
import sys
import unittest
from datetime import date, timedelta
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from longbridge_intraday_cache import cached_history

JAN = date(2024, 1, 30)
FEB = date(2024, 2, 1)
DAY = timedelta(days=1)
OFF = {"FINCEPT_LONGBRIDGE_OFFLINE": "1"}


def bars(first, last):
    return [dict(trading_date=day.isoformat(), timestamp=day.toordinal() * 86400 + minute * 60,
                 open=3, high=4, low=2, close=3, volume=10)
            for day in (first + n * DAY for n in range((last - first).days + 1)) for minute in (1, 2)]


class MinuteCacheTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / 'cache' / 'test.json'
        self.download = Mock(side_effect=bars)
        env = patch.dict(os.environ, {"FINCEPT_LONGBRIDGE_OFFLINE": "0"})
        env.start()
        self.addCleanup(env.stop)

    def fetch(self, first=JAN, last=FEB):
        return cached_history(self.path, first, last, self.download)

    def test_month_shards_and_incremental_extension(self):
        self.assertEqual(self.fetch(), bars(JAN, FEB))
        self.assertEqual({c.args for c in self.download.call_args_list}, {(JAN, FEB - DAY), (FEB, FEB)})
        self.download.reset_mock()
        self.assertEqual(self.fetch(JAN - DAY, FEB), bars(JAN - DAY, FEB))
        self.assertEqual({c.args for c in self.download.call_args_list}, {(JAN - DAY, JAN - DAY), (FEB, FEB)})

    def test_refresh_replaces_duplicate_minute(self):
        self.fetch()
        updated = dict(bars(FEB, FEB)[-1], close=4)
        self.download.side_effect = lambda *_: [updated, updated]
        self.assertEqual(self.fetch(), bars(JAN, FEB)[:-1] + [updated])

    def test_no_network_without_complete_offline_coverage(self):
        self.fetch(JAN, JAN)
        self.fetch(FEB, FEB)
        self.download.reset_mock()
        with patch.dict(os.environ, OFF):
            self.assertEqual(self.fetch()["code"], "cache_miss")
            self.assertEqual(self.fetch(FEB, FEB), bars(FEB, FEB))
            self.assertEqual(cached_history(None, JAN, FEB, self.download)["code"], "cache_miss")
        self.download.assert_not_called()

    def test_error_never_claims_coverage(self):
        self.fetch()
        failure = {"code": "rate_limited", "error": "test"}
        self.download.side_effect = lambda *_: failure
        self.assertEqual(self.fetch(JAN, FEB + DAY), failure)
        with patch.dict(os.environ, OFF):
            self.assertEqual(self.fetch(JAN, FEB + DAY)["code"], "cache_miss")
            self.assertEqual(self.fetch(), bars(JAN, FEB))

    def test_bad_cache_recovered(self):
        self.fetch()
        for file in self.path.parent.rglob("*"):
            if file.is_file():
                file.write_bytes(b"broken")
        with patch.dict(os.environ, OFF):
            self.assertEqual(self.fetch()["code"], "cache_miss")
        self.assertEqual(self.fetch(), bars(JAN, FEB))

    def test_no_storage_and_disabled_storage(self):
        self.assertEqual(cached_history(None, JAN, FEB, self.download), bars(JAN, FEB))
        self.path.parent.touch()
        self.assertEqual(self.fetch(), bars(JAN, FEB))

    def test_extension_revalidates_previous_tail(self):
        self.fetch(JAN, JAN)
        self.download.reset_mock()
        self.fetch(JAN, FEB)
        self.assertEqual({c.args for c in self.download.call_args_list}, {(JAN, FEB - DAY), (FEB, FEB)})
        self.download.reset_mock()
        self.fetch(JAN, FEB)
        self.download.assert_called_once_with(FEB, FEB)

    def test_gaps_recovered_in_separate_calls(self):
        self.fetch(JAN, FEB)
        self.download.reset_mock()
        self.assertEqual(self.fetch(JAN - DAY, FEB + DAY), bars(JAN - DAY, FEB + DAY))
        self.assertEqual({c.args for c in self.download.call_args_list},
                         {(JAN - DAY, JAN - DAY), (FEB, FEB + DAY)})

    def test_no_data(self):
        self.download.side_effect = lambda *_: {"code": "no_data", "error": "closed"}
        self.assertEqual(self.fetch()["code"], "no_data")
        with patch.dict(os.environ, OFF):
            self.assertEqual(self.fetch()["code"], "cache_miss")


if __name__ == "__main__":
    unittest.main()
