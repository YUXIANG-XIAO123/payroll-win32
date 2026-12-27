// PayrollWin32 · 主窗口实现（M3：右侧托管各业务页面）
#include "main_window.h"

#include "page_base.h"
#include "ui_common.h"
#include "pages/attendance_page.h"
#include "pages/complaints_page.h"
#include "pages/dashboard_page.h"
#include "pages/employees_page.h"
#include "pages/payroll_page.h"
#include "pages/reports_page.h"
#include "pages/settings_page.h"
#include "pages/system_page.h"
#include "resource.h"

#include <commctrl.h>

#include <cstddef>
#include <iterator>
#include <string>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace payroll::ui {
namespace {

constexpr wchar_t kWindowClassName[] = L"PayrollMainWindow";
constexpr wchar_t kWindowTitle[] = L"员工薪酬管理系统";

// ---- 布局尺寸（DIP，运行时按窗口 DPI 缩放）----
constexpr int kDefaultWidthDip = 1280;
constexpr int kDefaultHeightDip = 820;
constexpr int kMinWidthDip = 1040;
constexpr int kMinHeightDip = 680;

constexpr int kHeaderHeightDip = 60;
constexpr int kHeaderPaddingDip = 20;
constexpr int kHeaderTitleWidthDip = 360;
constexpr int kUserLabelWidthDip = 300;
constexpr int kSwitchButtonWidthDip = 92;
constexpr int kHeaderButtonHeightDip = 28;
constexpr int kHeaderGapDip = 8;

constexpr int kOuterMarginDip = 12;
constexpr int kContentTopGapDip = 10;
constexpr int kNavWidthDip = 168;

constexpr COLORREF kWhiteColor = RGB(255, 255, 255);
constexpr COLORREF kLineColor = RGB(224, 224, 224);
constexpr COLORREF kTextColor = RGB(32, 32, 32);

constexpr const wchar_t* kPageTitles[] = {
    L"仪表盘",
    L"员工档案",
    L"考勤管理",
    L"薪酬设置",
    L"月度结算",
    L"投诉管理",
    L"报表",
    L"系统管理",
};
static_assert(std::size(kPageTitles) == static_cast<std::size_t>(NavPage::Count),
              "kPageTitles 必须与 NavPage 枚举一一对应");

HMENU ToControlId(int id) noexcept {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

}  // namespace

MainWindow::MainWindow(data::Database& db, const LoginSession& session) noexcept
    : m_db(db), m_session(session), m_currentRole(session.roleEnum) {}

MainWindow::~MainWindow() noexcept {
    DestroyFonts();
    if (m_whiteBrush != nullptr) {
        DeleteObject(m_whiteBrush);
        m_whiteBrush = nullptr;
    }
    if (m_lineBrush != nullptr) {
        DeleteObject(m_lineBrush);
        m_lineBrush = nullptr;
    }
}

bool MainWindow::Create(HINSTANCE instance, int showCmd) {
    m_instance = instance;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &MainWindow::StaticWndProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = kWindowClassName;
    wc.hIconSm = LoadIconW(nullptr, IDI_APPLICATION);

    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const UINT systemDpi = win32::GetSystemDpi();
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    RECT windowRect{0, 0,
                    win32::ScaleDip(kDefaultWidthDip, systemDpi),
                    win32::ScaleDip(kDefaultHeightDip, systemDpi)};
    AdjustWindowRectExForDpi(&windowRect, style, FALSE, 0, systemDpi);

    m_hwnd = CreateWindowExW(0, kWindowClassName, kWindowTitle, style,
                             CW_USEDEFAULT, CW_USEDEFAULT,
                             windowRect.right - windowRect.left,
                             windowRect.bottom - windowRect.top,
                             nullptr, nullptr, instance, this);
    if (m_hwnd == nullptr) {
        return false;
    }

    ShowWindow(m_hwnd, showCmd);
    UpdateWindow(m_hwnd);
    return true;
}

LRESULT CALLBACK MainWindow::StaticWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(createStruct->lpCreateParams);
        if (self != nullptr) {
            self->m_hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
    }
    if (self != nullptr) {
        return self->WndProc(hwnd, message, wParam, lParam);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT MainWindow::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        return (OnCreate() ? 0 : -1);

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        m_hwnd = nullptr;
        return DefWindowProcW(hwnd, message, wParam, lParam);

    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            Layout();
        }
        return 0;

    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = (m_dpi != 0) ? m_dpi : win32::GetSystemDpi();
        info->ptMinTrackSize.x = win32::ScaleDip(kMinWidthDip, dpi);
        info->ptMinTrackSize.y = win32::ScaleDip(kMinHeightDip, dpi);
        return 0;
    }

    case WM_DPICHANGED: {
        const UINT newDpi = static_cast<UINT>(HIWORD(wParam));
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        OnDpiChanged(newDpi, suggested);
        return 0;
    }

    case WM_COMMAND:
        OnCommand(static_cast<int>(LOWORD(wParam)), static_cast<int>(HIWORD(wParam)));
        return 0;

    case WM_CTLCOLORSTATIC:
        return OnCtlColorStatic(reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam));

    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC hdc = BeginPaint(hwnd, &paint);
        if (hdc != nullptr) {
            OnPaint(hdc);
        }
        EndPaint(hwnd, &paint);
        return 0;
    }

    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

bool MainWindow::OnCreate() {
    m_dpi = win32::GetWindowDpi(m_hwnd);

    m_whiteBrush = CreateSolidBrush(kWhiteColor);
    m_lineBrush = CreateSolidBrush(kLineColor);
    if (m_whiteBrush == nullptr || m_lineBrush == nullptr || !CreateFonts()) {
        return false;
    }

    const DWORD staticStyle = WS_CHILD | WS_VISIBLE | SS_NOPREFIX;

    m_headerTitle = CreateWindowExW(0, L"STATIC", kWindowTitle,
                                    staticStyle | SS_LEFT | SS_CENTERIMAGE,
                                    0, 0, 0, 0, m_hwnd, ToControlId(IDC_HEADER_TITLE),
                                    m_instance, nullptr);
    const std::wstring display = Utf8ToWide(m_session.displayName.empty() ? m_session.username : m_session.displayName);
    const std::wstring userText = L"当前用户：" + display + L" / " + Utf8ToWide(m_session.username) +
                                  L"（" + RoleDisplayName(m_currentRole) + L"）";
    m_userLabel = CreateWindowExW(0, L"STATIC", userText.c_str(),
                                  staticStyle | SS_RIGHT | SS_CENTERIMAGE | SS_PATHELLIPSIS,
                                  0, 0, 0, 0, m_hwnd, ToControlId(IDC_USER_LABEL),
                                  m_instance, nullptr);
    m_switchButton = CreateWindowExW(0, L"BUTTON", L"切换账号",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     0, 0, 0, 0, m_hwnd, ToControlId(IDC_SWITCH_USER),
                                     m_instance, nullptr);
    m_nav = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
                                LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                            0, 0, 0, 0, m_hwnd, ToControlId(IDC_NAV_LIST),
                            m_instance, nullptr);
    m_status = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr,
                               WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                               0, 0, 0, 0, m_hwnd, ToControlId(IDC_STATUS_BAR),
                               m_instance, nullptr);
    if (!m_headerTitle || !m_userLabel || !m_switchButton || !m_nav || !m_status) {
        return false;
    }

    BuildPagePlan();
    for (const std::wstring& title : m_navTitles) {
        SendMessageW(m_nav, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(title.c_str()));
    }

    ApplyFonts();
    if (!CreatePages()) {
        return false;
    }
    Layout();
    SelectPage(0);
    return true;
}

const wchar_t* MainWindow::PageTitleFor(NavPage page) const {
    if (m_currentRole == UserRole::Employee) {
        switch (page) {
        case NavPage::Employees:
            return L"我的信息";
        case NavPage::Attendance:
            return L"我的考勤";
        case NavPage::MonthlySettlement:
            return L"我的薪酬";
        case NavPage::Complaints:
            return L"我的投诉";
        default:
            break;
        }
    }
    const std::size_t index = static_cast<std::size_t>(page);
    return index < std::size(kPageTitles) ? kPageTitles[index] : L"";
}

void MainWindow::BuildPagePlan() {
    m_navPages.clear();
    m_navTitles.clear();
    auto addPage = [this](NavPage page) {
        m_navPages.push_back(static_cast<int>(page));
        m_navTitles.push_back(PageTitleFor(page));
    };

    if (m_currentRole == UserRole::Admin) {
        addPage(NavPage::Dashboard);
        addPage(NavPage::Employees);
        addPage(NavPage::Attendance);
        addPage(NavPage::SalarySettings);
        addPage(NavPage::MonthlySettlement);
        addPage(NavPage::Complaints);
        addPage(NavPage::Reports);
        addPage(NavPage::System);
    } else if (m_currentRole == UserRole::Clerk) {
        addPage(NavPage::Dashboard);
        addPage(NavPage::Employees);
        addPage(NavPage::Attendance);
        addPage(NavPage::MonthlySettlement);
        addPage(NavPage::Reports);
    } else {
        addPage(NavPage::Employees);
        addPage(NavPage::Attendance);
        addPage(NavPage::MonthlySettlement);
        addPage(NavPage::Complaints);
    }
}

bool MainWindow::CreatePage(NavPage page) {
    std::unique_ptr<PageBase> instance;
    switch (page) {
    case NavPage::Dashboard:
        instance = std::make_unique<DashboardPage>();
        break;
    case NavPage::Employees:
        instance = std::make_unique<EmployeesPage>();
        break;
    case NavPage::Attendance:
        instance = std::make_unique<AttendancePage>();
        break;
    case NavPage::SalarySettings:
        instance = std::make_unique<SettingsPage>();
        break;
    case NavPage::MonthlySettlement:
        instance = std::make_unique<PayrollPage>();
        break;
    case NavPage::Complaints:
        instance = std::make_unique<ComplaintsPage>();
        break;
    case NavPage::Reports:
        instance = std::make_unique<ReportsPage>();
        break;
    case NavPage::System:
        instance = std::make_unique<SystemPage>();
        break;
    default:
        return false;
    }
    if (!instance->Create(m_hwnd, m_instance, m_db, m_currentRole, m_session.employeeId, m_dpi)) {
        return false;
    }
    instance->SetVisible(false);
    m_pages[static_cast<std::size_t>(page)] = std::move(instance);
    return true;
}

bool MainWindow::CreatePages() {
    m_pages.clear();
    m_pages.resize(static_cast<std::size_t>(NavPage::Count));
    for (const int pageIndex : m_navPages) {
        if (!CreatePage(static_cast<NavPage>(pageIndex))) {
            return false;
        }
    }
    return !m_navPages.empty();
}

void MainWindow::OnDpiChanged(UINT newDpi, const RECT* suggested) {
    if (newDpi != 0) {
        m_dpi = newDpi;
    }
    if (suggested != nullptr) {
        SetWindowPos(m_hwnd, nullptr,
                     suggested->left, suggested->top,
                     suggested->right - suggested->left,
                     suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (CreateFonts()) {
        ApplyFonts();
    }
    Layout();
    InvalidateRect(m_hwnd, nullptr, TRUE);
}

void MainWindow::OnCommand(int id, int notifyCode) {
    switch (id) {
    case IDC_NAV_LIST:
        if (notifyCode == LBN_SELCHANGE) {
            const LRESULT selected = SendMessageW(m_nav, LB_GETCURSEL, 0, 0);
            if (selected != LB_ERR) {
                SelectPage(static_cast<int>(selected));
            }
        }
        break;

    case IDC_SWITCH_USER:
        if (notifyCode == BN_CLICKED) {
            m_switchRequested = true;
            DestroyWindow(m_hwnd);
        }
        break;

    default:
        break;
    }
}

LRESULT MainWindow::OnCtlColorStatic(HDC hdc, HWND control) {
    if ((control == m_headerTitle || control == m_userLabel) && m_whiteBrush != nullptr) {
        SetBkColor(hdc, kWhiteColor);
        SetTextColor(hdc, kTextColor);
        return reinterpret_cast<LRESULT>(m_whiteBrush);
    }
    return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
}

void MainWindow::OnPaint(HDC hdc) const noexcept {
    if (m_whiteBrush != nullptr && m_headerRect.right > m_headerRect.left &&
        m_headerRect.bottom > m_headerRect.top) {
        FillRect(hdc, &m_headerRect, m_whiteBrush);
    }
    if (m_lineBrush != nullptr && m_headerRect.right > m_headerRect.left &&
        m_headerRect.bottom > m_headerRect.top) {
        const RECT line{m_headerRect.left, m_headerRect.bottom - 1,
                        m_headerRect.right, m_headerRect.bottom};
        FillRect(hdc, &line, m_lineBrush);
    }
}

void MainWindow::Layout() {
    if (m_hwnd == nullptr) {
        return;
    }
    RECT client{};
    if (GetClientRect(m_hwnd, &client) == FALSE) {
        return;
    }
    const int clientWidth = client.right - client.left;
    const int clientHeight = client.bottom - client.top;
    if (clientWidth <= 0 || clientHeight <= 0) {
        return;
    }

    const UINT dpi = (m_dpi != 0) ? m_dpi : win32::GetSystemDpi();

    int contentBottom = clientHeight;
    if (m_status != nullptr) {
        SendMessageW(m_status, WM_SIZE, 0, 0);
        RECT statusRect{};
        if (GetWindowRect(m_status, &statusRect) != FALSE) {
            const int statusHeight = statusRect.bottom - statusRect.top;
            if (statusHeight > 0 && statusHeight < clientHeight) {
                contentBottom = clientHeight - statusHeight;
            }
        }
    }

    const int headerHeight = win32::ScaleDip(kHeaderHeightDip, dpi);
    m_headerRect = RECT{0, 0, clientWidth, headerHeight};

    if (m_headerTitle != nullptr) {
        MoveWindow(m_headerTitle,
                   win32::ScaleDip(kHeaderPaddingDip, dpi), 0,
                   win32::ScaleDip(kHeaderTitleWidthDip, dpi), headerHeight, TRUE);
    }

    const int headerPadding = win32::ScaleDip(kHeaderPaddingDip, dpi);
    const int buttonWidth = win32::ScaleDip(kSwitchButtonWidthDip, dpi);
    const int buttonHeight = win32::ScaleDip(kHeaderButtonHeightDip, dpi);
    int buttonLeft = clientWidth - headerPadding - buttonWidth;
    if (buttonLeft < 0) {
        buttonLeft = 0;
    }
    const int buttonTop = (headerHeight - buttonHeight) / 2;
    if (m_switchButton != nullptr) {
        MoveWindow(m_switchButton, buttonLeft, buttonTop, buttonWidth, buttonHeight, TRUE);
    }
    if (m_userLabel != nullptr) {
        const int gap = win32::ScaleDip(kHeaderGapDip, dpi);
        const int labelWidth = win32::ScaleDip(kUserLabelWidthDip, dpi);
        int labelLeft = buttonLeft - gap - labelWidth;
        if (labelLeft < 0) {
            labelLeft = 0;
        }
        int actualWidth = buttonLeft - gap - labelLeft;
        if (actualWidth < 0) {
            actualWidth = 0;
        }
        MoveWindow(m_userLabel, labelLeft, 0, actualWidth, headerHeight, TRUE);
    }

    const int margin = win32::ScaleDip(kOuterMarginDip, dpi);
    const int contentTop = headerHeight + win32::ScaleDip(kContentTopGapDip, dpi);
    int contentBottomEdge = contentBottom - margin;
    if (contentBottomEdge < contentTop) {
        contentBottomEdge = contentTop;
    }
    const int contentHeight = contentBottomEdge - contentTop;

    const int navWidth = win32::ScaleDip(kNavWidthDip, dpi);
    if (m_nav != nullptr) {
        MoveWindow(m_nav, margin, contentTop, navWidth, contentHeight, TRUE);
    }

    const int pageLeft = margin + navWidth + margin;
    int pageRight = clientWidth - margin;
    if (pageRight < pageLeft) {
        pageRight = pageLeft;
    }
    const RECT pageRect{pageLeft, contentTop, pageRight, contentBottomEdge};
    for (std::unique_ptr<PageBase>& page : m_pages) {
        if (page) {
            page->SetRect(pageRect);
        }
    }

    InvalidateRect(m_hwnd, &m_headerRect, FALSE);
}

bool MainWindow::CreateFonts() {
    HFONT uiFont = win32::CreateUiFont(m_dpi);
    HFONT titleFont = win32::CreateTitleFont(m_dpi);
    if (uiFont == nullptr || titleFont == nullptr) {
        if (uiFont != nullptr) {
            DeleteObject(uiFont);
        }
        if (titleFont != nullptr) {
            DeleteObject(titleFont);
        }
        return false;
    }
    DestroyFonts();
    m_uiFont = uiFont;
    m_titleFont = titleFont;
    return true;
}

void MainWindow::DestroyFonts() noexcept {
    if (m_uiFont != nullptr) {
        DeleteObject(m_uiFont);
        m_uiFont = nullptr;
    }
    if (m_titleFont != nullptr) {
        DeleteObject(m_titleFont);
        m_titleFont = nullptr;
    }
}

void MainWindow::ApplyFonts() {
    win32::SetControlFont(m_headerTitle, m_titleFont);
    win32::SetControlFont(m_userLabel, m_uiFont);
    win32::SetControlFont(m_switchButton, m_uiFont);
    win32::SetControlFont(m_nav, m_uiFont);
    win32::SetControlFont(m_status, m_uiFont);
}

void MainWindow::SelectPage(int navIndex) {
    if (navIndex < 0 || navIndex >= static_cast<int>(m_navPages.size())) {
        return;
    }
    const int pageIndex = m_navPages[static_cast<std::size_t>(navIndex)];
    if (pageIndex < 0 || pageIndex >= static_cast<int>(m_pages.size()) || !m_pages[static_cast<std::size_t>(pageIndex)]) {
        return;
    }
    if (m_currentPageIndex >= 0 && m_currentPageIndex < static_cast<int>(m_pages.size()) &&
        m_currentPageIndex != pageIndex && m_pages[static_cast<std::size_t>(m_currentPageIndex)]) {
        m_pages[static_cast<std::size_t>(m_currentPageIndex)]->SetVisible(false);
    }
    m_currentPageIndex = pageIndex;
    if (SendMessageW(m_nav, LB_GETCURSEL, 0, 0) != static_cast<LRESULT>(navIndex)) {
        SendMessageW(m_nav, LB_SETCURSEL, static_cast<WPARAM>(navIndex), 0);
    }
    PageBase& page = *m_pages[static_cast<std::size_t>(pageIndex)];
    page.SetVisible(true);
    page.RefreshPage();
    UpdateStatusBar();
}

void MainWindow::UpdateStatusBar() {
    if (m_status == nullptr) {
        return;
    }
    std::wstring text = L"就绪  |  当前用户：";
    text += Utf8ToWide(m_session.displayName.empty() ? m_session.username : m_session.displayName);
    text += L"（";
    text += RoleDisplayName(m_currentRole);
    text += L"）  |  当前页面：";
    if (m_currentPageIndex >= 0 && m_currentPageIndex < static_cast<int>(std::size(kPageTitles))) {
        text += PageTitleFor(static_cast<NavPage>(m_currentPageIndex));
    }
    SendMessageW(m_status, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

}  // namespace payroll::ui
