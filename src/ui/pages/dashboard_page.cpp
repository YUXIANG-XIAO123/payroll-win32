// PayrollWin32 · 仪表盘页面实现
//
// 只读展示：在职员工数、本月月份、本月考勤记录数、本月结算状态、未解决投诉数。
// 全部数据经 App 服务层读取（EmployeeService / AttendanceService / PayrollService / ComplaintService）。
#include "pages/dashboard_page.h"

#include "app/services.h"
#include "ui_common.h"

#include <windows.h>

#include <string>
#include <vector>

namespace payroll::ui {
namespace {

constexpr wchar_t kClassName[] = L"PayrollDashboardPage";

// 控件 ID（1100–1109）
constexpr int kIdTitle = 1100;      // 页面标题 STATIC
constexpr int kIdDesc = 1101;       // 页面说明 STATIC
constexpr int kIdGroup = 1102;      // 分组框「数据概览」
constexpr int kIdActive = 1103;     // 在职员工数
constexpr int kIdMonth = 1104;      // 本月月份
constexpr int kIdAttendance = 1105; // 本月考勤记录数
constexpr int kIdPayroll = 1106;    // 本月结算状态
constexpr int kIdComplaint = 1107;  // 未解决投诉数
constexpr int kIdHint = 1108;       // 底部操作提示

// 布局尺寸（DIP）
constexpr int kMarginDip = 16;
constexpr int kTopDip = 12;
constexpr int kTitleHeightDip = 30;
constexpr int kDescGapDip = 4;
constexpr int kDescHeightDip = 22;
constexpr int kGroupTopDip = 86;
constexpr int kGroupHeaderDip = 28;
constexpr int kGroupRowHeightDip = 32;
constexpr int kGroupRowGapDip = 4;
constexpr int kGroupPaddingDip = 16;
constexpr int kGroupMinHeightDip = 120;
constexpr int kGroupHintGapDip = 12;
constexpr int kHintHeightDip = 24;

HWND CreateChild(HWND parent, const wchar_t* className, const wchar_t* text, DWORD style, int id) {
    return CreateWindowExW(0, className, text, style, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

HWND MakeStatic(HWND parent, int id, const wchar_t* text) {
    return CreateChild(parent, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, id);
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

} // namespace

const wchar_t* DashboardPage::ClassName() const {
    return kClassName;
}

bool DashboardPage::OnCreate() {
    HWND parent = Handle();
    if (parent == nullptr) {
        return false;
    }

    m_title = MakeStatic(parent, kIdTitle, L"仪表盘");
    m_desc = MakeStatic(parent, kIdDesc, L"当前数据概览（本月按系统本地时间计算）");
    m_group = CreateChild(parent, L"BUTTON", L"数据概览", WS_CHILD | WS_VISIBLE | BS_GROUPBOX, kIdGroup);
    m_lblActive = MakeStatic(parent, kIdActive, L"在职员工数：—");
    m_lblMonth = MakeStatic(parent, kIdMonth, L"本月月份：—");
    m_lblAttendance = MakeStatic(parent, kIdAttendance, L"本月考勤记录数：—");
    m_lblPayroll = MakeStatic(parent, kIdPayroll, L"本月结算状态：—");
    m_lblComplaint = MakeStatic(parent, kIdComplaint, L"未解决投诉数：—");
    m_hint = MakeStatic(parent, kIdHint, L"左侧选择员工档案、考勤管理、月度结算等页面开始操作。");

    if (m_title == nullptr || m_desc == nullptr || m_group == nullptr || m_lblActive == nullptr ||
        m_lblMonth == nullptr || m_lblAttendance == nullptr || m_lblPayroll == nullptr ||
        m_lblComplaint == nullptr || m_hint == nullptr) {
        return false;
    }

    ApplyFont(m_title);
    ApplyFont(m_desc);
    ApplyFont(m_group);
    ApplyFont(m_lblActive);
    ApplyFont(m_lblMonth);
    ApplyFont(m_lblAttendance);
    ApplyFont(m_lblPayroll);
    ApplyFont(m_lblComplaint);
    ApplyFont(m_hint);
    return true;
}

void DashboardPage::OnLayout(const RECT& client) {
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0 || m_title == nullptr || m_hint == nullptr) {
        return;
    }

    const int margin = Dip(kMarginDip);
    int contentW = width - 2 * margin;
    if (contentW < 0) {
        contentW = 0;
    }

    // 顶部标题 + 说明
    int y = Dip(kTopDip);
    const int titleH = Dip(kTitleHeightDip);
    MoveWindow(m_title, margin, y, contentW, titleH, TRUE);
    y += titleH + Dip(kDescGapDip);
    const int descH = Dip(kDescHeightDip);
    MoveWindow(m_desc, margin, y, contentW, descH, TRUE);

    // 底部提示（贴底）
    const int hintH = Dip(kHintHeightDip);
    int hintTop = height - margin - hintH;
    if (hintTop < 0) {
        hintTop = 0;
    }
    MoveWindow(m_hint, margin, hintTop, contentW, hintH, TRUE);

    // 数据概览分组框：占据标题与底部提示之间
    const int groupTop = Dip(kGroupTopDip);
    int groupBottom = hintTop - Dip(kGroupHintGapDip);
    const int groupMinBottom = groupTop + Dip(kGroupMinHeightDip);
    if (groupBottom < groupMinBottom) {
        groupBottom = groupMinBottom;
    }
    const int groupH = groupBottom - groupTop;
    MoveWindow(m_group, margin, groupTop, contentW, groupH, TRUE);

    const int groupPad = Dip(kGroupPaddingDip);
    int labelW = contentW - 2 * groupPad;
    if (labelW < 0) {
        labelW = 0;
    }
    const int rowStep = Dip(kGroupRowHeightDip);
    const int rowH = rowStep - Dip(kGroupRowGapDip);
    HWND labels[] = {m_lblActive, m_lblMonth, m_lblAttendance, m_lblPayroll, m_lblComplaint};
    const int rowTop = groupTop + Dip(kGroupHeaderDip);
    for (int i = 0; i < static_cast<int>(sizeof(labels) / sizeof(labels[0])); ++i) {
        MoveWindow(labels[i], margin + groupPad, rowTop + i * rowStep, labelW, rowH, TRUE);
    }
}

void DashboardPage::OnRefresh() {
    RefreshStats();
}

void DashboardPage::RefreshStats() {
    if (Handle() == nullptr) {
        return;
    }
    const std::string period = currentMonthText();
    std::string error;

    // 1) 在职员工数
    app::EmployeeService employeeService(db());
    data::EmployeeFilter employeeFilter;
    employeeFilter.onlyActive = true;
    error.clear();
    const std::vector<core::Employee> activeEmployees = employeeService.list(employeeFilter, error);
    if (error.empty()) {
        SetControlTextUtf8(m_lblActive, "在职员工数：" + std::to_string(activeEmployees.size()) + " 人");
    } else {
        SetControlTextUtf8(m_lblActive, "在职员工数：读取失败：" + error);
    }

    // 2) 本月月份（系统本地时间）
    SetControlTextUtf8(m_lblMonth, "本月月份：" + period);

    // 3) 本月考勤记录数
    app::AttendanceService attendanceService(db());
    data::AttendanceFilter attendanceFilter;
    attendanceFilter.period = period;
    attendanceFilter.employeeId.clear();
    error.clear();
    const std::vector<core::AttendanceRecord> records = attendanceService.list(attendanceFilter, error);
    if (error.empty()) {
        SetControlTextUtf8(m_lblAttendance, "本月考勤记录数：" + std::to_string(records.size()) + " 条");
    } else {
        SetControlTextUtf8(m_lblAttendance, "本月考勤记录数：读取失败：" + error);
    }

    // 4) 本月是否已结算
    app::PayrollService payrollService(db());
    error.clear();
    const std::vector<core::PayrollItem> payrollItems = payrollService.listByPeriod(period, error);
    if (!error.empty()) {
        SetControlTextUtf8(m_lblPayroll, "本月结算状态：读取失败：" + error);
    } else if (payrollItems.empty()) {
        SetControlTextUtf8(m_lblPayroll, "本月结算状态：未结算（" + period + "）");
    } else {
        SetControlTextUtf8(m_lblPayroll, "本月结算状态：已结算，共 " + std::to_string(payrollItems.size()) +
                                           " 人（" + period + "）");
    }

    // 5) 未解决投诉数（solvedFilter = 0 仅未解决）
    app::ComplaintService complaintService(db());
    error.clear();
    const std::vector<core::Complaint> complaints = complaintService.list(0, error);
    if (error.empty()) {
        SetControlTextUtf8(m_lblComplaint, "未解决投诉数：" + std::to_string(complaints.size()) + " 条");
    } else {
        SetControlTextUtf8(m_lblComplaint, "未解决投诉数：读取失败：" + error);
    }
}

} // namespace payroll::ui
