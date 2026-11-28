// TestMain.cpp: runs every registered TEST_CASE.
// Usage: Tests.exe [name-substring]   (exit code 0 = all passed)

#include "TestFramework.h"

#include "../Core/Logger.h"

#include <cstring>

int main(int argc, char** argv)
{
    using namespace Gfx::Testing;

    // Keep test output readable: only warnings and above, to stderr.
    Gfx::LoggerConfig log;
    log.Level = Gfx::LogLevel::Warning;
    log.DebugOutput = false;
    log.StdErrOutput = false;
    Gfx::Logger::Configure(log);

    const char* filter = argc > 1 ? argv[1] : nullptr;
    int run = 0, failedTests = 0;
    for (const TestCase& test : Registry())
    {
        if (filter && !std::strstr(test.Name, filter))
            continue;
        const int before = Current().Failures;
        test.Function();
        ++run;
        const bool ok = Current().Failures == before;
        failedTests += ok ? 0 : 1;
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", test.Name);
    }
    std::printf("\n%d tests, %d checks, %d failed checks, %d failed tests\n", run, Current().Checks,
                Current().Failures, failedTests);
    Gfx::Logger::Shutdown();
    return Current().Failures == 0 && run > 0 ? 0 : 1;
}
