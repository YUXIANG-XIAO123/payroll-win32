// PayrollWin32 · 登录窗口实现（账号 + 密码；账号决定角色）
#include "login_window.h"

#include "app/services.h"
#include "ui_common.h"
#include "win32_util.h"

#include <commctrl.h>

#include <string>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollLoginWindow";
constexpr wchar_t kWindowTitle[] = L"登录 - 员工薪酬管理系统";

constexpr int kLoginUser = 2001;
constexpr int kLoginPass = 2002;
constexpr int kLoginOk = 2003;
constexpr int kLoginCancel = 2004;

constexpr int kWidthDip = 460;
constexpr int kHeightDip = 286;
constexpr int kMarginDip = 28;

constexpr COLORREF kWhite = RGB(255, 255, 255);
constexpr COLORREF kDark = RGB(32, 32, 32);
constexpr COLORREF kMuted = RGB(110, 110, 110);

HMENU ToId(int id) noexcept {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

}  // namespace

LoginWindow::LoginWindow(data::Database& db) noexcept : m_db(db) {}

LoginWindow::~LoginWindow() noexcept {
    if (m_uiFont != nullptr) {
        DeleteObject(m_uiFont);
        m_uiFont = nullptr;
    }
    if (m_titleFont != nullptr) {
        DeleteObject(m_titleFont);
        m_titleFont = nullptr;
    }
    if (m_whiteBrush != nullptr) {
        DeleteObject(m_whiteBrush);
        m_whiteBrush = nullptr;
    }
}

bool LoginWindow::ShowModal(LoginSession& session) {
    if (!Create(GetModuleHandleW(nullptr))) {
        MessageBoxW(nullptr, L"无法创建登录窗口。", L"员工薪酬管理系统", MB_OK | MB_ICONERROR);
        return false;
    }

    m_running = true;
    m_success = false;
    ShowWindow(m_hwnd, SW_SHOW);
    UpdateWindow(m_hwnd);
    SetForegroundWindow(m_hwnd);
    SetFocus(m_userEdit);

    MSG msg{};
    while (m_running && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(m_hwnd, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (m_hwnd != nullptr) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_success) {
        session = m_session;
    }
    return m_success;
}

bool LoginWindow::Create(HINSTANCE instance) {
    m_instance = instance;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &LoginWindow::StaticWndProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kClassName;
    wc.hIconSm = LoadIconW(nullptr, IDI_APPLICATION);
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const UINT dpi = win32::GetSystemDpi();
    m_dpi = dpi;
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT rect{0, 0, win32::ScaleDip(kWidthDip, dpi), win32::ScaleDip(kHeightDip, dpi)};
    AdjustWindowRectExForDpi(&rect, style, FALSE, WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, dpi);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const int screenH = GetSystemMetrics(SM_CYSCREEN);
    const int x = (screenW - width) / 2;
    const int y = (screenH - height) / 2;
    if (x < 0) {
        return false;
    }

    m_hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kClassName, kWindowTitle, style,
                             x < 0 ? 0 : x, y < 0 ? 0 : y, width, height,
                             nullptr, nullptr, instance, this);
    return m_hwnd != nullptr;
}

bool LoginWindow::OnCreate() {
    m_dpi = win32::GetWindowDpi(m_hwnd);
    m_whiteBrush = CreateSolidBrush(kWhite);
    m_uiFont = win32::CreateUiFont(m_dpi);
    m_titleFont = win32::CreateTitleFont(m_dpi);
    if (m_whiteBrush == nullptr || m_uiFont == nullptr || m_titleFont == nullptr) {
        return false;
    }

    const DWORD staticStyle = WS_CHILD | WS_VISIBLE | SS_NOPREFIX;
    m_title = CreateWindowExW(0, L"STATIC", L"员工薪酬管理系统", staticStyle | SS_CENTER,
                              0, 0, 0, 0, m_hwnd, nullptr, m_instance, nullptr);
    m_subtitle = CreateWindowExW(0, L"STATIC", L"请使用账号登录，系统按账号自动切换角色身份", staticStyle | SS_CENTER,
                                 0, 0, 0, 0, m_hwnd, nullptr, m_instance, nullptr);

    m_userLabel = CreateWindowExW(0, L"STATIC", L"账号：", staticStyle | SS_LEFT | SS_CENTERIMAGE,
                                  0, 0, 0, 0, m_hwnd, nullptr, m_instance, nullptr);
    m_userEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                 0, 0, 0, 0, m_hwnd, ToId(kLoginUser), m_instance, nullptr);
    m_passLabel = CreateWindowExW(0, L"STATIC", L"密码：", staticStyle | SS_LEFT | SS_CENTERIMAGE,
                                  0, 0, 0, 0, m_hwnd, nullptr, m_instance, nullptr);
    m_passEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL,
                                 0, 0, 0, 0, m_hwnd, ToId(kLoginPass), m_instance, nullptr);
    m_loginButton = CreateWindowExW(0, L"BUTTON", L"登录",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                    0, 0, 0, 0, m_hwnd, ToId(kLoginOk), m_instance, nullptr);
    m_cancelButton = CreateWindowExW(0, L"BUTTON", L"退出",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     0, 0, 0, 0, m_hwnd, ToId(kLoginCancel), m_instance, nullptr);
    m_hint = CreateWindowExW(0, L"STATIC",
                             L"演示账号：admin / admin123（管理员）\r\n"
                             L"　　　　　clerk / clerk123（录入员）\r\n"
                             L"　　　　　employee / employee123（员工）",
                             staticStyle | SS_LEFT, 0, 0, 0, 0, m_hwnd, nullptr, m_instance, nullptr);
    if (!m_title || !m_subtitle || !m_userLabel || !m_userEdit || !m_passLabel || !m_passEdit ||
        !m_loginButton || !m_cancelButton || !m_hint) {
        return false;
    }

    HWND controls[] = {m_title, m_subtitle, m_userLabel, m_userEdit, m_passLabel, m_passEdit,
                       m_loginButton, m_cancelButton, m_hint};
    for (HWND control : controls) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(m_uiFont), MAKELPARAM(TRUE, 0));
    }
    SendMessageW(m_title, WM_SETFONT, reinterpret_cast<WPARAM>(m_titleFont), MAKELPARAM(TRUE, 0));

    Layout();
    return true;
}

void LoginWindow::Layout() {
    if (m_hwnd == nullptr) {
        return;
    }
    RECT client{};
    if (GetClientRect(m_hwnd, &client) == FALSE) {
        return;
    }
    const int width = client.right - client.left;
    const UINT dpi = (m_dpi != 0) ? m_dpi : 96;
    const int margin = win32::ScaleDip(kMarginDip, dpi);
    const int innerW = width - 2 * margin;
    int y = win32::ScaleDip(16, dpi);

    MoveWindow(m_title, margin, y, innerW, win32::ScaleDip(34, dpi), TRUE);
    y += win32::ScaleDip(36, dpi);
    MoveWindow(m_subtitle, margin, y, innerW, win32::ScaleDip(22, dpi), TRUE);
    y += win32::ScaleDip(30, dpi);

    const int labelW = win32::ScaleDip(60, dpi);
    const int rowH = win32::ScaleDip(26, dpi);
    const int fieldH = win32::ScaleDip(24, dpi);
    const int fieldX = margin + labelW + win32::ScaleDip(8, dpi);
    const int fieldW = width - margin - fieldX;

    MoveWindow(m_userLabel, margin, y, labelW, rowH, TRUE);
    MoveWindow(m_userEdit, fieldX, y + win32::ScaleDip(1, dpi), fieldW, fieldH, TRUE);
    y += win32::ScaleDip(38, dpi);
    MoveWindow(m_passLabel, margin, y, labelW, rowH, TRUE);
    MoveWindow(m_passEdit, fieldX, y + win32::ScaleDip(1, dpi), fieldW, fieldH, TRUE);
    y += win32::ScaleDip(40, dpi);

    const int btnW = win32::ScaleDip(92, dpi);
    const int btnH = win32::ScaleDip(30, dpi);
    const int btnGap = win32::ScaleDip(10, dpi);
    const int rightX = width - margin - btnW;
    MoveWindow(m_cancelButton, rightX, y, btnW, btnH, TRUE);
    MoveWindow(m_loginButton, rightX - btnGap - btnW, y, btnW, btnH, TRUE);
    y += win32::ScaleDip(42, dpi);

    MoveWindow(m_hint, margin, y, innerW, win32::ScaleDip(60, dpi), TRUE);
}

LRESULT CALLBACK LoginWindow::StaticWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    LoginWindow* self = reinterpret_cast<LoginWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<LoginWindow*>(createStruct->lpCreateParams);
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

LRESULT LoginWindow::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        return OnCreate() ? 0 : -1;

    case WM_CLOSE:
        CloseModal(false);
        return 0;

    case WM_DESTROY:
        m_running = false;
        return 0;

    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        m_hwnd = nullptr;
        return DefWindowProcW(hwnd, message, wParam, lParam);

    case WM_COMMAND:
        OnCommand(static_cast<int>(LOWORD(wParam)), static_cast<int>(HIWORD(wParam)));
        return 0;

    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkColor(hdc, kWhite);
        SetTextColor(hdc, kDark);
        if (m_whiteBrush != nullptr) {
            return reinterpret_cast<LRESULT>(m_whiteBrush);
        }
        break;
    }

    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void LoginWindow::OnCommand(int id, int code) {
    if (code != BN_CLICKED) {
        return;
    }
    if (id == kLoginOk) {
        OnLogin();
    } else if (id == kLoginCancel) {
        CloseModal(false);
    }
}

void LoginWindow::OnLogin() {
    const std::string username = GetControlTextUtf8(m_userEdit);
    const std::string password = GetControlTextUtf8(m_passEdit);
    app::AuthService auth(m_db);
    const app::LoginResult result = auth.login(username, password);
    if (!result.ok) {
        const std::wstring text = Utf8ToWide(result.message.empty() ? "登录失败" : result.message);
        MessageBoxW(m_hwnd, text.c_str(), L"登录失败", MB_OK | MB_ICONWARNING);
        SetFocus(m_passEdit);
        SendMessageW(m_passEdit, EM_SETSEL, 0, -1);
        return;
    }
    m_session.username = result.username;
    m_session.displayName = result.displayName;
    m_session.role = result.role;
    m_session.employeeId = result.employeeId;
    m_session.roleEnum = RoleFromCode(result.role);
    CloseModal(true);
}

void LoginWindow::CloseModal(bool success) {
    m_success = success;
    m_running = false;
}

}  // namespace payroll::ui
