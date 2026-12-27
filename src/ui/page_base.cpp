// PayrollWin32 · 业务页面基类实现
#include "page_base.h"

#include "ui_common.h"
#include "win32_util.h"

namespace payroll::ui {

PageBase::~PageBase() {
    if (m_font != nullptr) {
        DeleteObject(m_font);
        m_font = nullptr;
    }
}

bool PageBase::Create(HWND parent, HINSTANCE instance, data::Database& db, UserRole role,
                      const std::string& employeeId, UINT dpi) {
    m_instance = instance;
    m_db = &db;
    m_role = role;
    m_employeeId = employeeId;
    m_dpi = (dpi != 0) ? dpi : 96;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &PageBase::StaticWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = ClassName();

    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    m_font = win32::CreateUiFont(m_dpi);
    m_hwnd = CreateWindowExW(0, ClassName(), L"", WS_CHILD | WS_CLIPCHILDREN,
                             0, 0, 0, 0, parent, nullptr, instance, this);
    if (m_hwnd == nullptr) {
        return false;
    }
    if (!OnCreate()) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
        return false;
    }
    return true;
}

void PageBase::SetVisible(bool visible) noexcept {
    if (m_hwnd == nullptr) {
        return;
    }
    if (m_visible != visible) {
        ShowWindow(m_hwnd, visible ? SW_SHOW : SW_HIDE);
        m_visible = visible;
    }
}

void PageBase::SetRect(const RECT& area) noexcept {
    if (m_hwnd == nullptr) {
        return;
    }
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    MoveWindow(m_hwnd, area.left, area.top, width, height, TRUE);
    if (width > 0 && height > 0) {
        const RECT client{0, 0, width, height};
        OnLayout(client);
    }
}

void PageBase::SetRole(UserRole role) {
    m_role = role;
    if (m_hwnd != nullptr) {
        OnRoleChanged();
    }
}

void PageBase::RefreshPage() {
    if (m_hwnd != nullptr && m_visible) {
        OnRefresh();
    }
}

int PageBase::Dip(int value) const noexcept {
    return win32::ScaleDip(value, m_dpi);
}

void PageBase::ApplyFont(HWND control) const {
    win32::SetControlFont(control, m_font);
}

void PageBase::ShowError(const std::string& message) const {
    const std::wstring text = Utf8ToWide(message);
    MessageBoxW(m_hwnd, text.c_str(), L"员工薪酬管理系统", MB_OK | MB_ICONWARNING);
}

void PageBase::ShowInfo(const std::string& message) const {
    const std::wstring text = Utf8ToWide(message);
    MessageBoxW(m_hwnd, text.c_str(), L"员工薪酬管理系统", MB_OK | MB_ICONINFORMATION);
}

bool PageBase::Confirm(const std::string& message) const {
    const std::wstring text = Utf8ToWide(message);
    return MessageBoxW(m_hwnd, text.c_str(), L"请确认", MB_YESNO | MB_ICONQUESTION) == IDYES;
}

LRESULT CALLBACK PageBase::StaticWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    PageBase* self = reinterpret_cast<PageBase*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<PageBase*>(createStruct->lpCreateParams);
        if (self != nullptr) {
            self->m_hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
    }
    if (self == nullptr) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    return self->WndProc(hwnd, message, wParam, lParam);
}

LRESULT PageBase::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_COMMAND:
        if (OnCommand(static_cast<int>(LOWORD(wParam)), static_cast<int>(HIWORD(wParam)))) {
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);

    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lParam);
        if (header != nullptr && OnNotify(header)) {
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        m_hwnd = nullptr;
        return DefWindowProcW(hwnd, message, wParam, lParam);

    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

}  // namespace payroll::ui
