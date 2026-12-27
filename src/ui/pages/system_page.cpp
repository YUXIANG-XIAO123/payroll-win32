// PayrollWin32 · 系统管理页面实现（管理员专用）
//
// 上半部分：数据库信息（当前数据库文件路径 + 手动备份按钮）；
// 下半部分：最近操作审计日志（时间 / 角色 / 动作 / 详情，最多 200 条）。
// 仅管理员可进入本页；不按角色灰显控件。
#include "pages/system_page.h"

#include "data/repositories.h"
#include "ui_common.h"

#include <windows.h>
#include <commdlg.h>

#include <cstddef>
#include <string>
#include <vector>

#pragma comment(lib, "comdlg32.lib")

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollSystemPage";

// 控件 ID（1600–1609，仅本页面窗口内有效）
constexpr int kIdTitle = 1601;         // 页面标题 STATIC
constexpr int kIdDesc = 1602;          // 页面说明 STATIC
constexpr int kIdDbGroup = 1603;       // 「数据库信息」分组框
constexpr int kIdDbPath = 1604;        // 当前数据库文件路径 STATIC
constexpr int kIdBackupButton = 1605;  // 「立即备份数据库...」按钮
constexpr int kIdLogTitle = 1606;      // 「最近操作日志」STATIC
constexpr int kIdRefreshButton = 1607; // 「刷新日志」按钮
constexpr int kIdLogHint = 1608;       // 日志条数 / 读取失败提示 STATIC
constexpr int kIdLogList = 1609;       // 审计日志 ListView

// 布局尺寸（DIP，最小内容区约 836x560）
constexpr int kMarginDip = 16;
constexpr int kTitleTopDip = 10;
constexpr int kTitleHeightDip = 26;
constexpr int kDescTopDip = 38;
constexpr int kDescHeightDip = 20;

// 数据库信息分组：标题行 + 路径行 + 备份按钮行
constexpr int kDbGroupTopDip = 62;
constexpr int kDbGroupHeaderDip = 26;
constexpr int kDbGroupPadDip = 12;
constexpr int kDbPathHeightDip = 20;
constexpr int kDbButtonGapDip = 4;
constexpr int kDbButtonHeightDip = 28;
constexpr int kDbBottomPadDip = 10;
constexpr int kDbGroupHeightDip =
    kDbGroupHeaderDip + kDbPathHeightDip + kDbButtonGapDip + kDbButtonHeightDip + kDbBottomPadDip;
constexpr int kBackupButtonWidthDip = 160;

// 审计日志区：工具行 + 列表填充剩余高度
constexpr int kAuditGapDip = 12;
constexpr int kToolRowHeightDip = 30;
constexpr int kLogTitleWidthDip = 120;
constexpr int kRefreshButtonWidthDip = 88;
constexpr int kToolRowInnerGapDip = 10;
constexpr int kListGapDip = 6;

// 审计日志列宽（DIP）
constexpr int kTimeColumnWidthDip = 150;
constexpr int kRoleColumnWidthDip = 70;
constexpr int kActionColumnWidthDip = 140;
constexpr int kDetailColumnInitWidthDip = 220;
constexpr int kDetailColumnMinWidthDip = 160;
constexpr int kScrollReserveDip = 22; // 为竖向滚动条预留宽度

// 数据限制
constexpr int kAuditLimit = 200;      // 最多显示最近 200 条
constexpr int kDetailMaxChars = 120;  // 详情列截断阈值（UTF-16 码元，含省略号）
constexpr int kDbPathMaxChars = 88;   // 数据库路径中间省略阈值

HMENU ToMenuId(int id) {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

HWND NewStatic(HWND parent, HINSTANCE instance, int id, const wchar_t* text, DWORD extraStyle) {
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extraStyle,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewButton(HWND parent, HINSTANCE instance, int id, const wchar_t* text) {
    return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewList(HWND parent, HINSTANCE instance, int id) {
    return CreateWindowExW(0, WC_LISTVIEWW, L"",
                           WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | WS_BORDER |
                               LVS_SHOWSELALWAYS,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

// 追加两位十进制数字（用于时间戳文件名）。
void AppendTwoDigits(std::wstring& out, int value) {
    out += static_cast<wchar_t>(L'0' + (value / 10) % 10);
    out += static_cast<wchar_t>(L'0' + value % 10);
}

// 默认备份文件名：payroll-backup-YYYYMMDD-HHMMSS.db（本地时间）。
std::wstring BackupDefaultFileName() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::wstring name = L"payroll-backup-";
    name += std::to_wstring(static_cast<unsigned int>(now.wYear));
    AppendTwoDigits(name, static_cast<int>(now.wMonth));
    AppendTwoDigits(name, static_cast<int>(now.wDay));
    name += L"-";
    AppendTwoDigits(name, static_cast<int>(now.wHour));
    AppendTwoDigits(name, static_cast<int>(now.wMinute));
    AppendTwoDigits(name, static_cast<int>(now.wSecond));
    name += L".db";
    return name;
}

// 超长文本中间省略：保留头尾，中间插入 " ... "，结果不超过 maxChars 个码元。
std::wstring MiddleEllipsis(const std::wstring& text, std::size_t maxChars) {
    const std::wstring marker = L" ... ";
    if (text.size() <= maxChars || maxChars <= marker.size() + 2) {
        return text;
    }
    const std::size_t keep = maxChars - marker.size();
    std::size_t head = keep / 2;
    if (head > 0 && text[head - 1] >= 0xD800 && text[head - 1] <= 0xDBFF) {
        --head; // 避免在高代理项后截断
    }
    std::size_t tailStart = text.size() - (keep - head);
    if (tailStart < text.size() && text[tailStart] >= 0xDC00 && text[tailStart] <= 0xDFFF) {
        ++tailStart; // 避免从低代理项开始截取
    }
    return text.substr(0, head) + marker + text.substr(tailStart);
}

// 审计日志角色码 → 中文显示名；未知角色原样显示。
std::wstring RoleTextForAudit(const std::string& roleCode) {
    if (roleCode == "admin") {
        return L"管理员";
    }
    if (roleCode == "clerk") {
        return L"录入员";
    }
    if (roleCode == "employee") {
        return L"员工";
    }
    if (roleCode == "system") {
        return L"系统";
    }
    return Utf8ToWide(roleCode);
}

// 列表单元格为单行显示：把换行/制表/控制字符替换为空格。
std::wstring ToSingleLine(const std::string& utf8) {
    std::wstring wide = Utf8ToWide(utf8);
    for (wchar_t& ch : wide) {
        if (ch < 0x20 || ch == 0x7F) {
            ch = L' ';
        }
    }
    return wide;
}

// 详情列：单行化并截断到 maxChars 个码元（含末尾省略号）。
std::wstring ClampDetail(const std::string& utf8, std::size_t maxChars) {
    std::wstring wide = ToSingleLine(utf8);
    if (wide.size() <= maxChars) {
        return wide;
    }
    std::size_t keep = maxChars > 0 ? maxChars - 1 : 0;
    if (keep > 0 && wide[keep - 1] >= 0xD800 && wide[keep - 1] <= 0xDBFF) {
        --keep; // 避免截断代理对
    }
    wide.resize(keep);
    wide += L'…';
    return wide;
}

} // namespace

const wchar_t* SystemPage::ClassName() const {
    return kClassName;
}

bool SystemPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);

    // ---- 顶部：标题 + 说明 ----
    m_title = NewStatic(parent, instance, kIdTitle, L"系统管理", SS_LEFT | SS_CENTERIMAGE);
    m_desc = NewStatic(parent, instance, kIdDesc, L"数据库备份与操作审计（仅管理员可见）",
                       SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);

    // ---- 数据库信息区 ----
    m_dbGroup = CreateWindowExW(0, L"BUTTON", L"数据库信息", WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                                0, 0, 0, 0, parent, ToMenuId(kIdDbGroup), instance, nullptr);
    m_dbPath = NewStatic(parent, instance, kIdDbPath, L"数据库文件：—",
                         SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
    m_backupButton = NewButton(parent, instance, kIdBackupButton, L"立即备份数据库...");

    // ---- 审计日志区 ----
    m_logTitle = NewStatic(parent, instance, kIdLogTitle, L"最近操作日志", SS_LEFT | SS_CENTERIMAGE);
    m_refreshButton = NewButton(parent, instance, kIdRefreshButton, L"刷新日志");
    m_logHint = NewStatic(parent, instance, kIdLogHint, L"最多显示最近 200 条",
                          SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
    m_logList = NewList(parent, instance, kIdLogList);

    if (m_title == nullptr || m_desc == nullptr || m_dbGroup == nullptr || m_dbPath == nullptr ||
        m_backupButton == nullptr || m_logTitle == nullptr || m_refreshButton == nullptr ||
        m_logHint == nullptr || m_logList == nullptr) {
        return false;
    }

    InitReportListView(m_logList);
    AddListViewColumn(m_logList, 0, L"时间", kTimeColumnWidthDip, dpi());
    AddListViewColumn(m_logList, 1, L"角色", kRoleColumnWidthDip, dpi());
    AddListViewColumn(m_logList, 2, L"动作", kActionColumnWidthDip, dpi());
    AddListViewColumn(m_logList, 3, L"详情", kDetailColumnInitWidthDip, dpi());

    HWND controls[] = {
        m_title,    m_desc,      m_dbGroup, m_dbPath,    m_backupButton,
        m_logTitle, m_refreshButton, m_logHint, m_logList,
    };
    for (HWND control : controls) {
        ApplyFont(control);
    }

    UpdateDatabasePath();
    ReloadAuditLog();
    return true;
}

void SystemPage::OnLayout(const RECT& client) {
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    auto place = [](HWND control, int cx, int cy, int cw, int ch) {
        if (control != nullptr) {
            MoveWindow(control, cx, cy, cw > 0 ? cw : 0, ch > 0 ? ch : 0, TRUE);
        }
    };

    const int margin = Dip(kMarginDip);
    int contentW = width - 2 * margin;
    if (contentW < 0) {
        contentW = 0;
    }
    const int contentRight = margin + contentW;

    // 顶部：标题 + 说明
    place(m_title, margin, Dip(kTitleTopDip), contentW, Dip(kTitleHeightDip));
    place(m_desc, margin, Dip(kDescTopDip), contentW, Dip(kDescHeightDip));

    // 数据库信息分组框
    const int dbTop = Dip(kDbGroupTopDip);
    const int dbH = Dip(kDbGroupHeightDip);
    place(m_dbGroup, margin, dbTop, contentW, dbH);

    const int groupPad = Dip(kDbGroupPadDip);
    int innerW = contentW - 2 * groupPad;
    if (innerW < 0) {
        innerW = 0;
    }
    const int dbInnerX = margin + groupPad;
    const int pathTop = dbTop + Dip(kDbGroupHeaderDip);
    place(m_dbPath, dbInnerX, pathTop, innerW, Dip(kDbPathHeightDip));

    const int backupTop = pathTop + Dip(kDbPathHeightDip) + Dip(kDbButtonGapDip);
    int backupW = Dip(kBackupButtonWidthDip);
    if (backupW > innerW) {
        backupW = innerW;
    }
    place(m_backupButton, dbInnerX, backupTop, backupW, Dip(kDbButtonHeightDip));

    // 审计日志区：工具行（标题 + 刷新按钮 + 提示）与列表
    const int auditTop = dbTop + dbH + Dip(kAuditGapDip);
    const int toolH = Dip(kToolRowHeightDip);

    const int logTitleW = Dip(kLogTitleWidthDip);
    place(m_logTitle, margin, auditTop, logTitleW, toolH);

    int refreshX = margin + logTitleW + Dip(kToolRowInnerGapDip);
    if (refreshX > contentRight) {
        refreshX = contentRight;
    }
    int refreshW = Dip(kRefreshButtonWidthDip);
    if (refreshX + refreshW > contentRight) {
        refreshW = contentRight - refreshX;
    }
    place(m_refreshButton, refreshX, auditTop, refreshW, toolH);

    int hintX = refreshX + (refreshW > 0 ? refreshW : 0) + Dip(kToolRowInnerGapDip);
    if (hintX > contentRight) {
        hintX = contentRight;
    }
    const int hintW = contentRight - hintX;
    place(m_logHint, hintX, auditTop, hintW, toolH);

    // 列表占剩余高度
    const int listTop = auditTop + toolH + Dip(kListGapDip);
    int listH = height - margin - listTop;
    if (listH < 0) {
        listH = 0;
    }
    place(m_logList, margin, listTop, contentW, listH);

    // 「详情」列自适应剩余宽度（预留滚动条空间）
    if (m_logList != nullptr) {
        const int fixedColumnsW =
            Dip(kTimeColumnWidthDip) + Dip(kRoleColumnWidthDip) + Dip(kActionColumnWidthDip);
        int detailW = contentW - fixedColumnsW - Dip(kScrollReserveDip);
        const int minDetailW = Dip(kDetailColumnMinWidthDip);
        if (detailW < minDetailW) {
            detailW = minDetailW;
        }
        ListView_SetColumnWidth(m_logList, 3, detailW);
    }
}

void SystemPage::OnRefresh() {
    UpdateDatabasePath();
    ReloadAuditLog();
}

void SystemPage::OnRoleChanged() {
    // 本页仅管理员可进入，不依赖角色灰显/启用控件。
}

void SystemPage::UpdateDatabasePath() {
    if (m_dbPath == nullptr) {
        return;
    }
    const std::wstring fullPath = Utf8ToWide(db().path());
    const std::wstring display = MiddleEllipsis(fullPath, static_cast<std::size_t>(kDbPathMaxChars));
    const std::wstring text = L"数据库文件：" + display;
    SetWindowTextW(m_dbPath, text.c_str());
}

void SystemPage::ReloadAuditLog() {
    if (m_logList == nullptr || m_logHint == nullptr) {
        return;
    }

    std::string error;
    data::AuditRepository repo(db());
    const std::vector<data::AuditEntry> entries = repo.listRecent(kAuditLimit, error);

    SendMessageW(m_logList, WM_SETREDRAW, FALSE, 0);
    ClearListView(m_logList);

    if (!error.empty()) {
        SendMessageW(m_logList, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(m_logList, nullptr, TRUE);
        // 页面内提示，不弹窗打断；完整错误带到提示行（过长由 STATIC 省略显示）
        SetControlTextUtf8(m_logHint, "读取审计日志失败：" + error);
        return;
    }

    for (const data::AuditEntry& entry : entries) {
        AppendListViewRow(m_logList,
                          {ToSingleLine(entry.at), RoleTextForAudit(entry.actorRole),
                           ToSingleLine(entry.action),
                           ClampDetail(entry.detail, static_cast<std::size_t>(kDetailMaxChars))},
                          0);
    }

    SendMessageW(m_logList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(m_logList, nullptr, TRUE);

    SetControlTextUtf8(m_logHint, "共 " + std::to_string(entries.size()) + " 条（最多显示最近 " +
                                     std::to_string(kAuditLimit) + " 条）");
}

void SystemPage::BackupDatabase() {
    const HWND owner = Handle();
    if (owner == nullptr) {
        return;
    }

    constexpr DWORD kPathCapacity = 1024;
    wchar_t fileBuffer[kPathCapacity] = {};
    const std::wstring defaultName = BackupDefaultFileName();
    std::size_t copyLen = defaultName.size();
    if (copyLen > static_cast<std::size_t>(kPathCapacity - 1)) {
        copyLen = static_cast<std::size_t>(kPathCapacity - 1);
    }
    for (std::size_t i = 0; i < copyLen; ++i) {
        fileBuffer[i] = defaultName[i];
    }
    fileBuffer[copyLen] = L'\0';

    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"SQLite 数据库 (*.db)\0*.db\0所有文件 (*.*)\0*.*\0";
    dialog.lpstrFile = fileBuffer;
    dialog.nMaxFile = kPathCapacity;
    dialog.lpstrTitle = L"备份数据库到";
    dialog.lpstrDefExt = L"db";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

    if (GetSaveFileNameW(&dialog) == FALSE) {
        return; // 用户取消：不做任何修改
    }

    const std::string destination = WideToUtf8(std::wstring(fileBuffer));
    if (destination.empty()) {
        ShowError("备份失败：未选择有效的保存路径");
        return;
    }

    std::string error;
    if (!db().backupTo(destination, error)) {
        ShowError("备份失败：" + (error.empty() ? std::string("未知错误") : error));
        return;
    }

    // 仅生成备份副本，不切换或修改当前正在使用的数据库
    ShowInfo("数据库已备份到：\n" + destination);
}

bool SystemPage::OnCommand(int id, int code) {
    if (code != BN_CLICKED) {
        return false;
    }
    if (id == kIdBackupButton) {
        BackupDatabase();
        return true;
    }
    if (id == kIdRefreshButton) {
        ReloadAuditLog();
        return true;
    }
    return false;
}

} // namespace payroll::ui
