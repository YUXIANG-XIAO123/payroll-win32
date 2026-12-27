// PayrollWin32 · 程序入口
//
// 纯 Win32 API（wWinMain + 消息循环），Unicode，不依赖 MFC / ATL。
// 启动流程：初始化公共控件 → 打开/初始化 %LOCALAPPDATA%\PayrollWin32\payroll.db →
//           补齐默认账号 → 登录窗口 → 主窗口；主窗口切换账号后回到登录窗口。
#include "main_window.h"
#include "login_window.h"

#include "app/services.h"
#include "data/database.h"
#include "ui_common.h"

#include <commctrl.h>

#include <string>

namespace {

constexpr wchar_t kAppTitle[] = L"员工薪酬管理系统";

std::wstring GetDbPath() {
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return L"payroll.db";
    }
    return std::wstring(buffer, length) + L"\\PayrollWin32\\payroll.db";
}

void ShowFatal(const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), kAppTitle, MB_OK | MB_ICONERROR);
}

}  // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int showCmd) {
    // 清单已声明 PerMonitorV2；此处作为未嵌入清单时的兜底。
    (void)SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    INITCOMMONCONTROLSEX commonControls{};
    commonControls.dwSize = sizeof(commonControls);
    commonControls.dwICC = ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES;
    if (InitCommonControlsEx(&commonControls) == FALSE) {
        OutputDebugStringW(L"[PayrollWin32] InitCommonControlsEx returned FALSE, continuing\n");
    }

    const std::wstring dbPathWide = GetDbPath();
    const std::string dbPathUtf8 = payroll::ui::WideToUtf8(dbPathWide);
    payroll::data::Database db;
    std::string dbError;
    if (!db.open(dbPathUtf8, dbError) || !db.initialize(dbError)) {
        ShowFatal(L"打开数据库失败：\n" + dbPathWide + L"\n" + payroll::ui::Utf8ToWide(dbError));
        return 1;
    }

    payroll::app::AuthService auth(db);
    std::string authError;
    if (!auth.ensureDefaultAccounts(authError)) {
        ShowFatal(L"初始化默认账号失败：\n" + payroll::ui::Utf8ToWide(authError));
        return 1;
    }

    int exitCode = 0;
    for (;;) {
        payroll::ui::LoginWindow login(db);
        payroll::ui::LoginSession session;
        if (!login.ShowModal(session)) {
            break; // 用户关闭登录窗口 / 点击退出
        }

        payroll::ui::MainWindow mainWindow(db, session);
        if (!mainWindow.Create(instance, showCmd)) {
            ShowFatal(L"创建主窗口失败，程序无法启动。");
            return 1;
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (msg.message != WM_QUIT) {
            break;
        }
        exitCode = static_cast<int>(msg.wParam);
        if (!mainWindow.SwitchRequested()) {
            break; // 正常关闭主窗口
        }
        // 切换账号：销毁主窗口后回到登录窗口重新登录
    }
    return exitCode;
}
