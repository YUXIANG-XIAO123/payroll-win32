// PayrollWin32 · 薪酬 / 考勤 / 奖励核心规则（纯函数，不依赖 Win32 / SQLite，可单测）
// 口径来源：docs/01-requirements.md 第 4 节（4.1–4.5）。
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "money.h"
#include "model.h"

namespace payroll::core {

// ---- 基础参数（4.1）----
inline constexpr int kPayrollDaysPerMonth = 28;
inline constexpr double kLateEarlyDeductionRate = 0.05;
inline constexpr double kWeekendOvertimeMultiplier = 2.0;
inline constexpr double kHolidayOvertimeMultiplier = 3.0;

// ---- 考勤口径 ----

// 扣款口径（4.1 / 4.3）：仅 status=迟到早退 的记录参与；
// 迟到时间非空记 1 次、早退时间非空记 1 次，同一天两者都有记 2 次。
int lateEarlyDeductionCount(const AttendanceRecord& record);

// 奖励口径（4.3）：status=迟到早退 且 迟到时间或早退时间至少一个非空；
// 整条记录只计 1 条（同一天同时迟到早退仍只计 1 条）。请假 / 加班 / 无时间的记录不计。
bool countsAsLateEarlyRecord(const AttendanceRecord& record);

// 月度考勤汇总：employee_id 非空时仅统计该员工，period（YYYY-MM）非空时仅统计该月。
// 请假（2）、正常（0）、节假日放假（4）不计入扣款次数与加班天数。
MonthlyAttendanceStats summarizeMonthlyAttendance(const std::vector<AttendanceRecord>& records,
                                                  const std::string& employee_id,
                                                  const std::string& period);

// 全年（自然年）奖励口径的迟到早退记录条数；employee_id 非空时仅统计该员工。
int countAnnualLateEarlyRecords(const std::vector<AttendanceRecord>& records,
                                const std::string& employee_id,
                                int year);

// ---- 字典表解析 ----

// 按级别查金额；表中不存在返回 nullopt（不静默按 0 处理）。
std::optional<double> findSalaryAmount(const std::vector<SalaryLevel>& levels, int level);
std::optional<double> findBonusAmount(const std::vector<BonusLevel>& levels, int level);

// FR-SAL-03 默认字典表：
//   薪酬：level i -> 5000 + (i - 1) × 5000（1→5000 … 10→50000）
//   奖励：1→5000，2→10000，3→15000
std::vector<SalaryLevel> defaultSalaryLevels();
std::vector<BonusLevel> defaultBonusLevels();

// ---- 年度出勤奖励 ----

// 奖励等级映射（4.4）：全年 0 条→3 级；1–3 条→2 级；超过 3 条→1 级。负数按 0 条处理。
int bonusLevelForCount(int annualLateEarlyRecordCount);

// 奖励金额：按 bonusLevelForCount 映射后查奖励等级表；表中缺失对应等级返回 nullopt。
std::optional<double> bonusForCount(int annualLateEarlyRecordCount,
                                    const std::vector<BonusLevel>& bonusLevels);

// ---- 期间 ----

// 合法月份：长度 7 的 YYYY-MM，月份 01..12。
bool isValidPeriod(const std::string& period);

// 是否为 12 月（YYYY-12）；非法格式返回 false。
bool isDecemberPeriod(const std::string& period);

// ---- 单项公式（结果为四舍五入到分的金额；负数次数/天数按 0 处理）----

// 日薪 = 基本工资 ÷ 28（不取整，供分项公式使用）
double dailySalary(double baseSalary);

// 迟到早退扣款 = roundToCents(基本工资 × 5% × 扣款次数)
double calculateDeduction(double baseSalary, int lateEarlyCount);

// 周末加班费 = roundToCents(日薪 × 2 × 周末加班天数)
double calculateWeekendOvertimePay(double baseSalary, int weekendOvertimeDays);

// 节假日加班费 = roundToCents(日薪 × 3 × 节假日加班天数)
double calculateHolidayOvertimePay(double baseSalary, int holidayOvertimeDays);

// 加班费合计 = 周末加班费 + 节假日加班费（两项各自取整到分后相加，再取整到分）
double calculateOvertimePay(double baseSalary, int weekendOvertimeDays, int holidayOvertimeDays);

// ---- 月度薪酬计算 ----

// 主计算（基本工资直接给定，不查表）。
// 应发 = 基本工资 - 迟到早退扣款 + 加班费合计；
// 12 月：实发 = 应发 + 年度奖励（bonus_level 记录等级）；其余月份：bonus_level = nullopt，bonus = 0，实发 = 应发。
// 各分项先四舍五入到分再合成，total 再四舍五入到分。
// annualLateEarlyRecordCount 为奖励口径的全年记录条数，仅 12 月使用。
// 若 bonusLevels 缺少对应奖励等级，bonus 按 0 计（调用方应先校验奖励等级表配置）。
PayrollItem calculateMonthlyPay(const Employee& employee,
                               const std::string& period,
                               double baseSalary,
                               const MonthlyAttendanceStats& stats,
                               const std::vector<BonusLevel>& bonusLevels,
                               int annualLateEarlyRecordCount);

// 主计算（按 employee.position_level 从薪酬等级表解析基本工资；表中缺失该级别返回 nullopt）。
std::optional<PayrollItem> calculateMonthlyPay(const Employee& employee,
                                              const std::string& period,
                                              const MonthlyAttendanceStats& stats,
                                              const std::vector<SalaryLevel>& salaryLevels,
                                              const std::vector<BonusLevel>& bonusLevels,
                                              int annualLateEarlyRecordCount);

// ---- 月度报表汇总（FR-RPT-01）----

struct MonthlyReportSummary {
    int employee_count = 0;
    double base_salary_total = 0.0;        // 基本工资合计
    int late_early_count_total = 0;        // 扣款口径迟到早退次数合计
    double deduction_total = 0.0;          // 扣款合计
    int weekend_overtime_days_total = 0;
    int holiday_overtime_days_total = 0;
    double overtime_pay_total = 0.0;       // 加班费合计
    double bonus_total = 0.0;              // 奖励合计
    double gross_total = 0.0;              // 应发合计 = 基本工资合计 - 扣款合计 + 加班费合计
    double net_total = 0.0;                // 实发合计 = 各记录 total 之和
};

// period 为空时汇总全部记录；否则仅汇总该月份。各合计四舍五入到分。
MonthlyReportSummary summarizeMonthlyReport(const std::vector<PayrollItem>& items,
                                            const std::string& period = std::string());

} // namespace payroll::core
