// PayrollWin32 · 员工档案页面（查询 / 新增 / 编辑 / 停用或恢复 / 员工账号密码 / 我的信息只读）
#pragma once

#include "core/model.h"
#include "page_base.h"

#include <string>
#include <vector>

namespace payroll::ui {

class EmployeesPage : public PageBase {
public:
    EmployeesPage() = default;

protected:
    const wchar_t* ClassName() const override;
    bool OnCreate() override;
    void OnLayout(const RECT& client) override;
    void OnRefresh() override;
    void OnRoleChanged() override;
    bool OnCommand(int id, int code) override;
    bool OnNotify(NMHDR* header) override;

private:
    enum class Mode { New, Edit };

    bool IsEditableRole() const;
    bool IsAdminRole() const;
    // 按角色统一显示/隐藏控件（不使用 EnableWindow 区分角色），并在可见性变化后重新布局。
    void ApplyRoleVisibility();
    // 员工角色只读详情：按当前登录账号绑定的工号查询并显示「我的信息」。
    void RefreshReadonlyInfo();
    void RelayoutPage();
    void UpdateToggleButton();
    void ReloadList(bool resetForm);
    void ResetToNew(bool focusId);
    void LoadEmployeeIntoForm(int row);
    void OnSave();
    void OnToggleActive();

    // 顶部标题
    HWND m_title = nullptr;
    HWND m_desc = nullptr;

    // 查询/筛选工具条
    HWND m_lblSearch = nullptr;
    HWND m_editSearch = nullptr;
    HWND m_lblFilter = nullptr;
    HWND m_comboFilter = nullptr;
    HWND m_lblLevel = nullptr;
    HWND m_comboLevel = nullptr;

    // 操作按钮
    HWND m_btnQuery = nullptr;
    HWND m_btnNew = nullptr;
    HWND m_btnSave = nullptr;
    HWND m_btnToggle = nullptr;
    HWND m_btnClear = nullptr;

    // 列表与右侧表单
    HWND m_list = nullptr;
    HWND m_group = nullptr;
    HWND m_lblId = nullptr;
    HWND m_editId = nullptr;
    HWND m_lblIdCard = nullptr;
    HWND m_editIdCard = nullptr;
    HWND m_lblName = nullptr;
    HWND m_editName = nullptr;
    HWND m_lblGender = nullptr;
    HWND m_comboGender = nullptr;
    HWND m_lblLevelField = nullptr;
    HWND m_comboLevelField = nullptr;
    HWND m_lblStatusTitle = nullptr;
    HWND m_lblStatus = nullptr;
    HWND m_lblPassword = nullptr;
    HWND m_editPassword = nullptr;
    HWND m_lblHint = nullptr;

    // 员工角色只读详情（「我的信息」，仅员工角色显示）
    HWND m_readonlyInfo = nullptr;

    // 数据缓存（行索引与 m_items 下标一一对应，不使用 lParam 存指针）
    std::vector<core::Employee> m_items;
    int m_selectedIndex = -1;
    Mode m_mode = Mode::New;
    core::Employee m_editingEmployee; // 编辑态原值：保留 active / created_at
    bool m_populating = false;        // 程序性刷新列表/选中时屏蔽 LVN_ITEMCHANGED
};

} // namespace payroll::ui
