#!/usr/bin/env python3
"""
tools/check_qnx_sh.py — 途锐 MH2p (QNX 6.6) 车机脚本与宿主侧 SSH 部署脚本硬门禁（纯 Python 3 零外部依赖）

核查范围：
  1. 无参运行：自动校验仓库内全部车机端脚本（USB/**/*.sh、tools/shop-recovery/VW_*/**/*.sh）
     与仓库宿主侧 SSH 推车脚本（tools/deploy_eth.sh、tools/wired_update.sh）；
  2. 传入任意文件/目录参数：按 --mode auto|qnx|host 自动分类并校验（适用于主仓及任意独立实验目录）；
  3. --self-test：运行内置正反例回归自测，校验拦截器自身无退化。

核心红线（对应 docs/01-调试环境与工具.md）：
  [QNX 车机端执行命令]
    - 严禁 CRLF 行尾，严禁 shebang 使用 bash；
    - 严禁裸调用 QNX 6.6 缺失工具：nohup / bash / tr / wc / md5 / md5sum / sha256sum /
      cksum / strings / which / uptime / mktemp / stat / find（被 command -v 探测保护的除外）；
    - 严禁 sed -i（车机 sed 不支持原地修改）；
    - 严禁 grep BRE 里的 \\|（车机精简 grep 不支持 \\|，请用 grep -E 或 awk）；
    - 严禁在 /tmp（/dev/shmem RAMFS）执行 mv / ln / mkdir（不支持 rename/link/子目录）；
    - ModKit /Update/ 脚本严禁 mount -ur /mnt/app 或 /mnt/system；
    - 强制通过 POSIX sh -n 语法校验。
  [Mac/Linux 宿主侧 SSH 推车脚本]
    - 连接车机老 SSH 时必须包含 HostKeyAlgorithms=+ssh-rsa 与 PubkeyAcceptedAlgorithms=+ssh-rsa；
    - 凡调用 scp 必须显式带 -O（否则新版 OpenSSH 默认切 SFTP，车机无 sftp-server 直接失败）；
    - 严禁直接 scp 覆盖车机 /mnt/app/ 下运行中的 .so 或程序（需先写 .new/.tmp 再 mv -f）；
    - 严禁未加花括号的 `$var` 紧跟非 ASCII UTF-8 字符（如 `$ax_bin，`），macOS 自带 bash 3.2 在 `set -u` 下会把后续 UTF-8 字节吞进变量名触发 unbound variable 崩溃（请统一写成 `${var}`）；
    - 自动抽取脚本内发往车机执行的远端代码段（@qnx-remote-begin..end、ssh heredoc、ssh 行内命令），
      逐条套用上述全部 QNX 车机端红线扫描；
    - 强制通过 bash -n / sh -n 语法校验。

豁免标记：极少数经确认合法的单行可在行尾加 `# qnx-sh-ok`。
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

# QNX 6.6 运行态与 ModKit 环境缺失的常见 GNU/Linux 工具
QNX_MISSING_TOOLS = (
    "nohup",
    "bash",
    "tr",
    "wc",
    "md5",
    "md5sum",
    "sha256sum",
    "cksum",
    "strings",
    "which",
    "uptime",
    "mktemp",
    "stat",
    "find",
)

MISSING_TOOL_RE = re.compile(
    r"(?:^|[|;&$(`\s])(?P<tool>" + "|".join(QNX_MISSING_TOOLS) + r")(?=$|[\s;|&)`])"
)
CMD_V_GUARD_RE = re.compile(r"\bcommand\s+-v\s+(?P<tool>[a-zA-Z0-9_.-]+)\b")
SED_INPLACE_RE = re.compile(r"(?:^|[|;&$(`\s])sed\b[^\n;|&]*\s-[a-zA-Z]*i(?:\b|=|\s|$)")
GREP_BRE_ALT_RE = re.compile(r"(?:^|[|;&$(`\s])grep\b(?![^\n;|&]*\s-[a-zA-Z]*E\b)[^\n;|&]*\\\|")
REMOUNT_RO_RE = re.compile(r"\bmount\s+-ur\s+/mnt/(?:app|system)\b")

# 判断宿主侧脚本是否为面向途锐/MH2p 车机的 SSH 推送/调试脚本
HOST_SSH_CALL_RE = re.compile(
    r'(?:^|[|;&$(`\s])(?:ssh|scp|"?\$(?:SSH|\{SSH(?::-[^}]*)?\})"?)(?=$|[\s;|&)`])',
    re.M,
)
HOST_CAR_MARKERS = (
    "172.16.250.248",
    "10.174.189.1",
    "touareg.local",
    "/mnt/app/eso",
    "smartphone_integrator",
    "@qnx-remote-begin",
    "CAR_PORT",
    "-p 2012",
    "2012",
)


def strip_inline_comment(line: str) -> str:
    """移除单行中非引号内的 # 注释（保守解析，避免误删引号内 #）"""
    in_sq = False
    in_dq = False
    esc = False
    for i, ch in enumerate(line):
        if esc:
            esc = False
            continue
        if ch == "\\" and not in_sq:
            esc = True
            continue
        if ch == "'" and not in_dq:
            in_sq = not in_sq
            continue
        if ch == '"' and not in_sq:
            in_dq = not in_dq
            continue
        if ch == "#" and not in_sq and not in_dq:
            if i == 0 or line[i - 1].isspace() or line[i - 1] in ";|&(":
                return line[:i]
    return line


def split_simple_commands(line: str):
    """按顶层 ; && || | 拆分单行内的多个简单命令"""
    parts = []
    cur = []
    in_sq = False
    in_dq = False
    esc = False
    i = 0
    n = len(line)
    while i < n:
        ch = line[i]
        if esc:
            cur.append(ch)
            esc = False
            i += 1
            continue
        if ch == "\\" and not in_sq:
            cur.append(ch)
            esc = True
            i += 1
            continue
        if ch == "'" and not in_dq:
            in_sq = not in_sq
            cur.append(ch)
            i += 1
            continue
        if ch == '"' and not in_sq:
            in_dq = not in_dq
            cur.append(ch)
            i += 1
            continue
        if not in_sq and not in_dq:
            if ch == ";":
                parts.append("".join(cur))
                cur = []
                i += 1
                continue
            if i + 1 < n and line[i : i + 2] in ("&&", "||"):
                parts.append("".join(cur))
                cur = []
                i += 2
                continue
            if ch == "|":
                parts.append("".join(cur))
                cur = []
                i += 1
                continue
        cur.append(ch)
        i += 1
    if cur:
        parts.append("".join(cur))
    return parts


def strip_quoted_text_for_cmd_scan(cmd: str) -> str:
    """将 echo/printf 等输出语句中的字符串内容清为空格，避免把提示文案里的英文词误报成命令。
    对于 $(...) 命令替换中的内容会保留，以防漏报 echo "$(wc -l ...)" 这类嵌套调用。
    """
    stripped = cmd.strip()
    if not re.match(r"^(?:echo|printf|plog|log|log_msg)\b", stripped):
        return cmd
    out = []
    in_sq = False
    in_dq = False
    esc = False
    sub_depth = 0
    i = 0
    n = len(cmd)
    while i < n:
        ch = cmd[i]
        if esc:
            out.append(ch if sub_depth > 0 else " ")
            esc = False
            i += 1
            continue
        if ch == "\\" and not in_sq:
            out.append(ch if sub_depth > 0 else " ")
            esc = True
            i += 1
            continue
        if ch == "'" and not in_dq and sub_depth == 0:
            in_sq = not in_sq
            out.append(" ")
            i += 1
            continue
        if ch == '"' and not in_sq and sub_depth == 0:
            in_dq = not in_dq
            out.append(" ")
            i += 1
            continue
        if in_dq and ch == "$" and i + 1 < n and cmd[i + 1] == "(":
            sub_depth += 1
            out.append("$(")
            i += 2
            continue
        if sub_depth > 0:
            if ch == "(":
                sub_depth += 1
            elif ch == ")":
                sub_depth -= 1
            out.append(ch)
            i += 1
            continue
        if in_sq or in_dq:
            out.append(" ")
        else:
            out.append(ch)
        i += 1
    return "".join(out)


def check_qnx_lines(path: str, lines_with_no, is_update_script: bool = False):
    """对确认在 QNX 6.6 车机端执行的命令列表（[(lineno, text), ...]）跑全套红线检查"""
    errors = []
    guarded_tools = {}  # tool -> remaining guard scope depth (by if/fi)
    if_depth = 0
    in_awk_sq = False

    for lineno, raw_line in lines_with_no:
        if "# qnx-sh-ok" in raw_line:
            continue
        code = strip_inline_comment(raw_line).strip()
        if not code:
            continue

        # 追踪多行单引号 awk 程序块，避免把 awk 程序里的 print/变量名误扫成 shell 命令
        if in_awk_sq:
            if "'" in code:
                in_awk_sq = False
            continue
        if re.search(r"\bawk\b[^'\n]*'[^']*$", code):
            in_awk_sq = True
            # 仍检查 awk 行本身之前的部分（如是否通过管道接了禁用命令）
            code = code.split("'", 1)[0]

        # 追踪 `if ... command -v <tool>` 探测块
        is_if = bool(re.match(r"^(?:if|elif)\b", code))
        is_fi = bool(re.match(r"^fi\b", code)) or bool(re.search(r";\s*fi\b", code))
        if re.match(r"^if\b", code):
            if_depth += 1
        for m in CMD_V_GUARD_RE.finditer(code):
            t = m.group("tool")
            guarded_tools[t] = max(if_depth, 1)

        if is_update_script and REMOUNT_RO_RE.search(code):
            errors.append(
                f"{path}:{lineno}: ModKit /Update/ 脚本禁止重挂只读 (mount -ur /mnt/app|/mnt/system): {code}"
            )

        for seg in split_simple_commands(code):
            seg_s = seg.strip()
            if not seg_s:
                continue
            # 跳过纯 `command -v <tool>` 探测子句本身
            if CMD_V_GUARD_RE.search(seg_s) and re.match(r"^(?:if|elif|\[|!)?\s*command\s+-v\b", seg_s):
                continue

            scan_seg = strip_quoted_text_for_cmd_scan(seg_s)

            # 1) 缺失工具检查
            for m in MISSING_TOOL_RE.finditer(scan_seg):
                tool = m.group("tool")
                # 若被 command -v <tool> 显式保护则放行
                if tool in guarded_tools and if_depth >= guarded_tools[tool]:
                    continue
                # 排除赋值变量如 tr=1 / wc=0 或文件扩展名/路径片段
                start = m.start("tool")
                end = m.end("tool")
                if end < len(scan_seg) and scan_seg[end] in ("=", "/", ".", "-"):
                    continue
                if start > 0 and scan_seg[start - 1] in ("/", ".", "-", "$"):
                    continue
                # 排除在 `grep ...` / `case ...)` 模式里的单词
                if re.match(r"^(?:grep|case)\b", scan_seg.strip()) and start > 0:
                    continue
                # 排除仅仅作为 `for x in ...` 或函数名/参数列表里的普通单词，仅核查命令头或命令替换头
                prefix = scan_seg[:start].rstrip()
                is_cmd_pos = (
                    prefix == ""
                    or prefix.endswith(("$(", "`", "(", "{", "then", "do", "else", "!"))
                    or bool(re.search(r"(?:^|\s)(?:if|elif|while|until|then|do|else|exec|sudo|time)$", prefix))
                    or bool(re.match(r"^(?:[A-Za-z_][A-Za-z0-9_]*=[^\s]*\s*)+$", prefix))
                )
                if not is_cmd_pos:
                    continue
                hint = (
                    '（车机无 nohup，请改用 (trap "" HUP; exec 程序 </dev/null >log 2>&1) &）'
                    if tool == "nohup"
                    else "（QNX 6.6 车机环境默认缺失该命令，见 docs/01）"
                )
                errors.append(f"{path}:{lineno}: 车机端禁止裸调用缺失工具 `{tool}` {hint}: {seg_s}")

            # 2) sed -i
            if SED_INPLACE_RE.search(scan_seg):
                errors.append(f"{path}:{lineno}: 车机端禁止 `sed -i`（请重定向到临时文件再替换）: {seg_s}")

            # 3) grep BRE \|
            if GREP_BRE_ALT_RE.search(seg_s):
                errors.append(
                    f"{path}:{lineno}: 车机端 `grep` 不支持 BRE `\\|`（请改用 `grep -E` 或 `awk`）: {seg_s}"
                )

            # 4) /tmp (RAMFS) 禁止 mv / ln / mkdir（覆盖首 token 以及 if/then/else/do/!/VAR=.../{/(/$( 后的命令位）
            if not re.match(r"^(?:grep|case)\b", scan_seg.strip()):
                for m_tmp_op in re.finditer(r"(?:^|[\s(`{$!])(?P<op>mv|ln|mkdir)(?=\s)", scan_seg):
                    op_start = m_tmp_op.start("op")
                    prefix = scan_seg[:op_start].rstrip()
                    is_cmd_pos = (
                        prefix == ""
                        or prefix.endswith(("$(", "`", "(", "{", "then", "do", "else", "!"))
                        or bool(re.search(r"(?:^|\s)(?:if|elif|while|until|then|do|else|exec|sudo|time)$", prefix))
                        or bool(re.match(r"^(?:[A-Za-z_][A-Za-z0-9_]*=[^\s]*\s*)+$", prefix))
                    )
                    if not is_cmd_pos:
                        continue
                    op = m_tmp_op.group("op")
                    args_str = re.split(r"[)`}]", scan_seg[m_tmp_op.end("op") :], maxsplit=1)[0]
                    # 检查参数里是否出现 /tmp/... 路径
                    if re.search(r"(?:^|\s)[\"']?/tmp(?:/|\b)", args_str):
                        errors.append(
                            f"{path}:{lineno}: 车机 `/tmp` (/dev/shmem RAMFS) 不支持 `{op}`（禁 rename/link/建子目录）: {seg_s}"
                        )
                        break

        if is_fi and if_depth > 0:
            # 退出当前 if 作用域时回收对应 guard
            for t in [k for k, d in guarded_tools.items() if d >= if_depth]:
                del guarded_tools[t]
            if_depth -= 1

    return errors


def extract_remote_segments_from_host_script(lines):
    """从宿主侧 SSH 部署脚本中抽取发往 QNX 车机执行的远端命令片段，返回 [(lineno, line), ...]"""
    extracted = []
    n = len(lines)
    i = 0

    # A) 显式标记块 # @qnx-remote-begin .. # @qnx-remote-end
    in_marked = False
    marked_lines = set()
    for idx, line in enumerate(lines, 1):
        if "# @qnx-remote-begin" in line:
            in_marked = True
            continue
        if "# @qnx-remote-end" in line:
            in_marked = False
            continue
        if in_marked:
            marked_lines.add(idx)
            # 去掉外层 `REMOTE_CMD="` 与闭合引号
            s = line
            if re.match(r"^\s*[A-Za-z_][A-Za-z0-9_]*=\"", s):
                s = re.sub(r"^\s*[A-Za-z_][A-Za-z0-9_]*=\"", "", s)
            s = s.replace('\\"', '"').replace("\\$", "$")
            extracted.append((idx, s))

    # B) Heredoc 块：ssh / run_hu / car / carsh ... <<'EOF' 或 <<EOF
    while i < n:
        ln = i + 1
        line = lines[i]
        if ln in marked_lines:
            i += 1
            continue
        stripped = line.strip()
        if stripped.startswith("#"):
            i += 1
            continue
        # 跳过封装函数定义行本身（如 `car() { ... }` / `carsh() { ... }`）
        if re.match(r"^(?:car|carsh|run_hu)\s*\(\)", stripped):
            i += 1
            continue

        m_hd = re.search(
            r"(?:^|[|;&$(`\s])(?:ssh|run_hu|car|carsh)\b[^\n]*<<-?\s*['\"]?([A-Za-z_][A-Za-z0-9_]*)['\"]?",
            line,
        )
        if m_hd:
            delim = m_hd.group(1)
            i += 1
            while i < n and lines[i].strip() != delim:
                extracted.append((i + 1, lines[i]))
                i += 1
            i += 1
            continue

        # B2) 管道送入 carsh 的单行/多行 `{ ... } | carsh` 或 `say/echo ... | carsh` 命令块
        if stripped.startswith("{"):
            j = i
            found_pipe_carsh = False
            while j < n and j - i < 40:
                if re.search(r"\}\s*\|\s*carsh\b", lines[j]):
                    found_pipe_carsh = True
                    break
                if j > i and lines[j].strip().startswith("{"):
                    break
                j += 1
            if found_pipe_carsh:
                for k in range(i, j + 1):
                    kln = k + 1
                    if kln in marked_lines:
                        continue
                    for m_say in re.finditer(r"(?:^|[|;&$(`\s{])(?:say|echo|printf)\s+(['\"])(.*?)\1", lines[k]):
                        seg_txt = m_say.group(2)
                        if m_say.group(1) == '"':
                            seg_txt = seg_txt.replace('\\"', '"').replace("\\$", "$")
                        extracted.append((kln, seg_txt))
                i = j + 1
                continue
        elif re.search(r"\|\s*carsh\b", line):
            for m_say in re.finditer(r"(?:^|[|;&$(`\s{])(?:say|echo|printf)\s+(['\"])(.*?)\1", line):
                seg_txt = m_say.group(2)
                if m_say.group(1) == '"':
                    seg_txt = seg_txt.replace('\\"', '"').replace("\\$", "$")
                extracted.append((ln, seg_txt))
            i += 1
            continue

        # C) 行内/多行字符串 ssh / run_hu / car ... "cmd..." 或 'cmd...'
        m_call = re.search(r"(?:^|[|;&$(`\s{])(?P<fn>ssh|run_hu|car)\b(?!\s*\(\))", line)
        if m_call:
            fn = m_call.group("fn")
            if fn == "ssh":
                m_user_host = re.search(
                    r"(?:root@|\$CAR_USER@|\$\{CAR_USER\}@)[^\s\"']+[\"']?\s+",
                    line[m_call.end() :],
                )
                search_start = (m_call.end() + m_user_host.end()) if m_user_host else m_call.end()
            else:
                search_start = m_call.end()
            tail = line[search_start:].lstrip()
            if tail and tail[0] in ('"', "'"):
                q = tail[0]
                # 收集直到匹配闭合引号（支持多行）
                buf = tail[1:]
                cur_i = i
                seg_lines = []
                closed = False
                while True:
                    # 找未转义的闭合引号
                    pos = -1
                    esc = False
                    for ci, ch in enumerate(buf):
                        if esc:
                            esc = False
                            continue
                        if ch == "\\" and q == '"':
                            esc = True
                            continue
                        if ch == q:
                            pos = ci
                            break
                    if pos >= 0:
                        seg_lines.append((cur_i + 1, buf[:pos]))
                        closed = True
                        break
                    else:
                        seg_lines.append((cur_i + 1, buf))
                        cur_i += 1
                        if cur_i >= n:
                            break
                        buf = lines[cur_i]
                if closed:
                    for sln, stxt in seg_lines:
                        if sln not in marked_lines:
                            # 忽略纯变量展开如 "$REMOTE_CMD"（已由 @qnx-remote-begin 处理）
                            if re.fullmatch(r"\s*\$[A-Za-z_][A-Za-z0-9_]*\s*", stxt):
                                continue
                            # 忽略 `car '/bin/ksh -s'` 解释器启动参数本身
                            if re.fullmatch(r"\s*/bin/(?:k)?sh(?:\s+-s)?\s*", stxt):
                                continue
                            extracted.append((sln, stxt))
                    i = cur_i + 1
                    continue
        i += 1

    return extracted


HEREDOC_START_RE = re.compile(
    r"(?<!<)<<(?!<)(-?)\s*(?:'([A-Za-z_][A-Za-z0-9_]*)'|\"([A-Za-z_][A-Za-z0-9_]*)\"|([A-Za-z_][A-Za-z0-9_]*))"
)


def find_unbraced_var_before_nonascii(lines):
    """检测宿主侧 shell 脚本中会被展开的未加花括号 `$var<非ASCII>`（macOS bash 3.2 set -u 会将后续 UTF-8 字节拼进变量名导致 unbound variable）。
    正确忽略注释、单引号字面量、反斜杠转义 `\\$` 及带引号 heredoc（`<<'EOF'` / `<<"EOF"`）。
    返回 [(lineno, var_token, next_char, line_text), ...]。
    """
    hits = []
    heredoc_delim = None
    heredoc_quoted = False
    heredoc_strip_tabs = False
    in_sq = False
    in_dq = False

    for lineno, line in enumerate(lines, 1):
        if heredoc_delim is not None:
            cmp_line = line.lstrip("\t") if heredoc_strip_tabs else line
            if cmp_line.strip() == heredoc_delim:
                heredoc_delim = None
                heredoc_quoted = False
                heredoc_strip_tabs = False
                continue
            if heredoc_quoted or "# qnx-sh-ok" in line:
                continue
            # 未加引号的 heredoc 会由宿主 bash 展开变量
            esc = False
            i = 0
            n = len(line)
            while i < n:
                ch = line[i]
                if esc:
                    esc = False
                    i += 1
                    continue
                if ch == "\\":
                    esc = True
                    i += 1
                    continue
                if ch == "$" and i + 1 < n and line[i + 1].isascii() and (line[i + 1].isalpha() or line[i + 1] == "_"):
                    j = i + 2
                    while j < n and line[j].isascii() and (line[j].isalnum() or line[j] == "_"):
                        j += 1
                    if j < n and ord(line[j]) >= 0x80:
                        hits.append((lineno, line[i:j], line[j], line.strip()))
                    i = j
                    continue
                i += 1
            continue

        skip_line = "# qnx-sh-ok" in line
        pending_hd = None
        esc = False
        i = 0
        n = len(line)
        while i < n:
            ch = line[i]
            if esc:
                esc = False
                i += 1
                continue
            if ch == "\\" and not in_sq:
                esc = True
                i += 1
                continue
            if ch == "'" and not in_dq:
                in_sq = not in_sq
                i += 1
                continue
            if ch == '"' and not in_sq:
                in_dq = not in_dq
                i += 1
                continue
            if ch == "#" and not in_sq and not in_dq:
                if i == 0 or line[i - 1].isspace() or line[i - 1] in ";|&(":
                    break
            if not in_sq and not in_dq and pending_hd is None and ch == "<":
                m_hd = HEREDOC_START_RE.match(line, i)
                if m_hd:
                    strip_tabs = m_hd.group(1) == "-"
                    if m_hd.group(2) is not None:
                        pending_hd = (m_hd.group(2), True, strip_tabs)
                    elif m_hd.group(3) is not None:
                        pending_hd = (m_hd.group(3), True, strip_tabs)
                    else:
                        pending_hd = (m_hd.group(4), False, strip_tabs)
                    i = m_hd.end()
                    continue
            if not skip_line and not in_sq and ch == "$":
                if i + 1 < n and line[i + 1].isascii() and (line[i + 1].isalpha() or line[i + 1] == "_"):
                    j = i + 2
                    while j < n and line[j].isascii() and (line[j].isalnum() or line[j] == "_"):
                        j += 1
                    if j < n and ord(line[j]) >= 0x80:
                        hits.append((lineno, line[i:j], line[j], line.strip()))
                    i = j
                    continue
            i += 1

        if not in_sq and not in_dq and pending_hd is not None:
            heredoc_delim, heredoc_quoted, heredoc_strip_tabs = pending_hd

    return hits


def check_host_script(path: str, raw: bytes, txt: str):
    """检查 Mac/Linux 宿主侧面向途锐车机的 SSH/SCP 部署与采集脚本"""
    errors = []
    lines = txt.splitlines()

    if b"\r\n" in raw:
        errors.append(f"{path}: 包含 CRLF 行尾（请改为 LF）")

    # 1) 若脚本使用 ssh/scp/"$SSH" 连车机，必须包含老 SSH RSA 算法选项
    uses_ssh = bool(HOST_SSH_CALL_RE.search(txt))
    if uses_ssh:
        if "HostKeyAlgorithms=+ssh-rsa" not in txt or "PubkeyAcceptedAlgorithms=+ssh-rsa" not in txt:
            errors.append(
                f"{path}: Mac/新版 OpenSSH 连途锐老车机缺少 "
                "HostKeyAlgorithms=+ssh-rsa / PubkeyAcceptedAlgorithms=+ssh-rsa"
            )

    # 2) 检查 scp：必须带 -O（车机无 sftp-server），且禁止直接覆盖运行中 /mnt/app/.../*.so
    scp_opts_has_O = bool(re.search(r"SCP_OPTS=[^\n]*-O\b", txt))
    for ln, line in enumerate(lines, 1):
        if "# qnx-sh-ok" in line:
            continue
        code = strip_inline_comment(line).strip()
        if not code:
            continue
        for seg in split_simple_commands(code):
            scan_seg = strip_quoted_text_for_cmd_scan(seg.strip())
            if not re.match(r"^(?:[A-Za-z_][A-Za-z0-9_]*=[^\s]*\s+)*scp(?=\s|$)", scan_seg):
                continue
            if not scp_opts_has_O and not re.search(r"\bscp\b[^\n]*\s-O\b", scan_seg):
                errors.append(
                    f"{path}:{ln}: 调用 `scp` 未带 `-O`（新版 OpenSSH 默认 SFTP，车机无 sftp-server 会失败；推荐改用 `ssh ... \"cat > ...\"`）: {seg.strip()}"
                )
            # 直接覆盖车机 /mnt/app 下运行中二进制或目录（不含 .new/.tmp/.bak/.clean）
            if re.search(r"\.so\b", seg) and re.search(r":[^\s]*(/mnt/app|\$MOD_DIR)", seg):
                if not re.search(r"\.(new|tmp|staging)\b", seg):
                    errors.append(
                        f"{path}:{ln}: 禁止直接 `scp` 覆盖车机 `/mnt/app` 运行中 `.so`/二进制（易触发 QNX Resource busy，请先传 `.new` 再 `mv -f`）: {seg.strip()}"
                    )

    # 2.5) macOS bash 3.2 兼容检查：严禁未加花括号的 $var 紧跟非 ASCII UTF-8 字符（set -u 下会触发 unbound variable）
    for ln, var_tok, nx_ch, snippet in find_unbraced_var_before_nonascii(lines):
        braced = "${" + var_tok[1:] + "}"
        errors.append(
            f"{path}:{ln}: 未加花括号的 `{var_tok}` 紧跟非 ASCII 字符 `{nx_ch}`"
            f"（macOS bash 3.2 在 `set -u` 下会报 unbound variable，请改写为 `{braced}`）: {snippet}"
        )

    # 3) 抽取远端车机执行命令并跑全套 QNX 禁令
    remote_lines = extract_remote_segments_from_host_script(lines)
    errors.extend(check_qnx_lines(path, remote_lines, is_update_script=False))

    # 4) 语法检查（按 shebang 选择 bash -n 或 sh -n）
    shell_bin = "bash" if (lines and "bash" in lines[0]) else "sh"
    rc = subprocess.run([shell_bin, "-n", path], capture_output=True, text=True)
    if rc.returncode != 0:
        errors.append(f"{path}: `{shell_bin} -n` 语法错误: {rc.stderr.strip()}")

    return errors


def check_qnx_script(path: str, raw: bytes, txt: str):
    """检查直接在途锐 QNX 6.6 车机上运行的脚本"""
    errors = []
    lines = txt.splitlines()

    if b"\r\n" in raw:
        errors.append(f"{path}: 包含 CRLF 行尾（请改为 LF）")
    if lines and lines[0].startswith("#!") and "bash" in lines[0]:
        errors.append(f"{path}:1: 车机无 bash，shebang 必须为 #!/bin/sh 或 #!/bin/ksh（当前: {lines[0]}）")

    norm_p = path.replace("\\", "/")
    is_update = "/Update/" in norm_p
    numbered = [(i + 1, line) for i, line in enumerate(lines)]
    errors.extend(check_qnx_lines(path, numbered, is_update_script=is_update))

    rc = subprocess.run(["sh", "-n", path], capture_output=True, text=True)
    if rc.returncode != 0:
        errors.append(f"{path}: `sh -n` 语法错误: {rc.stderr.strip()}")

    return errors


def detect_mode(path: str, txt: str) -> str:
    norm = path.replace("\\", "/")
    if "/USB/" in norm or norm.startswith("USB/") or "/VW_Shop" in norm:
        return "qnx"
    if HOST_SSH_CALL_RE.search(txt) and any(m in txt for m in HOST_CAR_MARKERS):
        return "host"
    return "qnx"


def collect_default_targets(repo: str):
    targets = []
    usb_dir = os.path.join(repo, "USB")
    if os.path.isdir(usb_dir):
        for root, _, fs in os.walk(usb_dir):
            for f in sorted(fs):
                if f.endswith(".sh"):
                    targets.append((os.path.join(root, f), "qnx"))
    shop_dir = os.path.join(repo, "tools", "shop-recovery")
    if os.path.isdir(shop_dir):
        for root, _, fs in os.walk(shop_dir):
            rel_sub = os.path.relpath(root, shop_dir).replace("\\", "/")
            if not rel_sub.startswith("VW_"):
                continue
            for f in sorted(fs):
                if f.endswith(".sh"):
                    targets.append((os.path.join(root, f), "qnx"))
    for host_name in ("deploy_eth.sh", "wired_update.sh"):
        host_p = os.path.join(repo, "tools", host_name)
        if os.path.isfile(host_p):
            targets.append((host_p, "host"))
    return targets


def expand_user_targets(paths, forced_mode: str):
    targets = []
    for p in paths:
        if os.path.isfile(p):
            targets.append((p, forced_mode))
        elif os.path.isdir(p):
            for root, _, fs in os.walk(p):
                for f in sorted(fs):
                    if f.endswith(".sh"):
                        targets.append((os.path.join(root, f), forced_mode))
        else:
            targets.append((p, forced_mode))
    return targets


def run_self_test() -> int:
    """内置正反例回归自测：确认所有红线必拦、合法写法 0 误报"""
    cases = [
        (
            "bad_qnx_nohup_sed_tmp_grep",
            "qnx",
            "#!/bin/sh\n"
            "nohup /mnt/app/foo >/dev/null 2>&1 &\n"
            "sed -i 's/a/b/g' /mnt/app/cfg\n"
            "grep 'foo\\|bar' /tmp/a.log\n"
            "mv /tmp/a /tmp/b\n"
            "mkdir /tmp/sub\n"
            "if mv /tmp/x /tmp/y; then :; fi\n"
            "FOO=1 mkdir -p /tmp/sub2\n"
            "{ ln -s /mnt/app/a /tmp/link; }\n"
            "wc -l /tmp/a.log\n",
            9,
        ),
        (
            "good_qnx_clean",
            "qnx",
            "#!/bin/sh\n"
            '(trap "" HUP; exec /mnt/app/foo </dev/null >/tmp/foo.log 2>&1) &\n'
            "cp /tmp/info.txt /mnt/app/info.txt.new && mv -f /mnt/app/info.txt.new /mnt/app/info.txt\n"
            "grep -E 'foo|bar' /tmp/a.log\n"
            "if command -v cksum >/dev/null 2>&1; then cksum /mnt/app/a; fi\n"
            "awk 'END{print NR}' /tmp/a.log\n",
            0,
        ),
        (
            "bad_host_nohup_bare_scp_no_rsa",
            "host",
            "#!/bin/sh\n"
            'CAR_IP="10.174.189.1"\n'
            'SSH_OPTS="-p 2012 -o StrictHostKeyChecking=no"\n'
            'scp -P 2012 ./foo.so "root@$CAR_IP:/mnt/app/eso/bin/apps/aa_wifi_mod/"\n'
            'ssh $SSH_OPTS "root@$CAR_IP" "nohup /mnt/app/foo >/dev/null 2>&1 &"\n',
            4,  # 缺 ssh-rsa + 裸 scp 缺 -O + 直接 scp 覆盖运行中 .so + 远端 nohup
        ),
        (
            "good_host_clean",
            "host",
            "#!/bin/sh\n"
            'CAR_IP="172.16.250.248"\n'
            'SSH_OPTS="-p 2012 -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa"\n'
            'echo ">>> 原子流式推送（免 scp，防 Resource busy）..."\n'
            'LOCAL_SIZE="$(wc -c < ./foo.so)"\n'
            'ssh $SSH_OPTS "root@$CAR_IP" "cat > /mnt/app/foo.so.new && mv -f /mnt/app/foo.so.new /mnt/app/foo.so" < ./foo.so\n'
            "ssh $SSH_OPTS \"root@$CAR_IP\" <<'EOF'\n"
            '(trap "" HUP; exec /mnt/app/bar </dev/null >/dev/null 2>&1) &\n'
            "EOF\n",
            0,
        ),
        (
            "bad_host_car_wrapper_remote_cmds",
            "host",
            "#!/usr/bin/env bash\n"
            'HOST="172.16.250.248"\n'
            'SSH=${WIRED_SSH:-ssh}\n'
            'OPTS=(-p 2012 -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa)\n'
            'car() { "$SSH" "${OPTS[@]}" "root@$HOST" "$@"; }\n'
            'carsh() { car \'/bin/ksh -s\'; }\n'
            'car "wc -l /tmp/a.log"\n'
            "carsh <<'EOF'\n"
            "nohup /mnt/app/foo >/dev/null 2>&1 &\n"
            "mv /tmp/a /tmp/b\n"
            "EOF\n"
            "{ say 'sed -i s/a/b/ /mnt/app/x'; } | carsh\n",
            4,  # 远端 wc + nohup + mv /tmp + piped sed -i 全部拦截
        ),
        (
            "good_host_car_wrapper_clean",
            "host",
            "#!/usr/bin/env bash\n"
            'HOST="172.16.250.248"\n'
            'SSH=${WIRED_SSH:-ssh}\n'
            'OPTS=(-p 2012 -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa)\n'
            'car() { "$SSH" "${OPTS[@]}" "root@$HOST" "$@"; }\n'
            'carsh() { car \'/bin/ksh -s\'; }\n'
            'LOCAL_BYTES=$(wc -c < ./foo.so)\n'
            'car "ls -l /mnt/app/foo.so"\n'
            "carsh <<'EOF'\n"
            "awk 'END{print NR+0}' /tmp/a.log\n"
            "EOF\n",
            0,
        ),
        (
            "bad_host_unbraced_var_nonascii",
            "host",
            "#!/usr/bin/env bash\n"
            "set -u\n"
            'OPTS=(-o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa)\n'
            'ax_bin="/tmp/axbridge"\n'
            'VER="v25.4.4"\n'
            'echo "提示：检测到本机 $ax_bin，但无免密 sudo"\n'
            "echo $VER中文后缀\n"
            "cat <<EOF\n"
            "模板 $ax_bin，未加花括号\n"
            "EOF\n",
            3,  # 双引号、裸展开、未加引号 heredoc 里的 $var<非ASCII> 全部拦截
        ),
        (
            "good_host_braced_and_quoted_nonascii",
            "host",
            "#!/usr/bin/env bash\n"
            "set -u\n"
            'OPTS=(-o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa)\n'
            'ax_bin="/tmp/axbridge"\n'
            '# 注释里写 $ax_bin，不应误报\n'
            'echo "提示：检测到本机 ${ax_bin}，安全"\n'
            "echo '单引号字面量 $ax_bin，不展开'\n"
            'echo "转义 \\$ax_bin，不展开"\n'
            'echo "$HOME/Desktop/途锐无线SSH密钥"\n'
            "cat <<'EOF'\n"
            "带引号 heredoc $ax_bin，宿主不展开\n"
            "EOF\n",
            0,
        ),
    ]
    failed = 0
    with tempfile.TemporaryDirectory(prefix="check_qnx_sh_test_") as td:
        for name, mode, content, expect_min_errs in cases:
            fp = os.path.join(td, name + ".sh")
            with open(fp, "wb") as f:
                f.write(content.encode("utf-8"))
            raw = content.encode("utf-8")
            errs = check_host_script(fp, raw, content) if mode == "host" else check_qnx_script(fp, raw, content)
            ok = (len(errs) == 0) if expect_min_errs == 0 else (len(errs) >= expect_min_errs)
            status = "PASS" if ok else "FAIL"
            print(f"  [{status}] {name}: got {len(errs)} errors (expected {expect_min_errs})")
            if not ok:
                failed += 1
                for e in errs:
                    print("      ", e)
    if failed:
        print(f"SELF-TEST FAILED ({failed} cases)")
        return 1
    print(f"SELF-TEST PASSED ({len(cases)} cases)")
    return 0


def main():
    ap = argparse.ArgumentParser(description="途锐 MH2p (QNX 6.6) 车机与宿主 SSH 脚本静态红线检查")
    ap.add_argument("paths", nargs="*", help="待扫描脚本或目录（留空则扫描本仓库全部车机与推车脚本）")
    ap.add_argument("--mode", choices=("auto", "qnx", "host"), default="auto", help="脚本分类模式（默认 auto）")
    ap.add_argument("--self-test", action="store_true", help="运行内置正反例回归自测")
    args = ap.parse_args()

    if args.self_test:
        sys.exit(run_self_test())

    repo = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    targets = expand_user_targets(args.paths, args.mode) if args.paths else collect_default_targets(repo)
    if not targets:
        print("QNX SH CHECK FAILED: no shell scripts found")
        sys.exit(1)

    all_errors = []
    checked = 0
    for p, mode_spec in targets:
        if not os.path.isfile(p):
            all_errors.append(f"{p}: file not found")
            continue
        raw = open(p, "rb").read()
        txt = raw.decode("utf-8", errors="replace")
        mode = detect_mode(p, txt) if mode_spec == "auto" else mode_spec
        errs = check_host_script(p, raw, txt) if mode == "host" else check_qnx_script(p, raw, txt)
        checked += 1
        all_errors.extend(errs)

    if all_errors:
        print("QNX SH CHECK FAILED:")
        for e in all_errors:
            print("  -", e)
        sys.exit(1)
    print(f"QNX SH CHECK PASSED ({checked} scripts verified)")


if __name__ == "__main__":
    main()
