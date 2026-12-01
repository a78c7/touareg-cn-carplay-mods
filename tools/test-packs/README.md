# `tools/test-packs` — 社区排障与测试专用下载包

> **说明**：本目录仅存放供 GitHub Issue / Discussion 排障与实车定向测试直接下载的小体积测试包（不含大众原厂文件、不含大体积二进制）。  
> **原厂正常车辆无需下载本目录任何文件**，请前往 [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 下载正式安装包。

| 文件名 | 性质 | 对应源码 | 适用场景 |
| :--- | :---: | :--- | :--- |
| [`VW_WiFi_Dev_bcm2_ctrl_test2.zip`](VW_WiFi_Dev_bcm2_ctrl_test2.zip) | **无损增量测试包 (`v24.3.2-test1`，推荐)** | [`src/touareg_netd/touareg_netd.c`](../../src/touareg_netd/touareg_netd.c) / [`Persist/install.sh`](../../USB/未选模块/VW_WiFi_Dev/Persist/install.sh) | 在 `v24.3.2` 零杀进程 `wpa_ctrl` + `AP_SCAN 1` 基础上新增：**自动解除原厂 `filter_ssids`/`freq_list` 频段限制、核验 `GET_NETWORK ssid` 并自动引号 ASCII 回退、补全 WPA2 `proto`/`pairwise`/`ieee80211w=0`、零隐私读取原厂 `wpa_supplicant.conf` 非敏感全局参数，以及 `ATTACH` 抓 1.8s 实时脱敏 `CTRL-EVENT` 拒连事件**（100% 保留既有 `web.pin` / `wpa.conf` / SSH 密钥，Discussion #19） |
| [`VW_WiFi_Dev_bcm2_ctrl_test.zip`](VW_WiFi_Dev_bcm2_ctrl_test.zip) | **无损增量测试包 (`v24.3.1-test1`，旧版)** | [`src/touareg_netd/touareg_netd.c`](../../src/touareg_netd/touareg_netd.c) / [`Persist/install.sh`](../../USB/未选模块/VW_WiFi_Dev/Persist/install.sh) | 早期零杀进程 `wpa_ctrl` 首版验证包（已证实零断 CarPlay，请改用上方 `test2`） |
| [`VW_ShopBypassA_P2838.zip`](VW_ShopBypassA_P2838.zip) | **变体 A 绕过** | [`tools/shop-recovery/VW_ShopBypassA`](../shop-recovery/VW_ShopBypassA/Update/install.sh) | 针对变体 A（109B `servicemgrmibhigh` 被底层定时还原、但 `servicemgrmibhigh0` 与 `dio_manager` 均为纯原厂 ELF，#10/#17）的安全绕过包（严格拒绝变体 B，原子留存 `servicemgrmibhigh0.real`） |
| [`VW_ShopBypassARollback_P2838.zip`](VW_ShopBypassARollback_P2838.zip) | **变体 A 回滚** | [`tools/shop-recovery/VW_ShopBypassARollback`](../shop-recovery/VW_ShopBypassARollback/Update/install.sh) | `VW_ShopBypassA` 配套一键回滚包：原子还原原厂 `servicemgrmibhigh0`，恢复标准 U 盘刷机兼容 |
| [`VW_ShopAudit_v4_readonly.zip`](VW_ShopAudit_v4_readonly.zip) | **严格只读（推荐）** | [`tools/shop-recovery/VW_ShopAudit`](../shop-recovery/VW_ShopAudit/Update/install.sh) | 商业改装旧包极速深度只读摸底 v4：在 v3 基础上展开排查 `/mnt/system/etc/autorunner/`、`/mnt/app/etc/scripts/`、`/mnt/ota/.boot/`、`/mnt/persist_new/`、`/mnt/misc1/`、`/mnt/app/eso/hmi/lsd/jars/` 及 `/mnt/app/{bin,sbin,armle}` 非原厂时间戳文件，自动脱敏 |
| [`VW_ShopAudit_v3_readonly.zip`](VW_ShopAudit_v3_readonly.zip) | **严格只读（旧版）** | [`tools/shop-recovery/VW_ShopAudit`](../shop-recovery/VW_ShopAudit/Update/install.sh) | 历史版本（已提速防超时，v4 补充展开了 `autorunner` 与 `/mnt/app/etc/scripts`） |
| [`VW_ShopAudit_v2_readonly.zip`](VW_ShopAudit_v2_readonly.zip) | **严格只读（旧版）** | [`tools/shop-recovery/VW_ShopAudit`](../shop-recovery/VW_ShopAudit/Update/install.sh) | 历史版本（慢盘上可能因扫描超时缺 `03/04/REPORT.txt`，请改用上方 `v4`） |
