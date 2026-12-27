// PayrollWin32 · 应用服务层集成测试（临时 SQLite 文件，覆盖员工/考勤/设置/结算/投诉/报表）
// 入口：int runAppTests(); 返回 0 表示全部通过，非 0 为失败检查数。
// 测试数据均为虚构（工号 E001…、身份证 TEST-ID-xxxx）。
#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <winsqlite/winsqlite3.h>

#include "../src/app/services.h"

#pragma comment(lib, "winsqlite3.lib")

using namespace payroll::app;
using namespace payroll::core;
using namespace payroll::data;

namespace {

int g_checks = 0;
int g_failed = 0;

// ---------------------------------------------------------------------------
// 断言辅助：每条检查打印 [PASS]/[FAIL]
// ---------------------------------------------------------------------------

void section(const std::string& title) {
    std::cout << "\n[" << title << "]\n";
}

void check(bool condition, const std::string& name) {
    ++g_checks;
    if (condition) {
        std::cout << "  [PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] " << name << "\n";
}

void checkInt(long long actual, long long expected, const std::string& name) {
    ++g_checks;
    if (actual == expected) {
        std::cout << "  [PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] " << name << " (actual=" << actual << ", expected=" << expected << ")\n";
}

void checkStr(const std::string& actual, const std::string& expected, const std::string& name) {
    ++g_checks;
    if (actual == expected) {
        std::cout << "  [PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] " << name << " (actual=\"" << actual << "\", expected=\"" << expected
              << "\")\n";
}

void checkContains(const std::string& actual, const std::string& needle, const std::string& name) {
    ++g_checks;
    if (actual.find(needle) != std::string::npos) {
        std::cout << "  [PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] " << name << " (actual=\"" << actual << "\", 应包含 \"" << needle
              << "\")\n";
}

void checkMoney(double actual, double expected, const std::string& name) {
    ++g_checks;
    if (std::fabs(actual - expected) < 0.005) {
        std::cout << "  [PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] " << name << " (actual=" << actual << ", expected=" << expected << ")\n";
}

void checkOk(const ServiceResult& result, const std::string& name) {
    ++g_checks;
    if (result.ok) {
        std::cout << "  [PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] " << name << " (message=\"" << result.message << "\")\n";
}

void checkFail(const ServiceResult& result, const std::string& messageNeedle,
               const std::string& name) {
    ++g_checks;
    if (!result.ok && result.message.find(messageNeedle) != std::string::npos) {
        std::cout << "  [PASS] " << name << "\n";
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] " << name << " (ok=" << (result.ok ? "true" : "false")
              << ", message=\"" << result.message << "\", 应包含 \"" << messageNeedle << "\")\n";
}

// ---------------------------------------------------------------------------
// 临时数据库（每个用例组独立目录：payroll.db 与 backup/ 均在目录内，析构时整体清理）
// ---------------------------------------------------------------------------

int g_tempCounter = 0;

std::string uniqueSuffix(const std::string& label) {
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::system_clock::now().time_since_epoch())
                             .count();
    ++g_tempCounter;
    return label + "_" + std::to_string(ms) + "_" + std::to_string(g_tempCounter);
}

struct TempDb {
    std::filesystem::path dir;
    std::filesystem::path dbPath;
    Database db;
    std::string error;

    explicit TempDb(const std::string& label) {
        dir = std::filesystem::temp_directory_path() / ("payroll_app_" + uniqueSuffix(label));
        dbPath = dir / "payroll.db";
    }

    ~TempDb() {
        db.close();
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    TempDb(const TempDb&) = delete;
    TempDb& operator=(const TempDb&) = delete;

    bool init() {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) {
            error = "无法创建临时目录";
            return false;
        }
        error.clear();
        if (!db.open(dbPath.u8string(), error)) {
            return false;
        }
        error.clear();
        if (!db.initialize(error)) {
            return false;
        }
        return true;
    }

    std::filesystem::path backupDir() const {
        return dir / "backup";
    }
};

// ---------------------------------------------------------------------------
// 通用测试数据/辅助
// ---------------------------------------------------------------------------

Employee makeEmployee(const std::string& id, const std::string& name, const std::string& idCard,
                      int level) {
    Employee employee;
    employee.id = id;
    employee.id_card = idCard;
    employee.name = name;
    employee.gender = Gender::Male;
    employee.position_level = level;
    employee.active = true;
    return employee;
}

AttendanceRecord makeAttendance(const std::string& employeeId, const std::string& workDate,
                                AttendanceStatus status, const std::string& lateStart = std::string(),
                                const std::string& earlyEnd = std::string()) {
    AttendanceRecord record;
    record.employee_id = employeeId;
    record.work_date = workDate;
    record.status = status;
    record.late_start = lateStart;
    record.early_end = earlyEnd;
    return record;
}

const PayrollItem* findItem(const std::vector<PayrollItem>& items, const std::string& employeeId) {
    for (const PayrollItem& item : items) {
        if (item.employee_id == employeeId) {
            return &item;
        }
    }
    return nullptr;
}

double salaryAmountOf(const std::vector<SalaryLevel>& levels, int level) {
    for (const SalaryLevel& item : levels) {
        if (item.level == level) {
            return item.amount;
        }
    }
    return -1.0;
}

double bonusAmountOf(const std::vector<BonusLevel>& levels, int level) {
    for (const BonusLevel& item : levels) {
        if (item.level == level) {
            return item.amount;
        }
    }
    return -1.0;
}

std::vector<AuditEntry> loadAudit(Database& db, std::string& error) {
    error.clear();
    AuditRepository repo(db);
    return repo.listRecent(200, error);
}

const AuditEntry* findLog(const std::vector<AuditEntry>& logs, const std::string& action,
                          const std::string& detailNeedle = std::string(),
                          const std::string& role = std::string()) {
    for (const AuditEntry& entry : logs) {
        if (entry.action != action) {
            continue;
        }
        if (!role.empty() && entry.actorRole != role) {
            continue;
        }
        if (!detailNeedle.empty() && entry.detail.find(detailNeedle) == std::string::npos) {
            continue;
        }
        return &entry;
    }
    return nullptr;
}

int countLogs(const std::vector<AuditEntry>& logs, const std::string& action) {
    int count = 0;
    for (const AuditEntry& entry : logs) {
        if (entry.action == action) {
            ++count;
        }
    }
    return count;
}

int countOccurrences(const std::string& text, const std::string& needle) {
    if (needle.empty()) {
        return 0;
    }
    int count = 0;
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

bool allDigits(const std::string& text, std::size_t start, std::size_t count) {
    if (start + count > text.size()) {
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const char ch = text[start + i];
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    return true;
}

// 备份文件名：payroll-YYYYMMDD-HHMMSS.db（同秒冲突允许 -N 后缀）
bool isBackupFileName(const std::string& name) {
    const std::string prefix = "payroll-";
    if (name.size() < prefix.size() + 8 + 1 + 6 + 3) {
        return false;
    }
    if (name.compare(0, prefix.size(), prefix) != 0) {
        return false;
    }
    std::size_t pos = prefix.size();
    if (!allDigits(name, pos, 8)) {
        return false;
    }
    pos += 8;
    if (name[pos] != '-') {
        return false;
    }
    ++pos;
    if (!allDigits(name, pos, 6)) {
        return false;
    }
    pos += 6;
    if (name.size() == pos + 3 && name.compare(pos, 3, ".db") == 0) {
        return true;
    }
    if (name.size() >= pos + 5 && name[pos] == '-') {
        if (name.compare(name.size() - 3, 3, ".db") != 0) {
            return false;
        }
        const std::size_t digitsCount = name.size() - 3 - (pos + 1);
        return allDigits(name, pos + 1, digitsCount);
    }
    return false;
}

std::vector<std::string> listDbFiles(const std::filesystem::path& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec) || ec) {
        return names;
    }
    std::filesystem::directory_iterator it(dir, ec);
    const std::filesystem::directory_iterator end;
    while (!ec && it != end) {
        std::error_code entryEc;
        if (it->is_regular_file(entryEc) && !entryEc) {
            const std::string name = it->path().filename().u8string();
            if (name.size() > 3 && name.compare(name.size() - 3, 3, ".db") == 0) {
                names.push_back(name);
            }
        }
        it.increment(ec);
    }
    std::sort(names.begin(), names.end());
    return names;
}

// 独立打开备份文件：完整性检查通过且可查到指定工号
bool backupOpensCleanly(const std::filesystem::path& path, const std::string& employeeId) {
    Database backupDb;
    std::string err;
    if (!backupDb.open(path.u8string(), err)) {
        return false;
    }
    const bool integrity = backupDb.integrityCheck(err);
    bool hasEmployee = false;
    if (integrity) {
        EmployeeRepository repo(backupDb);
        EmployeeFilter filter;
        filter.keyword = employeeId;
        err.clear();
        const std::vector<Employee> found = repo.list(filter, err);
        hasEmployee = err.empty() && !found.empty();
    }
    backupDb.close();
    return integrity && hasEmployee;
}

// 备份快照中某月无薪酬记录（结算前快照）
bool backupHasNoPayroll(const std::filesystem::path& path, const std::string& period) {
    Database backupDb;
    std::string err;
    if (!backupDb.open(path.u8string(), err)) {
        return false;
    }
    PayrollRepository repo(backupDb);
    err.clear();
    const std::vector<PayrollItem> rows = repo.listByPeriod(period, err);
    backupDb.close();
    return err.empty() && rows.empty();
}

// 备份快照中某月恰好 1 条记录，返回其 total
bool backupPayrollTotal(const std::filesystem::path& path, const std::string& period, double& total) {
    Database backupDb;
    std::string err;
    total = 0.0;
    if (!backupDb.open(path.u8string(), err)) {
        return false;
    }
    PayrollRepository repo(backupDb);
    err.clear();
    const std::vector<PayrollItem> rows = repo.listByPeriod(period, err);
    const bool ok = err.empty() && rows.size() == 1;
    if (ok) {
        total = rows[0].total;
    }
    backupDb.close();
    return ok;
}

std::string readAllBytes(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        return std::string();
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

// ---------------------------------------------------------------------------
// 1. 日期 / 月份格式校验
// ---------------------------------------------------------------------------

void testValidationHelpers() {
    section("日期/月份格式校验");
    check(isValidDate("2025-01-01"), "2025-01-01 合法");
    check(isValidDate("2025-12-31"), "2025-12-31 合法");
    check(isValidDate("2024-02-29"), "2024-02-29 闰年合法");
    check(isValidDate("2000-02-29"), "2000-02-29 闰年（400 年）合法");
    check(!isValidDate("2023-02-29"), "2023-02-29 非法");
    check(!isValidDate("1900-02-29"), "1900-02-29 非法（百年非闰年）");
    check(!isValidDate("2025-02-30"), "2025-02-30 非法");
    check(!isValidDate("2025-04-31"), "2025-04-31 非法");
    check(!isValidDate("2025-13-01"), "2025-13-01 非法");
    check(!isValidDate("2025-00-10"), "2025-00-10 非法");
    check(!isValidDate("2025-12-32"), "2025-12-32 非法");
    check(!isValidDate("2025-12-00"), "2025-12-00 非法");
    check(!isValidDate("2025-1-01"), "2025-1-01 非法");
    check(!isValidDate("2025/01/01"), "2025/01/01 非法");
    check(!isValidDate("1899-12-31"), "1899-12-31 超出年份范围");
    check(!isValidDate(""), "空日期非法");
    check(!isValidDate("2025-01-01 "), "带尾空格日期非法");

    check(isValidMonth("2025-01"), "2025-01 合法");
    check(isValidMonth("2025-12"), "2025-12 合法");
    check(isValidMonth("1900-01"), "1900-01 合法");
    check(!isValidMonth("2025-00"), "2025-00 非法");
    check(!isValidMonth("2025-13"), "2025-13 非法");
    check(!isValidMonth("2025-1"), "2025-1 非法");
    check(!isValidMonth("202501"), "202501 非法");
    check(!isValidMonth("2025-01 "), "带空格月份非法");
    check(!isValidMonth("abcd-01"), "含字母月份非法");
    check(!isValidMonth(""), "空月份非法");
}

// ---------------------------------------------------------------------------
// 2. EmployeeService
// ---------------------------------------------------------------------------

void testEmployeeService() {
    section("EmployeeService 员工档案");
    TempDb t("emp");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    EmployeeService svc(t.db);
    std::string err;

    // 合法新增
    ServiceResult created = svc.create(kRoleAdmin, makeEmployee("E001", "张三", "TEST-ID-0001", 1));
    checkOk(created, "新增 E001 成功");
    checkStr(created.message, "员工已添加", "新增成功提示");
    err.clear();
    const std::optional<Employee> e001 = svc.findById("E001", err);
    check(err.empty() && e001.has_value(), "按工号查询 E001");
    if (e001.has_value()) {
        checkStr(e001->name, "张三", "E001 姓名");
        checkStr(e001->id_card, "TEST-ID-0001", "E001 身份证");
        checkInt(e001->position_level, 1, "E001 级别");
        check(e001->active, "E001 默认在职");
    }

    std::string auditErr;
    std::vector<AuditEntry> logs = loadAudit(t.db, auditErr);
    check(auditErr.empty(), "读取审计日志");
    const AuditEntry* addLog = findLog(logs, "employee.add", "E001", kRoleAdmin);
    check(addLog != nullptr, "employee.add 审计（角色 admin，detail 含工号）");
    if (addLog != nullptr) {
        check(!addLog->at.empty(), "审计记录带时间");
        checkContains(addLog->detail, "姓名=张三", "employee.add detail 含姓名");
        checkContains(addLog->detail, "级别=1", "employee.add detail 含级别");
    }

    // 非法新增：中文错误消息，且不落库、不写审计
    checkFail(svc.create(kRoleAdmin, makeEmployee("E001", "重复工号", "TEST-ID-0002", 1)), "工号已存在",
              "重复工号被拒绝");
    checkFail(svc.create(kRoleAdmin, makeEmployee("E002", "重复证件", "TEST-ID-0001", 1)),
              "身份证号已存在", "重复身份证被拒绝");
    checkFail(svc.create(kRoleAdmin, makeEmployee("E003", "   ", "TEST-ID-0003", 1)), "姓名不能为空",
              "纯空白姓名被拒绝");
    checkFail(svc.create(kRoleAdmin, makeEmployee("", "无工号", "TEST-ID-0003", 1)), "工号不能为空",
              "空工号被拒绝");
    checkFail(svc.create(kRoleAdmin, makeEmployee("E004", "无证件", "", 1)), "身份证号不能为空",
              "空身份证被拒绝");
    checkFail(svc.create(kRoleAdmin, makeEmployee("E004", "级别零", "TEST-ID-0004", 0)), "职位级别",
              "级别 0 被拒绝");
    checkFail(svc.create(kRoleAdmin, makeEmployee("E004", "级别十一", "TEST-ID-0004", 11)), "职位级别",
              "级别 11 被拒绝");
    checkFail(svc.create(kRoleAdmin, makeEmployee("E01234567890123456789", "超长工号", "TEST-ID-0040", 1)),
              "工号长度", "超长工号（21 字符）被拒绝");

    EmployeeFilter allFilter;
    err.clear();
    std::vector<Employee> all = svc.list(allFilter, err);
    check(err.empty() && all.size() == 1, "失败新增不落库（仅 E001）");
    logs = loadAudit(t.db, auditErr);
    checkInt(countLogs(logs, "employee.add"), 1, "失败新增不写审计");
    bool idCardLeaked = false;
    for (const AuditEntry& entry : logs) {
        if (entry.detail.find("TEST-ID-0001") != std::string::npos) {
            idCardLeaked = true;
        }
    }
    check(!idCardLeaked, "审计 detail 不含完整身份证号");

    // 继续准备员工
    checkOk(svc.create(kRoleAdmin, makeEmployee("E002", "李四", "TEST-ID-0002", 2)), "新增 E002 成功");
    checkOk(svc.create(kRoleAdmin, makeEmployee("E003", "王五", "TEST-ID-0003", 3)), "新增 E003 成功");
    checkOk(svc.create(kRoleAdmin, makeEmployee("E004", "赵六", "TEST-ID-0004", 1)), "新增 E004 成功");

    // 编辑：改姓名/级别，工号不变；身份证与其他字段保留
    ServiceResult updated = svc.update(kRoleAdmin, makeEmployee("E001", "张三改", "TEST-ID-0001", 3));
    checkOk(updated, "更新 E001 姓名/级别成功");
    checkStr(updated.message, "员工信息已更新", "更新成功提示");
    err.clear();
    const std::optional<Employee> e001After = svc.findById("E001", err);
    check(err.empty() && e001After.has_value(), "更新后 E001 仍存在（工号未变）");
    if (e001After.has_value()) {
        checkStr(e001After->name, "张三改", "更新后姓名");
        checkInt(e001After->position_level, 3, "更新后级别");
        checkStr(e001After->id_card, "TEST-ID-0001", "更新后身份证保留");
    }
    logs = loadAudit(t.db, auditErr);
    check(findLog(logs, "employee.update", "E001", kRoleAdmin) != nullptr, "employee.update 审计");

    checkFail(svc.update(kRoleAdmin, makeEmployee("E999", "无此人", "TEST-ID-0999", 1)), "员工不存在",
              "更新不存在员工被拒绝");
    checkFail(svc.update(kRoleAdmin, makeEmployee("E002", "李四", "TEST-ID-0001", 2)),
              "身份证号已存在", "更新占用他人身份证被拒绝");
    checkFail(svc.update(kRoleAdmin, makeEmployee("E002", "李四", "TEST-ID-0002", 12)), "职位级别",
              "更新非法级别被拒绝");

    // 停用：无历史记录 -> 物理删除
    ServiceResult removed = svc.deactivate(kRoleAdmin, "E004");
    checkOk(removed, "停用无历史记录员工 E004");
    checkStr(removed.message, "员工已删除", "无历史记录提示已删除");
    err.clear();
    const std::optional<Employee> gone = svc.findById("E004", err);
    check(err.empty() && !gone.has_value(), "E004 已物理删除");
    checkFail(svc.deactivate(kRoleAdmin, "E404"), "员工不存在", "停用不存在员工被拒绝");
    logs = loadAudit(t.db, auditErr);
    check(findLog(logs, "employee.deactivate", "E004", kRoleAdmin) != nullptr,
          "employee.deactivate 审计（删除）");

    // 停用：有考勤历史 -> 软删除（active=false，保留记录）
    AttendanceService attendance(t.db);
    checkOk(attendance.save(kRoleClerk, makeAttendance("E002", "2025-01-02", AttendanceStatus::Normal)),
            "为 E002 录入考勤");
    ServiceResult soft = svc.deactivate(kRoleAdmin, "E002");
    checkOk(soft, "停用有历史记录员工 E002");
    checkStr(soft.message, "员工已停用（保留历史记录）", "软删除提示保留历史记录");
    err.clear();
    const std::optional<Employee> e002 = svc.findById("E002", err);
    check(err.empty() && e002.has_value(), "E002 记录保留");
    if (e002.has_value()) {
        check(!e002->active, "E002 标记离职");
    }
    AttendanceFilter attFilter;
    attFilter.employeeId = "E002";
    err.clear();
    const std::vector<AttendanceRecord> e002Attendance = attendance.list(attFilter, err);
    check(err.empty() && e002Attendance.size() == 1, "E002 历史考勤保留");
    logs = loadAudit(t.db, auditErr);
    check(findLog(logs, "employee.deactivate", "E002", kRoleAdmin) != nullptr,
          "employee.deactivate 审计（软删除）");

    // setActive
    ServiceResult reactivated = svc.setActive(kRoleAdmin, "E002", true);
    checkOk(reactivated, "setActive 恢复 E002 在职");
    err.clear();
    const std::optional<Employee> e002Back = svc.findById("E002", err);
    check(err.empty() && e002Back.has_value() && e002Back->active, "E002 active=true");
    checkFail(svc.setActive(kRoleAdmin, "E404", true), "员工不存在", "setActive 不存在员工被拒绝");
    logs = loadAudit(t.db, auditErr);
    check(findLog(logs, "employee.set_active", "E002", kRoleAdmin) != nullptr,
          "employee.set_active 审计");
    checkOk(svc.setActive(kRoleAdmin, "E002", false), "setActive 将 E002 设为离职");

    // list 过滤：当前 E001(在职,3)、E002(离职,2)、E003(在职,3)
    EmployeeFilter f;
    f.onlyActive = true;
    err.clear();
    const std::vector<Employee> activeList = svc.list(f, err);
    check(err.empty() && activeList.size() == 2, "onlyActive 仅返回在职（E001、E003）");

    f = EmployeeFilter();
    err.clear();
    all = svc.list(f, err);
    check(err.empty() && all.size() == 3, "全部员工 3 人");

    f = EmployeeFilter();
    f.keyword = "张三";
    f.onlyActive = true;
    err.clear();
    const std::vector<Employee> kwName = svc.list(f, err);
    check(err.empty() && kwName.size() == 1 && kwName[0].id == "E001", "keyword=张三 命中 E001");

    f = EmployeeFilter();
    f.keyword = "E003";
    err.clear();
    const std::vector<Employee> kwId = svc.list(f, err);
    check(err.empty() && kwId.size() == 1 && kwId[0].id == "E003", "keyword=E003 命中工号");

    f = EmployeeFilter();
    f.onlyActive = true;
    f.keyword = "李四";
    err.clear();
    const std::vector<Employee> kwInactive = svc.list(f, err);
    check(err.empty() && kwInactive.empty(), "onlyActive + keyword=李四 不命中离职员工");

    f = EmployeeFilter();
    f.positionLevel = 3;
    err.clear();
    const std::vector<Employee> level3 = svc.list(f, err);
    check(err.empty() && level3.size() == 2, "positionLevel=3 命中 E001、E003");

    f = EmployeeFilter();
    f.positionLevel = 2;
    err.clear();
    const std::vector<Employee> level2 = svc.list(f, err);
    check(err.empty() && level2.size() == 1 && level2[0].id == "E002",
          "positionLevel=2 命中离职员工 E002");

    err.clear();
    const std::optional<Employee> missing = svc.findById("E999", err);
    check(err.empty() && !missing.has_value(), "findById 不存在返回空且无错误");
}

// ---------------------------------------------------------------------------
// 3. AttendanceService
// ---------------------------------------------------------------------------

void testAttendanceService() {
    section("AttendanceService 考勤");
    TempDb t("att");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    EmployeeService employees(t.db);
    checkOk(employees.create(kRoleAdmin, makeEmployee("E001", "张三", "TEST-ID-1001", 1)), "准备员工 E001");
    checkOk(employees.create(kRoleAdmin, makeEmployee("E002", "李四", "TEST-ID-1002", 3)), "准备员工 E002");

    AttendanceService svc(t.db);
    std::string err;

    ServiceResult saved = svc.save(kRoleClerk, makeAttendance("E001", "2025-01-02", AttendanceStatus::Normal));
    checkOk(saved, "保存正常考勤");
    checkStr(saved.message, "考勤已保存", "保存成功提示");

    // 日期 / 员工 / 状态校验
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-02-30", AttendanceStatus::Normal)), "日期",
              "非法日期 2025-02-30 被拒绝");
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-13-01", AttendanceStatus::Normal)), "日期",
              "非法日期 2025-13-01 被拒绝");
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-02-29", AttendanceStatus::Normal)), "日期",
              "平年 2025-02-29 被拒绝");
    checkOk(svc.save(kRoleClerk, makeAttendance("E001", "2024-02-29", AttendanceStatus::Normal)),
            "闰年 2024-02-29 允许");
    checkFail(svc.save(kRoleClerk, makeAttendance("E999", "2025-01-10", AttendanceStatus::Normal)),
              "员工不存在", "不存在员工被拒绝");

    AttendanceRecord badStatus = makeAttendance("E001", "2025-01-11", AttendanceStatus::Normal);
    badStatus.status = static_cast<AttendanceStatus>(6);
    checkFail(svc.save(kRoleClerk, badStatus), "状态", "状态 6 被拒绝");

    // 时间校验：仅迟到早退可填时间，且必须为合法 HH:MM
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-12", AttendanceStatus::Leave, "09:00")),
              "仅迟到早退", "请假状态填写迟到时间被拒绝");
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-13", AttendanceStatus::Normal, "", "17:00")),
              "仅迟到早退", "正常状态填写早退时间被拒绝");
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-14", AttendanceStatus::LateOrEarly, "25:61")),
              "时间", "非法时间 25:61 被拒绝");
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-15", AttendanceStatus::LateOrEarly, "09:70")),
              "时间", "非法分钟 09:70 被拒绝");
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-16", AttendanceStatus::LateOrEarly, "9:05")),
              "时间", "非法时间格式 9:05 被拒绝");
    checkFail(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-17", AttendanceStatus::LateOrEarly, "", "24:00")),
              "时间", "非法早退时间 24:00 被拒绝");

    // 正常批量保存
    checkOk(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-03", AttendanceStatus::LateOrEarly, "09:05", "17:20")),
            "保存迟到+早退（两个时间）");
    checkOk(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-04", AttendanceStatus::WeekendOvertime)),
            "保存周末加班");
    checkOk(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-05", AttendanceStatus::HolidayOvertime)),
            "保存节假日加班");
    checkOk(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-06", AttendanceStatus::Leave)), "保存请假");
    checkOk(svc.save(kRoleClerk, makeAttendance("E001", "2025-01-07", AttendanceStatus::LateOrEarly)),
            "保存无时间的迟到早退");
    checkOk(svc.save(kRoleClerk, makeAttendance("E002", "2025-01-03", AttendanceStatus::WeekendOvertime)),
            "保存 E002 周末加班");

    // 同一员工同一天重复保存 = 更新
    ServiceResult resave = svc.save(kRoleClerk, makeAttendance("E001", "2025-01-02", AttendanceStatus::Leave));
    checkOk(resave, "同日重复保存覆盖（更新）");
    AttendanceFilter janFilter;
    janFilter.period = "2025-01";
    janFilter.employeeId = "E001";
    err.clear();
    const std::vector<AttendanceRecord> jan = svc.list(janFilter, err);
    check(err.empty() && jan.size() == 6, "E001 2025-01 共 6 条（同日期不重复）");
    int jan02Count = 0;
    AttendanceStatus jan02Status = AttendanceStatus::Normal;
    for (const AttendanceRecord& rec : jan) {
        if (rec.work_date == "2025-01-02") {
            ++jan02Count;
            jan02Status = rec.status;
        }
    }
    checkInt(jan02Count, 1, "2025-01-02 仅 1 条记录");
    check(jan02Status == AttendanceStatus::Leave, "2025-01-02 状态已更新为请假");

    // 审计
    std::string auditErr;
    std::vector<AuditEntry> logs = loadAudit(t.db, auditErr);
    check(auditErr.empty(), "读取审计日志");
    const AuditEntry* saveLog = findLog(logs, "attendance.save", "E001", kRoleClerk);
    check(saveLog != nullptr, "attendance.save 审计（角色 clerk，detail 含工号）");
    if (saveLog != nullptr) {
        checkContains(saveLog->detail, "日期=", "attendance.save detail 含日期");
        checkContains(saveLog->detail, "状态=", "attendance.save detail 含状态");
    }

    // 月度统计
    err.clear();
    const std::optional<MonthlyAttendanceStats> stats = svc.monthlyStats("2025-01", "E001", err);
    check(err.empty() && stats.has_value(), "E001 2025-01 月度统计成功");
    if (stats.has_value()) {
        checkInt(stats->late_early_count, 2, "E001 扣款口径迟到早退次数 2");
        checkInt(stats->weekend_overtime_days, 1, "E001 周末加班 1 天");
        checkInt(stats->holiday_overtime_days, 1, "E001 节假日加班 1 天");
    }
    err.clear();
    const std::optional<MonthlyAttendanceStats> allStats = svc.monthlyStats("2025-01", "", err);
    check(err.empty() && allStats.has_value(), "全员 2025-01 月度统计成功");
    if (allStats.has_value()) {
        checkInt(allStats->late_early_count, 2, "全员迟到早退次数 2");
        checkInt(allStats->weekend_overtime_days, 2, "全员周末加班 2 天");
        checkInt(allStats->holiday_overtime_days, 1, "全员节假日加班 1 天");
    }
    err.clear();
    const std::optional<MonthlyAttendanceStats> emptyStats = svc.monthlyStats("2026-01", "", err);
    check(!err.empty() && !emptyStats.has_value(), "无考勤月份返回空并给出提示");
    checkContains(err, "暂无", "无考勤月份提示文案");
    err.clear();
    const std::optional<MonthlyAttendanceStats> badStats = svc.monthlyStats("2025-13", "", err);
    check(!err.empty() && !badStats.has_value(), "非法月份统计被拒绝");

    // 删除
    long long removeId = 0;
    for (const AttendanceRecord& rec : jan) {
        if (rec.work_date == "2025-01-06") {
            removeId = rec.id;
        }
    }
    check(removeId > 0, "找到 2025-01-06 记录编号");
    ServiceResult deleted = svc.remove(kRoleClerk, removeId);
    checkOk(deleted, "删除考勤记录");
    checkStr(deleted.message, "考勤记录已删除", "删除成功提示");
    err.clear();
    const std::vector<AttendanceRecord> janAfter = svc.list(janFilter, err);
    check(err.empty() && janAfter.size() == 5, "删除后 E001 2025-01 剩 5 条");
    checkFail(svc.remove(kRoleClerk, removeId), "不存在", "重复删除同一记录失败");
    checkFail(svc.remove(kRoleClerk, 999999), "不存在", "删除不存在记录失败");
    logs = loadAudit(t.db, auditErr);
    check(findLog(logs, "attendance.remove", std::to_string(removeId), kRoleClerk) != nullptr,
          "attendance.remove 审计");
    checkInt(countLogs(logs, "attendance.remove"), 1, "失败删除不写审计");
}

// ---------------------------------------------------------------------------
// 4. SettingsService
// ---------------------------------------------------------------------------

void testSettingsService() {
    section("SettingsService 薪酬/奖励等级表");
    TempDb t("set");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    SettingsService svc(t.db);
    std::string err;

    std::vector<SalaryLevel> salary = svc.listSalaryLevels(err);
    check(err.empty() && salary.size() == 10, "默认薪酬等级 10 行");
    for (int level = 1; level <= 10; ++level) {
        const double expected = 5000.0 + static_cast<double>(level - 1) * 5000.0;
        checkMoney(salaryAmountOf(salary, level), expected,
                   "默认薪酬级别 " + std::to_string(level) + " 金额正确");
    }
    std::vector<BonusLevel> bonus = svc.listBonusLevels(err);
    check(err.empty() && bonus.size() == 3, "默认奖励等级 3 行");
    checkMoney(bonusAmountOf(bonus, 1), 5000.0, "奖励 1 级默认 5000");
    checkMoney(bonusAmountOf(bonus, 2), 10000.0, "奖励 2 级默认 10000");
    checkMoney(bonusAmountOf(bonus, 3), 15000.0, "奖励 3 级默认 15000");

    ServiceResult updated = svc.updateSalaryLevel(kRoleAdmin, 1, 6000.0);
    checkOk(updated, "更新薪酬级别 1 为 6000");
    checkStr(updated.message, "薪酬等级已更新", "更新薪酬等级提示");
    err.clear();
    salary = svc.listSalaryLevels(err);
    check(err.empty() && salary.size() == 10, "更新后薪酬等级仍为 10 行");
    checkMoney(salaryAmountOf(salary, 1), 6000.0, "级别 1 已更新为 6000");
    checkMoney(salaryAmountOf(salary, 2), 10000.0, "级别 2 未受影响");

    checkFail(svc.updateSalaryLevel(kRoleAdmin, 0, 5000.0), "1–10", "薪酬级别 0 被拒绝");
    checkFail(svc.updateSalaryLevel(kRoleAdmin, 11, 5000.0), "1–10", "薪酬级别 11 被拒绝");
    checkFail(svc.updateSalaryLevel(kRoleAdmin, 1, -1.0), "负数", "负金额被拒绝");
    checkFail(svc.updateSalaryLevel(kRoleAdmin, 1, 123.456), "两位小数", "三位小数金额被拒绝");
    checkOk(svc.updateSalaryLevel(kRoleAdmin, 2, 10500.25), "两位小数金额可保存");
    checkOk(svc.updateSalaryLevel(kRoleAdmin, 10, 0.0), "金额 0 可保存");
    err.clear();
    salary = svc.listSalaryLevels(err);
    check(err.empty() && std::fabs(salaryAmountOf(salary, 2) - 10500.25) < 1e-6, "级别 2 已更新为 10500.25");
    check(err.empty() && std::fabs(salaryAmountOf(salary, 10)) < 1e-6, "级别 10 已更新为 0");
    checkMoney(salaryAmountOf(salary, 1), 6000.0, "失败更新不影响级别 1（仍为 6000）");

    ServiceResult bonusUpdated = svc.updateBonusLevel(kRoleAdmin, 1, 8000.5);
    checkOk(bonusUpdated, "更新奖励级别 1 为 8000.50");
    checkStr(bonusUpdated.message, "奖励等级已更新", "更新奖励等级提示");
    err.clear();
    bonus = svc.listBonusLevels(err);
    check(err.empty() && bonus.size() == 3, "更新后奖励等级仍为 3 行");
    checkMoney(bonusAmountOf(bonus, 1), 8000.5, "奖励 1 级已更新为 8000.50");
    checkMoney(bonusAmountOf(bonus, 2), 10000.0, "奖励 2 级未受影响");

    checkFail(svc.updateBonusLevel(kRoleAdmin, 0, 5000.0), "1–3", "奖励级别 0 被拒绝");
    checkFail(svc.updateBonusLevel(kRoleAdmin, 4, 5000.0), "1–3", "奖励级别 4 被拒绝");
    checkFail(svc.updateBonusLevel(kRoleAdmin, 1, -0.01), "负数", "奖励负金额被拒绝");
    checkFail(svc.updateBonusLevel(kRoleAdmin, 1, 10.999), "两位小数", "奖励三位小数被拒绝");

    std::string auditErr;
    const std::vector<AuditEntry> logs = loadAudit(t.db, auditErr);
    check(auditErr.empty(), "读取审计日志");
    const AuditEntry* salaryLog =
        findLog(logs, "salary.update", "级别=1 金额=6000.00", kRoleAdmin);
    check(salaryLog != nullptr, "salary.update 审计（级别 1 + 金额）");
    check(findLog(logs, "bonus.update", "级别=1 金额=8000.50", kRoleAdmin) != nullptr,
          "bonus.update 审计（级别 1 + 金额）");
    checkInt(countLogs(logs, "salary.update"), 3, "salary.update 审计 3 条（失败不写）");
    checkInt(countLogs(logs, "bonus.update"), 1, "bonus.update 审计 1 条（失败不写）");
}

// ---------------------------------------------------------------------------
// 5. PayrollService 预览 / 结算 / 备份 / 覆盖
// ---------------------------------------------------------------------------

void testPayrollPreviewAndGenerate() {
    section("PayrollService 预览与结算");
    TempDb t("pay");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    EmployeeService employees(t.db);
    checkOk(employees.create(kRoleAdmin, makeEmployee("E001", "张三", "TEST-ID-2001", 1)),
            "准备员工 E001（级别 1）");
    AttendanceService attendance(t.db);
    checkOk(attendance.save(kRoleClerk, makeAttendance("E001", "2025-01-03", AttendanceStatus::LateOrEarly, "09:10")),
            "E001 2025-01 迟到 1 次");

    PayrollService svc(t.db);
    std::string err;
    std::vector<std::string> warnings;

    // 预览：不落库
    const std::optional<std::vector<PayrollItem>> preview = svc.previewMonthly("2025-01", &warnings, err);
    check(err.empty() && preview.has_value(), "预览 2025-01 成功");
    check(warnings.empty(), "预览 2025-01 无警告");
    if (preview.has_value()) {
        checkInt(static_cast<long long>(preview->size()), 1, "预览返回 1 名员工");
        if (!preview->empty()) {
            const PayrollItem& item = preview->front();
            checkStr(item.period, "2025-01", "预览期间");
            checkStr(item.employee_id, "E001", "预览工号");
            checkMoney(item.base_salary, 5000.0, "基本工资 5000");
            checkInt(item.late_early_count, 1, "迟到早退扣款次数 1");
            checkMoney(item.deduction, 250.0, "扣款 250");
            checkMoney(item.overtime_pay, 0.0, "加班费 0");
            check(!item.bonus_level.has_value(), "非 12 月无奖励等级");
            checkMoney(item.bonus, 0.0, "非 12 月奖励 0");
            checkMoney(item.total, 4750.0, "实发 4750");
        }
    }
    {
        PayrollRepository payrollRepo(t.db);
        err.clear();
        const std::vector<PayrollItem> before = payrollRepo.listByPeriod("2025-01", err);
        check(err.empty() && before.empty(), "预览不会写入 payroll");
    }

    err.clear();
    warnings.clear();
    check(!svc.previewMonthly("2025-13", &warnings, err).has_value() && !err.empty(),
          "预览非法月份失败并给出错误");
    checkContains(err, "月份", "非法月份预览提示");
    err.clear();
    const std::optional<std::vector<PayrollItem>> previewNoWarn = svc.previewMonthly("2025-01", nullptr, err);
    check(err.empty() && previewNoWarn.has_value() && previewNoWarn->size() == 1, "warnings=nullptr 预览正常");

    // 首次结算
    const ServiceResult first = svc.generateMonthly(kRoleClerk, "2025-01", false);
    checkOk(first, "首次结算 2025-01");
    checkStr(first.message, "2025-01 结算完成，共 1 人", "结算成功消息");
    {
        PayrollRepository payrollRepo(t.db);
        err.clear();
        const bool exists = payrollRepo.existsPeriod("2025-01", err);
        check(err.empty() && exists, "结算后 existsPeriod=true");
        err.clear();
        const std::vector<PayrollItem> rows = payrollRepo.listByPeriod("2025-01", err);
        check(err.empty() && rows.size() == 1, "结算后 2025-01 共 1 行");
        if (!rows.empty()) {
            checkMoney(rows[0].base_salary, 5000.0, "落库基本工资 5000");
            checkMoney(rows[0].deduction, 250.0, "落库扣款 250");
            checkMoney(rows[0].bonus, 0.0, "落库奖励 0");
            check(!rows[0].bonus_level.has_value(), "落库无奖励等级");
            checkMoney(rows[0].total, 4750.0, "落库实发 4750");
        }
    }

    std::string auditErr;
    std::vector<AuditEntry> logs = loadAudit(t.db, auditErr);
    check(auditErr.empty(), "读取审计日志");
    const AuditEntry* genLog = findLog(logs, "payroll.generate", "2025-01", kRoleClerk);
    check(genLog != nullptr, "payroll.generate 审计（角色 clerk，detail 含期间）");
    if (genLog != nullptr) {
        checkContains(genLog->detail, "人数=1", "payroll.generate detail 含人数");
        checkContains(genLog->detail, "备份=payroll-", "payroll.generate detail 含备份文件名");
    }
    checkInt(countLogs(logs, "payroll.generate"), 1, "payroll.generate 审计 1 条");

    // 结算前自动备份（内容为结算前快照）
    const std::filesystem::path backupDir = t.backupDir();
    const std::vector<std::string> backups = listDbFiles(backupDir);
    checkInt(static_cast<long long>(backups.size()), 1, "首次结算生成 1 个备份文件");
    std::string firstBackupName;
    if (!backups.empty()) {
        firstBackupName = backups[0];
        check(isBackupFileName(firstBackupName), "备份文件名形如 payroll-YYYYMMDD-HHMMSS.db");
        const std::filesystem::path firstBackupPath = backupDir / firstBackupName;
        check(backupOpensCleanly(firstBackupPath, "E001"), "备份可独立打开且含员工 E001");
        check(backupHasNoPayroll(firstBackupPath, "2025-01"), "首次备份为结算前快照（无 2025-01 薪酬行）");
    }

    // 重复结算未确认覆盖：失败且不改数据、不写审计、不新增备份
    const ServiceResult duplicate = svc.generateMonthly(kRoleClerk, "2025-01", false);
    check(!duplicate.ok, "未确认覆盖重复结算失败");
    checkContains(duplicate.message, "已结算", "重复结算提示已结算");
    checkContains(duplicate.message, "覆盖", "重复结算提示需确认覆盖");
    {
        PayrollRepository payrollRepo(t.db);
        err.clear();
        const std::vector<PayrollItem> rows = payrollRepo.listByPeriod("2025-01", err);
        check(err.empty() && rows.size() == 1 && std::fabs(rows[0].total - 4750.0) < 0.005,
              "重复结算失败后原结果不变");
    }
    logs = loadAudit(t.db, auditErr);
    checkInt(countLogs(logs, "payroll.generate"), 1, "重复结算失败不写审计");
    checkInt(static_cast<long long>(listDbFiles(backupDir).size()), 1, "重复结算失败不新增备份");

    // 新增考勤 -> 覆盖结算
    checkOk(attendance.save(kRoleClerk, makeAttendance("E001", "2025-01-04", AttendanceStatus::LateOrEarly, "09:00", "18:00")),
            "E001 新增迟到+早退记录");
    const ServiceResult overwritten = svc.generateMonthly(kRoleAdmin, "2025-01", true);
    checkOk(overwritten, "确认覆盖重新结算成功");
    checkStr(overwritten.message, "2025-01 结算完成，共 1 人", "覆盖结算成功消息");
    {
        PayrollRepository payrollRepo(t.db);
        err.clear();
        const std::vector<PayrollItem> rows = payrollRepo.listByPeriod("2025-01", err);
        check(err.empty() && rows.size() == 1, "覆盖后 2025-01 仍只有 1 行");
        if (rows.size() == 1) {
            checkInt(rows[0].late_early_count, 3, "覆盖后迟到早退次数 3");
            checkMoney(rows[0].deduction, 750.0, "覆盖后扣款 750");
            checkMoney(rows[0].total, 4250.0, "覆盖后实发 4250");
        }
    }
    logs = loadAudit(t.db, auditErr);
    checkInt(countLogs(logs, "payroll.generate"), 2, "覆盖结算追加 1 条 payroll.generate");
    check(findLog(logs, "payroll.generate", "2025-01", kRoleAdmin) != nullptr, "覆盖结算审计角色为 admin");

    const std::vector<std::string> backupsAfter = listDbFiles(backupDir);
    checkInt(static_cast<long long>(backupsAfter.size()), 2, "覆盖结算再生成 1 个备份（共 2 个）");
    std::string secondBackupName;
    for (const std::string& name : backupsAfter) {
        if (name != firstBackupName) {
            secondBackupName = name;
        }
    }
    check(!secondBackupName.empty(), "两次备份文件名不同");
    if (!secondBackupName.empty()) {
        check(std::filesystem::exists(backupDir / firstBackupName), "旧备份未被覆盖");
        check(isBackupFileName(secondBackupName), "第二个备份文件名合法");
        double snapshotTotal = 0.0;
        const bool snapshotOk = backupPayrollTotal(backupDir / secondBackupName, "2025-01", snapshotTotal);
        check(snapshotOk, "第二个备份含覆盖前的 2025-01 快照");
        checkMoney(snapshotTotal, 4750.0, "第二个备份快照金额为旧值 4750");
    }

    // 查询接口
    err.clear();
    const std::vector<PayrollItem> byEmployee = svc.listByEmployee("E001", err);
    check(err.empty() && byEmployee.size() == 1 && std::fabs(byEmployee[0].total - 4250.0) < 0.005,
          "listByEmployee(E001) 返回 1 条 4250");
    err.clear();
    const std::vector<PayrollItem> noneByEmployee = svc.listByEmployee("E999", err);
    check(err.empty() && noneByEmployee.empty(), "listByEmployee(E999) 为空且无错误");
    err.clear();
    const std::vector<PayrollItem> badPeriodRows = svc.listByPeriod("2025-1", err);
    check(!err.empty() && badPeriodRows.empty(), "listByPeriod 非法月份返回空并报错");
    err.clear();
    const std::vector<PayrollItem> janRows = svc.listByPeriod("2025-01", err);
    check(err.empty() && janRows.size() == 1, "listByPeriod(2025-01) 返回 1 条");

    const ServiceResult badPeriodGen = svc.generateMonthly(kRoleAdmin, "2025-13", false);
    check(!badPeriodGen.ok, "generate 非法月份失败");
    checkContains(badPeriodGen.message, "月份", "generate 非法月份提示");
    logs = loadAudit(t.db, auditErr);
    checkInt(countLogs(logs, "payroll.generate"), 2, "非法月份不写结算审计");

    // 无在职员工：预览成功 0 条 + 警告；结算失败；不备份、不写库
    TempDb empty("pay_empty");
    if (!empty.init()) {
        check(false, "初始化空数据库（" + empty.error + "）");
        return;
    }
    PayrollService emptySvc(empty.db);
    std::string emptyErr;
    std::vector<std::string> emptyWarnings;
    const std::optional<std::vector<PayrollItem>> emptyPreview =
        emptySvc.previewMonthly("2025-01", &emptyWarnings, emptyErr);
    check(emptyErr.empty() && emptyPreview.has_value() && emptyPreview->empty(),
          "无在职员工时预览成功但 0 条");
    check(!emptyWarnings.empty() && emptyWarnings[0].find("在职员工") != std::string::npos,
          "无在职员工时给出警告");
    const ServiceResult emptyGen = emptySvc.generateMonthly(kRoleAdmin, "2025-01", false);
    check(!emptyGen.ok, "无在职员工时结算失败");
    checkContains(emptyGen.message, "没有在职员工", "无在职员工结算提示");
    {
        PayrollRepository payrollRepo(empty.db);
        std::string repoErr;
        const bool exists = payrollRepo.existsPeriod("2025-01", repoErr);
        check(!exists && repoErr.empty(), "失败结算未写入 payroll");
    }
    check(listDbFiles(empty.backupDir()).empty(), "失败结算不生成备份");
}

// ---------------------------------------------------------------------------
// 6. 12 月年度奖励
// ---------------------------------------------------------------------------

void testDecemberBonus() {
    section("PayrollService 12 月年度奖励");
    TempDb t("dec");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    EmployeeService employees(t.db);
    checkOk(employees.create(kRoleAdmin, makeEmployee("D001", "零次甲", "TEST-ID-3001", 1)),
            "准备 D001（2025 年 0 条）");
    checkOk(employees.create(kRoleAdmin, makeEmployee("D002", "两次乙", "TEST-ID-3002", 1)),
            "准备 D002（2025 年 2 条）");
    checkOk(employees.create(kRoleAdmin, makeEmployee("D003", "五次丙", "TEST-ID-3003", 1)),
            "准备 D003（2025 年 5 条）");

    AttendanceService attendance(t.db);
    // D001：仅 2024 年有 4 条迟到早退，2025 年 0 条（验证按自然年统计）
    checkOk(attendance.save(kRoleClerk, makeAttendance("D001", "2024-02-01", AttendanceStatus::LateOrEarly, "09:00")),
            "D001 2024 年迟到记录 1");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D001", "2024-03-01", AttendanceStatus::LateOrEarly, "09:00")),
            "D001 2024 年迟到记录 2");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D001", "2024-04-01", AttendanceStatus::LateOrEarly, "09:00")),
            "D001 2024 年迟到记录 3");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D001", "2024-05-01", AttendanceStatus::LateOrEarly, "09:00")),
            "D001 2024 年迟到记录 4");
    // D002：2025 年 2 条带时间的迟到早退 + 1 条无时间迟到早退（奖励口径不计）+ 1 条请假
    checkOk(attendance.save(kRoleClerk, makeAttendance("D002", "2025-03-05", AttendanceStatus::LateOrEarly, "09:05")),
            "D002 2025 年迟到 1");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D002", "2025-06-10", AttendanceStatus::LateOrEarly, "", "17:10")),
            "D002 2025 年早退 2");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D002", "2025-07-01", AttendanceStatus::LateOrEarly)),
            "D002 无时间迟到早退记录");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D002", "2025-08-01", AttendanceStatus::Leave)),
            "D002 请假记录");
    // D003：2025 年 5 条带时间的迟到早退
    checkOk(attendance.save(kRoleClerk, makeAttendance("D003", "2025-02-03", AttendanceStatus::LateOrEarly, "09:00")),
            "D003 2025 年迟到 1");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D003", "2025-04-04", AttendanceStatus::LateOrEarly, "09:00")),
            "D003 2025 年迟到 2");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D003", "2025-05-05", AttendanceStatus::LateOrEarly, "09:00")),
            "D003 2025 年迟到 3");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D003", "2025-09-09", AttendanceStatus::LateOrEarly, "09:00")),
            "D003 2025 年迟到 4");
    checkOk(attendance.save(kRoleClerk, makeAttendance("D003", "2025-10-10", AttendanceStatus::LateOrEarly, "09:00")),
            "D003 2025 年迟到 5");

    PayrollService svc(t.db);
    std::string err;
    std::vector<std::string> warnings;
    const std::optional<std::vector<PayrollItem>> preview = svc.previewMonthly("2025-12", &warnings, err);
    check(err.empty() && preview.has_value(), "预览 2025-12 成功");
    check(warnings.empty(), "2025-12 预览无警告");
    if (preview.has_value()) {
        checkInt(static_cast<long long>(preview->size()), 3, "2025-12 预览 3 人");
        const PayrollItem* d1 = findItem(*preview, "D001");
        const PayrollItem* d2 = findItem(*preview, "D002");
        const PayrollItem* d3 = findItem(*preview, "D003");
        check(d1 != nullptr, "预览含 D001");
        if (d1 != nullptr) {
            check(d1->bonus_level.has_value() && *d1->bonus_level == 3, "D001 全年 0 条 -> 奖励等级 3");
            checkMoney(d1->bonus, 15000.0, "D001 奖励 15000");
            checkMoney(d1->base_salary, 5000.0, "D001 基本工资 5000");
            checkMoney(d1->total, 20000.0, "D001 实发 20000");
        }
        check(d2 != nullptr, "预览含 D002");
        if (d2 != nullptr) {
            check(d2->bonus_level.has_value() && *d2->bonus_level == 2, "D002 全年 2 条 -> 奖励等级 2");
            checkMoney(d2->bonus, 10000.0, "D002 奖励 10000");
            checkMoney(d2->total, 15000.0, "D002 实发 15000");
        }
        check(d3 != nullptr, "预览含 D003");
        if (d3 != nullptr) {
            check(d3->bonus_level.has_value() && *d3->bonus_level == 1, "D003 全年 5 条 -> 奖励等级 1");
            checkMoney(d3->bonus, 5000.0, "D003 奖励 5000");
            checkMoney(d3->total, 10000.0, "D003 实发 10000");
        }
    }

    const ServiceResult generated = svc.generateMonthly(kRoleAdmin, "2025-12", false);
    checkOk(generated, "结算 2025-12");
    checkStr(generated.message, "2025-12 结算完成，共 3 人", "2025-12 结算消息");
    err.clear();
    const std::vector<PayrollItem> rows = svc.listByPeriod("2025-12", err);
    check(err.empty() && rows.size() == 3, "2025-12 薪酬 3 行");
    const PayrollItem* savedD1 = findItem(rows, "D001");
    check(savedD1 != nullptr && savedD1->bonus_level.has_value() && *savedD1->bonus_level == 3,
          "落库 D001 奖励等级 3");
    if (savedD1 != nullptr) {
        checkMoney(savedD1->bonus, 15000.0, "落库 D001 奖励 15000");
    }
    const PayrollItem* savedD3 = findItem(rows, "D003");
    check(savedD3 != nullptr && savedD3->bonus_level.has_value() && *savedD3->bonus_level == 1,
          "落库 D003 奖励等级 1");
    if (savedD3 != nullptr) {
        checkMoney(savedD3->total, 10000.0, "落库 D003 实发 10000");
    }

    // 非 12 月不叠加年度奖励
    err.clear();
    warnings.clear();
    const std::optional<std::vector<PayrollItem>> janPreview = svc.previewMonthly("2025-01", &warnings, err);
    check(err.empty() && janPreview.has_value() && janPreview->size() == 3, "预览 2025-01 成功");
    if (janPreview.has_value()) {
        const PayrollItem* janD3 = findItem(*janPreview, "D003");
        check(janD3 != nullptr && !janD3->bonus_level.has_value() && std::fabs(janD3->bonus) < 1e-9,
              "非 12 月不叠加年度奖励");
        if (janD3 != nullptr) {
            checkMoney(janD3->total, 5000.0, "D003 2025-01 实发 5000（无奖励）");
        }
    }

    // 奖励等级表缺少对应等级：warning + 奖励按 0 计
    std::string execErr;
    const bool removed = t.db.exec("DELETE FROM bonus_levels WHERE level = 3", execErr);
    check(removed, "模拟奖励等级表缺少 3 级");
    err.clear();
    warnings.clear();
    const std::optional<std::vector<PayrollItem>> missingPreview = svc.previewMonthly("2025-12", &warnings, err);
    check(err.empty() && missingPreview.has_value(), "缺少奖励等级时预览仍可计算");
    if (missingPreview.has_value()) {
        const PayrollItem* missD1 = findItem(*missingPreview, "D001");
        check(missD1 != nullptr && missD1->bonus_level.has_value() && *missD1->bonus_level == 3,
              "D001 仍记录奖励等级 3");
        if (missD1 != nullptr) {
            checkMoney(missD1->bonus, 0.0, "缺奖励等级时奖励按 0 计");
            checkMoney(missD1->total, 5000.0, "缺奖励等级时实发 5000");
        }
    }
    bool hasBonusWarning = false;
    for (const std::string& text : warnings) {
        if (text.find("D001") != std::string::npos && text.find("奖励") != std::string::npos) {
            hasBonusWarning = true;
        }
    }
    check(hasBonusWarning, "缺奖励等级时给出警告");
}

// ---------------------------------------------------------------------------
// 7. ComplaintService
// ---------------------------------------------------------------------------

void testComplaintService() {
    section("ComplaintService 投诉");
    TempDb t("cmp");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    EmployeeService employees(t.db);
    checkOk(employees.create(kRoleAdmin, makeEmployee("E001", "张三", "TEST-ID-4001", 1)), "准备员工 E001");

    ComplaintService svc(t.db);
    std::string err;

    ServiceResult submitted = svc.submit(kRoleEmployee, "E001", "测试投诉：加班费未显示", "2025-01-10");
    checkOk(submitted, "员工提交投诉成功");
    checkStr(submitted.message, "投诉已提交", "投诉提交成功提示");
    err.clear();
    std::vector<Complaint> all = svc.list(-1, err);
    check(err.empty() && all.size() == 1, "投诉列表 1 条");
    long long complaintId = 0;
    if (!all.empty()) {
        complaintId = all[0].id;
        check(complaintId > 0, "投诉编号已生成");
        checkStr(all[0].employee_id, "E001", "投诉工号");
        checkStr(all[0].content, "测试投诉：加班费未显示", "投诉内容");
        checkStr(all[0].created_date, "2025-01-10", "投诉日期");
        check(!all[0].is_solved, "新投诉未解决");
        check(all[0].handling_message.empty(), "新投诉无处理意见");
        check(all[0].handled_date.empty(), "新投诉无处理日期");
    }

    std::string auditErr;
    std::vector<AuditEntry> logs = loadAudit(t.db, auditErr);
    check(auditErr.empty(), "读取审计日志");
    check(findLog(logs, "complaint.submit", "E001", kRoleEmployee) != nullptr,
          "complaint.submit 审计（角色 employee，detail 含工号）");

    checkFail(svc.submit(kRoleEmployee, "E001", "", "2025-01-10"), "内容", "空内容被拒绝");
    checkFail(svc.submit(kRoleEmployee, "E001", "   \t ", "2025-01-10"), "内容", "纯空白内容被拒绝");
    checkFail(svc.submit(kRoleEmployee, "E999", "不存在员工", "2025-01-10"), "员工不存在",
              "不存在员工提交被拒绝");
    checkFail(svc.submit(kRoleEmployee, "E001", "非法日期", "2025-02-30"), "日期", "非法日期提交被拒绝");
    err.clear();
    checkInt(static_cast<long long>(svc.list(-1, err).size()), 1, "失败提交不新增投诉");

    // 处理权限与参数校验
    checkFail(svc.resolve(kRoleEmployee, complaintId, "员工越权处理", "2025-01-11"), "仅管理员",
              "员工角色处理投诉被拒绝");
    checkFail(svc.resolve(kRoleClerk, complaintId, "录入员越权处理", "2025-01-11"), "仅管理员",
              "录入员角色处理投诉被拒绝");
    checkFail(svc.resolve(kRoleAdmin, complaintId, "  ", "2025-01-11"), "处理意见", "空处理意见被拒绝");
    checkFail(svc.resolve(kRoleAdmin, complaintId, "已处理", "2025-02-30"), "日期", "非法处理日期被拒绝");
    err.clear();
    const std::vector<Complaint> stillOpen = svc.list(0, err);
    check(err.empty() && stillOpen.size() == 1 && !stillOpen[0].is_solved, "失败处理不改动投诉状态");

    // 管理员处理成功
    ServiceResult resolved = svc.resolve(kRoleAdmin, complaintId, "已核实并回复员工", "2025-01-11");
    checkOk(resolved, "管理员处理投诉成功");
    checkStr(resolved.message, "投诉已处理", "投诉处理成功提示");
    err.clear();
    const std::vector<Complaint> solved = svc.list(1, err);
    check(err.empty() && solved.size() == 1, "已解决筛选返回 1 条");
    if (!solved.empty()) {
        check(solved[0].is_solved, "is_solved=true");
        checkStr(solved[0].handling_message, "已核实并回复员工", "处理意见已保存");
        checkStr(solved[0].handled_date, "2025-01-11", "处理日期已保存");
    }
    err.clear();
    const std::vector<Complaint> openAfter = svc.list(0, err);
    check(err.empty() && openAfter.empty(), "未解决筛选为空");

    logs = loadAudit(t.db, auditErr);
    check(findLog(logs, "complaint.resolve", std::to_string(complaintId), kRoleAdmin) != nullptr,
          "complaint.resolve 审计（角色 admin）");
    checkInt(countLogs(logs, "complaint.resolve"), 1, "越权/非法处理不写审计");

    checkFail(svc.resolve(kRoleAdmin, 999999, "处理不存在投诉", "2025-01-11"), "不存在",
              "处理不存在投诉失败");

    // 再提交一条，验证筛选分离
    checkOk(svc.submit(kRoleEmployee, "E001", "第二条投诉", "2025-01-12"), "再次提交投诉成功");
    err.clear();
    const std::vector<Complaint> openList = svc.list(0, err);
    check(err.empty() && openList.size() == 1, "未解决筛选 1 条");
    err.clear();
    const std::vector<Complaint> solvedList = svc.list(1, err);
    check(err.empty() && solvedList.size() == 1, "已解决筛选 1 条");
    err.clear();
    const std::vector<Complaint> allList = svc.list(-1, err);
    check(err.empty() && allList.size() == 2, "全部筛选 2 条");
}

// ---------------------------------------------------------------------------
// 8. ReportService 汇总与 CSV 导出
// ---------------------------------------------------------------------------

void testReportService() {
    section("ReportService 报表与 CSV 导出");
    TempDb t("rpt");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    EmployeeService employees(t.db);
    checkOk(employees.create(kRoleAdmin, makeEmployee("E001", "张三", "TEST-ID-5001", 1)), "准备 E001（级别 1）");
    checkOk(employees.create(kRoleAdmin, makeEmployee("E002", "李四", "TEST-ID-5002", 3)), "准备 E002（级别 3）");
    checkOk(employees.create(kRoleAdmin, makeEmployee("E003", "王五", "TEST-ID-5003", 2)), "准备 E003（级别 2）");

    AttendanceService attendance(t.db);
    checkOk(attendance.save(kRoleClerk, makeAttendance("E001", "2025-01-03", AttendanceStatus::LateOrEarly, "09:00")),
            "E001 迟到 1 次");
    checkOk(attendance.save(kRoleClerk, makeAttendance("E002", "2025-01-04", AttendanceStatus::WeekendOvertime)),
            "E002 周末加班 1 天");
    checkOk(attendance.save(kRoleClerk, makeAttendance("E002", "2025-01-05", AttendanceStatus::HolidayOvertime)),
            "E002 节假日加班 1 天");
    checkOk(attendance.save(kRoleClerk, makeAttendance("E003", "2025-01-06", AttendanceStatus::LateOrEarly, "09:00")),
            "E003 迟到记录 1");
    checkOk(attendance.save(kRoleClerk, makeAttendance("E003", "2025-01-07", AttendanceStatus::LateOrEarly, "09:10")),
            "E003 迟到记录 2");

    ReportService svc(t.db);
    std::string err;

    // 未结算 / 非法月份
    err.clear();
    check(!svc.monthlySummary("2025-01", err).has_value(), "未结算月份汇总返回空");
    checkContains(err, "暂无薪酬数据", "未结算汇总提示");
    err.clear();
    check(!svc.monthlySummary("2025-13", err).has_value(), "非法月份汇总返回空");
    checkContains(err, "月份", "非法月份汇总提示");

    const std::filesystem::path csvPath = t.dir / "payroll_2025-01.csv";
    err.clear();
    check(!svc.exportPayrollCsv("2025-01", csvPath.u8string(), err), "未结算月份导出失败");
    checkContains(err, "暂无薪酬数据", "未结算导出提示");
    check(!std::filesystem::exists(csvPath), "未结算导出不产生文件");

    PayrollService payroll(t.db);
    checkOk(payroll.generateMonthly(kRoleClerk, "2025-01", false), "结算 2025-01");

    // 汇总：E001 4750、E002 17678.57、E003 9000
    err.clear();
    const std::optional<MonthlyReportSummary> summaryOpt = svc.monthlySummary("2025-01", err);
    check(err.empty() && summaryOpt.has_value(), "2025-01 汇总成功");
    if (summaryOpt.has_value()) {
        const MonthlyReportSummary& s = *summaryOpt;
        checkInt(s.employee_count, 3, "汇总人数 3");
        checkInt(s.late_early_count_total, 3, "迟到早退次数合计 3");
        checkInt(s.weekend_overtime_days_total, 1, "周末加班天数合计 1");
        checkInt(s.holiday_overtime_days_total, 1, "节假日加班天数合计 1");
        checkMoney(s.base_salary_total, 30000.0, "基本工资合计 30000");
        checkMoney(s.deduction_total, 1250.0, "扣款合计 1250");
        checkMoney(s.overtime_pay_total, 2678.57, "加班费合计 2678.57");
        checkMoney(s.bonus_total, 0.0, "奖励合计 0");
        checkMoney(s.gross_total, 31428.57, "应发合计 31428.57");
        checkMoney(s.net_total, 31428.57, "实发合计 31428.57");
    }

    std::string listErr;
    const std::vector<PayrollItem> items = payroll.listByPeriod("2025-01", listErr);
    check(listErr.empty() && items.size() == 3, "2025-01 明细 3 条");
    double totalSum = 0.0;
    double baseSum = 0.0;
    for (const PayrollItem& item : items) {
        totalSum += item.total;
        baseSum += item.base_salary;
    }
    if (summaryOpt.has_value()) {
        checkMoney(summaryOpt->net_total, totalSum, "实发合计等于明细求和");
        checkMoney(summaryOpt->base_salary_total, baseSum, "基本工资合计等于明细求和");
        checkMoney(summaryOpt->gross_total + summaryOpt->bonus_total, summaryOpt->net_total,
                   "应发合计 + 奖励合计 = 实发合计");
    }

    // 导出 CSV
    err.clear();
    const bool exported = svc.exportPayrollCsv("2025-01", csvPath.u8string(), err);
    check(exported, "导出 2025-01 CSV 成功");
    check(err.empty(), "导出成功时 error 为空");
    check(std::filesystem::exists(csvPath), "CSV 文件已生成");

    const std::string bytes = readAllBytes(csvPath);
    check(bytes.size() > 3, "CSV 文件非空");
    const bool hasBom = bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
                        static_cast<unsigned char>(bytes[1]) == 0xBB &&
                        static_cast<unsigned char>(bytes[2]) == 0xBF;
    check(hasBom, "CSV 开头为 UTF-8 BOM (EF BB BF)");
    const std::string header =
        "结算月份,工号,姓名,基本工资,迟到早退次数,扣款,周末加班天数,节假日加班天数,加班费,奖励等级,年度奖励,实发合计";
    check(bytes.find(header) == 3, "CSV 表头正确且紧随 BOM");
    checkContains(bytes, "2025-01,E001,张三,5000.00,1,250.00,0,0,0.00,,0.00,4750.00\r\n", "E001 明细行");
    checkContains(bytes, "2025-01,E002,李四,15000.00,0,0.00,1,1,2678.57,,0.00,17678.57\r\n", "E002 明细行");
    checkContains(bytes, "2025-01,E003,王五,10000.00,2,1000.00,0,0,0.00,,0.00,9000.00\r\n", "E003 明细行");
    checkInt(countOccurrences(bytes, "\r\n"), 4, "CSV 共 4 行（表头 + 3 条明细）");

    // 导出失败分支
    err.clear();
    check(!svc.exportPayrollCsv("2025-13", csvPath.u8string(), err), "非法月份导出失败");
    checkContains(err, "月份", "非法月份导出提示");
    err.clear();
    check(!svc.exportPayrollCsv("2025-02", csvPath.u8string(), err), "无数据月份导出失败");
    checkContains(err, "暂无薪酬数据", "无数据月份导出提示");
    err.clear();
    const std::filesystem::path blockedPath = t.dir / "no_such_dir" / "out.csv";
    check(!svc.exportPayrollCsv("2025-01", blockedPath.u8string(), err), "不可写路径导出失败");
    check(!err.empty(), "不可写路径导出给出错误");

    // CSV 转义：含逗号与引号的姓名
    TempDb esc("csv_esc");
    if (!esc.init()) {
        check(false, "初始化转义测试数据库（" + esc.error + "）");
        return;
    }
    EmployeeService escEmployees(esc.db);
    checkOk(escEmployees.create(kRoleAdmin, makeEmployee("E004", "测试,甲\"乙", "TEST-ID-5004", 1)),
            "准备姓名含逗号与引号的员工");
    PayrollService escPayroll(esc.db);
    checkOk(escPayroll.generateMonthly(kRoleClerk, "2025-03", false), "结算 2025-03");
    ReportService escReport(esc.db);
    const std::filesystem::path escPath = esc.dir / "escaped.csv";
    std::string escErr;
    check(escReport.exportPayrollCsv("2025-03", escPath.u8string(), escErr), "导出含特殊字符姓名的 CSV");
    const std::string escBytes = readAllBytes(escPath);
    checkContains(escBytes, "2025-03,E004,\"测试,甲\"\"乙\",5000.00,0,0.00,0,0,0.00,,0.00,5000.00\r\n",
                  "逗号/引号字段按 CSV 规则转义");
}

// ---------------------------------------------------------------------------
// 9. AuthService 登录与账号（加盐 SHA-256）
// ---------------------------------------------------------------------------

// 直接对底层连接执行只读标量查询（核对 users 表计数/存储格式，本文件不引入 bcrypt）
long long scalarInt(Database& db, const std::string& sql) {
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

std::string scalarText(Database& db, const std::string& sql) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db.handle(), sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        return std::string();
    }
    std::string value;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        if (text != nullptr) {
            value.assign(reinterpret_cast<const char*>(text),
                         static_cast<std::size_t>(sqlite3_column_bytes(stmt, 0)));
        }
    }
    sqlite3_finalize(stmt);
    return value;
}

bool containsText(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// 是否恰好为 expectedLength 位的十六进制小写字符
bool isLowerHex(const std::string& text, std::size_t expectedLength) {
    if (text.size() != expectedLength) {
        return false;
    }
    for (char ch : text) {
        const bool digit = ch >= '0' && ch <= '9';
        const bool lower = ch >= 'a' && ch <= 'f';
        if (!digit && !lower) {
            return false;
        }
    }
    return true;
}

void testAuthService() {
    section("AuthService 登录与账号");
    TempDb t("auth");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    AuthService auth(t.db);
    UserRepository users(t.db);
    std::string err;

    // ---- 默认账号：首次创建、重复调用幂等、不覆盖已有密码 ----
    check(auth.ensureDefaultAccounts(err) && err.empty(), "ensureDefaultAccounts 首次创建默认账号成功");
    const std::string adminHashFirst = scalarText(t.db, "SELECT password_hash FROM users WHERE username = 'admin'");
    const std::string adminSaltFirst = scalarText(t.db, "SELECT salt FROM users WHERE username = 'admin'");
    check(auth.ensureDefaultAccounts(err) && err.empty(), "ensureDefaultAccounts 再次调用成功（幂等）");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users"), 3, "默认账号共 3 个（调用两次不重复插入）");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users WHERE active = 1"), 3, "三个默认账号均为启用状态");
    check(scalarText(t.db, "SELECT password_hash FROM users WHERE username = 'admin'") == adminHashFirst &&
              scalarText(t.db, "SELECT salt FROM users WHERE username = 'admin'") == adminSaltFirst,
          "再次调用 ensureDefaultAccounts 不覆盖已有密码哈希与盐");

    const std::optional<UserAccount> adminRow = users.findByUsername("admin", err);
    const bool adminRowOk = adminRow.has_value() && err.empty() && adminRow->role == kRoleAdmin &&
                            adminRow->display_name == "系统管理员" && adminRow->employee_id.empty() &&
                            adminRow->active && !adminRow->created_at.empty() && !adminRow->updated_at.empty();
    check(adminRowOk, "admin 账号角色=admin、显示名称=系统管理员、未绑定工号");
    const std::optional<UserAccount> clerkRow = users.findByUsername("clerk", err);
    check(clerkRow.has_value() && err.empty() && clerkRow->role == kRoleClerk && clerkRow->display_name == "录入员",
          "clerk 账号角色=clerk、显示名称=录入员");
    const std::optional<UserAccount> employeeRow = users.findByUsername("employee", err);
    check(employeeRow.has_value() && err.empty() && employeeRow->role == kRoleEmployee &&
              employeeRow->display_name == "普通员工",
          "employee 账号角色=employee、显示名称=普通员工");

    // ---- 存储格式：不存明文；password_hash 64 位十六进制、salt 32 位十六进制且互不相同 ----
    const std::string adminHash = scalarText(t.db, "SELECT password_hash FROM users WHERE username = 'admin'");
    const std::string adminSalt = scalarText(t.db, "SELECT salt FROM users WHERE username = 'admin'");
    const std::string clerkSalt = scalarText(t.db, "SELECT salt FROM users WHERE username = 'clerk'");
    const std::string employeeSalt = scalarText(t.db, "SELECT salt FROM users WHERE username = 'employee'");
    check(isLowerHex(adminHash, 64), "password_hash 为 64 位十六进制小写（SHA-256）");
    check(isLowerHex(adminSalt, 32), "salt 为 32 位十六进制小写（16 字节随机盐）");
    check(isLowerHex(clerkSalt, 32) && isLowerHex(employeeSalt, 32) && adminSalt != clerkSalt &&
              clerkSalt != employeeSalt && adminSalt != employeeSalt,
          "三个默认账号的随机盐互不相同");
    check(!containsText(adminHash, "admin123") && !containsText(adminSalt, "admin123"),
          "admin 的密码哈希/盐中不含明文密码");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users WHERE password_hash IN ('admin123','clerk123','employee123')"),
             0, "users 表不存在明文密码行");

    // ---- 空账号 / 空密码：失败并给出明确中文提示 ----
    const LoginResult emptyBoth = auth.login("", "");
    check(!emptyBoth.ok && containsText(emptyBoth.message, "请输入"), "空账号空密码登录失败并提示请输入");
    const LoginResult emptyUser = auth.login("", "admin123");
    check(!emptyUser.ok && containsText(emptyUser.message, "请输入"), "空账号登录失败并提示请输入");
    const LoginResult emptyPassword = auth.login("admin", "");
    check(!emptyPassword.ok && containsText(emptyPassword.message, "请输入") &&
              containsText(emptyPassword.message, "密码"),
          "空密码登录失败并提示请输入密码");

    // ---- 密码错误 / 账号不存在：统一提示，不泄露账号是否存在 ----
    const LoginResult wrongPassword = auth.login("admin", "wrong-password");
    const LoginResult unknownUser = auth.login("no-such-user", "admin123");
    check(!wrongPassword.ok && !unknownUser.ok, "密码错误与账号不存在均登录失败");
    checkStr(wrongPassword.message, "账号或密码错误", "密码错误提示为账号或密码错误");
    checkStr(unknownUser.message, "账号或密码错误", "账号不存在提示为账号或密码错误（与密码错误一致）");
    const LoginResult wrongPasswordClerk = auth.login("clerk", "admin123");
    check(!wrongPasswordClerk.ok && wrongPasswordClerk.message == wrongPassword.message,
          "其他账号输错密码同样失败且提示一致");

    // ---- 三个默认账号登录成功，角色/显示名称由账号决定 ----
    const LoginResult adminLogin = auth.login("admin", "admin123");
    check(adminLogin.ok, "admin / admin123 登录成功");
    checkStr(adminLogin.username, "admin", "登录结果回传用户名 admin");
    checkStr(adminLogin.role, kRoleAdmin, "admin 登录角色为 admin");
    checkStr(adminLogin.displayName, "系统管理员", "admin 登录显示名称为系统管理员");
    check(adminLogin.employeeId.empty(), "admin 登录未绑定工号（空串）");

    const LoginResult clerkLogin = auth.login("clerk", "clerk123");
    check(clerkLogin.ok, "clerk / clerk123 登录成功");
    checkStr(clerkLogin.username, "clerk", "登录结果回传用户名 clerk");
    checkStr(clerkLogin.role, kRoleClerk, "clerk 登录角色为 clerk");
    checkStr(clerkLogin.displayName, "录入员", "clerk 登录显示名称为录入员");

    const LoginResult employeeLogin = auth.login("employee", "employee123");
    check(employeeLogin.ok, "employee / employee123 登录成功");
    checkStr(employeeLogin.username, "employee", "登录结果回传用户名 employee");
    checkStr(employeeLogin.role, kRoleEmployee, "employee 登录角色为 employee");
    checkStr(employeeLogin.displayName, "普通员工", "employee 登录显示名称为普通员工");

    // ---- 成功登录写审计 auth.login；失败登录不写审计 ----
    std::string auditErr;
    const std::vector<AuditEntry> logs = loadAudit(t.db, auditErr);
    check(auditErr.empty(), "读取审计日志成功");
    checkInt(countLogs(logs, "auth.login"), 3, "仅 3 次成功登录写入 auth.login（失败登录不写审计）");
    const AuditEntry* adminLog = findLog(logs, "auth.login", "admin", kRoleAdmin);
    check(adminLog != nullptr && !adminLog->at.empty(), "admin 成功登录写入审计（actor_role=admin，detail=admin）");
    const AuditEntry* clerkLog = findLog(logs, "auth.login", "clerk", kRoleClerk);
    check(clerkLog != nullptr, "clerk 成功登录写入审计（actor_role=clerk，detail=clerk）");
    const AuditEntry* employeeLog = findLog(logs, "auth.login", "employee", kRoleEmployee);
    check(employeeLog != nullptr, "employee 成功登录写入审计（actor_role=employee，detail=employee）");

    // ---- UserRepository：不存在账号 / 重复插入 ----
    err.clear();
    check(!users.findByUsername("ghost", err).has_value() && err.empty(),
          "findByUsername 不存在的账号返回空且 error 为空");
    err.clear();
    bool ok = adminRow.has_value() && users.insert(*adminRow, err);
    check(!ok && containsText(err, "账号已存在"), "UserRepository::insert 重复账号被拒绝并提示账号已存在");
    if (adminRow.has_value()) {
        check(adminRow->password_hash == adminHash && adminRow->salt == adminSalt,
              "默认账号 admin 的密码哈希与盐已正确持久化");
    }

    // ---- updatePassword：旧密码失效、新密码生效（复用 clerk 的盐+摘要，即把 admin 密码设为 clerk123） ----
    const std::string clerkHash = scalarText(t.db, "SELECT password_hash FROM users WHERE username = 'clerk'");
    err.clear();
    check(users.updatePassword("admin", clerkHash, clerkSalt, err) && err.empty(),
          "updatePassword 修改 admin 的密码摘要与盐成功");
    const LoginResult oldAdminPassword = auth.login("admin", "admin123");
    check(!oldAdminPassword.ok, "改密后旧密码 admin123 登录失败");
    checkStr(oldAdminPassword.message, "账号或密码错误", "改密后旧密码失败提示账号或密码错误");
    const LoginResult newAdminPassword = auth.login("admin", "clerk123");
    check(newAdminPassword.ok, "改密后新密码（clerk123）登录成功");
    checkStr(newAdminPassword.role, kRoleAdmin, "改密后 admin 角色仍为 admin");
    checkStr(newAdminPassword.displayName, "系统管理员", "改密后 admin 显示名称不变");
    err.clear();
    check(!users.updatePassword("ghost", clerkHash, clerkSalt, err), "updatePassword 对不存在的账号失败");
    checkContains(err, "账号不存在", "updatePassword 不存在账号提示账号不存在");

    // ensureDefaultAccounts 不覆盖已被修改的密码
    check(auth.ensureDefaultAccounts(err) && err.empty(), "改密后再次 ensureDefaultAccounts 成功");
    const LoginResult afterEnsure = auth.login("admin", "admin123");
    check(!afterEnsure.ok, "ensureDefaultAccounts 不会把已修改的 admin 密码重置为 admin123");
    const LoginResult changedStillValid = auth.login("admin", "clerk123");
    check(changedStillValid.ok && changedStillValid.role == kRoleAdmin, "已修改的 admin 新密码仍然有效");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users"), 3, "多次 ensureDefaultAccounts 后账号数仍为 3");

    // ---- setActive：停用后不能登录，恢复启用后可登录 ----
    err.clear();
    check(users.setActive("clerk", false, err) && err.empty(), "setActive 停用 clerk 成功");
    const LoginResult disabledLogin = auth.login("clerk", "clerk123");
    check(!disabledLogin.ok, "停用账号使用正确密码登录失败");
    checkContains(disabledLogin.message, "停用", "停用账号登录提示账号已停用");
    const LoginResult disabledWrongPassword = auth.login("clerk", "wrong-password");
    check(!disabledWrongPassword.ok && disabledWrongPassword.message == "账号或密码错误",
          "停用账号输错密码仍提示账号或密码错误（不泄露停用状态）");
    err.clear();
    check(users.setActive("clerk", true, err) && err.empty(), "setActive 恢复 clerk 启用成功");
    const LoginResult enabledLogin = auth.login("clerk", "clerk123");
    check(enabledLogin.ok && enabledLogin.role == kRoleClerk, "恢复启用后 clerk 登录成功且角色为 clerk");
    checkInt(scalarInt(t.db, "SELECT active FROM users WHERE username = 'clerk'"), 1, "恢复启用后 clerk active=1");
    err.clear();
    check(!users.setActive("ghost", false, err), "setActive 对不存在的账号失败");
    checkContains(err, "账号不存在", "setActive 不存在账号提示账号不存在");

    // ---- 员工账号绑定工号：登录结果返回 employeeId（复用 employee 的盐/摘要，密码仍为 employee123） ----
    EmployeeService employees(t.db);
    checkOk(employees.create(kRoleAdmin, makeEmployee("E001", "张三", "TEST-ID-6001", 2)),
            "准备员工 E001 用于账号绑定");
    UserAccount bound;
    bound.username = "emp_e001";
    bound.password_hash = scalarText(t.db, "SELECT password_hash FROM users WHERE username = 'employee'");
    bound.salt = employeeSalt;
    bound.role = kRoleEmployee;
    bound.display_name = "张三";
    bound.employee_id = "E001";
    bound.active = true;
    err.clear();
    check(users.insert(bound, err) && err.empty(), "UserRepository::insert 新增绑定工号的员工账号");
    const LoginResult boundLogin = auth.login("emp_e001", "employee123");
    check(boundLogin.ok, "绑定工号的员工账号登录成功");
    checkStr(boundLogin.username, "emp_e001", "登录结果回传用户名 emp_e001");
    checkStr(boundLogin.role, kRoleEmployee, "绑定工号账号登录角色为 employee");
    checkStr(boundLogin.employeeId, "E001", "登录结果返回 employeeId=E001");
    checkStr(boundLogin.displayName, "张三", "登录结果返回账号显示名称");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users"), 4, "新增绑定账号后 users 共 4 个");
}

// ---------------------------------------------------------------------------
// 10. 员工账号：新增员工同步创建账号 / 重置密码 / 审计
// ---------------------------------------------------------------------------

void testEmployeeAccounts() {
    section("员工账号：新增同步创建账号与重置密码");
    TempDb t("empacc");
    if (!t.init()) {
        check(false, "初始化临时数据库（" + t.error + "）");
        return;
    }

    // ---- 登录密码规则辅助 ----
    check(isValidAccountPassword("pass1234"), "普通密码合法");
    check(isValidAccountPassword("abc123"), "恰好 6 位合法");
    check(isValidAccountPassword(std::string(64, 'a')), "恰好 64 位合法");
    check(!isValidAccountPassword(std::string(65, 'a')), "65 位超长被拒绝");
    check(!isValidAccountPassword("12345"), "5 位过短被拒绝");
    check(!isValidAccountPassword(""), "空密码被拒绝");
    check(!isValidAccountPassword("pass 1234"), "含空格被拒绝");
    check(!isValidAccountPassword("pass\t1234"), "含制表符被拒绝");
    check(!isValidAccountPassword("pass\n1234"), "含换行被拒绝");
    check(!isValidAccountPassword("pass\r1234"), "含回车被拒绝");
    check(!isValidAccountPassword("ab\vcd12"), "含垂直制表符被拒绝");
    check(!isValidAccountPassword("ab\fcd12"), "含换页符被拒绝");
    check(isValidAccountPassword(u8"密码abc123"), "含 UTF-8 中文密码合法");
    check(isValidAccountPassword("p@ss!#%^"), "含符号密码合法");

    EmployeeService employees(t.db);
    AuthService auth(t.db);
    UserRepository users(t.db);
    std::string err;

    // ---- admin 新增 E101：员工与账号同时创建 ----
    ServiceResult r101 = employees.createWithAccount(
        kRoleAdmin, makeEmployee("E101", "账号测试", "TEST-ID-0101", 1), "pass1234");
    checkOk(r101, "admin 新增 E101 并同步创建账号成功");
    checkStr(r101.message, "员工与登录账号已创建（账号：E101）", "E101 成功提示含账号");
    err.clear();
    const std::optional<Employee> e101 = employees.findById("E101", err);
    check(err.empty() && e101.has_value() && e101->name == "账号测试", "E101 员工档案已写入");
    err.clear();
    const std::optional<UserAccount> u101 = users.findByUsername("E101", err);
    check(err.empty() && u101.has_value(), "E101 登录账号已写入 users");
    if (u101.has_value()) {
        checkStr(u101->role, kRoleEmployee, "E101 账号角色为 employee");
        checkStr(u101->employee_id, "E101", "E101 账号绑定 employee_id=E101");
        checkStr(u101->display_name, "账号测试", "E101 账号显示名为员工姓名");
        check(u101->active, "E101 账号默认启用");
        check(isLowerHex(u101->salt, 32), "E101 账号盐为 32 位十六进制");
        check(isLowerHex(u101->password_hash, 64), "E101 账号密码摘要为 64 位十六进制");
        check(!containsText(u101->password_hash, "pass1234") && !containsText(u101->salt, "pass1234"),
              "E101 账号哈希与盐不含明文密码");
    }
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users WHERE username = 'E101' AND role = 'employee' "
                             "AND employee_id = 'E101' AND active = 1"),
             1, "users 表存在 E101 员工账号记录");
    const LoginResult login101 = auth.login("E101", "pass1234");
    check(login101.ok, "E101 / pass1234 登录成功");
    checkStr(login101.role, kRoleEmployee, "E101 登录角色为 employee");
    checkStr(login101.employeeId, "E101", "E101 登录返回 employeeId=E101");
    checkStr(login101.displayName, "账号测试", "E101 登录返回 displayName=账号测试");
    check(!auth.login("E101", "wrongpass").ok, "E101 错误密码登录失败");

    // ---- clerk 也可新增并同步创建账号 ----
    ServiceResult r102 = employees.createWithAccount(
        kRoleClerk, makeEmployee("E102", "录入员建", "TEST-ID-0102", 2), "clerk1234");
    checkOk(r102, "clerk 新增 E102 并同步创建账号成功");
    checkStr(r102.message, "员工与登录账号已创建（账号：E102）", "E102 成功提示含账号");
    const LoginResult login102 = auth.login("E102", "clerk1234");
    check(login102.ok && login102.role == kRoleEmployee, "E102 登录成功且角色为 employee");
    checkStr(login102.employeeId, "E102", "E102 登录返回 employeeId=E102");
    checkStr(login102.displayName, "录入员建", "E102 登录返回 displayName");

    // ---- 权限与密码校验：失败不写员工/账号/审计 ----
    const long long empCountBefore = scalarInt(t.db, "SELECT COUNT(*) FROM employees");
    const long long userCountBefore = scalarInt(t.db, "SELECT COUNT(*) FROM users");
    const long long auditCountBefore = scalarInt(t.db, "SELECT COUNT(*) FROM audit_log");
    checkFail(employees.createWithAccount(kRoleEmployee,
                                          makeEmployee("E103", "越权新增", "TEST-ID-0103", 1), "pass1234"),
              "仅管理员或录入员", "employee 角色调用 createWithAccount 被拒绝");
    checkFail(employees.createWithAccount(kRoleAdmin,
                                          makeEmployee("E103", "短密码", "TEST-ID-0103", 1), "123"),
              "登录密码", "短密码 123 被拒绝");
    checkFail(employees.createWithAccount(kRoleAdmin,
                                          makeEmployee("E103", "空密码", "TEST-ID-0103", 1), ""),
              "登录密码", "空密码被拒绝");
    checkFail(employees.createWithAccount(kRoleAdmin,
                                          makeEmployee("E103", "空格密码", "TEST-ID-0103", 1), "pass 1234"),
              "登录密码", "含空格密码 pass 1234 被拒绝");
    checkFail(employees.createWithAccount(kRoleAdmin,
                                          makeEmployee("E103", "制表符密码", "TEST-ID-0103", 1), "pass\t1234"),
              "登录密码", "含制表符密码被拒绝");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM employees"), empCountBefore,
             "失败新增不写入员工（employees 计数不变）");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users"), userCountBefore,
             "失败新增不写入账号（users 计数不变）");
    err.clear();
    check(!employees.findById("E103", err).has_value(), "失败新增后查不到 E103");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM audit_log"), auditCountBefore, "失败新增不写审计");

    // ---- 重复工号：先普通 create 再 createWithAccount；反向亦然 ----
    checkOk(employees.create(kRoleAdmin, makeEmployee("E103", "普通新增", "TEST-ID-0103", 1)),
            "普通 create E103 成功");
    checkFail(employees.createWithAccount(kRoleAdmin,
                                          makeEmployee("E103", "重复新增", "TEST-ID-0199", 1), "pass1234"),
              "工号已存在", "已有员工 E103 再 createWithAccount 被拒绝");

    ServiceResult r104 = employees.createWithAccount(
        kRoleAdmin, makeEmployee("E104", "反向重复", "TEST-ID-0104", 1), "pass1234");
    checkOk(r104, "createWithAccount E104 成功");
    checkFail(employees.create(kRoleAdmin, makeEmployee("E104", "再普通新增", "TEST-ID-0140", 1)),
              "工号已存在", "已建账号工号 E104 再普通 create 被拒绝");

    // ---- 工号与已有账号冲突（其他角色）：失败且员工不落库 ----
    UserAccount clerkGhost;
    clerkGhost.username = "E105";
    clerkGhost.password_hash = std::string(64, 'b');
    clerkGhost.salt = std::string(32, 'a');
    clerkGhost.role = kRoleClerk;
    clerkGhost.display_name = "占用账号";
    clerkGhost.employee_id.clear();
    clerkGhost.active = true;
    err.clear();
    check(users.insert(clerkGhost, err) && err.empty(), "预置 username=E105 的 clerk 账号");
    checkFail(employees.createWithAccount(kRoleAdmin,
                                          makeEmployee("E105", "账号冲突", "TEST-ID-0105", 1), "pass1234"),
              "占用", "工号与已有账号冲突时 createWithAccount 被拒绝");
    err.clear();
    check(!employees.findById("E105", err).has_value(), "账号冲突时员工写入已回滚（E105 不存在）");
    err.clear();
    const std::optional<UserAccount> u105 = users.findByUsername("E105", err);
    check(err.empty() && u105.has_value() && u105->role == kRoleClerk &&
              u105->password_hash == clerkGhost.password_hash && u105->salt == clerkGhost.salt,
          "冲突时已有 clerk 账号未被修改");

    // ---- resetPassword：已有员工但无账号 -> 首次创建 ----
    checkOk(employees.create(kRoleAdmin, makeEmployee("E106", "忘记密码", "TEST-ID-0106", 1)),
            "普通 create E106（尚无登录账号）");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users WHERE username = 'E106'"), 0,
             "E106 尚无登录账号");
    ServiceResult reset1 = employees.resetPassword(kRoleAdmin, "E106", "newpass1");
    checkOk(reset1, "admin 为 E106 创建登录密码成功");
    checkStr(reset1.message, "员工登录密码已创建", "首次重置提示已创建");
    const LoginResult login106a = auth.login("E106", "newpass1");
    check(login106a.ok && login106a.role == kRoleEmployee, "E106 / newpass1 登录成功且角色为 employee");
    checkStr(login106a.employeeId, "E106", "E106 登录返回 employeeId=E106");
    checkStr(login106a.displayName, "忘记密码", "E106 登录返回 displayName=忘记密码");
    err.clear();
    const std::optional<UserAccount> u106a = users.findByUsername("E106", err);
    check(err.empty() && u106a.has_value() && isLowerHex(u106a->salt, 32) &&
              isLowerHex(u106a->password_hash, 64),
          "E106 账号盐与摘要格式正确");
    check(u106a.has_value() && u106a->active, "E106 账号默认启用");
    const std::string salt106a = u106a.has_value() ? u106a->salt : std::string();
    const std::string hash106a = u106a.has_value() ? u106a->password_hash : std::string();

    // ---- 再次 resetPassword：旧密码失效、新密码生效、换新盐 ----
    ServiceResult reset2 = employees.resetPassword(kRoleAdmin, "E106", "newpass2");
    checkOk(reset2, "admin 重置 E106 密码成功");
    checkStr(reset2.message, "员工登录密码已重置", "再次重置提示已重置");
    check(!auth.login("E106", "newpass1").ok, "重置后旧密码 newpass1 登录失败");
    const LoginResult login106b = auth.login("E106", "newpass2");
    check(login106b.ok && login106b.employeeId == "E106", "重置后新密码 newpass2 登录成功");
    err.clear();
    const std::optional<UserAccount> u106b = users.findByUsername("E106", err);
    check(err.empty() && u106b.has_value() && u106b->salt != salt106a &&
              u106b->password_hash != hash106a,
          "重置后换用新随机盐与新摘要");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users WHERE username = 'E106'"), 1,
             "重置密码不新增重复账号");

    // ---- clerk 也能重置 ----
    ServiceResult reset3 = employees.resetPassword(kRoleClerk, "E106", "clerkpw3");
    checkOk(reset3, "clerk 重置 E106 密码成功");
    checkStr(reset3.message, "员工登录密码已重置", "clerk 重置提示已重置");
    check(auth.login("E106", "clerkpw3").ok, "clerk 重置后的新密码可登录");
    check(!auth.login("E106", "newpass2").ok, "clerk 重置后旧密码失效");

    // ---- resetPassword 权限与非法参数 ----
    checkFail(employees.resetPassword(kRoleEmployee, "E106", "hackpass1"), "仅管理员或录入员",
              "employee 角色调用 resetPassword 被拒绝");
    check(auth.login("E106", "clerkpw3").ok, "越权重置失败后原密码仍有效");
    checkFail(employees.resetPassword(kRoleAdmin, "E999", "newpass1"), "员工不存在",
              "不存在员工重置密码被拒绝");
    checkFail(employees.resetPassword(kRoleAdmin, "E106", "123"), "登录密码",
              "重置为过短密码 123 被拒绝");
    checkFail(employees.resetPassword(kRoleAdmin, "E106", "pass 1234"), "登录密码",
              "重置为含空格密码被拒绝");
    check(auth.login("E106", "clerkpw3").ok, "非法密码重置失败后原密码仍有效");

    // ---- 同名账号为其他角色（admin）：拒绝重置，不覆盖其密码 ----
    UserAccount adminGhost;
    adminGhost.username = "E107";
    adminGhost.password_hash = std::string(64, 'c');
    adminGhost.salt = std::string(32, 'd');
    adminGhost.role = kRoleAdmin;
    adminGhost.display_name = "占用管理员账号";
    adminGhost.employee_id.clear();
    adminGhost.active = true;
    err.clear();
    check(users.insert(adminGhost, err) && err.empty(), "预置 username=E107 的 admin 账号");
    checkOk(employees.create(kRoleAdmin, makeEmployee("E107", "同名员工", "TEST-ID-0107", 1)),
            "普通 create 员工 E107（与 admin 账号同名）");
    checkFail(employees.resetPassword(kRoleAdmin, "E107", "newpass1"), "已被其他角色占用",
              "重置密码遇到同名非员工账号被拒绝");
    err.clear();
    const std::optional<UserAccount> u107 = users.findByUsername("E107", err);
    check(err.empty() && u107.has_value() && u107->role == kRoleAdmin &&
              u107->password_hash == adminGhost.password_hash && u107->salt == adminGhost.salt,
          "同名 admin 账号角色与密码未被覆盖");

    // ---- 审计 ----
    std::string auditErr;
    const std::vector<AuditEntry> logs = loadAudit(t.db, auditErr);
    check(auditErr.empty(), "读取审计日志");
    const AuditEntry* addLog = findLog(logs, "employee.add", "工号=E101", kRoleAdmin);
    check(addLog != nullptr, "createWithAccount 写入 employee.add 审计");
    const AuditEntry* accLog =
        findLog(logs, "account.create", "账号=E101 角色=employee", kRoleAdmin);
    check(accLog != nullptr, "createWithAccount 写入 account.create 审计");
    check(findLog(logs, "employee.add", "工号=E102", kRoleClerk) != nullptr,
          "clerk 新增 E102 的 employee.add 审计角色为 clerk");
    check(findLog(logs, "account.create", "账号=E102 角色=employee", kRoleClerk) != nullptr,
          "clerk 新增 E102 的 account.create 审计角色为 clerk");
    check(findLog(logs, "employee.password", "工号=E106 操作=创建", kRoleAdmin) != nullptr,
          "resetPassword 首次创建写入 employee.password 操作=创建");
    check(findLog(logs, "employee.password", "工号=E106 操作=重置", kRoleAdmin) != nullptr,
          "resetPassword 重置写入 employee.password 操作=重置");
    check(findLog(logs, "employee.password", "工号=E106 操作=重置", kRoleClerk) != nullptr,
          "clerk 重置密码的 employee.password 审计角色为 clerk");
    checkInt(countLogs(logs, "employee.password"), 3, "仅 3 次成功创建/重置写入 employee.password");
    checkInt(countLogs(logs, "account.create"), 3, "仅 3 次成功新增写入 account.create（E101/E102/E104）");
    checkInt(countLogs(logs, "employee.add"), 6, "employee.add 共 6 条（失败新增不写）");

    bool secretLeaked = false;
    bool idCardLeaked = false;
    for (const AuditEntry& entry : logs) {
        if (entry.action != "employee.add" && entry.action != "account.create" &&
            entry.action != "employee.password") {
            continue;
        }
        if (containsText(entry.detail, "pass1234") || containsText(entry.detail, "clerk1234") ||
            containsText(entry.detail, "newpass1") || containsText(entry.detail, "newpass2") ||
            containsText(entry.detail, "clerkpw3") || containsText(entry.detail, "hackpass1")) {
            secretLeaked = true;
        }
        if (containsText(entry.detail, "TEST-ID-")) {
            idCardLeaked = true;
        }
    }
    check(!secretLeaked, "员工账号相关审计 detail 不含任何明文密码");
    check(!idCardLeaked, "员工账号相关审计 detail 不含完整身份证号");
    checkInt(scalarInt(t.db, "SELECT COUNT(*) FROM users WHERE password_hash LIKE '%pass1234%' OR "
                             "salt LIKE '%pass1234%' OR password_hash LIKE '%newpass1%' OR "
                             "password_hash LIKE '%newpass2%' OR password_hash LIKE '%clerkpw3%'"),
             0, "users 表不存明文密码");
}

} // namespace

int runAppTests() {
    g_checks = 0;
    g_failed = 0;
    try {
        testValidationHelpers();
        testEmployeeService();
        testAttendanceService();
        testSettingsService();
        testPayrollPreviewAndGenerate();
        testDecemberBonus();
        testComplaintService();
        testReportService();
        testAuthService();
        testEmployeeAccounts();
    } catch (const std::exception& ex) {
        ++g_failed;
        std::cout << "  [FAIL] 未捕获异常: " << ex.what() << "\n";
    }
    std::cout << "----------------------------------------\n";
    std::cout << "app test checks: " << g_checks << ", failures: " << g_failed << "\n";
    return g_failed;
}
