#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace openwyd_test {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& Registry() {
    static std::vector<TestCase> cases;
    return cases;
}

inline int& CurrentFailures() {
    static int failures = 0;
    return failures;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        Registry().push_back(TestCase{name, std::move(fn)});
    }
};

template <typename A, typename B>
void CheckEq(const A& a, const B& b, const char* exprA, const char* exprB, const char* file, int line) {
    if (!(a == b)) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_EQ failed: "
                  << exprA << " (" << a << ") != " << exprB << " (" << b << ")\n";
    }
}

template <typename A, typename B>
void CheckNe(const A& a, const B& b, const char* exprA, const char* exprB, const char* file, int line) {
    if (!(a != b)) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_NE failed: "
                  << exprA << " (" << a << ") == " << exprB << " (" << b << ")\n";
    }
}

template <typename A, typename B>
void CheckGt(const A& a, const B& b, const char* exprA, const char* exprB, const char* file, int line) {
    if (!(a > b)) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_GT failed: "
                  << exprA << " (" << a << ") <= " << exprB << " (" << b << ")\n";
    }
}

template <typename A, typename B>
void CheckGe(const A& a, const B& b, const char* exprA, const char* exprB, const char* file, int line) {
    if (!(a >= b)) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_GE failed: "
                  << exprA << " (" << a << ") < " << exprB << " (" << b << ")\n";
    }
}

template <typename A, typename B>
void CheckLt(const A& a, const B& b, const char* exprA, const char* exprB, const char* file, int line) {
    if (!(a < b)) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_LT failed: "
                  << exprA << " (" << a << ") >= " << exprB << " (" << b << ")\n";
    }
}

template <typename A, typename B>
void CheckLe(const A& a, const B& b, const char* exprA, const char* exprB, const char* file, int line) {
    if (!(a <= b)) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_LE failed: "
                  << exprA << " (" << a << ") > " << exprB << " (" << b << ")\n";
    }
}

inline void CheckTrue(bool cond, const char* expr, const char* file, int line) {
    if (!cond) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_TRUE failed: " << expr << "\n";
    }
}

inline void CheckFalse(bool cond, const char* expr, const char* file, int line) {
    if (cond) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_FALSE failed: " << expr << "\n";
    }
}

inline void CheckNear(double a, double b, double eps, const char* exprA, const char* exprB, const char* file, int line) {
    if (std::fabs(a - b) > eps) {
        ++CurrentFailures();
        std::cerr << file << ":" << line << ": EXPECT_NEAR failed: |"
                  << exprA << " (" << a << ") - " << exprB << " (" << b << ")| > " << eps << "\n";
    }
}

inline int RunAllTests() {
    int passed = 0;
    int failed = 0;
    for (const auto& tc : Registry()) {
        int before = CurrentFailures();
        try {
            tc.fn();
        } catch (const std::exception& ex) {
            ++CurrentFailures();
            std::cerr << "[EXCEPTION] " << tc.name << ": " << ex.what() << "\n";
        } catch (...) {
            ++CurrentFailures();
            std::cerr << "[EXCEPTION] " << tc.name << ": unknown exception\n";
        }
        if (CurrentFailures() == before) {
            ++passed;
            std::cout << "[  PASS  ] " << tc.name << "\n";
        } else {
            ++failed;
            std::cout << "[  FAIL  ] " << tc.name << "\n";
        }
    }
    std::cout << "Summary: " << passed << "/" << (passed + failed) << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}

} // namespace openwyd_test

#define TEST_CASE(name)                                                     \
    static void test_fn_##name();                                           \
    static ::openwyd_test::Registrar test_reg_##name(#name, test_fn_##name);\
    static void test_fn_##name()

#define EXPECT_EQ(a, b) ::openwyd_test::CheckEq((a), (b), #a, #b, __FILE__, __LINE__)
#define EXPECT_NE(a, b) ::openwyd_test::CheckNe((a), (b), #a, #b, __FILE__, __LINE__)
#define EXPECT_GT(a, b) ::openwyd_test::CheckGt((a), (b), #a, #b, __FILE__, __LINE__)
#define EXPECT_GE(a, b) ::openwyd_test::CheckGe((a), (b), #a, #b, __FILE__, __LINE__)
#define EXPECT_LT(a, b) ::openwyd_test::CheckLt((a), (b), #a, #b, __FILE__, __LINE__)
#define EXPECT_LE(a, b) ::openwyd_test::CheckLe((a), (b), #a, #b, __FILE__, __LINE__)
#define EXPECT_TRUE(cond) ::openwyd_test::CheckTrue(static_cast<bool>(cond), #cond, __FILE__, __LINE__)
#define EXPECT_FALSE(cond) ::openwyd_test::CheckFalse(static_cast<bool>(cond), #cond, __FILE__, __LINE__)
#define EXPECT_NEAR(a, b, eps) ::openwyd_test::CheckNear((a), (b), (eps), #a, #b, __FILE__, __LINE__)
