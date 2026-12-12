from datetime import date, timedelta
from pathlib import Path
import sys
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import fred_market_data as feed


def test_quote_uses_last_two_valid_closes_and_original_observation_date():
    today = date.today()
    older, latest = today - timedelta(days=3), today - timedelta(days=1)
    response = Mock(text=f"observation_date,SP500\n{older},100\n{today - timedelta(days=2)},.\n{latest},105\n")
    with patch.object(feed.requests, "get", return_value=response):
        quote = feed.fetch("quote", "^GSPC")
    assert quote["price"] == 105
    assert quote["change_percent"] == 5
    assert quote["market_date"] == latest.isoformat()


def test_daily_history_preserves_percent_units_and_omits_missing_rows():
    response = Mock(text=f"observation_date,DGS10\n{date.today()},4.92\n")
    with patch.object(feed.requests, "get", return_value=response):
        bars = feed.fetch("historical_period", "^TNX", "5d", "1d")
    assert [bar["close"] for bar in bars] == [4.92]
    assert bars[0]["volume"] is None


def test_unsupported_instruments_and_intervals_do_not_issue_requests():
    with patch.object(feed.requests, "get") as get:
        assert feed.fetch("quote", "CL=F")["code"] == "unsupported"
        assert feed.fetch("historical_period", "^GSPC", "5d", "1h")["code"] == "unsupported"
        get.assert_not_called()
