// PayrollWin32 · 投诉管理页面（提交投诉 / 按状态筛选 / 管理员处理）
#pragma once

#include <string>
#include <vector>

#include "core/model.h"
#include "page_base.h"

namespace payroll::ui {

class ComplaintsPage final : public PageBase {
public:
    ComplaintsPage() = default;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;
    void OnRoleChanged() override;
    bool OnCommand(int id, int code) override;

private:
    // 按角色显示/隐藏控件（员工隐藏处理投诉区与提交工号输入），可见性变化后重跑布局。
    // 返回是否发生了角色可见性变化。
    bool ApplyRoleVisibility();
    int CurrentFilter() const;
    void RefreshList();
    void FillList();
    void OnSubmit();
    void OnResolve();

    std::vector<core::Complaint> m_complaints;

    HWND m_title = nullptr;
    HWND m_filterLabel = nullptr;
    HWND m_filterCombo = nullptr;
    HWND m_refreshButton = nullptr;
    HWND m_list = nullptr;

    // 提交投诉区（所有角色可用）
    HWND m_submitCaption = nullptr;
    HWND m_submitEmpLabel = nullptr;
    HWND m_submitEmpEdit = nullptr;
    HWND m_submitDateLabel = nullptr;
    HWND m_submitDateEdit = nullptr;
    HWND m_submitContentLabel = nullptr;
    HWND m_submitContentEdit = nullptr;
    HWND m_submitButton = nullptr;

    // 处理投诉区（仅管理员可操作）
    HWND m_resolveCaption = nullptr;
    HWND m_resolveMsgLabel = nullptr;
    HWND m_resolveMsgEdit = nullptr;
    HWND m_resolveDateLabel = nullptr;
    HWND m_resolveDateEdit = nullptr;
    HWND m_resolveButton = nullptr;

    // 角色可见性已应用状态（用于判断是否需要重跑布局）
    bool m_visibilityApplied = false;
    bool m_lastAdmin = false;
    bool m_lastEmployee = false;
};

} // namespace payroll::ui
