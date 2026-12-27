// PayrollWin32 · SQLite 数据库封装实现（Windows SDK winsqlite3）
#include "data/database.h"

#include <winsqlite/winsqlite3.h>

#include <filesystem>
#include <system_error>
#include <utility>

#include "data/schema_sql.h"

#pragma comment(lib, "winsqlite3.lib")

namespace payroll::data {
namespace {

constexpr int kBusyTimeoutMs = 3000;
constexpr int kSupportedSchemaVersion = 1;

// 取当前连接最近一次 SQLite 错误文本
std::string sqliteMessage(sqlite3* db) {
    const char* message = db ? sqlite3_errmsg(db) : nullptr;
    if (!message || *message == '\0') {
        return u8"未知 SQLite 错误";
    }
    return std::string(message);
}

// RAII 语句句柄：出作用域自动 finalize，避免泄漏预编译语句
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

bool prepare(sqlite3* db, const char* sql, Statement& out, std::string& error) {
    const int rc = sqlite3_prepare_v2(db, sql, -1, &out.stmt, nullptr);
    if (rc != SQLITE_OK) {
        error = sqliteMessage(db);
        return false;
    }
    return true;
}

bool queryUserVersion(sqlite3* db, int& version, std::string& error) {
    Statement st;
    if (!prepare(db, "PRAGMA user_version", st, error)) {
        return false;
    }
    if (sqlite3_step(st.stmt) != SQLITE_ROW) {
        error = sqliteMessage(db);
        return false;
    }
    version = sqlite3_column_int(st.stmt, 0);
    return true;
}

// 为普通文件路径自动创建父目录；":memory:" 与无目录的相对路径直接通过与
bool ensureParentDirectory(const std::string& path, std::string& error) {
    const std::filesystem::path parent = std::filesystem::u8path(path).parent_path();
    if (parent.empty()) {
        return true;
    }
    std::error_code ec;
    (void)std::filesystem::create_directories(parent, ec);
    if (ec) {
        error = u8"无法创建数据库目录：" + path;
        return false;
    }
    return true;
}

}  // namespace

Database::~Database() {
    close();
}

bool Database::open(const std::string& path, std::string& error) {
    if (m_db) {
        error = u8"数据库已经打开，不能重复打开";
        return false;
    }
    if (path.empty()) {
        error = u8"数据库路径不能为空";
        return false;
    }
    // 普通文件路径先确保父目录存在；内存库不需要
    if (path != ":memory:" && !ensureParentDirectory(path, error)) {
        return false;
    }

    sqlite3* handle = nullptr;
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    if (sqlite3_open_v2(path.c_str(), &handle, flags, nullptr) != SQLITE_OK) {
        error = u8"无法打开数据库文件：" + sqliteMessage(handle);
        if (handle) {
            sqlite3_close(handle);
        }
        return false;
    }

    m_db = handle;
    m_path = path;
    m_inTransaction = false;
    sqlite3_busy_timeout(m_db, kBusyTimeoutMs);

    std::string pragmaError;
    if (!exec("PRAGMA foreign_keys = ON", pragmaError) ||
        !exec("PRAGMA journal_mode = WAL", pragmaError)) {
        error = u8"设置数据库连接参数失败：" + pragmaError;
        close();
        return false;
    }
    error.clear();
    return true;
}

void Database::close() noexcept {
    if (!m_db) {
        m_inTransaction = false;
        return;
    }
    // 未提交的事务先回滚，避免留下半写入状态
    if (m_inTransaction) {
        sqlite3_exec(m_db, "ROLLBACK", nullptr, nullptr, nullptr);
        m_inTransaction = false;
    }
    sqlite3_close(m_db);
    m_db = nullptr;
    m_path.clear();
}

bool Database::isOpen() const noexcept {
    return m_db != nullptr;
}

sqlite3* Database::handle() const noexcept {
    return m_db;
}

const std::string& Database::path() const noexcept {
    return m_path;
}

std::string Database::lastError() const {
    if (!m_db) {
        return std::string();
    }
    const char* message = sqlite3_errmsg(m_db);
    if (!message || *message == '\0' || std::string(message) == "not an error") {
        return std::string();
    }
    return std::string(message);
}

bool Database::exec(const std::string& sql, std::string& error) {
    if (!m_db) {
        error = u8"数据库未打开";
        return false;
    }
    // 不取 errmsg 副本（无需 sqlite3_free），连接级 errmsg 即最近一次失败原因
    const int rc = sqlite3_exec(m_db, sql.c_str(), nullptr, nullptr, nullptr);
    if (rc != SQLITE_OK) {
        error = u8"执行 SQL 失败：" + sqliteMessage(m_db);
        return false;
    }
    error.clear();
    return true;
}

bool Database::begin(std::string& error) {
    if (!m_db) {
        error = u8"数据库未打开";
        return false;
    }
    if (m_inTransaction) {
        error = u8"事务已在进行中，不能重复开启";
        return false;
    }
    std::string sqliteError;
    if (!exec("BEGIN IMMEDIATE", sqliteError)) {
        error = u8"开启事务失败：" + sqliteError;
        return false;
    }
    m_inTransaction = true;
    error.clear();
    return true;
}

bool Database::commit(std::string& error) {
    if (!m_db) {
        error = u8"数据库未打开";
        return false;
    }
    if (!m_inTransaction) {
        error = u8"当前没有进行中的事务，无法提交";
        return false;
    }
    std::string sqliteError;
    if (!exec("COMMIT", sqliteError)) {
        // 提交失败时事务状态不确定：保留标记，由调用方 rollback() 收尾
        error = u8"提交事务失败：" + sqliteError;
        return false;
    }
    m_inTransaction = false;
    error.clear();
    return true;
}

void Database::rollback() noexcept {
    if (!m_db || !m_inTransaction) {
        return;
    }
    sqlite3_exec(m_db, "ROLLBACK", nullptr, nullptr, nullptr);
    m_inTransaction = false;
}

bool Database::backupTo(const std::string& destinationPath, std::string& error) {
    if (!m_db) {
        error = u8"数据库未打开，无法备份";
        return false;
    }
    if (destinationPath.empty()) {
        error = u8"备份路径不能为空";
        return false;
    }
    if (destinationPath == ":memory:") {
        error = u8"备份目标必须是磁盘文件路径";
        return false;
    }

    // 自动创建备份文件的父目录
    const std::filesystem::path destination = std::filesystem::u8path(destinationPath);
    if (!destination.parent_path().empty()) {
        std::error_code ec;
        (void)std::filesystem::create_directories(destination.parent_path(), ec);
        if (ec) {
            error = u8"无法创建备份目录：" + destinationPath;
            return false;
        }
    }

    // 不允许把备份写到当前正在使用的数据库文件上
    if (!m_path.empty() && m_path != ":memory:") {
        std::error_code ec;
        const std::filesystem::path selfPath = std::filesystem::weakly_canonical(std::filesystem::u8path(m_path), ec);
        const std::filesystem::path targetPath = std::filesystem::weakly_canonical(destination, ec);
        if (!ec && !selfPath.empty() && selfPath == targetPath) {
            error = u8"备份路径不能与当前数据库文件相同";
            return false;
        }
    }

    // 覆盖旧备份：先清理旧主文件及残留的 -wal / -shm，避免旧页混入
    {
        std::error_code ec;
        (void)std::filesystem::remove(destination, ec);
        ec.clear();
        (void)std::filesystem::remove(std::filesystem::u8path(destinationPath + "-wal"), ec);
        ec.clear();
        (void)std::filesystem::remove(std::filesystem::u8path(destinationPath + "-shm"), ec);
    }

    sqlite3* target = nullptr;
    const int openFlags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
    if (sqlite3_open_v2(destinationPath.c_str(), &target, openFlags, nullptr) != SQLITE_OK) {
        error = u8"无法创建备份文件：" + sqliteMessage(target);
        if (target) {
            sqlite3_close(target);
        }
        return false;
    }
    sqlite3_busy_timeout(target, kBusyTimeoutMs);

    sqlite3_backup* backup = sqlite3_backup_init(target, "main", m_db, "main");
    if (!backup) {
        error = u8"启动在线备份失败：" + sqliteMessage(target);
        sqlite3_close(target);
        return false;
    }
    // -1 表示一次拷贝全部页面（整库备份）
    const int stepRc = sqlite3_backup_step(backup, -1);
    const int finishRc = sqlite3_backup_finish(backup);
    if (stepRc != SQLITE_DONE || finishRc != SQLITE_OK) {
        error = u8"备份数据写入失败：" + sqliteMessage(target);
        sqlite3_close(target);
        return false;
    }
    if (sqlite3_close(target) != SQLITE_OK) {
        error = u8"备份写入完成但关闭备份文件失败（文件可能被占用）";
        return false;
    }
    error.clear();
    return true;
}

bool Database::initialize(std::string& error) {
    if (!m_db) {
        error = u8"数据库未打开";
        return false;
    }

    int version = 0;
    std::string sqliteError;
    if (!queryUserVersion(m_db, version, sqliteError)) {
        error = u8"读取数据库版本失败：" + sqliteError;
        return false;
    }
    if (version > kSupportedSchemaVersion) {
        error = u8"数据库版本高于程序支持版本（数据库 v" + std::to_string(version) + u8"，程序最高支持 v" +
                std::to_string(kSupportedSchemaVersion) + u8"），请升级程序后再打开";
        return false;
    }
    if (version == kSupportedSchemaVersion) {
        error.clear();
        return true;
    }
    if (version != 0) {
        error = u8"数据库版本不受支持（v" + std::to_string(version) + u8"）";
        return false;
    }

    // 版本 0：在单个事务内建表、写入默认字典数据并更新 user_version
    if (!begin(error)) {
        return false;
    }
    std::string schemaError;
    if (!exec(kSchemaSql, schemaError)) {
        rollback();
        error = u8"初始化数据库结构失败：" + schemaError;
        return false;
    }
    int updatedVersion = 0;
    if (!queryUserVersion(m_db, updatedVersion, sqliteError)) {
        rollback();
        error = u8"初始化后校验数据库版本失败：" + sqliteError;
        return false;
    }
    if (updatedVersion != kSupportedSchemaVersion) {
        rollback();
        error = u8"初始化数据库结构失败：版本号未更新为 v" + std::to_string(kSupportedSchemaVersion);
        return false;
    }
    std::string commitError;
    if (!commit(commitError)) {
        rollback();
        error = u8"提交初始化事务失败：" + commitError;
        return false;
    }
    error.clear();
    return true;
}

bool Database::integrityCheck(std::string& error) {
    if (!m_db) {
        error = u8"数据库未打开";
        return false;
    }
    Statement st;
    std::string sqliteError;
    if (!prepare(m_db, "PRAGMA integrity_check", st, sqliteError)) {
        error = u8"执行完整性检查失败：" + sqliteError;
        return false;
    }
    if (sqlite3_step(st.stmt) != SQLITE_ROW) {
        error = u8"数据库完整性检查失败：" + sqliteMessage(m_db);
        return false;
    }
    const unsigned char* text = sqlite3_column_text(st.stmt, 0);
    const std::string detail = text ? std::string(reinterpret_cast<const char*>(text)) : std::string();
    if (detail == "ok") {
        error.clear();
        return true;
    }
    error = u8"数据库完整性检查发现异常：" + (detail.empty() ? std::string(u8"未知原因") : detail);
    return false;
}

}  // namespace payroll::data
