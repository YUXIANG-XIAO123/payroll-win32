// PayrollWin32 · 报表页面（M4：月度汇总、明细列表、GDI 双缓冲薪资柱状图、CSV 导出）
//
// 页面结构（自上而下）：
//   1. 标题「报表」；
//   2. 一行控件：月份（YYYY-MM）输入框 +「查询」+「导出 CSV」；
//   3. 汇总 STATIC（人数 / 基本工资合计 / 扣款合计 / 加班费合计 / 奖励合计 / 应发合计 / 实发合计）；
//   4. 明细 ListView（工号、姓名、基本工资、迟到早退次数、扣款、周末加班、节假日加班、加班费、年度奖励、实发合计）；
//   5. 自绘柱状图子窗口（独立窗口类 PayrollReportChart，GDI 双缓冲，前 12 名实发薪资）。
// 管理员 / 录入员可见；员工不会创建该页，页面内不含角色分支逻辑。
#pragma once

#include <string>
#include <vector>

#include "core/model.h"
#include "page_base.h"

namespace payroll::ui {

class ReportsPage final : public PageBase {
public:
    ReportsPage() = default;
    ~ReportsPage() override;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;
    void OnRoleChanged() override;
    bool OnCommand(int id, int code) override;

private:
    // 柱状图单根柱的数据（已按实发合计降序裁剪）
    struct ChartEntry {
        std::wstring label;
        double value = 0.0;
    };

    // 柱状图子窗口状态：通过 GWLP_USERDATA 挂到子窗口（指向本页面成员，生命周期长于子窗口）
    struct ChartState {
        std::vector<ChartEntry> entries; // 至多 12 条，按 value 降序
        int total_count = 0;             // 该月明细总人数（用于「仅显示前 12 名」提示）
        std::wstring hint;               // 空数据时的提示文本；空串表示使用默认文案
        UINT dpi = 96;
        HFONT title_font = nullptr;
        HFONT label_font = nullptr;
    };

    // ---- 柱状图子窗口 ----
    static LRESULT CALLBACK ChartWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    static void EnsureChartFonts(ChartState& state, UINT dpi);
    static void ReleaseChartFonts(ChartState& state);
    // 双缓冲绘制到 target_dc（内存 DC 绘制完成后一次性 BitBlt）
    static void PaintChart(HWND hwnd, HDC target_dc, ChartState& state);

    // ---- 业务操作 ----
    void OnQuery();
    void OnExportCsv();
    // 按 period 读取已结算明细 + 员工姓名，刷新列表/汇总/图表；interactive=false 时不弹错误框。
    void RunQuery(const std::string& period, bool interactive);
    void FillList();
    void UpdateSummary(const std::string& period);
    void UpdateChart(const std::vector<core::PayrollItem>& items,
                     const std::vector<std::string>& names);
    void ClearChart(const std::wstring& hint);
    void InvalidateChart();
    void SetSummaryText(const std::wstring& text);

    HWND m_title = nullptr;
    HWND m_period_label = nullptr;
    HWND m_period_edit = nullptr;
    HWND m_query_button = nullptr;
    HWND m_export_button = nullptr;
    HWND m_summary = nullptr;
    HWND m_list = nullptr;
    HWND m_chart = nullptr;

    ChartState m_chart_state;
    std::vector<core::PayrollItem> m_items;
    std::vector<std::string> m_names; // 与 m_items 对齐的姓名（查询失败/找不到时为空串）
};

} // namespace payroll::ui
