# 示例数据

全部为**虚构测试数据**（姓名、工号、证件号均为自拟假值），不含真实个人信息；编码 UTF-8。用例与期望值见 [`docs/05-test-plan.md`](../docs/05-test-plan.md)。

| 路径 | 说明 |
| --- | --- |
| `employees.csv` | 8 名测试员工（工号 `T0001`–`T0008`，假身份证号 `TEST-ID-0001`–`TEST-ID-0008`），覆盖级别 1/2/3/4/5/10、性别 男/女/其他、在职与离职（`active=0`） |
| `attendance.csv` | 2025 年 40 条考勤，覆盖六种状态（0–5）、同一天迟到+早退、仅迟到/仅早退/未填时间、12 月奖励三种等级场景（全年 0/2/5 条奖励记录等） |
| `legacy/salary.txt` | 合成旧版薪酬等级表（10 条有效 + 1 条重复 + 3 条错误行） |
| `legacy/attendance_bonus.txt` | 合成旧版出勤奖励等级表（3 条有效 + 1 条重复 + 2 条错误行） |
| `legacy/attendance_records.txt` | 合成旧版考勤多行块（19 块 + 1 行杂行；含旧版日期时间拼接写法、重复块、非法日期/状态、缺字段、EOF 截断块），用于迁移容错与报告测试 |

## CSV 列定义

- `employees.csv`：`employee_id, id_card, name, gender, position_level, active`（`active`：1 在职 / 0 离职）。
- `attendance.csv`：`employee_id, work_date, status, late_start, early_end, note`
  - `status`：0 正常、1 迟到早退、2 请假、3 周末加班、4 节假日放假、5 节假日加班；
  - `late_start` / `early_end`：`HH:MM` 或留空。

## 旧版样例与迁移

```bash
python scripts/import_legacy.py --src sample/legacy --out out/legacy_import
```

样例预期：`success=26`、`skipped=3`、`errors=11`（salary 10/1/3；attendance_bonus 3/1/2；attendance_records 13/1/6），详见 `docs/05-test-plan.md` §3.4 与 §7。`sample/legacy/` 仅作迁移脚本测试夹具，**不要**直接导入用于结算验收的数据库（错误行/重复块是刻意构造的）。
