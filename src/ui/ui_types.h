// PayrollWin32 · 界面层公共枚举、角色文本与登录会话
#pragma once

#include <string>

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
    System,
    Count,
};

// 当前角色；顺序与角色显示相关映射一致。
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

inline UserRole RoleFromCode(const std::string& code) {
    if (code == "admin") {
        return UserRole::Admin;
    }
    if (code == "clerk") {
        return UserRole::Clerk;
    }
    return UserRole::Employee;
}

// 登录成功后传递给主窗口的会话信息。
struct LoginSession {
    std::string username;
    std::string displayName;
    std::string role;       // admin / clerk / employee
    std::string employeeId; // 可空
    UserRole roleEnum = UserRole::Employee;
};

}  // namespace payroll::ui
