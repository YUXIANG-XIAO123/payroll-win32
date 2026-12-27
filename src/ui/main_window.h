// PayrollWin32 · 主窗口框架（顶栏 + 左侧导航 + 页面容器 + 底部状态栏）
#pragma once

#include <windows.h>

#include <memory>
#include <vector>

#include "data/database.h"
#include "ui_types.h"
#include "win32_util.h"

namespace payroll::ui {

class PageBase;

class MainWindow final {
public:
    MainWindow(data::Database& db, const LoginSession& session) noexcept;
    ~MainWindow() noexcept;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    // 注册窗口类并创建、显示主窗口。失败返回 false。
    bool Create(HINSTANCE instance, int showCmd);
    HWND Handle() const noexcept { return m_hwnd; }
    // 用户点击「切换账号」关闭窗口时为 true。
    bool SwitchRequested() const noexcept { return m_switchRequested; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

    bool OnCreate();
    void OnDpiChanged(UINT newDpi, const RECT* suggested);
    void OnCommand(int id, int notifyCode);
    LRESULT OnCtlColorStatic(HDC hdc, HWND control);
    void OnPaint(HDC hdc) const noexcept;

    void Layout();
    bool CreateFonts();
    void DestroyFonts() noexcept;
    void ApplyFonts();

    void BuildPagePlan();
    bool CreatePages();
    bool CreatePage(NavPage page);
    void SelectPage(int navIndex);
    const wchar_t* PageTitleFor(NavPage page) const;
    void UpdateStatusBar();

    data::Database& m_db;
    LoginSession m_session;

    HWND m_hwnd = nullptr;
    HINSTANCE m_instance = nullptr;
    UINT m_dpi = 96;

    HWND m_headerTitle = nullptr;
    HWND m_userLabel = nullptr;
    HWND m_switchButton = nullptr;
    HWND m_nav = nullptr;
    HWND m_status = nullptr;

    HFONT m_uiFont = nullptr;
    HFONT m_titleFont = nullptr;
    HBRUSH m_whiteBrush = nullptr;
    HBRUSH m_lineBrush = nullptr;

    RECT m_headerRect{};
    std::vector<std::unique_ptr<PageBase>> m_pages; // 下标为 NavPage；当前角色无权访问的页面为空
    std::vector<int> m_navPages;                    // 左侧导航第 i 项对应的 NavPage
    std::vector<std::wstring> m_navTitles;          // 左侧导航第 i 项的显示标题
    int m_currentPageIndex = 0;
    UserRole m_currentRole = UserRole::Admin;
    bool m_switchRequested = false;
};

}  // namespace payroll::ui
