#!/usr/bin/env python3
"""
同步 GitHub 主仓代码、Tag 与 Release 产物到 CNB 国内镜像（https://cnb.cool/a78c7/touareg-cn-carplay-mods）。

用法：
  1. 同步主干代码（push main 触发）：
     CNB_TOKEN=xxx python3 .github/scripts/sync_cnb.py --mode code
  2. 同步发版 Tag、Release 说明与本地 3 个安装包（release.yml 末尾触发）：
     CNB_TOKEN=xxx python3 .github/scripts/sync_cnb.py --mode release \
       --tag v25.1 --notes-file notes.md \
       --assets touareg-cn-carplay-mods-v25.1.zip touareg-ota-v25.1.tar SHA256SUMS.txt
  3. 手动从 GitHub Release 拉取并补同步至 CNB（sync-cnb.yml workflow_dispatch 触发）：
     GH_TOKEN=xxx CNB_TOKEN=xxx python3 .github/scripts/sync_cnb.py --mode release \
       --tag v25.1 --from-github
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request

DEFAULT_SLUG = "a78c7/touareg-cn-carplay-mods"
CNB_API_BASE = "https://api.cnb.cool"


def run_git_push(cnb_slug: str, token: str, refspecs: list[str], push_tags: bool = False) -> None:
    """使用临时 GIT_ASKPASS 推送代码/Tag 到 CNB，不在 .git/config 或命令行中暴露明文 Token。"""
    cnb_git_url = f"https://cnb.cool/{cnb_slug}.git"
    tmp = tempfile.mkdtemp(prefix="cnb_askpass_")
    try:
        askpass = os.path.join(tmp, "askpass.sh")
        with open(askpass, "w", encoding="utf-8") as fh:
            fh.write(
                '#!/bin/sh\n'
                'case "$1" in\n'
                '  *Username*) echo "cnb" ;;\n'
                '  *) printf "%s\\n" "$CNB_ASKPASS_TOKEN" ;;\n'
                'esac\n'
            )
        os.chmod(askpass, 0o700)

        env = os.environ.copy()
        env["GIT_ASKPASS"] = askpass
        env["GIT_TERMINAL_PROMPT"] = "0"
        env["CNB_ASKPASS_TOKEN"] = token

        cmd = ["git", "push", "--force", cnb_git_url] + refspecs
        if push_tags:
            cmd.append("--tags")
        print(f"[CNB] Executing: git push --force {cnb_git_url} {' '.join(refspecs)}{' --tags' if push_tags else ''}", flush=True)
        res = subprocess.run(cmd, env=env, text=True)
        if res.returncode != 0:
            raise SystemExit(f"git push to CNB failed with exit code {res.returncode}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def cnb_api(method: str, path: str, token: str, body=None, timeout: int = 45):
    url = path if path.startswith("http") else f"{CNB_API_BASE}{path}"
    headers = {
        "Authorization": f"Bearer {token}",
        "Accept": "application/json",
    }
    data = None
    if body is not None:
        data = json.dumps(body).encode("utf-8")
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            raw = resp.read().decode("utf-8", errors="ignore")
            try:
                parsed = json.loads(raw) if raw.strip() else {}
            except json.JSONDecodeError:
                parsed = raw
            return resp.status, parsed
    except urllib.error.HTTPError as exc:
        raw = exc.read().decode("utf-8", errors="ignore")
        return exc.code, raw


def sync_release(cnb_slug: str, token: str, tag: str, title: str, body: str, prerelease: bool, assets: list[str]) -> None:
    # 1. 确保 Tag 已推送到 CNB（先推 HEAD 到 main 若当前在 main，或仅推对应 Tag）
    refspecs = [f"refs/tags/{tag}:refs/tags/{tag}"]
    head_ref = subprocess.check_output(["git", "rev-parse", "--abbrev-ref", "HEAD"], text=True).strip()
    if head_ref == "main":
        refspecs.insert(0, "HEAD:refs/heads/main")
    run_git_push(cnb_slug, token, refspecs, push_tags=False)

    # 2. 创建或复用并更新 CNB Release
    payload = {
        "tag_name": tag,
        "target_commitish": "main",
        "name": title or tag,
        "body": body or "",
        "draft": False,
        "prerelease": bool(prerelease),
    }
    code, resp = cnb_api("POST", f"/{cnb_slug}/-/releases", token, payload)
    print(f"[CNB] POST release {tag} -> HTTP {code}", flush=True)

    rel_id = resp.get("id") if isinstance(resp, dict) else None
    if code >= 400 or not rel_id:
        g_code, g_resp = cnb_api("GET", f"/{cnb_slug}/-/releases/tags/{urllib.parse.quote(tag)}", token)
        print(f"[CNB] GET existing release {tag} -> HTTP {g_code}", flush=True)
        if g_code >= 300 or not isinstance(g_resp, dict) or not g_resp.get("id"):
            raise SystemExit(f"Failed to create or fetch CNB release {tag}: POST={code} {resp}; GET={g_code} {g_resp}")
        rel_id = g_resp["id"]
        # 幂等刷新标题与说明
        p_code, _ = cnb_api(
            "PATCH",
            f"/{cnb_slug}/-/releases/{rel_id}",
            token,
            {"name": title or tag, "body": body or "", "prerelease": bool(prerelease)},
        )
        print(f"[CNB] PATCH existing release {rel_id} -> HTTP {p_code}", flush=True)

    # 3. 逐个按 CNB 三步法上传附件：presign -> PUT -> verify
    expected_sizes = {}
    for fpath in assets:
        if not os.path.isfile(fpath):
            raise SystemExit(f"Asset file not found: {fpath}")
        fname = os.path.basename(fpath)
        fsize = os.path.getsize(fpath)
        expected_sizes[fname] = fsize
        print(f"[CNB] Uploading asset {fname} ({fsize} bytes) ...", flush=True)

        c1, r_up = cnb_api(
            "POST",
            f"/{cnb_slug}/-/releases/{rel_id}/asset-upload-url",
            token,
            {"asset_name": fname, "size": fsize, "overwrite": True},
        )
        if c1 >= 400:
            qs = urllib.parse.urlencode({"name": fname, "overwrite": "true"})
            c1, r_up = cnb_api("POST", f"/{cnb_slug}/-/releases/{rel_id}/asset-upload-url?{qs}", token)
        if c1 >= 300 or not isinstance(r_up, dict) or not r_up.get("upload_url"):
            raise SystemExit(f"Presign failed for {fname}: HTTP {c1} {r_up}")

        up_url = r_up["upload_url"]
        ver_url = r_up.get("verify_url")

        with open(fpath, "rb") as fh:
            blob = fh.read()
        put_req = urllib.request.Request(
            up_url,
            data=blob,
            method="PUT",
            headers={
                "Content-Type": "application/octet-stream",
                "Content-Length": str(len(blob)),
            },
        )
        with urllib.request.urlopen(put_req, timeout=180) as put_resp:
            print(f"[CNB]   PUT {fname} -> HTTP {put_resp.status}", flush=True)
            if put_resp.status >= 300:
                raise SystemExit(f"PUT upload failed for {fname}: HTTP {put_resp.status}")

        if ver_url:
            v_target = ver_url if ver_url.startswith("http") else f"{CNB_API_BASE}{ver_url}"
            c2, r_ver = cnb_api("POST", v_target, token)
            print(f"[CNB]   VERIFY {fname} -> HTTP {c2}", flush=True)
            if c2 >= 300:
                raise SystemExit(f"Verify failed for {fname}: HTTP {c2} {r_ver}")

    # 4. 终检：回查 CNB Release 附件数量与字节数
    c_fin, r_fin = cnb_api("GET", f"/{cnb_slug}/-/releases/tags/{urllib.parse.quote(tag)}", token)
    if c_fin >= 300 or not isinstance(r_fin, dict):
        raise SystemExit(f"Final check failed: HTTP {c_fin} {r_fin}")
    remote_map = {a.get("name"): a.get("size") for a in (r_fin.get("assets") or [])}
    for fname, fsize in expected_sizes.items():
        if remote_map.get(fname) != fsize:
            raise SystemExit(f"Asset mismatch on CNB for {fname}: expected {fsize}, got {remote_map.get(fname)}")
        print(f"[CNB] Verified {fname} ({fsize} bytes) OK", flush=True)
    print(f"[CNB] Release {tag} synced successfully: https://cnb.cool/{cnb_slug}/-/releases/tag/{tag}", flush=True)


def main() -> None:
    ap = argparse.ArgumentParser(description="Sync repository code and releases to CNB China mirror")
    ap.add_argument("--mode", choices=["code", "release"], required=True)
    ap.add_argument("--slug", default=os.environ.get("CNB_REPO", DEFAULT_SLUG))
    ap.add_argument("--tag", default="")
    ap.add_argument("--title", default="")
    ap.add_argument("--notes-file", default="")
    ap.add_argument("--prerelease", action="store_true")
    ap.add_argument("--from-github", action="store_true", help="Pull release metadata & assets from GitHub via gh CLI")
    ap.add_argument("--assets", nargs="*", default=[])
    args = ap.parse_args()

    token = os.environ.get("CNB_TOKEN", "").strip()
    if not token:
        print("[CNB] CNB_TOKEN not set; skipping CNB mirror sync.", flush=True)
        return

    if args.mode == "code":
        run_git_push(args.slug, token, ["HEAD:refs/heads/main"], push_tags=True)
        print(f"[CNB] Code mirror synced: https://cnb.cool/{args.slug}", flush=True)
        return

    tag = args.tag.strip()
    if not tag:
        raise SystemExit("--tag is required in release mode")

    tmp_dir = None
    try:
        if args.from_github:
            gh_repo = os.environ.get("GITHUB_REPOSITORY", args.slug)
            meta_raw = subprocess.check_output(
                ["gh", "release", "view", tag, "--repo", gh_repo, "--json", "name,body,isPrerelease"],
                text=True,
            )
            meta = json.loads(meta_raw)
            title = args.title or meta.get("name") or tag
            body = meta.get("body") or ""
            prerelease = bool(meta.get("isPrerelease", False))
            tmp_dir = tempfile.mkdtemp(prefix="gh_rel_assets_")
            subprocess.run(["gh", "release", "download", tag, "--repo", gh_repo, "--dir", tmp_dir], check=True)
            assets = [os.path.join(tmp_dir, fn) for fn in sorted(os.listdir(tmp_dir)) if os.path.isfile(os.path.join(tmp_dir, fn))]
            # 确保本地存在该 tag
            subprocess.run(["git", "fetch", "origin", f"refs/tags/{tag}:refs/tags/{tag}"], check=True)
        else:
            title = args.title or (f"{tag} (Pre-release)" if "-" in tag else tag)
            body = open(args.notes_file, encoding="utf-8").read() if (args.notes_file and os.path.isfile(args.notes_file)) else ""
            prerelease = args.prerelease or ("-" in tag)
            assets = list(args.assets)

        sync_release(args.slug, token, tag, title, body, prerelease, assets)
    finally:
        if tmp_dir:
            shutil.rmtree(tmp_dir, ignore_errors=True)


if __name__ == "__main__":
    main()
