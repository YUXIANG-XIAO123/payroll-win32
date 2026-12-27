// PayrollWin32 · 界面层公共辅助实现
#include "ui_common.h"

#include "win32_util.h"

#include <algorithm>
#include <climits>

namespace payroll::ui {

std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) {
        return std::wstring();
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return std::wstring();
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) {
        return std::string();
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return std::string();
    }
    std::string text(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                        text.data(), length, nullptr, nullptr);
    return text;
}

std::string GetControlTextUtf8(HWND control) {
    if (control == nullptr) {
        return std::string();
    }
    const int length = GetWindowTextLengthW(control);
    if (length <= 0) {
        return std::string();
    }
    std::wstring wide(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(control, wide.data(), length + 1);
    if (copied <= 0) {
        return std::string();
    }
    wide.resize(static_cast<std::size_t>(copied));
    return WideToUtf8(wide);
}

void SetControlTextUtf8(HWND control, const std::string& text) {
    if (control == nullptr) {
        return;
    }
    const std::wstring wide = Utf8ToWide(text);
    SetWindowTextW(control, wide.c_str());
}

void InitReportListView(HWND list) {
    if (list == nullptr) {
        return;
    }
    const DWORD style = static_cast<DWORD>(ListView_GetExtendedListViewStyle(list));
    (void)ListView_SetExtendedListViewStyle(
        list, style | LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
}

void AddListViewColumn(HWND list, int index, const wchar_t* title, int widthDip, UINT dpi) {
    if (list == nullptr) {
        return;
    }
    LVCOLUMNW column{};
    column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    column.pszText = const_cast<wchar_t*>(title);
    column.cx = win32::ScaleDip(widthDip, dpi);
    column.iSubItem = index;
    (void)ListView_InsertColumn(list, index, &column);
}

void ClearListView(HWND list) {
    if (list == nullptr) {
        return;
    }
    (void)ListView_DeleteAllItems(list);
}

int AppendListViewRow(HWND list, const std::vector<std::wstring>& columns, LPARAM data) {
    if (list == nullptr || columns.empty()) {
        return -1;
    }
    const int row = ListView_GetItemCount(list);
    LVITEMW item{};
    item.mask = LVIF_TEXT | LVIF_PARAM;
    item.iItem = row;
    item.iSubItem = 0;
    item.pszText = const_cast<wchar_t*>(columns[0].c_str());
    item.lParam = data;
    const int inserted = ListView_InsertItem(list, &item);
    if (inserted < 0) {
        return -1;
    }
    for (int i = 1; i < static_cast<int>(columns.size()); ++i) {
        (void)ListView_SetItemText(list, inserted, i, const_cast<wchar_t*>(columns[static_cast<std::size_t>(i)].c_str()));
    }
    return inserted;
}

int GetSelectedListViewRow(HWND list) {
    if (list == nullptr) {
        return -1;
    }
    return ListView_GetNextItem(list, -1, LVNI_SELECTED);
}

void SelectListViewRow(HWND list, int row) {
    if (list == nullptr) {
        return;
    }
    (void)ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (row >= 0 && row < ListView_GetItemCount(list)) {
        (void)ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        (void)ListView_EnsureVisible(list, row, FALSE);
    }
}

}  // namespace payroll::ui
