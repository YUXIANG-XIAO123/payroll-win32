// PayrollWin32 · 薪酬 / 考勤 / 奖励核心规则实现（纯 C++17）
#include "salary_rules.h"

#include <algorithm>
#include <cstddef>

namespace payroll::core {
namespace {

bool hasTimeValue(const std::string& value) {
    return !value.empty(); // 空串表示未填写（数据库 NULL）
}

bool dateMatchesPeriod(const std::string& workDate, const std::string& period) {
    return period.size() == 7 && workDate.size() >= 7 && workDate.compare(0, 7, period) == 0;
}

bool dateMatchesYear(const std::string& workDate, int year) {
    if (year < 1 || year > 9999) {
        return false;
    }
    const std::string prefix = std::to_string(year) + "-";
    // 合法日期至少为 YYYY-MM-xx（10 位），这里要求至少覆盖年份与月份前缀
    return workDate.size() >= 7 && workDate.compare(0, prefix.size(), prefix) == 0;
}

} // namespace

// ---- 考勤口径 ----

int lateEarlyDeductionCount(const AttendanceRecord& record) {
    if (record.status != AttendanceStatus::LateOrEarly) {
        return 0;
    }
    int count = 0;
    if (hasTimeValue(record.late_start)) {
        ++count;
    }
    if (hasTimeValue(record.early_end)) {
        ++count;
    }
    return count;
}

bool countsAsLateEarlyRecord(const AttendanceRecord& record) {
    return record.status == AttendanceStatus::LateOrEarly &&
           (hasTimeValue(record.late_start) || hasTimeValue(record.early_end));
}

MonthlyAttendanceStats summarizeMonthlyAttendance(const std::vector<AttendanceRecord>& records,
                                                  const std::string& employee_id,
                                                  const std::string& period) {
    MonthlyAttendanceStats stats;
    for (const AttendanceRecord& record : records) {
        if (!employee_id.empty() && record.employee_id != employee_id) {
            continue;
        }
        if (!period.empty() && !dateMatchesPeriod(record.work_date, period)) {
            continue;
        }
        switch (record.status) {
        case AttendanceStatus::LateOrEarly:
            stats.late_early_count += lateEarlyDeductionCount(record);
            break;
        case AttendanceStatus::WeekendOvertime:
            ++stats.weekend_overtime_days;
            break;
        case AttendanceStatus::HolidayOvertime:
            ++stats.holiday_overtime_days;
            break;
        default:
            // 正常 / 请假 / 节假日放假：不计入扣款次数与加班天数
            break;
        }
    }
    return stats;
}

int countAnnualLateEarlyRecords(const std::vector<AttendanceRecord>& records,
                                const std::string& employee_id,
                                int year) {
    int count = 0;
    for (const AttendanceRecord& record : records) {
        if (!employee_id.empty() && record.employee_id != employee_id) {
            continue;
        }
        if (!dateMatchesYear(record.work_date, year)) {
            continue;
        }
        if (countsAsLateEarlyRecord(record)) {
            ++count;
        }
    }
    return count;
}

// ---- 字典表 ----

std::optional<double> findSalaryAmount(const std::vector<SalaryLevel>& levels, int level) {
    for (const SalaryLevel& item : levels) {
        if (item.level == level) {
            return item.amount;
        }
    }
    return std::nullopt;
}

std::optional<double> findBonusAmount(const std::vector<BonusLevel>& levels, int level) {
    for (const BonusLevel& item : levels) {
        if (item.level == level) {
            return item.amount;
        }
    }
    return std::nullopt;
}

std::vector<SalaryLevel> defaultSalaryLevels() {
    std::vector<SalaryLevel> levels;
    levels.reserve(10);
    for (int level = 1; level <= 10; ++level) {
        SalaryLevel item;
        item.level = level;
        item.amount = 5000.0 + static_cast<double>(level - 1) * 5000.0;
        levels.push_back(item);
    }
    return levels;
}

std::vector<BonusLevel> defaultBonusLevels() {
    return {
        BonusLevel{1, 5000.0},
        BonusLevel{2, 10000.0},
        BonusLevel{3, 15000.0},
    };
}

// ---- 年度出勤奖励 ----

int bonusLevelForCount(int annualLateEarlyRecordCount) {
    if (annualLateEarlyRecordCount <= 0) {
        return 3;
    }
    if (annualLateEarlyRecordCount <= 3) {
        return 2;
    }
    return 1;
}

std::optional<double> bonusForCount(int annualLateEarlyRecordCount,
                                    const std::vector<BonusLevel>& bonusLevels) {
    return findBonusAmount(bonusLevels, bonusLevelForCount(annualLateEarlyRecordCount));
}

// ---- 期间 ----

bool isValidPeriod(const std::string& period) {
    if (period.size() != 7 || period[4] != '-') {
        return false;
    }
    for (std::size_t i = 0; i < period.size(); ++i) {
        if (i == 4) {
            continue;
        }
        const char ch = period[i];
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    const int month = (period[5] - '0') * 10 + (period[6] - '0');
    return month >= 1 && month <= 12;
}

bool isDecemberPeriod(const std::string& period) {
    return isValidPeriod(period) && period[5] == '1' && period[6] == '2';
}

// ---- 单项公式 ----

double dailySalary(double baseSalary) {
    return baseSalary / static_cast<double>(kPayrollDaysPerMonth);
}

double calculateDeduction(double baseSalary, int lateEarlyCount) {
    if (baseSalary <= 0.0 || lateEarlyCount <= 0) {
        return 0.0;
    }
    return roundToCents(baseSalary * kLateEarlyDeductionRate *
                        static_cast<double>(lateEarlyCount));
}

double calculateWeekendOvertimePay(double baseSalary, int weekendOvertimeDays) {
    if (baseSalary <= 0.0 || weekendOvertimeDays <= 0) {
        return 0.0;
    }
    return roundToCents(dailySalary(baseSalary) * kWeekendOvertimeMultiplier *
                        static_cast<double>(weekendOvertimeDays));
}

double calculateHolidayOvertimePay(double baseSalary, int holidayOvertimeDays) {
    if (baseSalary <= 0.0 || holidayOvertimeDays <= 0) {
        return 0.0;
    }
    return roundToCents(dailySalary(baseSalary) * kHolidayOvertimeMultiplier *
                        static_cast<double>(holidayOvertimeDays));
}

double calculateOvertimePay(double baseSalary, int weekendOvertimeDays, int holidayOvertimeDays) {
    const double weekendPay = calculateWeekendOvertimePay(baseSalary, weekendOvertimeDays);
    const double holidayPay = calculateHolidayOvertimePay(baseSalary, holidayOvertimeDays);
    return roundToCents(weekendPay + holidayPay);
}

// ---- 月度薪酬计算 ----

PayrollItem calculateMonthlyPay(const Employee& employee,
                               const std::string& period,
                               double baseSalary,
                               const MonthlyAttendanceStats& stats,
                               const std::vector<BonusLevel>& bonusLevels,
                               int annualLateEarlyRecordCount) {
    PayrollItem item;
    item.period = period;
    item.employee_id = employee.id;
    item.base_salary = roundToCents(baseSalary);

    item.late_early_count = std::max(0, stats.late_early_count);
    item.deduction = calculateDeduction(item.base_salary, item.late_early_count);

    item.weekend_overtime_days = std::max(0, stats.weekend_overtime_days);
    item.holiday_overtime_days = std::max(0, stats.holiday_overtime_days);
    item.overtime_pay = calculateOvertimePay(item.base_salary,
                                             item.weekend_overtime_days,
                                             item.holiday_overtime_days);

    const double grossPay = roundToCents(item.base_salary - item.deduction + item.overtime_pay);

    if (isDecemberPeriod(period)) {
        const int level = bonusLevelForCount(annualLateEarlyRecordCount);
        item.bonus_level = level;
        item.bonus = roundToCents(findBonusAmount(bonusLevels, level).value_or(0.0));
        item.total = roundToCents(grossPay + item.bonus);
    } else {
        item.bonus_level = std::nullopt;
        item.bonus = 0.0;
        item.total = grossPay;
    }
    return item;
}

std::optional<PayrollItem> calculateMonthlyPay(const Employee& employee,
                                              const std::string& period,
                                              const MonthlyAttendanceStats& stats,
                                              const std::vector<SalaryLevel>& salaryLevels,
                                              const std::vector<BonusLevel>& bonusLevels,
                                              int annualLateEarlyRecordCount) {
    const std::optional<double> baseSalary =
        findSalaryAmount(salaryLevels, employee.position_level);
    if (!baseSalary.has_value()) {
        return std::nullopt;
    }
    return calculateMonthlyPay(employee, period, *baseSalary, stats, bonusLevels,
                               annualLateEarlyRecordCount);
}

// ---- 月度报表汇总 ----

MonthlyReportSummary summarizeMonthlyReport(const std::vector<PayrollItem>& items,
                                            const std::string& period) {
    MonthlyReportSummary summary;
    double baseTotal = 0.0;
    double deductionTotal = 0.0;
    double overtimeTotal = 0.0;
    double bonusTotal = 0.0;
    double grossTotal = 0.0;
    double netTotal = 0.0;

    for (const PayrollItem& item : items) {
        if (!period.empty() && item.period != period) {
            continue;
        }
        ++summary.employee_count;
        baseTotal += item.base_salary;
        summary.late_early_count_total += item.late_early_count;
        deductionTotal += item.deduction;
        summary.weekend_overtime_days_total += item.weekend_overtime_days;
        summary.holiday_overtime_days_total += item.holiday_overtime_days;
        overtimeTotal += item.overtime_pay;
        bonusTotal += item.bonus;
        grossTotal += item.base_salary - item.deduction + item.overtime_pay;
        netTotal += item.total;
    }

    summary.base_salary_total = roundToCents(baseTotal);
    summary.deduction_total = roundToCents(deductionTotal);
    summary.overtime_pay_total = roundToCents(overtimeTotal);
    summary.bonus_total = roundToCents(bonusTotal);
    summary.gross_total = roundToCents(grossTotal);
    summary.net_total = roundToCents(netTotal);
    return summary;
}

} // namespace payroll::core
