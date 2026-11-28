// TestFramework.h: minimal self-registering unit-test framework (no dependencies).
//
//   TEST_CASE("Vector2 normalization") { CHECK(...); CHECK_NEAR(a, b, eps); }
//
// Each TEST_CASE registers itself at static-initialization time; TestMain.cpp
// runs them all (optionally filtered by a substring given on the command line)
// and returns a non-zero exit code if any check failed.

#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace Gfx::Testing
{
    struct TestCase
    {
        const char* Name;
        const char* File;
        void (*Function)();
    };

    struct Results
    {
        int Checks = 0;
        int Failures = 0;
    };

    inline std::vector<TestCase>& Registry()
    {
        static std::vector<TestCase> tests;
        return tests;
    }

    inline Results& Current()
    {
        static Results results;
        return results;
    }

    struct Registrar
    {
        Registrar(const char* name, const char* file, void (*fn)()) { Registry().push_back({ name, file, fn }); }
    };

    inline void ReportFailure(const char* file, int line, const char* expression)
    {
        ++Current().Failures;
        std::printf("    FAIL %s:%d  %s\n", file, line, expression);
    }
}

#define GFX_TEST_CONCAT_INNER(a, b) a##b
#define GFX_TEST_CONCAT(a, b) GFX_TEST_CONCAT_INNER(a, b)

#define TEST_CASE(name)                                                                              \
    static void GFX_TEST_CONCAT(GfxTest_, __LINE__)();                                               \
    static const ::Gfx::Testing::Registrar GFX_TEST_CONCAT(GfxTestReg_, __LINE__)(                  \
        name, __FILE__, &GFX_TEST_CONCAT(GfxTest_, __LINE__));                                       \
    static void GFX_TEST_CONCAT(GfxTest_, __LINE__)()

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++::Gfx::Testing::Current().Checks;                                                          \
        if (!(cond)) ::Gfx::Testing::ReportFailure(__FILE__, __LINE__, #cond);                       \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs(static_cast<double>(a) - static_cast<double>(b)) <= static_cast<double>(eps))
