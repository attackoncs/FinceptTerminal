"""Shared sliding window for broker history workers, separately metered per provider."""
import os
import sqlite3
import time
from contextlib import closing
from pathlib import Path


def _reserve_request(directory, now):
    # Chart, CSV and backtest workers run in separate processes.
    directory.mkdir(parents=True, exist_ok=True, mode=0o700)
    with closing(sqlite3.connect(directory / "requests.sqlite")) as db, db:
        db.execute("CREATE TABLE IF NOT EXISTS requests (stamp REAL NOT NULL)")
        db.execute("DELETE FROM requests WHERE stamp <= ? OR stamp > ?", (now - 30.1, now + 1))
        count, oldest = db.execute("SELECT COUNT(*), MIN(stamp) FROM requests").fetchone()
        if count >= 60:
            return max(0.01, oldest + 30.1 - now)
        db.execute("INSERT INTO requests VALUES (?)", (now,))
        return 0


def pace_history(provider, requests):
    root = os.getenv("FINCEPT_DATA_DIR")
    if root:
        try:
            directory = Path(root) / "cache" / provider
            while delay := _reserve_request(directory, time.time()):
                time.sleep(delay)
            return
        except (OSError, sqlite3.Error):
            pass  # Read-only storage: still enforce the local process budget.

    now = time.monotonic()
    while requests and now - requests[0] >= 30:
        requests.popleft()
    if len(requests) >= 60:
        time.sleep(max(0, 30.1 - (now - requests.popleft())))
    requests.append(time.monotonic())
