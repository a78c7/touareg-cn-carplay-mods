#!/usr/bin/env python3
"""Offline protocol-2 manifest and generated Shortcuts tests. No signing, network or car."""
import hashlib
import http.server
import importlib.util
import io
import json
from pathlib import Path
import plistlib
import subprocess
import tempfile
import threading
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
import urllib.request

ROOT = Path(__file__).resolve().parents[2]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


channels = load("update_ota_channels", ".github/scripts/update_ota_channels.py")
shortcut = load("build_ota_shortcut", "tools/shortcuts/build_ota_shortcut.py")


def release(tag, plus=True):
    def asset(prefix):
        name = f"touareg-ota-{prefix}{tag}.tar"
        return dict(name=name, state="uploaded", size=2048, digest="sha256:" + "a"*64,
                    browser_download_url=f"https://github.com/{channels.DEFAULT_REPO}/releases/download/{tag}/{name}")
    return dict(tag_name=tag, prerelease="-" in tag, draft=False,
                body="- **新版仪表** [说明](https://example.com)\n<details>internal</details>",
                assets=[asset("")] + ([asset("plus-")] if plus else []))


class Channels(unittest.TestCase):
    def test_release_cors_all_hops(self):
        origin = "https://release-assets.githubusercontent.com/file"
        allow = {"Access-Control-Allow-Origin": "*"}
        for first, final, allowed in [(allow, allow, True), ({}, allow, False),
                                      (allow, {}, False), (allow, {"Access-Control-Allow-Origin": "null"}, False)]:
            checker = channels.ReleaseRedirects()
            checker.observe(origin, first)
            checker.observe(origin, final)
            self.assertEqual(checker.cors, allowed)
        for invalid in ["https://github.com.evil.invalid/", "http://github.com/", "https://user@github.com/"]:
            with self.assertRaises(ValueError):
                channels.ReleaseRedirects().observe(invalid, allow)

        def verified(meta):
            meta["github_release_cors"] = True
            return b"verified"
        data = channels.compute_channels([release("v25.3")])
        with tempfile.TemporaryDirectory() as d, patch.object(channels, "fetch_blob", side_effect=verified) as get, \
                patch.object(channels, "verify_package"):
            channels.prepare(data, Path(d))
            self.assertEqual(get.call_count, 2)
            for channel in ("stable", "beta"):
                self.assertTrue(data[channel]["github_release_cors"])
                self.assertTrue(data[channel]["plus"]["github_release_cors"])

    def test_version_and_channels(self):
        tags = ["v25.3", "v25.4-alpha", "v25.4-beta2", "v25.4-beta.10", "v25.4-rc1", "v25.4"]
        self.assertEqual(sorted(reversed(tags), key=channels.parse_semver_key), tags)
        d = channels.compute_channels([release(tags[0], False), release(tags[3]),
                                       dict(release(tags[-1]), draft=True)])
        self.assertEqual(d["stable"]["version"], "v25.3")
        self.assertFalse(d["stable"]["plus_available"])
        self.assertEqual(d["beta"]["version"], "v25.4-beta.10")
        self.assertTrue(d["beta"]["has_newer"])
        self.assertEqual(d["beta"]["summary"], "• 新版仪表 说明")
        plus = d["beta"]["plus"]
        self.assertEqual(plus["files"], channels.BASE + channels.VOICE)
        for source in shortcut.SOURCES.values():
            self.assertIn(source + plus["asset_name"], plus.values())
        d = channels.compute_channels([release(tags[-1]), release(tags[3])])
        self.assertFalse(d["beta"]["has_newer"])
        self.assertEqual(d["beta"]["version"], "v25.4")
        d["stable"]["summary"] = "<script>unsafe</script>"
        self.assertNotIn("<script>", channels.render_mobile_html(d))

    def test_incomplete_and_mixed(self):
        for bad in ([], [release("v26.0-beta1")], [dict(release("v26.0-beta1"), prerelease=False)]):
            with self.assertRaises(ValueError):
                channels.compute_channels(bad)
        for changes in [dict(name="touareg-ota-v25.0.tar"), dict(size=0),
                        dict(state="starter"), dict(browser_download_url="https://example.com/"),
                        dict(digest="sha256:bad")]:
            newest = release("v26.0")
            newest["assets"][0].update(changes)
            with self.assertRaises(ValueError):
                channels.compute_channels([release("v25.3"), newest])
        data = channels.compute_channels([release("v25.3")])
        with tempfile.TemporaryDirectory() as d, patch.object(channels, "fetch_blob", return_value=b"wrong"):
            with self.assertRaises(ValueError):
                channels.prepare(data, Path(d))
            self.assertFalse((Path(d) / "ota_channels.json").exists())

    def test_pagination(self):
        def page(*rows):
            return io.BytesIO(json.dumps(list(rows)).encode())
        with patch.object(channels.urllib.request, "urlopen", side_effect=[
                page(release("v26.0-beta1")), page(release("v25.3")), page()]) as fake:
            rows = channels.fetch_github_releases(channels.DEFAULT_REPO, limit=1)
            self.assertEqual(channels.compute_channels(rows)["stable"]["version"], "v25.3")
            self.assertEqual([c.args[0].full_url.split("?")[-1] for c in fake.call_args_list],
                             [f"per_page=1&page={n}" for n in range(1, 4)])
        with patch.object(channels.urllib.request, "urlopen", side_effect=[page(release("v25.3")), OSError()]):
            with self.assertRaises(OSError):
                channels.fetch_github_releases(channels.DEFAULT_REPO, limit=1)

    def test_two_commit_stage_and_v254_compat(self):
        base_blob = b"base-tar-payload"
        plus_blob = b"plus-tar-payload-voice"
        beta_base = b"beta-base-tar"
        blobs = {
            "touareg-ota-v25.4.1.tar": base_blob,
            "touareg-ota-plus-v25.4.1.tar": plus_blob,
            "touareg-ota-v25.5-beta1.tar": beta_base,
        }

        def make_rel(tag, plus=True):
            rel = release(tag, plus=plus)
            for asset in rel["assets"]:
                raw = blobs[asset["name"]]
                asset["size"] = len(raw)
                asset["digest"] = "sha256:" + hashlib.sha256(raw).hexdigest()
            return rel

        data = channels.compute_channels([make_rel("v25.4.1", True), make_rel("v25.5-beta1", False)])
        with tempfile.TemporaryDirectory() as d:
            stage = Path(d)
            with patch.object(channels, "fetch_blob", side_effect=lambda m: blobs[m["asset_name"]]), \
                    patch.object(channels, "verify_package"):
                channels.prepare(data, stage)
            assets_commit, manifest_bytes = channels.stage_ota_branch(data, stage)

            def git_out(*args):
                return subprocess.run(
                    ["git", *args], cwd=stage, check=True, capture_output=True, text=True
                ).stdout.strip()

            self.assertEqual(git_out("rev-list", "--count", "HEAD"), "2")
            self.assertRegex(assets_commit, r"^[0-9a-f]{40}$")
            self.assertEqual(assets_commit, git_out("rev-parse", "HEAD~1"))
            self.assertEqual(sorted(git_out("ls-tree", "-r", "--name-only", "HEAD~1").splitlines()),
                             sorted(blobs))
            self.assertEqual(sorted(git_out("ls-tree", "-r", "--name-only", "HEAD").splitlines()),
                             sorted([*blobs, "index.html", "ota_channels.json"]))

            committed = json.loads(git_out("show", "HEAD:ota_channels.json"))
            self.assertEqual(manifest_bytes, (stage / "ota_channels.json").read_bytes())
            self.assertEqual(committed["schema"], 2)
            self.assertEqual(committed["assets_commit"], assets_commit)
            # v25.4 web_ui.html strictly asserts these 4 legacy URL keys stay unchanged.
            for ch_name in ("stable", "beta"):
                ch = committed[ch_name]
                tag = ch["version"]
                for pkg in (ch, ch["plus"]):
                    if not pkg:
                        continue
                    name = pkg["asset_name"]
                    self.assertEqual(pkg["github_url"], f"https://github.com/{channels.DEFAULT_REPO}/releases/download/{tag}/{name}")
                    self.assertEqual(pkg["cnb_url"], f"https://cnb.cool/{channels.DEFAULT_REPO}/-/releases/download/{tag}/{name}")
                    self.assertEqual(pkg["github_raw_url"], f"https://raw.githubusercontent.com/{channels.DEFAULT_REPO}/ota-channels/{name}")
                    self.assertEqual(pkg["cnb_raw_url"], f"https://cnb.cool/{channels.DEFAULT_REPO}/-/git/raw/ota-channels/{name}")

            mobile_html = git_out("show", "HEAD:index.html")
            self.assertIn("jsDelivr", mobile_html)
            self.assertIn("CNB 手动下载", mobile_html)

    def test_browser_cors_policy_and_no_redirects(self):
        # Valid responses: ACAO=* with CORP=cross-origin or absent CORP (e.g. api.github.com).
        channels.check_browser_cors("https://example.test/ok", 200, {
            "Access-Control-Allow-Origin": "*",
            "Cross-Origin-Resource-Policy": "cross-origin",
        })
        channels.check_browser_cors("https://example.test/api", 200, {
            "Access-Control-Allow-Origin": "*",
        })

        for status, hdrs in [
            (200, {"Access-Control-Allow-Origin": "https://docs.cnb.cool", "Cross-Origin-Resource-Policy": "same-origin"}),
            (200, {"Access-Control-Allow-Origin": "*", "Cross-Origin-Resource-Policy": "same-origin"}),
            (200, {"Access-Control-Allow-Origin": "*", "Cross-Origin-Resource-Policy": "same-site"}),
            (200, {"Access-Control-Allow-Origin": "null"}),
            (200, {}),
            (302, {"Access-Control-Allow-Origin": "*", "Location": "https://example.test/other"}),
            (403, {"Access-Control-Allow-Origin": "*"}),
        ]:
            with self.assertRaises(ValueError):
                channels.check_browser_cors("https://example.test/bad", status, hdrs)

        seen_origins = []

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                seen_origins.append((self.path, self.headers.get("Origin")))
                if self.path == "/redir":
                    self.send_response(302)
                    self.send_header("Location", "/ok")
                    self.send_header("Access-Control-Allow-Origin", "*")
                    self.end_headers()
                    return
                body = b"ok-body"
                self.send_response(200)
                self.send_header("Access-Control-Allow-Origin", "*")
                self.send_header("Cross-Origin-Resource-Policy", "cross-origin")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, fmt, *args):
                return

        server = http.server.HTTPServer(("127.0.0.1", 0), Handler)
        port = server.server_address[1]
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), channels.NoRedirects())
            body = channels._fetch_browser_url(f"http://127.0.0.1:{port}/ok", max_bytes=32, opener=opener)
            self.assertEqual(body, b"ok-body")
            with self.assertRaisesRegex(ValueError, r"unexpected redirect \(302\)"):
                channels._fetch_browser_url(f"http://127.0.0.1:{port}/redir", max_bytes=32, opener=opener)
        finally:
            server.shutdown()
            server.server_close()
        self.assertEqual(seen_origins, [("/ok", channels.BROWSER_ORIGIN), ("/redir", channels.BROWSER_ORIGIN)])

    def test_purge_jsdelivr_validation_and_retry(self):
        class FakeResp(io.BytesIO):
            def __init__(self, body, status=200):
                super().__init__(body)
                self.status = status
                self.headers = {"Content-Type": "application/json"}

            def getcode(self):
                return self.status

        calls = []
        sleeps = []

        class FakeOpener:
            def __init__(self, responses):
                self._responses = list(responses)

            def open(self, req, timeout=30):
                calls.append(req.full_url)
                item = self._responses.pop(0)
                if isinstance(item, Exception):
                    raise item
                return item

        def purge_json(path, status="finished", cf=True, fy=True, throttled=False):
            return FakeResp(json.dumps({
                "status": status,
                "paths": {path: {"throttled": throttled, "providers": {"CF": cf, "FY": fy}}},
            }).encode("utf-8"))

        p0, p1, p2 = channels.PURGE_PATHS
        opener = FakeOpener([
            purge_json(p0, status="pending", cf=False, fy=False),
            purge_json(p0, status="finished", cf=True, fy=True),
            purge_json(p1, status="finished", cf=True, fy=True),
            purge_json(p2, status="finished", cf=True, fy=True),
        ])
        channels.purge_jsdelivr(retries=2, retry_delay=1.5, sleep=sleeps.append, opener=opener)
        self.assertEqual(len(calls), 4)
        self.assertEqual(sleeps, [1.5])

        for bad in [
            purge_json(p0, status="finished", cf=True, fy=False),
            purge_json(p0, status="finished", cf=False, fy=True),
            purge_json(p0, status="pending", cf=True, fy=True),
            FakeResp(b"{}", status=500),
        ]:
            with self.assertRaises(RuntimeError):
                channels.purge_jsdelivr(paths=(p0,), retries=0, sleep=lambda _: None, opener=FakeOpener([bad]))

    def test_verify_browser_mirrors_all_origins_retries_and_api_fallback(self):
        base_blob = b"base-v25.4.1"
        plus_blob = b"plus-v25.4.1-voice"
        blobs = {
            "touareg-ota-v25.4.1.tar": base_blob,
            "touareg-ota-plus-v25.4.1.tar": plus_blob,
        }
        rel = release("v25.4.1", plus=True)
        for asset in rel["assets"]:
            raw = blobs[asset["name"]]
            asset["size"] = len(raw)
            asset["digest"] = "sha256:" + hashlib.sha256(raw).hexdigest()
        data = channels.compute_channels([rel])
        assets_commit = "451aee201241d016e615d551d7ebde7e9fba0f3e"
        data["assets_commit"] = assets_commit
        manifest_bytes = (json.dumps(data, ensure_ascii=False, indent=2) + "\n").encode("utf-8")

        class FakeResp(io.BytesIO):
            def __init__(self, body, url, status=200, headers=None):
                super().__init__(body)
                self._url = url
                self.status = status
                self.headers = headers if headers is not None else {
                    "Access-Control-Allow-Origin": "*",
                    "Cross-Origin-Resource-Policy": "cross-origin",
                }

            def geturl(self):
                return self._url

            def getcode(self):
                return self.status

        def payload_for(url):
            if "ota_channels.json" in url:
                return manifest_bytes
            for name, raw in blobs.items():
                if name in url:
                    return raw
            raise AssertionError(url)

        # 1) Full 5-origin pass + propagation retry + api.github.com 403/429 token fallback.
        seen = []
        sleeps = []
        state = {"stale_once": True, "api_403_once": True, "api_429_once": True}

        class HappyOpener:
            def open(self, req, timeout=60):
                url = req.full_url
                origin = req.get_header("Origin")
                auth = req.get_header("Authorization")
                accept = req.get_header("Accept")
                seen.append((url, origin, auth, accept))
                assert origin == channels.BROWSER_ORIGIN
                if "cdn.jsdelivr.net" in url and "ota_channels.json" in url and state["stale_once"]:
                    state["stale_once"] = False
                    return FakeResp(b"stale-manifest", url)
                if "api.github.com" in url:
                    assert accept == "application/vnd.github.raw+json"
                    if not auth and "ota_channels.json" in url and state["api_403_once"]:
                        state["api_403_once"] = False
                        raise HTTPError(url, 403, "rate limit", {}, io.BytesIO(b"rate limited"))
                    if not auth and "touareg-ota-v25.4.1.tar" in url and state["api_429_once"]:
                        state["api_429_once"] = False
                        raise HTTPError(url, 429, "too many requests", {}, io.BytesIO(b"rate limited"))
                    return FakeResp(payload_for(url), url, headers={"Access-Control-Allow-Origin": "*"})
                assert auth is None
                return FakeResp(payload_for(url), url)

        channels.verify_browser_mirrors(
            data, assets_commit, manifest_bytes, token="gh-test-token",
            retries=2, retry_delay=2.0, sleep=sleeps.append, opener=HappyOpener(),
        )
        # 3 fresh manifest origins (cdn/raw/api) + 5 origins x 2 immutable tars = 13 checks;
        # +1 propagation retry + 2 api auth fallbacks = 16 calls.
        self.assertEqual(len(seen), 16)
        checked_urls = [u for u, _, _, _ in seen]
        self.assertFalse(any(("fastly.jsdelivr.net" in u or "gcore.jsdelivr.net" in u) and "ota_channels.json" in u
                             for u in checked_urls))
        for host in channels.JSDELIVR_HOSTS:
            self.assertIn(f"https://{host}/gh/{channels.DEFAULT_REPO}@{assets_commit}/touareg-ota-v25.4.1.tar",
                          checked_urls)
        self.assertEqual(sleeps, [2.0])
        auth_urls = [u for u, _, a, _ in seen if a == "Bearer gh-test-token"]
        self.assertEqual(len(auth_urls), 2)
        self.assertTrue(all("api.github.com" in u for u in auth_urls))

        # 2) Non-api.github.com 403 must never forward Authorization token and must fail.
        non_api_auth = []

        class NonApi403Opener:
            def open(self, req, timeout=60):
                non_api_auth.append(req.get_header("Authorization"))
                raise HTTPError(req.full_url, 403, "forbidden", {}, io.BytesIO(b"forbidden"))

        with self.assertRaises(RuntimeError):
            channels.verify_browser_mirrors(
                data, assets_commit, manifest_bytes, token="gh-secret",
                retries=0, sleep=lambda _: None, opener=NonApi403Opener(),
            )
        self.assertEqual(non_api_auth, [None])

        # 3) CNB-like bad ACAO, CORP=same-origin, 302 redirect, and SHA mismatch must all fail.
        for bad_headers, bad_status, bad_url, bad_body in [
            ({"Access-Control-Allow-Origin": "https://docs.cnb.cool"}, 200, None, None),
            ({"Access-Control-Allow-Origin": "*", "Cross-Origin-Resource-Policy": "same-origin"}, 200, None, None),
            ({"Access-Control-Allow-Origin": "*"}, 302, None, None),
            ({"Access-Control-Allow-Origin": "*"}, 200, "https://other.invalid/x", None),
            ({"Access-Control-Allow-Origin": "*"}, 200, None, b"corrupted"),
        ]:
            class BadOpener:
                def open(self, req, timeout=60):
                    url = req.full_url
                    if "gcore.jsdelivr.net" in url and "touareg-ota-v25.4.1.tar" in url:
                        return FakeResp(
                            bad_body if bad_body is not None else payload_for(url),
                            bad_url or url,
                            status=bad_status,
                            headers=bad_headers,
                        )
                    return FakeResp(payload_for(url), url)

            with self.assertRaises(RuntimeError):
                channels.verify_browser_mirrors(
                    data, assets_commit, manifest_bytes, token="gh-test-token",
                    retries=0, sleep=lambda _: None, opener=BadOpener(),
                )


def simulate(flow, catalog, status, plan, upload, choices):
    """Interpret the generated branches with fake responses, never run Shortcuts itself."""
    values, variables, stack = {}, {}, []
    requests, prompts, alerts = [], [], []

    def read(v):
        if not isinstance(v, dict):
            return v
        if v.get("Type") == "Variable":
            return variables[v["VariableName"]]
        if v.get("Type") == "ActionOutput":
            return values[v["OutputUUID"]]
        if v.get("WFSerializationType") == "WFTextTokenAttachment":
            return read(v["Value"])
        if v.get("WFSerializationType") == "WFTextTokenString":
            obj = v["Value"]
            text = obj["string"].encode("utf-16-le")
            for position, value in sorted(obj["attachmentsByRange"].items(),
                    key=lambda kv: int(kv[0][1:].split(",")[0]), reverse=True):
                pos = 2 * int(position[1:].split(",")[0])
                assert text[pos:pos+2].decode("utf-16-le") == "\ufffc"
                text = text[:pos] + str(read(value)).encode("utf-16-le") + text[pos+2:]
            return text.decode("utf-16-le")
        raise AssertionError(v)

    enabled = True
    choices = iter(choices)
    for a in flow["WFWorkflowActions"]:
        p = a["WFWorkflowActionParameters"]
        kind = a["WFWorkflowActionIdentifier"].removeprefix("is.workflow.actions.")
        if "GroupingIdentifier" in p:
            group, mode = p["GroupingIdentifier"], p["WFControlFlowMode"]
            if mode == 0:
                selected = None
                if enabled and kind == "choosefrommenu":
                    selected = p["WFMenuItems"][next(choices)]
                    prompts.append(read(p["WFMenuPrompt"]))
                elif enabled:
                    val = read(p["WFInput"]["Variable"])
                    op = p["WFCondition"]
                    rhs = read(p.get("WFNumberValue", p.get("WFConditionalActionString")))
                    selected = not val if op == 101 else rhs in val if op == 99 else val == rhs
                stack.append((group, enabled, selected))
                enabled = enabled and selected is True
            else:
                gid, parent, selected = stack[-1]
                assert gid == group
                if mode == 1:
                    enabled = parent and selected == p.get("WFMenuItemTitle", False)
                else:
                    enabled = parent
                    stack.pop()
            continue
        if not enabled:
            continue
        if kind == "exit":
            break
        if kind == "setvariable":
            variables[p["WFVariableName"]] = read(p["WFInput"])
            continue
        if kind == "alert":
            alerts.append((p["WFAlertActionTitle"], read(p["WFAlertActionMessage"])))
            continue
        if kind == "ask":
            value = "dummyPIN"
        elif kind == "gettext":
            value = read(p["WFTextActionText"])
        elif kind == "detect.dictionary":
            value = read(p["WFInput"])
        elif kind == "getvalueforkey":
            value = read(p["WFInput"]).get(read(p["WFDictionaryKey"]))
        elif kind == "text.combine":
            value = "\n".join(read(p["WFInput"]))
        elif kind == "downloadurl":
            url = read(p["WFURL"])
            headers = {read(i["WFKey"]): read(i["WFValue"])
                       for i in p.get("WFHTTPHeaders", {}).get("Value", {}).get("WFDictionaryFieldValueItems", [])}
            requests.append((url, headers))
            if url.startswith(shortcut.CAR + "/"):
                assert headers["X-Pin"] == "dummyPIN"
                value = {"/api/status": status, "/api/ota/plan": plan,
                         "/api/ota/upload": upload}[url[len(shortcut.CAR):]]
                if value is upload:
                    assert p["WFHTTPMethod"] == "POST" and p["WFHTTPBodyType"] == "File"
                    assert read(p["WFRequestVariable"]) == b"raw-tar"
                    assert headers["X-Confirm-Parked"] == "1"
                    assert headers["X-Requested-With"] == "touareg-webui"
            else:
                assert p["WFHTTPMethod"] == "GET" and not headers
                assert "dummyPIN" not in url and url.startswith(tuple(shortcut.SOURCES.values()))
                value = catalog if url.endswith("ota_channels.json") else b"raw-tar"
        else:
            raise AssertionError(kind)
        values[p["UUID"]] = value
    else:
        assert not stack
    return requests, prompts, alerts


class Workflow(unittest.TestCase):
    def setUp(self):
        built = shortcut.build_ota_upgrade_workflow()
        self.flow = plistlib.loads(plistlib.dumps(built, fmt=plistlib.FMT_BINARY))
        self.assertEqual(built, self.flow)
        self.assertNotIn("reboot_hu", str(built))
        self.data = channels.compute_channels([release("v25.4"), release("v25.5-beta1")])
        self.status = dict(ok=True, ota_protocol=2, ota_ver="v25.3", version="v25.2",
                           ota_components=channels.BASE + channels.VOICE)
        self.plan = dict(ok=True, package="plus", msg="含控车")
        self.upload = dict(ok=True, msg="已写入")

    def play(self, choices=(0, 1, 1)):
        return simulate(self.flow, self.data, self.status, self.plan, self.upload, choices)

    def test_sources_and_packages(self):
        for index, kind, version in [(0, "plus", "v25.4"), (1, "base", "v25.4"),
                                     (2, "base", "v25.5-beta1"), (3, "plus", "v25.5-beta1")]:
            self.plan["package"] = kind
            self.status["ota_components"] = channels.BASE + (channels.VOICE if kind == "plus" else [])
            calls, prompts, alerts = self.play((index, 1, 1))
            root = list(shortcut.SOURCES.values())[index % 2]
            self.assertEqual(calls[1][0], root + "ota_channels.json")
            self.assertEqual(calls[3][0], root + "touareg-ota-" + ("plus-" if kind == "plus" else "") + version + ".tar")
            self.assertEqual(calls[4][1]["X-OTA-Package"], kind)
            self.assertEqual(calls[4][1]["X-OTA-Version"], version)
            self.assertIn("v25.3", prompts[1])
            self.assertIn("新版仪表", prompts[1])
            self.assertIn("P 挡", prompts[2])
            self.assertEqual(alerts[0][0], "车机已确认写入")

    def test_cancel_and_failure(self):
        for choices, count in [((4,), 0), ((0, 0), 3), ((0, 1, 0), 4)]:
            self.assertEqual(len(self.play(choices)[0]), count)
        self.upload.update(ok=False, detail={"ok": True})
        self.assertEqual(self.play()[2][0][0], "未确认安装成功")
        self.plan.update(ok=False, msg="已是当前版本")
        self.assertEqual(len(self.play()[0]), 3)
        self.status.pop("ota_protocol")
        self.assertEqual(len(self.play()[0]), 1)
        self.status["ok"] = False
        self.assertEqual(len(self.play()[0]), 1)

    def test_corrupt_catalog_or_partial_voice(self):
        self.status["ota_components"] = ["VWVoiceClimate.jar", "vw_homekit.old"]
        self.assertEqual(len(self.play()[0]), 3)
        self.status["ota_components"] = channels.VOICE
        self.data["stable"]["plus"]["asset_name"] = "touareg-ota-plus-v25.0.tar"
        self.assertEqual(len(self.play()[0]), 3)
        self.data["repo"] = "foreign/repo"
        self.assertEqual(len(self.play()[0]), 2)


if __name__ == "__main__":
    unittest.main()
