# `tools/test-packs` — 社区排障与测试包迁移说明

> **自 `v24.3.3` 起，仓库主干不再存放 `.zip` 测试包归档**，避免二进制压缩包持续膨胀 Git 体积。
>
> - **正式安装包与离线 OTA 升级包**：请前往 [GitHub Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 下载。
> - **社区定向测试包（Pre-release）**：全部改由 GitHub Releases 的 Pre-release 通道发布并附 `SHA256SUMS.txt` 校验文件。
> - **商业改装旧包只读摸底 / 变体 A 恢复源码**：保留在 [`tools/shop-recovery/`](../shop-recovery/) 目录内，可直接查看源码与运行沙盒测试。
