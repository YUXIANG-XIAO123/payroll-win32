// PayrollWin32 · 报表页面实现（M4）
//
// 月度报表：月份输入（YYYY-MM）+「查询」+「导出 CSV」→ 月度汇总 STATIC + 明细 ListView
//          + 自绘薪资柱状图（独立窗口类 PayrollReportChart，GDI 双缓冲，前 12 名实发合计）。
// 数据全部经服务层读取：PayrollService::listByPeriod / EmployeeService::findById /
// ReportService::exportPayrollCsv；汇总使用 core::summarizeMonthlyReport 与明细同源。
// 管理员 / 录入员可见；员工不会创建本页，页面不含角色分支。
#include "pages/reports_page.h"

#include "app/services.h"
#include "ui_common.h"
#include "win32_util.h"

#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cwchar>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "comdlg32.lib")

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollReportsPage";
constexpr wchar_t kChartClassName[] = L"PayrollReportChart";

// 控件 ID（1500–1519，仅本页面窗口内有效）
constexpr int kIdTitle = 1500;
constexpr int kIdPeriodLabel = 1501;
constexpr int kIdPeriodEdit = 1502;
constexpr int kIdQueryButton = 1503;
constexpr int kIdExportButton = 1504;
constexpr int kIdSummary = 1505;
constexpr int kIdList = 1506;
constexpr int kIdChart = 1510;

// 布局尺寸（DIP）
constexpr int kMarginDip = 16;
constexpr int kTitleTopDip = 10;
constexpr int kTitleHeightDip = 26;
constexpr int kRowTopDip = 42;
constexpr int kRowHeightDip = 28;
constexpr int kPeriodLabelWidthDip = 56;
constexpr int kPeriodEditLeftDip = 60;
constexpr int kPeriodEditWidthDip = 100;
constexpr int kQueryLeftDip = 170;
constexpr int kQueryWidthDip = 76;
constexpr int kExportLeftDip = 256;
constexpr int kExportWidthDip = 104;
constexpr int kSummaryTopDip = 78;
constexpr int kSummaryHeightDip = 46;
constexpr int kListTopDip = 130;
constexpr int kListHeightDip = 176;   // 836×560 内容区下：列表约 176 DIP，图表约 228 DIP
constexpr int kListMinHeightDip = 70;
constexpr int kChartGapDip = 12;
constexpr int kChartMinHeightDip = 150;
constexpr int kBottomMarginDip = 14;

// 明细列表列（DIP 宽度）
constexpr int kColumnCount = 10;
constexpr int kColumnWidthsDip[kColumnCount] = {68, 76, 84, 88, 76, 74, 82, 78, 80, 86};
constexpr const wchar_t* kColumnTitles[kColumnCount] = {
    L"工号",   L"姓名",   L"基本工资", L"迟到早退次数", L"扣款",
    L"周末加班", L"节假日加班", L"加班费",   L"年度奖励",   L"实发合计"};

// 图表常量
constexpr int kChartMaxBars = 12;
constexpr wchar_t kChartTitle[] = L"月度实发薪资（前 12 名）";
constexpr wchar_t kChartMoreNote[] = L"仅显示前 12 名";
constexpr wchar_t kChartEmptyHint[] = L"该月暂无薪酬数据，请先在「月度结算」执行结算";
constexpr wchar_t kChartTooSmallHint[] = L"窗口过小，无法绘制薪资柱状图";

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

// 柱状图底部标签：过长的姓名/工号截断到 8 个字符（超出部分以省略号结尾）
std::wstring TruncateChartLabel(const std::wstring& text) {
    constexpr std::size_t kMaxChars = 8;
    if (text.size() <= kMaxChars) {
        return text;
    }
    return text.substr(0, kMaxChars - 1) + L"…";
}

// 刻度/紧凑金额文本：整数直接输出整数字符串，非整数保留两位小数
std::wstring FormatAxisTick(double value) {
    const double rounded = std::round(value);
    if (std::fabs(value - rounded) < 0.005) {
        return std::to_wstring(static_cast<long long>(rounded));
    }
    return Utf8ToWide(core::formatMoney(value));
}

} // namespace

// ============================================================================
// 生命周期 / 创建 / 布局
// ============================================================================

ReportsPage::~ReportsPage() {
    ReleaseChartFonts(m_chart_state);
}

const wchar_t* ReportsPage::ClassName() const {
    return kClassName;
}

bool ReportsPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }
    HINSTANCE instance = GetModuleHandleW(nullptr);

    m_title = NewStatic(parent, instance, kIdTitle, L"报表", SS_LEFT | SS_CENTERIMAGE);
    m_period_label = NewStatic(parent, instance, kIdPeriodLabel, L"月份：", SS_LEFT | SS_CENTERIMAGE);
    m_period_edit = NewEdit(parent, instance, kIdPeriodEdit);
    m_query_button = NewButton(parent, instance, kIdQueryButton, L"查询");
    m_export_button = NewButton(parent, instance, kIdExportButton, L"导出 CSV");
    m_summary = NewStatic(parent, instance, kIdSummary, L"该月暂无薪酬数据", SS_LEFT);
    m_list = NewList(parent, instance, kIdList);

    if (m_title == nullptr || m_period_label == nullptr || m_period_edit == nullptr ||
        m_query_button == nullptr || m_export_button == nullptr || m_summary == nullptr ||
        m_list == nullptr) {
        return false;
    }

    InitReportListView(m_list);
    for (int i = 0; i < kColumnCount; ++i) {
        AddListViewColumn(m_list, i, kColumnTitles[i], kColumnWidthsDip[i], dpi());
    }

    const std::wstring defaultMonth = CurrentMonthText();
    SetWindowTextW(m_period_edit, defaultMonth.c_str());

    HWND controls[] = {m_title, m_period_label, m_period_edit, m_query_button,
                       m_export_button, m_summary, m_list};
    for (HWND control : controls) {
        ApplyFont(control);
    }

    // 注册自绘柱状图子窗口类（重复创建页面时类已存在，忽略该错误）
    WNDCLASSEXW chartClass{};
    chartClass.cbSize = sizeof(chartClass);
    chartClass.lpfnWndProc = &ReportsPage::ChartWndProc;
    chartClass.hInstance = instance;
    chartClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    chartClass.hbrBackground = nullptr; // 背景由双缓冲绘制，禁止系统擦除
    chartClass.lpszClassName = kChartClassName;
    if (RegisterClassExW(&chartClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    m_chart = CreateWindowExW(0, kChartClassName, L"",
                              WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, ToMenuId(kIdChart), instance, &m_chart_state);
    if (m_chart == nullptr) {
        return false;
    }
    return true;
}

void ReportsPage::OnLayout(const RECT& client) {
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

    // 标题
    place(m_title, margin, Dip(kTitleTopDip), contentW, Dip(kTitleHeightDip));

    // 月份行：标签 + 输入框 + 查询 + 导出 CSV
    const int rowTop = Dip(kRowTopDip);
    const int rowH = Dip(kRowHeightDip);
    place(m_period_label, margin, rowTop, Dip(kPeriodLabelWidthDip), rowH);
    place(m_period_edit, margin + Dip(kPeriodEditLeftDip), rowTop + Dip(1), Dip(kPeriodEditWidthDip),
          rowH - Dip(2));
    place(m_query_button, margin + Dip(kQueryLeftDip), rowTop, Dip(kQueryWidthDip), rowH);
    place(m_export_button, margin + Dip(kExportLeftDip), rowTop, Dip(kExportWidthDip), rowH);

    // 汇总（两行文本）
    place(m_summary, margin, Dip(kSummaryTopDip), contentW, Dip(kSummaryHeightDip));

    // 明细列表：固定约 176 DIP；窗口过矮时压缩列表，给图表保留最小高度
    const int listTop = Dip(kListTopDip);
    int listH = Dip(kListHeightDip);
    const int fixedBelow = listTop + Dip(kChartGapDip) + Dip(kBottomMarginDip);
    const int chartNeed = Dip(kChartMinHeightDip);
    if (height - fixedBelow - listH < chartNeed) {
        listH = height - fixedBelow - chartNeed;
        if (listH < Dip(kListMinHeightDip)) {
            listH = Dip(kListMinHeightDip);
        }
    }
    if (listH < 0) {
        listH = 0;
    }
    place(m_list, margin, listTop, contentW, listH);

    // 宽窗口时把剩余宽度补给最后一列（实发合计），尽量不出现横向滚动条
    if (m_list != nullptr && listH > 0) {
        int baseWidth = 0;
        for (const int widthDip : kColumnWidthsDip) {
            baseWidth += Dip(widthDip);
        }
        int extra = contentW - baseWidth - Dip(4);
        if (extra < 0) {
            extra = 0;
        }
        ListView_SetColumnWidth(m_list, kColumnCount - 1, Dip(kColumnWidthsDip[kColumnCount - 1]) + extra);
    }

    // 图表：占据列表下方剩余区域，宽度占满
    const int chartTop = listTop + listH + Dip(kChartGapDip);
    int chartH = height - chartTop - Dip(kBottomMarginDip);
    if (chartH < Dip(kChartMinHeightDip)) {
        chartH = Dip(kChartMinHeightDip);
    }
    if (m_chart != nullptr && contentW > 0) {
        MoveWindow(m_chart, margin, chartTop, contentW, chartH, TRUE);
        InvalidateRect(m_chart, nullptr, FALSE);
    }
}

// ============================================================================
// 刷新 / 查询 / 导出
// ============================================================================

void ReportsPage::OnRefresh() {
    if (m_period_edit == nullptr) {
        return;
    }
    std::string period = TrimAscii(GetControlTextUtf8(m_period_edit));
    if (period.empty()) {
        const std::wstring current = CurrentMonthText();
        SetWindowTextW(m_period_edit, current.c_str());
        period = WideToUtf8(current);
    }
    // 切换回本页时静默查询：格式错误/读取失败只显示在页面上，不弹提示框
    RunQuery(period, false);
}

void ReportsPage::OnRoleChanged() {
    // 报表页角色固定（管理员 / 录入员），无需按角色调整控件
}

bool ReportsPage::OnCommand(int id, int code) {
    if (code == BN_CLICKED) {
        if (id == kIdQueryButton) {
            OnQuery();
            return true;
        }
        if (id == kIdExportButton) {
            OnExportCsv();
            return true;
        }
    }
    return false;
}

void ReportsPage::OnQuery() {
    const std::string period = TrimAscii(GetControlTextUtf8(m_period_edit));
    if (!app::isValidMonth(period)) {
        ShowError("月份格式应为 YYYY-MM");
        return;
    }
    const std::wstring widePeriod = Utf8ToWide(period);
    SetWindowTextW(m_period_edit, widePeriod.c_str());
    RunQuery(period, true);
}

void ReportsPage::RunQuery(const std::string& period, bool interactive) {
    m_items.clear();
    m_names.clear();

    if (!app::isValidMonth(period)) {
        FillList();
        SetSummaryText(L"月份格式应为 YYYY-MM（示例：" + CurrentMonthText() + L"）");
        ClearChart(L"月份格式应为 YYYY-MM");
        if (interactive) {
            ShowError("月份格式应为 YYYY-MM");
        }
        return;
    }

    std::string error;
    app::PayrollService payroll(db());
    std::vector<core::PayrollItem> items = payroll.listByPeriod(period, error);
    if (!error.empty()) {
        FillList();
        SetSummaryText(L"读取失败：" + Utf8ToWide(error));
        ClearChart(L"读取失败：" + Utf8ToWide(error));
        if (interactive) {
            ShowError("查询薪酬数据失败：" + error);
        }
        return;
    }

    // 逐条按工号取姓名；失败/找不到时姓名留空（图表标签回退显示工号），不打断查询
    app::EmployeeService employees(db());
    m_items = std::move(items);
    m_names.reserve(m_items.size());
    for (const core::PayrollItem& item : m_items) {
        std::string name;
        std::string findError;
        const std::optional<core::Employee> employee = employees.findById(item.employee_id, findError);
        if (employee.has_value()) {
            name = employee->name;
        }
        m_names.push_back(std::move(name));
    }

    FillList();
    UpdateSummary(period);
    if (m_items.empty()) {
        ClearChart(L""); // 默认空数据提示：该月暂无薪酬数据，请先在「月度结算」执行结算
    } else {
        UpdateChart(m_items, m_names);
    }
}

void ReportsPage::OnExportCsv() {
    const std::string period = TrimAscii(GetControlTextUtf8(m_period_edit));
    if (!app::isValidMonth(period)) {
        ShowError("月份格式应为 YYYY-MM");
        return;
    }

    wchar_t file[MAX_PATH] = L"";
    const std::wstring defaultName = L"payroll-" + Utf8ToWide(period) + L".csv";
    wcscpy_s(file, defaultName.c_str());

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = Handle();
    ofn.lpstrFilter = L"CSV 文件 (*.csv)\0*.csv\0所有文件 (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn) == FALSE) {
        return; // 用户取消
    }

    const std::string pathUtf8 = WideToUtf8(std::wstring(file));
    std::string error;
    app::ReportService report(db());
    if (!report.exportPayrollCsv(period, pathUtf8, error)) {
        ShowError(error.empty() ? "导出 CSV 失败" : error);
        return;
    }
    ShowInfo("CSV 已导出：\n" + pathUtf8);
}

// ============================================================================
// 列表 / 汇总 / 图表数据
// ============================================================================

void ReportsPage::FillList() {
    if (m_list == nullptr) {
        return;
    }
    SendMessageW(m_list, WM_SETREDRAW, FALSE, 0);
    ClearListView(m_list);
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        const core::PayrollItem& item = m_items[i];
        const std::string name = (i < m_names.size()) ? m_names[i] : std::string();
        std::vector<std::wstring> columns;
        columns.reserve(static_cast<std::size_t>(kColumnCount));
        columns.push_back(Utf8ToWide(item.employee_id));
        columns.push_back(Utf8ToWide(name)); // 找不到员工时显示空
        columns.push_back(Utf8ToWide(core::formatMoney(item.base_salary)));
        columns.push_back(std::to_wstring(item.late_early_count));
        columns.push_back(Utf8ToWide(core::formatMoney(item.deduction)));
        columns.push_back(std::to_wstring(item.weekend_overtime_days));
        columns.push_back(std::to_wstring(item.holiday_overtime_days));
        columns.push_back(Utf8ToWide(core::formatMoney(item.overtime_pay)));
        columns.push_back(Utf8ToWide(core::formatMoney(item.bonus)));
        columns.push_back(Utf8ToWide(core::formatMoney(item.total)));
        AppendListViewRow(m_list, columns, 0);
    }
    SendMessageW(m_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(m_list, nullptr, TRUE);
}

void ReportsPage::UpdateSummary(const std::string& period) {
    if (m_items.empty()) {
        SetSummaryText(L"该月暂无薪酬数据");
        return;
    }
    const core::MonthlyReportSummary summary = core::summarizeMonthlyReport(m_items, period);
    std::wstring line1 = L"人数：" + std::to_wstring(summary.employee_count) + L" 人";
    line1 += L"　　基本工资合计：" + Utf8ToWide(core::formatMoney(summary.base_salary_total));
    line1 += L"　　扣款合计：" + Utf8ToWide(core::formatMoney(summary.deduction_total));
    line1 += L"　　加班费合计：" + Utf8ToWide(core::formatMoney(summary.overtime_pay_total));
    std::wstring line2 = L"奖励合计：" + Utf8ToWide(core::formatMoney(summary.bonus_total));
    line2 += L"　　应发合计：" + Utf8ToWide(core::formatMoney(summary.gross_total));
    line2 += L"　　实发合计：" + Utf8ToWide(core::formatMoney(summary.net_total));
    SetSummaryText(line1 + L"\r\n" + line2);
}

void ReportsPage::UpdateChart(const std::vector<core::PayrollItem>& items,
                              const std::vector<std::string>& names) {
    std::vector<ChartEntry> all;
    all.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        const std::string name = (i < names.size()) ? names[i] : std::string();
        ChartEntry entry;
        // 标签优先姓名，姓名为空（未找到员工）时回退工号
        entry.label = TruncateChartLabel(Utf8ToWide(name.empty() ? items[i].employee_id : name));
        entry.value = items[i].total;
        all.push_back(std::move(entry));
    }
    // 按实发合计从高到低排序（相同值保持原顺序），仅保留前 12 名
    std::stable_sort(all.begin(), all.end(), [](const ChartEntry& a, const ChartEntry& b) {
        return a.value > b.value;
    });
    m_chart_state.total_count = static_cast<int>(all.size());
    if (all.size() > static_cast<std::size_t>(kChartMaxBars)) {
        all.resize(static_cast<std::size_t>(kChartMaxBars));
    }
    m_chart_state.entries = std::move(all);
    m_chart_state.hint.clear();
    InvalidateChart();
}

void ReportsPage::ClearChart(const std::wstring& hint) {
    m_chart_state.entries.clear();
    m_chart_state.total_count = 0;
    m_chart_state.hint = hint;
    InvalidateChart();
}

void ReportsPage::InvalidateChart() {
    if (m_chart != nullptr) {
        InvalidateRect(m_chart, nullptr, FALSE);
    }
}

void ReportsPage::SetSummaryText(const std::wstring& text) {
    if (m_summary != nullptr) {
        SetWindowTextW(m_summary, text.c_str());
    }
}

// ============================================================================
// 柱状图子窗口（GDI 双缓冲）
// ============================================================================

void ReportsPage::EnsureChartFonts(ChartState& state, UINT dpi) {
    if (state.title_font == nullptr) {
        state.title_font = win32::CreateTitleFont(dpi);
    }
    if (state.label_font == nullptr) {
        state.label_font = win32::CreateUiFont(dpi);
    }
}

void ReportsPage::ReleaseChartFonts(ChartState& state) {
    if (state.title_font != nullptr) {
        DeleteObject(state.title_font);
        state.title_font = nullptr;
    }
    if (state.label_font != nullptr) {
        DeleteObject(state.label_font);
        state.label_font = nullptr;
    }
}

LRESULT CALLBACK ReportsPage::ChartWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(createStruct->lpCreateParams));
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    auto* state = reinterpret_cast<ChartState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (state == nullptr) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    switch (message) {
    case WM_CREATE: {
        const UINT windowDpi = win32::GetWindowDpi(hwnd);
        state->dpi = (windowDpi != 0) ? windowDpi : 96;
        return 0;
    }
    case WM_SIZE:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1; // 双缓冲自绘，禁止系统擦除背景以避免闪烁
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(hwnd, &ps);
        if (dc != nullptr) {
            PaintChart(hwnd, dc, *state);
            EndPaint(hwnd, &ps);
        }
        return 0;
    }
    case WM_PRINTCLIENT:
        if (wParam != 0) {
            PaintChart(hwnd, reinterpret_cast<HDC>(wParam), *state);
        }
        return 0;
    case WM_NCDESTROY:
        ReleaseChartFonts(*state);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, message, wParam, lParam);
    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

void ReportsPage::PaintChart(HWND hwnd, HDC target_dc, ChartState& state) {
    if (target_dc == nullptr) {
        return;
    }
    RECT client{};
    if (GetClientRect(hwnd, &client) == FALSE) {
        return;
    }
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    const UINT chartDpi = (state.dpi != 0) ? state.dpi : 96;
    auto S = [chartDpi](int dip) {
        return win32::ScaleDip(dip, chartDpi);
    };

    // ---- 双缓冲：内存 DC + 兼容位图 ----
    const HDC dc = CreateCompatibleDC(target_dc);
    if (dc == nullptr) {
        return;
    }
    const HBITMAP bitmap = CreateCompatibleBitmap(target_dc, width, height);
    if (bitmap == nullptr) {
        DeleteDC(dc);
        return;
    }
    const HGDIOBJ oldBitmap = SelectObject(dc, bitmap);

    // 浅色背景
    const HBRUSH background = CreateSolidBrush(RGB(248, 250, 252));
    if (background != nullptr) {
        FillRect(dc, &client, background);
        DeleteObject(background);
    }
    SetBkMode(dc, TRANSPARENT);

    EnsureChartFonts(state, chartDpi);
    HFONT titleFont = (state.title_font != nullptr) ? state.title_font : state.label_font;
    HFONT labelFont = (state.label_font != nullptr) ? state.label_font : state.title_font;

    // ---- 标题与「仅显示前 12 名」角标 ----
    const int margin = S(16);
    const int titleTop = S(10);
    const int titleHeight = S(26);
    const int titleBottom = titleTop + titleHeight;
    const bool truncated = state.total_count > static_cast<int>(state.entries.size());

    if (titleFont != nullptr) {
        SelectObject(dc, titleFont);
    }
    SetTextColor(dc, RGB(15, 23, 42));
    RECT titleRc{margin, titleTop, width - margin - (truncated ? S(120) : 0), titleBottom};
    DrawTextW(dc, kChartTitle, -1, &titleRc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    if (truncated && labelFont != nullptr) {
        SelectObject(dc, labelFont);
        SetTextColor(dc, RGB(180, 83, 9));
        RECT noteRc{width - margin - S(130), titleTop, width - margin, titleBottom};
        DrawTextW(dc, kChartMoreNote, -1, &noteRc,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    // ---- 空数据：居中提示 ----
    if (state.entries.empty()) {
        if (labelFont != nullptr) {
            SelectObject(dc, labelFont);
        }
        SetTextColor(dc, RGB(100, 116, 139));
        RECT hintRc{margin, titleBottom, width - margin, height - margin};
        const std::wstring hint = state.hint.empty() ? std::wstring(kChartEmptyHint) : state.hint;
        DrawTextW(dc, hint.c_str(), -1, &hintRc,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    } else {
        // ---- 绘图区 ----
        int plotLeft = S(78);
        int plotRight = width - S(20);
        int plotTop = titleBottom + S(14);
        int plotBottom = height - S(34);
        if (plotRight - plotLeft < S(120)) {
            plotLeft = S(50);
            plotRight = width - S(10);
        }
        if (plotBottom - plotTop < S(40)) {
            plotTop = titleBottom + S(4);
            plotBottom = height - S(20);
        }

        if (plotRight - plotLeft < S(20) || plotBottom - plotTop < S(16)) {
            if (labelFont != nullptr) {
                SelectObject(dc, labelFont);
            }
            SetTextColor(dc, RGB(100, 116, 139));
            RECT smallRc{margin, titleBottom, width - margin, height - S(4)};
            DrawTextW(dc, kChartTooSmallHint, -1, &smallRc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        } else {
            const int plotW = plotRight - plotLeft;
            const int plotH = plotBottom - plotTop;

            // ---- Y 轴范围：nice 刻度（0..axisMax），并为柱顶金额标签预留顶部留白 ----
            double maxValue = 0.0;
            for (const ChartEntry& entry : state.entries) {
                if (entry.value > maxValue) {
                    maxValue = entry.value;
                }
            }
            double step = 0.25;
            double axisMax = 1.0;
            int tickCount = 4;
            if (maxValue > 0.0) {
                const double raw = maxValue / 4.0;
                const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
                const double fraction = (magnitude > 0.0) ? (raw / magnitude) : 1.0;
                double nice = 10.0;
                if (fraction <= 1.0) {
                    nice = 1.0;
                } else if (fraction <= 2.0) {
                    nice = 2.0;
                } else if (fraction <= 2.5) {
                    nice = 2.5;
                } else if (fraction <= 5.0) {
                    nice = 5.0;
                }
                step = nice * magnitude;
                if (step <= 0.0) {
                    step = 1.0;
                }
                tickCount = static_cast<int>(std::ceil(maxValue / step));
                if (tickCount < 1) {
                    tickCount = 1;
                }
                while (step * static_cast<double>(tickCount) < maxValue * 1.18) {
                    ++tickCount;
                }
                axisMax = step * static_cast<double>(tickCount);
                if (axisMax <= 0.0) {
                    step = 0.25;
                    tickCount = 4;
                    axisMax = 1.0;
                }
            }

            // ---- 网格线 / 刻度 / 坐标轴 ----
            const HPEN gridPen = CreatePen(PS_SOLID, 1, RGB(226, 232, 240));
            const HPEN axisPen = CreatePen(PS_SOLID, 1, RGB(100, 116, 139));
            HGDIOBJ oldPen = nullptr;
            if (gridPen != nullptr) {
                oldPen = SelectObject(dc, gridPen);
            } else if (axisPen != nullptr) {
                oldPen = SelectObject(dc, axisPen);
            }
            HGDIOBJ oldFont = nullptr;
            if (labelFont != nullptr) {
                oldFont = SelectObject(dc, labelFont);
            }

            const int tickH = S(18);
            for (int i = 0; i <= tickCount; ++i) {
                const double tickValue = step * static_cast<double>(i);
                int y = plotBottom - static_cast<int>(
                                           std::lround((tickValue / axisMax) * static_cast<double>(plotH)));
                if (i == 0) {
                    y = plotBottom;
                } else if (i == tickCount) {
                    y = plotTop;
                }
                if (i == 0) {
                    if (axisPen != nullptr) {
                        SelectObject(dc, axisPen);
                    }
                } else if (gridPen != nullptr) {
                    SelectObject(dc, gridPen);
                }
                MoveToEx(dc, plotLeft, y, nullptr);
                LineTo(dc, plotRight, y);

                const std::wstring tickText = FormatAxisTick(tickValue);
                SetTextColor(dc, RGB(100, 116, 139));
                RECT tickRc{0, y - tickH / 2, plotLeft - S(8), y + tickH / 2};
                DrawTextW(dc, tickText.c_str(), -1, &tickRc,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            // Y 轴竖线
            if (axisPen != nullptr) {
                SelectObject(dc, axisPen);
                MoveToEx(dc, plotLeft, plotTop, nullptr);
                LineTo(dc, plotLeft, plotBottom);
            }

            // ---- 柱子 + 柱顶金额 + 底部标签 ----
            const int barCount = static_cast<int>(state.entries.size());
            const double slotWidth = static_cast<double>(plotW) / static_cast<double>(barCount);
            const int valueH = S(16);
            const int labelH = S(18);

            for (int i = 0; i < barCount; ++i) {
                const ChartEntry& entry = state.entries[static_cast<std::size_t>(i)];
                const int slotLeft = plotLeft + static_cast<int>(std::lround(slotWidth * static_cast<double>(i)));
                const int slotRight = plotLeft + static_cast<int>(std::lround(slotWidth * static_cast<double>(i + 1)));
                const int slotW = (slotRight > slotLeft) ? (slotRight - slotLeft) : 1;

                int barH = 0;
                if (entry.value > 0.0 && axisMax > 0.0) {
                    barH = static_cast<int>(std::lround((entry.value / axisMax) * static_cast<double>(plotH)));
                    if (barH < 1) {
                        barH = 1;
                    }
                    if (barH > plotH) {
                        barH = plotH;
                    }
                }
                int barW = static_cast<int>(std::lround(slotWidth * 0.62));
                if (barW < 2) {
                    barW = 2;
                }
                if (barW > slotW - S(2)) {
                    barW = (slotW - S(2) > 2) ? (slotW - S(2)) : 2;
                }
                const int barLeft = slotLeft + (slotW - barW) / 2;
                const int barTop = plotBottom - barH;

                if (barH > 0) {
                    // 前三名用青绿系突出，其余深蓝
                    COLORREF barColor = RGB(37, 99, 235);
                    if (i == 0) {
                        barColor = RGB(13, 148, 136);
                    } else if (i == 1) {
                        barColor = RGB(20, 184, 166);
                    } else if (i == 2) {
                        barColor = RGB(14, 116, 144);
                    }
                    const HBRUSH barBrush = CreateSolidBrush(barColor);
                    if (barBrush != nullptr) {
                        const RECT barRc{barLeft, barTop, barLeft + barW, plotBottom};
                        FillRect(dc, &barRc, barBrush);
                        DeleteObject(barBrush);
                    }
                }

                // 柱顶金额（两位小数；槽宽不足时退回整数；顶部无空间时画在柱内/绘图区顶部）
                std::wstring valueText = Utf8ToWide(core::formatMoney(entry.value));
                if (labelFont != nullptr) {
                    SIZE textSize{};
                    if (GetTextExtentPoint32W(dc, valueText.c_str(), static_cast<int>(valueText.size()),
                                              &textSize) != FALSE &&
                        textSize.cx > slotW) {
                        valueText = FormatAxisTick(entry.value);
                    }
                }
                int valueTop = barTop - valueH;
                COLORREF valueColor = RGB(30, 41, 59);
                if (valueTop < plotTop) {
                    if (barH >= valueH + S(2)) {
                        valueTop = barTop + S(1);
                        valueColor = RGB(255, 255, 255);
                    } else {
                        valueTop = plotTop;
                    }
                }
                SetTextColor(dc, valueColor);
                RECT valueRc{slotLeft, valueTop, slotRight, valueTop + valueH};
                DrawTextW(dc, valueText.c_str(), -1, &valueRc,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                // 底部标签（姓名或工号，过长已截断）
                SetTextColor(dc, RGB(51, 65, 85));
                RECT labelRc{slotLeft, plotBottom + S(4), slotRight, plotBottom + S(4) + labelH};
                DrawTextW(dc, entry.label.c_str(), -1, &labelRc,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }

            if (oldFont != nullptr) {
                SelectObject(dc, oldFont);
            }
            if (oldPen != nullptr) {
                SelectObject(dc, oldPen);
            }
            if (gridPen != nullptr) {
                DeleteObject(gridPen);
            }
            if (axisPen != nullptr) {
                DeleteObject(axisPen);
            }
        }
    }

    // ---- 一次性提交到屏幕 ----
    BitBlt(target_dc, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

} // namespace payroll::ui
