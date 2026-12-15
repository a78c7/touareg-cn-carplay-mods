# MH2p SD ModKit
Free ModKit that allows for modifying the MH2p unit used in some Volkswagen AG vehicles using only an SD card.
## License
 - This file is part of MH2p_SD_ModKit, licensed under CC BY-NC-SA 4.0.
 - https://creativecommons.org/licenses/by-nc-sa/4.0/
 - See `docs/licenses/CC-BY-NC-SA-4.0.md` in this repository (or `LICENSES/CC-BY-NC-SA-4.0.md` in release zip) for full license text.
 - NOT FOR COMMERCIAL USE
## Notes
Logs from mods install/uninstall will appear in this folder.

## 如何核对结果

用电脑打开对应的 `模块名.log`，找到这次安装或卸载的 `Start`，往下查看实际输出。外层脚本不检查模块退出码，出现 `Done` 仍可能失败。重点看 `ERROR`、`abort`、`SKIP` 及复制、写入失败的提示。请停车核对功能，日志为空或结果不一致时保留原盘，避免反复重刷。

新版手机控制台在「设置」首行下载诊断包，v25.3 在「设置 → 高级与排障」，更早版本查看「日志」。

**请勿把原始日志、行车记录、车辆备份、口令、私钥或整个 U 盘发给 AI、群聊或公开仓库。** 即使文件名含 `sanitized`，也要在电脑上检查，去掉姓名、车架号、路名、位置、网络名称和语音原文。只分享与问题相关的几行。
