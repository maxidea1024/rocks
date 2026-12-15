#include "../../EditorBackend/Tests/SparksScanTestProject.h"
#include "../Private/Shell/ShellTryoutSparks.h"
#include "ShellTryoutSettingsTestSupport.h"

#include <cstdio>

#include <Config/CVarHandle.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigSnapshot.h>
#include <Core/Text/String.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <Localization/Loc.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <TestSupport/Test.h>

// 셸 Tryout Sparks 단계 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1, 32.95절
// EI6f1 리뷰 S2): 실제 ShellTryoutSettings boot(호스트와 같은 HostSettings::AddSessionAssignment)로
// 판정 → 봉인 전 대입 → 부팅 값 → Engine Subsystem 목록을 잇고, 판정마다 알림·스크립트 여부를 본다.
// 목록으로 Engine이 ScriptGame·ScriptWorld를 세우는 것은 EditorBackend
// TryoutSession_RunsSparksProgram이 본다.
namespace shell_tryout_sparks_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::shell_tryout_settings_test;
using sparks_scan_test::SparksScanProject;

namespace {

// 수정 시각이다: 원천, 그보다 늦은 목록, 이른 목록.
constexpr int64 SparksShellSourceTicks = 638000000500000000;
constexpr int64 SparksShellNewerTicks = 638000000600000000;
constexpr int64 SparksShellOlderTicks = 638000000400000000;
constexpr StringView SparksShellProjectName = "Cave";
constexpr StringView SparksShellConfiguration = "Debug";
constexpr StringView SparksShellMissingKey = "Shell.Tryout.SparksMissing";
constexpr StringView SparksShellStaleKey = "Shell.Tryout.SparksStale";
// 알림 부제를 담는 byte 수다.
constexpr usize SparksShellDetailBytes = 512;
// Engine Subsystem 칸 수다(시험 — 하나는 이미 찬 칸).
constexpr usize SparksShellSubsystemSlots = 2;

// 받은 알림이다(수와 마지막 키·부제).
struct SparksShellNotices {
    static void Record(const TextLiteral& text, StringView detail, void* state) noexcept {
        auto* self = static_cast<SparksShellNotices*>(state);
        ++self->count;
        self->key = text.Key();
        const usize bytes = detail.ByteCount() < SparksShellDetailBytes - 1
                                ? detail.ByteCount()
                                : SparksShellDetailBytes - 1;
        for (usize at = 0; at < bytes; ++at) {
            self->detail[at] = detail.Data()[at];
        }

        self->detailBytes = bytes;
    }

    StringView Detail() const noexcept {
        return StringView(detail, detailBytes);
    }

    uint32 count = 0;
    StringView key;
    char detail[SparksShellDetailBytes]{};
    usize detailBytes = 0;
};

// 프로젝트 기준 목록 상대 경로(SparksProgramFile과 같은 철자)다.
bool SparksShellProgramRelative(char (&out)[256]) noexcept {
    const int count = snprintf(
        out, sizeof(out), "out/%.*s-caveeditor-debug/Sparks/Program.sparkprogram.json",
        static_cast<int>(SparksHostPlatformName.ByteCount()), SparksHostPlatformName.Data());
    return count > 0 && static_cast<usize>(count) < sizeof(out);
}

ShellTryoutScripts SparksShellMaterial(const SparksScanProject& project) noexcept {
    return {.projectDirectory = project.Root(),
            .projectName = SparksShellProjectName,
            .configuration = SparksShellConfiguration};
}

// Tryout 문맥의 `script.program_file` 부팅 값이다(봉인 뒤 snapshot의 부팅 블록). 문맥이 없거나
// 변수가 등록되지 않았으면 시험 실패와 빈 값이다.
StringView SparksShellBootValue(ShellTryoutSettings& settings) noexcept {
    config::ConfigContext* context = settings.Context();
    CHECK(context != nullptr);
    if (context == nullptr) {
        return {};
    }

    auto variable = context->FindVariable("script.program_file");
    CHECK(variable.IsOk());
    if (!variable) {
        return {};
    }

    return cvar::ReadDynamic<String>(*context->Acquire(), variable.Value(), StringView());
}

} // namespace

// 목록이 원천보다 새로우면 알림 없이 목록을 부팅 값으로 넣고 ScriptGameSubsystem을 더한다.
// 이른 목록은 Stale 알림과 함께 같은 일을 한다.
TEST(ShellTryoutSparks_ProgramReachesBootValueAndSubsystems) {
    TryoutSettingsShellScene scene;
    TryoutSettingsBootProbe probe;
    ShellTryoutSettings settings(scene.allocator, scene.config.Get(),
                                 ShellTryoutSettingsBoot{&BootTryoutSettingsProbe, &probe});
    SparksScanProject project("shell-ready");
    REQUIRE(project.made);
    char relative[256];
    REQUIRE(SparksShellProgramRelative(relative));
    REQUIRE(project.Write("Scripts/Game/SparksPackage.json5", SparksShellSourceTicks));
    REQUIRE(project.Write("Scripts/Game/Main.spark", SparksShellSourceTicks));
    REQUIRE(project.Write(relative, SparksShellNewerTicks));
    StringBuilder<512> expected(scene.allocator);
    REQUIRE(SparksProgramFile(project.Root(), SparksShellProjectName, SparksShellConfiguration,
                              expected));

    {
        SparksShellNotices notices;
        ShellTryoutSparks sparks(scene.allocator, SparksShellMaterial(project),
                                 &SparksShellNotices::Record, &notices);
        REQUIRE(sparks.Boot(settings));
        CHECK(sparks.Scripts());
        CHECK(sparks.ProgramFile() == expected.View());
        CHECK(notices.count == 0);
        CHECK(probe.assignments == 1);
        CHECK(SparksShellBootValue(settings) == expected.View());
        EngineSubsystemType storage[SparksShellSubsystemSlots]{};
        usize count = 1;
        sparks.AddEngineSubsystems(Span<EngineSubsystemType>(storage), count);
        REQUIRE(count == 2);
        CHECK(storage[1].key == ScriptGameSubsystem::Type().key);
        settings.Release();
    }

    REQUIRE(project.Write(relative, SparksShellOlderTicks));
    {
        SparksShellNotices notices;
        ShellTryoutSparks sparks(scene.allocator, SparksShellMaterial(project),
                                 &SparksShellNotices::Record, &notices);
        REQUIRE(sparks.Boot(settings));
        CHECK(sparks.Scripts());
        CHECK(notices.count == 1);
        CHECK(notices.key == SparksShellStaleKey);
        CHECK(notices.Detail() == expected.View());
        CHECK(SparksShellBootValue(settings) == expected.View());
        settings.Release();
    }
}

// 스크립트 없이 시작하는 경우: 재료 없음(조용히), 패키지 없음(알림 없음), 목록 없음(Missing 알림 —
// 부제는 목록 경로), boot 함수 없음(Missing 알림). 어느 경우든 대입·ScriptGame이 없다.
TEST(ShellTryoutSparks_RunsWithoutScripts) {
    TryoutSettingsShellScene scene;
    TryoutSettingsBootProbe probe;
    ShellTryoutSettings settings(scene.allocator, scene.config.Get(),
                                 ShellTryoutSettingsBoot{&BootTryoutSettingsProbe, &probe});
    SparksScanProject project("shell-none");
    REQUIRE(project.made);

    const auto expectNoScripts = [&](ShellTryoutSparks& sparks) noexcept {
        CHECK(!sparks.Scripts());
        CHECK(sparks.ProgramFile().IsEmpty());
        CHECK(probe.assignments == 0);
        CHECK(SparksShellBootValue(settings).IsEmpty());
        EngineSubsystemType storage[SparksShellSubsystemSlots]{};
        usize count = 0;
        sparks.AddEngineSubsystems(Span<EngineSubsystemType>(storage), count);
        CHECK(count == 0);
        settings.Release();
    };

    {
        SparksShellNotices notices;
        ShellTryoutSparks sparks(scene.allocator, ShellTryoutScripts{}, &SparksShellNotices::Record,
                                 &notices);
        REQUIRE(sparks.Boot(settings));
        CHECK(notices.count == 0);
        expectNoScripts(sparks);
    }

    {
        SparksShellNotices notices;
        ShellTryoutSparks sparks(scene.allocator, SparksShellMaterial(project),
                                 &SparksShellNotices::Record, &notices);
        REQUIRE(sparks.Boot(settings));
        CHECK(notices.count == 0);
        expectNoScripts(sparks);
    }

    REQUIRE(project.Write("Scripts/SparksPackage.json5", SparksShellSourceTicks));
    StringBuilder<512> expected(scene.allocator);
    REQUIRE(SparksProgramFile(project.Root(), SparksShellProjectName, SparksShellConfiguration,
                              expected));
    {
        SparksShellNotices notices;
        ShellTryoutSparks sparks(scene.allocator, SparksShellMaterial(project),
                                 &SparksShellNotices::Record, &notices);
        REQUIRE(sparks.Boot(settings));
        CHECK(notices.count == 1);
        CHECK(notices.key == SparksShellMissingKey);
        CHECK(notices.Detail() == expected.View());
        expectNoScripts(sparks);
    }

    // boot 함수가 없는 셸(Tryout 설정 문맥 없음)은 목록이 있어도 스크립트 없이 간다.
    char relative[256];
    REQUIRE(SparksShellProgramRelative(relative));
    REQUIRE(project.Write(relative, SparksShellNewerTicks));
    ShellTryoutSettings unbooted(scene.allocator, scene.config.Get(), ShellTryoutSettingsBoot{});
    SparksShellNotices notices;
    ShellTryoutSparks sparks(scene.allocator, SparksShellMaterial(project),
                             &SparksShellNotices::Record, &notices);
    REQUIRE(sparks.Boot(unbooted));
    CHECK(!sparks.Scripts());
    CHECK(notices.count == 1);
    CHECK(notices.key == SparksShellMissingKey);
}

} // namespace shell_tryout_sparks_tests_file
