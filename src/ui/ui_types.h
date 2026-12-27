// PayrollWin32 · 界面层公共枚举与角色文本
#pragma once

namespace payroll::ui {

// 左侧导航页索引，与 ListBox 项顺序一一对应。
enum class NavPage : int {
    Dashboard = 0,
    Employees,
    Attendance,
    SalarySettings,
    MonthlySettlement,
    Complaints,
    Reports,
    Count,
};

// 当前角色；顺序与顶栏角色下拉框一致。
enum class UserRole : int {
    Admin = 0,
    Clerk,
    Employee,
    Count,
};

inline const char* RoleCode(UserRole role) {
    switch (role) {
    case UserRole::Admin:
        return "admin";
    case UserRole::Clerk:
        return "clerk";
    case UserRole::Employee:
        return "employee";
    default:
        return "employee";
    }
}

inline const wchar_t* RoleDisplayName(UserRole role) {
    switch (role) {
    case UserRole::Admin:
        return L"管理员";
    case UserRole::Clerk:
        return L"录入员";
    case UserRole::Employee:
        return L"员工";
    default:
        return L"员工";
    }
}

}  // namespace payroll::ui
