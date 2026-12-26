#include "main_window.h"

#include "resource.h"

#include <commctrl.h>

#include <cstddef>
#include <iterator>
#include <string>

// 显式声明所需系统链接库，降低工程漏配依赖导致链接失败的风险。
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace payroll::ui {
namespace {

constexpr wchar_t kWindowClassName[] = L"PayrollMainWindow";
constexpr wchar_t kWindowTitle[] = L"员工薪酬管理系统";

// ---- 布局尺寸（全部为 DIP，运行时乘以 窗口DPI/96）--------------------------------

constexpr int kDefaultWidthDip = 1280;
constexpr int kDefaultHeightDip = 800;
constexpr int kMinWidthDip = 960;
constexpr int kMinHeightDip = 640;

constexpr int kHeaderHeightDip = 60;          // 顶部工具条区域高度
constexpr int kHeaderPaddingDip = 20;         // 顶部区域左右内边距
constexpr int kHeaderTitleWidthDip = 360;     // 标题文字最大宽度
constexpr int kRoleLabelWidthDip = 84;        // 「当前角色：」标签宽度
constexpr int kRoleComboWidthDip = 140;       // 角色下拉框宽度
constexpr int kRoleComboClosedHeightDip = 26; // 角色下拉框收起时高度（用于垂直居中）
constexpr int kRoleComboDropHeightDip = 240;  // 角色下拉框展开列表总高度
constexpr int kHeaderGapDip = 8;              // 标签与下拉框间距

constexpr int kOuterMarginDip = 12;           // 内容区外边距
constexpr int kContentTopGapDip = 10;         // 顶部区域与内容区间距
constexpr int kNavWidthDip = 184;             // 左侧导航宽度
constexpr int kPagePaddingDip = 24;           // 右侧页面文字内边距

constexpr COLORREF kWhiteColor = RGB(255, 255, 255);
constexpr COLORREF kLineColor = RGB(224, 224, 224);
constexpr COLORREF kTextColor = RGB(32, 32, 32);

// ---- 导航页与角色的静态描述 -----------------------------------------------------

struct PageDescriptor {
    const wchar_t* title;
    const wchar_t* summary;
};

constexpr PageDescriptor kPages[] = {
    {L"仪表盘",
     L"当月考勤与薪酬概览、待处理投诉提醒、常用入口。"},
    {L"员工档案",
     L"维护员工基本信息：工号、身份证号、姓名、性别、职位级别（1–10）与在职状态；支持按工号 / 姓名搜索与筛选。"},
    {L"考勤管理",
     L"按员工与日期录入考勤：正常、迟到早退、请假、周末加班、节假日放假、节假日加班；支持按月筛选与考勤统计。"},
    {L"薪酬设置",
     L"维护职位薪酬等级表（1–10 级）与出勤奖励等级表（1–3 级），金额修改后从下一次结算起生效。"},
    {L"月度结算",
     L"选择结算月份，计算基本工资、迟到早退扣款、周末 / 节假日加班费；12 月结算自动叠加年度出勤奖励。"},
    {L"投诉管理",
     L"员工提交投诉；管理员查看未解决 / 已解决投诉，填写处理意见与处理日期并标记已解决。"},
    {L"报表",
     L"查看月度薪酬汇总报表与员工薪资对比柱状图，并导出 UTF-8 CSV 报表。"},
};
static_assert(std::size(kPages) == static_cast<std::size_t>(NavPage::Count),
              "kPages 必须与 NavPage 枚举一一对应");

constexpr const wchar_t* kRoleNames[] = {
    L"管理员",
    L"录入员",
    L"员工",
};
static_assert(std::size(kRoleNames) == static_cast<std::size_t>(UserRole::Count),
              "kRoleNames 必须与 UserRole 枚举一一对应");

const PageDescriptor& PageAt(NavPage page) noexcept {
    return kPages[static_cast<std::size_t>(page)];
}

const wchar_t* RoleName(UserRole role) noexcept {
    return kRoleNames[static_cast<std::size_t>(role)];
}

std::wstring BuildPageText(NavPage page, UserRole role) {
    const PageDescriptor& info = PageAt(page);
    std::wstring text;
    text.reserve(256);
    text += L"【";
    text += info.title;
    text += L"】\r\n\r\n";
    text += info.summary;
    text += L"\r\n\r\n当前角色：";
    text += RoleName(role);
    text += L"\r\n\r\n（M1 界面骨架占位页面，业务功能将在后续里程碑接入。）";
    return text;
}

// 将控件 ID 转换为 CreateWindowExW / SetWindowLongPtrW 需要的 HMENU。
HMENU ToControlId(int id) noexcept {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

}  // namespace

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
    wc.style = 0;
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

    // 初始窗口尺寸：客户端 1280x800 DIP，按主显示器 DPI 换算为物理像素。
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
        // 窗口已销毁：解绑 this 指针，后续消息不再路由到已销毁的对象。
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

    // 顶部工具条：标题
    m_headerTitle = CreateWindowExW(0, L"STATIC", kWindowTitle,
                                    staticStyle | SS_LEFT | SS_CENTERIMAGE,
                                    0, 0, 0, 0, m_hwnd, ToControlId(IDC_HEADER_TITLE),
                                    m_instance, nullptr);
    if (m_headerTitle == nullptr) {
        return false;
    }

    // 顶部工具条：角色标签 + 角色下拉框（占位，不涉及权限逻辑）
    m_roleLabel = CreateWindowExW(0, L"STATIC", L"当前角色：",
                                  staticStyle | SS_RIGHT | SS_CENTERIMAGE,
                                  0, 0, 0, 0, m_hwnd, ToControlId(IDC_ROLE_LABEL),
                                  m_instance, nullptr);
    if (m_roleLabel == nullptr) {
        return false;
    }

    m_roleCombo = CreateWindowExW(0, L"COMBOBOX", nullptr,
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                  0, 0, 0, 0, m_hwnd, ToControlId(IDC_ROLE_COMBO),
                                  m_instance, nullptr);
    if (m_roleCombo == nullptr) {
        return false;
    }

    // 左侧导航
    m_nav = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
                                LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                            0, 0, 0, 0, m_hwnd, ToControlId(IDC_NAV_LIST),
                            m_instance, nullptr);
    if (m_nav == nullptr) {
        return false;
    }

    // 右侧页面容器：白色面板 + 占位文字（文字作为后创建的同级窗口覆盖在面板之上）
    m_pagePanel = CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", nullptr,
                                  WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                  0, 0, 0, 0, m_hwnd, ToControlId(IDC_PAGE_PANEL),
                                  m_instance, nullptr);
    if (m_pagePanel == nullptr) {
        return false;
    }

    m_pageText = CreateWindowExW(0, L"STATIC", nullptr,
                                 staticStyle | SS_LEFT,
                                 0, 0, 0, 0, m_hwnd, ToControlId(IDC_PAGE_TEXT),
                                 m_instance, nullptr);
    if (m_pageText == nullptr) {
        return false;
    }

    // 底部状态栏
    m_status = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr,
                               WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                               0, 0, 0, 0, m_hwnd, ToControlId(IDC_STATUS_BAR),
                               m_instance, nullptr);
    if (m_status == nullptr) {
        return false;
    }

    // 填充导航项与角色项
    for (const PageDescriptor& page : kPages) {
        SendMessageW(m_nav, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(page.title));
    }
    for (const wchar_t* roleName : kRoleNames) {
        SendMessageW(m_roleCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(roleName));
    }
    SendMessageW(m_roleCombo, CB_SETCURSEL, static_cast<WPARAM>(UserRole::Admin), 0);

    ApplyFonts();
    Layout();
    SelectPage(static_cast<int>(NavPage::Dashboard));
    return true;
}

void MainWindow::OnDpiChanged(UINT newDpi, const RECT* suggested) {
    if (newDpi != 0) {
        m_dpi = newDpi;
    }

    // 采用系统建议的窗口矩形（已按新 DPI 换算）
    if (suggested != nullptr) {
        SetWindowPos(m_hwnd, nullptr,
                     suggested->left, suggested->top,
                     suggested->right - suggested->left,
                     suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // 按新 DPI 重建字体；失败时保留旧字体，避免控件引用已释放的字体句柄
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

    case IDC_ROLE_COMBO:
        if (notifyCode == CBN_SELCHANGE) {
            SyncRoleFromCombo();
            RefreshPageText();
            UpdateStatusBar();
        }
        break;

    default:
        break;
    }
}

LRESULT MainWindow::OnCtlColorStatic(HDC hdc, HWND control) {
    const bool whiteBackground = (control == m_headerTitle) || (control == m_roleLabel) ||
                                 (control == m_pageText) || (control == m_pagePanel);
    if (whiteBackground && m_whiteBrush != nullptr) {
        SetBkColor(hdc, kWhiteColor);
        SetTextColor(hdc, kTextColor);
        return reinterpret_cast<LRESULT>(m_whiteBrush);
    }
    return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
}

void MainWindow::OnPaint(HDC hdc) const noexcept {
    // 顶部工具条区域铺白底，并在底边绘制 1 像素分隔线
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

    // 状态栏：交给公共控件自行定位到父窗口底部并确定高度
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

    // 顶部工具条
    const int headerHeight = win32::ScaleDip(kHeaderHeightDip, dpi);
    m_headerRect = RECT{0, 0, clientWidth, headerHeight};

    if (m_headerTitle != nullptr) {
        MoveWindow(m_headerTitle,
                   win32::ScaleDip(kHeaderPaddingDip, dpi), 0,
                   win32::ScaleDip(kHeaderTitleWidthDip, dpi), headerHeight,
                   TRUE);
    }

    // 角色下拉框 + 标签：靠右排列并垂直居中
    const int headerPadding = win32::ScaleDip(kHeaderPaddingDip, dpi);
    const int comboWidth = win32::ScaleDip(kRoleComboWidthDip, dpi);
    int comboLeft = clientWidth - headerPadding - comboWidth;
    if (comboLeft < 0) {
        comboLeft = 0;
    }
    const int comboClosedHeight = win32::ScaleDip(kRoleComboClosedHeightDip, dpi);
    const int comboTop = (headerHeight - comboClosedHeight) / 2;
    if (m_roleCombo != nullptr) {
        MoveWindow(m_roleCombo, comboLeft, comboTop, comboWidth,
                   win32::ScaleDip(kRoleComboDropHeightDip, dpi), TRUE);
    }
    if (m_roleLabel != nullptr) {
        const int labelWidth = win32::ScaleDip(kRoleLabelWidthDip, dpi);
        int labelLeft = comboLeft - win32::ScaleDip(kHeaderGapDip, dpi) - labelWidth;
        if (labelLeft < 0) {
            labelLeft = 0;
        }
        MoveWindow(m_roleLabel, labelLeft, 0, labelWidth, headerHeight, TRUE);
    }

    // 内容区：左侧导航 + 右侧页面容器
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
    const int pageWidth = pageRight - pageLeft;

    if (m_pagePanel != nullptr) {
        MoveWindow(m_pagePanel, pageLeft, contentTop, pageWidth, contentHeight, TRUE);
    }
    if (m_pageText != nullptr) {
        const int padding = win32::ScaleDip(kPagePaddingDip, dpi);
        const int textWidth = (pageWidth - 2 * padding > 0) ? (pageWidth - 2 * padding) : 0;
        const int textHeight = (contentHeight - 2 * padding > 0) ? (contentHeight - 2 * padding) : 0;
        MoveWindow(m_pageText, pageLeft + padding, contentTop + padding,
                   textWidth, textHeight, TRUE);
    }

    // 顶栏白底与分隔线随宽度变化，重绘该区域（子控件区域由 WS_CLIPCHILDREN 排除）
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
    win32::SetControlFont(m_roleLabel, m_uiFont);
    win32::SetControlFont(m_roleCombo, m_uiFont);
    win32::SetControlFont(m_nav, m_uiFont);
    win32::SetControlFont(m_pagePanel, m_uiFont);
    win32::SetControlFont(m_pageText, m_uiFont);
    win32::SetControlFont(m_status, m_uiFont);
}

void MainWindow::SelectPage(int index) {
    if (index < 0 || index >= static_cast<int>(NavPage::Count)) {
        return;
    }

    m_currentPage = static_cast<NavPage>(index);
    if (SendMessageW(m_nav, LB_GETCURSEL, 0, 0) != static_cast<LRESULT>(index)) {
        SendMessageW(m_nav, LB_SETCURSEL, static_cast<WPARAM>(index), 0);
    }
    RefreshPageText();
    UpdateStatusBar();
}

void MainWindow::SyncRoleFromCombo() {
    const LRESULT selected = SendMessageW(m_roleCombo, CB_GETCURSEL, 0, 0);
    if (selected >= 0 && selected < static_cast<LRESULT>(UserRole::Count)) {
        m_currentRole = static_cast<UserRole>(selected);
    }
}

void MainWindow::RefreshPageText() {
    if (m_pageText == nullptr) {
        return;
    }
    const std::wstring text = BuildPageText(m_currentPage, m_currentRole);
    SetWindowTextW(m_pageText, text.c_str());
}

void MainWindow::UpdateStatusBar() {
    if (m_status == nullptr) {
        return;
    }
    std::wstring text = L"就绪  |  当前角色：";
    text += RoleName(m_currentRole);
    text += L"  |  当前页面：";
    text += PageAt(m_currentPage).title;
    SendMessageW(m_status, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

}  // namespace payroll::ui
