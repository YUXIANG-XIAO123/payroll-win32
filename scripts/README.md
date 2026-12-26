# 辅助脚本

- `import_legacy.py`：解析旧版 txt 数据并生成迁移报告、可执行的导入 SQL 与 JSON 数据（纯标准库 Python 3，无需安装依赖）。
- `validate_db.py`（M2 后续实现）：检查数据库约束、金额一致性。

## import_legacy.py 用法

```bash
# 仓库根目录执行；默认即 --src sample/legacy --out out/legacy_import
python scripts/import_legacy.py --src sample/legacy --out out/legacy_import

# 可选参数：--encoding auto|utf-8|gb18030（默认 auto：先 UTF-8，失败再按 GB18030 解码）
```

输入（只读）：

| 文件 | 旧版格式 | 迁移目标 |
| --- | --- | --- |
| `salary.txt` | 每行 `level amount` | `salary_levels`（按主键 upsert） |
| `attendance_bonus.txt` | 每行 `level amount` | `bonus_levels`（按主键 upsert） |
| `attendance_records.txt` | `员工工号 / 姓名 / 出勤日期 / 出勤状况` 多行块，以 `----------------------` 分隔；状态 1 可带 `迟到开始时间`、`早退结束时间` | `attendance`（仅当目标库已有该员工且 (员工, 日期) 不存在时插入） |

输出（写入 `--out`，默认 `out/legacy_import/`；`out/` 已被 `.gitignore` 忽略）：

- `legacy_import_report.json`：逐文件成功/跳过/错误/警告计数、`summary`、`issues` 明细与解析假设；
- `legacy_import.sql`：`PRAGMA foreign_keys = ON; BEGIN IMMEDIATE; ... COMMIT;` 可直接交给 SQLite 执行，可重复执行；
- `legacy_import.json`：结构化迁移结果。

退出码：`0` 解析完成（数据行级错误计入报告，不算崩溃）；`2` 缺少必需源文件或输出目录不可写。

说明：旧版日期存在“日+时”拼接写法（如 `2025-1-39:0` 表示 2025-01-03 09:00），脚本按模块文档规则容错拆分；无法解析/重复/非法行只记录报告不中断。`out/legacy_import/` 为生成物，不入库。
