// PayrollWin32 · 应用服务层实现（校验、编排、事务、审计）
// 约定：给用户看的消息用中文；失败不抛异常跨层；每个写操作成功后写审计日志；
//       月度结算在事务内完成「备份 → 删除旧行 → 写入新行 → 写审计 → 提交」。
// 密码哈希使用 Windows CNG（bcrypt.dll）的加盐 SHA-256，不存明文、不引入第三方库。

// Windows 头文件必须在标准库之前包含，并关闭 min/max 宏与多余依赖
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

#include "app/services.h"

#include <cmath>
#include <cstddef>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "core/money.h"
#include "core/salary_rules.h"

namespace payroll::app {
namespace {

constexpr std::size_t kMaxEmployeeIdLength = 20;
constexpr std::size_t kMaxIdCardLength = 30;
constexpr std::size_t kMaxEmployeeNameLength = 50;
constexpr int kMinSalaryLevel = 1;
constexpr int kMaxSalaryLevel = 10;
constexpr int kMinBonusLevel = 1;
constexpr int kMaxBonusLevel = 3;

// ---------------- 通用字符串 / 审计辅助 ----------------

bool isDigitChar(char ch) {
    return ch >= '0' && ch <= '9';
}

int digitsToInt(const std::string& text, std::size_t start, std::size_t count) {
    int value = 0;
    for (std::size_t i = 0; i < count; ++i) {
        value = value * 10 + (text[start + i] - '0');
    }
    return value;
}

std::string trimmed(const std::string& text) {
    const char* const whitespace = " \t\r\n";
    const std::size_t begin = text.find_first_not_of(whitespace);
    if (begin == std::string::npos) {
        return std::string();
    }
    const std::size_t end = text.find_last_not_of(whitespace);
    return text.substr(begin, end - begin + 1);
}

bool isBlank(const std::string& text) {
    return trimmed(text).empty();
}

bool isLeapYear(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

int daysInMonth(int year, int month) {
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && isLeapYear(year)) {
        return 29;
    }
    return kDays[month - 1];
}

// HH:MM，时 00..23、分 00..59（静态辅助，仅服务层内部使用）
bool isValidTimeText(const std::string& text) {
    if (text.size() != 5 || text[2] != ':') {
        return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (i != 2 && !isDigitChar(text[i])) {
            return false;
        }
    }
    const int hour = digitsToInt(text, 0, 2);
    const int minute = digitsToInt(text, 3, 2);
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

// 写审计日志；失败时 error 为仓储返回的原因
bool writeAudit(data::Database& db, const std::string& actorRole, const char* action,
                const std::string& detail, std::string& error) {
    error.clear();
    data::AuditRepository repo(db);
    return repo.add(actorRole, action, detail, error);
}

// 业务数据已写入但审计失败：明确告知，不静默吞错
ServiceResult auditFailed(const std::string& savedMessage, const std::string& error) {
    return ServiceResult::failure(savedMessage + "，但审计日志写入失败：" + error);
}

// ---------------- 字段校验辅助 ----------------

std::string validateEmployeeFields(const core::Employee& employee) {
    if (isBlank(employee.id)) {
        return "工号不能为空";
    }
    if (employee.id.size() > kMaxEmployeeIdLength) {
        return "工号长度不能超过 20 个字符";
    }
    if (isBlank(employee.id_card)) {
        return "身份证号不能为空";
    }
    if (employee.id_card.size() > kMaxIdCardLength) {
        return "身份证号长度不能超过 30 个字符";
    }
    if (isBlank(employee.name)) {
        return "姓名不能为空";
    }
    if (employee.name.size() > kMaxEmployeeNameLength) {
        return "姓名长度不能超过 50 个字符";
    }
    if (employee.position_level < kMinSalaryLevel || employee.position_level > kMaxSalaryLevel) {
        return "职位级别必须在 1–10 之间";
    }
    return std::string();
}

// 审计摘要：只写工号/姓名/级别，不写身份证号
std::string employeeSummary(const core::Employee& employee) {
    return "工号=" + employee.id + " 姓名=" + employee.name +
           " 级别=" + std::to_string(employee.position_level);
}

// 金额校验：必须是有效数字、>= 0 且最多两位小数
std::string moneyAmountError(double amount) {
    if (!std::isfinite(amount)) {
        return "金额必须是有效数字";
    }
    if (amount < 0.0) {
        return "金额不能为负数";
    }
    const double cents = amount * 100.0;
    if (std::fabs(cents - std::round(cents)) >= 1e-6) {
        return "金额最多保留两位小数";
    }
    return std::string();
}

int parseYear(const std::string& period) {
    return digitsToInt(period, 0, 4);
}

// 备份文件名：payroll-YYYYMMDD-HHMMSS.db（本地时间）；同秒冲突追加 -2、-3…
std::string makeBackupFileName(const std::filesystem::path& backupDir) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_MSC_VER)
    localtime_s(&local, &now);
#else
    const std::tm* converted = std::localtime(&now);
    if (converted != nullptr) {
        local = *converted;
    }
#endif
    std::ostringstream base;
    base << "payroll-" << std::setfill('0') << std::setw(4) << (local.tm_year + 1900)
         << std::setw(2) << (local.tm_mon + 1) << std::setw(2) << local.tm_mday << '-'
         << std::setw(2) << local.tm_hour << std::setw(2) << local.tm_min
         << std::setw(2) << local.tm_sec;

    std::error_code ec;
    std::string name = base.str() + ".db";
    int suffix = 1;
    while (!ec && std::filesystem::exists(backupDir / name, ec)) {
        ++suffix;
        name = base.str() + "-" + std::to_string(suffix) + ".db";
    }
    return name;
}

// CSV 字段转义：含逗号、引号、换行时用双引号包裹，内部引号翻倍
std::string csvField(const std::string& value) {
    if (value.find_first_of(",\"\r\n") == std::string::npos) {
        return value;
    }
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('"');
    for (char ch : value) {
        if (ch == '"') {
            quoted.push_back('"');
        }
        quoted.push_back(ch);
    }
    quoted.push_back('"');
    return quoted;
}

// ---------------- 密码哈希（Windows CNG · 加盐 SHA-256） ----------------
// 存储格式约定：
//   salt          = 16 字节随机数（BCryptGenRandom 系统首选随机源）的十六进制小写（32 字符）；
//   password_hash = SHA-256(saltHex + ":" + password 的 UTF-8 字节) 的十六进制小写（64 字符）；
// 数据库只保存盐与摘要，明文密码不落盘。

constexpr std::size_t kSaltBytes = 16;

std::string toHexLower(const unsigned char* data, std::size_t size) {
    static const char kHexDigits[] = "0123456789abcdef";
    std::string out;
    out.resize(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        out[i * 2] = kHexDigits[(data[i] >> 4) & 0x0F];
        out[i * 2 + 1] = kHexDigits[data[i] & 0x0F];
    }
    return out;
}

// 生成随机盐：16 字节 → 32 位十六进制小写；失败返回空串并写中文 error
std::string makeSaltHex(std::string& error) {
    error.clear();
    unsigned char bytes[kSaltBytes] = {};
    const NTSTATUS status =
        BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(sizeof(bytes)), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status < 0) {
        error = u8"生成账号随机盐失败";
        return std::string();
    }
    return toHexLower(bytes, sizeof(bytes));
}

// 计算 SHA-256 并返回十六进制小写（64 字符）；失败返回空串并写中文 error
std::string sha256Hex(const std::string& data, std::string& error) {
    error.clear();
    BCRYPT_ALG_HANDLE alg = nullptr;
    NTSTATUS status = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (status < 0 || alg == nullptr) {
        error = u8"SHA-256 算法不可用";
        return std::string();
    }
    DWORD digestSize = 0;
    ULONG written = 0;
    status = BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&digestSize),
                               static_cast<ULONG>(sizeof(digestSize)), &written, 0);
    if (status < 0 || digestSize == 0 || digestSize > 64) {
        BCryptCloseAlgorithmProvider(alg, 0);
        error = u8"读取 SHA-256 摘要长度失败";
        return std::string();
    }
    BCRYPT_HASH_HANDLE hash = nullptr;
    status = BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
    if (status < 0 || hash == nullptr) {
        BCryptCloseAlgorithmProvider(alg, 0);
        error = u8"创建 SHA-256 哈希对象失败";
        return std::string();
    }
    std::vector<unsigned char> digest(digestSize, 0);
    status = BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                            static_cast<ULONG>(data.size()), 0);
    if (status >= 0) {
        status = BCryptFinishHash(hash, digest.data(), digestSize, 0);
    }
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (status < 0) {
        error = u8"计算 SHA-256 摘要失败";
        return std::string();
    }
    return toHexLower(digest.data(), digest.size());
}

// 密码摘要：SHA-256(saltHex + ":" + password) 的十六进制小写
std::string passwordDigestHex(const std::string& saltHex, const std::string& password,
                              std::string& error) {
    return sha256Hex(saltHex + ":" + password, error);
}

// 为新账号生成随机盐与密码摘要；失败返回 false 并写中文 error
bool makeSaltAndDigest(const std::string& password, std::string& saltHex, std::string& digestHex,
                       std::string& error) {
    saltHex = makeSaltHex(error);
    if (saltHex.empty()) {
        return false;
    }
    digestHex = passwordDigestHex(saltHex, password, error);
    if (digestHex.empty()) {
        return false;
    }
    return true;
}

// 登录密码校验失败时的统一中文提示
const char* const kPasswordRuleMessage = u8"登录密码长度需为 6-64 位且不能包含空白字符";

// 不提前退出的逐字节比较，降低按比较耗时逐位猜测摘要的可能
bool constantTimeEquals(const std::string& a, const std::string& b) {
    const std::size_t maxLength = a.size() > b.size() ? a.size() : b.size();
    unsigned char diff = (a.size() == b.size()) ? 0 : 1;
    for (std::size_t i = 0; i < maxLength; ++i) {
        const unsigned char ca = i < a.size() ? static_cast<unsigned char>(a[i]) : 0;
        const unsigned char cb = i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
        diff = static_cast<unsigned char>(diff | static_cast<unsigned char>(ca ^ cb));
    }
    return diff == 0;
}

// 默认账号（明文仅用于首次创建时的演示/文档，库中只存盐与摘要）
struct DefaultAccount {
    const char* username;
    const char* password;
    const char* role;
    const char* displayName;
};

const DefaultAccount kDefaultAccounts[] = {
    {"admin", "admin123", kRoleAdmin, u8"系统管理员"},
    {"clerk", "clerk123", kRoleClerk, u8"录入员"},
    {"employee", "employee123", kRoleEmployee, u8"普通员工"},
};

} // namespace

// ---------------- 日期 / 月份校验（供测试/UI 复用） ----------------

bool isValidMonth(const std::string& text) {
    // YYYY-MM：长度 7，第 5 位为 '-'，其余为数字，月份 01..12
    if (text.size() != 7 || text[4] != '-') {
        return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (i != 4 && !isDigitChar(text[i])) {
            return false;
        }
    }
    const int month = digitsToInt(text, 5, 2);
    return month >= 1 && month <= 12;
}

bool isValidDate(const std::string& text) {
    // YYYY-MM-DD：长度 10，真实日历日期，年份 1900..9999
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
        return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (i != 4 && i != 7 && !isDigitChar(text[i])) {
            return false;
        }
    }
    const int year = digitsToInt(text, 0, 4);
    const int month = digitsToInt(text, 5, 2);
    const int day = digitsToInt(text, 8, 2);
    if (year < 1900 || year > 9999) {
        return false;
    }
    if (month < 1 || month > 12) {
        return false;
    }
    return day >= 1 && day <= daysInMonth(year, month);
}

bool isValidAccountPassword(const std::string& password) {
    // 长度按字节计 6..64；空串或超长直接拒绝
    if (password.size() < 6 || password.size() > 64) {
        return false;
    }
    // 不能包含任何 ASCII 空白字符；其余字符（字母数字符号、UTF-8 中文等）允许
    for (char ch : password) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' || ch == '\f') {
            return false;
        }
    }
    return true;
}

// ===========================================================================
// AuthService · 登录与账号（加盐 SHA-256 口令校验）
// ===========================================================================

bool AuthService::ensureDefaultAccounts(std::string& error) {
    data::UserRepository repo(m_db);

    for (const DefaultAccount& def : kDefaultAccounts) {
        // 先查是否已存在：已存在则跳过，绝不覆盖已有账号的密码、角色或启用状态
        std::string lookupError;
        const std::optional<core::UserAccount> existing = repo.findByUsername(def.username, lookupError);
        if (!lookupError.empty()) {
            error = u8"检查默认账号 " + std::string(def.username) + u8" 失败：" + lookupError;
            return false;
        }
        if (existing.has_value()) {
            continue;
        }

        std::string saltError;
        const std::string saltHex = makeSaltHex(saltError);
        if (saltHex.empty()) {
            error = u8"创建默认账号 " + std::string(def.username) + u8" 失败：" + saltError;
            return false;
        }
        std::string hashError;
        const std::string digest = passwordDigestHex(saltHex, def.password, hashError);
        if (digest.empty()) {
            error = u8"创建默认账号 " + std::string(def.username) + u8" 失败：" + hashError;
            return false;
        }

        core::UserAccount account;
        account.username = def.username;
        account.password_hash = digest;
        account.salt = saltHex;
        account.role = def.role;
        account.display_name = def.displayName;
        account.employee_id.clear();  // 默认账号未绑定工号（存 NULL）
        account.active = true;

        std::string insertError;
        if (!repo.insert(account, insertError)) {
            error = u8"创建默认账号 " + std::string(def.username) + u8" 失败：" + insertError;
            return false;
        }
    }

    error.clear();
    return true;
}

LoginResult AuthService::login(const std::string& username, const std::string& password) {
    LoginResult result;

    if (isBlank(username)) {
        result.message = u8"请输入账号和密码";
        return result;
    }
    if (password.empty()) {
        result.message = u8"请输入密码";
        return result;
    }

    data::UserRepository repo(m_db);
    std::string error;
    const std::optional<core::UserAccount> user = repo.findByUsername(username, error);
    if (!error.empty()) {
        result.message = u8"登录失败：" + error;
        return result;
    }
    if (!user.has_value()) {
        // 账号不存在与密码错误使用同一提示，避免泄露账号是否存在
        result.message = u8"账号或密码错误";
        return result;
    }

    std::string hashError;
    const std::string computed = passwordDigestHex(user->salt, password, hashError);
    if (computed.empty()) {
        result.message = u8"登录失败：" + hashError;
        return result;
    }
    if (!constantTimeEquals(computed, user->password_hash)) {
        result.message = u8"账号或密码错误";
        return result;
    }
    if (!user->active) {
        result.message = u8"账号已停用，请联系管理员";
        return result;
    }

    // 登录成功：写审计 auth.login（失败不阻止登录，避免审计故障把用户挡在门外）
    std::string auditError;
    (void)writeAudit(m_db, user->role, "auth.login", user->username, auditError);

    result.ok = true;
    result.message = u8"登录成功";
    result.username = user->username;
    result.role = user->role;
    result.displayName = user->display_name;
    result.employeeId = user->employee_id;
    return result;
}

// ===========================================================================
// EmployeeService · 员工档案
// ===========================================================================

std::vector<core::Employee> EmployeeService::list(const data::EmployeeFilter& filter,
                                                  std::string& error) const {
    error.clear();
    data::EmployeeRepository repo(m_db);
    return repo.list(filter, error);
}

std::optional<core::Employee> EmployeeService::findById(const std::string& id,
                                                        std::string& error) const {
    error.clear();
    data::EmployeeRepository repo(m_db);
    return repo.findById(id, error);
}

ServiceResult EmployeeService::create(const std::string& actorRole, const core::Employee& employee) {
    const std::string invalid = validateEmployeeFields(employee);
    if (!invalid.empty()) {
        return ServiceResult::failure(invalid);
    }

    std::string error;
    data::EmployeeRepository repo(m_db);

    error.clear();
    const std::optional<core::Employee> existing = repo.findById(employee.id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (existing.has_value()) {
        return ServiceResult::failure("工号已存在");
    }

    error.clear();
    const bool idCardUsed = repo.existsIdCard(employee.id_card, std::string(), error);
    if (!error.empty()) {
        return ServiceResult::failure("查询身份证号失败：" + error);
    }
    if (idCardUsed) {
        return ServiceResult::failure("身份证号已存在");
    }

    error.clear();
    if (!repo.insert(employee, error)) {
        return ServiceResult::failure("保存失败：" + error);
    }

    if (!writeAudit(m_db, actorRole, "employee.add", employeeSummary(employee), error)) {
        return auditFailed("员工已添加", error);
    }
    return ServiceResult::success("员工已添加");
}

ServiceResult EmployeeService::update(const std::string& actorRole, const core::Employee& employee) {
    const std::string invalid = validateEmployeeFields(employee);
    if (!invalid.empty()) {
        return ServiceResult::failure(invalid);
    }

    std::string error;
    data::EmployeeRepository repo(m_db);

    error.clear();
    const std::optional<core::Employee> existing = repo.findById(employee.id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (!existing.has_value()) {
        return ServiceResult::failure("员工不存在");
    }

    // 身份证号唯一：排除当前员工本人
    error.clear();
    const bool idCardUsed = repo.existsIdCard(employee.id_card, employee.id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询身份证号失败：" + error);
    }
    if (idCardUsed) {
        return ServiceResult::failure("身份证号已存在");
    }

    error.clear();
    if (!repo.update(employee, error)) {
        return ServiceResult::failure("保存失败：" + error);
    }

    if (!writeAudit(m_db, actorRole, "employee.update", employeeSummary(employee), error)) {
        return auditFailed("员工信息已更新", error);
    }
    return ServiceResult::success("员工信息已更新");
}

ServiceResult EmployeeService::deactivate(const std::string& actorRole, const std::string& id) {
    std::string error;
    data::EmployeeRepository repo(m_db);

    error.clear();
    const std::optional<core::Employee> existing = repo.findById(id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (!existing.has_value()) {
        return ServiceResult::failure("员工不存在");
    }

    error.clear();
    const bool hasRecords = repo.hasBusinessRecords(id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工业务记录失败：" + error);
    }

    if (hasRecords) {
        // 有考勤/薪酬/投诉历史：软删除（置离职），保留历史数据
        error.clear();
        if (!repo.setActive(id, false, error)) {
            return ServiceResult::failure("停用失败：" + error);
        }
        const std::string detail = "工号=" + id + " 方式=停用(保留历史记录)";
        if (!writeAudit(m_db, actorRole, "employee.deactivate", detail, error)) {
            return auditFailed("员工已停用（保留历史记录）", error);
        }
        return ServiceResult::success("员工已停用（保留历史记录）");
    }

    // 无历史记录：物理删除
    error.clear();
    if (!repo.remove(id, error)) {
        return ServiceResult::failure("删除失败：" + error);
    }
    const std::string detail = "工号=" + id + " 方式=删除";
    if (!writeAudit(m_db, actorRole, "employee.deactivate", detail, error)) {
        return auditFailed("员工已删除", error);
    }
    return ServiceResult::success("员工已删除");
}

ServiceResult EmployeeService::setActive(const std::string& actorRole, const std::string& id,
                                         bool active) {
    std::string error;
    data::EmployeeRepository repo(m_db);

    error.clear();
    const std::optional<core::Employee> existing = repo.findById(id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (!existing.has_value()) {
        return ServiceResult::failure("员工不存在");
    }

    error.clear();
    if (!repo.setActive(id, active, error)) {
        return ServiceResult::failure("更新在职状态失败：" + error);
    }

    const std::string detail = "工号=" + id + " 在职=" + (active ? "是" : "否");
    if (!writeAudit(m_db, actorRole, "employee.set_active", detail, error)) {
        return auditFailed(active ? "员工已设为在职" : "员工已设为离职", error);
    }
    return ServiceResult::success(active ? "员工已设为在职" : "员工已设为离职");
}

ServiceResult EmployeeService::createWithAccount(const std::string& actorRole,
                                                 const core::Employee& employee,
                                                 const std::string& password) {
    // 仅管理员或录入员可以新增员工并同步创建登录账号
    if (actorRole != kRoleAdmin && actorRole != kRoleClerk) {
        return ServiceResult::failure("仅管理员或录入员可以新增员工");
    }

    // 员工字段校验与现有 create 保持一致
    const std::string invalid = validateEmployeeFields(employee);
    if (!invalid.empty()) {
        return ServiceResult::failure(invalid);
    }
    if (!isValidAccountPassword(password)) {
        return ServiceResult::failure(kPasswordRuleMessage);
    }

    std::string error;
    data::EmployeeRepository employeeRepo(m_db);
    data::UserRepository userRepo(m_db);

    // 事务前先做只读校验，尽量不占用写事务
    error.clear();
    const std::optional<core::Employee> existing = employeeRepo.findById(employee.id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (existing.has_value()) {
        return ServiceResult::failure("工号已存在");
    }

    error.clear();
    const bool idCardUsed = employeeRepo.existsIdCard(employee.id_card, std::string(), error);
    if (!error.empty()) {
        return ServiceResult::failure("查询身份证号失败：" + error);
    }
    if (idCardUsed) {
        return ServiceResult::failure("身份证号已存在");
    }

    // 盐与摘要先生成好（失败无需开启事务）；数据库只存盐与摘要，不存明文
    std::string saltHex;
    std::string digestHex;
    if (!makeSaltAndDigest(password, saltHex, digestHex, error)) {
        return ServiceResult::failure("创建登录账号失败：" + error);
    }

    // 员工账号：用户名=工号，role=employee，employee_id=工号，显示名=员工姓名
    core::UserAccount account;
    account.username = employee.id;
    account.password_hash = digestHex;
    account.salt = saltHex;
    account.role = kRoleEmployee;
    account.display_name = employee.name;
    account.employee_id = employee.id;
    account.active = true;

    error.clear();
    if (!m_db.begin(error)) {
        return ServiceResult::failure("开启事务失败：" + error);
    }

    // 事务内二次确认工号与身份证未被占用
    error.clear();
    const std::optional<core::Employee> existingInTx = employeeRepo.findById(employee.id, error);
    if (!error.empty()) {
        m_db.rollback();
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (existingInTx.has_value()) {
        m_db.rollback();
        return ServiceResult::failure("工号已存在");
    }
    error.clear();
    const bool idCardUsedInTx = employeeRepo.existsIdCard(employee.id_card, std::string(), error);
    if (!error.empty()) {
        m_db.rollback();
        return ServiceResult::failure("查询身份证号失败：" + error);
    }
    if (idCardUsedInTx) {
        m_db.rollback();
        return ServiceResult::failure("身份证号已存在");
    }

    // 用户名=工号：若已被任何账号（同角色或其他角色）占用，明确拒绝
    error.clear();
    const std::optional<core::UserAccount> occupied = userRepo.findByUsername(employee.id, error);
    if (!error.empty()) {
        m_db.rollback();
        return ServiceResult::failure("查询账号失败：" + error);
    }
    if (occupied.has_value()) {
        m_db.rollback();
        return ServiceResult::failure("工号已被其他账号占用（账号已存在）");
    }

    error.clear();
    if (!employeeRepo.insert(employee, error)) {
        m_db.rollback();
        return ServiceResult::failure("保存失败：" + error);
    }

    error.clear();
    if (!userRepo.insert(account, error)) {
        // 账号写入失败：回滚员工写入，保证员工与账号同生共死
        m_db.rollback();
        return ServiceResult::failure("创建登录账号失败（工号已被其他账号占用或账号已存在）：" + error);
    }

    // 审计：employee.add（不含身份证全量）+ account.create（不含密码/摘要）
    std::string addAuditError;
    const bool addAuditOk =
        writeAudit(m_db, actorRole, "employee.add", employeeSummary(employee), addAuditError);
    std::string accountAuditError;
    const bool accountAuditOk = writeAudit(m_db, actorRole, "account.create",
                                           "账号=" + account.username + " 角色=employee",
                                           accountAuditError);
    const bool auditOk = addAuditOk && accountAuditOk;
    const std::string auditError = !addAuditOk ? addAuditError : accountAuditError;

    error.clear();
    if (!m_db.commit(error)) {
        m_db.rollback();
        return ServiceResult::failure("提交事务失败：" + error);
    }

    const std::string savedMessage = "员工与登录账号已创建（账号：" + account.username + "）";
    if (!auditOk) {
        // 与现有 create 风格一致：业务已提交，不因审计失败回滚，但明确告知
        return auditFailed(savedMessage, auditError);
    }
    return ServiceResult::success(savedMessage);
}

ServiceResult EmployeeService::resetPassword(const std::string& actorRole,
                                             const std::string& employeeId,
                                             const std::string& newPassword) {
    if (actorRole != kRoleAdmin && actorRole != kRoleClerk) {
        return ServiceResult::failure("仅管理员或录入员可以重置员工登录密码");
    }

    std::string error;
    data::EmployeeRepository employeeRepo(m_db);
    error.clear();
    const std::optional<core::Employee> employee = employeeRepo.findById(employeeId, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (!employee.has_value()) {
        return ServiceResult::failure("员工不存在");
    }

    if (!isValidAccountPassword(newPassword)) {
        return ServiceResult::failure(kPasswordRuleMessage);
    }

    data::UserRepository userRepo(m_db);
    error.clear();
    const std::optional<core::UserAccount> existing = userRepo.findByUsername(employeeId, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询账号失败：" + error);
    }

    // 目标用户名（=工号）已存在但不是员工账号时，绝不覆盖其他角色的密码
    if (existing.has_value() && existing->role != kRoleEmployee) {
        return ServiceResult::failure("账号 " + employeeId + " 已被其他角色占用");
    }

    std::string saltHex;
    std::string digestHex;
    if (!makeSaltAndDigest(newPassword, saltHex, digestHex, error)) {
        return ServiceResult::failure("生成登录密码摘要失败：" + error);
    }

    bool created = false;
    if (existing.has_value()) {
        // 已有员工账号：只重置密码与盐（每次换新随机盐）
        error.clear();
        if (!userRepo.updatePassword(employeeId, digestHex, saltHex, error)) {
            return ServiceResult::failure("重置登录密码失败：" + error);
        }
    } else {
        // 尚无账号：以工号为用户名新建员工账号
        core::UserAccount account;
        account.username = employeeId;
        account.password_hash = digestHex;
        account.salt = saltHex;
        account.role = kRoleEmployee;
        account.display_name = employee->name;
        account.employee_id = employeeId;
        account.active = true;

        error.clear();
        if (!userRepo.insert(account, error)) {
            return ServiceResult::failure("创建登录账号失败：" + error);
        }
        created = true;
    }

    // 审计只记录工号与操作类型，不写密码或摘要
    const std::string detail = "工号=" + employeeId + " 操作=" + (created ? "创建" : "重置");
    error.clear();
    if (!writeAudit(m_db, actorRole, "employee.password", detail, error)) {
        return auditFailed(created ? "员工登录密码已创建" : "员工登录密码已重置", error);
    }
    return ServiceResult::success(created ? "员工登录密码已创建" : "员工登录密码已重置");
}

// ===========================================================================
// AttendanceService · 考勤
// ===========================================================================

std::vector<core::AttendanceRecord> AttendanceService::list(const data::AttendanceFilter& filter,
                                                            std::string& error) const {
    error.clear();
    data::AttendanceRepository repo(m_db);
    return repo.list(filter, error);
}

ServiceResult AttendanceService::save(const std::string& actorRole,
                                      const core::AttendanceRecord& record) {
    std::string error;
    data::EmployeeRepository employees(m_db);
    error.clear();
    const std::optional<core::Employee> employee = employees.findById(record.employee_id, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (!employee.has_value()) {
        return ServiceResult::failure("员工不存在");
    }

    if (!isValidDate(record.work_date)) {
        return ServiceResult::failure("考勤日期不合法，应为 YYYY-MM-DD 的实际日期");
    }

    const int statusValue = static_cast<int>(record.status);
    if (statusValue < 0 || statusValue > 5) {
        return ServiceResult::failure("考勤状态不合法，应为 0–5");
    }

    const bool hasLateStart = !record.late_start.empty();
    const bool hasEarlyEnd = !record.early_end.empty();
    if (record.status != core::AttendanceStatus::LateOrEarly && (hasLateStart || hasEarlyEnd)) {
        return ServiceResult::failure("仅迟到早退状态可以填写迟到/早退时间");
    }
    if (hasLateStart && !isValidTimeText(record.late_start)) {
        return ServiceResult::failure("迟到开始时间不合法，应为 HH:MM（00:00–23:59）");
    }
    if (hasEarlyEnd && !isValidTimeText(record.early_end)) {
        return ServiceResult::failure("早退结束时间不合法，应为 HH:MM（00:00–23:59）");
    }

    data::AttendanceRepository repo(m_db);
    error.clear();
    if (!repo.upsert(record, error)) {
        return ServiceResult::failure("保存失败：" + error);
    }

    const std::string detail = "工号=" + record.employee_id + " 日期=" + record.work_date +
                               " 状态=" + core::attendanceStatusText(record.status);
    if (!writeAudit(m_db, actorRole, "attendance.save", detail, error)) {
        return auditFailed("考勤已保存", error);
    }
    return ServiceResult::success("考勤已保存");
}

ServiceResult AttendanceService::remove(const std::string& actorRole, long long id) {
    std::string error;
    data::AttendanceRepository repo(m_db);
    error.clear();
    if (!repo.remove(id, error)) {
        return ServiceResult::failure("考勤记录不存在或删除失败");
    }

    const std::string detail = "记录编号=" + std::to_string(id);
    if (!writeAudit(m_db, actorRole, "attendance.remove", detail, error)) {
        return auditFailed("考勤记录已删除", error);
    }
    return ServiceResult::success("考勤记录已删除");
}

std::optional<core::MonthlyAttendanceStats> AttendanceService::monthlyStats(
    const std::string& period, const std::string& employeeId, std::string& error) const {
    error.clear();
    if (!isValidMonth(period)) {
        error = "月份不合法，应为 YYYY-MM";
        return std::nullopt;
    }

    data::AttendanceFilter filter;
    filter.period = period;
    filter.employeeId = employeeId;
    data::AttendanceRepository repo(m_db);
    error.clear();
    const std::vector<core::AttendanceRecord> records = repo.list(filter, error);
    if (!error.empty()) {
        return std::nullopt;
    }
    if (records.empty()) {
        error = "该月份暂无考勤记录";
        return std::nullopt;
    }
    return core::summarizeMonthlyAttendance(records, employeeId, period);
}

// ===========================================================================
// SettingsService · 薪酬 / 奖励等级表
// ===========================================================================

std::vector<core::SalaryLevel> SettingsService::listSalaryLevels(std::string& error) const {
    error.clear();
    data::SettingsRepository repo(m_db);
    return repo.listSalaryLevels(error);
}

std::vector<core::BonusLevel> SettingsService::listBonusLevels(std::string& error) const {
    error.clear();
    data::SettingsRepository repo(m_db);
    return repo.listBonusLevels(error);
}

ServiceResult SettingsService::updateSalaryLevel(const std::string& actorRole, int level,
                                                 double amount) {
    if (level < kMinSalaryLevel || level > kMaxSalaryLevel) {
        return ServiceResult::failure("薪酬级别必须在 1–10 之间");
    }
    const std::string amountError = moneyAmountError(amount);
    if (!amountError.empty()) {
        return ServiceResult::failure(amountError);
    }

    std::string error;
    data::SettingsRepository repo(m_db);
    error.clear();
    if (!repo.updateSalaryLevel(level, amount, error)) {
        return ServiceResult::failure("保存失败：" + error);
    }

    const std::string detail =
        "级别=" + std::to_string(level) + " 金额=" + core::formatMoney(amount);
    if (!writeAudit(m_db, actorRole, "salary.update", detail, error)) {
        return auditFailed("薪酬等级已更新", error);
    }
    return ServiceResult::success("薪酬等级已更新");
}

ServiceResult SettingsService::updateBonusLevel(const std::string& actorRole, int level,
                                                double amount) {
    if (level < kMinBonusLevel || level > kMaxBonusLevel) {
        return ServiceResult::failure("奖励级别必须在 1–3 之间");
    }
    const std::string amountError = moneyAmountError(amount);
    if (!amountError.empty()) {
        return ServiceResult::failure(amountError);
    }

    std::string error;
    data::SettingsRepository repo(m_db);
    error.clear();
    if (!repo.updateBonusLevel(level, amount, error)) {
        return ServiceResult::failure("保存失败：" + error);
    }

    const std::string detail =
        "级别=" + std::to_string(level) + " 金额=" + core::formatMoney(amount);
    if (!writeAudit(m_db, actorRole, "bonus.update", detail, error)) {
        return auditFailed("奖励等级已更新", error);
    }
    return ServiceResult::success("奖励等级已更新");
}

// ===========================================================================
// PayrollService · 月度结算
// ===========================================================================

std::optional<std::vector<core::PayrollItem>> PayrollService::previewMonthly(
    const std::string& period, std::vector<std::string>* warnings, std::string& error) const {
    error.clear();
    if (!isValidMonth(period)) {
        error = "月份不合法，应为 YYYY-MM";
        return std::nullopt;
    }

    std::string repoError;
    data::SettingsRepository settingsRepo(m_db);

    repoError.clear();
    const std::vector<core::SalaryLevel> salaryLevels = settingsRepo.listSalaryLevels(repoError);
    if (!repoError.empty()) {
        error = "读取薪酬等级表失败：" + repoError;
        return std::nullopt;
    }

    repoError.clear();
    const std::vector<core::BonusLevel> bonusLevels = settingsRepo.listBonusLevels(repoError);
    if (!repoError.empty()) {
        error = "读取奖励等级表失败：" + repoError;
        return std::nullopt;
    }

    data::EmployeeFilter employeeFilter;
    employeeFilter.onlyActive = true;
    data::EmployeeRepository employeeRepo(m_db);
    repoError.clear();
    const std::vector<core::Employee> activeEmployees = employeeRepo.list(employeeFilter, repoError);
    if (!repoError.empty()) {
        error = "读取在职员工失败：" + repoError;
        return std::nullopt;
    }

    std::vector<core::PayrollItem> items;
    if (activeEmployees.empty()) {
        if (warnings != nullptr) {
            warnings->push_back("当前没有在职员工");
        }
        return items; // 预览成功但 0 条
    }

    const int year = parseYear(period);
    const bool isDecember = core::isDecemberPeriod(period);
    data::AttendanceRepository attendanceRepo(m_db);

    for (const core::Employee& employee : activeEmployees) {
        // 一次性取回该员工全部考勤：当月统计按 period 过滤，12 月奖励需全年口径
        data::AttendanceFilter attendanceFilter;
        attendanceFilter.employeeId = employee.id;
        repoError.clear();
        const std::vector<core::AttendanceRecord> records =
            attendanceRepo.list(attendanceFilter, repoError);
        if (!repoError.empty()) {
            error = "读取员工 " + employee.id + " 的考勤记录失败：" + repoError;
            return std::nullopt;
        }

        const core::MonthlyAttendanceStats stats =
            core::summarizeMonthlyAttendance(records, employee.id, period);
        const int annualCount =
            isDecember ? core::countAnnualLateEarlyRecords(records, employee.id, year) : 0;

        const std::optional<core::PayrollItem> item = core::calculateMonthlyPay(
            employee, period, stats, salaryLevels, bonusLevels, annualCount);
        if (!item.has_value()) {
            if (warnings != nullptr) {
                warnings->push_back("员工 " + employee.id + " 的级别 " +
                                    std::to_string(employee.position_level) +
                                    " 不在薪酬等级表中，已跳过");
            }
            continue;
        }
        items.push_back(*item);

        // 12 月：奖励等级表缺少对应等级时 core 按 0 计，这里明确提示
        if (isDecember && item->bonus_level.has_value() &&
            !core::findBonusAmount(bonusLevels, *item->bonus_level).has_value()) {
            if (warnings != nullptr) {
                warnings->push_back("员工 " + employee.id + " 缺少奖励等级 " +
                                    std::to_string(*item->bonus_level) + " 的配置，年度奖励按 0 计");
            }
        }
    }
    return items;
}

ServiceResult PayrollService::generateMonthly(const std::string& actorRole,
                                              const std::string& period, bool overwrite) {
    if (!isValidMonth(period)) {
        return ServiceResult::failure("月份不合法，应为 YYYY-MM");
    }

    std::string error;
    data::PayrollRepository payrollRepo(m_db);

    error.clear();
    const bool alreadyExists = payrollRepo.existsPeriod(period, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询结算记录失败：" + error);
    }
    if (alreadyExists && !overwrite) {
        return ServiceResult::failure("该月份已结算，需确认覆盖后才能重新生成");
    }

    std::vector<std::string> warnings;
    error.clear();
    const std::optional<std::vector<core::PayrollItem>> preview =
        previewMonthly(period, &warnings, error);
    if (!preview.has_value()) {
        return ServiceResult::failure("结算前计算失败：" + error);
    }
    if (preview->empty()) {
        return ServiceResult::failure("当前没有在职员工，无法结算");
    }

    // 结算前备份：数据库所在目录的 backup/ 下，文件名 payroll-YYYYMMDD-HHMMSS.db
    std::filesystem::path backupDir = std::filesystem::u8path(m_db.path()).parent_path();
    if (backupDir.empty()) {
        backupDir = std::filesystem::path("."); // 相对路径 / 无目录部分：使用当前目录
    }
    backupDir /= "backup";
    std::error_code ec;
    std::filesystem::create_directories(backupDir, ec);
    if (ec) {
        return ServiceResult::failure("结算前备份失败：无法创建备份目录");
    }
    const std::string backupName = makeBackupFileName(backupDir);
    const std::string backupPath = (backupDir / backupName).u8string();

    error.clear();
    if (!m_db.backupTo(backupPath, error)) {
        return ServiceResult::failure("结算前备份失败：" + error);
    }

    error.clear();
    if (!m_db.begin(error)) {
        return ServiceResult::failure("开启事务失败：" + error);
    }

    // 事务内重新确认：已有该月记录则整体删除（覆盖），否则直接插入
    error.clear();
    const bool existsInTransaction = payrollRepo.existsPeriod(period, error);
    if (!error.empty()) {
        m_db.rollback();
        return ServiceResult::failure("查询结算记录失败：" + error);
    }
    if (existsInTransaction && !overwrite) {
        m_db.rollback();
        return ServiceResult::failure("该月份已结算，需确认覆盖后才能重新生成");
    }
    if (existsInTransaction) {
        error.clear();
        if (!payrollRepo.deletePeriod(period, error)) {
            m_db.rollback();
            return ServiceResult::failure("清除旧结算记录失败：" + error);
        }
    }

    for (const core::PayrollItem& previewItem : *preview) {
        core::PayrollItem item = previewItem;
        item.period = period;
        error.clear();
        if (!payrollRepo.insert(item, error)) {
            m_db.rollback();
            return ServiceResult::failure("写入薪酬记录失败：" + error);
        }
    }

    const std::string detail =
        period + " 人数=" + std::to_string(preview->size()) + " 备份=" + backupName;
    error.clear();
    if (!writeAudit(m_db, actorRole, "payroll.generate", detail, error)) {
        m_db.rollback();
        return ServiceResult::failure("写入审计日志失败：" + error);
    }

    error.clear();
    if (!m_db.commit(error)) {
        m_db.rollback();
        return ServiceResult::failure("提交结算事务失败：" + error);
    }

    return ServiceResult::success(period + " 结算完成，共 " + std::to_string(preview->size()) +
                                  " 人");
}

std::vector<core::PayrollItem> PayrollService::listByPeriod(const std::string& period,
                                                            std::string& error) const {
    error.clear();
    if (!isValidMonth(period)) {
        error = "月份不合法，应为 YYYY-MM";
        return {};
    }
    data::PayrollRepository repo(m_db);
    error.clear();
    return repo.listByPeriod(period, error);
}

std::vector<core::PayrollItem> PayrollService::listByEmployee(const std::string& employeeId,
                                                              std::string& error) const {
    error.clear();
    data::PayrollRepository repo(m_db);
    return repo.listByEmployee(employeeId, error);
}

// ===========================================================================
// ComplaintService · 投诉
// ===========================================================================

std::vector<core::Complaint> ComplaintService::list(int solvedFilter, std::string& error) const {
    error.clear();
    data::ComplaintRepository repo(m_db);
    return repo.list(solvedFilter, error);
}

ServiceResult ComplaintService::submit(const std::string& actorRole, const std::string& employeeId,
                                       const std::string& content,
                                       const std::string& createdDate) {
    std::string error;
    data::EmployeeRepository employees(m_db);
    error.clear();
    const std::optional<core::Employee> employee = employees.findById(employeeId, error);
    if (!error.empty()) {
        return ServiceResult::failure("查询员工失败：" + error);
    }
    if (!employee.has_value()) {
        return ServiceResult::failure("员工不存在");
    }

    if (isBlank(content)) {
        return ServiceResult::failure("投诉内容不能为空");
    }
    if (!isValidDate(createdDate)) {
        return ServiceResult::failure("投诉日期不合法，应为 YYYY-MM-DD 的实际日期");
    }

    core::Complaint complaint;
    complaint.id = 0;
    complaint.employee_id = employeeId;
    complaint.content = content;
    complaint.created_date = createdDate;
    complaint.handling_message = "";
    complaint.handled_date = "";
    complaint.is_solved = false;

    long long newId = 0;
    data::ComplaintRepository repo(m_db);
    error.clear();
    if (!repo.insert(complaint, &newId, error)) {
        return ServiceResult::failure("提交失败：" + error);
    }

    const std::string detail = "工号=" + employeeId + " 投诉编号=" + std::to_string(newId);
    if (!writeAudit(m_db, actorRole, "complaint.submit", detail, error)) {
        return auditFailed("投诉已提交", error);
    }
    return ServiceResult::success("投诉已提交");
}

ServiceResult ComplaintService::resolve(const std::string& actorRole, long long id,
                                        const std::string& handlingMessage,
                                        const std::string& handledDate) {
    if (actorRole != kRoleAdmin) {
        return ServiceResult::failure("仅管理员可以处理投诉");
    }
    if (isBlank(handlingMessage)) {
        return ServiceResult::failure("处理意见不能为空");
    }
    if (!isValidDate(handledDate)) {
        return ServiceResult::failure("处理日期不合法，应为 YYYY-MM-DD 的实际日期");
    }

    std::string error;
    data::ComplaintRepository repo(m_db);
    error.clear();
    if (!repo.resolve(id, handlingMessage, handledDate, error)) {
        return ServiceResult::failure("投诉不存在或处理失败");
    }

    const std::string detail = "投诉编号=" + std::to_string(id) + " 处理日期=" + handledDate;
    if (!writeAudit(m_db, actorRole, "complaint.resolve", detail, error)) {
        return auditFailed("投诉已处理", error);
    }
    return ServiceResult::success("投诉已处理");
}

// ===========================================================================
// ReportService · 报表与导出
// ===========================================================================

std::optional<core::MonthlyReportSummary> ReportService::monthlySummary(
    const std::string& period, std::string& error) const {
    error.clear();
    if (!isValidMonth(period)) {
        error = "月份不合法，应为 YYYY-MM";
        return std::nullopt;
    }

    std::string repoError;
    data::PayrollRepository repo(m_db);
    repoError.clear();
    const std::vector<core::PayrollItem> items = repo.listByPeriod(period, repoError);
    if (!repoError.empty()) {
        error = "读取薪酬记录失败：" + repoError;
        return std::nullopt;
    }
    if (items.empty()) {
        error = "该月份暂无薪酬数据";
        return std::nullopt;
    }
    return core::summarizeMonthlyReport(items, period);
}

bool ReportService::exportPayrollCsv(const std::string& period, const std::string& filePath,
                                     std::string& error) const {
    error.clear();
    if (!isValidMonth(period)) {
        error = "月份不合法，应为 YYYY-MM";
        return false;
    }
    if (isBlank(filePath)) {
        error = "导出路径不能为空";
        return false;
    }

    std::string repoError;
    data::PayrollRepository payrollRepo(m_db);
    repoError.clear();
    const std::vector<core::PayrollItem> items = payrollRepo.listByPeriod(period, repoError);
    if (!repoError.empty()) {
        error = "读取薪酬记录失败：" + repoError;
        return false;
    }
    if (items.empty()) {
        error = "该月份暂无薪酬数据";
        return false;
    }

    const std::filesystem::path outPath = std::filesystem::u8path(filePath);
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        error = "无法打开导出文件：请检查保存路径是否存在或是否有写入权限";
        return false;
    }

    data::EmployeeRepository employeeRepo(m_db);
    std::vector<std::pair<std::string, std::string>> nameCache;

    out << "\xEF\xBB\xBF"; // UTF-8 BOM，保证 Excel 正确识别中文
    out << "结算月份,工号,姓名,基本工资,迟到早退次数,扣款,周末加班天数,节假日加班天数,加班费,"
           "奖励等级,年度奖励,实发合计\r\n";

    for (const core::PayrollItem& item : items) {
        std::string name;
        bool cached = false;
        for (const auto& entry : nameCache) {
            if (entry.first == item.employee_id) {
                name = entry.second;
                cached = true;
                break;
            }
        }
        if (!cached) {
            std::string lookupError;
            const std::optional<core::Employee> employee =
                employeeRepo.findById(item.employee_id, lookupError);
            if (employee.has_value()) {
                name = employee->name;
            }
            nameCache.emplace_back(item.employee_id, name);
        }

        out << csvField(item.period) << ',' << csvField(item.employee_id) << ',' << csvField(name)
            << ',' << core::formatMoney(item.base_salary) << ',' << item.late_early_count << ','
            << core::formatMoney(item.deduction) << ',' << item.weekend_overtime_days << ','
            << item.holiday_overtime_days << ',' << core::formatMoney(item.overtime_pay) << ','
            << (item.bonus_level.has_value() ? std::to_string(*item.bonus_level) : std::string())
            << ',' << core::formatMoney(item.bonus) << ',' << core::formatMoney(item.total)
            << "\r\n";
    }

    out.flush();
    const bool writeOk = out.good();
    out.close();
    if (!writeOk) {
        std::error_code ec;
        std::filesystem::remove(outPath, ec); // 写入失败不保留半截文件
        error = "写入导出文件失败，请检查磁盘空间与写入权限";
        return false;
    }
    return true;
}

} // namespace payroll::app
