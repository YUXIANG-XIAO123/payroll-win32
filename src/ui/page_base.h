// PayrollWin32 · 业务页面基类（每个页面是一个子窗口，负责自己的控件与布局）
#pragma once

#include <windows.h>

#include <string>

#include "data/database.h"
#include "ui_types.h"

namespace payroll::ui {

class PageBase {
public:
    virtual ~PageBase();

    PageBase(const PageBase&) = delete;
    PageBase& operator=(const PageBase&) = delete;

    // 注册并创建页面子窗口（初始隐藏）。失败返回 false。
    bool Create(HWND parent, HINSTANCE instance, data::Database& db, UserRole role,
                const std::string& employeeId, UINT dpi);

    HWND Handle() const noexcept { return m_hwnd; }

    // 显示/隐藏页面。
    void SetVisible(bool visible) noexcept;
    // 主窗口在切换页面或收到 WM_SIZE 时调用：移动页面窗口并触发布局。
    void SetRect(const RECT& area) noexcept;
    // 角色切换：更新内部角色并通知页面调整可操作状态。
    void SetRole(UserRole role);
    // 页面被选中时刷新数据。
    void RefreshPage();

protected:
    PageBase() = default;

    // ---- 子类必须实现 ----
    virtual const wchar_t* ClassName() const = 0; // 唯一窗口类名
    virtual bool OnCreate() = 0;                  // 创建子控件（直接在页面窗口上 CreateWindowExW）
    virtual void OnLayout(const RECT& client) = 0; // client 宽高为页面客户区尺寸（left=0, top=0）

    // ---- 子类可选实现 ----
    virtual void OnRefresh() {}
    virtual void OnRoleChanged() {}
    virtual bool OnCommand(int id, int code) {
        (void)id;
        (void)code;
        return false;
    }
    virtual bool OnNotify(NMHDR* header) {
        (void)header;
        return false;
    }

    // ---- 常用辅助 ----
    data::Database& db() noexcept { return *m_db; }
    UserRole role() const noexcept { return m_role; }
    const char* roleCode() const noexcept { return RoleCode(m_role); }
    // 当前登录员工账号绑定的工号（管理员/录入员为空串）。
    const std::string& employeeId() const noexcept { return m_employeeId; }
    UINT dpi() const noexcept { return m_dpi; }
    HFONT font() const noexcept { return m_font; }
    int Dip(int value) const noexcept;
    void ApplyFont(HWND control) const;

    HWND HandleOrNull() const noexcept { return m_hwnd; }
    void ShowError(const std::string& message) const;
    void ShowInfo(const std::string& message) const;
    bool Confirm(const std::string& message) const;

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

    HWND m_hwnd = nullptr;
    HINSTANCE m_instance = nullptr;
    data::Database* m_db = nullptr;
    UserRole m_role = UserRole::Admin;
    std::string m_employeeId;
    UINT m_dpi = 96;
    HFONT m_font = nullptr;
    bool m_visible = false;
};

}  // namespace payroll::ui
