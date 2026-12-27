// PayrollWin32 · 仪表盘页面（只读数据概览）
#pragma once

#include "page_base.h"

#include <string>

namespace payroll::ui {

class DashboardPage : public PageBase {
public:
    DashboardPage() = default;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;

private:
    void RefreshStats();

    HWND m_title = nullptr;
    HWND m_desc = nullptr;
    HWND m_group = nullptr;
    HWND m_lblActive = nullptr;
    HWND m_lblMonth = nullptr;
    HWND m_lblAttendance = nullptr;
    HWND m_lblPayroll = nullptr;
    HWND m_lblComplaint = nullptr;
    HWND m_hint = nullptr;
};

} // namespace payroll::ui
