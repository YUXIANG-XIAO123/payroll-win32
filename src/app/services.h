// PayrollWin32 · 应用服务层（用例编排、校验、事务、审计）
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/model.h"
#include "core/salary_rules.h"
#include "data/database.h"
#include "data/repositories.h"

namespace payroll::app {

inline constexpr const char* kRoleAdmin = "admin";
inline constexpr const char* kRoleClerk = "clerk";
inline constexpr const char* kRoleEmployee = "employee";

struct ServiceResult {
    bool ok = false;
    std::string message;

    static ServiceResult success(std::string text = std::string()) {
        ServiceResult r;
        r.ok = true;
        r.message = std::move(text);
        return r;
    }
    static ServiceResult failure(std::string text) {
        ServiceResult r;
        r.ok = false;
        r.message = std::move(text);
        return r;
    }
};

// ---------------- 登录与账号 ----------------
struct LoginResult {
    bool ok = false;
    std::string message;
    std::string username;
    std::string role; // admin / clerk / employee
    std::string displayName;
    std::string employeeId;
};

class AuthService {
public:
    explicit AuthService(data::Database& db) noexcept : m_db(db) {}

    // 补齐默认账号（仅在账号缺失时插入，不覆盖已有账号的密码）：
    //   admin / admin123（管理员）、clerk / clerk123（录入员）、employee / employee123（员工）
    bool ensureDefaultAccounts(std::string& error);
    // 校验账号、密码与启用状态；成功后写审计 auth.login。
    LoginResult login(const std::string& username, const std::string& password);

private:
    data::Database& m_db;
};

// ---------------- 员工档案 ----------------
class EmployeeService {
public:
    explicit EmployeeService(data::Database& db) noexcept : m_db(db) {}

    std::vector<core::Employee> list(const data::EmployeeFilter& filter, std::string& error) const;
    std::optional<core::Employee> findById(const std::string& id, std::string& error) const;

    // 校验：工号/身份证/姓名非空，级别 1..10，工号与身份证唯一；写审计 employee.add。
    ServiceResult create(const std::string& actorRole, const core::Employee& employee);
    // 校验：员工存在、身份证不重复；写审计 employee.update。
    ServiceResult update(const std::string& actorRole, const core::Employee& employee);
    // 有历史记录 -> 置 active=0（离职）；无历史 -> 直接删除；写审计 employee.deactivate。
    ServiceResult deactivate(const std::string& actorRole, const std::string& id);
    ServiceResult setActive(const std::string& actorRole, const std::string& id, bool active);
    // 新增员工并同时创建员工登录账号（用户名=工号，role=employee，employee_id=工号）；
    // 仅 admin/clerk 可调用；员工与账号在同一事务内，任一失败整体回滚。
    ServiceResult createWithAccount(const std::string& actorRole, const core::Employee& employee,
                                    const std::string& password);
    // 为员工创建或重置登录密码（账号不存在则以工号新建员工账号）；仅 admin/clerk 可调用。
    ServiceResult resetPassword(const std::string& actorRole, const std::string& employeeId,
                                const std::string& newPassword);

private:
    data::Database& m_db;
};

// ---------------- 考勤 ----------------
class AttendanceService {
public:
    explicit AttendanceService(data::Database& db) noexcept : m_db(db) {}

    std::vector<core::AttendanceRecord> list(const data::AttendanceFilter& filter,
                                             std::string& error) const;
    // 校验：员工存在、日期 YYYY-MM-DD 合法、状态 0..5、仅迟到早退可填时间（HH:MM）；写审计 attendance.save。
    ServiceResult save(const std::string& actorRole, const core::AttendanceRecord& record);
    ServiceResult remove(const std::string& actorRole, long long id);
    // 使用 core::summarizeMonthlyAttendance 统计指定月份/员工（employeeId 可空）。
    std::optional<core::MonthlyAttendanceStats> monthlyStats(const std::string& period,
                                                             const std::string& employeeId,
                                                             std::string& error) const;

private:
    data::Database& m_db;
};

// ---------------- 薪酬 / 奖励等级表 ----------------
class SettingsService {
public:
    explicit SettingsService(data::Database& db) noexcept : m_db(db) {}

    std::vector<core::SalaryLevel> listSalaryLevels(std::string& error) const;
    std::vector<core::BonusLevel> listBonusLevels(std::string& error) const;
    // 级别 1..10 / 1..3，金额 >= 0 且最多两位小数；写审计 salary.update / bonus.update。
    ServiceResult updateSalaryLevel(const std::string& actorRole, int level, double amount);
    ServiceResult updateBonusLevel(const std::string& actorRole, int level, double amount);

private:
    data::Database& m_db;
};

// ---------------- 月度结算 ----------------
class PayrollService {
public:
    explicit PayrollService(data::Database& db) noexcept : m_db(db) {}

    // 只计算不落库：对全部在职员工计算指定月份薪酬。
    // 返回空 + error 表示失败；warnings 可返回“无在职员工”等提示。
    std::optional<std::vector<core::PayrollItem>> previewMonthly(
        const std::string& period, std::vector<std::string>* warnings, std::string& error) const;

    // 执行结算：校验 period；若该月已有记录且 !overwrite 则失败；
    // 结算前自动备份数据库到同目录 backup/ 下；在事务内删除旧记录并写入新记录；写审计 payroll.generate。
    ServiceResult generateMonthly(const std::string& actorRole, const std::string& period,
                                  bool overwrite);

    std::vector<core::PayrollItem> listByPeriod(const std::string& period, std::string& error) const;
    std::vector<core::PayrollItem> listByEmployee(const std::string& employeeId,
                                                  std::string& error) const;

private:
    data::Database& m_db;
};

// ---------------- 投诉 ----------------
class ComplaintService {
public:
    explicit ComplaintService(data::Database& db) noexcept : m_db(db) {}

    std::vector<core::Complaint> list(int solvedFilter, std::string& error) const;
    // 校验：员工存在、内容非空、日期合法；写审计 complaint.submit。
    ServiceResult submit(const std::string& actorRole, const std::string& employeeId,
                         const std::string& content, const std::string& createdDate);
    // 仅管理员可处理；处理意见非空、日期合法；写审计 complaint.resolve。
    ServiceResult resolve(const std::string& actorRole, long long id,
                          const std::string& handlingMessage, const std::string& handledDate);

private:
    data::Database& m_db;
};

// ---------------- 报表 ----------------
class ReportService {
public:
    explicit ReportService(data::Database& db) noexcept : m_db(db) {}

    // 汇总指定月份 payroll（内部调用 core::summarizeMonthlyReport）。
    std::optional<core::MonthlyReportSummary> monthlySummary(const std::string& period,
                                                             std::string& error) const;
    // 导出该月薪酬明细 CSV（UTF-8 with BOM，金额两位小数）。
    bool exportPayrollCsv(const std::string& period, const std::string& filePath,
                          std::string& error) const;

private:
    data::Database& m_db;
};

// 供测试/UI 复用的校验辅助（实现在 services.cpp）
bool isValidDate(const std::string& text); // YYYY-MM-DD 且为真实日历日期
bool isValidMonth(const std::string& text); // YYYY-MM，月份 01..12
bool isValidAccountPassword(const std::string& password); // 6..64 字符，不含空白字符

}  // namespace payroll::app
