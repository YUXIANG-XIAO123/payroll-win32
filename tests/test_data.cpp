// PayrollWin32 · M2 数据层自包含集成测试（无第三方测试框架）
// 由 tests/test_m2_main.cpp 调用 runDataTests()；返回 0 表示全部通过，非 0 为失败条数。
// 全部测试数据均为虚构（工号 E001…、身份证 TEST-ID-…、姓名 测试甲/乙/丙…）。
// 每个测试用独立临时目录存放临时数据库，析构时连同 -wal/-shm/备份文件一并清理。

#include <winsqlite/winsqlite3.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <optional>
#include <process.h>
#include <string>
#include <system_error>
#include <vector>

#include "../src/core/model.h"
#include "../src/data/database.h"
#include "../src/data/repositories.h"

#pragma comment(lib, "winsqlite3.lib")

namespace data = payroll::data;
namespace core = payroll::core;

namespace {

int g_passed = 0;
int g_failed = 0;

// 记录一条断言：[PASS] / [FAIL]；失败时附带细节（如 SQLite 错误文案）
void check(bool condition, const std::string& name, const std::string& detail = std::string()) {
    if (condition) {
        ++g_passed;
        std::cout << "[PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "[FAIL] " << name;
    if (!detail.empty()) {
        std::cout << "  <-- " << detail;
    }
    std::cout << "\n";
}

// 打印本次运行的全部 [PASS]/[FAIL] 条目并给出总计
void printTotals() {
    const int total = g_passed + g_failed;
    std::cout << "----------------------------------------\n";
    std::cout << "data tests: " << total << " checks, " << g_passed << " passed, " << g_failed << " failed\n";
    std::cout << (g_failed == 0 ? "[PASS] data layer: ALL PASSED\n" : "[FAIL] data layer: HAS FAILURES\n");
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// 直接对底层连接执行只读标量查询（用于验证 NULL 存储、user_version 等库级约定）
long long scalarInt(data::Database& db, const std::string& sql) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db.handle(), sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        return -1;
    }
    long long value = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        value = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return value;
}

// 临时数据库：每个实例使用独立临时子目录，析构时关闭连接并删除整个子目录
class TempDb final {
public:
    TempDb() = default;
    ~TempDb() { cleanup(); }
    TempDb(const TempDb&) = delete;
    TempDb& operator=(const TempDb&) = delete;

    // 仅创建空库文件并打开（不执行 initialize）
    bool createRaw(const std::string& tag, std::string& error) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string name =
            "payroll_win32_data_test_" + tag + "_" + std::to_string(_getpid()) + "_" + std::to_string(stamp);
        std::error_code ec;
        const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
        if (ec) {
            error = "无法获取系统临时目录";
            return false;
        }
        m_dir = base / name;
        (void)std::filesystem::create_directories(m_dir, ec);
        if (ec) {
            error = "无法创建测试临时目录";
            return false;
        }
        m_path = (m_dir / "payroll.db").u8string();
        return m_db.open(m_path, error);
    }

    // 创建空库并执行 initialize
    bool create(const std::string& tag, std::string& error) {
        if (!createRaw(tag, error)) {
            return false;
        }
        return m_db.initialize(error);
    }

    data::Database& db() { return m_db; }
    const std::string& path() const { return m_path; }

    // 相对路径转为临时目录下的绝对路径（用于备份目标）
    std::string filePath(const std::string& relative) const {
        return (m_dir / std::filesystem::u8path(relative)).u8string();
    }

private:
    void cleanup() {
        m_db.close();
        if (!m_dir.empty()) {
            std::error_code ec;
            (void)std::filesystem::remove_all(m_dir, ec);
        }
    }

    std::filesystem::path m_dir;
    std::string m_path;
    data::Database m_db;
};

core::Employee makeEmployee(const std::string& id, const std::string& idCard, const std::string& name,
                            core::Gender gender, int positionLevel, bool active = true) {
    core::Employee employee;
    employee.id = id;
    employee.id_card = idCard;
    employee.name = name;
    employee.gender = gender;
    employee.position_level = positionLevel;
    employee.active = active;
    return employee;
}

bool amountEquals(double actual, double expected) {
    const double diff = actual - expected;
    return diff > -1e-9 && diff < 1e-9;
}

// ---------------------------------------------------------------- 初始化与 schema 约定

void runSchemaSection(TempDb& temp) {
    data::Database& db = temp.db();
    std::string err;

    check(scalarInt(db, "PRAGMA user_version") == 2, u8"初始化: user_version = 2");
    check(scalarInt(db, "PRAGMA foreign_keys") == 1, u8"初始化: 外键约束已开启");
    check(scalarInt(db, "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name IN "
                        "('salary_levels','bonus_levels','employees','attendance','complaints','payroll','audit_log','users')") == 8,
          u8"初始化: 8 张业务表全部创建（含 users）");
    check(scalarInt(db, "SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' AND name LIKE 'idx_%'") == 8,
          u8"初始化: 8 个索引全部创建（users 不新增索引）");
    check(scalarInt(db, "SELECT COUNT(*) FROM users") == 0, u8"初始化: users 表初始为空（默认账号由 AuthService 创建）");

    data::SettingsRepository settings(db);

    // 薪酬等级：1..10 → 5000..50000
    const std::vector<core::SalaryLevel> salaryLevels = settings.listSalaryLevels(err);
    bool salaryOk = salaryLevels.size() == 10 && err.empty();
    if (salaryOk) {
        for (std::size_t i = 0; i < salaryLevels.size(); ++i) {
            const int expectedLevel = static_cast<int>(i) + 1;
            if (salaryLevels[i].level != expectedLevel ||
                !amountEquals(salaryLevels[i].amount, 5000.0 * expectedLevel)) {
                salaryOk = false;
                break;
            }
        }
    }
    check(salaryOk, u8"初始化: 薪酬等级 10 条（1→5000 … 10→50000）", err);

    // 奖励等级：1..3 → 5000/10000/15000
    const std::vector<core::BonusLevel> bonusLevels = settings.listBonusLevels(err);
    bool bonusOk = bonusLevels.size() == 3 && err.empty();
    if (bonusOk) {
        for (std::size_t i = 0; i < bonusLevels.size(); ++i) {
            const int expectedLevel = static_cast<int>(i) + 1;
            if (bonusLevels[i].level != expectedLevel ||
                !amountEquals(bonusLevels[i].amount, 5000.0 * expectedLevel)) {
                bonusOk = false;
                break;
            }
        }
    }
    check(bonusOk, u8"初始化: 出勤奖励等级 3 条（1→5000, 2→10000, 3→15000）", err);

    check(db.integrityCheck(err) && err.empty(), u8"初始化: integrityCheck 返回 ok", err);

    // WAL 日志模式：连接持有期间数据库旁应出现 -wal 文件
    std::error_code ec;
    check(std::filesystem::exists(std::filesystem::u8path(temp.path() + "-wal"), ec),
          u8"初始化: WAL 日志模式生效（存在 -wal 文件）");

    // 关闭后重开同一文件：不重复初始化、默认数据不重复
    db.close();
    check(!db.isOpen() && db.handle() == nullptr, u8"初始化: close 后 isOpen=false");
    std::string reopenErr;
    const bool reopened = db.open(temp.path(), reopenErr);
    check(reopened, u8"初始化: 重新打开同一数据库文件", reopenErr);
    if (reopened) {
        std::string initErr;
        check(db.initialize(initErr) && initErr.empty(), u8"初始化: 重开后 initialize 直接成功（版本已是 2）", initErr);
        std::string queryErr;
        const std::vector<core::SalaryLevel> levelsAgain = settings.listSalaryLevels(queryErr);
        const std::vector<core::BonusLevel> bonusesAgain = settings.listBonusLevels(queryErr);
        check(levelsAgain.size() == 10 && bonusesAgain.size() == 3 && queryErr.empty(),
              u8"初始化: 重开后默认字典数据不重复（10 + 3）", queryErr);
    }

    std::string dupErr;
    check(!db.open(temp.path(), dupErr) && contains(dupErr, u8"已经打开"), u8"初始化: 已打开状态下重复 open 被拒绝",
          dupErr);

    // 重开验证总数
    check(scalarInt(db, "SELECT COUNT(*) FROM salary_levels") == 10 &&
              scalarInt(db, "SELECT COUNT(*) FROM bonus_levels") == 3,
          u8"初始化: 重开后字典表行数仍为 10 / 3");
}

// ---------------------------------------------------------------- 员工档案

void runEmployeeSection(TempDb& temp) {
    data::Database& db = temp.db();
    data::EmployeeRepository repo(db);
    std::string err;

    const core::Employee e1 = makeEmployee(u8"E001", u8"TEST-ID-0001", u8"测试甲", core::Gender::Male, 1);
    const core::Employee e2 = makeEmployee(u8"E002", u8"TEST-ID-0002", u8"测试乙", core::Gender::Female, 3);
    const core::Employee e3 = makeEmployee(u8"E003", u8"TEST-ID-0003", u8"测试丙", core::Gender::Other, 3, false);

    check(repo.insert(e1, err) && err.empty(), u8"员工: 新增 E001 成功并清空错误", err);
    check(repo.insert(e2, err) && err.empty(), u8"员工: 新增 E002 成功", err);
    check(repo.insert(e3, err) && err.empty(), u8"员工: 新增 E003（离职）成功", err);

    // 重复工号
    const core::Employee dupId = makeEmployee(u8"E001", u8"TEST-ID-0101", u8"重复工号", core::Gender::Male, 2);
    bool ok = repo.insert(dupId, err);
    check(!ok && contains(err, u8"工号已存在"), u8"员工: 重复工号被拒绝并给出中文提示", err);

    // 重复身份证号
    const core::Employee dupCard = makeEmployee(u8"E004", u8"TEST-ID-0002", u8"重复证件", core::Gender::Male, 2);
    ok = repo.insert(dupCard, err);
    check(!ok && contains(err, u8"身份证号已存在"), u8"员工: 重复身份证号被拒绝并给出中文提示", err);
    check(!repo.findById(u8"E004", err).has_value(), u8"员工: 重复证件的新增失败后未写入 E004");

    // 职位级别必须存在于薪酬等级表（1-10）
    const core::Employee badLevel = makeEmployee(u8"E005", u8"TEST-ID-0005", u8"越界级别", core::Gender::Male, 99);
    ok = repo.insert(badLevel, err);
    check(!ok && contains(err, u8"职位级别"), u8"员工: 职位级别超出 1-10 被外键拒绝", err);

    // findById
    std::string findErr;
    const std::optional<core::Employee> found = repo.findById(u8"E001", findErr);
    const bool foundOk = found.has_value() && findErr.empty() && found->id == u8"E001" &&
                         found->id_card == u8"TEST-ID-0001" && found->name == u8"测试甲" &&
                         found->gender == core::Gender::Male && found->position_level == 1 && found->active &&
                         !found->created_at.empty() && !found->updated_at.empty();
    check(foundOk, u8"员工: findById 读回 E001 全部字段（含中文姓名/性别）", findErr);
    const std::optional<core::Employee> missing = repo.findById(u8"E999", findErr);
    check(!missing.has_value() && findErr.empty(), u8"员工: findById 不存在返回空且 error 为空", findErr);

    // list 过滤
    data::EmployeeFilter filter;
    std::string listErr;
    std::vector<core::Employee> list = repo.list(filter, listErr);
    check(list.size() == 3 && listErr.empty(), u8"员工: 无条件列表返回 3 人", listErr);

    filter.keyword = u8"E00";
    check(repo.list(filter, listErr).size() == 3, u8"员工: keyword 按工号模糊匹配（E00）", listErr);

    filter.keyword = u8"测试乙";
    list = repo.list(filter, listErr);
    check(list.size() == 1 && list[0].id == u8"E002", u8"员工: keyword 按姓名模糊匹配（测试乙）", listErr);

    filter.keyword = u8"E002";
    list = repo.list(filter, listErr);
    check(list.size() == 1 && list[0].name == u8"测试乙", u8"员工: keyword 精确工号匹配（E002）", listErr);

    filter.keyword = u8"查无此人";
    check(repo.list(filter, listErr).empty() && listErr.empty(), u8"员工: keyword 无匹配返回空列表", listErr);

    filter = data::EmployeeFilter();
    filter.onlyActive = true;
    list = repo.list(filter, listErr);
    check(list.size() == 2, u8"员工: onlyActive 只返回在职 2 人", listErr);

    filter = data::EmployeeFilter();
    filter.positionLevel = 3;
    check(repo.list(filter, listErr).size() == 2, u8"员工: positionLevel=3 返回 2 人", listErr);

    filter.onlyActive = true;
    list = repo.list(filter, listErr);
    check(list.size() == 1 && list[0].id == u8"E002", u8"员工: positionLevel=3 且仅在职返回 E002", listErr);

    filter = data::EmployeeFilter();
    filter.keyword = u8"测试";
    filter.onlyActive = true;
    check(repo.list(filter, listErr).size() == 2, u8"员工: keyword + onlyActive 组合过滤", listErr);

    // existsIdCard
    std::string cardErr;
    check(repo.existsIdCard(u8"TEST-ID-0002", std::string(), cardErr) && cardErr.empty(),
          u8"员工: existsIdCard 命中已有身份证号", cardErr);
    check(!repo.existsIdCard(u8"TEST-ID-0002", u8"E002", cardErr) && cardErr.empty(),
          u8"员工: existsIdCard 排除当前员工自身后不命中", cardErr);
    check(repo.existsIdCard(u8"TEST-ID-0002", u8"E001", cardErr),
          u8"员工: existsIdCard 排除其他员工时仍命中");
    check(!repo.existsIdCard(u8"TEST-ID-9999", std::string(), cardErr) && cardErr.empty(),
          u8"员工: existsIdCard 未命中返回 false", cardErr);

    // update：工号不变，其余字段更新
    const std::optional<core::Employee> before = repo.findById(u8"E002", findErr);
    core::Employee updated = e2;
    updated.name = u8"测试乙改";
    updated.position_level = 5;
    updated.gender = core::Gender::Other;
    check(repo.update(updated, err) && err.empty(), u8"员工: update 修改姓名/职位级别/性别", err);
    const std::optional<core::Employee> after = repo.findById(u8"E002", findErr);
    bool updateOk = after.has_value() && after->id == u8"E002" && after->id_card == u8"TEST-ID-0002" &&
                    after->name == u8"测试乙改" && after->position_level == 5 && after->gender == core::Gender::Other &&
                    after->active && !after->updated_at.empty();
    if (before.has_value() && after.has_value()) {
        updateOk = updateOk && before->created_at == after->created_at;  // 创建时间保持不变
    }
    check(updateOk, u8"员工: update 后工号不变、created_at 保留、新值生效", findErr);

    core::Employee conflict = updated;
    conflict.id_card = u8"TEST-ID-0001";
    ok = repo.update(conflict, err);
    check(!ok && contains(err, u8"身份证号已存在"), u8"员工: update 身份证号与他人冲突时报错", err);

    const core::Employee ghost = makeEmployee(u8"E999", u8"TEST-ID-0999", u8"不存在", core::Gender::Male, 1);
    ok = repo.update(ghost, err);
    check(!ok && contains(err, u8"不存在"), u8"员工: update 不存在的工号失败", err);

    // setActive
    check(repo.setActive(u8"E001", false, err) && err.empty(), u8"员工: setActive 置为离职", err);
    const std::optional<core::Employee> off = repo.findById(u8"E001", findErr);
    check(off.has_value() && !off->active, u8"员工: 离职后 active=false");
    filter = data::EmployeeFilter();
    filter.onlyActive = true;
    list = repo.list(filter, listErr);
    check(list.size() == 1 && list[0].id == u8"E002", u8"员工: 仅在职筛选排除刚离职的 E001", listErr);
    check(repo.setActive(u8"E001", true, err) && err.empty(), u8"员工: setActive 恢复在职", err);
    ok = repo.setActive(u8"E999", true, err);
    check(!ok && contains(err, u8"不存在"), u8"员工: setActive 不存在的工号失败", err);

    // 无业务记录 → hasBusinessRecords 为 false，可物理删除
    std::string bizErr;
    check(!repo.hasBusinessRecords(u8"E003", bizErr) && bizErr.empty(),
          u8"员工: 无考勤/投诉/薪酬时 hasBusinessRecords=false", bizErr);

    const core::Employee e4 = makeEmployee(u8"E004", u8"TEST-ID-0004", u8"测试丁", core::Gender::Male, 2);
    check(repo.insert(e4, err) && err.empty(), u8"员工: 新增 E004 用于删除测试", err);
    check(repo.remove(u8"E004", err) && err.empty(), u8"员工: remove 删除无业务记录的员工", err);
    check(!repo.findById(u8"E004", findErr).has_value(), u8"员工: 删除后 findById 查不到 E004");
    ok = repo.remove(u8"E004", err);
    check(!ok && contains(err, u8"不存在"), u8"员工: 重复删除不存在的工号失败", err);
}

// ---------------------------------------------------------------- 考勤记录

void runAttendanceSection(TempDb& temp) {
    data::Database& db = temp.db();
    data::AttendanceRepository repo(db);
    std::string err;

    core::AttendanceRecord r;
    r.employee_id = u8"E001";
    r.work_date = u8"2026-01-05";
    r.status = core::AttendanceStatus::Normal;
    r.note = u8"正常出勤";
    check(repo.upsert(r, err) && err.empty(), u8"考勤: upsert 新增 E001 2026-01-05", err);

    r.work_date = u8"2026-01-06";
    r.status = core::AttendanceStatus::LateOrEarly;
    r.late_start = u8"09:05";
    r.early_end = std::string();
    r.note = u8"迟到";
    check(repo.upsert(r, err) && err.empty(), u8"考勤: upsert 新增 E001 2026-01-06（仅迟到）", err);

    core::AttendanceRecord r2;
    r2.employee_id = u8"E002";
    r2.work_date = u8"2026-01-05";
    r2.status = core::AttendanceStatus::HolidayOvertime;
    r2.note = u8"节假日加班";
    check(repo.upsert(r2, err) && err.empty(), u8"考勤: upsert 新增 E002 2026-01-05", err);

    core::AttendanceRecord r3;
    r3.employee_id = u8"E001";
    r3.work_date = u8"2026-02-02";
    r3.status = core::AttendanceStatus::WeekendOvertime;
    r3.note = u8"周末加班";
    check(repo.upsert(r3, err) && err.empty(), u8"考勤: upsert 新增 E001 2026-02-02", err);

    // 按月份筛选 + 排序：work_date DESC, id DESC
    data::AttendanceFilter filter;
    filter.period = u8"2026-01";
    std::string listErr;
    std::vector<core::AttendanceRecord> jan = repo.list(filter, listErr);
    const bool janOk = jan.size() == 3 && listErr.empty() && jan[0].employee_id == u8"E001" &&
                       jan[0].work_date == u8"2026-01-06" && jan[1].employee_id == u8"E002" &&
                       jan[1].work_date == u8"2026-01-05" && jan[1].note == u8"节假日加班" &&
                       jan[2].employee_id == u8"E001" && jan[2].work_date == u8"2026-01-05";
    check(janOk, u8"考勤: 按 2026-01 筛选得 3 条且按日期/编号倒序", listErr);

    filter.employeeId = u8"E001";
    check(repo.list(filter, listErr).size() == 2, u8"考勤: 月份 + 员工过滤得 2 条", listErr);

    filter = data::AttendanceFilter();
    filter.employeeId = u8"E002";
    check(repo.list(filter, listErr).size() == 1, u8"考勤: 仅按员工过滤得 1 条", listErr);

    filter = data::AttendanceFilter();
    check(repo.list(filter, listErr).size() == 4, u8"考勤: 无过滤返回全部 4 条", listErr);

    filter.period = u8"2026-02";
    check(repo.list(filter, listErr).size() == 1, u8"考勤: 按 2026-02 筛选得 1 条", listErr);

    filter.period = u8"2026-03";
    check(repo.list(filter, listErr).empty() && listErr.empty(), u8"考勤: 无记录月份返回空列表", listErr);

    // findByEmployeeDate
    std::string findErr;
    const std::optional<core::AttendanceRecord> late = repo.findByEmployeeDate(u8"E001", u8"2026-01-06", findErr);
    const bool lateOk = late.has_value() && findErr.empty() && late->status == core::AttendanceStatus::LateOrEarly &&
                        late->late_start == u8"09:05" && late->early_end.empty() && late->note == u8"迟到" &&
                        !late->created_at.empty() && !late->updated_at.empty();
    check(lateOk, u8"考勤: findByEmployeeDate 读回迟到记录（early_end 为空串）", findErr);

    const std::optional<core::AttendanceRecord> none = repo.findByEmployeeDate(u8"E003", u8"2026-01-06", findErr);
    check(!none.has_value() && findErr.empty(), u8"考勤: findByEmployeeDate 未命中返回空且 error 为空", findErr);

    // 空串时间以 NULL 存储
    check(scalarInt(db, "SELECT (late_start IS NULL) AND (early_end IS NULL) FROM attendance "
                        "WHERE employee_id = 'E002' AND work_date = '2026-01-05'") == 1,
          u8"考勤: late_start/early_end 空串按 NULL 存储");

    // 同员工同日期再次 upsert → 更新而不是新增
    core::AttendanceRecord again;
    again.employee_id = u8"E001";
    again.work_date = u8"2026-01-06";
    again.status = core::AttendanceStatus::Leave;
    again.note = u8"改为请假";
    check(repo.upsert(again, err) && err.empty(), u8"考勤: 同员工同日期再次 upsert 走更新", err);

    filter = data::AttendanceFilter();
    filter.period = u8"2026-01";
    check(repo.list(filter, listErr).size() == 3, u8"考勤: 重复 upsert 后 2026-01 仍为 3 条", listErr);
    check(scalarInt(db, "SELECT COUNT(*) FROM attendance WHERE employee_id = 'E001' AND work_date = '2026-01-06'") == 1,
          u8"考勤: 唯一约束保证同员工同日期仅 1 条记录");

    const std::optional<core::AttendanceRecord> changed = repo.findByEmployeeDate(u8"E001", u8"2026-01-06", findErr);
    const bool changedOk = changed.has_value() && changed->status == core::AttendanceStatus::Leave &&
                           changed->late_start.empty() && changed->early_end.empty() &&
                           changed->note == u8"改为请假" && (!late.has_value() || changed->id == late->id);
    check(changedOk, u8"考勤: 重复 upsert 更新状态/时间/备注并保留原记录编号", findErr);
    check(scalarInt(db, "SELECT late_start IS NULL FROM attendance WHERE employee_id = 'E001' AND work_date = '2026-01-06'") == 1,
          u8"考勤: 更新为空串后 late_start 恢复为 NULL");

    // 约束失败路径
    core::AttendanceRecord badEmp = again;
    badEmp.employee_id = u8"E999";
    badEmp.work_date = u8"2026-01-07";
    bool ok = repo.upsert(badEmp, err);
    check(!ok && contains(err, u8"员工不存在"), u8"考勤: 不存在的工号被外键约束拒绝并给出中文提示", err);

    core::AttendanceRecord badDate = again;
    badDate.work_date = u8"2026-13-40";
    ok = repo.upsert(badDate, err);
    check(!ok && contains(err, u8"日期"), u8"考勤: 非法日期被 CHECK 约束拒绝", err);

    core::AttendanceRecord badStatus = again;
    badStatus.work_date = u8"2026-01-09";
    badStatus.status = static_cast<core::AttendanceStatus>(9);
    ok = repo.upsert(badStatus, err);
    check(!ok && contains(err, u8"状态"), u8"考勤: 非法状态值（9）被 CHECK 约束拒绝", err);

    check(scalarInt(db, "SELECT COUNT(*) FROM attendance") == 4, u8"考勤: 失败写入后总记录数仍为 4");

    // remove
    core::AttendanceRecord tempRecord;
    tempRecord.employee_id = u8"E003";
    tempRecord.work_date = u8"2026-01-08";
    tempRecord.status = core::AttendanceStatus::Normal;
    tempRecord.note = u8"待删除";
    check(repo.upsert(tempRecord, err) && err.empty(), u8"考勤: 新增 E003 待删除记录", err);
    const std::optional<core::AttendanceRecord> created = repo.findByEmployeeDate(u8"E003", u8"2026-01-08", findErr);
    check(created.has_value(), u8"考勤: 读取 E003 待删除记录成功");
    const long long createdId = created.has_value() ? created->id : 0;
    check(repo.remove(createdId, err) && err.empty(), u8"考勤: remove 按编号删除成功", err);
    check(!repo.findByEmployeeDate(u8"E003", u8"2026-01-08", findErr).has_value(), u8"考勤: 删除后按员工/日期查询为空");
    ok = repo.remove(createdId, err);
    check(!ok && contains(err, u8"不存在"), u8"考勤: remove 不存在的编号失败", err);

    // 员工存在业务记录（考勤）时 hasBusinessRecords=true
    data::EmployeeRepository empRepo(db);
    std::string bizErr;
    check(empRepo.hasBusinessRecords(u8"E001", bizErr) && bizErr.empty(),
          u8"员工: 有考勤记录时 hasBusinessRecords=true", bizErr);
    check(!empRepo.hasBusinessRecords(u8"E003", bizErr) && bizErr.empty(),
          u8"员工: 无任何业务记录时 hasBusinessRecords=false", bizErr);
}

// ---------------------------------------------------------------- 薪酬 / 奖励等级设置

void runSettingsSection(TempDb& temp) {
    data::Database& db = temp.db();
    data::SettingsRepository repo(db);
    std::string err;

    // 修改薪酬等级
    check(repo.updateSalaryLevel(2, 12345.5, err) && err.empty(), u8"设置: updateSalaryLevel(2, 12345.5) 成功", err);
    std::vector<core::SalaryLevel> salaryLevels = repo.listSalaryLevels(err);
    bool updatedOk = salaryLevels.size() == 10 && err.empty();
    if (updatedOk) {
        updatedOk = salaryLevels[1].level == 2 && amountEquals(salaryLevels[1].amount, 12345.5) &&
                    amountEquals(salaryLevels[0].amount, 5000.0) && amountEquals(salaryLevels[9].amount, 50000.0);
    }
    check(updatedOk, u8"设置: 修改后列表读回新金额且其余等级不变", err);

    // 越界级别 / 不存在级别
    bool ok = repo.updateSalaryLevel(11, 100.0, err);
    check(!ok && contains(err, u8"不存在"), u8"设置: 薪酬等级 11 不存在（只更新不新增）", err);
    ok = repo.updateSalaryLevel(0, 100.0, err);
    check(!ok && contains(err, u8"不存在"), u8"设置: 薪酬等级 0 不存在", err);

    // 金额为负触发 CHECK
    ok = repo.updateSalaryLevel(3, -1.0, err);
    check(!ok && contains(err, u8"负"), u8"设置: 薪酬等级金额为负被 CHECK 拒绝", err);
    salaryLevels = repo.listSalaryLevels(err);
    check(salaryLevels.size() == 10 && amountEquals(salaryLevels[2].amount, 15000.0),
          u8"设置: 失败的金额修改未生效（等级 3 仍为 15000）");

    // 奖励等级
    check(repo.updateBonusLevel(1, 6000.0, err) && err.empty(), u8"设置: updateBonusLevel(1, 6000) 成功", err);
    const std::vector<core::BonusLevel> bonusLevels = repo.listBonusLevels(err);
    bool bonusOk = bonusLevels.size() == 3 && err.empty();
    if (bonusOk) {
        bonusOk = bonusLevels[0].level == 1 && amountEquals(bonusLevels[0].amount, 6000.0) &&
                  amountEquals(bonusLevels[1].amount, 10000.0) && amountEquals(bonusLevels[2].amount, 15000.0);
    }
    check(bonusOk, u8"设置: 奖励等级列表读回 6000/10000/15000", err);

    ok = repo.updateBonusLevel(4, 100.0, err);
    check(!ok && contains(err, u8"不存在"), u8"设置: 奖励等级 4 不存在（只更新不新增）", err);
    ok = repo.updateBonusLevel(2, -0.01, err);
    check(!ok && contains(err, u8"负"), u8"设置: 奖励等级金额为负被 CHECK 拒绝", err);
    check(scalarInt(db, "SELECT COUNT(*) FROM bonus_levels") == 3, u8"设置: 失败的更新未新增奖励等级行");
}

// ---------------------------------------------------------------- 投诉

void runComplaintSection(TempDb& temp) {
    data::Database& db = temp.db();
    data::ComplaintRepository repo(db);
    std::string err;

    core::Complaint c1;
    c1.employee_id = u8"E001";
    c1.content = u8"测试投诉一";
    c1.created_date = u8"2026-01-10";
    long long id1 = -1;
    check(repo.insert(c1, &id1, err) && err.empty() && id1 > 0, u8"投诉: insert 新增投诉一并返回自增编号", err);

    core::Complaint c2;
    c2.employee_id = u8"E002";
    c2.content = u8"测试投诉二";
    c2.created_date = u8"2026-01-11";
    long long id2 = -1;
    check(repo.insert(c2, &id2, err) && err.empty() && id2 > id1, u8"投诉: insert 新增投诉二（编号递增）", err);

    core::Complaint c3;
    c3.employee_id = u8"E001";
    c3.content = u8"测试投诉三";
    c3.created_date = u8"2026-01-12";
    long long id3 = -1;
    check(repo.insert(c3, &id3, err) && err.empty() && id3 > id2, u8"投诉: insert 新增投诉三", err);

    // 失败路径：工号无效 / 日期非法
    core::Complaint badEmp = c1;
    badEmp.employee_id = u8"E999";
    long long badId = -1;
    bool ok = repo.insert(badEmp, &badId, err);
    check(!ok && contains(err, u8"员工不存在") && badId == 0, u8"投诉: 不存在的工号被外键拒绝（newId 归零）", err);

    core::Complaint badDate = c1;
    badDate.created_date = u8"2026/01/10";
    ok = repo.insert(badDate, nullptr, err);
    check(!ok && contains(err, u8"日期"), u8"投诉: 非法日期被 CHECK 拒绝（允许 newId 传空）", err);

    check(scalarInt(db, "SELECT handled_date IS NULL FROM complaints WHERE id = " + std::to_string(id1)) == 1,
          u8"投诉: handled_date 空串按 NULL 存储");

    // 列表与过滤：按 id DESC
    std::string listErr;
    std::vector<core::Complaint> all = repo.list(-1, listErr);
    const bool allOk = all.size() == 3 && listErr.empty() && all[0].id == id3 && all[1].id == id2 &&
                       all[2].id == id1 && all[2].employee_id == u8"E001" && all[2].content == u8"测试投诉一" &&
                       all[2].created_date == u8"2026-01-10" && all[2].handling_message.empty() &&
                       all[2].handled_date.empty() && !all[2].is_solved;
    check(allOk, u8"投诉: list(-1) 返回 3 条且按编号倒序，未处理字段为空串", listErr);

    check(repo.list(0, listErr).size() == 3 && listErr.empty(), u8"投诉: list(0) 未解决 3 条", listErr);
    check(repo.list(1, listErr).empty() && listErr.empty(), u8"投诉: list(1) 已解决 0 条", listErr);

    // resolve 投诉一
    check(repo.resolve(id1, u8"已协调处理", u8"2026-01-15", err) && err.empty(), u8"投诉: resolve 标记已解决成功", err);
    std::vector<core::Complaint> unsolved = repo.list(0, listErr);
    std::vector<core::Complaint> solved = repo.list(1, listErr);
    check(unsolved.size() == 2 && solved.size() == 1 && listErr.empty(), u8"投诉: resolve 后未解决 2 条、已解决 1 条",
          listErr);
    const bool solvedOk = solved.size() == 1 && solved[0].id == id1 && solved[0].is_solved &&
                          solved[0].handling_message == u8"已协调处理" && solved[0].handled_date == u8"2026-01-15" &&
                          solved[0].content == u8"测试投诉一";
    check(solvedOk, u8"投诉: 已解决记录读回处理意见/处理日期/标记");

    // resolve 投诉二：处理日期留空 → NULL
    check(repo.resolve(id2, u8"已电话沟通", std::string(), err) && err.empty(), u8"投诉: resolve 投诉二（处理日期为空）", err);
    solved = repo.list(1, listErr);
    bool secondOk = solved.size() == 2 && listErr.empty();
    if (secondOk) {
        const core::Complaint& record = (solved[0].id == id2) ? solved[0] : solved[1];
        secondOk = record.id == id2 && record.is_solved && record.handling_message == u8"已电话沟通" &&
                   record.handled_date.empty();
    }
    check(secondOk, u8"投诉: 处理日期空串读回为空串", listErr);
    check(scalarInt(db, "SELECT handled_date IS NULL FROM complaints WHERE id = " + std::to_string(id2)) == 1,
          u8"投诉: 处理日期空串按 NULL 存储");

    // resolve 不存在的编号
    ok = repo.resolve(999999, u8"无法处理", u8"2026-01-16", err);
    check(!ok && contains(err, u8"投诉不存在"), u8"投诉: resolve 不存在编号失败并提示投诉不存在", err);

    // insert 直接写入已解决记录
    core::Complaint c4;
    c4.employee_id = u8"E002";
    c4.content = u8"测试投诉四（直接已解决）";
    c4.created_date = u8"2026-01-13";
    c4.handling_message = u8"直接处理";
    c4.handled_date = u8"2026-01-14";
    c4.is_solved = true;
    long long id4 = -1;
    check(repo.insert(c4, &id4, err) && err.empty() && id4 > id3, u8"投诉: insert 直接写入已解决记录", err);
    solved = repo.list(1, listErr);
    const bool c4Ok = solved.size() == 3 && listErr.empty() && solved[0].id == id4 && solved[0].is_solved &&
                      solved[0].handled_date == u8"2026-01-14" && solved[0].handling_message == u8"直接处理";
    check(c4Ok, u8"投诉: 直接已解决的记录读回 is_solved=true 及处理字段", listErr);
    check(repo.list(-1, listErr).size() == 4 && repo.list(0, listErr).size() == 1 && listErr.empty(),
          u8"投诉: 最终 list(-1)=4、list(0)=1", listErr);
}

// ---------------------------------------------------------------- 月度薪酬

void runPayrollSection(TempDb& temp) {
    data::Database& db = temp.db();
    data::PayrollRepository repo(db);
    std::string err;

    std::string existsErr;
    check(!repo.existsPeriod(u8"2026-01", existsErr) && existsErr.empty(),
          u8"薪酬: 未结算月份 existsPeriod=false 且 error 为空", existsErr);

    core::PayrollItem p1;
    p1.period = u8"2026-01";
    p1.employee_id = u8"E001";
    p1.base_salary = 5000.0;
    p1.late_early_count = 1;
    p1.deduction = 250.0;
    p1.weekend_overtime_days = 2;
    p1.holiday_overtime_days = 1;
    p1.overtime_pay = 987.65;
    p1.total = 5737.65;
    check(repo.insert(p1, err) && err.empty(), u8"薪酬: insert 2026-01 E001 成功", err);

    core::PayrollItem p2;
    p2.period = u8"2026-01";
    p2.employee_id = u8"E002";
    p2.base_salary = 25000.0;
    p2.total = 25000.0;
    check(repo.insert(p2, err) && err.empty(), u8"薪酬: insert 2026-01 E002 成功", err);

    core::PayrollItem p3;
    p3.period = u8"2025-12";
    p3.employee_id = u8"E001";
    p3.base_salary = 5000.0;
    p3.bonus_level = 2;
    p3.bonus = 10000.0;
    p3.total = 15000.0;
    check(repo.insert(p3, err) && err.empty(), u8"薪酬: insert 2025-12 E001（含年度奖励等级 2）成功", err);

    core::PayrollItem p4;
    p4.period = u8"2026-02";
    p4.employee_id = u8"E003";
    p4.base_salary = 15000.0;
    p4.total = 15000.0;
    check(repo.insert(p4, err) && err.empty(), u8"薪酬: insert 2026-02 E003（用于业务记录检查）成功", err);

    // 失败路径
    bool ok = repo.insert(p1, err);
    check(!ok && contains(err, u8"已存在"), u8"薪酬: 重复主键（同月同员工）被拒绝并给出中文提示", err);

    core::PayrollItem badEmp = p1;
    badEmp.period = u8"2026-03";
    badEmp.employee_id = u8"E999";
    ok = repo.insert(badEmp, err);
    check(!ok && contains(err, u8"员工不存在"), u8"薪酬: 不存在的工号被外键拒绝", err);

    core::PayrollItem badPeriod = p1;
    badPeriod.period = u8"2026-13";
    badPeriod.employee_id = u8"E002";
    ok = repo.insert(badPeriod, err);
    check(!ok && contains(err, u8"月份"), u8"薪酬: 非法月份（2026-13）被 CHECK 拒绝", err);

    core::PayrollItem badAmount = p1;
    badAmount.period = u8"2026-03";
    badAmount.base_salary = -1.0;
    ok = repo.insert(badAmount, err);
    check(!ok && contains(err, u8"负数"), u8"薪酬: 负基本工资被 CHECK 拒绝", err);

    core::PayrollItem badDays = p1;
    badDays.period = u8"2026-03";
    badDays.weekend_overtime_days = -1;
    ok = repo.insert(badDays, err);
    check(!ok && contains(err, u8"负数"), u8"薪酬: 负加班天数被 CHECK 拒绝", err);

    check(!repo.existsPeriod(u8"2026-03", existsErr) && existsErr.empty(), u8"薪酬: 失败写入后 2026-03 仍不存在");

    // existsPeriod
    check(repo.existsPeriod(u8"2026-01", existsErr) && existsErr.empty(), u8"薪酬: existsPeriod(2026-01)=true", existsErr);
    check(!repo.existsPeriod(u8"2026-12", existsErr) && existsErr.empty(), u8"薪酬: existsPeriod(2026-12)=false", existsErr);

    // listByPeriod：按员工工号升序，字段完整回读
    std::string listErr;
    std::vector<core::PayrollItem> jan = repo.listByPeriod(u8"2026-01", listErr);
    bool janOk = jan.size() == 2 && listErr.empty() && jan[0].employee_id == u8"E001" &&
                 jan[1].employee_id == u8"E002" && jan[0].period == u8"2026-01";
    if (janOk) {
        const core::PayrollItem& a = jan[0];
        janOk = amountEquals(a.base_salary, 5000.0) && a.late_early_count == 1 && amountEquals(a.deduction, 250.0) &&
                a.weekend_overtime_days == 2 && a.holiday_overtime_days == 1 &&
                amountEquals(a.overtime_pay, 987.65) && !a.bonus_level.has_value() && amountEquals(a.bonus, 0.0) &&
                amountEquals(a.total, 5737.65) && !a.generated_at.empty();
        janOk = janOk && jan[1].employee_id == u8"E002" && amountEquals(jan[1].base_salary, 25000.0) &&
                !jan[1].bonus_level.has_value() && amountEquals(jan[1].total, 25000.0) && !jan[1].generated_at.empty();
    }
    check(janOk, u8"薪酬: listByPeriod(2026-01) 返回 2 条并按工号升序，字段完整（bonus_level 为空）", listErr);

    const std::vector<core::PayrollItem> emptyPeriod = repo.listByPeriod(u8"2026-12", listErr);
    check(emptyPeriod.empty() && listErr.empty(), u8"薪酬: listByPeriod 无记录月份返回空列表", listErr);

    // listByEmployee：按月份升序
    std::vector<core::PayrollItem> e1Items = repo.listByEmployee(u8"E001", listErr);
    const bool e1Ok = e1Items.size() == 2 && listErr.empty() && e1Items[0].period == u8"2025-12" &&
                      e1Items[1].period == u8"2026-01" && e1Items[0].bonus_level.has_value() &&
                      *e1Items[0].bonus_level == 2 && amountEquals(e1Items[0].bonus, 10000.0) &&
                      amountEquals(e1Items[0].total, 15000.0) && !e1Items[1].bonus_level.has_value();
    check(e1Ok, u8"薪酬: listByEmployee(E001) 按月份升序返回 2 条，奖励等级/奖金回读正确", listErr);

    check(repo.listByEmployee(u8"E999", listErr).empty() && listErr.empty(), u8"薪酬: listByEmployee 无记录返回空",
          listErr);

    // 员工无考勤/投诉，仅有薪酬记录 → hasBusinessRecords=true；删除该月薪酬后恢复 false
    data::EmployeeRepository empRepo(db);
    std::string bizErr;
    check(empRepo.hasBusinessRecords(u8"E003", bizErr) && bizErr.empty(), u8"薪酬: 仅有薪酬记录算业务记录（E003）",
          bizErr);
    check(repo.deletePeriod(u8"2026-02", err) && err.empty(), u8"薪酬: deletePeriod(2026-02) 成功", err);
    check(!repo.existsPeriod(u8"2026-02", existsErr), u8"薪酬: 删除后 existsPeriod(2026-02)=false");
    check(!empRepo.hasBusinessRecords(u8"E003", bizErr) && bizErr.empty(), u8"薪酬: 删除薪酬后 E003 不再有业务记录",
          bizErr);

    // deletePeriod：整体删除某月
    check(repo.deletePeriod(u8"2026-01", err) && err.empty(), u8"薪酬: deletePeriod(2026-01) 成功", err);
    check(!repo.existsPeriod(u8"2026-01", existsErr), u8"薪酬: 删除后 existsPeriod(2026-01)=false");
    check(repo.listByPeriod(u8"2026-01", listErr).empty() && listErr.empty(), u8"薪酬: 删除后 listByPeriod 为空",
          listErr);
    e1Items = repo.listByEmployee(u8"E001", listErr);
    check(e1Items.size() == 1 && e1Items[0].period == u8"2025-12",
          u8"薪酬: 删除 2026-01 后 E001 仅剩 2025-12 一条", listErr);
    check(repo.deletePeriod(u8"2026-01", err) && err.empty(), u8"薪酬: deletePeriod 对无记录月份幂等成功", err);

    // 有薪酬记录（RESTRICT）的员工不可物理删除
    ok = empRepo.remove(u8"E001", err);
    check(!ok && contains(err, u8"薪酬记录"), u8"员工: 存在薪酬记录时 remove 被 RESTRICT 拒绝并提示改离职", err);
    check(empRepo.findById(u8"E001", bizErr).has_value(), u8"员工: RESTRICT 失败后 E001 仍存在");
}

// ---------------------------------------------------------------- 审计日志

void runAuditSection(TempDb& temp) {
    data::Database& db = temp.db();
    data::AuditRepository repo(db);
    std::string err;

    check(repo.add(u8"admin", u8"employee.add", u8"新增员工 E001（测试甲）", err) && err.empty(),
          u8"审计: add 写入 employee.add", err);
    check(repo.add(u8"clerk", u8"attendance.save", u8"保存考勤 E001 2026-01-05", err) && err.empty(),
          u8"审计: add 写入 attendance.save", err);
    check(repo.add(u8"employee", u8"complaint.submit", std::string(), err) && err.empty(),
          u8"审计: add 写入 complaint.submit（详情为空）", err);

    std::string listErr;
    std::vector<data::AuditEntry> recent = repo.listRecent(10, listErr);
    bool recentOk = recent.size() == 3 && listErr.empty();
    if (recentOk) {
        recentOk = recent[0].action == u8"complaint.submit" && recent[0].actorRole == u8"employee" &&
                   recent[0].detail.empty() && recent[1].action == u8"attendance.save" &&
                   recent[1].actorRole == u8"clerk" && !recent[1].detail.empty() && recent[2].action == u8"employee.add" &&
                   recent[2].id > 0 && recent[2].id < recent[1].id && recent[1].id < recent[0].id &&
                   !recent[0].at.empty();
    }
    check(recentOk, u8"审计: listRecent(10) 按编号倒序返回 3 条且字段完整", listErr);

    const std::vector<data::AuditEntry> two = repo.listRecent(2, listErr);
    check(two.size() == 2 && listErr.empty() && two[0].action == u8"complaint.submit" &&
              two[1].action == u8"attendance.save",
          u8"审计: listRecent(2) 只返回最近 2 条", listErr);

    check(repo.listRecent(0, listErr).size() == 3 && listErr.empty(), u8"审计: limit<=0 默认 50（这里 3 条）", listErr);
    check(repo.listRecent(-5, listErr).size() == 3 && listErr.empty(), u8"审计: 负数 limit 走默认值", listErr);
    check(repo.listRecent(10000, listErr).size() == 3 && listErr.empty(), u8"审计: 超大 limit 被钳制为 500 后仍正常返回",
          listErr);
    check(scalarInt(db, "SELECT COUNT(*) FROM audit_log") == 3, u8"审计: 表中恰有 3 条日志");
}

// ---------------------------------------------------------------- 事务

void runTransactionSection(TempDb& temp) {
    data::Database& db = temp.db();
    data::EmployeeRepository repo(db);
    std::string err;

    data::EmployeeFilter all;
    std::string listErr;
    const std::size_t employeesBefore = repo.list(all, listErr).size();

    // begin + insert + rollback → 数据不存在
    check(db.begin(err) && err.empty(), u8"事务: begin 开启事务", err);
    bool ok = db.begin(err);
    check(!ok && contains(err, u8"事务"), u8"事务: 事务中重复 begin 被拒绝", err);

    const core::Employee rolled = makeEmployee(u8"E101", u8"TEST-ID-0101", u8"回滚测试", core::Gender::Male, 2);
    check(repo.insert(rolled, err) && err.empty(), u8"事务: 事务内插入 E101 成功", err);
    std::string findErr;
    check(repo.findById(u8"E101", findErr).has_value(), u8"事务: 提交前事务内可查到 E101");
    db.rollback();
    const std::optional<core::Employee> afterRollback = repo.findById(u8"E101", findErr);
    check(!afterRollback.has_value() && findErr.empty(), u8"事务: rollback 后 E101 不存在", findErr);
    const std::size_t employeesAfterRollback = repo.list(all, listErr).size();
    check(employeesAfterRollback == employeesBefore, u8"事务: rollback 后员工总数恢复为 " +
              std::to_string(employeesBefore));

    // begin + insert + commit → 数据存在
    check(db.begin(err) && err.empty(), u8"事务: 第二次 begin 成功", err);
    const core::Employee committed = makeEmployee(u8"E102", u8"TEST-ID-0102", u8"提交测试", core::Gender::Female, 2);
    check(repo.insert(committed, err) && err.empty(), u8"事务: 事务内插入 E102 成功", err);
    check(db.commit(err) && err.empty(), u8"事务: commit 提交成功", err);
    const std::optional<core::Employee> afterCommit = repo.findById(u8"E102", findErr);
    check(afterCommit.has_value() && afterCommit->name == u8"提交测试", u8"事务: commit 后 E102 可查询");

    // 无事务时的 commit / rollback
    ok = db.commit(err);
    check(!ok && contains(err, u8"事务"), u8"事务: 无进行中事务时 commit 失败", err);
    db.rollback();  // 安全无操作
    check(repo.findById(u8"E102", findErr).has_value(), u8"事务: 无事务时 rollback 为安全无操作，已提交数据仍在");

    // 事务开启失败后原事务仍可继续提交
    check(db.begin(err) && err.empty(), u8"事务: 第三次 begin 成功", err);
    const core::Employee second = makeEmployee(u8"E103", u8"TEST-ID-0103", u8"嵌套检查", core::Gender::Other, 2);
    check(repo.insert(second, err) && err.empty(), u8"事务: 事务内插入 E103 成功", err);
    ok = db.begin(err);
    check(!ok && contains(err, u8"事务"), u8"事务: 嵌套 begin 被拒绝但原事务不受影响", err);
    check(db.commit(err) && err.empty(), u8"事务: 嵌套 begin 失败后原事务 commit 成功", err);
    const std::optional<core::Employee> afterSecond = repo.findById(u8"E103", findErr);
    check(afterSecond.has_value() && afterSecond->name == u8"嵌套检查", u8"事务: E103 已随原事务提交");
}

// ---------------------------------------------------------------- 备份与恢复

void runBackupSection(TempDb& temp) {
    data::Database& db = temp.db();
    std::string err;

    check(db.integrityCheck(err) && err.empty(), u8"备份: 源库 integrityCheck 通过", err);

    // 目标父目录不存在时自动创建
    const std::string backupPath = temp.filePath(u8"backup/2026/payroll-copy.db");
    check(db.backupTo(backupPath, err) && err.empty(), u8"备份: backupTo 成功（自动创建多级父目录）", err);

    std::error_code ec;
    const std::filesystem::path backupFsPath = std::filesystem::u8path(backupPath);
    const bool exists = std::filesystem::exists(backupFsPath, ec);
    const bool nonEmpty = exists && std::filesystem::file_size(backupFsPath, ec) > 0;
    check(exists && nonEmpty && !ec, u8"备份: 备份文件存在且非空");

    // 用 Database 独立打开备份并校验
    {
        data::Database restored;
        std::string openErr;
        const bool openedOk = restored.open(backupPath, openErr);
        check(openedOk, u8"备份: 备份文件可用 Database 独立打开", openErr);
        if (openedOk) {
            std::string checkErr;
            check(restored.integrityCheck(checkErr) && checkErr.empty(), u8"备份: 备份库 integrityCheck 通过", checkErr);

            std::string initErr;
            check(restored.initialize(initErr) && initErr.empty(), u8"备份: 备份库 initialize 识别为 v2 直接成功", initErr);

            data::EmployeeRepository srcEmp(db);
            data::EmployeeRepository dstEmp(restored);
            data::EmployeeFilter filter;
            std::string srcErr;
            std::string dstErr;
            const std::size_t srcCount = srcEmp.list(filter, srcErr).size();
            const std::size_t dstCount = dstEmp.list(filter, dstErr).size();
            check(srcCount > 0 && dstCount == srcCount && srcErr.empty() && dstErr.empty(),
                  u8"备份: 备份库员工数量与源库一致", dstErr);

            std::string findErr;
            const std::optional<core::Employee> copied = dstEmp.findById(u8"E001", findErr);
            check(copied.has_value() && copied->name == u8"测试甲" && copied->id_card == u8"TEST-ID-0001" &&
                      findErr.empty(),
                  u8"备份: 备份库包含员工 E001 且字段正确", findErr);

            data::AttendanceRepository srcAtt(db);
            data::AttendanceRepository dstAtt(restored);
            data::AttendanceFilter attFilter;
            attFilter.period = u8"2026-01";
            std::string srcAttErr;
            std::string dstAttErr;
            const std::size_t srcAttCount = srcAtt.list(attFilter, srcAttErr).size();
            const std::size_t dstAttCount = dstAtt.list(attFilter, dstAttErr).size();
            check(srcAttCount == 3 && dstAttCount == srcAttCount && dstAttErr.empty(),
                  u8"备份: 备份库 2026-01 考勤记录数量一致", dstAttErr);

            data::SettingsRepository dstSettings(restored);
            std::string setErr;
            const std::vector<core::SalaryLevel> levels = dstSettings.listSalaryLevels(setErr);
            check(levels.size() == 10 && amountEquals(levels[0].amount, 5000.0) && setErr.empty(),
                  u8"备份: 备份库薪酬等级完整（10 条）", setErr);
        }
    }

    // 覆盖已有备份：源库新增记录后再次备份到同一路径
    data::EmployeeRepository srcEmp(db);
    std::string insertErr;
    const core::Employee extra = makeEmployee(u8"E120", u8"TEST-ID-0120", u8"备份新增", core::Gender::Male, 4);
    check(srcEmp.insert(extra, insertErr) && insertErr.empty(), u8"备份: 源库新增 E120 用于覆盖备份测试", insertErr);
    check(db.backupTo(backupPath, err) && err.empty(), u8"备份: 覆盖已有备份文件成功", err);
    {
        data::Database restored;
        std::string openErr;
        const bool openedOk = restored.open(backupPath, openErr);
        check(openedOk, u8"备份: 覆盖后的备份文件可打开", openErr);
        if (openedOk) {
            data::EmployeeRepository dstEmp(restored);
            std::string findErr;
            check(dstEmp.findById(u8"E120", findErr).has_value(), u8"备份: 覆盖后的备份包含新增的 E120", findErr);
            check(dstEmp.findById(u8"E102", findErr).has_value(), u8"备份: 覆盖后的备份仍包含事务提交的 E102");
        }
    }

    // 非法备份目标
    bool ok = db.backupTo(std::string(), err);
    check(!ok && !err.empty(), u8"备份: 空路径被拒绝", err);
    ok = db.backupTo(db.path(), err);
    check(!ok && contains(err, u8"相同"), u8"备份: 目标与源库文件相同被拒绝", err);
    check(db.integrityCheck(err) && err.empty(), u8"备份: 备份操作后源库仍完好", err);
}

// ---------------------------------------------------------------- 保护性检查（未打开 / 未来版本 / 全新库）

void runGuardSection() {
    std::string err;
    data::Database closed;
    check(!closed.isOpen() && closed.handle() == nullptr && closed.path().empty(),
          u8"保护: 未打开数据库时状态正确（isOpen=false）");
    check(closed.lastError().empty(), u8"保护: 未打开时 lastError 为空串");
    closed.close();  // 重复 close 安全无操作
    closed.rollback();  // 无事务 rollback 安全无操作

    check(!closed.open(std::string(), err) && !err.empty(), u8"保护: 空路径 open 失败并写错误", err);
    check(!closed.exec("SELECT 1", err) && !err.empty(), u8"保护: 未打开时 exec 失败", err);
    check(!closed.begin(err), u8"保护: 未打开时 begin 失败");
    check(!closed.commit(err), u8"保护: 未打开时 commit 失败");
    check(!closed.initialize(err), u8"保护: 未打开时 initialize 失败");
    check(!closed.integrityCheck(err), u8"保护: 未打开时 integrityCheck 失败");
    check(!closed.backupTo("guard_should_not_exist.db", err), u8"保护: 未打开时 backupTo 失败", err);

    data::EmployeeRepository empRepo(closed);
    data::EmployeeFilter filter;
    err.clear();
    check(empRepo.list(filter, err).empty() && !err.empty(), u8"保护: 未打开时员工列表返回空并报错", err);

    // 数据库版本高于程序支持版本
    TempDb future;
    std::string createErr;
    const bool futureCreated = future.createRaw(u8"future", createErr);
    check(futureCreated, u8"保护: 创建未初始化的临时库（未来版本用）", createErr);
    if (futureCreated) {
        std::string execErr;
        const bool versionSet = future.db().exec("PRAGMA user_version = 3", execErr);
        check(versionSet && execErr.empty(), u8"保护: 设置 user_version=3 模拟高于程序支持的数据库版本", execErr);
        std::string initErr;
        check(!future.db().initialize(initErr) && contains(initErr, u8"高于"),
              u8"保护: 高版本数据库（v3）initialize 拒绝并提示版本高于程序", initErr);
        std::string queryErr;
        data::SettingsRepository futureSettings(future.db());
        check(futureSettings.listSalaryLevels(queryErr).empty() && !queryErr.empty(),
              u8"保护: 未来版本库未建表，查询失败写错误而非崩溃", queryErr);
    }

    // 全新空库（user_version=0）：initialize 正常建表，重复调用幂等
    TempDb fresh;
    std::string freshErr;
    const bool freshCreated = fresh.createRaw(u8"fresh", freshErr);
    check(freshCreated, u8"保护: 创建全新空库成功", freshErr);
    if (freshCreated) {
        std::string initErr;
        check(fresh.db().initialize(initErr) && initErr.empty(), u8"保护: 全新空库 initialize 成功", initErr);
        std::string againErr;
        check(fresh.db().initialize(againErr) && againErr.empty(), u8"保护: 全新库再次 initialize 幂等成功", againErr);
        std::string execErr;
        check(!fresh.db().exec("SELECT * FROM no_such_table", execErr) && contains(execErr, u8"执行 SQL 失败"),
              u8"保护: exec 失败写入中文错误并回传 SQLite 信息", execErr);
        check(fresh.db().exec("SELECT 1", execErr) && execErr.empty(), u8"保护: exec 成功后清空错误", execErr);
        check(scalarInt(fresh.db(), "SELECT COUNT(*) FROM salary_levels") == 10 &&
                  scalarInt(fresh.db(), "PRAGMA user_version") == 2,
              u8"保护: 全新库初始化后含默认 10 条薪酬等级且版本为 2");
        std::string checkErr;
        check(fresh.db().integrityCheck(checkErr) && checkErr.empty(), u8"保护: 全新库 integrityCheck 通过", checkErr);
    }
}

// ---------------------------------------------------------------- v1 → v2 自动迁移

void runMigrationSection() {
    TempDb legacy;
    std::string createErr;
    const bool created = legacy.createRaw(u8"migrate_v1", createErr);
    check(created, u8"迁移: 创建 v1 临时库（仅打开、不初始化）", createErr);
    if (!created) {
        return;
    }
    data::Database& db = legacy.db();

    // 手工构造旧版 v1 结构（v1 没有 users 表）并写入一条业务数据
    const char* v1Schema =
        "BEGIN;"
        "CREATE TABLE employees ("
        "  id TEXT PRIMARY KEY, id_card TEXT NOT NULL UNIQUE, name TEXT NOT NULL,"
        "  gender TEXT NOT NULL CHECK (gender IN ('男', '女', '其他')),"
        "  position_level INTEGER NOT NULL,"
        "  active INTEGER NOT NULL DEFAULT 1 CHECK (active IN (0, 1)),"
        "  created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        "  updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP"
        ");"
        "CREATE TABLE audit_log ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        "  actor_role TEXT NOT NULL, action TEXT NOT NULL, detail TEXT NOT NULL DEFAULT ''"
        ");"
        "INSERT INTO employees(id, id_card, name, gender, position_level) "
        "VALUES('E001', 'TEST-ID-0001', '测试甲', '男', 1);"
        "PRAGMA user_version = 1;"
        "COMMIT;";
    std::string setupErr;
    const bool setupOk = db.exec(v1Schema, setupErr);
    check(setupOk && setupErr.empty(), u8"迁移: 构造 v1 结构（无 users 表，user_version=1）", setupErr);
    if (!setupOk) {
        return;
    }
    check(scalarInt(db, "PRAGMA user_version") == 1 &&
              scalarInt(db, "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'users'") == 0,
          u8"迁移: 迁移前版本为 v1 且不存在 users 表");

    std::string initErr;
    const bool upgraded = db.initialize(initErr);
    check(upgraded && initErr.empty(), u8"迁移: v1 库 initialize 自动升级到 v2 成功", initErr);
    check(scalarInt(db, "PRAGMA user_version") == 2, u8"迁移: 升级后 user_version = 2");
    check(scalarInt(db, "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'users'") == 1,
          u8"迁移: 升级后 users 表已创建");
    check(scalarInt(db, "SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' AND name LIKE 'idx_%'") == 0,
          u8"迁移: v1→v2 迁移不新增 idx_ 索引");

    // 既有业务数据保留
    data::EmployeeRepository employees(db);
    std::string findErr;
    const std::optional<core::Employee> kept = employees.findById(u8"E001", findErr);
    check(kept.has_value() && kept->name == u8"测试甲" && findErr.empty(), u8"迁移: 升级后原有员工数据保留", findErr);

    // 升级后的新表可用：插入、查询、重复主键、外键
    data::UserRepository users(db);
    core::UserAccount account;
    account.username = u8"admin";
    account.password_hash = std::string(64, 'a');
    account.salt = std::string(32, 'b');
    account.role = u8"admin";
    account.display_name = u8"系统管理员";
    account.employee_id = u8"E001";  // 绑定已有员工，验证外键
    account.active = true;
    std::string userErr;
    check(users.insert(account, userErr) && userErr.empty(), u8"迁移: 升级后 users 表可插入账号（关联已有员工）", userErr);

    std::string findUserErr;
    const std::optional<core::UserAccount> found = users.findByUsername(u8"admin", findUserErr);
    const bool foundOk = found.has_value() && findUserErr.empty() && found->username == u8"admin" &&
                         found->password_hash == std::string(64, 'a') && found->salt == std::string(32, 'b') &&
                         found->role == u8"admin" && found->display_name == u8"系统管理员" &&
                         found->employee_id == u8"E001" && found->active && !found->created_at.empty() &&
                         !found->updated_at.empty();
    check(foundOk, u8"迁移: 升级后 findByUsername 读回账号全部字段（含中文显示名）", findUserErr);

    bool ok = users.insert(account, userErr);
    check(!ok && contains(userErr, u8"账号已存在"), u8"迁移: users 重复账号被主键拒绝并提示账号已存在", userErr);

    core::UserAccount badRole = account;
    badRole.username = u8"badrole";
    badRole.role = u8"boss";
    badRole.employee_id.clear();
    ok = users.insert(badRole, userErr);
    check(!ok && contains(userErr, u8"角色"), u8"迁移: users 非法角色被 CHECK 拒绝", userErr);

    core::UserAccount badEmployee = account;
    badEmployee.username = u8"ghost";
    badEmployee.employee_id = u8"E999";
    ok = users.insert(badEmployee, userErr);
    check(!ok && contains(userErr, u8"不存在"), u8"迁移: users 绑定不存在的工号被外键拒绝", userErr);

    // 再次 initialize：已是 v2 直接成功，不重复迁移
    std::string againErr;
    check(db.initialize(againErr) && againErr.empty(), u8"迁移: 升级后再次 initialize 直接成功（幂等）", againErr);
    check(scalarInt(db, "SELECT COUNT(*) FROM users") == 1, u8"迁移: 重复 initialize 不影响已有账号数据");
}

}  // namespace

// 供 tests/test_m2_main.cpp 调用；返回失败条数（0 表示全部通过）
int runDataTests() {
    g_passed = 0;
    g_failed = 0;

    TempDb mainDb;
    std::string err;
    const bool opened = mainDb.create("main", err);
    check(opened, u8"准备: 创建并初始化临时数据库（WAL）", err);
    if (opened) {
        runSchemaSection(mainDb);
        runEmployeeSection(mainDb);
        runAttendanceSection(mainDb);
        runSettingsSection(mainDb);
        runComplaintSection(mainDb);
        runPayrollSection(mainDb);
        runAuditSection(mainDb);
        runTransactionSection(mainDb);
        runBackupSection(mainDb);
    }
    runGuardSection();
    runMigrationSection();

    printTotals();
    return g_failed;
}
