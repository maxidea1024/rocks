#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeDataRunTestEnv.h>

#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeCompiledUniformData.h>
#include <Plume/PlumeLiveConstant.h>
#include <Plume/PlumeTypeId.h>
#include <TestSupport/Test.h>

// Plume 공용 fixture 판정
// 보고다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md 공용 fixture,
// 06.12.14절 PU4f1c1): 시험 실행 파일이 시작할 때 TestSupport 실패 기록을 꽂아 fixture 안
// 판정(최적화 전후 비교·환경 해제·읽은 형식 근원 검사) 실패가 그 시험 하나의 실패가 되게 하고,
// Expect가 꽂힌 함수를 부르는지 본다. EngineTests는 PlumeCompiler·PlumeCook 시험을 한 실행 파일에
// 링크하므로 여기 하나로 둘 다 덮는다.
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
// vec3 근원의 칸 수와 즉시 상수 byte 수다.
constexpr uint32 FixtureFailureVec3Slots = 3;
constexpr usize FixtureFailureVec3Bytes = FixtureFailureVec3Slots * DataRunComponentBytes;
// 근원 종류 열거에 없는 값이다.
constexpr uint32 FixtureFailureUnknownKind = 99;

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

// 읽은 형식 실행의 근원 판정은 근원마다 한 번 보고한다: Unbound·맞는 근원은 보고 없이 참,
// 즉시 상수 크기 다름·표 밖 번호·half 인스턴스 속성·모르는 종류는 한 번 보고하고 거짓.
TEST(PlumeFixture_DataRunSourceFits) {
    Allocator& allocator = TestAllocator();
    PlumeCompiledSystemData data;
    REQUIRE(data.instanceLayout.AddVariable("System.Vec", PlumeTypes::Vec3).IsOk());
    REQUIRE(data.instanceLayout.AddVariable("System.Half", PlumeTypes::HalfVec3).IsOk());
    PlumeLiveConstant constant(allocator);
    REQUIRE(constant.value.TryResize(FixtureFailureVec3Bytes).IsOk());
    REQUIRE(data.liveConstants.TryPushBack(Move(constant)).IsOk());

    struct Case {
        PlumeUniformSourceKind kind;
        int32 index;
        uint32 slotCount;
        bool fits;
    };
    const Case cases[] = {
        {PlumeUniformSourceKind::Unbound, -1, FixtureFailureVec3Slots, true},
        {PlumeUniformSourceKind::LiveConstant, 0, FixtureFailureVec3Slots, true},
        {PlumeUniformSourceKind::LiveConstant, 0, FixtureFailureVec3Slots + 1, false},
        {PlumeUniformSourceKind::LiveConstant, 1, FixtureFailureVec3Slots, false},
        {PlumeUniformSourceKind::InstanceAttribute, 0, FixtureFailureVec3Slots, true},
        {PlumeUniformSourceKind::InstanceAttribute, 0, FixtureFailureVec3Slots - 1, false},
        {PlumeUniformSourceKind::InstanceAttribute, 1, FixtureFailureVec3Slots, false},
        {PlumeUniformSourceKind::InstanceAttribute, 2, FixtureFailureVec3Slots, false},
        {PlumeUniformSourceKind::Engine, 0, 1, true},
        {PlumeUniformSourceKind::Engine, -1, 1, false},
        {PlumeUniformSourceKind::User, 0, 1, false},
        {static_cast<PlumeUniformSourceKind>(FixtureFailureUnknownKind), 0, 1, false}};
    for (const Case& test : cases) {
        PlumeCompiledUniformData uniform(allocator);
        uniform.slotCount = test.slotCount;
        uniform.source.kind = test.kind;
        uniform.source.index = test.index;
        FixtureFailureProbe = FixtureFailureSeen{};
        const FixtureFailureReporter previous = SetFixtureFailureReporter(&FixtureFailureCapture);
        const bool fits = DataRunSourceFits(uniform, data);
        (void)SetFixtureFailureReporter(previous);
        CHECK(fits == test.fits);
        CHECK(FixtureFailureProbe.calls == (test.fits ? 0 : 1));
    }
}

} // namespace rocks::plume_compiler_test
