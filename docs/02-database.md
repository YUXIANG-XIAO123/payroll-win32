# 02 · 数据库设计（SQLite）

## 1. 设计原则

- 单文件数据库 `payroll.db`，开启外键约束与 WAL 日志模式；
- 金额使用 `REAL`（业务为人民币元、两位小数），显示与导出统一格式化为两位小数；
- 日期使用 `TEXT`：日期 `YYYY-MM-DD`，月份 `YYYY-MM`，时间戳 `YYYY-MM-DD HH:MM:SS`（SQLite `CURRENT_TIMESTAMP`，UTC；winsqlite3 不支持 `datetime('now','localtime')` 的 localtime）；
- 历史数据不做物理删除：员工采用 `active` 软删除；考勤/薪酬保留历史；
- 结构变更通过 `PRAGMA user_version` 管理版本，迁移脚本放 `db/migrations/`。

初始化脚本见 [`db/schema.sql`](../db/schema.sql)。

## 2. 枚举约定

| 枚举 | 值 | 含义 |
| --- | --- | --- |
| `attendance.status` | 0 | 正常 |
|  | 1 | 迟到早退 |
|  | 2 | 请假 |
|  | 3 | 周末加班 |
|  | 4 | 节假日放假 |
|  | 5 | 节假日加班 |
| `employees.gender` | `男` / `女` / `其他` | 性别 |
| `complaints.is_solved` | 0 / 1 | 未解决 / 已解决 |
| `payroll` 期间 | `YYYY-MM` | 结算月份 |

## 3. 表结构

### 3.1 `employees` 员工

| 列 | 类型 | 约束 | 说明 |
| --- | --- | --- | --- |
| `id` | TEXT | PK | 工号，不允许修改 |
| `id_card` | TEXT | NOT NULL, UNIQUE | 身份证号 |
| `name` | TEXT | NOT NULL | 姓名 |
| `gender` | TEXT | NOT NULL CHECK | 男/女/其他 |
| `position_level` | INTEGER | NOT NULL, FK → `salary_levels.level` | 职位级别 1–10 |
| `active` | INTEGER | NOT NULL DEFAULT 1 CHECK(0/1) | 在职 1 / 离职 0 |
| `created_at` | TEXT | NOT NULL DEFAULT CURRENT_TIMESTAMP | 创建时间 |
| `updated_at` | TEXT | NOT NULL DEFAULT CURRENT_TIMESTAMP | 更新时间 |

索引：`idx_employees_name(name)`、`idx_employees_active(active)`。

### 3.2 `salary_levels` 薪酬等级表

| 列 | 类型 | 约束 | 说明 |
| --- | --- | --- | --- |
| `level` | INTEGER | PK CHECK(level BETWEEN 1 AND 10) | 级别 |
| `amount` | REAL | NOT NULL CHECK(amount >= 0) | 月基本工资 |

初始化：`1..10 → 5000, 10000, …, 50000`。

### 3.3 `bonus_levels` 出勤奖励等级表

| 列 | 类型 | 约束 | 说明 |
| --- | --- | --- | --- |
| `level` | INTEGER | PK CHECK(level BETWEEN 1 AND 3) | 奖励等级 |
| `amount` | REAL | NOT NULL CHECK(amount >= 0) | 奖励金额 |

初始化：`1→5000, 2→10000, 3→15000`。

### 3.4 `attendance` 考勤记录

| 列 | 类型 | 约束 | 说明 |
| --- | --- | --- | --- |
| `id` | INTEGER | PK AUTOINCREMENT | 记录编号 |
| `employee_id` | TEXT | NOT NULL, FK → `employees.id` | 工号 |
| `work_date` | TEXT | NOT NULL CHECK(GLOB 日期格式) | 考勤日期 |
| `status` | INTEGER | NOT NULL CHECK(0–5) | 考勤状态 |
| `late_start` | TEXT | NULL | 迟到开始时间 `HH:MM` |
| `early_end` | TEXT | NULL | 早退结束时间 `HH:MM` |
| `note` | TEXT | NOT NULL DEFAULT '' | 备注 |
| `created_at` | TEXT | NOT NULL DEFAULT datetime | 创建时间 |
| `updated_at` | TEXT | NOT NULL DEFAULT datetime | 更新时间 |

约束：`UNIQUE(employee_id, work_date)`；索引 `idx_attendance_date(work_date)`、`idx_attendance_emp_date(employee_id, work_date)`。

### 3.5 `complaints` 投诉

| 列 | 类型 | 约束 | 说明 |
| --- | --- | --- | --- |
| `id` | INTEGER | PK AUTOINCREMENT | 编号 |
| `employee_id` | TEXT | NOT NULL, FK → `employees.id` | 提交人工号 |
| `content` | TEXT | NOT NULL | 投诉内容 |
| `created_date` | TEXT | NOT NULL | 投诉日期 |
| `handling_message` | TEXT | NOT NULL DEFAULT '' | 处理意见 |
| `handled_date` | TEXT | NULL | 处理日期 |
| `is_solved` | INTEGER | NOT NULL DEFAULT 0 CHECK(0/1) | 是否解决 |

索引：`idx_complaints_employee(employee_id)`、`idx_complaints_solved(is_solved)`。

### 3.6 `payroll` 月度薪酬（结算快照）

| 列 | 类型 | 约束 | 说明 |
| --- | --- | --- | --- |
| `period` | TEXT | NOT NULL CHECK(YYYY-MM) | 结算月份 |
| `employee_id` | TEXT | NOT NULL, FK → `employees.id` | 工号 |
| `base_salary` | REAL | NOT NULL | 当月基本工资快照 |
| `late_early_count` | INTEGER | NOT NULL DEFAULT 0 | 当月迟到早退次数 |
| `deduction` | REAL | NOT NULL DEFAULT 0 | 迟到早退扣款 |
| `weekend_overtime_days` | INTEGER | NOT NULL DEFAULT 0 | 周末加班天数 |
| `holiday_overtime_days` | INTEGER | NOT NULL DEFAULT 0 | 节假日加班天数 |
| `overtime_pay` | REAL | NOT NULL DEFAULT 0 | 加班费合计 |
| `bonus_level` | INTEGER | NULL | 年度奖励等级（仅 12 月） |
| `bonus` | REAL | NOT NULL DEFAULT 0 | 年度奖励金额（仅 12 月，其余 0） |
| `total` | REAL | NOT NULL | 实发合计 |
| `generated_at` | TEXT | NOT NULL DEFAULT datetime | 生成时间 |

主键：`(period, employee_id)`；索引：`idx_payroll_employee(employee_id, period)`。

> 设计说明：薪酬记录保存计算时的基本工资与各项金额快照，之后修改薪酬等级表不会影响历史月份结果。

### 3.7 `audit_log` 操作审计

| 列 | 类型 | 说明 |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | 编号 |
| `at` | TEXT NOT NULL | 时间 |
| `actor_role` | TEXT NOT NULL | 操作角色：admin/clerk/employee/system |
| `action` | TEXT NOT NULL | 动作代码，如 `employee.add`、`payroll.generate` |
| `detail` | TEXT NOT NULL DEFAULT '' | 详情（不含敏感证件号全量） |

## 4. 关系图（文字）

```text
salary_levels 1 ─── n employees 1 ─── n attendance
                         │
                         ├── n complaints
                         └── n payroll
bonus_levels (独立字典表)
audit_log (独立日志表)
```

## 5. 事务与备份

| 场景 | 事务策略 |
| --- | --- |
| 新增/编辑员工 | 单语句事务；写审计日志 |
| 月度结算 | `BEGIN IMMEDIATE` → 删除/插入该月 `payroll` → 写审计 → `COMMIT`；失败 `ROLLBACK` |
| 删除员工 | 有业务记录 → 更新 `active=0`；无业务记录 → 事务内删除 |
| 自动备份 | 结算前使用 SQLite Online Backup API 生成 `backup/payroll-YYYYMMDD-HHMMSS.db` |

## 6. 初始化与迁移

- `PRAGMA user_version = 1` 对应本版结构；
- 首次启动：执行 `db/schema.sql` 等价 DDL（编译期以字符串常量内嵌，避免运行时找不到资源文件），写入默认薪酬/奖励表；
- 后续升级：`db/migrations/0002_xxx.sql`，启动时按 `user_version` 顺序执行。
