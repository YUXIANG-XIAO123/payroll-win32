#pragma once

// PayrollWin32 · Win32 界面公共辅助（DPI、字体、控件字体设置）
//
// 本头文件集中定义 Win32 目标版本与 UNICODE 宏，所有 UI 源文件应首先包含它
// （或包含间接引入它的头文件），确保全项目只使用 Unicode（W 后缀）API。
// 需要 Windows 10 1607+（GetDpiForWindow / AdjustWindowRectExForDpi）。

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>

namespace payroll::ui::win32 {

// 逻辑 DIP（96 DPI 下的像素）换算为当前 DPI 的物理像素（四舍五入）。
int ScaleDip(int dip, UINT dpi) noexcept;

// 主显示器（系统）DPI；获取失败时返回 96。
UINT GetSystemDpi() noexcept;

// 指定窗口所在显示器的 DPI；窗口无效时回退到系统 DPI。
UINT GetWindowDpi(HWND hwnd) noexcept;

// 依据系统 UI 字体（SPI_GETNONCLIENTMETRICS::lfMessageFont）创建适配目标 DPI 的界面字体。
// 调用方负责在不再使用时 DeleteObject。
HFONT CreateUiFont(UINT dpi) noexcept;

// 标题字体：与界面字体同字族，加粗并放大 5 磅（默认约 14pt）。
HFONT CreateTitleFont(UINT dpi) noexcept;

// 向控件发送 WM_SETFONT（立即重绘）；control 或 font 为空时不做任何事。
void SetControlFont(HWND control, HFONT font) noexcept;

}  // namespace payroll::ui::win32
