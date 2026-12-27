// PayrollWin32 · 界面层公共辅助（UTF-8/UTF-16 转换、控件文本、ListView）
#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <vector>

namespace payroll::ui {

// ---- 编码转换（界面统一用 UTF-16，业务层用 UTF-8 的 std::string）----
std::wstring Utf8ToWide(const std::string& text);
std::string WideToUtf8(const std::wstring& text);

// ---- 控件文本 ----
std::string GetControlTextUtf8(HWND control);
void SetControlTextUtf8(HWND control, const std::string& text);

// ---- 列表视图（ListView）----
// 初始化报表模式 + 整行选中/网格线；可重复调用。
void InitReportListView(HWND list);
// 追加一列（宽度单位：DIP，内部按 dpi 换算像素）。
void AddListViewColumn(HWND list, int index, const wchar_t* title, int widthDip, UINT dpi);
// 清空所有行。
void ClearListView(HWND list);
// 追加一行，columns 为各列文本；data 会存到行的 lParam。
// 返回新行索引，失败返回 -1。
int AppendListViewRow(HWND list, const std::vector<std::wstring>& columns, LPARAM data = 0);
// 当前选中行索引（无选中返回 -1）。
int GetSelectedListViewRow(HWND list);
// 选中指定行（-1 取消选中）。
void SelectListViewRow(HWND list, int row);

}  // namespace payroll::ui
