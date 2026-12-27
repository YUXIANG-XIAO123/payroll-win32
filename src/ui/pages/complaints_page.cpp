// PayrollWin32 · 投诉管理页面实现
//
// 顶部：状态筛选（全部 / 未解决 / 已解决）+「刷新」；中部：投诉列表；
// 底部左侧「提交投诉」（所有角色），底部右侧「处理投诉」（仅管理员可操作）。
// 所有读写经 app::ComplaintService；列表行数据缓存在 m_complaints，不通过 lParam 存堆指针。
#include "complaints_page.h"

#include "app/services.h"
#include "ui_common.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollComplaintsPage";

// 控件 ID（1400–1449，仅本页面窗口内有效）
constexpr int kIdTitle = 1401;
constexpr int kIdFilterLabel = 1402;
constexpr int kIdFilterCombo = 1403;
constexpr int kIdRefreshButton = 1404;
constexpr int kIdList = 1405;

constexpr int kIdSubmitCaption = 1410;
constexpr int kIdSubmitEmpLabel = 1411;
constexpr int kIdSubmitEmpEdit = 1412;
constexpr int kIdSubmitDateLabel = 1413;
constexpr int kIdSubmitDateEdit = 1414;
constexpr int kIdSubmitContentLabel = 1415;
constexpr int kIdSubmitContentEdit = 1416;
constexpr int kIdSubmitButton = 1417;

constexpr int kIdResolveCaption = 1420;
constexpr int kIdResolveMsgLabel = 1421;
constexpr int kIdResolveMsgEdit = 1422;
constexpr int kIdResolveDateLabel = 1423;
constexpr int kIdResolveDateEdit = 1424;
constexpr int kIdResolveButton = 1425;

// 布局尺寸（DIP）
constexpr int kMarginDip = 16;
constexpr int kTitleTopDip = 10;
constexpr int kTitleHeightDip = 26;
constexpr int kFilterTopDip = 44;
constexpr int kFilterRowHeightDip = 28;
constexpr int kFilterLabelWidthDip = 44;
constexpr int kFilterComboLeftDip = 46;
constexpr int kFilterComboWidthDip = 110;
constexpr int kComboDropHeightDip = 200;
constexpr int kRefreshLeftDip = 166;
constexpr int kRefreshWidthDip = 72;

constexpr int kListTopDip = 82;
constexpr int kListToPanelGapDip = 10;
constexpr int kPanelHeightDip = 176;
constexpr int kBottomMarginDip = 14;
constexpr int kPanelGapDip = 12;
constexpr int kPanelCaptionHeightDip = 20;

constexpr int kRowAGapDip = 24;
constexpr int kEditHeightDip = 26;
constexpr int kEmpLabelWidthDip = 46;
constexpr int kSubmitEmpEditWidthDip = 90;
constexpr int kSubmitDateLabelLeftDip = 142;
constexpr int kSubmitDateLabelWidthDip = 76;
constexpr int kSubmitDateEditLeftDip = 218;
constexpr int kSubmitDateEditWidthDip = 100;
constexpr int kContentLabelTopDip = 58;
constexpr int kContentLabelWidthDip = 70;
constexpr int kContentEditTopDip = 56;
constexpr int kContentEditHeightDip = 74;
constexpr int kButtonTopDip = 138;
constexpr int kButtonHeightDip = 28;
constexpr int kSubmitButtonWidthDip = 88;

constexpr int kResolveLabelWidthDip = 74;
constexpr int kResolveDateRowDip = 104;
constexpr int kResolveDateEditWidthDip = 100;
constexpr int kResolveButtonWidthDip = 104;

// 列表列宽（DIP）；「内容」列在 OnLayout 中按剩余宽度调整
constexpr int kColumnCount = 7;
constexpr int kColumnIdWidthDip = 60;
constexpr int kColumnEmpWidthDip = 80;
constexpr int kColumnContentInitialWidthDip = 220;
constexpr int kColumnCreatedWidthDip = 90;
constexpr int kColumnStatusWidthDip = 70;
constexpr int kColumnMsgWidthDip = 180;
constexpr int kColumnHandledWidthDip = 90;
constexpr int kFixedColumnsWidthDip =
    kColumnIdWidthDip + kColumnEmpWidthDip + kColumnCreatedWidthDip + kColumnStatusWidthDip +
    kColumnMsgWidthDip + kColumnHandledWidthDip;

HMENU ToMenuId(int id) {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

std::string TrimAscii(const std::string& text) {
    auto isSpace = [](char ch) {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    };
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && isSpace(text[begin])) {
        ++begin;
    }
    while (end > begin && isSpace(text[end - 1])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

// 多行 EDIT 返回 \r\n；入库前统一为 \n
std::string NormalizeNewlines(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '\r') {
            out.push_back('\n');
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

// 列表单行显示：把换行/制表替换为空格
std::wstring ToSingleLine(const std::string& text) {
    std::string single = text;
    for (char& ch : single) {
        if (ch == '\r' || ch == '\n' || ch == '\t') {
            ch = ' ';
        }
    }
    return Utf8ToWide(single);
}

std::wstring TodayDate() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::wstring month = std::to_wstring(static_cast<int>(now.wMonth));
    if (now.wMonth < 10) {
        month.insert(0, L"0");
    }
    std::wstring day = std::to_wstring(static_cast<int>(now.wDay));
    if (now.wDay < 10) {
        day.insert(0, L"0");
    }
    return std::to_wstring(static_cast<int>(now.wYear)) + L"-" + month + L"-" + day;
}

HWND NewStatic(HWND parent, HINSTANCE instance, int id, const wchar_t* text, DWORD extraStyle) {
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extraStyle,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewEdit(HWND parent, HINSTANCE instance, int id) {
    return CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewMultilineEdit(HWND parent, HINSTANCE instance, int id) {
    return CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL |
                               ES_WANTRETURN | WS_VSCROLL | ES_LEFT,
                           0, 0, 0, 0, parent, ToMenuId(id), instance, nullptr);
}

HWND NewCombo(HWND parent, HINSTANCE instance, int id) {
    return CreateWindowExW(0, L"COMBOBOX", nullptr,
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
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

} // namespace

const wchar_t* ComplaintsPage::ClassName() const {
    return kClassName;
}

bool ComplaintsPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);

    m_title = NewStatic(parent, instance, kIdTitle, L"投诉管理", SS_LEFT | SS_CENTERIMAGE);
    m_filterLabel = NewStatic(parent, instance, kIdFilterLabel, L"筛选：", SS_LEFT | SS_CENTERIMAGE);
    m_filterCombo = NewCombo(parent, instance, kIdFilterCombo);
    m_refreshButton = NewButton(parent, instance, kIdRefreshButton, L"刷新");
    m_list = NewList(parent, instance, kIdList);

    // ---- 提交投诉区 ----
    m_submitCaption = NewStatic(parent, instance, kIdSubmitCaption, L"提交投诉（所有角色均可提交）",
                                SS_LEFT | SS_CENTERIMAGE);
    m_submitEmpLabel = NewStatic(parent, instance, kIdSubmitEmpLabel, L"工号：",
                                 SS_LEFT | SS_CENTERIMAGE);
    m_submitEmpEdit = NewEdit(parent, instance, kIdSubmitEmpEdit);
    m_submitDateLabel = NewStatic(parent, instance, kIdSubmitDateLabel, L"投诉日期：",
                                  SS_LEFT | SS_CENTERIMAGE);
    m_submitDateEdit = NewEdit(parent, instance, kIdSubmitDateEdit);
    m_submitContentLabel = NewStatic(parent, instance, kIdSubmitContentLabel, L"投诉内容：", SS_LEFT);
    m_submitContentEdit = NewMultilineEdit(parent, instance, kIdSubmitContentEdit);
    m_submitButton = NewButton(parent, instance, kIdSubmitButton, L"提交");

    // ---- 处理投诉区 ----
    m_resolveCaption = NewStatic(parent, instance, kIdResolveCaption, L"处理投诉（仅管理员）",
                                 SS_LEFT | SS_CENTERIMAGE);
    m_resolveMsgLabel = NewStatic(parent, instance, kIdResolveMsgLabel, L"处理意见：", SS_LEFT);
    m_resolveMsgEdit = NewMultilineEdit(parent, instance, kIdResolveMsgEdit);
    m_resolveDateLabel = NewStatic(parent, instance, kIdResolveDateLabel, L"处理日期：",
                                   SS_LEFT | SS_CENTERIMAGE);
    m_resolveDateEdit = NewEdit(parent, instance, kIdResolveDateEdit);
    m_resolveButton = NewButton(parent, instance, kIdResolveButton, L"标记已解决");

    if (m_title == nullptr || m_filterLabel == nullptr || m_filterCombo == nullptr ||
        m_refreshButton == nullptr || m_list == nullptr || m_submitCaption == nullptr ||
        m_submitEmpLabel == nullptr || m_submitEmpEdit == nullptr ||
        m_submitDateLabel == nullptr || m_submitDateEdit == nullptr ||
        m_submitContentLabel == nullptr || m_submitContentEdit == nullptr ||
        m_submitButton == nullptr || m_resolveCaption == nullptr ||
        m_resolveMsgLabel == nullptr || m_resolveMsgEdit == nullptr ||
        m_resolveDateLabel == nullptr || m_resolveDateEdit == nullptr ||
        m_resolveButton == nullptr) {
        return false;
    }

    InitReportListView(m_list);
    AddListViewColumn(m_list, 0, L"编号", kColumnIdWidthDip, dpi());
    AddListViewColumn(m_list, 1, L"工号", kColumnEmpWidthDip, dpi());
    AddListViewColumn(m_list, 2, L"内容", kColumnContentInitialWidthDip, dpi());
    AddListViewColumn(m_list, 3, L"提交日期", kColumnCreatedWidthDip, dpi());
    AddListViewColumn(m_list, 4, L"状态", kColumnStatusWidthDip, dpi());
    AddListViewColumn(m_list, 5, L"处理意见", kColumnMsgWidthDip, dpi());
    AddListViewColumn(m_list, 6, L"处理日期", kColumnHandledWidthDip, dpi());

    SendMessageW(m_filterCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"全部"));
    SendMessageW(m_filterCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"未解决"));
    SendMessageW(m_filterCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"已解决"));
    SendMessageW(m_filterCombo, CB_SETCURSEL, 0, 0);

    const std::wstring today = TodayDate();
    SetWindowTextW(m_submitDateEdit, today.c_str());
    SetWindowTextW(m_resolveDateEdit, today.c_str());

    HWND controls[] = {m_title,
                       m_filterLabel,
                       m_filterCombo,
                       m_refreshButton,
                       m_list,
                       m_submitCaption,
                       m_submitEmpLabel,
                       m_submitEmpEdit,
                       m_submitDateLabel,
                       m_submitDateEdit,
                       m_submitContentLabel,
                       m_submitContentEdit,
                       m_submitButton,
                       m_resolveCaption,
                       m_resolveMsgLabel,
                       m_resolveMsgEdit,
                       m_resolveDateLabel,
                       m_resolveDateEdit,
                       m_resolveButton};
    for (HWND control : controls) {
        ApplyFont(control);
    }

    ApplyRoleState();
    return true;
}

void ComplaintsPage::OnLayout(const RECT& client) {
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

    place(m_title, margin, Dip(kTitleTopDip), contentW, Dip(kTitleHeightDip));

    // 筛选行
    const int filterTop = Dip(kFilterTopDip);
    place(m_filterLabel, margin, filterTop, Dip(kFilterLabelWidthDip), Dip(kFilterRowHeightDip));
    place(m_filterCombo, margin + Dip(kFilterComboLeftDip), filterTop, Dip(kFilterComboWidthDip),
          Dip(kComboDropHeightDip));
    place(m_refreshButton, margin + Dip(kRefreshLeftDip), filterTop, Dip(kRefreshWidthDip),
          Dip(kFilterRowHeightDip));

    // 列表：占据筛选行与底部面板之间
    const int listTop = Dip(kListTopDip);
    int listH = height - listTop - Dip(kListToPanelGapDip) - Dip(kPanelHeightDip) -
                Dip(kBottomMarginDip);
    if (listH < Dip(100)) {
        listH = Dip(100);
    }
    place(m_list, margin, listTop, contentW, listH);

    // 「内容」列占满剩余宽度（预留滚动条空间）
    if (m_list != nullptr) {
        int contentColW = contentW - Dip(kFixedColumnsWidthDip) - Dip(20);
        const int minContentColW = Dip(140);
        if (contentColW < minContentColW) {
            contentColW = minContentColW;
        }
        ListView_SetColumnWidth(m_list, 2, contentColW);
    }

    // 底部两个面板并排
    const int panelTop = listTop + listH + Dip(kListToPanelGapDip);
    const int gap = Dip(kPanelGapDip);
    int panelW = (contentW - gap) / 2;
    if (panelW < 0) {
        panelW = 0;
    }
    const int leftX = margin;
    const int rightX = margin + panelW + gap;
    const int captionH = Dip(kPanelCaptionHeightDip);
    const int rowA = panelTop + Dip(kRowAGapDip);
    const int editH = Dip(kEditHeightDip);

    // ---- 左：提交投诉 ----
    place(m_submitCaption, leftX, panelTop, panelW, captionH);
    place(m_submitEmpLabel, leftX, rowA, Dip(kEmpLabelWidthDip), editH);
    place(m_submitEmpEdit, leftX + Dip(kEmpLabelWidthDip), rowA, Dip(kSubmitEmpEditWidthDip), editH);
    place(m_submitDateLabel, leftX + Dip(kSubmitDateLabelLeftDip), rowA,
          Dip(kSubmitDateLabelWidthDip), editH);
    place(m_submitDateEdit, leftX + Dip(kSubmitDateEditLeftDip), rowA,
          Dip(kSubmitDateEditWidthDip), editH);
    place(m_submitContentLabel, leftX, panelTop + Dip(kContentLabelTopDip),
          Dip(kContentLabelWidthDip), Dip(20));
    place(m_submitContentEdit, leftX + Dip(kContentLabelWidthDip), panelTop + Dip(kContentEditTopDip),
          panelW - Dip(kContentLabelWidthDip), Dip(kContentEditHeightDip));
    place(m_submitButton, leftX + Dip(kContentLabelWidthDip), panelTop + Dip(kButtonTopDip),
          Dip(kSubmitButtonWidthDip), Dip(kButtonHeightDip));

    // ---- 右：处理投诉 ----
    place(m_resolveCaption, rightX, panelTop, panelW, captionH);
    place(m_resolveMsgLabel, rightX, panelTop + Dip(kRowAGapDip), Dip(kResolveLabelWidthDip),
          Dip(20));
    place(m_resolveMsgEdit, rightX + Dip(kResolveLabelWidthDip), panelTop + Dip(kRowAGapDip),
          panelW - Dip(kResolveLabelWidthDip), Dip(kContentEditHeightDip));
    const int resolveDateRow = panelTop + Dip(kResolveDateRowDip);
    place(m_resolveDateLabel, rightX, resolveDateRow, Dip(kResolveLabelWidthDip), editH);
    place(m_resolveDateEdit, rightX + Dip(kResolveLabelWidthDip), resolveDateRow,
          Dip(kResolveDateEditWidthDip), editH);
    place(m_resolveButton, rightX + Dip(kResolveLabelWidthDip), panelTop + Dip(kButtonTopDip),
          Dip(kResolveButtonWidthDip), Dip(kButtonHeightDip));
}

void ComplaintsPage::OnRefresh() {
    ApplyRoleState();
    const std::wstring today = TodayDate();
    if (GetWindowTextLengthW(m_submitDateEdit) == 0) {
        SetWindowTextW(m_submitDateEdit, today.c_str());
    }
    if (GetWindowTextLengthW(m_resolveDateEdit) == 0) {
        SetWindowTextW(m_resolveDateEdit, today.c_str());
    }
    RefreshList();
}

void ComplaintsPage::OnRoleChanged() {
    ApplyRoleState();
}

void ComplaintsPage::ApplyRoleState() {
    const bool canResolve = (role() == UserRole::Admin);
    const BOOL enabled = canResolve ? TRUE : FALSE;
    EnableWindow(m_resolveMsgEdit, enabled);
    EnableWindow(m_resolveDateEdit, enabled);
    EnableWindow(m_resolveButton, enabled);
    if (m_resolveCaption != nullptr) {
        SetWindowTextW(m_resolveCaption, canResolve
                                             ? L"处理投诉（仅管理员）"
                                             : L"处理投诉（仅管理员可操作，当前角色只读）");
    }
}

int ComplaintsPage::CurrentFilter() const {
    // 下拉项：0 全部 -> -1；1 未解决 -> 0；2 已解决 -> 1
    const int selected = static_cast<int>(SendMessageW(m_filterCombo, CB_GETCURSEL, 0, 0));
    if (selected == 1) {
        return 0;
    }
    if (selected == 2) {
        return 1;
    }
    return -1;
}

void ComplaintsPage::RefreshList() {
    std::string error;
    app::ComplaintService service(db());
    std::vector<core::Complaint> items = service.list(CurrentFilter(), error);
    if (!error.empty()) {
        ShowError("读取投诉列表失败：" + error);
        return;
    }
    m_complaints = std::move(items);
    FillList();
}

void ComplaintsPage::FillList() {
    if (m_list == nullptr) {
        return;
    }
    SendMessageW(m_list, WM_SETREDRAW, FALSE, 0);
    ClearListView(m_list);
    for (const core::Complaint& item : m_complaints) {
        std::vector<std::wstring> columns;
        columns.reserve(static_cast<std::size_t>(kColumnCount));
        columns.push_back(std::to_wstring(item.id));
        columns.push_back(Utf8ToWide(item.employee_id));
        columns.push_back(ToSingleLine(item.content));
        columns.push_back(Utf8ToWide(item.created_date));
        columns.emplace_back(item.is_solved ? L"已解决" : L"未解决");
        if (item.handling_message.empty()) {
            columns.emplace_back(L"—");
        } else {
            columns.push_back(ToSingleLine(item.handling_message));
        }
        if (item.handled_date.empty()) {
            columns.emplace_back(L"—");
        } else {
            columns.push_back(Utf8ToWide(item.handled_date));
        }
        AppendListViewRow(m_list, columns, 0);
    }
    // 刷新后清空选中，避免行号与缓存错位
    SelectListViewRow(m_list, -1);
    SendMessageW(m_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(m_list, nullptr, TRUE);
}

void ComplaintsPage::OnSubmit() {
    const std::string employeeId = TrimAscii(GetControlTextUtf8(m_submitEmpEdit));
    const std::string content = NormalizeNewlines(GetControlTextUtf8(m_submitContentEdit));
    const std::string createdDate = TrimAscii(GetControlTextUtf8(m_submitDateEdit));

    if (employeeId.empty()) {
        ShowError("请输入工号");
        return;
    }
    if (TrimAscii(content).empty()) {
        ShowError("投诉内容不能为空");
        return;
    }

    app::ComplaintService service(db());
    const app::ServiceResult result = service.submit(roleCode(), employeeId, content, createdDate);
    if (!result.ok) {
        ShowError(result.message);
        return;
    }

    // 成功：清空内容，保留工号与日期（便于连续录入）并刷新列表
    SetControlTextUtf8(m_submitContentEdit, "");
    RefreshList();
}

void ComplaintsPage::OnResolve() {
    if (role() != UserRole::Admin) {
        ShowError("仅管理员可以处理投诉");
        return;
    }
    const int row = GetSelectedListViewRow(m_list);
    if (row < 0 || row >= static_cast<int>(m_complaints.size())) {
        ShowError("请先在列表中选择一条未解决的投诉");
        return;
    }
    const long long complaintId = m_complaints[static_cast<std::size_t>(row)].id;
    const bool alreadySolved = m_complaints[static_cast<std::size_t>(row)].is_solved;
    if (alreadySolved) {
        ShowError("选中的投诉已解决，无需重复处理");
        return;
    }

    const std::string message = NormalizeNewlines(GetControlTextUtf8(m_resolveMsgEdit));
    const std::string handledDate = TrimAscii(GetControlTextUtf8(m_resolveDateEdit));
    if (TrimAscii(message).empty()) {
        ShowError("处理意见不能为空");
        return;
    }

    if (!Confirm("确认将投诉编号 " + std::to_string(complaintId) + " 标记为已解决？")) {
        return;
    }

    app::ComplaintService service(db());
    const app::ServiceResult result = service.resolve(roleCode(), complaintId, message, handledDate);
    if (!result.ok) {
        ShowError(result.message);
        return;
    }

    SetControlTextUtf8(m_resolveMsgEdit, "");
    RefreshList();
}

bool ComplaintsPage::OnCommand(int id, int code) {
    if (id == kIdFilterCombo && code == CBN_SELCHANGE) {
        RefreshList();
        return true;
    }
    if (code == BN_CLICKED) {
        if (id == kIdRefreshButton) {
            RefreshList();
            return true;
        }
        if (id == kIdSubmitButton) {
            OnSubmit();
            return true;
        }
        if (id == kIdResolveButton) {
            OnResolve();
            return true;
        }
    }
    return false;
}

} // namespace payroll::ui
