#!/usr/bin/env python3
"""Offline protocol-2 manifest and generated Shortcuts tests. No signing, network or car."""
import importlib.util
import io
import json
from pathlib import Path
import plistlib
import tempfile
import unittest
from unittest.mock import patch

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
