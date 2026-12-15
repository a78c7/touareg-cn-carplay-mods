#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
途锐 MH2p 手机一键在线升级（正式版 / 测试版双通道）iPhone 快捷指令生成器。

生成并匿名签名：
  tools/shortcuts/途锐一键在线升级.shortcut

仅生成工作流结构。需要签名时由授权的 macOS 维护者显式使用 --sign。
车机状态、选包和写入只走固定车机地址。公网请求不传口令、车况或本车版本。
"""

import argparse
import hashlib
from pathlib import Path
import tempfile
import plistlib
import subprocess
import uuid

OBJ_REPL = "\ufffc"
CAR = "http://touareg.local:8080"
REPO = "a78c7/touareg-cn-carplay-mods"
SOURCES = {
    "GitHub": f"https://raw.githubusercontent.com/{REPO}/ota-channels/",
    "CNB": f"https://cnb.cool/{REPO}/-/git/raw/ota-channels/",
}


def new_uuid():
    return str(uuid.uuid4()).upper()


def token_string(parts):
    text_chunks = []
    attachments = {}
    pos = 0
    for p in parts:
        if isinstance(p, str):
            text_chunks.append(p)
            pos += len(p.encode("utf-16-le")) // 2  # NSRange 按 UTF-16 计数
        else:
            text_chunks.append(OBJ_REPL)
            attachments[f"{{{pos}, 1}}"] = p
            pos += 1
    return {
        "WFSerializationType": "WFTextTokenString",
        "Value": {
            "string": "".join(text_chunks),
            "attachmentsByRange": attachments,
        },
    }


def action_output(uid, name, aggrandizements=None):
    v = {"Type": "ActionOutput", "OutputUUID": uid, "OutputName": name}
    if aggrandizements:
        v["Aggrandizements"] = aggrandizements
    return v


def var_ref(var_name, aggrandizements=None):
    v = {"Type": "Variable", "VariableName": var_name}
    if aggrandizements:
        v["Aggrandizements"] = aggrandizements
    return v


def token_attach(val):
    return {
        "WFSerializationType": "WFTextTokenAttachment",
        "Value": val,
    }


def dict_field_item(key, value_token_str):
    return {
        "WFItemType": 0,  # Text
        "WFKey": token_string([key]),
        "WFValue": value_token_str,
    }


def dict_field_value(items):
    return {
        "WFSerializationType": "WFDictionaryFieldValue",
        "Value": {"WFDictionaryFieldValueItems": items},
    }


def get_dict_val_action(uid, out_name, dict_src, key):
    return {
        "WFWorkflowActionIdentifier": "is.workflow.actions.getvalueforkey",
        "WFWorkflowActionParameters": {
            "UUID": uid,
            "CustomOutputName": out_name,
            "WFDictionaryKey": key,
            "WFInput": token_attach(dict_src),
        },
    }


def build_ota_upgrade_workflow():
    actions = []

    def add(kind, **params):
        actions.append({"WFWorkflowActionIdentifier": "is.workflow.actions." + kind,
                        "WFWorkflowActionParameters": params})

    def output(kind, name, **params):
        uid = new_uuid()
        add(kind, UUID=uid, CustomOutputName=name, **params)
        return action_output(uid, name)

    def field(source, key, name):
        uid = new_uuid()
        actions.append(get_dict_val_action(uid, name, source, key))
        return action_output(uid, name)

    def assign(name, value):
        if isinstance(value, str):
            value = output("gettext", name, WFTextActionText=value)
        add("setvariable", WFVariableName=name, WFInput=token_attach(value))

    def branch(group, mode, kind="conditional", **params):
        add(kind, GroupingIdentifier=group, WFControlFlowMode=mode, **params)

    def condition(value, expected, comparator=4):
        """Coerce JSON booleans to 1/0 and compare values, never substrings of JSON."""
        group = new_uuid()
        numeric = isinstance(expected, int)
        compare = {"WFNumberValue": expected} if numeric else {"WFConditionalActionString": expected}
        coerced = dict(value, Aggrandizements=[{
            "Type": "WFCoercionVariableAggrandizement",
            "CoercionItemClass": "WFNumberContentItem" if numeric else "WFStringContentItem",
        }])
        branch(group, 0, WFCondition=comparator if expected is not None else 101,
               WFInput={"Type": "Variable", "Variable": token_attach(coerced)},
               **(compare if expected is not None else {}))
        return group

    def message(title, *parts):
        add("alert", WFAlertActionTitle=title, WFAlertActionMessage=token_string(parts),
            WFAlertActionCancelButtonShown=False)

    def require(value, expected, *failure, comparator=4):
        group = condition(value, expected, comparator)
        branch(group, 1)
        message("已停止，未继续安装", *failure)
        add("exit")
        branch(group, 2)

    def menu(prompt, choices):
        group = new_uuid()
        branch(group, 0, "choosefrommenu", WFMenuPrompt=token_string(prompt),
               WFMenuItems=list(choices))
        for label, action in choices.items():
            branch(group, 1, "choosefrommenu", WFMenuItemTitle=label)
            action()
        branch(group, 2, "choosefrommenu")

    def car(endpoint, version=None, package=None, body=None):
        # Only this helper attaches PIN. External URLs are assembled separately.
        headers = [dict_field_item("X-Pin", token_string([pin]))]
        params = {"WFURL": CAR + endpoint, "ShowHeaders": True, "WFHTTPMethod": "GET"}
        if version:
            headers.extend([dict_field_item("X-OTA-Version", token_string([version])),
                            dict_field_item("X-OTA-Package", token_string([package]))])
        if body:
            headers.extend([dict_field_item(key, token_string([val])) for key, val in (
                ("X-Requested-With", "touareg-webui"), ("Content-Type", "application/octet-stream"),
                ("X-Confirm-Parked", "1"))])
            params.update(WFHTTPMethod="POST", WFHTTPBodyType="File", WFRequestVariable=token_attach(body))
        response = output("downloadurl", "车机响应", WFHTTPHeaders=dict_field_value(headers), **params)
        obj = output("detect.dictionary", "车机结果", WFInput=token_attach(response))
        ok = field(obj, "ok", "车机已确认")
        failed = condition(ok, 1)
        branch(failed, 1)
        detail = field(obj, "msg", "车机提示")
        message("未确认安装成功" if body else "检查已停止", detail,
                "\n请在车机控制台核对状态，勿反复提交。" if body else "\n请检查连接、口令及车机版本。")
        add("exit")
        branch(failed, 2)
        return obj

    # No import-time secrets. The user can stop before any network request.
    def choose(channel, source):
        assign("CHANNEL", channel)
        assign("SOURCE", source)

    menu(["请停车挂 P 挡，连接 CarPlay。默认推荐正式版。\n若下载失败，请重运行并改选备用线路。"], {
        "正式版 · GitHub（推荐）": lambda: choose("stable", "GitHub"),
        "正式版 · CNB 备用": lambda: choose("stable", "CNB"),
        "测试版 · GitHub": lambda: choose("beta", "GitHub"),
        "测试版 · CNB 备用": lambda: choose("beta", "CNB"),
        "取消": lambda: add("exit"),
    })
    pin = output("ask", "管理口令", WFInputType="Text",
                 WFAskActionPrompt="输入本车 8080 控制台管理口令，仅本次使用。")
    status = car("/api/status")
    current = field(status, "ota_ver", "车上版本")
    assign("CURRENT", current)
    missing = condition(current, None)
    assign("CURRENT", field(status, "version", "控制台版本"))
    branch(missing, 2)
    require(field(status, "ota_protocol", "升级协议"), 2,
            "车上版本 ", var_ref("CURRENT"),
            "。请先在控制台手动上传不含控车的兼容包，停车重启后再检查。")

    def download(name, save_to):
        # Fixed roots even when the manifest has been altered. No forwarded headers.
        test = condition(var_ref("SOURCE"), "GitHub")
        for i, root in enumerate(SOURCES.values()):
            if i:
                branch(test, 1)
            data = output("downloadurl", save_to, WFHTTPMethod="GET", WFURL=token_string([root, name]))
            assign(save_to, data)
        branch(test, 2)

    download("ota_channels.json", "MANIFEST")
    catalog = output("detect.dictionary", "更新清单", WFInput=token_attach(var_ref("MANIFEST")))
    require(field(catalog, "schema", "格式"), 2, "清单格式不支持，请换线路重试。")
    require(field(catalog, "repo", "来源"), REPO, "清单来源错误，请停止安装。")
    release = field(catalog, token_string([var_ref("CHANNEL")]), "通道")
    target = field(release, "version", "目标版本")
    title = field(release, "channel_label", "发布通道")
    summary = field(release, "summary", "更新说明")
    voice = field(release, "plus_available", "是否提供含控车版本")
    assign("OFFER", "base")
    available = condition(voice, 1)
    assign("OFFER", "plus")
    branch(available, 2)
    # The authenticated planner checks both installed voice files, restart state,
    # same-version repairs and downgrades. Only its answer chooses the actual TAR.
    plan = car("/api/ota/plan", target, var_ref("OFFER"))
    package = field(plan, "package", "适用包型")
    notice = field(plan, "msg", "适用说明")
    use_plus = condition(package, "plus")
    require(voice, 1, "当前线路缺少含控车版本，请换线路再检查。")
    inventory = field(status, "ota_components", "车机已安装模块")
    lines = output("text.combine", "模块列表", WFTextSeparator="New Lines", WFInput=token_attach(inventory))
    installed = output("gettext", "已安装项", WFTextActionText=token_string(["\n", lines, "\n"]))
    for component in ("VWVoiceClimate.jar", "vw_homekit"):
        require(installed, "\n" + component + "\n", "控车组件不完整，请到控制台核对。", comparator=99)
    assign("META", field(release, "plus", "含控车版"))
    assign("PREFIX", "touareg-ota-plus-")
    branch(use_plus, 1)
    require(package, "base", "车机无法确认升级包类型，请在控制台核对。")
    assign("META", release)
    assign("PREFIX", "touareg-ota-")
    branch(use_plus, 2)
    filename = output("gettext", "升级包名", WFTextActionText=token_string([var_ref("PREFIX"), target, ".tar"]))
    require(field(var_ref("META"), "asset_name", "附件名"), token_string([filename]),
            "清单附件名与目标版本不符，请换线路重试。")
    components = field(var_ref("META"), "components", "适用功能")
    size = field(var_ref("META"), "size_mb", "文件大小")
    menu(["当前 ", var_ref("CURRENT"), "\n目标 ", title, "\n", summary,
          "\n\n只更新已安装的功能\n", components, "\n", notice, "\n下载大小 ", size], {
        "取消": lambda: add("exit"),
        "下载升级包": lambda: download(filename, "OTA_TAR"),
    })

    def install():
        result = car("/api/ota/upload", target, package, var_ref("OTA_TAR"))
        message("车机已确认写入", field(result, "msg", "安装结果"),
                "\n请保持停车，在控制台手动重启并检查版本。")

    menu(["即将写入 ", target, "。请确认已挂 P 挡停稳并保持供电。安装后不会自动重启。"], {
        "暂不安装": lambda: add("exit"),
        "确认已挂 P 挡停稳，上传并安装": install,
    })
    return {
        "WFWorkflowClientVersion": "2605.0.5",
        "WFWorkflowMinimumClientVersion": 900,
        "WFWorkflowMinimumClientVersionString": "900",
        "WFWorkflowHasOutputFallback": False,
        "WFWorkflowHasShortcutInputVariables": False,
        "WFWorkflowIcon": {"WFWorkflowIconGlyphNumber": 59729, "WFWorkflowIconStartColor": 463140863},
        "WFWorkflowImportQuestions": [],
        "WFWorkflowInputContentItemClasses": [],
        "WFWorkflowOutputContentItemClasses": [],
        "WFWorkflowTypes": [],
        "WFWorkflowActions": actions,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--unsigned", type=Path, help="Write an inspectable plist only")
    mode.add_argument("--sign", action="store_true", help="Use macOS Shortcuts signing service")
    args = parser.parse_args()
    payload = plistlib.dumps(build_ota_upgrade_workflow(), fmt=plistlib.FMT_BINARY)
    if args.unsigned:
        args.unsigned.write_bytes(payload)
        return
    dest = Path(__file__).resolve().with_name("途锐一键在线升级.shortcut")
    with tempfile.TemporaryDirectory() as d:
        source = Path(d) / "workflow.plist"
        signed = Path(d) / dest.name
        source.write_bytes(payload)
        subprocess.run(["plutil", "-lint", str(source)], check=True)
        subprocess.run(["shortcuts", "sign", "-m", "anyone", "-i", str(source), "-o", str(signed)], check=True)
        result = signed.read_bytes()
        if not result.startswith(b"AEA1"):
            raise ValueError("no signed shortcut generated")
        dest.write_bytes(result)
        # Bind this local product to the current generator. Older workflows could request a reboot.
        dest.with_suffix(".sha256").write_text(
            hashlib.sha256(Path(__file__).read_bytes()).hexdigest() + " " +
            hashlib.sha256(result).hexdigest() + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
