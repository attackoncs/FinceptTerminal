"""One user-initiated read-only TradingView query per process.

Accept a single JSON request via stdin. Only the caller stores OAuth credentials.
Protocol and tool reference: https://www.tradingview.com/mcp/docs/
"""
from datetime import datetime
import json
import math
import re
import sys
import time

try:
    import requests
except ImportError:
    if __name__ != "__main__":
        raise
    print(json.dumps({"ok": False, "error": "TradingView requires the Python requests package."}))
    sys.exit(0)

ENDPOINT = "https://mcp.tradingview.com/mcp"
PROTOCOLS = ("2025-11-25", "2025-06-18", "2025-03-26")
MAX_RESPONSE = 2 * 1024 * 1024
PERIODS = {"1m", "5m", "15m", "30m", "1h", "4h", "1D", "1W"}
# Whitelist individual tools and parameters. No custom Pine source or account edits.
FIELDS = {
    "search_symbols": ({"query"}, {"type_filter"}),
    "search_pine_scripts": ({"query"}, {"limit", "kind", "scope"}),
    "get_pine_script_info": ({"script_id"}, {"version"}),
    "get_ohlcv": ({"symbol"}, {"interval", "count", "date_to", "date_from", "format"}),
    "run_pine_indicator": ({"script_id", "symbol"},
                           {"version", "timeframe", "calc_bars_count", "return_bars", "format"}),
}
OPTIONS = {
    "timeframe": PERIODS | {"1M"},
    "interval": PERIODS | {"M", "1mo", "month"},
    "format": {"rows", "columns"},
    "type_filter": {"stock", "etf", "bond", "forex", "index", "futures", "crypto"},
    "kind": {"all", "indicator", "strategy"},
    "scope": {"all", "mine", "standard", "public"},
}


class McpError(Exception):
    pass


class Unauthorized(McpError):
    pass


def validate(action, args):
    if not isinstance(action, str) or action not in FIELDS or not isinstance(args, dict):
        raise McpError("Unsupported TradingView query.")
    required, optional = FIELDS[action]
    if not required <= args.keys() <= required | optional:
        raise McpError("Missing or unsupported TradingView parameters.")
    limits = {"count": 8000 if args.get("format") == "columns" else 5000,
              "return_bars": 1000, "calc_bars_count": 100000, "limit": 50}
    for key, value in args.items():
        if key in limits:
            if type(value) is not int or not 1 <= value <= limits[key]:
                raise McpError(f"Invalid {key} (1–{limits[key]}).")
            continue
        if not isinstance(value, str) or not value.strip() or not value.isprintable() or len(value) > 512:
            raise McpError(f"Invalid {key}.")
        if key in OPTIONS and value not in OPTIONS[key]:
            raise McpError(f"Unsupported {key}.")
        if key == "script_id" and not re.fullmatch(r"(STD|PUB|USER);.+", value):
            raise McpError("Use a script ID from TradingView search.")
        if key in ("date_from", "date_to"):
            datetime.fromisoformat(value.replace("Z", "+00:00"))


def bounded_chunks(reply):
    size = 0
    for chunk in reply.iter_content(8192):
        size += len(chunk)
        if size > MAX_RESPONSE:
            raise McpError("TradingView response too large. Request fewer bars.")
        yield chunk


def event_lines(reply):
    # Bound the decompressed byte count before buffering even a single SSE line.
    pending = bytearray()
    for chunk in bounded_chunks(reply):
        pieces = chunk.split(b"\n")
        pending.extend(pieces[0])
        if len(pieces) > 1:
            yield bytes(pending).rstrip(b"\r")
            for line in pieces[1:-1]:
                yield line.rstrip(b"\r")
            pending = bytearray(pieces[-1])
    if pending:
        yield bytes(pending).rstrip(b"\r")


def read_message(reply, expected_id):
    if not reply.headers.get("Content-Type", "").lower().startswith("text/event-stream"):
        return json.loads(b"".join(bounded_chunks(reply)))
    chunks = []
    for line in event_lines(reply):
        if line.startswith(b"data:"):
            chunks.append(line[5:].lstrip())
        elif not line and chunks:
            event = json.loads(b"\n".join(chunks))
            if isinstance(event, dict) and event.get("id") == expected_id:
                return event
            chunks.clear()
    return json.loads(b"\n".join(chunks))


def rpc(session, headers, method, params=None, request_id=None):
    body = {"jsonrpc": "2.0", "method": method}
    if request_id is not None:
        body.update(id=request_id, params=params)
    with session.post(ENDPOINT, headers=headers, json=body, allow_redirects=False,
                      timeout=(8, 45), stream=True) as reply:
        status = reply.status_code
        if status == 401:
            raise Unauthorized("TradingView HTTP 401. Sign in again.")
        if status == 429:
            raise McpError("TradingView HTTP 429. Rate limit or daily quota reached.")
        if status == 403:
            raise McpError("TradingView HTTP 403. Check your plan and permissions.")
        if not 200 <= status < 300:
            raise McpError(f"TradingView HTTP {status}.")
        if request_id is None:
            return None, None
        message = read_message(reply, request_id)
        if not isinstance(message, dict) or message.get("id") != request_id:
            raise McpError("Unexpected TradingView response.")
        if "error" in message:
            raise McpError(str(message["error"]))
        if not isinstance(message.get("result"), dict):
            raise McpError("Missing MCP result.")
        return message["result"], reply.headers.get("Mcp-Session-Id")


def extract(result):
    data = result.get("structuredContent")
    if data is None:
        texts = [block.get("text") for block in result.get("content", [])
                 if isinstance(block, dict) and block.get("type") == "text"]
        if not texts:
            raise McpError("Empty TradingView result.")
        if result.get("isError"):
            raise McpError(str(texts[0]))
        items = [json.loads(text) for text in texts]
        data = items[0] if len(items) == 1 else items
    if isinstance(data, dict) and data.keys() == {"result"} and isinstance(data["result"], (list, dict)):
        data = data["result"]
    if result.get("isError") or isinstance(data, dict) and (data.get("success") is False or data.get("error")):
        reason = data.get("error") if isinstance(data, dict) else None
        raise McpError(str(reason or "TradingView query failed."))
    if not isinstance(data, (dict, list)):
        raise McpError("Invalid TradingView result.")
    return data


def query(token, action, args):
    if not isinstance(token, str) or not re.fullmatch(r"[!-~]{1,16384}", token):
        raise McpError("Sign in to TradingView first.")
    headers = {"Authorization": "Bearer " + token, "Accept": "application/json, text/event-stream"}
    hello = {"protocolVersion": PROTOCOLS[0], "capabilities": {},
             "clientInfo": {"name": "FinceptTerminal", "version": "1.0"}}
    with requests.Session() as session:
        # Keep OS proxy settings but don't replace the OAuth token with .netrc credentials.
        session.auth = lambda request: request
        info, session_id = rpc(session, headers, "initialize", hello, 1)
        protocol = info.get("protocolVersion")
        if protocol not in PROTOCOLS:
            raise McpError("Unsupported TradingView MCP version.")
        negotiated = {**headers, "MCP-Protocol-Version": protocol}
        if session_id:
            negotiated["Mcp-Session-Id"] = session_id
        rpc(session, negotiated, "notifications/initialized")
        result, _ = rpc(session, negotiated, "tools/call", {"name": action, "arguments": args}, 2)
        return extract(result)


def execute(request):
    from tradingview_oauth import login, refresh, OAuthError

    updated = {}
    original = {}
    try:
        if not isinstance(request, dict):
            raise McpError("Expected a TradingView request.")
        action, args = request.get("action"), request.get("arguments", {})
        if action == "login" and args == {}:
            return {"ok": True, "credentials": login(), "data": {}}
        validate(action, args)
        credentials = request.get("credentials")
        if not isinstance(credentials, dict) or not credentials.get("access_token"):
            raise McpError("Sign in to TradingView first.")
        original = credentials
        expiry = credentials.get("expires_at", 0)
        if type(expiry) not in (int, float) or not math.isfinite(expiry):
            raise McpError("Invalid session. Sign in again.")
        if expiry and expiry <= time.time() + 30 and credentials.get("refresh_token"):
            updated = {"credentials": refresh(credentials)}
            credentials = updated["credentials"]
        try:
            data = query(credentials["access_token"], action, args)
        except Unauthorized:
            if updated or not credentials.get("refresh_token"):
                raise
            updated = {"credentials": refresh(credentials)}
            data = query(updated["credentials"]["access_token"], action, args)
        return {"ok": True, **updated, "data": data}
    except (McpError, OAuthError) as exc:
        error = str(exc)
        for source in (original, updated.get("credentials", {})):
            for key in ("access_token", "refresh_token"):
                secret = source.get(key)
                if isinstance(secret, str) and secret:
                    error = error.replace(secret, "[redacted]")
    except requests.RequestException:
        error = "TradingView connection failed. Check your network or proxy."
    except (ValueError, TypeError, OverflowError, RecursionError):
        error = "Invalid TradingView parameters or response."
    # Rotated refresh tokens must reach secure storage even after a failed tool call.
    return {"ok": False, **updated, "error": error[:500]}


def main():
    try:
        raw = sys.stdin.buffer.read(65537)
        if len(raw) > 65536:
            raise ValueError()
        reply = execute(json.loads(raw))
        output = json.dumps(reply, allow_nan=False)
    except (ValueError, RecursionError):
        output = json.dumps({"ok": False, "error": "Invalid TradingView input or response."})
    except Exception:
        # Avoid leaking token-bearing transport exceptions to logs.
        output = json.dumps({"ok": False, "error": "TradingView integration failed. Check Python dependencies."})
    sys.stdout.buffer.write(output.encode("ascii") + b"\n")


if __name__ == "__main__":
    main()
