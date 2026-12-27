// PayrollWin32 · 核心领域模型（纯 C++17，不依赖 Win32 / SQLite）
// 字段与 db/schema.sql 对齐；时间为空串时对应数据库 NULL。
#pragma once

#include <optional>
#include <string>

namespace payroll::core {

// 考勤状态（与 attendance.status 0..5 一致）
enum class AttendanceStatus : int {
    Normal = 0,          // 正常
    LateOrEarly = 1,     // 迟到早退
    Leave = 2,           // 请假
    WeekendOvertime = 3, // 周末加班
    HolidayOff = 4,      // 节假日放假
    HolidayOvertime = 5, // 节假日加班
};

inline bool isKnownAttendanceStatus(AttendanceStatus status) {
    const int value = static_cast<int>(status);
    return value >= 0 && value <= 5;
}

inline const char* attendanceStatusText(AttendanceStatus status) {
    switch (status) {
    case AttendanceStatus::Normal:
        return u8"正常";
    case AttendanceStatus::LateOrEarly:
        return u8"迟到早退";
    case AttendanceStatus::Leave:
        return u8"请假";
    case AttendanceStatus::WeekendOvertime:
        return u8"周末加班";
    case AttendanceStatus::HolidayOff:
        return u8"节假日放假";
    case AttendanceStatus::HolidayOvertime:
        return u8"节假日加班";
    }
    return u8"未知";
}

// 性别（employees.gender 存中文文本：男 / 女 / 其他）
enum class Gender { Male, Female, Other };

inline const char* genderToText(Gender gender) {
    switch (gender) {
    case Gender::Male:
        return u8"男";
    case Gender::Female:
        return u8"女";
    case Gender::Other:
        return u8"其他";
    }
    return u8"其他";
}

inline std::optional<Gender> genderFromText(const std::string& text) {
    if (text == u8"男") {
        return Gender::Male;
    }
    if (text == u8"女") {
        return Gender::Female;
    }
    if (text == u8"其他") {
        return Gender::Other;
    }
    return std::nullopt;
}

// 员工档案（employees）
struct Employee {
    std::string id;         // 工号（主键，不可修改）
    std::string id_card;    // 身份证号（唯一）
    std::string name;       // 姓名
    Gender gender = Gender::Male;
    int position_level = 1; // 职位级别 1..10
    bool active = true;     // 在职 true / 离职 false
    std::string created_at;
    std::string updated_at;
};

// 考勤记录（attendance）；late_start / early_end 空串表示未填写（数据库 NULL）
struct AttendanceRecord {
    long long id = 0;
    std::string employee_id;
    std::string work_date; // YYYY-MM-DD
    AttendanceStatus status = AttendanceStatus::Normal;
    std::string late_start; // HH:MM 或空
    std::string early_end;  // HH:MM 或空
    std::string note;
    std::string created_at;
    std::string updated_at;
};

// 薪酬等级（salary_levels，级别 1..10）
struct SalaryLevel {
    int level = 0;
    double amount = 0.0;
};

// 出勤奖励等级（bonus_levels，级别 1..3）
struct BonusLevel {
    int level = 0;
    double amount = 0.0;
};

// 月度考勤统计（已按员工 + 月份过滤后的口径）
struct MonthlyAttendanceStats {
    int late_early_count = 0;      // 扣款口径次数：迟到非空计 1 + 早退非空计 1（仅 status=1）
    int weekend_overtime_days = 0; // 周末加班天数（status=3）
    int holiday_overtime_days = 0; // 节假日加班天数（status=5）
};

// 月度薪酬记录（payroll 结算快照）
struct PayrollItem {
    std::string period; // YYYY-MM
    std::string employee_id;
    double base_salary = 0.0;        // 当月基本工资快照
    int late_early_count = 0;        // 扣款口径的迟到早退次数
    double deduction = 0.0;          // 迟到早退扣款
    int weekend_overtime_days = 0;   // 周末加班天数
    int holiday_overtime_days = 0;   // 节假日加班天数
    double overtime_pay = 0.0;       // 加班费合计
    std::optional<int> bonus_level;  // 年度奖励等级（仅 12 月有值）
    double bonus = 0.0;              // 年度奖励金额（仅 12 月，其余 0）
    double total = 0.0;              // 实发合计
    std::string generated_at;        // 由数据层写入
};

// 投诉（complaints）；handled_date 空串表示未处理（数据库 NULL）
struct Complaint {
    long long id = 0;
    std::string employee_id;
    std::string content;
    std::string created_date;    // YYYY-MM-DD
    std::string handling_message;
    std::string handled_date;    // YYYY-MM-DD 或空
    bool is_solved = false;      // 未解决 false / 已解决 true
};

// 系统账号（users）：登录界面与角色身份切换的依据
struct UserAccount {
    std::string username;      // 登录账号（主键）
    std::string password_hash; // SHA-256(salt + ":" + password) 的十六进制小写
    std::string salt;          // 16 字节随机盐的十六进制小写（32 字符）
    std::string role;          // "admin" / "clerk" / "employee"
    std::string display_name;  // 显示名称
    std::string employee_id;   // 员工角色可关联工号，空串表示未绑定
    bool active = true;
    std::string created_at;
    std::string updated_at;
};

} // namespace payroll::core
