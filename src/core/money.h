// PayrollWin32 · 金额辅助（四舍五入到分、格式化）
// 口径：统一使用 std::round(value * 100) / 100 四舍五入到两位小数。
#pragma once

#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

namespace payroll::core {

// 四舍五入到分；规避 -0.0
inline double roundToCents(double value) {
    const double rounded = std::round(value * 100.0) / 100.0;
    return rounded == 0.0 ? 0.0 : rounded;
}

// 金额相等比较（以分为最小单位）
inline bool moneyEquals(double a, double b) {
    return std::fabs(a - b) < 0.005;
}

// 固定两位小数，经典 locale（不随系统区域设置变化），如 4750 -> "4750.00"
inline std::string formatMoney(double value) {
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::fixed << std::setprecision(2) << roundToCents(value);
    return oss.str();
}

} // namespace payroll::core
