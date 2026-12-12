"""Offline protocol and stdin contract tests for official TradingView MCP."""
import io
import json
import subprocess
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

import requests

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import tradingview_mcp as tv


def response(payload=None, status=200, *, session=None, sse=False):
    reply = requests.Response()
    reply.status_code = status
    reply.headers["Content-Type"] = "text/event-stream" if sse else "application/json"
    if session:
        reply.headers["Mcp-Session-Id"] = session
    reply.raw = io.BytesIO((payload if sse else json.dumps(payload)).encode())
    return reply


def init():
    return response({"id": 1, "jsonrpc": "2.0", "result": {"protocolVersion": "2025-06-18"}}, session="test-id")


def success(payload):
    return response({"id": 2, "jsonrpc": "2.0", "result": {"structuredContent": payload}})


class TradingViewMcpTest(unittest.TestCase):
    def setUp(self):
        self.auth = SimpleNamespace(login=Mock(), refresh=Mock(), OAuthError=RuntimeError)
        modules = patch.dict(sys.modules, {"tradingview_oauth": self.auth})
        modules.start()
        self.addCleanup(modules.stop)
        posting = patch("requests.Session.post")
        self.post = posting.start()
        self.addCleanup(posting.stop)
        self.creds = {"access_token": "private_token", "expires_at": 4000000000, "refresh_token": "private_refresh"}

    def run_tool(self, action="search_symbols", arguments=None, credentials=None):
        return tv.execute({"action": action, "arguments": {"query": "BTC"} if arguments is None else arguments,
                           "credentials": self.creds if credentials is None else credentials})

    def replies(self, result):
        self.post.side_effect = [init(), response(status=202), result]

    def test_initialize_session_initialized_and_tool(self):
        expected = {"bars": [{"t": 22, "c": 42}], "has_more": True}
        self.replies(success(expected))
        args = {"symbol": "CRYPTO:BTCUSD", "interval": "1h", "count": 5000, "date_to": "2026-01-01"}
        result = self.run_tool("get_ohlcv", args)
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["data"], expected)
        self.assertNotIn("credentials", result)
        first, notification, last = self.post.call_args_list
        self.assertEqual(first.args[0], "https://mcp.tradingview.com/mcp")
        self.assertFalse(first.kwargs["allow_redirects"])
        self.assertEqual(first.kwargs["json"]["method"], "initialize")
        self.assertNotIn("id", notification.kwargs["json"])
        self.assertEqual(notification.kwargs["json"]["method"], "notifications/initialized")
        self.assertEqual(last.kwargs["headers"]["MCP-Protocol-Version"], "2025-06-18")
        self.assertEqual(last.kwargs["headers"]["Mcp-Session-Id"], "test-id")
        self.assertEqual(last.kwargs["headers"]["Authorization"], "Bearer private_token")
        self.assertEqual(last.kwargs["json"]["params"], {"name": "get_ohlcv", "arguments": args})

    def test_indicator_sse_skips_heartbeat_and_notification(self):
        values = {"values": [{"t": 1, "plots": {"plot_0": 20, "plot_1": None}}]}
        event = {"jsonrpc": "2.0", "id": 2, "result": {"content": [{"type": "text", "text": json.dumps(values)}]}}
        self.replies(response(': heartbeat\n\ndata: {"method":"notifications/progress"}\n\n'
                              'event: message\ndata: ' + json.dumps(event) + '\n\n', sse=True))
        args = {"script_id": "PUB;123", "symbol": "CRYPTO:BTCUSD", "timeframe": "4h", "version": "1.0",
                "return_bars": 1000, "calc_bars_count": 1500}
        self.assertEqual(self.run_tool("run_pine_indicator", args)["data"], values)

    def test_search_and_inspect_permissions(self):
        self.replies(success({"scripts": [{"user_have_access": False}]}))
        result = self.run_tool("search_pine_scripts", {"query": "懂币猫", "limit": 50})
        self.assertFalse(result["data"]["scripts"][0]["user_have_access"])
        self.replies(success({"plots": [{"id": "plot_1"}]}))
        self.assertTrue(self.run_tool("get_pine_script_info", {"script_id": "STD;EMA"})["ok"])

    def test_rejects_non_read_only_invalid_actions_and_limits_before_network(self):
        for action, args in [
            ("create_pine_script", {}), ("get_pine_script_source", {"script_id": "STD;EMA"}),
            ("run_pine_indicator", {"code": "script", "symbol": "BTC"}),
            ("get_pine_script_info", {"script_id": "https://malicious.test"}),
            ("get_ohlcv", {"symbol": "CRYPTO:BTCUSD", "count": 5001}),
            ("get_ohlcv", {"symbol": "CRYPTO:BTCUSD", "count": True}),
            ("get_ohlcv", {"symbol": "CRYPTO:BTCUSD", "interval": "3Y"}),
            ("get_ohlcv", {"symbol": "CRYPTO:BTCUSD", "date_to": "broken"}),
            ("search_symbols", {"query": "  "}), ("search_symbols", {"query": "x", "url": "https://x"}),
            ("search_pine_scripts", {"query": "x", "limit": 51}),
            ("run_pine_indicator", {"script_id": "STD;EMA", "symbol": "NASDAQ:NDX", "return_bars": 1001}),
        ]:
            with self.subTest(action=action, args=args):
                self.assertFalse(self.run_tool(action, args)["ok"])
        self.assertFalse(self.run_tool(credentials={})["ok"])
        self.post.assert_not_called()

    def test_login_and_refresh_even_if_tool_fails(self):
        self.auth.login.return_value = self.creds
        self.assertEqual(tv.execute({"action": "login"})["credentials"], self.creds)
        self.auth.refresh.return_value = {**self.creds, "access_token": "rotated"}
        self.replies(success({"success": False, "error": "access_denied: private_token rotated"}))
        result = self.run_tool(credentials={**self.creds, "expires_at": 1})
        self.assertFalse(result["ok"])
        self.assertEqual(result["credentials"]["access_token"], "rotated")
        self.assertIn("access_denied", result["error"])
        self.assertNotIn("rotated", result["error"])
        self.assertNotIn("private_token", result["error"])

    def test_http_errors_do_not_leak_credentials_or_retry_quota(self):
        for code in (302, 403, 429, 503):
            self.post.side_effect = [response({"detail": "private_token"}, code)]
            result = self.run_tool()
            self.assertFalse(result["ok"])
            self.assertIn(str(code), result["error"])
            self.assertNotIn("private_token", json.dumps(result))
        self.post.side_effect = requests.Timeout("private_refresh")
        self.assertNotIn("private_refresh", self.run_tool()["error"])

    def test_never_refresh_missing_expiry_until_unauthorized(self):
        self.replies(success({"result": [{"symbol": "CRYPTO:BTCUSD"}]}))
        result = self.run_tool(credentials={**self.creds, "expires_at": 0})
        self.assertEqual(result["data"], [{"symbol": "CRYPTO:BTCUSD"}])
        self.auth.refresh.assert_not_called()

    def test_stdin_to_oauth_and_wire(self):
        request = {"action": "search_symbols", "credentials": self.creds, "arguments": {"query": "SPX"}}
        stdin = SimpleNamespace(buffer=io.BytesIO(json.dumps(request).encode()))
        stdout = SimpleNamespace(buffer=io.BytesIO())
        self.replies(success({"symbols": [{"symbol": "SP:SPX"}]}))
        with patch.object(sys, "stdin", stdin), patch.object(sys, "stdout", stdout):
            tv.main()
        self.assertEqual(json.loads(stdout.buffer.getvalue()),
                         {"ok": True, "data": {"symbols": [{"symbol": "SP:SPX"}]}})

    def test_unauthorized_refresh_once(self):
        self.auth.refresh.return_value = {**self.creds, "access_token": "newtoken"}
        self.post.side_effect = [response(status=401), init(), response(status=202), success({"symbols": []})]
        result = self.run_tool()
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["credentials"]["access_token"], "newtoken")
        self.auth.refresh.assert_called_once()

    def test_oversized_unterminated_sse_is_rejected_before_buffering(self):
        reply = response("data: " + "x" * 100000, sse=True)
        with patch.object(tv, "MAX_RESPONSE", 1000), self.assertRaises(tv.McpError):
            tv.read_message(reply, 2)
        self.assertLess(reply.raw.tell(), 100000)

    def test_dependency_failure_returns_json(self):
        out = subprocess.run([sys.executable, "-S", str(SCRIPTS / "tradingview_mcp.py")],
                             input=b'{"action":"search_symbols","arguments":{"query":"QQQ"}}',
                             capture_output=True, timeout=10, check=True, env={})
        self.assertEqual(out.stderr, b"")
        self.assertFalse(json.loads(out.stdout)["ok"])

    def test_malformed_and_error_replies(self):
        for payload in ({"id": 2, "jsonrpc": "2.0", "error": {"message": "access_denied"}},
                        {"id": 2, "jsonrpc": "2.0", "result": {"isError": True, "content": []}},
                        {"id": 3, "jsonrpc": "2.0", "result": {}}, None):
            self.replies(response(payload))
            self.assertFalse(self.run_tool()["ok"])

    def test_cli_single_stdin_response(self):
        for raw in (b"bad", b'{"action":"save_pine_script","credentials":{"access_token":"private_token"}}'):
            out = subprocess.run([sys.executable, str(SCRIPTS / "tradingview_mcp.py")],
                                 input=raw, capture_output=True, timeout=10, check=True)
            self.assertEqual(out.stderr, b"")
            self.assertFalse(json.loads(out.stdout)["ok"])
            self.assertNotIn(b"private_token", out.stdout)
