// PayrollWin32 · 系统管理页面（管理员专用：数据库手动备份与操作审计日志查看）
#pragma once

#include "page_base.h"

namespace payroll::ui {

// 仅管理员可见/可进入本页（主窗口不向其他角色提供该导航项），因此页面内不按角色灰显控件。
class SystemPage final : public PageBase {
public:
    SystemPage() = default;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;
    void OnRoleChanged() override;
    bool OnCommand(int id, int code) override;

private:
    // 显示当前数据库文件路径（过长时中间省略，避免溢出）。
    void UpdateDatabasePath();
    // 读取最近审计日志并填入列表（失败只在页面内提示，不弹窗）。
    void ReloadAuditLog();
    // 弹出保存文件对话框，将数据库在线备份到用户选择的路径。
    void BackupDatabase();

    HWND m_title = nullptr;         // 页面标题
    HWND m_desc = nullptr;          // 页面说明
    HWND m_dbGroup = nullptr;       // 「数据库信息」分组框
    HWND m_dbPath = nullptr;        // 当前数据库文件路径
    HWND m_backupButton = nullptr;  // 「立即备份数据库...」
    HWND m_logTitle = nullptr;      // 「最近操作日志」
    HWND m_refreshButton = nullptr; // 「刷新日志」
    HWND m_logHint = nullptr;       // 日志条数 / 读取失败提示
    HWND m_logList = nullptr;       // 审计日志列表（时间/角色/动作/详情）
};

} // namespace payroll::ui
