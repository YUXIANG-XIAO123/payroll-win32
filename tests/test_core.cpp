// PayrollWin32 · 核心规则自包含单元测试（无第三方测试框架）
// 编译示例：
//   g++ -std=c++17 -Wall -Wextra -Wpedantic -Isrc/core tests/test_core.cpp src/core/salary_rules.cpp -o test_core
// 或 MSVC：cl /nologo /std:c++17 /utf-8 /W4 /EHsc /Isrc\core tests\test_core.cpp src\core\salary_rules.cpp
// main 返回 0 表示全部通过，非 0 表示存在失败。

#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "../src/core/money.h"
#include "../src/core/model.h"
#include "../src/core/salary_rules.h"

using namespace payroll::core;

namespace {

int g_checks = 0;
int g_failed = 0;

void check(bool ok, const char* expr, int line) {
    ++g_checks;
    if (ok) {
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] line " << line << ": " << expr << "\n";
}

void checkIntImpl(long long actual, long long expected, const char* expr, int line) {
    ++g_checks;
    if (actual == expected) {
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] line " << line << ": " << expr << " (actual=" << actual
              << ", expected=" << expected << ")\n";
}

template <typename A, typename B>
void checkInt(A actual, B expected, const char* expr, int line) {
    checkIntImpl(static_cast<long long>(actual), static_cast<long long>(expected), expr, line);
}

void checkMoney(double actual, double expected, const char* expr, int line) {
    ++g_checks;
    if (std::fabs(actual - expected) < 1e-6) {
        return;
    }
    ++g_failed;
    std::ostringstream detail;
    detail.imbue(std::locale::classic());
    detail << std::setprecision(12) << "actual=" << actual << ", expected=" << expected;
    std::cout << "  [FAIL] line " << line << ": " << expr << " (" << detail.str() << ")\n";
}

void checkOptInt(const std::optional<int>& actual, int expected, const char* expr, int line) {
    ++g_checks;
    if (actual.has_value() && *actual == expected) {
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] line " << line << ": " << expr << " (actual=";
    if (actual.has_value()) {
        std::cout << *actual;
    } else {
        std::cout << "nullopt";
    }
    std::cout << ", expected=" << expected << ")\n";
}

void checkNoOptInt(const std::optional<int>& actual, const char* expr, int line) {
    ++g_checks;
    if (!actual.has_value()) {
        return;
    }
    ++g_failed;
    std::cout << "  [FAIL] line " << line << ": " << expr << " (actual=" << *actual
              << ", expected=nullopt)\n";
}

#define CHECK(cond) check(static_cast<bool>(cond), #cond, __LINE__)
#define CHECK_EQ_INT(actual, expected) checkInt((actual), (expected), #actual " == " #expected, __LINE__)
#define CHECK_MONEY(actual, expected) checkMoney((actual), (expected), #actual " == " #expected, __LINE__)
#define CHECK_OPT_INT(actual, expected) checkOptInt((actual), (expected), #actual " == " #expected, __LINE__)
#define CHECK_NO_OPT_INT(actual) checkNoOptInt((actual), #actual " == nullopt", __LINE__)

// 可选值缺失时报告失败并返回占位值，避免解引用崩溃
PayrollItem requireItem(const std::optional<PayrollItem>& item, int line) {
    if (item.has_value()) {
        return *item;
    }
    check(false, "calculateMonthlyPay(...) has value", line);
    return PayrollItem{};
}

double requireMoney(const std::optional<double>& value, int line) {
    if (value.has_value()) {
        return *value;
    }
    check(false, "lookup result has value", line);
    return -999999.0;
}

Employee makeEmployee(const std::string& id, int level) {
    Employee employee;
    employee.id = id;
    employee.id_card = "11010119900101001X"; // 测试假数据
    employee.name = u8"测试员工";
    employee.gender = Gender::Male;
    employee.position_level = level;
    employee.active = true;
    return employee;
}

AttendanceRecord makeRecord(const std::string& employeeId,
                            const std::string& workDate,
                            AttendanceStatus status,
                            const std::string& lateStart = std::string(),
                            const std::string& earlyEnd = std::string()) {
    AttendanceRecord record;
    record.employee_id = employeeId;
    record.work_date = workDate;
    record.status = status;
    record.late_start = lateStart;
    record.early_end = earlyEnd;
    return record;
}

// ---------------------------------------------------------------------------
// 1. 模型辅助与默认字典表（FR-SAL-03）
// ---------------------------------------------------------------------------
void testModelAndDefaultTables() {
    CHECK(isKnownAttendanceStatus(AttendanceStatus::Normal));
    CHECK(isKnownAttendanceStatus(AttendanceStatus::LateOrEarly));
    CHECK(isKnownAttendanceStatus(AttendanceStatus::Leave));
    CHECK(isKnownAttendanceStatus(AttendanceStatus::WeekendOvertime));
    CHECK(isKnownAttendanceStatus(AttendanceStatus::HolidayOff));
    CHECK(isKnownAttendanceStatus(AttendanceStatus::HolidayOvertime));
    CHECK(!isKnownAttendanceStatus(static_cast<AttendanceStatus>(6)));
    CHECK_EQ_INT(static_cast<int>(AttendanceStatus::Normal), 0);
    CHECK_EQ_INT(static_cast<int>(AttendanceStatus::LateOrEarly), 1);
    CHECK_EQ_INT(static_cast<int>(AttendanceStatus::Leave), 2);
    CHECK_EQ_INT(static_cast<int>(AttendanceStatus::WeekendOvertime), 3);
    CHECK_EQ_INT(static_cast<int>(AttendanceStatus::HolidayOff), 4);
    CHECK_EQ_INT(static_cast<int>(AttendanceStatus::HolidayOvertime), 5);
    CHECK(std::string(attendanceStatusText(AttendanceStatus::HolidayOvertime)) == u8"节假日加班");

    CHECK(genderToText(Gender::Male) == std::string(u8"男"));
    CHECK(genderToText(Gender::Female) == std::string(u8"女"));
    CHECK(genderToText(Gender::Other) == std::string(u8"其他"));
    CHECK(genderFromText(u8"男") == Gender::Male);
    CHECK(genderFromText(u8"女") == Gender::Female);
    CHECK(genderFromText(u8"其他") == Gender::Other);
    CHECK(!genderFromText("unknown").has_value());

    // 薪酬等级：1->5000 ... 10->50000
    const std::vector<SalaryLevel> salaryLevels = defaultSalaryLevels();
    CHECK_EQ_INT(salaryLevels.size(), 10);
    for (std::size_t i = 0; i < salaryLevels.size(); ++i) {
        CHECK_EQ_INT(salaryLevels[i].level, static_cast<int>(i) + 1);
        CHECK_MONEY(salaryLevels[i].amount, 5000.0 * static_cast<double>(i + 1));
    }

    // 奖励等级：1->5000, 2->10000, 3->15000
    const std::vector<BonusLevel> bonusLevels = defaultBonusLevels();
    CHECK_EQ_INT(bonusLevels.size(), 3);
    if (bonusLevels.size() == 3) {
        CHECK_EQ_INT(bonusLevels[0].level, 1);
        CHECK_MONEY(bonusLevels[0].amount, 5000.0);
        CHECK_EQ_INT(bonusLevels[1].level, 2);
        CHECK_MONEY(bonusLevels[1].amount, 10000.0);
        CHECK_EQ_INT(bonusLevels[2].level, 3);
        CHECK_MONEY(bonusLevels[2].amount, 15000.0);
    }

    CHECK_MONEY(requireMoney(findSalaryAmount(salaryLevels, 1), __LINE__), 5000.0);
    CHECK_MONEY(requireMoney(findSalaryAmount(salaryLevels, 4), __LINE__), 20000.0);
    CHECK_MONEY(requireMoney(findSalaryAmount(salaryLevels, 10), __LINE__), 50000.0);
    CHECK(!findSalaryAmount(salaryLevels, 0).has_value());
    CHECK(!findSalaryAmount(salaryLevels, 11).has_value());
    CHECK(!findSalaryAmount(std::vector<SalaryLevel>{}, 1).has_value());

    CHECK_MONEY(requireMoney(findBonusAmount(bonusLevels, 1), __LINE__), 5000.0);
    CHECK_MONEY(requireMoney(findBonusAmount(bonusLevels, 2), __LINE__), 10000.0);
    CHECK_MONEY(requireMoney(findBonusAmount(bonusLevels, 3), __LINE__), 15000.0);
    CHECK(!findBonusAmount(bonusLevels, 0).has_value());
    CHECK(!findBonusAmount(bonusLevels, 4).has_value());
}

// ---------------------------------------------------------------------------
// 2. 期间格式校验
// ---------------------------------------------------------------------------
void testPeriodValidation() {
    CHECK(isValidPeriod("2026-01"));
    CHECK(isValidPeriod("2026-12"));
    CHECK(isValidPeriod("2025-06"));
    CHECK(!isValidPeriod(""));
    CHECK(!isValidPeriod("2026-1"));
    CHECK(!isValidPeriod("2026-00"));
    CHECK(!isValidPeriod("2026-13"));
    CHECK(!isValidPeriod("2026/01"));
    CHECK(!isValidPeriod("202601"));
    CHECK(!isValidPeriod("2026-1a"));
    CHECK(!isValidPeriod("abcd-01"));
    CHECK(!isValidPeriod("2026-01 "));

    CHECK(isDecemberPeriod("2026-12"));
    CHECK(isDecemberPeriod("2025-12"));
    CHECK(!isDecemberPeriod("2026-11"));
    CHECK(!isDecemberPeriod("2026-01"));
    CHECK(!isDecemberPeriod("2026-1"));
    CHECK(!isDecemberPeriod("2026-13"));
    CHECK(!isDecemberPeriod(""));
}

// ---------------------------------------------------------------------------
// 3. 样例：级别 1 员工，无迟到早退，无加班，1 月 -> 实发 5000（4.5）
// ---------------------------------------------------------------------------
void testLevel1NoAnomaly() {
    const Employee employee = makeEmployee("L1-001", 1);
    const std::vector<SalaryLevel> salaryLevels = defaultSalaryLevels();
    const std::vector<BonusLevel> bonusLevels = defaultBonusLevels();
    const MonthlyAttendanceStats stats;

    const PayrollItem item =
        requireItem(calculateMonthlyPay(employee, "2026-01", stats, salaryLevels, bonusLevels, 0),
                    __LINE__);
    CHECK(item.period == "2026-01");
    CHECK(item.employee_id == "L1-001");
    CHECK_MONEY(item.base_salary, 5000.0);
    CHECK_EQ_INT(item.late_early_count, 0);
    CHECK_MONEY(item.deduction, 0.0);
    CHECK_EQ_INT(item.weekend_overtime_days, 0);
    CHECK_EQ_INT(item.holiday_overtime_days, 0);
    CHECK_MONEY(item.overtime_pay, 0.0);
    CHECK_NO_OPT_INT(item.bonus_level);
    CHECK_MONEY(item.bonus, 0.0);
    CHECK_MONEY(item.total, 5000.0);

    // 直接给定基本工资的重载结果一致
    const PayrollItem direct =
        calculateMonthlyPay(employee, "2026-01", 5000.0, stats, bonusLevels, 0);
    CHECK_MONEY(direct.base_salary, 5000.0);
    CHECK_MONEY(direct.deduction, 0.0);
    CHECK_MONEY(direct.total, 5000.0);

    // 职位级别不在薪酬等级表：返回 nullopt，不静默按 0 计算
    const Employee unknown = makeEmployee("OUT-001", 11);
    CHECK(!calculateMonthlyPay(unknown, "2026-01", stats, salaryLevels, bonusLevels, 0)
               .has_value());
}

// ---------------------------------------------------------------------------
// 4. 样例：级别 1 员工，1 次迟到早退，0 加班，1 月 -> 扣款 250，实发 4750（4.5）
// ---------------------------------------------------------------------------
void testLevel1OneLate() {
    const Employee employee = makeEmployee("L1-002", 1);
    const AttendanceRecord lateRecord =
        makeRecord("L1-002", "2026-01-05", AttendanceStatus::LateOrEarly, "09:05", "");
    CHECK_EQ_INT(lateEarlyDeductionCount(lateRecord), 1);
    CHECK(countsAsLateEarlyRecord(lateRecord));

    const std::vector<AttendanceRecord> records = {
        lateRecord,
        makeRecord("L1-002", "2026-01-06", AttendanceStatus::Normal),
        makeRecord("L1-003", "2026-01-05", AttendanceStatus::LateOrEarly, "09:10", ""), // 其他员工
        makeRecord("L1-002", "2026-02-02", AttendanceStatus::LateOrEarly, "09:20", ""), // 其他月份
    };
    const MonthlyAttendanceStats stats = summarizeMonthlyAttendance(records, "L1-002", "2026-01");
    CHECK_EQ_INT(stats.late_early_count, 1);
    CHECK_EQ_INT(stats.weekend_overtime_days, 0);
    CHECK_EQ_INT(stats.holiday_overtime_days, 0);

    const PayrollItem item = requireItem(
        calculateMonthlyPay(employee, "2026-01", stats, defaultSalaryLevels(),
                            defaultBonusLevels(), 1),
        __LINE__);
    CHECK_MONEY(item.base_salary, 5000.0);
    CHECK_EQ_INT(item.late_early_count, 1);
    CHECK_MONEY(item.deduction, 250.0); // 5000 × 5% × 1
    CHECK_MONEY(item.overtime_pay, 0.0);
    CHECK_NO_OPT_INT(item.bonus_level);
    CHECK_MONEY(item.bonus, 0.0);
    CHECK_MONEY(item.total, 4750.0);
}

// ---------------------------------------------------------------------------
// 5. 同一天迟到 + 早退：扣款口径计 2 次，奖励口径计 1 条
// ---------------------------------------------------------------------------
void testSameDayLateAndEarlyDualCaliber() {
    const Employee employee = makeEmployee("L1-003", 1);
    const std::vector<SalaryLevel> salaryLevels = defaultSalaryLevels();
    const std::vector<BonusLevel> bonusLevels = defaultBonusLevels();
    const std::vector<AttendanceRecord> records = {
        makeRecord("L1-003", "2026-03-10", AttendanceStatus::LateOrEarly, "09:30", "16:00"),
    };

    CHECK_EQ_INT(lateEarlyDeductionCount(records[0]), 2);
    CHECK(countsAsLateEarlyRecord(records[0]));

    const MonthlyAttendanceStats stats = summarizeMonthlyAttendance(records, "L1-003", "2026-03");
    CHECK_EQ_INT(stats.late_early_count, 2);

    // 奖励口径：同一天迟到 + 早退只计 1 条记录
    CHECK_EQ_INT(countAnnualLateEarlyRecords(records, "L1-003", 2026), 1);
    CHECK_EQ_INT(bonusLevelForCount(1), 2);
    CHECK_MONEY(requireMoney(bonusForCount(1, bonusLevels), __LINE__), 10000.0);

    // 3 月：扣款 2 次（500），不叠加奖励
    const PayrollItem march = requireItem(
        calculateMonthlyPay(employee, "2026-03", stats, salaryLevels, bonusLevels, 1), __LINE__);
    CHECK_EQ_INT(march.late_early_count, 2);
    CHECK_MONEY(march.deduction, 500.0); // 5000 × 5% × 2
    CHECK_MONEY(march.bonus, 0.0);
    CHECK_NO_OPT_INT(march.bonus_level);
    CHECK_MONEY(march.total, 4500.0); // 5000 - 500

    // 同一条记录放到 12 月结算：扣款按 2 次（500），奖励按 1 条（2 级 = 10000）
    const PayrollItem december = requireItem(
        calculateMonthlyPay(employee, "2026-12", stats, salaryLevels, bonusLevels, 1), __LINE__);
    CHECK_EQ_INT(december.late_early_count, 2);
    CHECK_MONEY(december.deduction, 500.0);
    CHECK_OPT_INT(december.bonus_level, 2);
    CHECK_MONEY(december.bonus, 10000.0);
    CHECK_MONEY(december.total, 14500.0); // 5000 - 500 + 10000
}

// ---------------------------------------------------------------------------
// 6. 样例：级别 3 员工，周末加班 2 天 + 节假日加班 1 天（4.5）
// ---------------------------------------------------------------------------
void testLevel3Overtime() {
    const Employee employee = makeEmployee("L3-001", 3);
    const std::vector<AttendanceRecord> records = {
        makeRecord("L3-001", "2026-01-03", AttendanceStatus::WeekendOvertime),
        makeRecord("L3-001", "2026-01-04", AttendanceStatus::WeekendOvertime),
        makeRecord("L3-001", "2026-01-01", AttendanceStatus::HolidayOvertime),
        makeRecord("L3-001", "2026-01-02", AttendanceStatus::Normal),
        makeRecord("L3-001", "2026-02-07", AttendanceStatus::WeekendOvertime), // 其他月份
        makeRecord("L3-002", "2026-01-03", AttendanceStatus::WeekendOvertime), // 其他员工
    };
    const MonthlyAttendanceStats stats = summarizeMonthlyAttendance(records, "L3-001", "2026-01");
    CHECK_EQ_INT(stats.late_early_count, 0);
    CHECK_EQ_INT(stats.weekend_overtime_days, 2);
    CHECK_EQ_INT(stats.holiday_overtime_days, 1);

    CHECK_MONEY(dailySalary(15000.0), 15000.0 / 28.0);
    CHECK_MONEY(calculateWeekendOvertimePay(15000.0, 2), 2142.86); // 15000/28×2×2=2142.857…->2142.86
    CHECK_MONEY(calculateHolidayOvertimePay(15000.0, 1), 1607.14); // 15000/28×3×1=1607.142…->1607.14
    CHECK_MONEY(calculateOvertimePay(15000.0, 2, 1), 3750.00);     // 2142.86 + 1607.14

    const PayrollItem item = requireItem(
        calculateMonthlyPay(employee, "2026-01", stats, defaultSalaryLevels(),
                            defaultBonusLevels(), 0),
        __LINE__);
    CHECK_MONEY(item.base_salary, 15000.0);
    CHECK_EQ_INT(item.late_early_count, 0);
    CHECK_MONEY(item.deduction, 0.0);
    CHECK_EQ_INT(item.weekend_overtime_days, 2);
    CHECK_EQ_INT(item.holiday_overtime_days, 1);
    CHECK_MONEY(item.overtime_pay, 3750.0);
    CHECK_NO_OPT_INT(item.bonus_level);
    CHECK_MONEY(item.bonus, 0.0);
    CHECK_MONEY(item.total, 18750.0); // 15000 + 3750
}

// ---------------------------------------------------------------------------
// 7. 金额舍入与边界
// ---------------------------------------------------------------------------
void testRoundingAndMoneyHelpers() {
    CHECK_MONEY(roundToCents(714.285714285714), 714.29);
    CHECK_MONEY(roundToCents(1071.4285714285716), 1071.43);
    CHECK_MONEY(roundToCents(12.3456), 12.35);
    CHECK_MONEY(roundToCents(12.344), 12.34);
    CHECK_MONEY(roundToCents(0.004), 0.0);
    CHECK_MONEY(roundToCents(-0.004), 0.0);
    CHECK(!std::signbit(roundToCents(-0.004)));
    CHECK_MONEY(roundToCents(2.5), 2.5);
    CHECK_MONEY(roundToCents(250.0), 250.0);
    CHECK(moneyEquals(4750.0, 4750.004));
    CHECK(!moneyEquals(4750.0, 4750.02));

    CHECK(formatMoney(4750.0) == "4750.00");
    CHECK(formatMoney(714.285714285714) == "714.29");
    CHECK(formatMoney(1071.4285714285716) == "1071.43");
    CHECK(formatMoney(0.0) == "0.00");
    CHECK(formatMoney(-0.0) == "0.00");

    CHECK_MONEY(calculateDeduction(5000.0, 1), 250.0);
    CHECK_MONEY(calculateDeduction(5000.0, 2), 500.0);
    CHECK_MONEY(calculateDeduction(1234.56, 1), 61.73); // 61.728 -> 61.73

    // 基本工资按分取整后再参与计算：1234.56 - 61.73 = 1172.83
    const Employee employee = makeEmployee("ROUND-001", 2);
    MonthlyAttendanceStats stats;
    stats.late_early_count = 1;
    const PayrollItem item = requireItem(
        calculateMonthlyPay(employee, "2026-01", 1234.56, stats, defaultBonusLevels(), 0),
        __LINE__);
    CHECK_MONEY(item.base_salary, 1234.56);
    CHECK_MONEY(item.deduction, 61.73);
    CHECK_MONEY(item.total, 1172.83);
    CHECK_NO_OPT_INT(item.bonus_level);
    CHECK_MONEY(item.bonus, 0.0);

    // 级别 2（10000）：周末 1 天 + 节假日 1 天，分项各自四舍五入到分
    // 日薪 357.142857…；周末 714.2857…->714.29；节假日 1071.4285…->1071.43；合计 1785.72
    MonthlyAttendanceStats overtimeStats;
    overtimeStats.weekend_overtime_days = 1;
    overtimeStats.holiday_overtime_days = 1;
    const PayrollItem level2 = requireItem(
        calculateMonthlyPay(employee, "2026-01", overtimeStats, defaultSalaryLevels(),
                            defaultBonusLevels(), 0),
        __LINE__);
    CHECK_MONEY(level2.base_salary, 10000.0);
    CHECK_MONEY(level2.deduction, 0.0);
    CHECK_MONEY(level2.overtime_pay, 1785.72);
    CHECK_MONEY(level2.total, 11785.72);
    CHECK_NO_OPT_INT(level2.bonus_level);
    CHECK_MONEY(level2.bonus, 0.0);

    // 扣款 + 加班组合：10000 - 500 + 1785.72 = 11285.72
    MonthlyAttendanceStats mixedStats;
    mixedStats.late_early_count = 1;
    mixedStats.weekend_overtime_days = 1;
    mixedStats.holiday_overtime_days = 1;
    const PayrollItem mixed = requireItem(
        calculateMonthlyPay(employee, "2026-01", mixedStats, defaultSalaryLevels(),
                            defaultBonusLevels(), 0),
        __LINE__);
    CHECK_MONEY(mixed.deduction, 500.0);
    CHECK_MONEY(mixed.overtime_pay, 1785.72);
    CHECK_MONEY(mixed.total, 11285.72);
}

// ---------------------------------------------------------------------------
// 8. 年度奖励等级映射（4.4）
// ---------------------------------------------------------------------------
void testBonusTierByAnnualCount() {
    CHECK_EQ_INT(bonusLevelForCount(0), 3); // 0 条 -> 3 级
    CHECK_EQ_INT(bonusLevelForCount(1), 2); // 1–3 条 -> 2 级
    CHECK_EQ_INT(bonusLevelForCount(2), 2);
    CHECK_EQ_INT(bonusLevelForCount(3), 2);
    CHECK_EQ_INT(bonusLevelForCount(4), 1); // 超过 3 条 -> 1 级
    CHECK_EQ_INT(bonusLevelForCount(5), 1);
    CHECK_EQ_INT(bonusLevelForCount(37), 1);

    const std::vector<BonusLevel> bonusLevels = defaultBonusLevels();
    CHECK_MONEY(requireMoney(bonusForCount(0, bonusLevels), __LINE__), 15000.0);
    CHECK_MONEY(requireMoney(bonusForCount(1, bonusLevels), __LINE__), 10000.0);
    CHECK_MONEY(requireMoney(bonusForCount(3, bonusLevels), __LINE__), 10000.0);
    CHECK_MONEY(requireMoney(bonusForCount(4, bonusLevels), __LINE__), 5000.0);
    CHECK_MONEY(requireMoney(bonusForCount(5, bonusLevels), __LINE__), 5000.0);

    // 奖励等级表缺失对应等级时返回 nullopt（主计算口径见头文件说明）
    CHECK(!bonusForCount(0, std::vector<BonusLevel>{}).has_value());
}

// ---------------------------------------------------------------------------
// 9. 全年奖励口径记录条数统计：0 / 2 / 3 / 5 条
// ---------------------------------------------------------------------------
void testAnnualRecordCounting() {
    std::vector<AttendanceRecord> records;
    records.push_back(makeRecord("E1", "2026-01-05", AttendanceStatus::LateOrEarly, "09:05", ""));
    records.push_back(makeRecord("E1", "2026-02-06", AttendanceStatus::LateOrEarly, "", "17:10"));
    records.push_back(makeRecord("E1", "2026-03-09", AttendanceStatus::LateOrEarly, "09:02", "16:50"));
    records.push_back(makeRecord("E1", "2026-04-01", AttendanceStatus::Leave, "09:00", "17:00"));
    records.push_back(makeRecord("E1", "2026-05-02", AttendanceStatus::WeekendOvertime, "09:00", ""));
    records.push_back(makeRecord("E1", "2026-06-03", AttendanceStatus::HolidayOvertime, "", "17:00"));
    records.push_back(makeRecord("E1", "2026-07-04", AttendanceStatus::LateOrEarly, "", ""));
    records.push_back(makeRecord("E1", "2026-08-05", AttendanceStatus::Normal, "09:00", "17:00"));
    records.push_back(makeRecord("E1", "2025-12-31", AttendanceStatus::LateOrEarly, "09:00", ""));
    records.push_back(makeRecord("E2", "2026-01-05", AttendanceStatus::LateOrEarly, "09:30", ""));

    CHECK_EQ_INT(countAnnualLateEarlyRecords(records, "E1", 2026), 3); // 1 月、2 月、3 月（各 1 条）
    CHECK_EQ_INT(countAnnualLateEarlyRecords(records, "E2", 2026), 1);
    CHECK_EQ_INT(countAnnualLateEarlyRecords(records, "E1", 2025), 1);
    CHECK_EQ_INT(countAnnualLateEarlyRecords(records, "E3", 2026), 0);
    CHECK_EQ_INT(countAnnualLateEarlyRecords(std::vector<AttendanceRecord>{}, "E1", 2026), 0);

    // 0 条 -> 3 级 -> 15000
    const std::vector<AttendanceRecord> zeroRecords = {
        makeRecord("E0", "2026-01-10", AttendanceStatus::Normal),
        makeRecord("E0", "2026-02-10", AttendanceStatus::Leave),
        makeRecord("E0", "2026-03-10", AttendanceStatus::WeekendOvertime),
        makeRecord("E0", "2026-04-10", AttendanceStatus::HolidayOff),
        makeRecord("E0", "2026-05-10", AttendanceStatus::HolidayOvertime),
        makeRecord("E0", "2026-06-10", AttendanceStatus::LateOrEarly), // 未填时间，不计入奖励口径
    };
    CHECK_EQ_INT(countAnnualLateEarlyRecords(zeroRecords, "E0", 2026), 0);
    CHECK_EQ_INT(bonusLevelForCount(0), 3);
    CHECK_MONEY(requireMoney(bonusForCount(0, defaultBonusLevels()), __LINE__), 15000.0);

    // 2 条 -> 2 级 -> 10000
    const std::vector<AttendanceRecord> twoRecords = {
        makeRecord("E2Y", "2026-01-10", AttendanceStatus::LateOrEarly, "09:00", ""),
        makeRecord("E2Y", "2026-09-10", AttendanceStatus::LateOrEarly, "", "18:00"),
    };
    CHECK_EQ_INT(countAnnualLateEarlyRecords(twoRecords, "E2Y", 2026), 2);
    CHECK_EQ_INT(bonusLevelForCount(2), 2);
    CHECK_MONEY(requireMoney(bonusForCount(2, defaultBonusLevels()), __LINE__), 10000.0);

    // 5 条 -> 1 级 -> 5000
    std::vector<AttendanceRecord> fiveRecords;
    for (int month = 1; month <= 5; ++month) {
        const std::string monthText = month < 10 ? "0" + std::to_string(month) : std::to_string(month);
        fiveRecords.push_back(makeRecord("E5Y", "2026-" + monthText + "-10",
                                        AttendanceStatus::LateOrEarly, "09:00", ""));
    }
    CHECK_EQ_INT(countAnnualLateEarlyRecords(fiveRecords, "E5Y", 2026), 5);
    CHECK_EQ_INT(bonusLevelForCount(5), 1);
    CHECK_MONEY(requireMoney(bonusForCount(5, defaultBonusLevels()), __LINE__), 5000.0);

    // 4 条同样落入 1 级
    std::vector<AttendanceRecord> fourRecords(fiveRecords.begin(), fiveRecords.begin() + 4);
    CHECK_EQ_INT(countAnnualLateEarlyRecords(fourRecords, "E5Y", 2026), 4);
    CHECK_EQ_INT(bonusLevelForCount(4), 1);
    CHECK_MONEY(requireMoney(bonusForCount(4, defaultBonusLevels()), __LINE__), 5000.0);
}

// ---------------------------------------------------------------------------
// 10. 12 月叠加年度奖励，非 12 月不叠加
// ---------------------------------------------------------------------------
void testDecemberBonusAndOtherMonths() {
    const Employee employee = makeEmployee("DEC-001", 1);
    const std::vector<SalaryLevel> salaryLevels = defaultSalaryLevels();
    const std::vector<BonusLevel> bonusLevels = defaultBonusLevels();
    const MonthlyAttendanceStats stats;

    // 12 月，全年 0 条 -> 3 级 15000，5000 + 15000 = 20000
    const PayrollItem dec0 = requireItem(
        calculateMonthlyPay(employee, "2026-12", stats, salaryLevels, bonusLevels, 0), __LINE__);
    CHECK_OPT_INT(dec0.bonus_level, 3);
    CHECK_MONEY(dec0.base_salary, 5000.0);
    CHECK_MONEY(dec0.bonus, 15000.0);
    CHECK_MONEY(dec0.total, 20000.0);

    // 12 月，全年 2 条 -> 2 级 10000，5000 + 10000 = 15000
    const PayrollItem dec2 = requireItem(
        calculateMonthlyPay(employee, "2026-12", stats, salaryLevels, bonusLevels, 2), __LINE__);
    CHECK_OPT_INT(dec2.bonus_level, 2);
    CHECK_MONEY(dec2.bonus, 10000.0);
    CHECK_MONEY(dec2.total, 15000.0);

    // 12 月，全年 5 条 -> 1 级 5000，5000 + 5000 = 10000
    const PayrollItem dec5 = requireItem(
        calculateMonthlyPay(employee, "2026-12", stats, salaryLevels, bonusLevels, 5), __LINE__);
    CHECK_OPT_INT(dec5.bonus_level, 1);
    CHECK_MONEY(dec5.bonus, 5000.0);
    CHECK_MONEY(dec5.total, 10000.0);

    // 11 月：即使全年 0 条也不加奖励
    const PayrollItem nov = requireItem(
        calculateMonthlyPay(employee, "2026-11", stats, salaryLevels, bonusLevels, 0), __LINE__);
    CHECK_MONEY(nov.bonus, 0.0);
    CHECK_NO_OPT_INT(nov.bonus_level);
    CHECK_MONEY(nov.total, 5000.0);

    // 1 月：即使全年条数为 5 也不加奖励
    const PayrollItem jan = requireItem(
        calculateMonthlyPay(employee, "2026-01", stats, salaryLevels, bonusLevels, 5), __LINE__);
    CHECK_MONEY(jan.bonus, 0.0);
    CHECK_NO_OPT_INT(jan.bonus_level);
    CHECK_MONEY(jan.total, 5000.0);

    // 12 月同时有加班：级别 3，周末 2 天 + 节假日 1 天，全年 2 条
    // 15000 + 3750 + 10000 = 28750
    const Employee level3 = makeEmployee("DEC-003", 3);
    MonthlyAttendanceStats decStats;
    decStats.weekend_overtime_days = 2;
    decStats.holiday_overtime_days = 1;
    const PayrollItem decCombo = requireItem(
        calculateMonthlyPay(level3, "2026-12", decStats, salaryLevels, bonusLevels, 2), __LINE__);
    CHECK_OPT_INT(decCombo.bonus_level, 2);
    CHECK_MONEY(decCombo.base_salary, 15000.0);
    CHECK_MONEY(decCombo.deduction, 0.0);
    CHECK_MONEY(decCombo.overtime_pay, 3750.0);
    CHECK_MONEY(decCombo.bonus, 10000.0);
    CHECK_MONEY(decCombo.total, 28750.0);
}

// ---------------------------------------------------------------------------
// 11. 请假 / 周末加班 / 节假日加班 / 无时间记录不计入迟到早退
// ---------------------------------------------------------------------------
void testLeaveAndOvertimeExcludedFromLateEarly() {
    const std::vector<AttendanceRecord> records = {
        makeRecord("EX-1", "2026-01-02", AttendanceStatus::Leave, "09:00", "15:00"),
        makeRecord("EX-1", "2026-01-03", AttendanceStatus::WeekendOvertime, "09:00", ""),
        makeRecord("EX-1", "2026-01-04", AttendanceStatus::HolidayOvertime, "", "17:00"),
        makeRecord("EX-1", "2026-01-05", AttendanceStatus::Normal, "08:30", "17:30"),
        makeRecord("EX-1", "2026-01-06", AttendanceStatus::LateOrEarly, "", ""),
        makeRecord("EX-1", "2026-01-07", AttendanceStatus::HolidayOff),
    };
    for (const AttendanceRecord& record : records) {
        CHECK_EQ_INT(lateEarlyDeductionCount(record), 0);
        CHECK(!countsAsLateEarlyRecord(record));
    }

    const MonthlyAttendanceStats stats = summarizeMonthlyAttendance(records, "EX-1", "2026-01");
    CHECK_EQ_INT(stats.late_early_count, 0);
    CHECK_EQ_INT(stats.weekend_overtime_days, 1);
    CHECK_EQ_INT(stats.holiday_overtime_days, 1);
    CHECK_EQ_INT(countAnnualLateEarlyRecords(records, "EX-1", 2026), 0);

    // 级别 1：基础 5000；周末 1 天 357.14 + 节假日 1 天 535.71 = 892.85；无扣款
    const Employee employee = makeEmployee("EX-1", 1);
    const PayrollItem item = requireItem(
        calculateMonthlyPay(employee, "2026-01", stats, defaultSalaryLevels(),
                            defaultBonusLevels(), 0),
        __LINE__);
    CHECK_EQ_INT(item.late_early_count, 0);
    CHECK_MONEY(item.deduction, 0.0);
    CHECK_EQ_INT(item.weekend_overtime_days, 1);
    CHECK_EQ_INT(item.holiday_overtime_days, 1);
    CHECK_MONEY(item.overtime_pay, 892.85);
    CHECK_MONEY(item.total, 5892.85);
}

// ---------------------------------------------------------------------------
// 12. 月度报表汇总（FR-RPT-01）
// ---------------------------------------------------------------------------
void testMonthlyReportSummary() {
    const std::vector<SalaryLevel> salaryLevels = defaultSalaryLevels();
    const std::vector<BonusLevel> bonusLevels = defaultBonusLevels();
    const Employee e1 = makeEmployee("R-001", 1);
    const Employee e2 = makeEmployee("R-002", 1);
    const Employee e3 = makeEmployee("R-003", 3);

    MonthlyAttendanceStats noStats;
    MonthlyAttendanceStats oneLate;
    oneLate.late_early_count = 1;
    MonthlyAttendanceStats overtime;
    overtime.weekend_overtime_days = 2;
    overtime.holiday_overtime_days = 1;

    std::vector<PayrollItem> items;
    items.push_back(requireItem(
        calculateMonthlyPay(e1, "2026-01", noStats, salaryLevels, bonusLevels, 0), __LINE__));
    items.push_back(requireItem(
        calculateMonthlyPay(e2, "2026-01", oneLate, salaryLevels, bonusLevels, 1), __LINE__));
    items.push_back(requireItem(
        calculateMonthlyPay(e3, "2026-01", overtime, salaryLevels, bonusLevels, 0), __LINE__));
    items.push_back(requireItem(
        calculateMonthlyPay(e1, "2026-12", noStats, salaryLevels, bonusLevels, 0), __LINE__));

    // 1 月：5000 + 4750 + 18750
    const MonthlyReportSummary jan = summarizeMonthlyReport(items, "2026-01");
    CHECK_EQ_INT(jan.employee_count, 3);
    CHECK_MONEY(jan.base_salary_total, 25000.0);
    CHECK_EQ_INT(jan.late_early_count_total, 1);
    CHECK_MONEY(jan.deduction_total, 250.0);
    CHECK_EQ_INT(jan.weekend_overtime_days_total, 2);
    CHECK_EQ_INT(jan.holiday_overtime_days_total, 1);
    CHECK_MONEY(jan.overtime_pay_total, 3750.0);
    CHECK_MONEY(jan.bonus_total, 0.0);
    CHECK_MONEY(jan.gross_total, 28500.0);
    CHECK_MONEY(jan.net_total, 28500.0);

    // 12 月：1 人，5000 + 15000 奖励
    const MonthlyReportSummary dec = summarizeMonthlyReport(items, "2026-12");
    CHECK_EQ_INT(dec.employee_count, 1);
    CHECK_MONEY(dec.base_salary_total, 5000.0);
    CHECK_MONEY(dec.bonus_total, 15000.0);
    CHECK_MONEY(dec.gross_total, 5000.0);
    CHECK_MONEY(dec.net_total, 20000.0);

    // 不指定月份：汇总全部 4 条记录
    const MonthlyReportSummary all = summarizeMonthlyReport(items);
    CHECK_EQ_INT(all.employee_count, 4);
    CHECK_MONEY(all.base_salary_total, 30000.0);
    CHECK_EQ_INT(all.late_early_count_total, 1);
    CHECK_MONEY(all.deduction_total, 250.0);
    CHECK_MONEY(all.overtime_pay_total, 3750.0);
    CHECK_MONEY(all.bonus_total, 15000.0);
    CHECK_MONEY(all.gross_total, 33500.0);
    CHECK_MONEY(all.net_total, 48500.0);
    CHECK_MONEY(all.gross_total + all.bonus_total, all.net_total);

    // 无记录月份：全部为 0
    const MonthlyReportSummary empty = summarizeMonthlyReport(items, "2026-02");
    CHECK_EQ_INT(empty.employee_count, 0);
    CHECK_MONEY(empty.base_salary_total, 0.0);
    CHECK_MONEY(empty.deduction_total, 0.0);
    CHECK_MONEY(empty.overtime_pay_total, 0.0);
    CHECK_MONEY(empty.bonus_total, 0.0);
    CHECK_MONEY(empty.gross_total, 0.0);
    CHECK_MONEY(empty.net_total, 0.0);
}

// ---------------------------------------------------------------------------
// 13. 防御性边界：负数次数/天数按 0 处理
// ---------------------------------------------------------------------------
void testDefensiveBoundaries() {
    const Employee employee = makeEmployee("EDGE-001", 1);
    MonthlyAttendanceStats negativeStats;
    negativeStats.late_early_count = -2;
    negativeStats.weekend_overtime_days = -1;
    negativeStats.holiday_overtime_days = -1;
    const PayrollItem item = requireItem(
        calculateMonthlyPay(employee, "2026-01", negativeStats, defaultSalaryLevels(),
                            defaultBonusLevels(), 0),
        __LINE__);
    CHECK_EQ_INT(item.late_early_count, 0);
    CHECK_EQ_INT(item.weekend_overtime_days, 0);
    CHECK_EQ_INT(item.holiday_overtime_days, 0);
    CHECK_MONEY(item.deduction, 0.0);
    CHECK_MONEY(item.overtime_pay, 0.0);
    CHECK_MONEY(item.total, 5000.0);

    CHECK_EQ_INT(bonusLevelForCount(-1), 3);
    CHECK_MONEY(calculateDeduction(5000.0, 0), 0.0);
    CHECK_MONEY(calculateDeduction(5000.0, -3), 0.0);
    CHECK_MONEY(calculateWeekendOvertimePay(5000.0, 0), 0.0);
    CHECK_MONEY(calculateHolidayOvertimePay(5000.0, 0), 0.0);
    CHECK_MONEY(calculateOvertimePay(5000.0, 0, 0), 0.0);
    CHECK_MONEY(calculateOvertimePay(0.0, 2, 1), 0.0);
}

struct TestCase {
    const char* name;
    void (*fn)();
};

} // namespace

int main() {
    const TestCase cases[] = {
        {"model_and_default_tables", &testModelAndDefaultTables},
        {"period_validation", &testPeriodValidation},
        {"level1_no_anomaly_5000", &testLevel1NoAnomaly},
        {"level1_one_late_4750", &testLevel1OneLate},
        {"same_day_late_and_early_dual_caliber", &testSameDayLateAndEarlyDualCaliber},
        {"level3_overtime", &testLevel3Overtime},
        {"rounding_and_money_helpers", &testRoundingAndMoneyHelpers},
        {"bonus_tier_by_annual_count", &testBonusTierByAnnualCount},
        {"annual_record_counting", &testAnnualRecordCounting},
        {"december_bonus_and_other_months", &testDecemberBonusAndOtherMonths},
        {"leave_and_overtime_excluded", &testLeaveAndOvertimeExcludedFromLateEarly},
        {"monthly_report_summary", &testMonthlyReportSummary},
        {"defensive_boundaries", &testDefensiveBoundaries},
    };

    for (const TestCase& testCase : cases) {
        const int failedBefore = g_failed;
        testCase.fn();
        const bool passed = (g_failed == failedBefore);
        std::cout << (passed ? "[PASS] " : "[FAIL] ") << testCase.name << "\n";
    }

    std::cout << "----------------------------------------\n";
    std::cout << "checks: " << g_checks << ", failures: " << g_failed << "\n";
    if (g_failed == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << "TESTS FAILED\n";
    return 1;
}
