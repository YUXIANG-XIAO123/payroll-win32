#pragma once

// PayrollWin32 · 主窗口框架（M1 界面骨架）
//
// 结构：
//   顶部工具条区域：标题「员工薪酬管理系统」 + 角色下拉（管理员 / 录入员 / 员工，占位）
//   左侧导航 ListBox：仪表盘 / 员工档案 / 考勤管理 / 薪酬设置 / 月度结算 / 投诉管理 / 报表
//   右侧页面容器：白色面板 + 占位文字 STATIC（切页时更新文字，M3 起替换为独立页面子窗口）
//   底部状态栏：msctls_statusbar32，显示就绪状态、当前角色与当前页面
//
// 布局全部在 WM_SIZE / WM_DPICHANGED 时按客户区尺寸与 DPI 重新计算，不使用固定像素。

#include "win32_util.h"

namespace payroll::ui {

// 左侧导航页面索引，与 ListBox 项顺序、kPages 描述表一一对应。
enum class NavPage : int {
    Dashboard = 0,
    Employees,
    Attendance,
    SalarySettings,
    MonthlySettlement,
    Complaints,
    Reports,
    Count,
};

// 角色，与角色下拉框项顺序、kRoleNames 名称表一一对应。
enum class UserRole : int {
    Admin = 0,
    Clerk,
    Employee,
    Count,
};

class MainWindow final {
public:
    MainWindow() noexcept = default;
    ~MainWindow() noexcept;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    // 注册窗口类（PayrollMainWindow）并创建、显示主窗口。失败返回 false。
    bool Create(HINSTANCE instance, int showCmd);

    HWND Handle() const noexcept { return m_hwnd; }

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

    void SelectPage(int index);
    void SyncRoleFromCombo();
    void RefreshPageText();
    void UpdateStatusBar();

    HWND m_hwnd = nullptr;
    HINSTANCE m_instance = nullptr;
    UINT m_dpi = 96;

    HWND m_headerTitle = nullptr;
    HWND m_roleLabel = nullptr;
    HWND m_roleCombo = nullptr;
    HWND m_nav = nullptr;
    HWND m_pagePanel = nullptr;
    HWND m_pageText = nullptr;
    HWND m_status = nullptr;

    HFONT m_uiFont = nullptr;
    HFONT m_titleFont = nullptr;
    HBRUSH m_whiteBrush = nullptr;
    HBRUSH m_lineBrush = nullptr;

    RECT m_headerRect{};
    NavPage m_currentPage = NavPage::Dashboard;
    UserRole m_currentRole = UserRole::Admin;
};

}  // namespace payroll::ui
