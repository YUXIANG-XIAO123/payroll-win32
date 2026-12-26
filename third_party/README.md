# 第三方源码

## sqlite

- 文件：`sqlite3.c`、`sqlite3.h`（SQLite amalgamation，M2 阶段引入；备选为 Windows SDK `winsqlite3`）
- 版本：3.4x 系列（引入时在 `third_party/sqlite/VERSION.txt` 记录确切版本号与下载时间）
- 许可：Public Domain
- 编译：直接加入 VS 工程，按 C 源文件编译（关闭预编译头），不依赖 DLL
