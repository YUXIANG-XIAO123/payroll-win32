// PayrollWin32 · M2 数据层 + 服务层测试入口
#include <iostream>

int runDataTests();
int runAppTests();

int main() {
    std::cout << "=== Data layer tests ===\n";
    const int dataFailed = runDataTests();

    std::cout << "\n=== App service tests ===\n";
    const int appFailed = runAppTests();

    std::cout << "\n=== Summary ===\n";
    std::cout << "data tests: " << (dataFailed == 0 ? "PASS" : "FAIL") << "\n";
    std::cout << "app tests : " << (appFailed == 0 ? "PASS" : "FAIL") << "\n";

    if (dataFailed == 0 && appFailed == 0) {
        std::cout << "ALL M2 TESTS PASSED\n";
        return 0;
    }
    std::cout << "M2 TESTS FAILED\n";
    return 1;
}
