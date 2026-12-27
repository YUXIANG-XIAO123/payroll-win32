// PayrollWin32 · 内嵌 SQLite schema v2（与 db/schema.sql 保持同步）
// 说明：
//   - 由 Database::initialize 在事务内执行；因此不包含 BEGIN / COMMIT；
//   - PRAGMA foreign_keys 已在 Database::open 设置，这里不再重复（事务内设置无效）；
//   - 末尾的 PRAGMA user_version = 2 可在事务内执行并随回滚撤销。
#pragma once

namespace payroll::data {

inline constexpr const char* kSchemaSql = R"SQL(
-- PayrollWin32 · SQLite schema v2（等价于 db/schema.sql）

CREATE TABLE IF NOT EXISTS salary_levels (
    level  INTEGER PRIMARY KEY CHECK (level BETWEEN 1 AND 10),
    amount REAL NOT NULL CHECK (amount >= 0)
);

CREATE TABLE IF NOT EXISTS bonus_levels (
    level  INTEGER PRIMARY KEY CHECK (level BETWEEN 1 AND 3),
    amount REAL NOT NULL CHECK (amount >= 0)
);

CREATE TABLE IF NOT EXISTS employees (
    id             TEXT PRIMARY KEY,
    id_card        TEXT NOT NULL UNIQUE,
    name           TEXT NOT NULL,
    gender         TEXT NOT NULL CHECK (gender IN ('男', '女', '其他')),
    position_level INTEGER NOT NULL,
    active         INTEGER NOT NULL DEFAULT 1 CHECK (active IN (0, 1)),
    created_at     TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    updated_at     TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    FOREIGN KEY (position_level) REFERENCES salary_levels(level) ON UPDATE CASCADE
);

CREATE TABLE IF NOT EXISTS attendance (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    employee_id TEXT NOT NULL,
    work_date   TEXT NOT NULL CHECK (
                    length(work_date) = 10
                    AND work_date GLOB '[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]'
                    AND CAST(substr(work_date, 6, 2) AS INTEGER) BETWEEN 1 AND 12
                    AND CAST(substr(work_date, 9, 2) AS INTEGER) BETWEEN 1 AND 31
                ),
    status      INTEGER NOT NULL CHECK (status BETWEEN 0 AND 5),
    late_start  TEXT,
    early_end   TEXT,
    note        TEXT NOT NULL DEFAULT '',
    created_at  TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    updated_at  TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    UNIQUE (employee_id, work_date),
    FOREIGN KEY (employee_id) REFERENCES employees(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS complaints (
    id               INTEGER PRIMARY KEY AUTOINCREMENT,
    employee_id      TEXT NOT NULL,
    content          TEXT NOT NULL,
    created_date     TEXT NOT NULL CHECK (
                         length(created_date) = 10
                         AND created_date GLOB '[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]'
                         AND CAST(substr(created_date, 6, 2) AS INTEGER) BETWEEN 1 AND 12
                         AND CAST(substr(created_date, 9, 2) AS INTEGER) BETWEEN 1 AND 31
                     ),
    handling_message TEXT NOT NULL DEFAULT '',
    handled_date     TEXT,
    is_solved        INTEGER NOT NULL DEFAULT 0 CHECK (is_solved IN (0, 1)),
    FOREIGN KEY (employee_id) REFERENCES employees(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS payroll (
    period                TEXT NOT NULL CHECK (
                              length(period) = 7
                              AND period GLOB '[0-9][0-9][0-9][0-9]-[0-9][0-9]'
                              AND CAST(substr(period, 6, 2) AS INTEGER) BETWEEN 1 AND 12
                          ),
    employee_id           TEXT NOT NULL,
    base_salary           REAL NOT NULL CHECK (base_salary >= 0),
    late_early_count      INTEGER NOT NULL DEFAULT 0 CHECK (late_early_count >= 0),
    deduction             REAL NOT NULL DEFAULT 0 CHECK (deduction >= 0),
    weekend_overtime_days INTEGER NOT NULL DEFAULT 0 CHECK (weekend_overtime_days >= 0),
    holiday_overtime_days INTEGER NOT NULL DEFAULT 0 CHECK (holiday_overtime_days >= 0),
    overtime_pay          REAL NOT NULL DEFAULT 0 CHECK (overtime_pay >= 0),
    bonus_level           INTEGER,
    bonus                 REAL NOT NULL DEFAULT 0 CHECK (bonus >= 0),
    total                 REAL NOT NULL,
    generated_at          TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    PRIMARY KEY (period, employee_id),
    FOREIGN KEY (employee_id) REFERENCES employees(id) ON DELETE RESTRICT
);

CREATE TABLE IF NOT EXISTS audit_log (
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    at         TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    actor_role TEXT NOT NULL,
    action     TEXT NOT NULL,
    detail     TEXT NOT NULL DEFAULT ''
);

-- 系统账号（v2 新增）：登录界面与角色身份的依据；密码只存加盐 SHA-256，不存明文
CREATE TABLE IF NOT EXISTS users (
    username      TEXT PRIMARY KEY,
    password_hash TEXT NOT NULL,
    salt          TEXT NOT NULL,
    role          TEXT NOT NULL CHECK (role IN ('admin', 'clerk', 'employee')),
    display_name  TEXT NOT NULL,
    employee_id   TEXT,
    active        INTEGER NOT NULL DEFAULT 1 CHECK (active IN (0, 1)),
    created_at    TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    updated_at    TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    FOREIGN KEY (employee_id) REFERENCES employees(id) ON DELETE SET NULL
);

CREATE INDEX IF NOT EXISTS idx_employees_name        ON employees(name);
CREATE INDEX IF NOT EXISTS idx_employees_active      ON employees(active);
CREATE INDEX IF NOT EXISTS idx_attendance_date       ON attendance(work_date);
CREATE INDEX IF NOT EXISTS idx_attendance_emp_date   ON attendance(employee_id, work_date);
CREATE INDEX IF NOT EXISTS idx_complaints_employee   ON complaints(employee_id);
CREATE INDEX IF NOT EXISTS idx_complaints_solved     ON complaints(is_solved);
CREATE INDEX IF NOT EXISTS idx_payroll_employee      ON payroll(employee_id, period);
CREATE INDEX IF NOT EXISTS idx_audit_log_at          ON audit_log(at);

-- 默认字典数据
INSERT OR IGNORE INTO salary_levels(level, amount) VALUES
    (1, 5000), (2, 10000), (3, 15000), (4, 20000), (5, 25000),
    (6, 30000), (7, 35000), (8, 40000), (9, 45000), (10, 50000);

INSERT OR IGNORE INTO bonus_levels(level, amount) VALUES
    (1, 5000), (2, 10000), (3, 15000);

PRAGMA user_version = 2;
)SQL";

// v1 → v2 迁移脚本（供已存在的 v1 数据库在事务内升级使用）：
//   - 只新增 users 表并把 user_version 升到 2；
//   - 不含 BEGIN / COMMIT，由 Database::initialize 负责开启/提交/回滚事务；
//   - 不新增索引（保持 idx_ 索引数 8），不触碰既有业务数据。
inline constexpr const char* kMigrationV1ToV2Sql = R"SQL(
-- PayrollWin32 · SQLite 迁移 v1 → v2：新增系统账号表 users

CREATE TABLE IF NOT EXISTS users (
    username      TEXT PRIMARY KEY,
    password_hash TEXT NOT NULL,
    salt          TEXT NOT NULL,
    role          TEXT NOT NULL CHECK (role IN ('admin', 'clerk', 'employee')),
    display_name  TEXT NOT NULL,
    employee_id   TEXT,
    active        INTEGER NOT NULL DEFAULT 1 CHECK (active IN (0, 1)),
    created_at    TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    updated_at    TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP),
    FOREIGN KEY (employee_id) REFERENCES employees(id) ON DELETE SET NULL
);

PRAGMA user_version = 2;
)SQL";

}  // namespace payroll::data
