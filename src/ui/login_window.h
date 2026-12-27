// PayrollWin32 · 登录窗口（模态：账号 + 密码 → 角色会话）
#pragma once

#include <windows.h>

#include <string>

#include "data/database.h"
#include "ui_types.h"

namespace payroll::ui {

class LoginWindow final {
public:
    explicit LoginWindow(data::Database& db) noexcept;
    ~LoginWindow() noexcept;

    LoginWindow(const LoginWindow&) = delete;
    LoginWindow& operator=(const LoginWindow&) = delete;

    // 显示登录窗口并进入模态消息循环。登录成功返回 true 并填充 session；关闭/取消返回 false。
    bool ShowModal(LoginSession& session);

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

    bool Create(HINSTANCE instance);
    bool OnCreate();
    void OnCommand(int id, int code);
    void OnLogin();
    void Layout();
    void CloseModal(bool success);

    data::Database& m_db;
    HWND m_hwnd = nullptr;
    HINSTANCE m_instance = nullptr;
    UINT m_dpi = 96;

    HWND m_title = nullptr;
    HWND m_subtitle = nullptr;
    HWND m_userLabel = nullptr;
    HWND m_userEdit = nullptr;
    HWND m_passLabel = nullptr;
    HWND m_passEdit = nullptr;
    HWND m_loginButton = nullptr;
    HWND m_cancelButton = nullptr;
    HWND m_hint = nullptr;

    HFONT m_titleFont = nullptr;
    HFONT m_uiFont = nullptr;
    HBRUSH m_whiteBrush = nullptr;

    bool m_running = false;
    bool m_success = false;
    LoginSession m_session;
};

}  // namespace payroll::ui
