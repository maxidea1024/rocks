#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Platform/Fatal.h>

namespace rocks::plume_compiler_test {

namespace {

// 꽂힌 판정 실패 보고 함수다(시험 스레드에서만 바꾸고 읽는다 — 06.12.13절 공용 fixture).
FixtureFailureReporter PlumeFixtureFailureReporterSlot = nullptr;

} // namespace

FixtureFailureReporter SetFixtureFailureReporter(FixtureFailureReporter reporter) noexcept {
    const FixtureFailureReporter previous = PlumeFixtureFailureReporterSlot;
    PlumeFixtureFailureReporterSlot = reporter;
    return previous;
}

bool Expect(bool condition, const char* message, const char* file, int line) noexcept {
    if (condition) {
        return true;
    }

    if (PlumeFixtureFailureReporterSlot == nullptr) {
        platform::Fatal(message);
    }

    PlumeFixtureFailureReporterSlot(message, file, line);
    return false;
}

} // namespace rocks::plume_compiler_test
