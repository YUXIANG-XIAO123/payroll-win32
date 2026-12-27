// PayrollWin32 · SQLite 数据库封装（基于 Windows SDK winsqlite3）
#pragma once

#include <string>

struct sqlite3;

namespace payroll::data {

class Database final {
public:
    Database() noexcept = default;
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    // 打开数据库；父目录不存在时自动创建。失败返回 false 并写入 error。
    bool open(const std::string& path, std::string& error);

    // 关闭数据库；未关闭的事务会被回滚。
    void close() noexcept;

    bool isOpen() const noexcept;
    sqlite3* handle() const noexcept;
    const std::string& path() const noexcept;

    // 最近一次 SQLite 错误信息（无错误时为空串）。
    std::string lastError() const;

    // 执行一条或多条 SQL（sqlite3_exec）。
    bool exec(const std::string& sql, std::string& error);

    // 事务：begin 失败会写入 error；rollback 在无事务时安全无操作。
    bool begin(std::string& error);
    bool commit(std::string& error);
    void rollback() noexcept;

    // 使用 SQLite Online Backup API 将当前数据库完整备份到 destinationPath。
    bool backupTo(const std::string& destinationPath, std::string& error);

    // 初始化/迁移：设置 PRAGMA、按 user_version 建表、写入默认字典数据。
    // 新建数据库（user_version=0）会执行 docs/02-database.md 对应的 v2 结构；v1 数据库会自动迁移到 v2。
    bool initialize(std::string& error);

    // PRAGMA integrity_check；正常返回 true，异常返回 false 并写入 error。
    bool integrityCheck(std::string& error);

private:
    sqlite3* m_db = nullptr;
    std::string m_path;
    bool m_inTransaction = false;
};

}  // namespace payroll::data
