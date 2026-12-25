# 先在电脑上选择功能

首次解压后，功能都在 `未选模块/`。**请勿手动把模块拖进这里。** 即使没选功能或只放体检模块，只要启用了刷机入口，底座仍可能写入车机启动文件。

1. 在空白 FAT32 盘根目录完整解压发布包，保留 `smartphone_env.awk`、`__PendingData` 和 `__PendingMeta`。不要覆盖解压到旧盘。
2. 双击根目录的「改装设置（Windows）.exe」或「改装设置（Mac）.command」，至少选择一项安装或卸载，点击「保存到 U 盘」。程序会整理模块，自检通过后启用 `Data` 和 `Meta`。
3. 确认保存成功并安全弹出后再插车。出现目录混用、自检失败或中断，先保留原盘，勿插车重试。行车记录盘的 `_Data` 和 `_Meta` 由「改装设置」管理，退出记录模式后要重新保存。

`zz_BootGuard` 是刷机保险，请保留，也不要改名。它排在所有模块之后，在底座替换开机程序之前试写两份备份；空间不够或备份不完整就让底座停手，原车开机程序不动，并在 U 盘 `Logs/_STOP_boot_entry_not_changed.txt` 写明原因。

安装后请看 [Logs 的核对方法](../Logs/README.md)。外层 `Done` 无法证明每个模块成功。请勿把整个 U 盘、密钥、口令、备份或原始日志发给他人或 AI。

---

*Original ModKit Notice (CC BY-NC-SA 4.0, LawPaul):*  
`Extract mod folders into this folder.`
