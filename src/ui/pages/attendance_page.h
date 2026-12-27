// PayrollWin32 · 考勤管理页面（按月份/员工查询，统计，录入/修改/删除）
// 角色可见：管理员/录入员显示完整筛选与录入表单；员工隐藏表单，仅按月份查看本人考勤。
#pragma once

#include "core/model.h"
#include "page_base.h"

#include <string>
#include <vector>

namespace payroll::ui {

class AttendancePage : public PageBase {
public:
    AttendancePage() = default;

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
    // 按角色显示/隐藏控件（员工隐藏工号筛选与整个录入表单），可见性变化后重跑布局。
    // 返回是否发生了角色可见性变化。
    bool ApplyRoleVisibility();
    void ReloadList(bool resetForm);
    void ResetToNew(bool focusEmployee);
    void LoadRecordIntoForm(int row);
    void UpdateStatsText();
    void OnSave();
    void OnDelete();

    // 顶部标题
    HWND m_title = nullptr;
    HWND m_desc = nullptr;

    // 筛选条
    HWND m_lblMonth = nullptr;
    HWND m_editMonth = nullptr;
    HWND m_lblEmployee = nullptr;
    HWND m_editEmployee = nullptr;
    HWND m_btnQuery = nullptr;
    HWND m_lblStats = nullptr;

    // 列表与右侧表单
    HWND m_list = nullptr;
    HWND m_group = nullptr;
    HWND m_lblFormEmp = nullptr;
    HWND m_editFormEmp = nullptr;
    HWND m_lblFormDate = nullptr;
    HWND m_editFormDate = nullptr;
    HWND m_lblFormStatus = nullptr;
    HWND m_comboStatus = nullptr;
    HWND m_lblFormLate = nullptr;
    HWND m_editFormLate = nullptr;
    HWND m_lblFormEarly = nullptr;
    HWND m_editFormEarly = nullptr;
    HWND m_lblFormNote = nullptr;
    HWND m_editFormNote = nullptr;
    HWND m_btnSave = nullptr;
    HWND m_btnDelete = nullptr;
    HWND m_btnClear = nullptr;
    HWND m_lblHint = nullptr;

    // 数据缓存（行索引与 m_records 下标一一对应，不使用 lParam 存指针）
    std::vector<core::AttendanceRecord> m_records;
    core::AttendanceRecord m_editingRecord; // 编辑态原值：保留 id / employee_id / work_date / created_at
    int m_selectedIndex = -1;
    Mode m_mode = Mode::New;
    bool m_populating = false; // 程序性刷新列表/选中时屏蔽 LVN_ITEMCHANGED

    // 角色可见性已应用状态（用于判断是否需要重跑布局）
    bool m_visibilityApplied = false;
    bool m_lastEmployeeMode = false;
};

} // namespace payroll::ui
