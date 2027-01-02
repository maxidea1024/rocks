// bake-hlod 명령의 시험이다(Docs/Design/Hlod 3.7절): 인자, 굽지 못할 레벨, 멈춤. 굽기 자체는
// HlodLevelBakeTests가 본다.
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <LevelAssetsEditor/LevelBakeLock.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>

#include "../../../../../../Source/Editor/EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../../../../../../Source/Editor/EditorFramework/Tests/ShellCommandletTestSupport.h"
#include "../Private/BakeHlodCommand.h"
#include "../Private/BakeHlodInputs.h"
#include "../Private/BakeHlodOptions.h"

namespace rocks::test::bake_hlod_command_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using shell_commandlet_test::CommandletCapture;

namespace {

constexpr StringView LevelArgument = "--level=/Game/Maps/Main";
// 시험의 출력을 진행 줄과 섞지 않는다.
constexpr StringView QuietArgument = "--no-progress";

struct CommandScene {
    explicit CommandScene(AssetEnv& env) noexcept
        : services(env.allocator), level(env), capture(env.allocator), sources(env.allocator),
          builders(env.allocator) {
        ready = level.Start(env, nullptr, nullptr, {}, {}, nullptr, &services);
    }

    template <typename... Args>
    int32 Run(const Args&... args) noexcept {
        capture.Clear();
        const StringView given[] = {args...};
        editor::ShellCommandletContext context{.allocator = level.allocator,
                                               .assets = level.base.session,
                                               .levels = *level.levels,
                                               .worldServices = services,
                                               .output = capture.output,
                                               .isStopRequested = isStopRequested};
        const BakeHlodInputs inputs{sources, builders,
                                    BakeHlodInputs::ReadProfile::CreateLambda(
                                        [](editor::EditorAssetSession&, TargetProfile&) noexcept {
                                            return Result<void>::Success();
                                        })};
        auto code = RunBakeHlodCommand(inputs, context, Span<const StringView>(given));
        return code ? code.Value() : -1;
    }

    bool Said(StringView text) const noexcept {
        return capture.err.View().Contains(text);
    }

    editor::EditorWorldServices services;
    LevelScene level;
    CommandletCapture capture;
    HlodSourceTable sources;
    HlodBuilderTable builders;
    bool (*isStopRequested)() noexcept = nullptr;
    bool ready = false;
};

template <typename... Args>
bool Reads(BakeHlodOptions& options, const Args&... args) noexcept {
    const StringView given[] = {args...};
    options = BakeHlodOptions();
    StringView problem;
    return ReadBakeHlodOptions(Span<const StringView>(given), options, problem) &&
           problem.IsEmpty();
}

} // namespace

TEST(BakeHlodCommand_ReadsOptions) {
    BakeHlodOptions options;
    REQUIRE(Reads(options, LevelArgument));
    CHECK(options.level == "/Game/Maps/Main");
    CHECK((!options.isForced && !options.isDiscarding));
    CHECK(options.waitMilliseconds == BakeHlodOptions::DefaultWaitMilliseconds);

    REQUIRE(Reads(options, LevelArgument, "--force", "--discard", "--wait=3", QuietArgument));
    CHECK((options.isForced && options.isDiscarding));
    CHECK(options.waitMilliseconds == 3000);
    CHECK(options.progress.mode == CommandProgressMode::Off);

    CHECK((Reads(options, LevelArgument, "--delete") && options.isDeleting));
    CHECK(!Reads(options, LevelArgument, "--delete", "--force"));
    CHECK(!Reads(options, LevelArgument, "--delete", "--discard"));
    CHECK((Reads(options, LevelArgument, "--check") && options.isChecking));
    CHECK(!Reads(options, LevelArgument, "--check", "--force"));
    CHECK(!Reads(options, LevelArgument, "--check", "--delete"));
    CHECK(!Reads(options, LevelArgument, "--check", "--cell=Main_1_2"));
    REQUIRE((Reads(options, LevelArgument, "--force") && !options.isPartial));
    REQUIRE((Reads(options, LevelArgument, "--cell=", QuietArgument) == false));
    CHECK(!Reads(options, "--force"));
    CHECK(!Reads(options, "--level="));
    CHECK(!Reads(options, LevelArgument, LevelArgument));
    CHECK(!Reads(options, LevelArgument, "--force", "--force"));
    CHECK(!Reads(options, LevelArgument, "--wait=soon"));
    CHECK(!Reads(options, LevelArgument, "--wait=1", "--wait=2"));
    CHECK(!Reads(options, LevelArgument, "--progress=maybe"));
    CHECK(!Reads(options, LevelArgument, "--unknown"));
}

TEST(BakeHlodCommand_ReadsWhatToBake) {
    const StringView given[] = {LevelArgument, "--cell=B", "--layer=/Game/Hlod/Near", "--cell=A"};
    BakeHlodOptions options;
    StringView problem;
    REQUIRE((ReadBakeHlodOptions(Span<const StringView>(given), options, problem)));
    CHECK(options.isPartial);
    SystemAllocator allocator;
    Array<StringView> cells(allocator);
    Array<StringView> layers(allocator);
    REQUIRE(ListBakeHlodValues(options, "--cell", cells));
    REQUIRE(ListBakeHlodValues(options, "--layer", layers));
    CHECK((cells.Size() == 2 && cells[0] == "B" && cells[1] == "A"));
    CHECK((layers.Size() == 1 && layers[0] == "/Game/Hlod/Near"));
}

TEST(BakeHlodCommand_RefusesWhatCannotBeBaked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Run("--level") == BakeHlodMisused);
    CHECK(scene.Said("usage:"));
    CHECK(scene.Run("--level=/Game/Maps/Missing", QuietArgument) == BakeHlodRefused);

    // 스트리밍을 켜지 않은 레벨이다.
    CHECK(scene.Run(LevelArgument, QuietArgument) == BakeHlodRefused);
    CHECK(scene.Said("has no streaming cells"));
}

TEST(BakeHlodCommand_RefusesWhileAnotherBakeRuns) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    LevelBakeLock other;
    auto held = other.TryAcquire(scene.level.base.session.Layout().IntermediateDirectory(),
                                 FixedId(MainLevelId));
    REQUIRE((held && held.Value()));
    CHECK(scene.Run(LevelArgument, QuietArgument) == BakeHlodRefused);
    CHECK(scene.Said("is running"));

    other.Release();
    CHECK(scene.Run(LevelArgument, QuietArgument) == BakeHlodRefused);
    CHECK(!scene.Said("is running"));
}

TEST(BakeHlodCommand_DeletesOnlyWhatIsThere) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Run("--level=/Game/Maps/Missing", "--delete", QuietArgument) == BakeHlodRefused);
    CHECK(scene.Run(LevelArgument, "--delete", QuietArgument) == 0);
    CHECK(scene.capture.out.View().Contains("has no saved HLOD"));
    CHECK(!scene.level.levels->IsOpen());
}

TEST(BakeHlodCommand_StopsBeforeItStarts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    scene.isStopRequested = []() noexcept { return true; };
    CHECK(scene.Run(LevelArgument, QuietArgument) == CommandletCancelledExitCode);
    CHECK(!scene.level.levels->IsOpen());
}

} // namespace rocks::test::bake_hlod_command_tests_file
