// PayrollWin32 · 数据仓储实现（SQLite / winsqlite3）
// 约定：所有 SQL 使用预编译语句 + 参数绑定，不拼接用户输入；
//       写操作失败时把 SQLite 约束错误翻译为中文可读文案写入 error。
#include "data/repositories.h"

#include <winsqlite/winsqlite3.h>

#include <optional>
#include <string>
#include <utility>

namespace payroll::data {
namespace {

// ---------------------------------------------------------------- SQLite 小工具

// RAII 预编译语句句柄
struct Statement final {
    sqlite3_stmt* stmt = nullptr;

    Statement() = default;
    ~Statement() {
        if (stmt) {
            sqlite3_finalize(stmt);
        }
    }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
};

// 取数据库连接；未打开时写错误并返回 nullptr
sqlite3* requireHandle(const Database& db, std::string& error) {
    sqlite3* handle = db.handle();
    if (!handle) {
        error = u8"数据库未打开";
    }
    return handle;
}

std::string errmsgOf(sqlite3* db) {
    const char* message = db ? sqlite3_errmsg(db) : nullptr;
    if (!message || *message == '\0') {
        return u8"未知 SQLite 错误";
    }
    return std::string(message);
}

bool prepareStatement(sqlite3* db, const std::string& sql, Statement& out, std::string& error) {
    const int rc = sqlite3_prepare_v2(db, sql.c_str(), static_cast<int>(sql.size()), &out.stmt, nullptr);
    if (rc != SQLITE_OK) {
        error = errmsgOf(db);
        return false;
    }
    return true;
}

void bindText(sqlite3_stmt* stmt, int index, const std::string& value) {
    sqlite3_bind_text(stmt, index, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
}

// 空串按数据库 NULL 存储（用于可空文本列）
void bindTextOrNull(sqlite3_stmt* stmt, int index, const std::string& value) {
    if (value.empty()) {
        sqlite3_bind_null(stmt, index);
        return;
    }
    bindText(stmt, index, value);
}

void bindInt(sqlite3_stmt* stmt, int index, int value) {
    sqlite3_bind_int(stmt, index, value);
}

void bindInt64(sqlite3_stmt* stmt, int index, long long value) {
    sqlite3_bind_int64(stmt, index, value);
}

void bindDouble(sqlite3_stmt* stmt, int index, double value) {
    sqlite3_bind_double(stmt, index, value);
}

// 读取文本列：NULL 返回空串
std::string columnText(sqlite3_stmt* stmt, int column) {
    const unsigned char* text = sqlite3_column_text(stmt, column);
    if (!text) {
        return std::string();
    }
    const int bytes = sqlite3_column_bytes(stmt, column);
    return std::string(reinterpret_cast<const char*>(text), static_cast<size_t>(bytes));
}

bool containsText(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

// 把 SQLite 约束错误（sqlite3_errmsg 文本）翻译为业务中文提示
using ConstraintDescriber = std::string (*)(const std::string&);

// 统一处理写语句的 sqlite3_step 结果：成功清空 error，失败写入中文错误
bool finishWrite(sqlite3* db, int rc, const char* action, ConstraintDescriber describe, std::string& error) {
    if (rc == SQLITE_DONE) {
        error.clear();
        return true;
    }
    const std::string message = errmsgOf(db);
    if (rc == SQLITE_CONSTRAINT) {
        error = std::string(action) + u8"失败：" + describe(message);
    } else {
        error = std::string(action) + u8"失败：" + message;
    }
    return false;
}

// ---------------------------------------------------------------- 约束文案

std::string describeEmployeeConstraint(const std::string& message) {
    // 注意："employees.id_card" 含子串 "employees.id"，必须先判身份证
    if (containsText(message, "employees.id_card")) {
        return u8"身份证号已存在，不能重复录入";
    }
    if (containsText(message, "employees.id")) {
        return u8"工号已存在，不能重复录入";
    }
    if (containsText(message, "FOREIGN KEY")) {
        return u8"职位级别不存在，请选择 1-10 级";
    }
    if (containsText(message, "gender")) {
        return u8"性别取值不合法（仅支持 男 / 女 / 其他）";
    }
    if (containsText(message, "active")) {
        return u8"在职状态取值不合法";
    }
    return u8"员工数据不满足数据库约束：" + message;
}

std::string describeEmployeeDeleteConstraint(const std::string& message) {
    if (containsText(message, "FOREIGN KEY")) {
        return u8"该员工仍有关联的薪酬记录，不能删除，请改为设置离职";
    }
    return u8"员工数据不满足数据库约束：" + message;
}

std::string describeAttendanceConstraint(const std::string& message) {
    if (containsText(message, "FOREIGN KEY")) {
        return u8"员工不存在，无法保存考勤记录（工号无效）";
    }
    // UNIQUE 报错文本同时含 work_date，必须先判唯一约束
    if (containsText(message, "UNIQUE")) {
        return u8"该员工当天已有考勤记录";
    }
    if (containsText(message, "work_date")) {
        return u8"考勤日期格式不合法（应为 YYYY-MM-DD）";
    }
    if (containsText(message, "status")) {
        return u8"考勤状态不合法（应为 0-5）";
    }
    if (containsText(message, "employee_id")) {
        return u8"考勤记录缺少员工工号";
    }
    return u8"考勤数据不满足数据库约束：" + message;
}

std::string describeSalaryLevelConstraint(const std::string& message) {
    if (containsText(message, "amount")) {
        return u8"金额不能为负数或非法数值";
    }
    if (containsText(message, "level")) {
        return u8"薪酬等级级别不合法（应为 1-10）";
    }
    return u8"薪酬等级数据不满足数据库约束：" + message;
}

std::string describeBonusLevelConstraint(const std::string& message) {
    if (containsText(message, "amount")) {
        return u8"金额不能为负数或非法数值";
    }
    if (containsText(message, "level")) {
        return u8"出勤奖励等级级别不合法（应为 1-3）";
    }
    return u8"出勤奖励等级数据不满足数据库约束：" + message;
}

std::string describeComplaintConstraint(const std::string& message) {
    if (containsText(message, "FOREIGN KEY")) {
        return u8"员工不存在，无法提交投诉（工号无效）";
    }
    if (containsText(message, "created_date")) {
        return u8"投诉日期格式不合法（应为 YYYY-MM-DD）";
    }
    if (containsText(message, "is_solved")) {
        return u8"解决状态取值不合法";
    }
    if (containsText(message, "content")) {
        return u8"投诉内容不能为空";
    }
    if (containsText(message, "employee_id")) {
        return u8"提交人工号不能为空";
    }
    return u8"投诉数据不满足数据库约束：" + message;
}

std::string describeUserConstraint(const std::string& message) {
    // 主键 / 唯一约束：TEXT PRIMARY KEY 冲突时 SQLite 报 "UNIQUE constraint failed: users.username"
    if (containsText(message, "UNIQUE") || containsText(message, "PRIMARY KEY") ||
        containsText(message, "users.username")) {
        return u8"账号已存在";
    }
    if (containsText(message, "FOREIGN KEY")) {
        return u8"关联的员工工号不存在";
    }
    if (containsText(message, "role")) {
        return u8"账号角色不合法（仅支持 admin / clerk / employee）";
    }
    if (containsText(message, "active")) {
        return u8"账号启用状态取值不合法（仅支持 0 / 1）";
    }
    return u8"账号数据不满足数据库约束：" + message;
}

std::string describePayrollConstraint(const std::string& message) {
    if (containsText(message, "FOREIGN KEY")) {
        return u8"员工不存在，无法保存薪酬记录（工号无效）";
    }
    // 主键冲突文本同样含 payroll.period，必须先判唯一/主键约束
    if (containsText(message, "UNIQUE") || containsText(message, "PRIMARY KEY")) {
        return u8"该员工在该月份的薪酬记录已存在，不能重复生成";
    }
    if (containsText(message, "period")) {
        return u8"结算月份格式不合法（应为 YYYY-MM）";
    }
    if (containsText(message, "base_salary") || containsText(message, "deduction") ||
        containsText(message, "overtime_pay") || containsText(message, "bonus")) {
        return u8"薪酬金额项不能为负数";
    }
    if (containsText(message, "late_early_count") || containsText(message, "days")) {
        return u8"迟到早退次数与加班天数不能为负数";
    }
    return u8"薪酬数据不满足数据库约束：" + message;
}

// ---------------------------------------------------------------- 行映射

constexpr const char* kEmployeeColumns =
    "id, id_card, name, gender, position_level, active, created_at, updated_at";

core::Employee readEmployee(sqlite3_stmt* stmt) {
    core::Employee employee;
    employee.id = columnText(stmt, 0);
    employee.id_card = columnText(stmt, 1);
    employee.name = columnText(stmt, 2);
    employee.gender = core::genderFromText(columnText(stmt, 3)).value_or(core::Gender::Other);
    employee.position_level = sqlite3_column_int(stmt, 4);
    employee.active = sqlite3_column_int(stmt, 5) != 0;
    employee.created_at = columnText(stmt, 6);
    employee.updated_at = columnText(stmt, 7);
    return employee;
}

constexpr const char* kAttendanceColumns =
    "id, employee_id, work_date, status, late_start, early_end, note, created_at, updated_at";

core::AttendanceRecord readAttendance(sqlite3_stmt* stmt) {
    core::AttendanceRecord record;
    record.id = sqlite3_column_int64(stmt, 0);
    record.employee_id = columnText(stmt, 1);
    record.work_date = columnText(stmt, 2);
    record.status = static_cast<core::AttendanceStatus>(sqlite3_column_int(stmt, 3));
    record.late_start = columnText(stmt, 4);  // NULL -> 空串
    record.early_end = columnText(stmt, 5);   // NULL -> 空串
    record.note = columnText(stmt, 6);
    record.created_at = columnText(stmt, 7);
    record.updated_at = columnText(stmt, 8);
    return record;
}

constexpr const char* kComplaintColumns =
    "id, employee_id, content, created_date, handling_message, handled_date, is_solved";

core::Complaint readComplaint(sqlite3_stmt* stmt) {
    core::Complaint complaint;
    complaint.id = sqlite3_column_int64(stmt, 0);
    complaint.employee_id = columnText(stmt, 1);
    complaint.content = columnText(stmt, 2);
    complaint.created_date = columnText(stmt, 3);
    complaint.handling_message = columnText(stmt, 4);
    complaint.handled_date = columnText(stmt, 5);  // NULL -> 空串
    complaint.is_solved = sqlite3_column_int(stmt, 6) != 0;
    return complaint;
}

constexpr const char* kPayrollColumns =
    "period, employee_id, base_salary, late_early_count, deduction, weekend_overtime_days, "
    "holiday_overtime_days, overtime_pay, bonus_level, bonus, total, generated_at";

core::PayrollItem readPayrollItem(sqlite3_stmt* stmt) {
    core::PayrollItem item;
    item.period = columnText(stmt, 0);
    item.employee_id = columnText(stmt, 1);
    item.base_salary = sqlite3_column_double(stmt, 2);
    item.late_early_count = sqlite3_column_int(stmt, 3);
    item.deduction = sqlite3_column_double(stmt, 4);
    item.weekend_overtime_days = sqlite3_column_int(stmt, 5);
    item.holiday_overtime_days = sqlite3_column_int(stmt, 6);
    item.overtime_pay = sqlite3_column_double(stmt, 7);
    if (sqlite3_column_type(stmt, 8) == SQLITE_NULL) {
        item.bonus_level = std::nullopt;
    } else {
        item.bonus_level = sqlite3_column_int(stmt, 8);
    }
    item.bonus = sqlite3_column_double(stmt, 9);
    item.total = sqlite3_column_double(stmt, 10);
    item.generated_at = columnText(stmt, 11);
    return item;
}

}  // namespace

// ================================================================ 员工档案

std::vector<core::Employee> EmployeeRepository::list(const EmployeeFilter& filter, std::string& error) const {
    std::vector<core::Employee> employees;
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return employees;
    }

    // 仅拼接固定 SQL 片段，过滤值全部走参数绑定
    std::string sql = std::string("SELECT ") + kEmployeeColumns + " FROM employees WHERE 1 = 1";
    if (!filter.keyword.empty()) {
        sql += " AND (id LIKE ? OR name LIKE ?)";
    }
    if (filter.onlyActive) {
        sql += " AND active = 1";
    }
    if (filter.positionLevel > 0) {
        sql += " AND position_level = ?";
    }
    sql += " ORDER BY id ASC";

    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"查询员工列表失败：" + error;
        return employees;
    }
    int index = 1;
    if (!filter.keyword.empty()) {
        const std::string pattern = "%" + filter.keyword + "%";
        bindText(st.stmt, index++, pattern);
        bindText(st.stmt, index++, pattern);
    }
    if (filter.positionLevel > 0) {
        bindInt(st.stmt, index++, filter.positionLevel);
    }

    for (;;) {
        const int rc = sqlite3_step(st.stmt);
        if (rc == SQLITE_ROW) {
            employees.push_back(readEmployee(st.stmt));
            continue;
        }
        if (rc == SQLITE_DONE) {
            break;
        }
        error = u8"查询员工列表失败：" + errmsgOf(db);
        employees.clear();
        return employees;
    }
    error.clear();
    return employees;
}

std::optional<core::Employee> EmployeeRepository::findById(const std::string& id, std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return std::nullopt;
    }
    const std::string sql = std::string("SELECT ") + kEmployeeColumns + " FROM employees WHERE id = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"查询员工失败：" + error;
        return std::nullopt;
    }
    bindText(st.stmt, 1, id);

    const int rc = sqlite3_step(st.stmt);
    if (rc == SQLITE_ROW) {
        const core::Employee employee = readEmployee(st.stmt);
        error.clear();
        return employee;
    }
    if (rc == SQLITE_DONE) {
        error.clear();
        return std::nullopt;
    }
    error = u8"查询员工失败：" + errmsgOf(db);
    return std::nullopt;
}

bool EmployeeRepository::existsIdCard(const std::string& idCard, const std::string& excludeId,
                                      std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    Statement st;
    if (!prepareStatement(db, "SELECT 1 FROM employees WHERE id_card = ? AND id <> ? LIMIT 1", st, error)) {
        error = u8"校验身份证号失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, idCard);
    bindText(st.stmt, 2, excludeId);

    const int rc = sqlite3_step(st.stmt);
    if (rc == SQLITE_ROW) {
        error.clear();
        return true;
    }
    if (rc == SQLITE_DONE) {
        error.clear();
        return false;
    }
    error = u8"校验身份证号失败：" + errmsgOf(db);
    return false;
}

bool EmployeeRepository::hasBusinessRecords(const std::string& id, std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql =
        "SELECT EXISTS(SELECT 1 FROM attendance WHERE employee_id = ?)"
        " OR EXISTS(SELECT 1 FROM complaints WHERE employee_id = ?)"
        " OR EXISTS(SELECT 1 FROM payroll WHERE employee_id = ?)";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"检查员工历史记录失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, id);
    bindText(st.stmt, 2, id);
    bindText(st.stmt, 3, id);

    if (sqlite3_step(st.stmt) != SQLITE_ROW) {
        error = u8"检查员工历史记录失败：" + errmsgOf(db);
        return false;
    }
    const bool hasRecords = sqlite3_column_int(st.stmt, 0) != 0;
    error.clear();
    return hasRecords;
}

bool EmployeeRepository::insert(const core::Employee& employee, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql =
        "INSERT INTO employees(id, id_card, name, gender, position_level, active, created_at, updated_at) "
        "VALUES(?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"新增员工失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, employee.id);
    bindText(st.stmt, 2, employee.id_card);
    bindText(st.stmt, 3, employee.name);
    bindText(st.stmt, 4, core::genderToText(employee.gender));
    bindInt(st.stmt, 5, employee.position_level);
    bindInt(st.stmt, 6, employee.active ? 1 : 0);

    return finishWrite(db, sqlite3_step(st.stmt), u8"新增员工", describeEmployeeConstraint, error);
}

bool EmployeeRepository::update(const core::Employee& employee, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    // 工号为主键不可修改，WHERE 条件只按工号定位
    const char* sql =
        "UPDATE employees SET id_card = ?, name = ?, gender = ?, position_level = ?, active = ?, "
        "updated_at = CURRENT_TIMESTAMP WHERE id = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"修改员工失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, employee.id_card);
    bindText(st.stmt, 2, employee.name);
    bindText(st.stmt, 3, core::genderToText(employee.gender));
    bindInt(st.stmt, 4, employee.position_level);
    bindInt(st.stmt, 5, employee.active ? 1 : 0);
    bindText(st.stmt, 6, employee.id);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"修改员工", describeEmployeeConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"员工不存在，无法修改：" + employee.id;
        return false;
    }
    return true;
}

bool EmployeeRepository::setActive(const std::string& id, bool active, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql = "UPDATE employees SET active = ?, updated_at = CURRENT_TIMESTAMP WHERE id = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"更新员工在职状态失败：" + error;
        return false;
    }
    bindInt(st.stmt, 1, active ? 1 : 0);
    bindText(st.stmt, 2, id);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"更新员工在职状态", describeEmployeeConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"员工不存在，无法更新在职状态：" + id;
        return false;
    }
    return true;
}

bool EmployeeRepository::remove(const std::string& id, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    Statement st;
    if (!prepareStatement(db, "DELETE FROM employees WHERE id = ?", st, error)) {
        error = u8"删除员工失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, id);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"删除员工", describeEmployeeDeleteConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"员工不存在，无法删除：" + id;
        return false;
    }
    return true;
}

// ================================================================ 考勤记录

std::vector<core::AttendanceRecord> AttendanceRepository::list(const AttendanceFilter& filter,
                                                               std::string& error) const {
    std::vector<core::AttendanceRecord> records;
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return records;
    }

    std::string sql = std::string("SELECT ") + kAttendanceColumns + " FROM attendance WHERE 1 = 1";
    if (!filter.period.empty()) {
        sql += " AND work_date LIKE ? || '-%'";
    }
    if (!filter.employeeId.empty()) {
        sql += " AND employee_id = ?";
    }
    sql += " ORDER BY work_date DESC, id DESC";

    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"查询考勤记录失败：" + error;
        return records;
    }
    int index = 1;
    if (!filter.period.empty()) {
        bindText(st.stmt, index++, filter.period);
    }
    if (!filter.employeeId.empty()) {
        bindText(st.stmt, index++, filter.employeeId);
    }

    for (;;) {
        const int rc = sqlite3_step(st.stmt);
        if (rc == SQLITE_ROW) {
            records.push_back(readAttendance(st.stmt));
            continue;
        }
        if (rc == SQLITE_DONE) {
            break;
        }
        error = u8"查询考勤记录失败：" + errmsgOf(db);
        records.clear();
        return records;
    }
    error.clear();
    return records;
}

std::optional<core::AttendanceRecord> AttendanceRepository::findByEmployeeDate(const std::string& employeeId,
                                                                               const std::string& workDate,
                                                                               std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return std::nullopt;
    }
    const std::string sql = std::string("SELECT ") + kAttendanceColumns +
                            " FROM attendance WHERE employee_id = ? AND work_date = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"查询考勤记录失败：" + error;
        return std::nullopt;
    }
    bindText(st.stmt, 1, employeeId);
    bindText(st.stmt, 2, workDate);

    const int rc = sqlite3_step(st.stmt);
    if (rc == SQLITE_ROW) {
        const core::AttendanceRecord record = readAttendance(st.stmt);
        error.clear();
        return record;
    }
    if (rc == SQLITE_DONE) {
        error.clear();
        return std::nullopt;
    }
    error = u8"查询考勤记录失败：" + errmsgOf(db);
    return std::nullopt;
}

bool AttendanceRepository::upsert(const core::AttendanceRecord& record, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    // 同一员工同一天唯一：冲突时更新状态/时间/备注，保留原 created_at
    const char* sql =
        "INSERT INTO attendance(employee_id, work_date, status, late_start, early_end, note, created_at, updated_at) "
        "VALUES(?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP) "
        "ON CONFLICT(employee_id, work_date) DO UPDATE SET "
        "status = excluded.status, late_start = excluded.late_start, early_end = excluded.early_end, "
        "note = excluded.note, updated_at = CURRENT_TIMESTAMP";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"保存考勤记录失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, record.employee_id);
    bindText(st.stmt, 2, record.work_date);
    bindInt(st.stmt, 3, static_cast<int>(record.status));
    bindTextOrNull(st.stmt, 4, record.late_start);  // 空串存 NULL
    bindTextOrNull(st.stmt, 5, record.early_end);   // 空串存 NULL
    bindText(st.stmt, 6, record.note);

    return finishWrite(db, sqlite3_step(st.stmt), u8"保存考勤记录", describeAttendanceConstraint, error);
}

bool AttendanceRepository::remove(long long id, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    Statement st;
    if (!prepareStatement(db, "DELETE FROM attendance WHERE id = ?", st, error)) {
        error = u8"删除考勤记录失败：" + error;
        return false;
    }
    bindInt64(st.stmt, 1, id);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"删除考勤记录", describeAttendanceConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"考勤记录不存在，无法删除";
        return false;
    }
    return true;
}

// ================================================================ 薪酬 / 奖励等级表

std::vector<core::SalaryLevel> SettingsRepository::listSalaryLevels(std::string& error) const {
    std::vector<core::SalaryLevel> levels;
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return levels;
    }
    Statement st;
    if (!prepareStatement(db, "SELECT level, amount FROM salary_levels ORDER BY level ASC", st, error)) {
        error = u8"查询薪酬等级表失败：" + error;
        return levels;
    }
    for (;;) {
        const int rc = sqlite3_step(st.stmt);
        if (rc == SQLITE_ROW) {
            core::SalaryLevel level;
            level.level = sqlite3_column_int(st.stmt, 0);
            level.amount = sqlite3_column_double(st.stmt, 1);
            levels.push_back(level);
            continue;
        }
        if (rc == SQLITE_DONE) {
            break;
        }
        error = u8"查询薪酬等级表失败：" + errmsgOf(db);
        levels.clear();
        return levels;
    }
    error.clear();
    return levels;
}

std::vector<core::BonusLevel> SettingsRepository::listBonusLevels(std::string& error) const {
    std::vector<core::BonusLevel> levels;
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return levels;
    }
    Statement st;
    if (!prepareStatement(db, "SELECT level, amount FROM bonus_levels ORDER BY level ASC", st, error)) {
        error = u8"查询出勤奖励等级表失败：" + error;
        return levels;
    }
    for (;;) {
        const int rc = sqlite3_step(st.stmt);
        if (rc == SQLITE_ROW) {
            core::BonusLevel level;
            level.level = sqlite3_column_int(st.stmt, 0);
            level.amount = sqlite3_column_double(st.stmt, 1);
            levels.push_back(level);
            continue;
        }
        if (rc == SQLITE_DONE) {
            break;
        }
        error = u8"查询出勤奖励等级表失败：" + errmsgOf(db);
        levels.clear();
        return levels;
    }
    error.clear();
    return levels;
}

bool SettingsRepository::updateSalaryLevel(int level, double amount, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    // 只更新已有等级，不新增行
    Statement st;
    if (!prepareStatement(db, "UPDATE salary_levels SET amount = ? WHERE level = ?", st, error)) {
        error = u8"修改薪酬等级失败：" + error;
        return false;
    }
    bindDouble(st.stmt, 1, amount);
    bindInt(st.stmt, 2, level);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"修改薪酬等级", describeSalaryLevelConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"薪酬等级不存在（级别应为 1-10）";
        return false;
    }
    return true;
}

bool SettingsRepository::updateBonusLevel(int level, double amount, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    Statement st;
    if (!prepareStatement(db, "UPDATE bonus_levels SET amount = ? WHERE level = ?", st, error)) {
        error = u8"修改出勤奖励等级失败：" + error;
        return false;
    }
    bindDouble(st.stmt, 1, amount);
    bindInt(st.stmt, 2, level);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"修改出勤奖励等级", describeBonusLevelConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"出勤奖励等级不存在（级别应为 1-3）";
        return false;
    }
    return true;
}

// ================================================================ 投诉

std::vector<core::Complaint> ComplaintRepository::list(int solvedFilter, std::string& error) const {
    std::vector<core::Complaint> complaints;
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return complaints;
    }

    // solvedFilter: -1 全部，0 未解决，1 已解决
    std::string sql = std::string("SELECT ") + kComplaintColumns + " FROM complaints";
    const bool filterBySolved = (solvedFilter == 0 || solvedFilter == 1);
    if (filterBySolved) {
        sql += " WHERE is_solved = ?";
    }
    sql += " ORDER BY id DESC";

    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"查询投诉列表失败：" + error;
        return complaints;
    }
    if (filterBySolved) {
        bindInt(st.stmt, 1, solvedFilter);
    }

    for (;;) {
        const int rc = sqlite3_step(st.stmt);
        if (rc == SQLITE_ROW) {
            complaints.push_back(readComplaint(st.stmt));
            continue;
        }
        if (rc == SQLITE_DONE) {
            break;
        }
        error = u8"查询投诉列表失败：" + errmsgOf(db);
        complaints.clear();
        return complaints;
    }
    error.clear();
    return complaints;
}

bool ComplaintRepository::insert(const core::Complaint& complaint, long long* newId, std::string& error) {
    if (newId) {
        *newId = 0;
    }
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql =
        "INSERT INTO complaints(employee_id, content, created_date, handling_message, handled_date, is_solved) "
        "VALUES(?, ?, ?, ?, ?, ?)";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"新增投诉失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, complaint.employee_id);
    bindText(st.stmt, 2, complaint.content);
    bindText(st.stmt, 3, complaint.created_date);
    bindText(st.stmt, 4, complaint.handling_message);
    bindTextOrNull(st.stmt, 5, complaint.handled_date);  // 空串存 NULL
    bindInt(st.stmt, 6, complaint.is_solved ? 1 : 0);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"新增投诉", describeComplaintConstraint, error)) {
        return false;
    }
    if (newId) {
        *newId = sqlite3_last_insert_rowid(db);
    }
    return true;
}

bool ComplaintRepository::resolve(long long id, const std::string& handlingMessage, const std::string& handledDate,
                                  std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql = "UPDATE complaints SET handling_message = ?, handled_date = ?, is_solved = 1 WHERE id = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"处理投诉失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, handlingMessage);
    bindTextOrNull(st.stmt, 2, handledDate);  // 空串存 NULL
    bindInt64(st.stmt, 3, id);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"处理投诉", describeComplaintConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"投诉不存在，无法处理";
        return false;
    }
    return true;
}

// ================================================================ 月度薪酬

namespace {

std::vector<core::PayrollItem> queryPayrollList(sqlite3* db, const char* sql, const std::string& bindValue,
                                                std::string& error) {
    std::vector<core::PayrollItem> items;
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"查询月度薪酬失败：" + error;
        return items;
    }
    bindText(st.stmt, 1, bindValue);
    for (;;) {
        const int rc = sqlite3_step(st.stmt);
        if (rc == SQLITE_ROW) {
            items.push_back(readPayrollItem(st.stmt));
            continue;
        }
        if (rc == SQLITE_DONE) {
            break;
        }
        error = u8"查询月度薪酬失败：" + errmsgOf(db);
        items.clear();
        return items;
    }
    error.clear();
    return items;
}

}  // namespace

bool PayrollRepository::existsPeriod(const std::string& period, std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    Statement st;
    if (!prepareStatement(db, "SELECT EXISTS(SELECT 1 FROM payroll WHERE period = ?)", st, error)) {
        error = u8"查询月度薪酬失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, period);
    if (sqlite3_step(st.stmt) != SQLITE_ROW) {
        error = u8"查询月度薪酬失败：" + errmsgOf(db);
        return false;
    }
    const bool exists = sqlite3_column_int(st.stmt, 0) != 0;
    error.clear();
    return exists;
}

std::vector<core::PayrollItem> PayrollRepository::listByPeriod(const std::string& period,
                                                               std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return {};
    }
    const std::string sql = std::string("SELECT ") + kPayrollColumns +
                            " FROM payroll WHERE period = ? ORDER BY employee_id ASC, period ASC";
    return queryPayrollList(db, sql.c_str(), period, error);
}

std::vector<core::PayrollItem> PayrollRepository::listByEmployee(const std::string& employeeId,
                                                                 std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return {};
    }
    const std::string sql = std::string("SELECT ") + kPayrollColumns +
                            " FROM payroll WHERE employee_id = ? ORDER BY period ASC, employee_id ASC";
    return queryPayrollList(db, sql.c_str(), employeeId, error);
}

bool PayrollRepository::deletePeriod(const std::string& period, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    Statement st;
    if (!prepareStatement(db, "DELETE FROM payroll WHERE period = ?", st, error)) {
        error = u8"删除月度薪酬失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, period);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"删除月度薪酬", describePayrollConstraint, error)) {
        return false;
    }
    // 幂等：该月没有记录时也视为成功，便于结算流程无条件“先删后插”
    error.clear();
    return true;
}

bool PayrollRepository::insert(const core::PayrollItem& item, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql =
        "INSERT INTO payroll(period, employee_id, base_salary, late_early_count, deduction, "
        "weekend_overtime_days, holiday_overtime_days, overtime_pay, bonus_level, bonus, total, generated_at) "
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP)";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"保存月度薪酬失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, item.period);
    bindText(st.stmt, 2, item.employee_id);
    bindDouble(st.stmt, 3, item.base_salary);
    bindInt(st.stmt, 4, item.late_early_count);
    bindDouble(st.stmt, 5, item.deduction);
    bindInt(st.stmt, 6, item.weekend_overtime_days);
    bindInt(st.stmt, 7, item.holiday_overtime_days);
    bindDouble(st.stmt, 8, item.overtime_pay);
    if (item.bonus_level.has_value()) {
        bindInt(st.stmt, 9, *item.bonus_level);
    } else {
        sqlite3_bind_null(st.stmt, 9);
    }
    bindDouble(st.stmt, 10, item.bonus);
    bindDouble(st.stmt, 11, item.total);

    return finishWrite(db, sqlite3_step(st.stmt), u8"保存月度薪酬", describePayrollConstraint, error);
}

// ================================================================ 系统账号（users）

namespace {

constexpr const char* kUserColumns =
    "username, password_hash, salt, role, display_name, employee_id, active, created_at, updated_at";

core::UserAccount readUser(sqlite3_stmt* stmt) {
    core::UserAccount user;
    user.username = columnText(stmt, 0);
    user.password_hash = columnText(stmt, 1);
    user.salt = columnText(stmt, 2);
    user.role = columnText(stmt, 3);
    user.display_name = columnText(stmt, 4);
    user.employee_id = columnText(stmt, 5);  // NULL -> 空串
    user.active = sqlite3_column_int(stmt, 6) != 0;
    user.created_at = columnText(stmt, 7);
    user.updated_at = columnText(stmt, 8);
    return user;
}

}  // namespace

std::optional<core::UserAccount> UserRepository::findByUsername(const std::string& username,
                                                                std::string& error) const {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return std::nullopt;
    }
    const std::string sql =
        std::string("SELECT ") + kUserColumns + " FROM users WHERE username = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"查询账号失败：" + error;
        return std::nullopt;
    }
    bindText(st.stmt, 1, username);

    const int rc = sqlite3_step(st.stmt);
    if (rc == SQLITE_ROW) {
        const core::UserAccount user = readUser(st.stmt);
        error.clear();
        return user;
    }
    if (rc == SQLITE_DONE) {
        error.clear();
        return std::nullopt;
    }
    error = u8"查询账号失败：" + errmsgOf(db);
    return std::nullopt;
}

bool UserRepository::insert(const core::UserAccount& user, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql =
        "INSERT INTO users(username, password_hash, salt, role, display_name, employee_id, active, "
        "created_at, updated_at) VALUES(?, ?, ?, ?, ?, ?, ?, CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"新增账号失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, user.username);
    bindText(st.stmt, 2, user.password_hash);
    bindText(st.stmt, 3, user.salt);
    bindText(st.stmt, 4, user.role);
    bindText(st.stmt, 5, user.display_name);
    bindTextOrNull(st.stmt, 6, user.employee_id);  // 空串存 NULL（未绑定员工）
    bindInt(st.stmt, 7, user.active ? 1 : 0);

    return finishWrite(db, sqlite3_step(st.stmt), u8"新增账号", describeUserConstraint, error);
}

bool UserRepository::updatePassword(const std::string& username, const std::string& passwordHash,
                                    const std::string& salt, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql =
        "UPDATE users SET password_hash = ?, salt = ?, updated_at = CURRENT_TIMESTAMP WHERE username = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"修改账号密码失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, passwordHash);
    bindText(st.stmt, 2, salt);
    bindText(st.stmt, 3, username);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"修改账号密码", describeUserConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"账号不存在，无法修改密码：" + username;
        return false;
    }
    return true;
}

bool UserRepository::setActive(const std::string& username, bool active, std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    const char* sql = "UPDATE users SET active = ?, updated_at = CURRENT_TIMESTAMP WHERE username = ?";
    Statement st;
    if (!prepareStatement(db, sql, st, error)) {
        error = u8"更新账号启用状态失败：" + error;
        return false;
    }
    bindInt(st.stmt, 1, active ? 1 : 0);
    bindText(st.stmt, 2, username);

    if (!finishWrite(db, sqlite3_step(st.stmt), u8"更新账号启用状态", describeUserConstraint, error)) {
        return false;
    }
    if (sqlite3_changes(db) == 0) {
        error = u8"账号不存在，无法更新启用状态：" + username;
        return false;
    }
    return true;
}

// ================================================================ 审计日志

bool AuditRepository::add(const std::string& actorRole, const std::string& action, const std::string& detail,
                          std::string& error) {
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return false;
    }
    Statement st;
    if (!prepareStatement(db, "INSERT INTO audit_log(actor_role, action, detail) VALUES(?, ?, ?)", st, error)) {
        error = u8"写入审计日志失败：" + error;
        return false;
    }
    bindText(st.stmt, 1, actorRole);
    bindText(st.stmt, 2, action);
    bindText(st.stmt, 3, detail);

    if (sqlite3_step(st.stmt) != SQLITE_DONE) {
        error = u8"写入审计日志失败：" + errmsgOf(db);
        return false;
    }
    error.clear();
    return true;
}

std::vector<AuditEntry> AuditRepository::listRecent(int limit, std::string& error) const {
    std::vector<AuditEntry> entries;
    sqlite3* db = requireHandle(m_db, error);
    if (!db) {
        return entries;
    }
    // 默认 50 条，最多 500 条，防止一次拉取过多
    if (limit <= 0) {
        limit = 50;
    }
    if (limit > 500) {
        limit = 500;
    }
    Statement st;
    if (!prepareStatement(db, "SELECT id, at, actor_role, action, detail FROM audit_log ORDER BY id DESC LIMIT ?",
                          st, error)) {
        error = u8"查询审计日志失败：" + error;
        return entries;
    }
    bindInt(st.stmt, 1, limit);

    for (;;) {
        const int rc = sqlite3_step(st.stmt);
        if (rc == SQLITE_ROW) {
            AuditEntry entry;
            entry.id = sqlite3_column_int64(st.stmt, 0);
            entry.at = columnText(st.stmt, 1);
            entry.actorRole = columnText(st.stmt, 2);
            entry.action = columnText(st.stmt, 3);
            entry.detail = columnText(st.stmt, 4);
            entries.push_back(entry);
            continue;
        }
        if (rc == SQLITE_DONE) {
            break;
        }
        error = u8"查询审计日志失败：" + errmsgOf(db);
        entries.clear();
        return entries;
    }
    error.clear();
    return entries;
}

}  // namespace payroll::data
