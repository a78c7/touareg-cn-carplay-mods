#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
自动生成途锐 8080 手机一键在线升级所需的双通道版本清单（ota_channels.json）
与手机通用下载单页（index.html），并以两提交结构推送至独立孤儿分支 ota-channels（GitHub + CNB）。

设计原则：
  1. 零额外服务器：清单与单页托管于独立孤儿分支 ota-channels，不污染 main 提交历史；
  2. 两提交不可变载荷 + 全浏览器源 CORS 强校验：Commit #1 仅提交验签后的 *.tar 并记录
     assets_commit，Commit #2 写入含 assets_commit 的清单与单页；推送后主动刷新 jsDelivr
     缓存，并校验 Fastly / Gcore / CDN、GitHub Raw / API 全浏览器源均满足 HTTP 200、
     零重定向、ACAO=*、非 same-origin CORP 与 SHA-256 一致；CNB 保留为手动下载与快捷指令源；
  3. 正式版 / 测试版安全分流与 v25.4 向后兼容：保持 schema=2 与原 4 个 URL 字段不变；
     仅当存在比最新正式版更新的预发布版时 beta.has_newer 为 true，否则安全回落最新正式版。
"""

import argparse
import datetime
import hashlib
import html
import io
import json
import os
import re
from pathlib import Path
import subprocess
import tarfile
import tempfile
import time
from urllib.error import HTTPError
from urllib.parse import urlparse
import urllib.request

DEFAULT_REPO = "a78c7/touareg-cn-carplay-mods"
DEFAULT_BRANCH = "ota-channels"
BROWSER_ORIGIN = "http://touareg.local:8080"
JSDELIVR_HOSTS = ("fastly.jsdelivr.net", "gcore.jsdelivr.net", "cdn.jsdelivr.net")
PURGE_PATHS = (
    f"/gh/{DEFAULT_REPO}@{DEFAULT_BRANCH}/ota_channels.json",
    f"/gh/{DEFAULT_REPO}@{DEFAULT_BRANCH}/index.html",
    f"/gh/{DEFAULT_REPO}@main/tools/VERSION",
)
COMMIT_SHA = re.compile(r"[0-9a-f]{40}")
BASE = ["cl_render", "clusterd", "cl_probe.so", "touareg_netd", "VWClusterNav_v6.jar", "VWPopupFilter.jar"]
VOICE = ["VWVoiceClimate.jar", "vw_homekit"]
MAX_SIZE = 6 * 1024 * 1024
TAG = re.compile(r"v([0-9]{1,6})\.([0-9]{1,6})(?:\.([0-9]{1,6}))?"
                 r"(?:-(alpha|beta|rc)(?:[.-]?([0-9]{1,6}))?)?")


def parse_semver_key(tag: str):
    """Keep prerelease ordering identical to src/touareg_netd/ota_plan.h."""
    match = TAG.fullmatch(tag)
    if not match:
        raise ValueError("invalid OTA version")
    major, minor, patch, label, sequence = match.groups()
    rank = {"alpha": 1, "beta": 2, "rc": 3, None: 4}
    return int(major), int(minor), int(patch or 0), rank[label], int(sequence or 0)


def clean_markdown_inline(text: str) -> str:
    """将 Markdown 行内链接/粗体/代码符号清洗为手机弹窗易读的大白话纯文本。"""
    s = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", text)
    s = re.sub(r"[*_`]+", "", s)
    s = re.sub(r"<[^>]+>", "", s)
    s = re.sub(r"\s+", " ", s).strip()
    return s


def extract_plain_summary(body: str, max_items: int = 4, max_chars: int = 240) -> str:
    """从 Release 说明里提取“车主速览”大白话要点，剔除升级指引与开发者折叠块。"""
    if not body:
        return "此版本未提供更新摘要，请先查看发布说明。"
    # 砍掉 <details> 开发者折叠区和下载提示区
    cut = re.split(r"<details\b|###\s*(?:怎么下载|选哪个包)", body, maxsplit=1)[0]
    bullets = []
    for raw_line in cut.splitlines():
        line = raw_line.strip()
        if not re.match(r"^[-*•]\s+", line):
            continue
        item = clean_markdown_inline(re.sub(r"^[-*•]\s+", "", line))
        if not item:
            continue
        # 跳过纯“怎么升级”条目，弹窗里只留车友关心的新功能/修复
        if item.startswith(("怎么升级", "首次安装")) or "怎么升级：" in item[:12]:
            continue
        # 过长条目适当截断保可读性
        if len(item) > 72:
            item = item[:70].rstrip("，、；： ") + "…"
        bullets.append(f"• {item}")
        if len(bullets) >= max_items:
            break
    if not bullets:
        plain = clean_markdown_inline(cut)
        if not plain:
            return "此版本未提供更新摘要，请先查看发布说明。"
        return (plain[:max_chars - 1] + "…") if len(plain) > max_chars else plain
    out = "\n".join(bullets)
    if len(out) > max_chars:
        out = out[:max_chars - 1].rstrip("\n，、；： ") + "…"
    return out


def format_size_mb(size_bytes: int) -> str:
    if size_bytes <= 0:
        return "约 2 MB"
    return f"{size_bytes / (1024 * 1024):.2f} MB"


def fetch_github_releases(repo: str, token: str = "", limit: int = 100) -> list:
    """取完所有页面再选版本。任一页失败时终止，保留已发布的通道。"""
    if not 1 <= limit <= 100:
        raise ValueError("per_page must be in 1..100")
    headers = {
        "Accept": "application/vnd.github+json",
        "User-Agent": "touareg-ota-channels/1.0",
    }
    releases = []
    page = 1
    while True:
        url = f"https://api.github.com/repos/{repo}/releases?per_page={limit}&page={page}"
        req = urllib.request.Request(url, headers=headers)
        if token:
            req.add_unredirected_header("Authorization", f"Bearer {token}")
        with urllib.request.urlopen(req, timeout=30) as resp:
            batch = json.loads(resp.read().decode("utf-8"))
        if not isinstance(batch, list) or len(batch) > limit:
            raise ValueError(f"invalid release list on page {page}")
        releases.extend(batch)
        if len(batch) < limit:
            return releases
        page += 1


def package(rel, plus=False):
    """Never substitute an asset from another tag, or treat an interrupted upload as complete."""
    tag = rel["tag_name"]
    kind = "plus" if plus else "base"
    name = f"touareg-ota-{'plus-' if plus else ''}{tag}.tar"
    urls = {
        "github_url": f"https://github.com/{DEFAULT_REPO}/releases/download/{tag}/{name}",
        "cnb_url": f"https://cnb.cool/{DEFAULT_REPO}/-/releases/download/{tag}/{name}",
        "github_raw_url": f"https://raw.githubusercontent.com/{DEFAULT_REPO}/{DEFAULT_BRANCH}/{name}",
        "cnb_raw_url": f"https://cnb.cool/{DEFAULT_REPO}/-/git/raw/{DEFAULT_BRANCH}/{name}",
    }
    matches = [a for a in rel["assets"] if a["name"] == name]
    if not matches and plus:
        return None
    if len(matches) != 1:
        raise ValueError(f"missing or duplicate OTA asset: {name}")
    asset = matches[0]
    size = asset["size"]
    digest = asset.get("digest") or ""
    if (asset.get("state") != "uploaded" or not 0 < size <= MAX_SIZE
            or asset.get("browser_download_url") != urls["github_url"]
            or not re.fullmatch("sha256:[a-f0-9]{64}", digest)):
        raise ValueError(f"invalid OTA asset metadata: {name}")
    return {
        "package": kind, "asset_name": name, "sha256": digest[7:],
        "size_bytes": size, "size_mb": format_size_mb(size), **urls,
        "files": BASE + (VOICE if plus else []),
        "components": "仪表、导航、弹窗过滤、无线控制台" + ("、Siri 和家庭控车" if plus else "（不含 Siri 和家庭控车）"),
    }


def channel(rel, beta):
    tag = rel["tag_name"]
    base, plus = package(rel), package(rel, plus=True)
    return {
        **base, "version": tag, "has_newer": beta,
        "channel_label": ("测试版 " if beta else "正式版 ") + tag,
        "summary": extract_plain_summary(rel.get("body") or ""),
        "published_at": rel.get("published_at") or "",
        "plus_available": bool(plus), "plus": plus or {},
        "release_page_github": f"https://github.com/{DEFAULT_REPO}/releases/tag/{tag}",
    }


def compute_channels(releases):
    # Pick the newest release before validating it. A broken new release must not
    # silently cause a downgrade. Missing latest assets must stop publication.
    choices = {False: [], True: []}
    for rel in releases:
        tag = rel.get("tag_name") or ""
        pre = rel.get("prerelease")
        if rel.get("draft") is not False or not TAG.fullmatch(tag):
            continue
        if not isinstance(pre, bool) or ("-" in tag and not pre):
            continue
        choices[pre].append(rel)
    if not choices[False]:
        raise ValueError("no published stable release")
    newest = lambda r: (parse_semver_key(r["tag_name"]), r.get("published_at") or "")
    stable = channel(max(choices[False], key=newest), False)
    test = max(choices[True], key=newest, default=None)
    if test and parse_semver_key(test["tag_name"]) > parse_semver_key(stable["version"]):
        beta = channel(test, True)
    else:
        beta = dict(stable, channel_label="暂无更新的测试版，当前正式版 " + stable["version"])
    return {
        "schema": 2, "repo": DEFAULT_REPO,
        "updated_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "stable": stable, "beta": beta,
    }


def verify_signature(manifest, signature):
    """Verify against the release key used by tools/make_release.sh. No private key needed."""
    header = Path(__file__).resolve().parents[2] / "src/touareg_netd/ota_pubkey.h"
    match = re.search(r"OTA_OFFICIAL_PUBKEY\[32\]\s*=\s*\{([^}]+)\}", header.read_text())
    key = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", match[1]))
    if len(key) != 32 or not re.fullmatch(rb"[0-9a-f]{128}\n", signature):
        raise ValueError("invalid Ed25519 key or signature")
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "pub.der").write_bytes(bytes.fromhex("302a300506032b6570032100") + key)
        (Path(d) / "manifest").write_bytes(manifest)
        (Path(d) / "sig").write_bytes(bytes.fromhex(signature.decode("ascii")))
        subprocess.run(["openssl", "pkeyutl", "-verify", "-pubin", "-inkey", "pub.der",
                        "-keyform", "DER", "-rawin", "-in", "manifest", "-sigfile", "sig"],
                       cwd=d, check=True, capture_output=True)


def verify_package(meta, tag, blob):
    if len(blob) != meta["size_bytes"] or hashlib.sha256(blob).hexdigest() != meta["sha256"]:
        raise ValueError("OTA asset size or digest mismatch")
    expected = set(meta["files"]) | {"version.txt", "manifest.sha256", "manifest.sha256.sig"}
    files = {}
    with tarfile.open(fileobj=io.BytesIO(blob), mode="r:") as archive:
        for entry in archive:
            if (entry.name not in expected or entry.name in files or not entry.isfile()
                    or not 0 < entry.size <= len(blob) or entry.issparse()):
                raise ValueError("unexpected OTA entry")
            files[entry.name] = archive.extractfile(entry).read()
    if set(files) != expected or files["version.txt"] != (tag + "\n").encode():
        raise ValueError("OTA contents do not match channel")
    manifest = files.pop("manifest.sha256")
    signature = files.pop("manifest.sha256.sig")
    verify_signature(manifest, signature)
    hashes = sorted(f"{hashlib.sha256(b).hexdigest()}  {name}" for name, b in files.items())
    if sorted(manifest.decode("ascii").splitlines()) != hashes:
        raise ValueError("signed manifest mismatch")


class ReleaseRedirects(urllib.request.HTTPRedirectHandler):
    """Observe the existing package verification request. No download just for statistics."""
    def __init__(self):
        self.cors = True

    def observe(self, url, headers):
        dest = urlparse(url)
        if dest.scheme != "https" or dest.netloc not in {
                "github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"}:
            raise ValueError("unexpected release download location")
        self.cors = self.cors and headers.get("Access-Control-Allow-Origin", "").strip() == "*"

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        self.observe(newurl, headers)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def fetch_blob(meta):
    # Only enable browser asset downloads when every hop allows anonymous CORS.
    redirects = ReleaseRedirects()
    opener = urllib.request.build_opener(redirects)
    with opener.open(meta["github_url"], timeout=60) as resp:
        redirects.observe(resp.geturl(), resp.headers)
        meta["github_release_cors"] = redirects.cors
        return resp.read(meta["size_bytes"] + 1)


def render_mobile_html(data):
    cards = []
    for key in ("stable", "beta"):
        c = data[key]
        if key == "beta" and not c["has_newer"]:
            continue
        links = []
        for p in [c, c["plus"]]:
            if p:
                gh_href = html.escape(p["github_url"], quote=True)
                cnb_href = html.escape(p["cnb_url"], quote=True)
                links.append(f'<p>{html.escape(p["components"])} · {html.escape(p["size_mb"])}<br>'
                             f'<a href="{gh_href}">GitHub 下载</a>'
                             f'<a href="{cnb_href}">CNB 手动下载</a></p>')
        cards.append(f'<section><h2>{html.escape(c["channel_label"])}</h2>'
                     f'<pre>{html.escape(c["summary"])}</pre>{"".join(links)}</section>')
    return """<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>途锐无线升级</title>
<style>body{max-width:38em;margin:2em auto;padding:0 1em;font:16px/1.6 system-ui;color:#17263a}
section{border-top:1px solid #ced8e2}pre{white-space:pre-wrap;font:inherit}a{display:inline-block;
color:#0857a7;padding:10px 1em 10px 0}h1{font-size:1.55em}h2{font-size:1.2em}</style>
<h1>途锐无线升级</h1><p>请停车挂 P 挡。只更新已安装的功能。首次安装或增删功能请用完整 U 盘包。</p>
<p>新版控制台「设置 → 软件更新」优先通过 jsDelivr 国内可直连节点（Fastly / Gcore / CDN）自动下载并校验升级包，并以 GitHub 兜底；CNB 因浏览器跨域策略限制，供本页或控制台外链手动点击下载后再手动上传。</p>
<p>旧版控制台先手动上传不含控车的兼容包。含控车的升级包只适用于支持新版升级且已完整安装 Siri 和家庭控车的车辆。请优先让控制台选择。</p>
""" + "".join(cards) + "</html>\n"


def iter_unique_packages(data):
    seen = set()
    for key in ("stable", "beta"):
        ch = data[key]
        for meta in (ch, ch.get("plus")):
            if not meta or meta["asset_name"] in seen:
                continue
            seen.add(meta["asset_name"])
            yield ch["version"], meta


def prepare(data, directory):
    # Validate every selected package before publishing either mirror.
    seen = {}
    for key in ("stable", "beta"):
        ch = data[key]
        for meta in (ch, ch["plus"]):
            if not meta:
                continue
            if meta["asset_name"] in seen:
                meta["github_release_cors"] = seen[meta["asset_name"]]
                continue
            blob = fetch_blob(meta)
            verify_package(meta, ch["version"], blob)
            (directory / meta["asset_name"]).write_bytes(blob)
            seen[meta["asset_name"]] = meta.get("github_release_cors", False)
    (directory / "ota_channels.json").write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    (directory / "index.html").write_text(render_mobile_html(data), encoding="utf-8")


def stage_ota_branch(data, directory):
    """Build a 2-commit orphan ota-channels branch so tarballs have an immutable commit SHA."""
    tar_names = sorted(meta["asset_name"] for _, meta in iter_unique_packages(data))
    if not tar_names:
        raise ValueError("no OTA tarballs to commit")
    for name in tar_names:
        if not (directory / name).is_file():
            raise ValueError(f"missing prepared OTA tarball: {name}")

    def git(*args, **kwargs):
        return subprocess.run(["git", *args], cwd=directory, check=True, **kwargs)

    git_author = [
        "-c", "user.name=github-actions[bot]",
        "-c", "user.email=41898282+github-actions[bot]@users.noreply.github.com",
        "-c", "commit.gpgsign=false",
    ]
    git("init", "-b", DEFAULT_BRANCH)
    # Commit #1: immutable tarball snapshot only -> gives assets_commit SHA.
    git("add", "--force", "--", *tar_names)
    git(*git_author, "commit", "-m", "Stage verified OTA packages")
    assets_commit = git("rev-parse", "HEAD", capture_output=True, text=True).stdout.strip()
    if not COMMIT_SHA.fullmatch(assets_commit):
        raise ValueError(f"invalid assets_commit SHA: {assets_commit!r}")

    # Commit #2: keep tarballs in tree for v25.4/shortcut compatibility and add manifest + mobile page.
    data["assets_commit"] = assets_commit
    manifest_bytes = (json.dumps(data, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    (directory / "ota_channels.json").write_bytes(manifest_bytes)
    (directory / "index.html").write_text(render_mobile_html(data), encoding="utf-8")
    git("add", "--force", "--", "ota_channels.json", "index.html")
    git(*git_author, "commit", "-m", "Refresh verified OTA packages and channel manifest")
    return assets_commit, manifest_bytes


def publish(directory, sync_cnb, data=None):
    # Only the dedicated branch in this temporary checkout can be updated.
    if data is None:
        data = json.loads((directory / "ota_channels.json").read_text(encoding="utf-8"))
    assets_commit, manifest_bytes = stage_ota_branch(data, directory)

    targets = [("github.com", "x-access-token", os.environ["GH_TOKEN"])]
    if sync_cnb and os.environ.get("CNB_TOKEN"):
        targets.append(("cnb.cool", "cnb", os.environ["CNB_TOKEN"]))

    def git(*args, **kwargs):
        subprocess.run(["git", *args], cwd=directory, check=True, **kwargs)

    ask = directory / ".git" / "askpass.sh"
    ask.write_text('#!/bin/sh\ncase "$1" in *Username*) echo "$OTA_USER";; *) echo "$OTA_TOKEN";; esac\n', encoding="utf-8")
    ask.chmod(0o700)
    for host, user, token in targets:
        env = dict(os.environ, GIT_TERMINAL_PROMPT="0", GIT_ASKPASS=str(ask), OTA_USER=user, OTA_TOKEN=token)
        git("-c", "credential.helper=", "push", "--force",
            f"https://{host}/{DEFAULT_REPO}.git", f"HEAD:refs/heads/{DEFAULT_BRANCH}", env=env)
    return assets_commit, manifest_bytes


class NoRedirects(urllib.request.HTTPRedirectHandler):
    """Match web_ui.html fetch(..., {redirect: 'error'}): reject any 3xx redirect."""
    def _reject(self, req, fp, code, msg, headers):
        loc = headers.get("Location", "")
        raise ValueError(f"unexpected redirect ({code}) for {req.full_url}" + (f" -> {loc}" if loc else ""))

    http_error_301 = http_error_302 = http_error_303 = http_error_307 = http_error_308 = _reject


def _header_value(headers, name):
    if hasattr(headers, "get"):
        val = headers.get(name)
        if val is not None:
            return str(val).strip()
    target = name.lower()
    items = headers.items() if hasattr(headers, "items") else []
    for k, v in items:
        if str(k).lower() == target:
            return str(v).strip()
    return ""


def check_browser_cors(url, status, headers):
    """Enforce anonymous browser CORS/CORP contract matching web_ui.html."""
    if status != 200:
        raise ValueError(f"expected HTTP 200 from {url}, got {status}")
    acao = _header_value(headers, "Access-Control-Allow-Origin")
    if acao != "*":
        raise ValueError(f"browser CORS rejected for {url}: Access-Control-Allow-Origin={acao!r}")
    corp = _header_value(headers, "Cross-Origin-Resource-Policy").lower()
    if corp and corp != "cross-origin":
        raise ValueError(f"browser CORP rejected for {url}: Cross-Origin-Resource-Policy={corp!r}")


def purge_jsdelivr(paths=PURGE_PATHS, retries=3, retry_delay=3.0, sleep=time.sleep, opener=None):
    """Actively purge dynamic jsDelivr branch URLs across both Cloudflare (CF) and Fastly (FY)."""
    client = opener or urllib.request.build_opener(NoRedirects())
    for path in paths:
        url = f"https://purge.jsdelivr.net{path}"
        last_err = None
        for attempt in range(retries + 1):
            try:
                req = urllib.request.Request(url, headers={
                    "Accept": "application/json",
                    "User-Agent": "touareg-ota-channels/1.0",
                })
                with client.open(req, timeout=30) as resp:
                    status = getattr(resp, "status", resp.getcode())
                    if status != 200:
                        raise ValueError(f"purge HTTP {status}")
                    payload = json.loads(resp.read(65536).decode("utf-8"))
                entry = (payload.get("paths") or {}).get(path) if isinstance(payload, dict) else None
                providers = entry.get("providers") if isinstance(entry, dict) else None
                if (isinstance(payload, dict) and payload.get("status") == "finished"
                        and isinstance(providers, dict)
                        and providers.get("CF") is True and providers.get("FY") is True):
                    last_err = None
                    break
                raise ValueError(f"incomplete purge response: {payload!r}")
            except Exception as exc:
                last_err = exc
                if attempt < retries:
                    sleep(retry_delay * (attempt + 1))
        if last_err is not None:
            raise RuntimeError(f"jsDelivr purge failed for {path}: {last_err}") from last_err


def _fetch_browser_url(url, *, extra_headers=None, max_bytes=MAX_SIZE, fallback_token="", opener=None):
    client = opener or urllib.request.build_opener(NoRedirects())

    def do_get(use_token=False):
        headers = {
            "Origin": BROWSER_ORIGIN,
            "User-Agent": "touareg-ota-channels/1.0",
            "Cache-Control": "no-cache",
        }
        if extra_headers:
            headers.update(extra_headers)
        req = urllib.request.Request(url, headers=headers)
        if use_token:
            req.add_unredirected_header("Authorization", f"Bearer {fallback_token}")
        with client.open(req, timeout=60) as resp:
            status = getattr(resp, "status", resp.getcode())
            final_url = resp.geturl() if hasattr(resp, "geturl") else url
            if final_url != url:
                raise ValueError(f"unexpected redirect for {url} -> {final_url}")
            check_browser_cors(url, status, resp.headers)
            return resp.read(max_bytes + 1)

    try:
        return do_get(use_token=False)
    except HTTPError as exc:
        code = exc.code
        exc.close()
        if code in (403, 429) and fallback_token and urlparse(url).netloc == "api.github.com":
            return do_get(use_token=True)
        raise


def verify_browser_mirrors(data, assets_commit, manifest_bytes, token="", retries=3, retry_delay=3.0,
                           sleep=time.sleep, opener=None):
    """Verify every browser-facing OTA origin for HTTP 200, no redirect, CORS/CORP, and exact SHA-256."""
    if not COMMIT_SHA.fullmatch(assets_commit):
        raise ValueError(f"invalid assets_commit SHA: {assets_commit!r}")
    manifest_sha = hashlib.sha256(manifest_bytes).hexdigest()
    manifest_size = len(manifest_bytes)
    packages = [meta for _, meta in iter_unique_packages(data)]

    checks = []
    # purge.jsdelivr.net only invalidates cdn.jsdelivr.net (across both Fastly and Cloudflare);
    # fastly/gcore sub-hosts keep separate 12h host cache keys for mutable @branch URLs, while
    # immutable @<assets_commit>/*.tar URLs are verified across all 3 jsDelivr hosts immediately.
    checks.append((f"https://cdn.jsdelivr.net/gh/{DEFAULT_REPO}@{DEFAULT_BRANCH}/ota_channels.json",
                   manifest_size, manifest_sha, None, ""))
    for host in JSDELIVR_HOSTS:
        for meta in packages:
            checks.append((f"https://{host}/gh/{DEFAULT_REPO}@{assets_commit}/{meta['asset_name']}",
                           meta["size_bytes"], meta["sha256"], None, ""))

    checks.append((f"https://raw.githubusercontent.com/{DEFAULT_REPO}/{DEFAULT_BRANCH}/ota_channels.json",
                   manifest_size, manifest_sha, None, ""))
    for meta in packages:
        checks.append((f"https://raw.githubusercontent.com/{DEFAULT_REPO}/{assets_commit}/{meta['asset_name']}",
                       meta["size_bytes"], meta["sha256"], None, ""))

    api_headers = {"Accept": "application/vnd.github.raw+json"}
    checks.append((f"https://api.github.com/repos/{DEFAULT_REPO}/contents/ota_channels.json?ref={DEFAULT_BRANCH}",
                   manifest_size, manifest_sha, api_headers, token))
    for meta in packages:
        checks.append((f"https://api.github.com/repos/{DEFAULT_REPO}/contents/{meta['asset_name']}?ref={assets_commit}",
                       meta["size_bytes"], meta["sha256"], api_headers, token))

    for url, expect_size, expect_sha, extra_headers, fallback_token in checks:
        last_err = None
        for attempt in range(retries + 1):
            try:
                body = _fetch_browser_url(
                    url,
                    extra_headers=extra_headers,
                    max_bytes=expect_size,
                    fallback_token=fallback_token,
                    opener=opener,
                )
                if len(body) != expect_size:
                    raise ValueError(f"size mismatch for {url}: got {len(body)}, expected {expect_size}")
                got_sha = hashlib.sha256(body).hexdigest()
                if got_sha != expect_sha:
                    raise ValueError(f"SHA-256 mismatch for {url}: got {got_sha}, expected {expect_sha}")
                last_err = None
                break
            except Exception as exc:
                last_err = exc
                if attempt < retries:
                    sleep(retry_delay * (attempt + 1))
        if last_err is not None:
            raise RuntimeError(f"browser mirror verification failed for {url}: {last_err}") from last_err


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--push-branch", choices=[DEFAULT_BRANCH])
    parser.add_argument("--sync-cnb", action="store_true")
    parser.add_argument("--from-json", type=Path, help="Print a manifest preview from local release metadata")
    args = parser.parse_args()
    if args.from_json:
        if args.push_branch or args.sync_cnb:
            parser.error("local previews cannot be published")
        print(json.dumps(compute_channels(json.loads(args.from_json.read_text(encoding="utf-8"))),
                         ensure_ascii=False, indent=2))
        return
    if not args.push_branch or os.environ.get("GITHUB_REPOSITORY") != DEFAULT_REPO:
        parser.error("publication requires the official workflow and dedicated branch")
    releases = fetch_github_releases(DEFAULT_REPO, os.environ["GH_TOKEN"])
    data = compute_channels(releases)
    with tempfile.TemporaryDirectory() as stage:
        stage_dir = Path(stage)
        prepare(data, stage_dir)
        assets_commit, manifest_bytes = publish(stage_dir, args.sync_cnb, data=data)
        purge_jsdelivr()
        verify_browser_mirrors(data, assets_commit, manifest_bytes, token=os.environ.get("GH_TOKEN", ""))


if __name__ == "__main__":
    main()
