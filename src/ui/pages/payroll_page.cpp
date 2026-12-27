// PayrollWin32 · 月度结算页面实现
//
// 顶部：月份输入（YYYY-MM）+「预览」+「执行结算」+ 状态提示，下一行汇总 STATIC；
// 下方：ListView 明细（工号、基本工资、迟到早退次数、扣款、周末/节假日加班天数、
//       加班费、奖励等级、年度奖励、实发合计）。
// 预览不写库；执行结算由 PayrollService 负责备份/事务/审计；已结算月份覆盖前需确认。
// 管理员 / 录入员可预览与结算（按钮为「预览」+「执行结算」）。
// 员工模式：隐藏「执行结算」按钮，原「预览」按钮文字改为「查询」，点击仅做只读查询：
//   PayrollService::listByPeriod + 按本人工号过滤 + 汇总本人记录，绝不调用预览/结算。
#include "payroll_page.h"

#include "app/services.h"
#include "ui_common.h"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollPayrollPage";

// 控件 ID（1300–1349，仅本页面窗口内有效）
constexpr int kIdTitle = 1301;
constexpr int kIdPeriodLabel = 1302;
constexpr int kIdPeriodEdit = 1303;
constexpr int kIdPreviewButton = 1304;
constexpr int kIdGenerateButton = 1305;
constexpr int kIdSummary = 1306;
constexpr int kIdState = 1307;
constexpr int kIdList = 1308;

// 布局尺寸（DIP）
constexpr int kMarginDip = 16;
constexpr int kTitleTopDip = 10;
constexpr int kTitleHeightDip = 26;
constexpr int kRowTopDip = 44;
constexpr int kRowHeightDip = 28;
constexpr int kPeriodLabelWidthDip = 160;
constexpr int kPeriodEditLeftDip = 164;
constexpr int kPeriodEditWidthDip = 90;
constexpr int kPreviewLeftDip = 262;
constexpr int kPreviewWidthDip = 76;
constexpr int kGenerateLeftDip = 346;
constexpr int kGenerateWidthDip = 100;
constexpr int kStateLeftDip = 456;
constexpr int kStateEmployeeLeftDip = 352; // 员工模式隐藏「执行结算」后，状态提示紧跟「查询」按钮
constexpr int kSummaryTopDip = 82;
constexpr int kSummaryHeightDip = 24;
constexpr int kListTopDip = 112;
constexpr int kBottomMarginDip = 14;

constexpr int kColumnCount = 10;
constexpr int kColumnWidthsDip[kColumnCount] = {64, 78, 86, 72, 86, 96, 80, 62, 76, 82};
constexpr const wchar_t* kColumnTitles[kColumnCount] = {
    L"工号",       L"基本工资", L"迟到早退次数", L"扣款",     L"周末加班天数",
    L"节假日加班天数", L"加班费",   L"奖励等级",     L"年度奖励", L"实发合计"};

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

// 当前本地月份（YYYY-MM），用于月份输入框默认值
std::wstring CurrentMonthText() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::wstring month = std::to_wstring(static_cast<int>(now.wMonth));
    if (now.wMonth < 10) {
        month.insert(0, L"0");
    }
    return std::to_wstring(static_cast<int>(now.wYear)) + L"-" + month;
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

const wchar_t* PayrollPage::ClassName() const {
    return kClassName;
}

bool PayrollPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);

    m_title = NewStatic(parent, instance, kIdTitle, L"月度结算", SS_LEFT | SS_CENTERIMAGE);
    m_periodLabel = NewStatic(parent, instance, kIdPeriodLabel, L"结算月份（YYYY-MM）：",
                              SS_LEFT | SS_CENTERIMAGE);
    m_periodEdit = NewEdit(parent, instance, kIdPeriodEdit);
    m_previewButton = NewButton(parent, instance, kIdPreviewButton, L"预览");
    m_generateButton = NewButton(parent, instance, kIdGenerateButton, L"执行结算");
    m_summary = NewStatic(parent, instance, kIdSummary, L"该月暂无结算数据",
                          SS_LEFT | SS_CENTERIMAGE);
    m_state = NewStatic(parent, instance, kIdState, L"尚未预览/结算", SS_LEFT | SS_CENTERIMAGE);
    m_list = NewList(parent, instance, kIdList);

    if (m_title == nullptr || m_periodLabel == nullptr || m_periodEdit == nullptr ||
        m_previewButton == nullptr || m_generateButton == nullptr || m_summary == nullptr ||
        m_state == nullptr || m_list == nullptr) {
        return false;
    }

    InitReportListView(m_list);
    for (int i = 0; i < kColumnCount; ++i) {
        AddListViewColumn(m_list, i, kColumnTitles[i], kColumnWidthsDip[i], dpi());
    }

    const std::wstring defaultMonth = CurrentMonthText();
    SetWindowTextW(m_periodEdit, defaultMonth.c_str());

    HWND controls[] = {m_title, m_periodLabel, m_periodEdit, m_previewButton, m_generateButton,
                       m_summary, m_state, m_list};
    for (HWND control : controls) {
        ApplyFont(control);
    }

    ApplyRoleVisibility();
    return true;
}

void PayrollPage::OnLayout(const RECT& client) {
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

    const int rowTop = Dip(kRowTopDip);
    const int rowH = Dip(kRowHeightDip);
    place(m_periodLabel, margin, rowTop, Dip(kPeriodLabelWidthDip), rowH);
    place(m_periodEdit, margin + Dip(kPeriodEditLeftDip), rowTop + Dip(1),
          Dip(kPeriodEditWidthDip), rowH - Dip(2));
    place(m_previewButton, margin + Dip(kPreviewLeftDip), rowTop, Dip(kPreviewWidthDip), rowH);
    place(m_generateButton, margin + Dip(kGenerateLeftDip), rowTop, Dip(kGenerateWidthDip), rowH);

    const bool employeeMode = (role() == UserRole::Employee);
    const int stateX = margin + Dip(employeeMode ? kStateEmployeeLeftDip : kStateLeftDip);
    int stateW = margin + contentW - stateX;
    if (stateW < 0) {
        stateW = 0;
    }
    place(m_state, stateX, rowTop, stateW, rowH);

    place(m_summary, margin, Dip(kSummaryTopDip), contentW, Dip(kSummaryHeightDip));

    const int listTop = Dip(kListTopDip);
    int listH = height - listTop - Dip(kBottomMarginDip);
    if (listH < 0) {
        listH = 0;
    }
    place(m_list, margin, listTop, contentW, listH);

    // 宽窗口时把剩余宽度补给最后一列（实发合计），尽量不出现横向滚动条
    if (m_list != nullptr && listH > 0) {
        int baseWidth = 0;
        for (int widthDip : kColumnWidthsDip) {
            baseWidth += Dip(widthDip);
        }
        int extra = contentW - baseWidth - Dip(4);
        if (extra < 0) {
            extra = 0;
        }
        ListView_SetColumnWidth(m_list, kColumnCount - 1, Dip(kColumnWidthsDip[kColumnCount - 1]) + extra);
    }
}

void PayrollPage::OnRefresh() {
    ApplyRoleVisibility();
    if (role() == UserRole::Employee) {
        RefreshOwnPayroll();
        return;
    }
    RefreshFromSaved();
}

void PayrollPage::OnRoleChanged() {
    if (!ApplyRoleVisibility()) {
        return;
    }
    if (m_periodEdit == nullptr) {
        return;
    }
    if (role() == UserRole::Employee) {
        RefreshOwnPayroll();
    } else {
        RefreshFromSaved();
    }
}

bool PayrollPage::ApplyRoleVisibility() {
    if (m_previewButton == nullptr || m_generateButton == nullptr || m_periodEdit == nullptr) {
        return false;
    }
    const bool employeeMode = (role() == UserRole::Employee);
    bool changed = false;
    if (!m_visibilityApplied || m_lastEmployeeMode != employeeMode) {
        changed = true;
        m_visibilityApplied = true;
        m_lastEmployeeMode = employeeMode;

        // 员工模式：整块隐藏「执行结算」（而非置灰），「预览」改为只读「查询」
        ShowWindow(m_generateButton, employeeMode ? SW_HIDE : SW_SHOW);
        SetWindowTextW(m_previewButton, employeeMode ? L"查询" : L"预览");
        if (employeeMode) {
            SetWindowTextW(m_title, L"我的薪酬");
            SetWindowTextW(m_periodLabel, L"查询月份（YYYY-MM）：");
        } else {
            SetWindowTextW(m_title, L"月度结算");
            SetWindowTextW(m_periodLabel, L"结算月份（YYYY-MM）：");
        }

        // 月份输入框与主按钮对所有角色保持可用（员工用于只读查询）
        EnableWindow(m_periodEdit, TRUE);
        EnableWindow(m_previewButton, TRUE);
        EnableWindow(m_generateButton, TRUE);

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
    return changed;
}

bool PayrollPage::ReadPeriod(std::string& period) const {
    period = TrimAscii(GetControlTextUtf8(m_periodEdit));
    if (!app::isValidMonth(period)) {
        ShowError("月份格式不正确，请输入 YYYY-MM（例如 2026-12）");
        return false;
    }
    return true;
}

void PayrollPage::RefreshFromSaved() {
    m_showingPreview = false;
    const std::string period = TrimAscii(GetControlTextUtf8(m_periodEdit));
    m_items.clear();

    if (period.empty()) {
        FillList();
        SetSummaryText(L"该月暂无结算数据");
        SetStateText(L"尚未预览/结算");
        return;
    }

    std::string error;
    app::PayrollService service(db());
    std::vector<core::PayrollItem> saved = service.listByPeriod(period, error);
    if (!error.empty()) {
        ShowError(error);
        FillList();
        SetSummaryText(L"该月暂无结算数据");
        SetStateText(L"尚未预览/结算");
        return;
    }

    m_items = std::move(saved);
    FillList();
    UpdateSummary(period);
    if (m_items.empty()) {
        SetStateText(L"尚未预览/结算");
    } else {
        SetStateText(L"已结算数据（" + Utf8ToWide(period) + L"）");
    }
}

// 员工模式只读查询：按输入月份读取已结算记录，仅保留本人（employeeId()）记录并汇总；
// 不调用 previewMonthly / generateMonthly，不展示任何其他员工的数据。
void PayrollPage::RefreshOwnPayroll() {
    if (m_periodEdit == nullptr) {
        return;
    }
    m_showingPreview = false;
    const std::string period = TrimAscii(GetControlTextUtf8(m_periodEdit));
    m_items.clear();

    if (period.empty()) {
        FillList();
        SetSummaryText(L"该月暂无我的薪酬记录");
        SetStateText(L"请输入月份（YYYY-MM）后点击查询");
        return;
    }
    if (!app::isValidMonth(period)) {
        FillList();
        SetSummaryText(L"该月暂无我的薪酬记录");
        SetStateText(L"月份格式不正确，请输入 YYYY-MM（例如 2026-12）");
        return;
    }

    const std::string ownEmployeeId = employeeId();
    if (ownEmployeeId.empty()) {
        FillList();
        SetSummaryText(L"当前账号未绑定员工工号，请联系管理员");
        SetStateText(L"无法查询本人薪酬");
        return;
    }

    std::string error;
    app::PayrollService service(db());
    std::vector<core::PayrollItem> saved = service.listByPeriod(period, error);
    if (!error.empty()) {
        FillList();
        SetSummaryText(L"读取失败：" + Utf8ToWide(error));
        SetStateText(L"查询失败");
        ShowError("查询薪酬记录失败：" + error);
        return;
    }

    m_items.reserve(saved.size());
    for (core::PayrollItem& item : saved) {
        if (item.employee_id == ownEmployeeId) {
            m_items.push_back(std::move(item));
        }
    }

    FillList();
    if (m_items.empty()) {
        SetSummaryText(L"该月暂无我的薪酬记录");
        SetStateText(L"该月暂无我的薪酬记录");
        return;
    }
    UpdateSummary(period);
    SetStateText(L"我的薪酬（" + Utf8ToWide(period) + L"，已结算数据）");
}

void PayrollPage::FillList() {
    if (m_list == nullptr) {
        return;
    }
    SendMessageW(m_list, WM_SETREDRAW, FALSE, 0);
    ClearListView(m_list);
    for (const core::PayrollItem& item : m_items) {
        std::vector<std::wstring> columns;
        columns.reserve(static_cast<std::size_t>(kColumnCount));
        columns.push_back(Utf8ToWide(item.employee_id));
        columns.push_back(Utf8ToWide(core::formatMoney(item.base_salary)));
        columns.push_back(std::to_wstring(item.late_early_count));
        columns.push_back(Utf8ToWide(core::formatMoney(item.deduction)));
        columns.push_back(std::to_wstring(item.weekend_overtime_days));
        columns.push_back(std::to_wstring(item.holiday_overtime_days));
        columns.push_back(Utf8ToWide(core::formatMoney(item.overtime_pay)));
        if (item.bonus_level.has_value()) {
            columns.push_back(std::to_wstring(*item.bonus_level));
        } else {
            columns.emplace_back(L"—");
        }
        columns.push_back(Utf8ToWide(core::formatMoney(item.bonus)));
        columns.push_back(Utf8ToWide(core::formatMoney(item.total)));
        AppendListViewRow(m_list, columns, 0);
    }
    SendMessageW(m_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(m_list, nullptr, TRUE);
}

void PayrollPage::UpdateSummary(const std::string& period) {
    if (m_items.empty()) {
        SetSummaryText(L"该月暂无结算数据");
        return;
    }
    const core::MonthlyReportSummary summary = core::summarizeMonthlyReport(m_items, period);
    std::wstring text = L"人数 " + std::to_wstring(summary.employee_count);
    text += L" | 应发合计 " + Utf8ToWide(core::formatMoney(summary.gross_total));
    text += L" | 扣款 " + Utf8ToWide(core::formatMoney(summary.deduction_total));
    text += L" | 加班费 " + Utf8ToWide(core::formatMoney(summary.overtime_pay_total));
    text += L" | 奖励 " + Utf8ToWide(core::formatMoney(summary.bonus_total));
    text += L" | 实发合计 " + Utf8ToWide(core::formatMoney(summary.net_total));
    SetSummaryText(text);
}

void PayrollPage::SetSummaryText(const std::wstring& text) {
    if (m_summary != nullptr) {
        SetWindowTextW(m_summary, text.c_str());
    }
}

void PayrollPage::SetStateText(const std::wstring& text) {
    if (m_state != nullptr) {
        SetWindowTextW(m_state, text.c_str());
    }
}

void PayrollPage::OnPreview() {
    std::string period;
    if (!ReadPeriod(period)) {
        return;
    }
    if (role() == UserRole::Employee) {
        // 员工模式：「预览」按钮实为只读「查询」
        RefreshOwnPayroll();
        return;
    }

    std::vector<std::string> warnings;
    std::string error;
    app::PayrollService service(db());
    std::optional<std::vector<core::PayrollItem>> preview =
        service.previewMonthly(period, &warnings, error);
    if (!preview.has_value()) {
        ShowError(error);
        return;
    }

    m_items = std::move(*preview);
    m_showingPreview = true;
    FillList();
    UpdateSummary(period);
    if (m_items.empty()) {
        SetStateText(L"预览结果：无数据（未写入数据库）");
    } else {
        SetStateText(L"预览结果（未写入数据库）");
    }

    if (!warnings.empty()) {
        std::string message = "预览提示：";
        for (const std::string& warning : warnings) {
            message += "\n· " + warning;
        }
        ShowInfo(message);
    }
}

void PayrollPage::OnGenerate() {
    if (role() == UserRole::Employee) {
        ShowError("当前角色仅可查看已结算数据");
        return;
    }
    std::string period;
    if (!ReadPeriod(period)) {
        return;
    }

    app::PayrollService service(db());
    app::ServiceResult result = service.generateMonthly(roleCode(), period, false);
    if (!result.ok) {
        const bool alreadySettled = result.message.find("已结算") != std::string::npos ||
                                    result.message.find("覆盖") != std::string::npos;
        if (!alreadySettled) {
            ShowError(result.message);
            return;
        }
        if (!Confirm("该月份已结算，确认覆盖并重新生成？")) {
            return;
        }
        result = service.generateMonthly(roleCode(), period, true);
        if (!result.ok) {
            ShowError(result.message);
            return;
        }
    }

    // 结算成功：重新读取该月已保存数据
    m_showingPreview = false;
    std::string error;
    std::vector<core::PayrollItem> saved = service.listByPeriod(period, error);
    if (!error.empty()) {
        ShowError("结算已完成，但重新读取该月数据失败：" + error);
        return;
    }

    m_items = std::move(saved);
    FillList();
    UpdateSummary(period);
    SetStateText(L"已结算数据");
    ShowInfo(result.message);
}

bool PayrollPage::OnCommand(int id, int code) {
    if (code == BN_CLICKED) {
        if (id == kIdPreviewButton) {
            OnPreview();
            return true;
        }
        if (id == kIdGenerateButton) {
            OnGenerate();
            return true;
        }
    }
    return false;
}

} // namespace payroll::ui
