#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
途锐 Siri / Apple HomeKit 控车 — 3 份精简、可匿名签名导入 iPhone 的原生中文快捷指令生成器。

输出到：
  1. src/voice-climate/shortcuts/（中文名，供直接 AirDrop / Release 打包或构建脚本嵌入 JAR）
  2. 可选同步至 resources/shortcuts/（ASCII 副本，随 VWVoiceClimate.jar 打包供 :6001 / :8080 内网一键下载）

包含 3 份快捷指令：
  1. 查车况.shortcut
     - 喊 3 个字免二次对话，直接 POST JSON http://touareg.local:6001/voice {"q":"车况"}
     - 一步朗读胎压/保养/机油液位/门窗后备箱并显示通知
  2. 途锐控车.shortcut（原「途锐全车AI控车」改短顺口名，旧快捷指令仍完全兼容）
     - 听写/输入一句话（支持一句多控） -> POST JSON http://touareg.local:6001/voice
     - 朗读中文执行结果并显示通知
  3. 途锐下车查车快照.shortcut
     - GET http://touareg.local:6001/snapshot + 获取当前位置
     - 读取车机拼好的 summary 与 forgetAlert（车窗/天窗/车门/后备箱只读未关提醒）
     - 保存至本机「途锐离车快照.txt」，若存在未关项则弹出带声音的「⚠️ 途锐忘关提醒！」强提醒，否则静默通知
     - 可绑定「自动化 -> 断开 CarPlay 时（立即运行）」自动执行
"""

import os
import plistlib
import shutil
import subprocess
import uuid

OBJ_REPL = "\ufffc"
# 使用车机 mDNS 域名 touareg.local，自动兼容无线 bcm0(10.174.189.1) 与有线 CarPlay(169.254.x.y)
CAR_HOST = "touareg.local"


def new_uuid():
    return str(uuid.uuid4()).upper()


def token_string(parts):
    text_chunks = []
    attachments = {}
    pos = 0
    for p in parts:
        if isinstance(p, str):
            text_chunks.append(p)
            pos += len(p)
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


def dict_field_item(key, value_token_str):
    return {
        "WFItemType": 0,  # Text
        "WFKey": token_string([key]),
        "WFValue": value_token_str,
    }


def wrap_workflow(actions, glyph=59446, color=463140863):
    return {
        "WFWorkflowClientVersion": "2605.0.5",
        "WFWorkflowMinimumClientVersion": 900,
        "WFWorkflowMinimumClientVersionString": "900",
        "WFWorkflowHasOutputFallback": False,
        "WFWorkflowHasShortcutInputVariables": False,
        "WFWorkflowIcon": {
            "WFWorkflowIconGlyphNumber": glyph,
            "WFWorkflowIconStartColor": color,
        },
        "WFWorkflowImportQuestions": [],
        "WFWorkflowInputContentItemClasses": ["WFStringContentItem"],
        "WFWorkflowOutputContentItemClasses": [],
        "WFWorkflowTypes": ["NCWidget", "WatchKit"],
        "WFWorkflowActions": actions,
    }


def build_direct(command, title, out_name, host=CAR_HOST, port=6001):
    """一句直达：喊快捷指令的名字即执行固定命令，免二次对话。"""
    u_http = new_uuid()
    result = action_output(u_http, out_name)
    actions = [
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.downloadurl",
            "WFWorkflowActionParameters": {
                "UUID": u_http,
                "CustomOutputName": out_name,
                "WFURL": f"http://{host}:{port}/voice",
                "WFHTTPMethod": "POST",
                "WFHTTPBodyType": "JSON",
                "WFJSONValues": {
                    "WFSerializationType": "WFDictionaryFieldValue",
                    "Value": {"WFDictionaryFieldValueItems": [dict_field_item("q", token_string([command]))]},
                },
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.speaktext",
            "WFWorkflowActionParameters": {"UUID": new_uuid(), "WFText": token_string([result])},
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.notification",
            "WFWorkflowActionParameters": {
                "UUID": new_uuid(),
                "WFNotificationActionTitle": title,
                "WFNotificationActionBody": token_string([result]),
                "WFNotificationActionSound": False,
            },
        },
    ]
    return wrap_workflow(actions, glyph=59771, color=4274264319)


def build_check_car(host=CAR_HOST, port=6001):
    """1. 查车况.shortcut（喊 3 字一步直达：固定发 {"q":"车况"}，免二次对话）"""
    return build_direct("车况", "途锐查车况", "车况播报", host, port)


# 一句直达口令：名字就是车主说的话。“家庭”里没有“档”，也不认识“前玻璃除雾”这个别名。
DIRECT_COMMANDS = {
    "座椅加热一档": "主驾座椅加热一档",
    "座椅加热二档": "主驾座椅加热二档",
    "座椅加热三档": "主驾座椅加热三档",
    "座椅通风一档": "主驾座椅通风一档",
    "座椅通风二档": "主驾座椅通风二档",
    "座椅通风三档": "主驾座椅通风三档",
    "开前玻璃除雾": "打开前挡除雾",
}


def build_ai_voice_control(host=CAR_HOST, port=6001):
    """2. 途锐控车.shortcut（原「途锐全车AI控车」改短顺口名）"""
    u_ask = new_uuid()
    u_http = new_uuid()
    u_speak = new_uuid()
    u_notify = new_uuid()

    actions = [
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.ask",
            "WFWorkflowActionParameters": {
                "UUID": u_ask,
                "CustomOutputName": "语音指令",
                "WFAskActionPrompt": "请说控车指令（支持一句多控）",
                "WFInputType": "Text",
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.downloadurl",
            "WFWorkflowActionParameters": {
                "UUID": u_http,
                "CustomOutputName": "执行结果",
                "WFURL": f"http://{host}:{port}/voice",
                "WFHTTPMethod": "POST",
                "WFHTTPBodyType": "JSON",
                "WFJSONValues": {
                    "WFSerializationType": "WFDictionaryFieldValue",
                    "Value": {
                        "WFDictionaryFieldValueItems": [
                            dict_field_item("q", token_string([action_output(u_ask, "语音指令")])),
                        ]
                    },
                },
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.speaktext",
            "WFWorkflowActionParameters": {
                "UUID": u_speak,
                "WFText": token_string([action_output(u_http, "执行结果")]),
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.notification",
            "WFWorkflowActionParameters": {
                "UUID": u_notify,
                "WFNotificationActionTitle": "途锐控车",
                "WFNotificationActionBody": token_string([action_output(u_http, "执行结果")]),
                "WFNotificationActionSound": False,
            },
        },
    ]
    return wrap_workflow(actions, glyph=59822, color=463140863)


def get_dict_val_action(uid, out_name, dict_uid, dict_name, key):
    return {
        "WFWorkflowActionIdentifier": "is.workflow.actions.getvalueforkey",
        "WFWorkflowActionParameters": {
            "UUID": uid,
            "CustomOutputName": out_name,
            "WFDictionaryKey": key,
            "WFInput": {
                "WFSerializationType": "WFTextTokenAttachment",
                "Value": action_output(dict_uid, dict_name),
            },
        },
    }


def build_parked_snapshot(host=CAR_HOST, port=6001):
    """2. 途锐下车查车快照.shortcut（薄壳版 + 车窗/天窗/车门/后备箱未关强提醒）"""
    u_http = new_uuid()
    u_dict = new_uuid()
    u_sum = new_uuid()
    u_alert = new_uuid()
    u_loc = new_uuid()
    u_date = new_uuid()
    u_txt = new_uuid()
    u_save = new_uuid()
    u_if_grp = new_uuid()
    u_notify_warn = new_uuid()
    u_notify_ok = new_uuid()

    actions = [
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.downloadurl",
            "WFWorkflowActionParameters": {
                "UUID": u_http,
                "CustomOutputName": "车况响应",
                "WFURL": f"http://{host}:{port}/snapshot",
                "WFHTTPMethod": "GET",
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.detect.dictionary",
            "WFWorkflowActionParameters": {
                "UUID": u_dict,
                "CustomOutputName": "快照字典",
                "WFInput": {
                    "WFSerializationType": "WFTextTokenAttachment",
                    "Value": action_output(u_http, "车况响应"),
                },
            },
        },
        get_dict_val_action(u_sum, "车况摘要", u_dict, "快照字典", "summary"),
        get_dict_val_action(u_alert, "忘关提醒", u_dict, "快照字典", "forgetAlert"),
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.getcurrentlocation",
            "WFWorkflowActionParameters": {
                "UUID": u_loc,
                "CustomOutputName": "停车位置",
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.date",
            "WFWorkflowActionParameters": {
                "UUID": u_date,
                "CustomOutputName": "记录时间",
                "WFDateActionMode": "Current Date",
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.gettext",
            "WFWorkflowActionParameters": {
                "UUID": u_txt,
                "CustomOutputName": "离车快照报告",
                "WFTextActionText": token_string([
                    "【途锐下车车况快照】\n时间：",
                    action_output(u_date, "记录时间"),
                    "\n",
                    action_output(u_sum, "车况摘要"),
                    "\n停车位置：",
                    action_output(u_loc, "停车位置"),
                ]),
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.documentpicker.save",
            "WFWorkflowActionParameters": {
                "UUID": u_save,
                "WFAskWhereToSave": False,
                "WFFileDestinationPath": "途锐离车快照.txt",
                "WFSaveFileOverwrite": True,
                "WFInput": {
                    "WFSerializationType": "WFTextTokenAttachment",
                    "Value": action_output(u_txt, "离车快照报告"),
                },
            },
        },
        # 若忘关提醒包含「未关」（车窗/天窗/车门/后备箱任一未关），弹出响铃强提醒；否则静默保存通知
        # 注意：必须通过 WFCoercionVariableAggrandizement 将词典值显式强转为 WFStringContentItem，
        # 否则 iOS Shortcuts 对无类型词典值不认字符串包含条件 WFCondition=99！
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.conditional",
            "WFWorkflowActionParameters": {
                "GroupingIdentifier": u_if_grp,
                "WFControlFlowMode": 0,
                "WFCondition": 99,  # Contains
                "WFConditionalActionString": "未关",
                "WFInput": {
                    "Type": "Variable",
                    "Variable": {
                        "WFSerializationType": "WFTextTokenAttachment",
                        "Value": action_output(
                            u_alert,
                            "忘关提醒",
                            aggrandizements=[
                                {
                                    "Type": "WFCoercionVariableAggrandizement",
                                    "CoercionItemClass": "WFStringContentItem",
                                }
                            ],
                        ),
                    },
                },
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.notification",
            "WFWorkflowActionParameters": {
                "UUID": u_notify_warn,
                "WFNotificationActionTitle": "⚠️ 途锐忘关提醒！",
                "WFNotificationActionBody": token_string([action_output(u_txt, "离车快照报告")]),
                "WFNotificationActionSound": True,
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.conditional",
            "WFWorkflowActionParameters": {
                "GroupingIdentifier": u_if_grp,
                "WFControlFlowMode": 1,
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.notification",
            "WFWorkflowActionParameters": {
                "UUID": u_notify_ok,
                "WFNotificationActionTitle": "途锐下车车况已保存",
                "WFNotificationActionBody": token_string([action_output(u_txt, "离车快照报告")]),
                "WFNotificationActionSound": False,
            },
        },
        {
            "WFWorkflowActionIdentifier": "is.workflow.actions.conditional",
            "WFWorkflowActionParameters": {
                "GroupingIdentifier": u_if_grp,
                "WFControlFlowMode": 2,
            },
        },
    ]
    return wrap_workflow(actions, glyph=59722, color=4282601983)


def emit_and_sign(name, wf, out_dirs):
    primary_dir = out_dirs[0]
    os.makedirs(primary_dir, exist_ok=True)
    unsigned_path = os.path.join(primary_dir, f".unsigned_{name}")
    signed_path = os.path.join(primary_dir, name)
    try:
        with open(unsigned_path, "wb") as f:
            plistlib.dump(wf, f, fmt=plistlib.FMT_BINARY)
        # 1. 使用 plutil -lint 严格校验 plist 合法性
        lint = subprocess.run(["plutil", "-lint", unsigned_path], capture_output=True, text=True)
        if lint.returncode != 0:
            raise RuntimeError(f"plutil -lint 失败 ({name}): {lint.stdout} {lint.stderr}")
        # 2. 使用 macOS 原生 shortcuts sign 签名（AirDrop 可直接导入）
        sign = subprocess.run(
            ["shortcuts", "sign", "-m", "anyone", "-i", unsigned_path, "-o", signed_path],
            capture_output=True,
            text=True,
        )
        if sign.returncode != 0:
            raise RuntimeError(f"shortcuts sign 失败 ({name}): {sign.stderr.strip()}")
        os.chmod(signed_path, 0o644)
    finally:
        if os.path.exists(unsigned_path):
            os.remove(unsigned_path)

    size = os.path.getsize(signed_path)
    for extra_dir in out_dirs[1:]:
        os.makedirs(extra_dir, exist_ok=True)
        shutil.copy2(signed_path, os.path.join(extra_dir, name))
    print(f"OK [plutil -lint PASS + signed]: {name} ({size} bytes) -> {', '.join(out_dirs)}")


def main():
    root = os.path.dirname(os.path.abspath(__file__))
    out_dir = os.path.join(root, "shortcuts")
    out_dirs = [out_dir]
    emit_and_sign("查车况.shortcut", build_check_car(), out_dirs)
    emit_and_sign("途锐控车.shortcut", build_ai_voice_control(), out_dirs)
    emit_and_sign("途锐下车查车快照.shortcut", build_parked_snapshot(), out_dirs)
    for name, command in DIRECT_COMMANDS.items():
        emit_and_sign(f"{name}.shortcut", build_direct(command, "途锐控车", "执行结果"), out_dirs)
    print(f"OK [signed shortcuts ready]: {out_dir}")


if __name__ == "__main__":
    main()
