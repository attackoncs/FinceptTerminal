"""TradingView MCP desktop OAuth. Credentials stay in memory until handed back to Qt."""
import base64
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
import secrets
import shutil
import subprocess
import time
from urllib.error import HTTPError
from urllib.parse import parse_qs, urlencode, urlsplit
from urllib.request import HTTPRedirectHandler, Request, build_opener
import webbrowser


# Pin destinations from https://www.tradingview.com/.well-known/oauth-authorization-server.
RESOURCE = "https://mcp.tradingview.com/mcp"
ISSUER = "https://www.tradingview.com"
REGISTER = ISSUER + "/mcp/oauth/register"
AUTHORIZE = ISSUER + "/mcp/oauth/authorize"
TOKEN = ISSUER + "/mcp/oauth/token"
SCOPE = "mcp:read mcp:tools"
LOGIN_TIMEOUT = 180


class OAuthError(RuntimeError):
    """Safe to show in the terminal UI."""


class _NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


def _post(endpoint, payload):
    registration = endpoint == REGISTER
    data = json.dumps(payload).encode() if registration else urlencode(payload).encode()
    content_type = "application/json" if registration else "application/x-www-form-urlencoded"
    request = Request(endpoint, data=data, headers={"Content-Type": content_type, "Accept": "application/json"})
    try:
        with build_opener(_NoRedirect()).open(request, timeout=15) as response:
            body = json.loads(response.read(65536))
    except HTTPError as exc:
        exc.close()
        action = "registration" if registration else "token exchange"
        raise OAuthError(f"TradingView OAuth {action} failed (HTTP {exc.code}). Please reconnect.") from None
    except (OSError, ValueError):
        raise OAuthError("Unable to reach TradingView OAuth or read its response. Check your connection.") from None
    if not isinstance(body, dict):
        raise OAuthError("Invalid TradingView OAuth response.")
    return body


def _required(data, key):
    value = data.get(key) if isinstance(data, dict) else None
    if not isinstance(value, str) or not value.isascii() or not value.isprintable() or not value.strip():
        raise OAuthError(f"Missing or invalid TradingView {key}. Please reconnect.")
    return value


def _exchange(client_id, grant, old_refresh=None):
    result = _post(TOKEN, {**grant, "client_id": client_id, "resource": RESOURCE})
    access = _required(result, "access_token")
    if str(result.get("token_type", "Bearer")).lower() != "bearer":
        raise OAuthError("Unexpected TradingView token type.")
    ttl = result.get("expires_in")
    if ttl is not None and (type(ttl) is not int or ttl <= 0):
        raise OAuthError("Invalid TradingView token expiry.")
    expires_at = int(time.time()) + ttl if ttl else 0
    credentials = {"client_id": client_id, "access_token": access, "expires_at": expires_at}
    token = _required(result, "refresh_token") if "refresh_token" in result else old_refresh
    return {**credentials, "refresh_token": token} if token else credentials


def refresh(credentials):
    token = _required(credentials, "refresh_token")
    grant = {"grant_type": "refresh_token", "refresh_token": token}
    return _exchange(_required(credentials, "client_id"), grant, token)


def _callback(path, state):
    """Ignore unrelated requests. Empty string means denial with valid state."""
    try:
        parsed = urlsplit(path)
        query = parse_qs(parsed.query, keep_blank_values=True, max_num_fields=12)
    except ValueError:
        return None
    if parsed.path != "/callback" or parsed.netloc or parsed.scheme or parsed.fragment:
        return None
    nonce = query.get("state", [])
    if len(nonce) != 1 or not secrets.compare_digest(nonce[0].encode(), state.encode()):
        return None
    if query.get("iss", [ISSUER]) != [ISSUER]:
        return None
    if "error" in query:
        return ""
    code = query.get("code", [])
    return code[0] if len(code) == 1 and code[0].isprintable() and code[0].strip() else None


class _Loopback(HTTPServer):
    allow_reuse_address = False

    def get_request(self):
        client, addr = super().get_request()
        client.settimeout(3)
        return client, addr


def _handler(state):
    class CallbackHandler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            # The default handler prints authorization codes and state to stderr.
            pass

        def do_GET(self):
            expected = f"127.0.0.1:{self.server.server_port}"
            code = _callback(self.path, state) if self.headers.get("Host") == expected else None
            if code is not None:
                self.server.code = code
            self.send_response(200 if code else 400)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Referrer-Policy", "no-referrer")
            self.end_headers()
            self.wfile.write(b"Return to Fincept Terminal to check connection." if code
                             else b"Authorization rejected or invalid.")

    return CallbackHandler


def _open_browser(url):
    # WSL often has xdg-open but no Linux browser. Pass the URL as data via stdin.
    powershell = shutil.which("powershell.exe") if os.environ.get("WSL_DISTRO_NAME") else None
    if powershell:
        try:
            result = subprocess.run(
                [powershell, "-NoProfile", "-NonInteractive", "-Command", "Start-Process ([Console]::ReadLine())"],
                input=(url + "\n").encode(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=8)
            if result.returncode == 0:
                return True
        except (OSError, subprocess.TimeoutExpired):
            pass
    return webbrowser.open(url, new=2)


def _authorize(server, redirect, state, challenge):
    registration = _post(REGISTER, {
        "client_name": "Fincept Terminal", "redirect_uris": [redirect], "token_endpoint_auth_method": "none",
        "grant_types": ["authorization_code", "refresh_token"], "response_types": ["code"], "scope": SCOPE,
    })
    client_id = _required(registration, "client_id")
    params = {"response_type": "code", "client_id": client_id, "redirect_uri": redirect,
              "scope": SCOPE, "resource": RESOURCE, "state": state,
              "code_challenge_method": "S256", "code_challenge": challenge}
    if not _open_browser(AUTHORIZE + "?" + urlencode(params)):
        raise OAuthError("Unable to open your browser for TradingView login.")
    end = time.monotonic() + LOGIN_TIMEOUT
    server.code = None
    while server.code is None:
        server.timeout = end - time.monotonic()
        if server.timeout <= 0:
            raise OAuthError("TradingView login timed out. Please reconnect.")
        server.handle_request()
    if not server.code:
        raise OAuthError("TradingView authorization was declined. Please reconnect.")
    return client_id, server.code


def login():
    state = secrets.token_urlsafe(32)
    verifier = secrets.token_urlsafe(48)
    challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).decode().rstrip("=")
    try:
        with _Loopback(("127.0.0.1", 0), _handler(state)) as server:
            redirect = f"http://127.0.0.1:{server.server_port}/callback"
            client_id, code = _authorize(server, redirect, state, challenge)
    except (OSError, webbrowser.Error):
        raise OAuthError("Cannot open the browser or local TradingView login callback.") from None
    return _exchange(client_id, {"grant_type": "authorization_code", "code": code,
                                 "code_verifier": verifier, "redirect_uri": redirect})
