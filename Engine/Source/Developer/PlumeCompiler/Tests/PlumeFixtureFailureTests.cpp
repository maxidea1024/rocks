#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>

// Plume 공용 fixture 판정 보고다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md
// 공용 fixture, 06.12.14절 PU4f1c1): 시험 실행 파일이 시작할 때 TestSupport 실패 기록을 꽂아
// fixture 안 판정(최적화 전후 비교·환경 해제·읽은 형식 근원 검사) 실패가 그 시험 하나의 실패가 되게
// 하고, Expect가 꽂힌 함수를 부르는지 본다. EngineTests는 PlumeCompiler·PlumeCook 시험을 한 실행
// 파일에 링크하므로 여기 하나로 둘 다 덮는다.
namespace rocks::plume_compiler_test {

namespace {

// 정적 초기화에서 TestSupport 실패 기록을 꽂는다(시험이 돌기 전).
struct FixtureFailureInstall {
    FixtureFailureInstall() noexcept {
        (void)SetFixtureFailureReporter(&test::RecordFailure);
    }
};

const FixtureFailureInstall FixtureFailureInstalled;

constexpr int FixtureFailureProbeLine = 7;
constexpr StringView FixtureFailureProbeMessage = "probe verdict";
constexpr StringView FixtureFailureProbeFile = "probe.h";

// 시험용 보고 함수가 받은 것이다(시험 스레드에서만 쓴다).
struct FixtureFailureSeen {
    int calls = 0;
    StringView message;
    StringView file;
    int line = 0;
};

FixtureFailureSeen FixtureFailureProbe;

void FixtureFailureCapture(const char* message, const char* file, int line) noexcept {
    ++FixtureFailureProbe.calls;
    FixtureFailureProbe.message = StringView(message);
    FixtureFailureProbe.file = StringView(file);
    FixtureFailureProbe.line = line;
}

} // namespace

// Expect(false)는 꽂힌 함수를 메시지·위치와 함께 한 번 부르고 거짓, Expect(true)는 부르지 않고 참,
// SetFixtureFailureReporter는 앞 값을 돌려준다(시험 실행 파일이 꽂은 실패 기록).
TEST(PlumeFixture_ExpectReports) {
    FixtureFailureProbe = FixtureFailureSeen{};
    const FixtureFailureReporter previous = SetFixtureFailureReporter(&FixtureFailureCapture);
    const bool passed = Expect(true, FixtureFailureProbeMessage.Data(),
                               FixtureFailureProbeFile.Data(), FixtureFailureProbeLine);
    const int callsAfterPass = FixtureFailureProbe.calls;
    const bool failed = Expect(false, FixtureFailureProbeMessage.Data(),
                               FixtureFailureProbeFile.Data(), FixtureFailureProbeLine);
    const FixtureFailureReporter swapped = SetFixtureFailureReporter(previous);
    CHECK(previous == &test::RecordFailure);
    CHECK(swapped == &FixtureFailureCapture);
    CHECK(passed);
    CHECK(callsAfterPass == 0);
    CHECK(!failed);
    CHECK(FixtureFailureProbe.calls == 1);
    CHECK(FixtureFailureProbe.message == FixtureFailureProbeMessage);
    CHECK(FixtureFailureProbe.file == FixtureFailureProbeFile);
    CHECK(FixtureFailureProbe.line == FixtureFailureProbeLine);
}

} // namespace rocks::plume_compiler_test
