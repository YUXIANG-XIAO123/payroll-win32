// PayrollWin32 · 月度结算页面（预览 / 执行结算 / 查看已结算明细）
#pragma once

#include <string>
#include <vector>

#include "core/model.h"
#include "page_base.h"

namespace payroll::ui {

class PayrollPage final : public PageBase {
public:
    PayrollPage() = default;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;
    void OnRoleChanged() override;
    bool OnCommand(int id, int code) override;

private:
    // 按角色显示/隐藏控件（员工隐藏「执行结算」，「预览」改为「查询」），可见性变化后重跑布局。
    // 返回是否发生了角色可见性变化。
    bool ApplyRoleVisibility();
    void RefreshFromSaved();
    void RefreshOwnPayroll(); // 员工模式：只读查询本人月度薪酬
    void FillList();
    void UpdateSummary(const std::string& period);
    void SetSummaryText(const std::wstring& text);
    void SetStateText(const std::wstring& text);
    bool ReadPeriod(std::string& period) const;
    void OnPreview();
    void OnGenerate();

    std::vector<core::PayrollItem> m_items;
    // 最近一次成功预览的结果正显示在列表中（仅管理员/录入员预览分支使用）
    bool m_showingPreview = false;

    HWND m_title = nullptr;
    HWND m_periodLabel = nullptr;
    HWND m_periodEdit = nullptr;
    HWND m_previewButton = nullptr;
    HWND m_generateButton = nullptr;
    HWND m_summary = nullptr;
    HWND m_state = nullptr;
    HWND m_list = nullptr;

    // 角色可见性已应用状态（用于判断是否需要重跑布局）
    bool m_visibilityApplied = false;
    bool m_lastEmployeeMode = false;
};

} // namespace payroll::ui
