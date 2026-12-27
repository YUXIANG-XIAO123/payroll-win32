// PayrollWin32 · 报表页面（M3 占位；M4 接入月度汇总、CSV 导出与薪资柱状图）
#pragma once

#include "page_base.h"

namespace payroll::ui {

class ReportsPage final : public PageBase {
public:
    ReportsPage() = default;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;
    void OnRoleChanged() override;

private:
    HWND m_title = nullptr;
    HWND m_desc = nullptr;
    HWND m_hint = nullptr;
};

} // namespace payroll::ui
