"""Offline OAuth contract and loopback tests, without an account or remote registration."""
import base64
from contextlib import closing
import hashlib
import http.client
import json
from pathlib import Path
import sys
import threading
import unittest
from unittest.mock import patch, MagicMock
from urllib.parse import parse_qs, urlsplit, urlencode
from urllib.error import HTTPError

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import tradingview_oauth as tv


class OAuthTests(unittest.TestCase):
    def test_loopback_pkce_registration_token_exchange(self):
        status = []
        browser = {}
        threads = []

        def callback(uri, state):
            target = urlsplit(uri)
            for path in ("/favicon.ico", "/callback?state=wrong&code=fake",
                         "/callback?" + urlencode({"state": state, "code": "real"})):
                with closing(http.client.HTTPConnection(target.hostname, target.port, timeout=2)) as conn:
                    conn.request("GET", path)
                    status.append(conn.getresponse().status)

        def launch(url):
            self.assertTrue(url.startswith("https://www.tradingview.com/mcp/oauth/authorize?"))
            browser.update(parse_qs(urlsplit(url).query))
            thread = threading.Thread(target=callback, args=(browser["redirect_uri"][0], browser["state"][0]))
            threads.append(thread)
            thread.start()
            return True

        responses = [{"client_id": "test-client"}, {"access_token": "test-token", "expires_in": 600,
                                                    "refresh_token": "refresh-1", "token_type": "Bearer"}]
        with patch.object(tv, "_post", side_effect=responses) as post, patch.object(tv, "_open_browser", launch):
            credentials = tv.login()
        threads[0].join(3)
        self.assertEqual(status, [400, 400, 200])
        registration = post.call_args_list[0].args[1]
        self.assertEqual(registration["redirect_uris"], browser["redirect_uri"])
        self.assertEqual(registration["token_endpoint_auth_method"], "none")
        self.assertTrue(browser["redirect_uri"][0].startswith("http://127.0.0.1:"))
        self.assertEqual(browser["code_challenge_method"], ["S256"])
        self.assertNotIn("code_verifier", browser)
        token_request = post.call_args_list[1].args[1]
        self.assertEqual(token_request["code"], "real")
        verifier = token_request["code_verifier"]
        challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).decode().rstrip("=")
        self.assertEqual(browser["code_challenge"], [challenge])
        self.assertEqual(browser["resource"], [tv.RESOURCE])
        self.assertEqual(token_request["resource"], tv.RESOURCE)
        self.assertEqual(credentials["client_id"], "test-client")
        self.assertEqual(credentials["access_token"], "test-token")
        self.assertEqual(credentials["refresh_token"], "refresh-1")

    def test_refresh_rotation_and_expiration(self):
        old = {"client_id": "client", "refresh_token": "refresh-1"}
        for updated in (None, "refresh-2"):
            payload = {"access_token": "new", "expires_in": 300}
            if updated:
                payload["refresh_token"] = updated
            with patch.object(tv, "_post", return_value=payload) as post, patch.object(tv.time, "time", return_value=5):
                new = tv.refresh(old)
            self.assertEqual(post.call_args.args[1]["grant_type"], "refresh_token")
            self.assertEqual(new["expires_at"], 305)
            self.assertEqual(new["refresh_token"], updated or "refresh-1")
            self.assertEqual(old["refresh_token"], "refresh-1")

    def test_invalid_credentials_fail_closed(self):
        for invalid in (None, {}, {"client_id": 3, "refresh_token": "x"}, {"client_id": "id"}):
            with self.assertRaises(tv.OAuthError):
                tv.refresh(invalid)
        for reply in ([], {}, {"access_token": "sensitive\r\nvalue"}, {"access_token": "secret", "expires_in": -3}):
            with patch.object(tv, "_post", return_value=reply), self.assertRaises(tv.OAuthError):
                tv.refresh({"client_id": "client", "refresh_token": "refresh-1"})

    def test_bad_callbacks_rejected(self):
        for path in ("/callback?state=foo&code=a&code=b", "/callback?state=foo&code=",
                     "/callback?code=test&state=foo&state=aa", "/callback?state=foo&code=a&iss=bad",
                     "/callback?state=%FF&code=ok", "/wrong?state=foo&code=a"):
            self.assertIsNone(tv._callback(path, "foo"))
        self.assertEqual(tv._callback("/callback?state=foo&error=access_denied", "foo"), "")

    def test_post_form_and_json_and_redacted_errors(self):
        fake = MagicMock()
        with patch.object(tv, "build_opener", return_value=fake):
            fake.open.return_value.__enter__.return_value.read.return_value = b'{"ok":true}'
            self.assertTrue(tv._post(tv.TOKEN, {"code": "abc"})["ok"])
            self.assertEqual(fake.open.call_args.args[0].data, b"code=abc")
            self.assertTrue(tv._post(tv.REGISTER, {"redirect_uris": ["a"]})["ok"])
            self.assertEqual(json.loads(fake.open.call_args.args[0].data), {"redirect_uris": ["a"]})
            fake.open.side_effect = HTTPError(tv.TOKEN, 400, "sensitive-code", {}, None)
            with self.assertRaises(tv.OAuthError) as error:
                tv._post(tv.TOKEN, {})
            self.assertNotIn("sensitive", str(error.exception))

    def test_browser_failure(self):
        with patch.object(tv, "_post", return_value={"client_id": "test"}), \
                patch.object(tv, "_open_browser", return_value=False), self.assertRaises(tv.OAuthError):
            tv.login()

    def test_wsl_browser_url_is_passed_as_data(self):
        with patch.dict(tv.os.environ, {"WSL_DISTRO_NAME": "test"}), \
                patch.object(tv.shutil, "which", return_value="powershell.exe"), \
                patch.object(tv.subprocess, "run") as run, patch.object(tv.webbrowser, "open") as browser:
            run.return_value.returncode = 0
            self.assertTrue(tv._open_browser("https://example.invalid/authorize?state=test"))
            self.assertNotIn("state", str(run.call_args.args))
            self.assertIn(b"state=test", run.call_args.kwargs["input"])
            browser.assert_not_called()
            run.side_effect = OSError
            tv._open_browser("url")
            browser.assert_called_once_with("url", new=2)

    def test_timeout(self):
        with patch.object(tv, "_post", return_value={"client_id": "test"}), \
                patch.object(tv, "_open_browser", return_value=True), \
                patch.object(tv, "LOGIN_TIMEOUT", 0), self.assertRaises(tv.OAuthError):
            tv.login()
