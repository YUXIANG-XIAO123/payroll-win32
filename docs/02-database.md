# 02 · 数据库设计（SQLite）

## 1. 设计原则

- 单文件数据库 `payroll.db`，开启外键约束与 WAL 日志模式；
- 金额使用 `REAL`（业务为人民币元、两位小数），显示与导出统一格式化为两位小数；
- 日期使用 `TEXT`：日期 `YYYY-MM-DD`，月份 `YYYY-MM`，时间戳 `YYYY-MM-DD HH:MM:SS`（SQLite `CURRENT_TIMESTAMP`，UTC；winsqlite3 不支持 `datetime('now','localtime')` 的 localtime）；
- 历史数据不做物理删除：员工采用 `active` 软删除；考勤/薪酬保留历史；
- 结构变更通过 `PRAGMA user_version` 管理版本；当前结构版本为 **v2**（v1 → v2 仅新增 `users` 表，程序启动时在事务内自动迁移，详见第 6 节）。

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
| `users.role` | `admin` / `clerk` / `employee` | 管理员 / 录入员 / 员工 |
| `users.active` | 0 / 1 | 停用 / 启用 |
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
| `action` | TEXT NOT NULL | 动作代码，如 `employee.add`、`payroll.generate`、`auth.login` |
| `detail` | TEXT NOT NULL DEFAULT '' | 详情（不含敏感证件号全量；登录审计为用户名） |

### 3.8 `users` 系统账号（v2 新增）

登录界面与身份角色的依据：角色由账号决定（管理员 / 录入员 / 员工），不再由顶栏下拉手工切换。

| 列 | 类型 | 约束 | 说明 |
| --- | --- | --- | --- |
| `username` | TEXT | PK | 登录账号 |
| `password_hash` | TEXT | NOT NULL | `SHA-256(salt + ":" + password)` 的十六进制小写（64 字符） |
| `salt` | TEXT | NOT NULL | 16 字节随机盐的十六进制小写（32 字符），每账号独立 |
| `role` | TEXT | NOT NULL CHECK | 角色：`admin` 管理员 / `clerk` 录入员 / `employee` 员工 |
| `display_name` | TEXT | NOT NULL | 显示名称 |
| `employee_id` | TEXT | NULL，FK → `employees.id` ON DELETE SET NULL | 员工角色关联的工号；NULL（仓储层读回空串）表示未绑定 |
| `active` | INTEGER | NOT NULL DEFAULT 1 CHECK(0/1) | 1 启用 / 0 停用 |
| `created_at` | TEXT | NOT NULL DEFAULT CURRENT_TIMESTAMP | 创建时间 |
| `updated_at` | TEXT | NOT NULL DEFAULT CURRENT_TIMESTAMP | 更新时间（改密 / 启用状态变更时刷新） |

索引：无新增索引（`idx_` 索引总数保持 8 个）。删除员工时账号保留，`employee_id` 置为 NULL。

默认账号（`AuthService::ensureDefaultAccounts` 在账号缺失时才创建；已存在则跳过，**绝不覆盖**已有密码、角色或启用状态）：

| 账号 | 初始密码（仅首次创建演示用） | 角色 | 显示名称 |
| --- | --- | --- | --- |
| `admin` | `admin123` | `admin` | 系统管理员 |
| `clerk` | `clerk123` | `clerk` | 录入员 |
| `employee` | `employee123` | `employee` | 普通员工 |

> 安全说明：
> - 明文密码只出现在首次创建逻辑与本文档中，**不落盘**；库中仅保存每个账号独立的随机盐与加盐 SHA-256 摘要。
> - 哈希/校验使用 Windows CNG（`bcrypt.dll`）：`BCryptGenRandom`（系统首选随机源）生成 16 字节盐，`BCRYPT_SHA256_ALGORITHM` 计算 `SHA-256(saltHex + ":" + password 的 UTF-8 字节)`；校验时重算摘要并用不提前退出的逐字节比较。
> - 登录成功写审计 `auth.login`（`actor_role` = 账号角色，`detail` = 用户名，审计失败不阻止登录）；失败登录不写审计。
> - “账号不存在”与“密码错误”统一提示“账号或密码错误”（不泄露账号是否存在）；停用账号提示“账号已停用，请联系管理员”。

## 4. 关系图（文字）

```text
salary_levels 1 ─── n employees 1 ─── n attendance
                         │
                         ├── n complaints
                         ├── n payroll
                         └── 0..n users（employee_id 可空，ON DELETE SET NULL）
bonus_levels (独立字典表)
audit_log (独立日志表)
```

## 5. 事务与备份

| 场景 | 事务策略 |
| --- | --- |
| 新增/编辑员工 | 单语句事务；写审计日志 |
| 登录校验 | 只读校验 `users` 的盐 + SHA-256 摘要与启用状态；成功后写审计 `auth.login`（审计失败不阻止登录） |
| 默认账号补齐 | 逐个账号先查后插（缺失才插入，不覆盖已有账号）；由 `AuthService::ensureDefaultAccounts` 在启动时调用 |
| 月度结算 | `BEGIN IMMEDIATE` → 删除/插入该月 `payroll` → 写审计 → `COMMIT`；失败 `ROLLBACK` |
| 删除员工 | 有业务记录 → 更新 `active=0`；无业务记录 → 事务内删除 |
| 自动备份 | 结算前使用 SQLite Online Backup API 生成 `backup/payroll-YYYYMMDD-HHMMSS.db` |

## 6. 初始化与迁移

- `PRAGMA user_version = 2` 对应当前结构（8 张业务表 + 8 个 `idx_` 索引）。
- **全新库（`user_version = 0`）**：在事务内执行与 `db/schema.sql` 等价的 DDL（编译期字符串 `src/data/schema_sql.h` 的 `kSchemaSql`，避免运行时找不到脚本），一次性建立 v2 全量结构（含 `users`）并写入默认薪酬/奖励等级数据，末尾 `PRAGMA user_version = 2` 随事务提交；任一步失败回滚并提示“初始化数据库结构失败：…”（或“提交初始化事务失败：…”）。
- **v1 → v2 自动迁移（`user_version = 1`）**：在事务内执行 `kMigrationV1ToV2Sql`（仅 `CREATE TABLE IF NOT EXISTS users` + `PRAGMA user_version = 2`，不含 `BEGIN/COMMIT`），校验版本升到 2 后提交；失败回滚并提示“数据库从 v1 升级到 v2 失败：…”。既有业务数据不变，不新增索引。
- **已是 v2**：`initialize` 直接成功（幂等，可重复调用）。
- **`user_version > 2`**：拒绝打开并提示数据库版本高于程序支持版本；其它未知版本同样拒绝。
- **备份 / 恢复**：Online Backup API 复制完整数据库文件（含 `users` 表与 `user_version`），恢复后的库再次 `initialize` 识别为 v2 直接成功。
- **后续升级**：在 `src/data/schema_sql.h` 中新增 `kMigrationV{n}ToV{n+1}Sql` 并随版本按序执行，同时把 `db/schema.sql` 与 `kSchemaSql` 同步为最新全量结构。
