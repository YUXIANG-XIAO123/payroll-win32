// PayrollWin32 · 考勤管理页面实现
//
// 交互约定：
//   - 顶部筛选：月份（YYYY-MM，可留空=全部月份）、员工工号（可空=全部员工）+「查询」；
//     统计行按当前查询结果统计各状态次数与迟到早退扣款次数；
//   - 列表只读展示日期/工号/姓名/状态/迟到时间/早退时间/备注，选中行载入右侧表单（编辑态）；
//   - 「保存」：新增态以表单工号+日期构造记录，编辑态保留原 id/employee_id/work_date 后调用
//     AttendanceService::save（同一员工同一天 upsert）；
//   - 「删除」：仅编辑态已存在记录可用，确认后 AttendanceService::remove；
//   - 「清空」：回到新增态（日期默认今天、状态默认正常）；
//   - 角色权限：管理员/录入员可筛选任意员工、保存/删除/清空（表单完整显示）；
//     员工模式隐藏工号筛选与整个录入/编辑表单（不置灰），只能按月份查询本人考勤并查看统计
//     （过滤条件强制为登录账号绑定的工号 employeeId()，列表占满整页宽度）。
#include "pages/attendance_page.h"

#include "app/services.h"
#include "ui_common.h"

#include <windows.h>
#include <commctrl.h>

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollAttendancePage";

// 控件 ID（1300–1325）
constexpr int kIdTitle = 1300;          // 页面标题 STATIC
constexpr int kIdDesc = 1301;           // 页面说明 STATIC
constexpr int kIdMonthLabel = 1302;     // 「月份：」STATIC
constexpr int kIdMonthEdit = 1303;      // 月份 EDIT（YYYY-MM，可空）
constexpr int kIdEmployeeLabel = 1304;  // 「工号：」STATIC
constexpr int kIdEmployeeEdit = 1305;   // 工号筛选 EDIT（可空）
constexpr int kIdBtnQuery = 1306;       // 「查询」按钮
constexpr int kIdStats = 1307;          // 统计信息 STATIC
constexpr int kIdList = 1308;           // 考勤列表 LISTVIEW
constexpr int kIdGroup = 1309;          // 表单分组框「考勤记录」
constexpr int kIdFormEmpLabel = 1310;   // 「员工工号：」STATIC
constexpr int kIdFormEmpEdit = 1311;    // 员工工号 EDIT
constexpr int kIdFormDateLabel = 1312;  // 「日期：」STATIC
constexpr int kIdFormDateEdit = 1313;   // 日期 EDIT（YYYY-MM-DD）
constexpr int kIdFormStatusLabel = 1314; // 「状态：」STATIC
constexpr int kIdFormStatusCombo = 1315; // 状态 COMBOBOX（0..5）
constexpr int kIdFormLateLabel = 1316;  // 「迟到开始：」STATIC
constexpr int kIdFormLateEdit = 1317;   // 迟到开始 EDIT（HH:MM，可空）
constexpr int kIdFormEarlyLabel = 1318; // 「早退结束：」STATIC
constexpr int kIdFormEarlyEdit = 1319;  // 早退结束 EDIT（HH:MM，可空）
constexpr int kIdFormNoteLabel = 1320;  // 「备注：」STATIC
constexpr int kIdFormNoteEdit = 1321;   // 备注 EDIT
constexpr int kIdBtnSave = 1322;        // 「保存」按钮
constexpr int kIdBtnDelete = 1323;      // 「删除」按钮
constexpr int kIdBtnClear = 1324;       // 「清空」按钮
constexpr int kIdHint = 1325;           // 表单区填写说明 STATIC

// 布局尺寸（DIP）
constexpr int kMarginDip = 14;
constexpr int kTopDip = 10;
constexpr int kTopRowHeightDip = 26;
constexpr int kTitleWidthDip = 80;
constexpr int kRowTop1Dip = 42;
constexpr int kRowHeightDip = 26;
constexpr int kStatsTopDip = 74;
constexpr int kStatsHeightDip = 22;
constexpr int kListTopDip = 104;
constexpr int kComboDropStatusDip = 180;
constexpr int kFormWidthDip = 280;
constexpr int kFormGapDip = 12;
constexpr int kFormPadDip = 12;
constexpr int kFormLabelWidthDip = 80;
constexpr int kFormHeaderDip = 26;
constexpr int kFormRowStepDip = 34;
constexpr int kFormFieldHeightDip = 26;
constexpr int kFormButtonWidthDip = 78;
constexpr int kFormButtonGapDip = 11;
constexpr int kFormButtonTopGapDip = 6;
constexpr int kFormHintGapDip = 10;
constexpr int kFormHintBottomDip = 10;
constexpr int kFormMinHeightDip = 240;
constexpr int kListFixedColumnsDip = 430; // 日期 84 + 工号 70 + 姓名 66 + 状态 78 + 迟到时间 66 + 早退时间 66
constexpr int kListNoteMinWidthDip = 70;
constexpr int kListNoteColumn = 6;

HWND CreateChild(HWND parent, const wchar_t* className, const wchar_t* text, DWORD style,
                 DWORD exStyle, int id) {
    return CreateWindowExW(exStyle, className, text, style, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

HWND MakeStatic(HWND parent, int id, const wchar_t* text) {
    return CreateChild(parent, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0, id);
}

HWND MakeEdit(HWND parent, int id) {
    return CreateChild(parent, L"EDIT", L"",
                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, id);
}

HWND MakeButton(HWND parent, int id, const wchar_t* text) {
    return CreateChild(parent, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, id);
}

HWND MakeCombo(HWND parent, int id) {
    return CreateChild(parent, L"COMBOBOX", nullptr,
                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, id);
}

HWND MakeGroup(HWND parent, int id, const wchar_t* text) {
    return CreateChild(parent, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 0, id);
}

HWND MakeList(HWND parent, int id) {
    return CreateChild(parent, WC_LISTVIEWW, L"",
                       WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | WS_BORDER, 0, id);
}

std::string trimText(const std::string& text) {
    const char* const whitespace = " \t\r\n";
    const std::size_t begin = text.find_first_not_of(whitespace);
    if (begin == std::string::npos) {
        return std::string();
    }
    const std::size_t end = text.find_last_not_of(whitespace);
    return text.substr(begin, end - begin + 1);
}

std::string twoDigits(int value) {
    std::string text = std::to_string(value);
    if (text.size() < 2) {
        text.insert(0, "0");
    }
    return text;
}

std::string currentMonthText() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    return std::to_string(static_cast<int>(now.wYear)) + "-" + twoDigits(static_cast<int>(now.wMonth));
}

std::string currentDateText() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    return std::to_string(static_cast<int>(now.wYear)) + "-" + twoDigits(static_cast<int>(now.wMonth)) +
           "-" + twoDigits(static_cast<int>(now.wDay));
}

void AddComboText(HWND combo, const std::wstring& text) {
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

int ComboSelection(HWND combo) {
    const LRESULT selected = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (selected == CB_ERR) {
        return -1;
    }
    return static_cast<int>(selected);
}

} // namespace

const wchar_t* AttendancePage::ClassName() const {
    return kClassName;
}

bool AttendancePage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }

    m_title = MakeStatic(parent, kIdTitle, L"考勤管理");
    m_desc = MakeStatic(parent, kIdDesc, L"录入与查询员工考勤，可按月份/工号筛选并统计");

    m_lblMonth = MakeStatic(parent, kIdMonthLabel, L"月份：");
    m_editMonth = MakeEdit(parent, kIdMonthEdit);
    m_lblEmployee = MakeStatic(parent, kIdEmployeeLabel, L"工号：");
    m_editEmployee = MakeEdit(parent, kIdEmployeeEdit);
    m_btnQuery = MakeButton(parent, kIdBtnQuery, L"查询");
    m_lblStats = MakeStatic(parent, kIdStats,
                            L"本月：正常 0 次 / 迟到早退 0 次 / 请假 0 次 / 周末加班 0 天 / "
                            L"节假日加班 0 天 / 迟到早退扣款次数 0");

    m_list = MakeList(parent, kIdList);

    m_group = MakeGroup(parent, kIdGroup, L"考勤记录");
    m_lblFormEmp = MakeStatic(parent, kIdFormEmpLabel, L"员工工号：");
    m_editFormEmp = MakeEdit(parent, kIdFormEmpEdit);
    m_lblFormDate = MakeStatic(parent, kIdFormDateLabel, L"日期：");
    m_editFormDate = MakeEdit(parent, kIdFormDateEdit);
    m_lblFormStatus = MakeStatic(parent, kIdFormStatusLabel, L"状态：");
    m_comboStatus = MakeCombo(parent, kIdFormStatusCombo);
    m_lblFormLate = MakeStatic(parent, kIdFormLateLabel, L"迟到开始：");
    m_editFormLate = MakeEdit(parent, kIdFormLateEdit);
    m_lblFormEarly = MakeStatic(parent, kIdFormEarlyLabel, L"早退结束：");
    m_editFormEarly = MakeEdit(parent, kIdFormEarlyEdit);
    m_lblFormNote = MakeStatic(parent, kIdFormNoteLabel, L"备注：");
    m_editFormNote = MakeEdit(parent, kIdFormNoteEdit);
    m_btnSave = MakeButton(parent, kIdBtnSave, L"保存");
    m_btnDelete = MakeButton(parent, kIdBtnDelete, L"删除");
    m_btnClear = MakeButton(parent, kIdBtnClear, L"清空");
    m_lblHint = CreateChild(parent, L"STATIC",
                            L"填写说明：\n"
                            L"· 日期格式 YYYY-MM-DD（如 2026-12-27），不能晚于今天。\n"
                            L"· 仅“迟到早退”可填迟到开始/早退结束时间（HH:MM）。\n"
                            L"· 同一员工同一天仅一条记录，重复保存将更新该记录。\n"
                            L"· 编辑时工号与日期只读；需调整请删除后重新录入。",
                            WS_CHILD | WS_VISIBLE | SS_LEFT, 0, kIdHint);

    if (m_title == nullptr || m_desc == nullptr || m_lblMonth == nullptr || m_editMonth == nullptr ||
        m_lblEmployee == nullptr || m_editEmployee == nullptr || m_btnQuery == nullptr ||
        m_lblStats == nullptr || m_list == nullptr || m_group == nullptr ||
        m_lblFormEmp == nullptr || m_editFormEmp == nullptr || m_lblFormDate == nullptr ||
        m_editFormDate == nullptr || m_lblFormStatus == nullptr || m_comboStatus == nullptr ||
        m_lblFormLate == nullptr || m_editFormLate == nullptr || m_lblFormEarly == nullptr ||
        m_editFormEarly == nullptr || m_lblFormNote == nullptr || m_editFormNote == nullptr ||
        m_btnSave == nullptr || m_btnDelete == nullptr || m_btnClear == nullptr ||
        m_lblHint == nullptr) {
        return false;
    }

    HWND controls[] = {
        m_title, m_desc, m_lblMonth, m_editMonth, m_lblEmployee, m_editEmployee, m_btnQuery,
        m_lblStats, m_list, m_group, m_lblFormEmp, m_editFormEmp, m_lblFormDate, m_editFormDate,
        m_lblFormStatus, m_comboStatus, m_lblFormLate, m_editFormLate, m_lblFormEarly,
        m_editFormEarly, m_lblFormNote, m_editFormNote, m_btnSave, m_btnDelete, m_btnClear,
        m_lblHint,
    };
    for (HWND control : controls) {
        ApplyFont(control);
    }

    // 筛选默认：月份=当前月，工号=空（全部员工）
    SetControlTextUtf8(m_editMonth, currentMonthText());
    SetControlTextUtf8(m_editEmployee, "");

    // 状态下拉：index 与 core::AttendanceStatus 取值 0..5 一一对应
    for (int value = 0; value <= 5; ++value) {
        const std::string text = core::attendanceStatusText(static_cast<core::AttendanceStatus>(value));
        AddComboText(m_comboStatus, Utf8ToWide(text));
    }
    SendMessageW(m_comboStatus, CB_SETCURSEL, 0, 0);

    // 列表列（前 6 列固定 DIP 宽度，备注列在 OnLayout 中按剩余宽度自适应）
    InitReportListView(m_list);
    AddListViewColumn(m_list, 0, L"日期", 84, dpi());
    AddListViewColumn(m_list, 1, L"工号", 70, dpi());
    AddListViewColumn(m_list, 2, L"姓名", 66, dpi());
    AddListViewColumn(m_list, 3, L"状态", 78, dpi());
    AddListViewColumn(m_list, 4, L"迟到时间", 66, dpi());
    AddListViewColumn(m_list, 5, L"早退时间", 66, dpi());
    AddListViewColumn(m_list, 6, L"备注", 150, dpi());

    ResetToNew(false);
    ApplyRoleVisibility();
    return true;
}

void AttendancePage::OnLayout(const RECT& client) {
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0 || m_title == nullptr || m_list == nullptr) {
        return;
    }

    const int margin = Dip(kMarginDip);
    int contentW = width - 2 * margin;
    if (contentW < 0) {
        contentW = 0;
    }

    // 顶部标题 + 说明（同一行）
    const int topY = Dip(kTopDip);
    const int topH = Dip(kTopRowHeightDip);
    const int titleW = Dip(kTitleWidthDip);
    MoveWindow(m_title, margin, topY, titleW, topH, TRUE);
    int descW = contentW - titleW;
    if (descW < 0) {
        descW = 0;
    }
    MoveWindow(m_desc, margin + titleW, topY, descW, topH, TRUE);

    // 员工模式隐藏了工号筛选与录入表单，列表独占整页宽度
    const bool employeeMode = (role() == UserRole::Employee);

    // 筛选行：月份 / 工号 / 查询
    const int rowTop = Dip(kRowTop1Dip);
    const int rowH = Dip(kRowHeightDip);
    const int gapS = Dip(4);
    const int gapM = Dip(10);
    int x = margin;
    MoveWindow(m_lblMonth, x, rowTop, Dip(44), rowH, TRUE);
    x += Dip(44) + gapS;
    MoveWindow(m_editMonth, x, rowTop, Dip(96), rowH, TRUE);
    x += Dip(96) + gapM;
    if (!employeeMode) {
        MoveWindow(m_lblEmployee, x, rowTop, Dip(44), rowH, TRUE);
        x += Dip(44) + gapS;
        MoveWindow(m_editEmployee, x, rowTop, Dip(120), rowH, TRUE);
        x += Dip(120) + gapM + Dip(2);
    }
    MoveWindow(m_btnQuery, x, rowTop, Dip(64), rowH, TRUE);

    // 统计行
    const int statsTop = Dip(kStatsTopDip);
    MoveWindow(m_lblStats, margin, statsTop, contentW, Dip(kStatsHeightDip), TRUE);

    const int listTop = Dip(kListTopDip);
    int listH = height - margin - listTop;
    if (listH < 0) {
        listH = 0;
    }

    int listW = contentW;
    if (!employeeMode) {
        // 右侧表单（宽 280 DIP，固定贴右）
        const int formW = Dip(kFormWidthDip);
        int formLeft = width - margin - formW;
        if (formLeft < margin) {
            formLeft = margin;
        }
        const int formTop = rowTop;
        int formBottom = height - margin;
        const int formMinBottom = formTop + Dip(kFormMinHeightDip);
        if (formBottom < formMinBottom) {
            formBottom = formMinBottom;
        }

        // 左侧列表：占据表单以外的剩余宽度
        listW = formLeft - margin - Dip(kFormGapDip);
        if (listW < 0) {
            listW = 0;
        }

        // 表单分组框与内部控件（考勤表单）
        MoveWindow(m_group, formLeft, formTop, formW, formBottom - formTop, TRUE);

        const int pad = Dip(kFormPadDip);
        const int labelW = Dip(kFormLabelWidthDip);
        const int labelX = formLeft + pad;
        const int fieldX = labelX + labelW;
        int fieldW = formW - 2 * pad - labelW;
        if (fieldW < 0) {
            fieldW = 0;
        }
        const int fieldH = Dip(kFormFieldHeightDip);
        const int rowStep = Dip(kFormRowStepDip);
        int y = formTop + Dip(kFormHeaderDip);

        HWND labels[] = {m_lblFormEmp, m_lblFormDate, m_lblFormStatus,
                         m_lblFormLate, m_lblFormEarly, m_lblFormNote};
        HWND fields[] = {m_editFormEmp, m_editFormDate, m_comboStatus,
                         m_editFormLate, m_editFormEarly, m_editFormNote};
        for (int i = 0; i < static_cast<int>(sizeof(labels) / sizeof(labels[0])); ++i) {
            MoveWindow(labels[i], labelX, y, labelW, fieldH, TRUE);
            const int dropH = (fields[i] == m_comboStatus) ? Dip(kComboDropStatusDip) : fieldH;
            MoveWindow(fields[i], fieldX, y, fieldW, dropH, TRUE);
            y += rowStep;
        }

        // 表单按钮：保存 / 删除 / 清空
        const int buttonY = y + Dip(kFormButtonTopGapDip);
        const int buttonW = Dip(kFormButtonWidthDip);
        const int buttonGap = Dip(kFormButtonGapDip);
        MoveWindow(m_btnSave, labelX, buttonY, buttonW, fieldH, TRUE);
        MoveWindow(m_btnDelete, labelX + buttonW + buttonGap, buttonY, buttonW, fieldH, TRUE);
        MoveWindow(m_btnClear, labelX + 2 * (buttonW + buttonGap), buttonY, buttonW, fieldH, TRUE);

        // 填写说明：位于按钮下方，占据剩余高度
        const int hintTop = buttonY + fieldH + Dip(kFormHintGapDip);
        int hintH = formBottom - Dip(kFormHintBottomDip) - hintTop;
        if (hintH < 0) {
            hintH = 0;
        }
        int hintW = formW - 2 * pad;
        if (hintW < 0) {
            hintW = 0;
        }
        MoveWindow(m_lblHint, labelX, hintTop, hintW, hintH, TRUE);
    }

    // 列表（员工模式占满整页宽度；管理员/录入员占据表单左侧剩余宽度）
    MoveWindow(m_list, margin, listTop, listW, listH, TRUE);
    // 备注列自适应剩余宽度（前 6 列固定 430 DIP，至少保留 70 DIP）
    int noteW = listW - Dip(kListFixedColumnsDip) - Dip(4);
    if (noteW < Dip(kListNoteMinWidthDip)) {
        noteW = Dip(kListNoteMinWidthDip);
    }
    (void)ListView_SetColumnWidth(m_list, kListNoteColumn, noteW);
}

void AttendancePage::OnRefresh() {
    ApplyRoleVisibility();
    ReloadList(true);
}

void AttendancePage::OnRoleChanged() {
    if (ApplyRoleVisibility()) {
        ReloadList(true);
    }
}

bool AttendancePage::IsEditableRole() const {
    return role() == UserRole::Admin || role() == UserRole::Clerk;
}

bool AttendancePage::ApplyRoleVisibility() {
    if (m_btnSave == nullptr || m_editEmployee == nullptr || m_group == nullptr) {
        return false;
    }
    const bool employeeMode = (role() == UserRole::Employee);
    const bool editable = IsEditableRole();

    bool changed = false;
    if (!m_visibilityApplied || m_lastEmployeeMode != employeeMode) {
        changed = true;
        m_visibilityApplied = true;
        m_lastEmployeeMode = employeeMode;

        // 员工模式：整块隐藏（而非禁用置灰）工号筛选与录入/编辑表单
        const int showFlag = employeeMode ? SW_HIDE : SW_SHOW;
        HWND employeeFilterControls[] = {m_lblEmployee, m_editEmployee};
        for (HWND control : employeeFilterControls) {
            if (control != nullptr) {
                ShowWindow(control, showFlag);
            }
        }
        HWND formControls[] = {m_group,         m_lblFormEmp,   m_editFormEmp,  m_lblFormDate,
                               m_editFormDate,  m_lblFormStatus, m_comboStatus, m_lblFormLate,
                               m_editFormLate,  m_lblFormEarly,  m_editFormEarly, m_lblFormNote,
                               m_editFormNote,  m_btnSave,       m_btnDelete,   m_btnClear,
                               m_lblHint};
        for (HWND control : formControls) {
            if (control != nullptr) {
                ShowWindow(control, showFlag);
            }
        }

        if (employeeMode) {
            SetWindowTextW(m_title, L"我的考勤");
            SetWindowTextW(m_desc, L"查看本人考勤记录与统计，可按月份筛选");
        } else {
            SetWindowTextW(m_title, L"考勤管理");
            SetWindowTextW(m_desc, L"录入与查询员工考勤，可按月份/工号筛选并统计");
        }

        // 可见性变化后按当前客户区重新布局
        HWND hwnd = Handle();
        RECT client{};
        if (hwnd != nullptr && GetClientRect(hwnd, &client) != FALSE) {
            const int width = client.right - client.left;
            const int height = client.bottom - client.top;
            if (width > 0 && height > 0) {
                OnLayout(client);
            }
        }
    }

    if (!editable) {
        // 员工模式：只读页面，录入表单已隐藏，无按钮/输入框可操作
        return changed;
    }

    // 管理员/录入员：筛选条始终可用
    EnableWindow(m_editMonth, TRUE);
    EnableWindow(m_editEmployee, TRUE);
    EnableWindow(m_btnQuery, TRUE);

    // 表单控件可用（员工模式不会走到这里）
    EnableWindow(m_editFormEmp, TRUE);
    EnableWindow(m_editFormDate, TRUE);
    EnableWindow(m_comboStatus, TRUE);
    EnableWindow(m_editFormLate, TRUE);
    EnableWindow(m_editFormEarly, TRUE);
    EnableWindow(m_editFormNote, TRUE);
    // 编辑态保留 employee_id / work_date：两个输入框只读（仍可选中复制）
    const BOOL editMode = (m_mode == Mode::Edit) ? TRUE : FALSE;
    SendMessageW(m_editFormEmp, EM_SETREADONLY, editMode, 0);
    SendMessageW(m_editFormDate, EM_SETREADONLY, editMode, 0);

    EnableWindow(m_btnSave, TRUE);
    EnableWindow(m_btnClear, TRUE);
    const bool canDelete = m_mode == Mode::Edit && m_editingRecord.id > 0;
    EnableWindow(m_btnDelete, canDelete ? TRUE : FALSE);
    return changed;
}

void AttendancePage::ResetToNew(bool focusEmployee) {
    if (m_list == nullptr) {
        return;
    }
    m_mode = Mode::New;
    m_selectedIndex = -1;
    m_editingRecord = core::AttendanceRecord{};

    m_populating = true;
    SelectListViewRow(m_list, -1);
    m_populating = false;

    SetControlTextUtf8(m_editFormEmp, "");
    SetControlTextUtf8(m_editFormDate, currentDateText());
    SendMessageW(m_comboStatus, CB_SETCURSEL, 0, 0);
    SetControlTextUtf8(m_editFormLate, "");
    SetControlTextUtf8(m_editFormEarly, "");
    SetControlTextUtf8(m_editFormNote, "");

    ApplyRoleVisibility();
    if (focusEmployee && IsEditableRole()) {
        SetFocus(m_editFormEmp);
    }
}

void AttendancePage::LoadRecordIntoForm(int row) {
    if (!IsEditableRole()) {
        // 员工模式：录入/编辑表单已隐藏，无需把选中行载入表单
        return;
    }
    if (row < 0 || row >= static_cast<int>(m_records.size())) {
        return;
    }
    const core::AttendanceRecord& record = m_records[static_cast<std::size_t>(row)];
    m_mode = Mode::Edit;
    m_selectedIndex = row;
    m_editingRecord = record;

    SetControlTextUtf8(m_editFormEmp, record.employee_id);
    SetControlTextUtf8(m_editFormDate, record.work_date);
    int statusIndex = static_cast<int>(record.status);
    if (statusIndex < 0 || statusIndex > 5) {
        statusIndex = 0;
    }
    SendMessageW(m_comboStatus, CB_SETCURSEL, static_cast<WPARAM>(statusIndex), 0);
    SetControlTextUtf8(m_editFormLate, record.late_start);
    SetControlTextUtf8(m_editFormEarly, record.early_end);
    SetControlTextUtf8(m_editFormNote, record.note);

    ApplyRoleVisibility();
}

void AttendancePage::UpdateStatsText() {
    if (m_lblStats == nullptr) {
        return;
    }
    int normalCount = 0;
    int lateEarlyCount = 0;
    int leaveCount = 0;
    int weekendCount = 0;
    int holidayOvertimeCount = 0;
    int deductionCount = 0;
    for (const core::AttendanceRecord& record : m_records) {
        switch (record.status) {
        case core::AttendanceStatus::Normal:
            ++normalCount;
            break;
        case core::AttendanceStatus::LateOrEarly:
            ++lateEarlyCount;
            // 扣款口径：迟到时间非空计 1 次、早退时间非空计 1 次
            if (!record.late_start.empty()) {
                ++deductionCount;
            }
            if (!record.early_end.empty()) {
                ++deductionCount;
            }
            break;
        case core::AttendanceStatus::Leave:
            ++leaveCount;
            break;
        case core::AttendanceStatus::WeekendOvertime:
            ++weekendCount;
            break;
        case core::AttendanceStatus::HolidayOff:
            break;
        case core::AttendanceStatus::HolidayOvertime:
            ++holidayOvertimeCount;
            break;
        default:
            break;
        }
    }

    const std::string period = trimText(GetControlTextUtf8(m_editMonth));
    std::string text = period.empty() ? "全部：" : "本月：";
    text += "正常 " + std::to_string(normalCount) + " 次";
    text += " / 迟到早退 " + std::to_string(lateEarlyCount) + " 次";
    text += " / 请假 " + std::to_string(leaveCount) + " 次";
    text += " / 周末加班 " + std::to_string(weekendCount) + " 天";
    text += " / 节假日加班 " + std::to_string(holidayOvertimeCount) + " 天";
    text += " / 迟到早退扣款次数 " + std::to_string(deductionCount);
    SetControlTextUtf8(m_lblStats, text);
}

void AttendancePage::ReloadList(bool resetForm) {
    if (m_list == nullptr) {
        return;
    }
    const bool employeeMode = (role() == UserRole::Employee);
    const std::string period = trimText(GetControlTextUtf8(m_editMonth));
    const std::string ownEmployeeId = employeeId();
    if (employeeMode && ownEmployeeId.empty()) {
        // 账号未绑定工号：展示空数据与提示，不查询全员工数据
        m_records.clear();
        m_mode = Mode::New;
        m_selectedIndex = -1;
        m_editingRecord = core::AttendanceRecord{};
        m_populating = true;
        ClearListView(m_list);
        SelectListViewRow(m_list, -1);
        m_populating = false;
        SetControlTextUtf8(m_lblStats, "当前账号未绑定员工工号，请联系管理员");
        if (resetForm) {
            ResetToNew(false);
        }
        return;
    }
    if (!period.empty() && !app::isValidMonth(period)) {
        ShowError("月份格式不合法，应为 YYYY-MM（例如 2026-12）；留空表示查询全部月份");
        return;
    }

    // 员工模式强制按本人工号过滤，忽略（已隐藏的）筛选输入
    const std::string employeeFilterId =
        employeeMode ? ownEmployeeId : trimText(GetControlTextUtf8(m_editEmployee));
    data::AttendanceFilter filter;
    filter.period = period;
    filter.employeeId = employeeFilterId;

    std::string error;
    app::AttendanceService service(db());
    std::vector<core::AttendanceRecord> records = service.list(filter, error);
    if (!error.empty()) {
        m_records.clear();
        m_populating = true;
        ClearListView(m_list);
        m_populating = false;
        SetControlTextUtf8(m_lblStats, "读取失败：" + error);
        ShowError("查询考勤记录失败：" + error);
        if (resetForm) {
            ResetToNew(false);
        }
        return;
    }
    m_records = std::move(records);

    // 员工姓名缓存（全部员工，含离职，保证历史考勤可显示姓名）
    std::unordered_map<std::string, std::string> nameById;
    std::string employeeError;
    app::EmployeeService employeeService(db());
    data::EmployeeFilter employeeFilter;
    const std::vector<core::Employee> employees = employeeService.list(employeeFilter, employeeError);
    if (employeeError.empty()) {
        nameById.reserve(employees.size());
        for (const core::Employee& employee : employees) {
            nameById.emplace(employee.id, employee.name);
        }
    } else {
        ShowError("读取员工姓名失败：" + employeeError);
    }

    m_populating = true;
    ClearListView(m_list);
    for (std::size_t i = 0; i < m_records.size(); ++i) {
        const core::AttendanceRecord& record = m_records[i];
        std::string name;
        const auto found = nameById.find(record.employee_id);
        if (found != nameById.end()) {
            name = found->second;
        }
        std::vector<std::wstring> columns;
        columns.reserve(7);
        columns.push_back(Utf8ToWide(record.work_date));
        columns.push_back(Utf8ToWide(record.employee_id));
        columns.push_back(Utf8ToWide(name));
        columns.push_back(Utf8ToWide(core::attendanceStatusText(record.status)));
        columns.push_back(Utf8ToWide(record.late_start));
        columns.push_back(Utf8ToWide(record.early_end));
        columns.push_back(Utf8ToWide(record.note));
        (void)AppendListViewRow(m_list, columns, static_cast<LPARAM>(i));
    }
    m_populating = false;

    UpdateStatsText();
    if (resetForm) {
        ResetToNew(false);
    }
}

bool AttendancePage::OnCommand(int id, int code) {
    switch (id) {
    case kIdBtnQuery:
        if (code == BN_CLICKED) {
            ReloadList(true);
            return true;
        }
        break;

    case kIdBtnSave:
        if (code == BN_CLICKED) {
            OnSave();
            return true;
        }
        break;

    case kIdBtnDelete:
        if (code == BN_CLICKED) {
            OnDelete();
            return true;
        }
        break;

    case kIdBtnClear:
        if (code == BN_CLICKED) {
            ResetToNew(false);
            return true;
        }
        break;

    default:
        break;
    }
    return false;
}

bool AttendancePage::OnNotify(NMHDR* header) {
    if (header == nullptr || header->hwndFrom != m_list) {
        return false;
    }
    if (header->code != LVN_ITEMCHANGED) {
        return false;
    }
    const auto* view = reinterpret_cast<const NM_LISTVIEW*>(header);
    if ((view->uChanged & LVIF_STATE) == 0) {
        return true;
    }
    const bool nowSelected = (view->uNewState & LVIS_SELECTED) != 0;
    const bool wasSelected = (view->uOldState & LVIS_SELECTED) != 0;
    if (!nowSelected || wasSelected || m_populating) {
        return true;
    }
    const int row = view->iItem;
    if (row < 0 || row >= static_cast<int>(m_records.size())) {
        return true;
    }
    // 避免重复载入同一条记录而覆盖正在编辑的输入
    if (m_mode == Mode::Edit && m_selectedIndex == row) {
        return true;
    }
    LoadRecordIntoForm(row);
    return true;
}

void AttendancePage::OnSave() {
    if (!IsEditableRole()) {
        return;
    }
    const std::string employeeId = trimText(GetControlTextUtf8(m_editFormEmp));
    const std::string workDate = trimText(GetControlTextUtf8(m_editFormDate));
    const std::string lateStart = trimText(GetControlTextUtf8(m_editFormLate));
    const std::string earlyEnd = trimText(GetControlTextUtf8(m_editFormEarly));
    const std::string note = GetControlTextUtf8(m_editFormNote);

    if (employeeId.empty()) {
        ShowError("员工工号不能为空");
        SetFocus(m_editFormEmp);
        return;
    }
    if (workDate.empty()) {
        ShowError("考勤日期不能为空，格式 YYYY-MM-DD");
        SetFocus(m_editFormDate);
        return;
    }
    int statusIndex = ComboSelection(m_comboStatus);
    if (statusIndex < 0 || statusIndex > 5) {
        statusIndex = 0;
    }

    core::AttendanceRecord record;
    if (m_mode == Mode::Edit) {
        if (m_selectedIndex < 0 || m_selectedIndex >= static_cast<int>(m_records.size()) ||
            m_editingRecord.id <= 0) {
            ShowError("请先在列表中选择要编辑的考勤记录");
            return;
        }
        // 编辑态：保留原 id / employee_id / work_date / created_at，仅更新状态、时间与备注
        record = m_editingRecord;
    } else {
        record.id = 0;
        record.employee_id = employeeId;
        record.work_date = workDate;
        record.created_at.clear();
        record.updated_at.clear();
    }
    record.status = static_cast<core::AttendanceStatus>(statusIndex);
    record.late_start = lateStart;
    record.early_end = earlyEnd;
    record.note = note;

    app::AttendanceService service(db());
    const app::ServiceResult result = service.save(roleCode(), record);
    if (!result.ok) {
        ShowError(result.message.empty() ? "考勤保存失败" : result.message);
        return;
    }
    // 保存成功不弹窗：刷新列表与统计（保留筛选条件），回到新增态
    ReloadList(true);
}

void AttendancePage::OnDelete() {
    if (!IsEditableRole()) {
        return;
    }
    if (m_mode != Mode::Edit || m_selectedIndex < 0 || m_editingRecord.id <= 0) {
        ShowError("请先在列表中选择要删除的考勤记录");
        return;
    }
    const core::AttendanceRecord target = m_editingRecord;
    const std::string message = "确定删除这条考勤记录吗？\n工号：" + target.employee_id +
                                "\n日期：" + target.work_date +
                                "\n状态：" + std::string(core::attendanceStatusText(target.status));
    if (!Confirm(message)) {
        return;
    }

    app::AttendanceService service(db());
    const app::ServiceResult result = service.remove(roleCode(), target.id);
    if (!result.ok) {
        ShowError(result.message.empty() ? "删除考勤记录失败" : result.message);
        return;
    }
    ReloadList(true);
}

} // namespace payroll::ui
