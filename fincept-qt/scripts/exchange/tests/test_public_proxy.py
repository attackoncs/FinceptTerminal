import exchange_daemon as daemon
import ws_stream


def test_public_client_honors_proxy_environment(monkeypatch):
    monkeypatch.setattr(daemon, "_exchange_pool", {})
    monkeypatch.setattr(daemon, "load_cached_market_data", lambda _: (None, None))
    monkeypatch.setattr(daemon, "_ensure_markets", lambda *_: None)
    monkeypatch.setenv("HTTPS_PROXY", "http://localhost:9999")

    public = daemon._get_exchange("binance")

    assert public.session.trust_env is True


def test_configured_proxy_is_only_used_for_public_requests(monkeypatch):
    monkeypatch.setattr(daemon, "_exchange_pool", {})
    monkeypatch.setattr(daemon, "_credentials", {"binance": {}})
    monkeypatch.setattr(daemon, "load_cached_market_data", lambda _: (None, None))
    monkeypatch.setattr(daemon, "_ensure_markets", lambda *_: None)
    monkeypatch.setenv("FINCEPT_CRYPTO_PUBLIC_PROXY", "http://localhost:9999")

    assert daemon._get_exchange("binance").https_proxy == "http://localhost:9999"
    assert daemon._get_exchange("binance", need_auth=True).https_proxy is None


def test_stream_only_reports_connected_after_receiving_market_data(monkeypatch):
    lines = []
    monkeypatch.setattr(ws_stream, "_stdout_write", lines.append)
    monkeypatch.setattr(ws_stream, "_stdout_flush", lambda: None)
    status = {"type": "status", "connected": True}
    monkeypatch.setattr(ws_stream, "_waiting_for_feed", status)

    ws_stream.emit({"type": "orderbook", "bids": [], "asks": []})
    assert len(lines) == 1

    ws_stream.emit({"type": "ticker", "last": 100})
    ws_stream.emit({"type": "ticker", "last": 101})
    assert [ws_stream.json.loads(line).get("type") for line in lines] == [
        "orderbook", "ticker", "status", "ticker",
    ]
