// PayrollWin32 · 数据仓储（SQLite 实现）
// 约定：返回 bool 的方法失败时返回 false 并把中文错误写入 error；
//       返回容器/optional 的方法失败时返回空并写入 error（error 为空表示成功）。
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/model.h"
#include "data/database.h"

namespace payroll::data {

struct EmployeeFilter {
    std::string keyword;    // 工号/姓名 模糊匹配，空串表示不过滤
    bool onlyActive = false; // true 只看在职
    int positionLevel = 0;  // 0 表示全部级别
};

class EmployeeRepository {
public:
    explicit EmployeeRepository(Database& db) noexcept : m_db(db) {}

    std::vector<core::Employee> list(const EmployeeFilter& filter, std::string& error) const;
    std::optional<core::Employee> findById(const std::string& id, std::string& error) const;
    // 身份证号是否已被其他员工使用（excludeId 为当前编辑的员工工号，新增时传空串）。
    bool existsIdCard(const std::string& idCard, const std::string& excludeId, std::string& error) const;
    // 是否存在考勤/投诉/薪酬历史记录。
    bool hasBusinessRecords(const std::string& id, std::string& error) const;
    bool insert(const core::Employee& employee, std::string& error);
    bool update(const core::Employee& employee, std::string& error);
    bool setActive(const std::string& id, bool active, std::string& error);
    bool remove(const std::string& id, std::string& error);

private:
    Database& m_db;
};

struct AttendanceFilter {
    std::string period;     // YYYY-MM，空串表示不过滤
    std::string employeeId; // 空串表示全部员工
};

class AttendanceRepository {
public:
    explicit AttendanceRepository(Database& db) noexcept : m_db(db) {}

    std::vector<core::AttendanceRecord> list(const AttendanceFilter& filter, std::string& error) const;
    std::optional<core::AttendanceRecord> findByEmployeeDate(const std::string& employeeId,
                                                             const std::string& workDate,
                                                             std::string& error) const;
    // 同一员工同一天唯一：存在则更新考勤状态/时间/备注，否则新增。
    bool upsert(const core::AttendanceRecord& record, std::string& error);
    bool remove(long long id, std::string& error);

private:
    Database& m_db;
};

class SettingsRepository {
public:
    explicit SettingsRepository(Database& db) noexcept : m_db(db) {}

    std::vector<core::SalaryLevel> listSalaryLevels(std::string& error) const;
    std::vector<core::BonusLevel> listBonusLevels(std::string& error) const;
    bool updateSalaryLevel(int level, double amount, std::string& error);
    bool updateBonusLevel(int level, double amount, std::string& error);

private:
    Database& m_db;
};

class ComplaintRepository {
public:
    explicit ComplaintRepository(Database& db) noexcept : m_db(db) {}

    // solvedFilter: -1 全部，0 未解决，1 已解决。
    std::vector<core::Complaint> list(int solvedFilter, std::string& error) const;
    bool insert(const core::Complaint& complaint, long long* newId, std::string& error);
    bool resolve(long long id, const std::string& handlingMessage,
                 const std::string& handledDate, std::string& error);

private:
    Database& m_db;
};

class PayrollRepository {
public:
    explicit PayrollRepository(Database& db) noexcept : m_db(db) {}

    bool existsPeriod(const std::string& period, std::string& error) const;
    std::vector<core::PayrollItem> listByPeriod(const std::string& period, std::string& error) const;
    std::vector<core::PayrollItem> listByEmployee(const std::string& employeeId,
                                                  std::string& error) const;
    bool deletePeriod(const std::string& period, std::string& error);
    bool insert(const core::PayrollItem& item, std::string& error);

private:
    Database& m_db;
};

struct AuditEntry {
    long long id = 0;
    std::string at;
    std::string actorRole;
    std::string action;
    std::string detail;
};

class UserRepository {
public:
    explicit UserRepository(Database& db) noexcept : m_db(db) {}

    std::optional<core::UserAccount> findByUsername(const std::string& username, std::string& error) const;
    bool insert(const core::UserAccount& user, std::string& error);
    bool updatePassword(const std::string& username, const std::string& passwordHash,
                        const std::string& salt, std::string& error);
    bool setActive(const std::string& username, bool active, std::string& error);

private:
    Database& m_db;
};

class AuditRepository {
public:
    explicit AuditRepository(Database& db) noexcept : m_db(db) {}

    bool add(const std::string& actorRole, const std::string& action,
             const std::string& detail, std::string& error);
    std::vector<AuditEntry> listRecent(int limit, std::string& error) const;

private:
    Database& m_db;
};

}  // namespace payroll::data
