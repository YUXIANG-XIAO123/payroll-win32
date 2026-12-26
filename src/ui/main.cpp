// PayrollWin32 · 程序入口
//
// 纯 Win32 API（wWinMain + 消息循环），Unicode，不依赖 MFC / ATL。
// 应用清单（Common Controls v6 + PerMonitorV2 DPI）由 res/app.rc 嵌入。

#include "main_window.h"

#include <commctrl.h>

namespace {

constexpr wchar_t kAppTitle[] = L"员工薪酬管理系统";

}  // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int showCmd) {
    // 清单已声明 PerMonitorV2；此处作为未嵌入清单时的兜底。
    // 若进程已由清单设置 DPI 感知，本次调用按文档返回失败（无副作用），故忽略返回值。
    (void)SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // 初始化公共控件（状态栏、列表视图）；Common Controls v6 由清单启用。
    // 清单生效时系统已加载 ComCtl32 v6，个别环境下该调用仍可能返回 FALSE，
    // 此时控件类通常已经可用，因此不再把它当作致命错误，交给后续窗口创建结果判断。
    INITCOMMONCONTROLSEX commonControls{};
    commonControls.dwSize = sizeof(commonControls);
    commonControls.dwICC = ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES;
    if (InitCommonControlsEx(&commonControls) == FALSE) {
        OutputDebugStringW(L"[PayrollWin32] InitCommonControlsEx returned FALSE, continuing\n");
    }

    payroll::ui::MainWindow mainWindow;
    if (!mainWindow.Create(instance, showCmd)) {
        MessageBoxW(nullptr, L"创建主窗口失败，程序无法启动。", kAppTitle,
                    MB_OK | MB_ICONERROR);
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // 正常退出（WM_QUIT）返回退出码；GetMessageW 出错（-1）返回 1
    return (msg.message == WM_QUIT) ? static_cast<int>(msg.wParam) : 1;
}
