#include "FontTextTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Assets/UiFontSource.h>

#include <string.h>

// 글꼴 소스의 수명 계약이다(Docs/Design/UiToolkit 53.21.5절): FontText에 붙은 채 부서진 소스는 다음
// 프레임이 부서진 객체를 부르므로 그 자리에서 Fatal이다. 떼고 부수면 아무 일도 없다. Fatal은
// 프로세스를 끝내므로 자식 프로세스에서 본다.
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace font_source_lifetime_tests_file {

using namespace rocks;
using namespace rocks::ui;

namespace {

constexpr char LifetimeProbeMode[] = "ui-font-source-lifetime";
constexpr char AttachedScenario[] = "destroyed-while-attached";
constexpr char DetachedScenario[] = "destroyed-after-removal";
// 실행 파일, --process-probe, 모드, 시나리오 차례다.
constexpr int LifetimeScenarioArgument = 3;
constexpr usize LifetimePathCapacity = 4096;
constexpr usize LifetimeErrorCapacity = 4096;
// 자식이 시험할 자리까지 가지 못했다. 정상 종료(0)와 Fatal 둘 다와 구별한다.
constexpr uint32 LifetimeSetupFailed = 77;

// 글꼴을 하나도 주지 않는 소스다.
class EmptyFontSource final : public UiFontSource {
public:
    Result<void> Acquire(UiAssetKey) noexcept override {
        return Result<void>::Success();
    }

    void Release(UiAssetKey) noexcept override {
    }

    UiFontState Find(UiAssetKey) const noexcept override {
        return {.status = UiAssetStatus::Failed};
    }

    uint64 Revision() const noexcept override {
        return 0;
    }
};

// 자식 쪽이다.
int LifetimeProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    if (argc <= LifetimeScenarioArgument) {
        return static_cast<int>(LifetimeSetupFailed);
    }

    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    auto source = UniquePtr<EmptyFontSource>::TryMake(allocator);
    if (!source || !fonttexttest::InitializeRoboto(allocator, font)) {
        return static_cast<int>(LifetimeSetupFailed);
    }

    const auto id = font.AddFontSource(*source.Value());
    if (!id || source.Value()->AttachedTextCount() != 1) {
        return static_cast<int>(LifetimeSetupFailed);
    }

    if (strcmp(argv[LifetimeScenarioArgument], DetachedScenario) == 0) {
        font.RemoveFontSource(id.Value());
    }

    source.Value().Reset();
    return 0;
}

const bool LifetimeProbeRegistered =
    rocks::test::RegisterProcessProbe(LifetimeProbeMode, &LifetimeProbe);

struct LifetimeRun {
    bool ran = false;
    platform::ProcessExit exit{};
    char error[LifetimeErrorCapacity] = {};
};

// 자식을 띄워 끝날 때까지 기다린다(시간 한도를 두지 않는다 — 기계 부하로 결과가 바뀌지 않게).
LifetimeRun RunLifetimeProbe(const char* scenario) noexcept {
    LifetimeRun result;
    char executable[LifetimePathCapacity];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return result;
    }

    constexpr char ProbeSwitch[] = "--process-probe";
    const platform::ProcessArgument arguments[] = {
        {ProbeSwitch, sizeof(ProbeSwitch) - 1},
        {LifetimeProbeMode, sizeof(LifetimeProbeMode) - 1},
        {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    platform::ProcessRunOptions options;
    options.error = result.error;
    options.errorCapacity = sizeof(result.error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    result.ran = static_cast<bool>(run.status) && !run.timedOut;
    result.exit = run.exit;
    return result;
}

} // namespace

TEST(UiWindowHost_DestroyingAnAttachedFontSourceIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(LifetimeProbeRegistered);
    const LifetimeRun attached = RunLifetimeProbe(AttachedScenario);
    REQUIRE(attached.ran);
    CHECK(attached.exit.kind != platform::ProcessExitKind::Exited ||
          (attached.exit.code != 0 && attached.exit.code != LifetimeSetupFailed));
    CHECK(strstr(attached.error, "A UI font source was destroyed while a FontText still uses it") !=
          nullptr);

    const LifetimeRun detached = RunLifetimeProbe(DetachedScenario);
    REQUIRE(detached.ran);
    CHECK(detached.exit.kind == platform::ProcessExitKind::Exited && detached.exit.code == 0);
}

} // namespace font_source_lifetime_tests_file
