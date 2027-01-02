// build-navigation 명령의 시험이다(Docs/Design/Navigation 14.12절): 인자, 레벨 고르기, 짓고 저장,
// 건너뛰기, 읽지 못한 메시, 끝나지 않은 짓기, --check.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../EditorBackend/Tests/MeshBatchSourceTestSupport.h"
#include "../../EditorFramework/Tests/ShellCommandletTestSupport.h"
#include "../../../Developer/LevelAssetsEditor/Tests/RecordingNavigation.h"
#include "../Private/Navigation/NavigationBuildCommand.h"
#include "../Private/Navigation/NavigationBuildOptions.h"

#include <Base/InitializerList.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <TestSupport/Test.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks::test::navigation_build_command_tests_file {

using namespace rocks::editor;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::MainLevelPath;
using level_navigation_test::RecordingNavigation;
using mesh_batch_source_test::AddMeshesToLevel;
using mesh_batch_source_test::AssetEnv;
using mesh_batch_source_test::ChairMesh;
using mesh_batch_source_test::RegisterBatchTypes;
using shell_commandlet_test::CommandletCapture;

namespace {

constexpr uint64 EngineLevelId = 5771;
constexpr StringView EngineLevelPath = "/Engine/Maps/NavigationCommand";
constexpr uint8 NavigationBytes[] = {1, 2, 3};

// 명령은 레벨을 스스로 여므로 새 World의 navigation이 어떤 상태로 열릴지 미리 정한다.
struct NavigationPlan {
    NavigationBuildStatus opened;
    bool hasNavigation = true;
    bool hasBounds = true;
    bool finishes = true;
    // 연 World와 지으라는 요청의 누적 수다.
    uint32 worlds = 0;
    uint32 requests = 0;
};

NavigationPlan plan;

class PlannedNavigationSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        ++plan.worlds;
        navigation.status = plan.opened;
        navigation.hasNavigation = plan.hasNavigation;
        navigation.finishesRequest = plan.finishes;
        if (plan.hasBounds) {
            if (auto filled = navigation.exportBytes.TryAppend(Span<const uint8>(NavigationBytes));
                !filled) {
                return filled;
            }
        }

        return world.SetNavigationSystem(&navigation);
    }

    void Deinitialize(World& world) noexcept override {
        plan.requests += navigation.requests;
        (void)world.SetNavigationSystem(nullptr);
    }

    RecordingNavigation navigation;
};

// 레벨 둘이 있는 프로젝트다. 장면 렌더는 없다.
struct CommandScene {
    explicit CommandScene(AssetEnv& env) noexcept
        : type(MakeSubsystemType<WorldSubsystem, PlannedNavigationSubsystem>("PlannedNavigation")),
          catalog(env.allocator), services(env.allocator), level(env), capture(env.allocator) {
        plan = NavigationPlan{};
        level.extraTypes = &RegisterBatchTypes;
        auto added =
            catalog.Add("NavigationBuildCommandTests", Span<const WorldSubsystemType>(&type, 1));
        if (added) {
            token = added.Value();
            isAdded = true;
            ready = level.Start(env, &catalog, nullptr, {}, {}, nullptr, &services);
        }
    }

    ~CommandScene() {
        if (level.levels) {
            CHECK(level.levels->Close(true).IsOk());
        }

        if (isAdded) {
            catalog.Remove(token);
        }
    }

    // 종료 코드다. 명령이 오류로 끝나면 -1이다.
    int32 Run(std::initializer_list<StringView> args) noexcept {
        capture.Clear();
        ShellCommandletContext context{.allocator = level.allocator,
                                       .assets = level.base.session,
                                       .levels = *level.levels,
                                       .worldServices = services,
                                       .output = capture.output};
        const auto ran =
            RunNavigationBuildCommand(context, Span<const StringView>(args.begin(), args.size()));
        // 마지막 World의 요청도 센다.
        CHECK(level.levels->Close(true).IsOk());
        return ran ? ran.Value() : -1;
    }

    bool Printed(StringView text) const noexcept {
        return capture.out.View().Contains(text);
    }

    bool Complained(StringView text) const noexcept {
        return capture.err.View().Contains(text);
    }

    WorldSubsystemType type;
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    EditorWorldServices services;
    LevelScene level;
    CommandletCapture capture;
    bool isAdded = false;
    bool ready = false;
};

} // namespace

TEST(NavigationBuildCommand_ReadsArguments) {
    SystemAllocator allocator;
    NavigationBuildOptions options(allocator);
    const StringView given[] = {"--level=/Game/A", "--check", "--level=/Game/B", "--level=/Game/A"};
    const auto read = options.Read(given);
    CHECK(read && read.Value().IsEmpty());
    CHECK(options.isCheck);
    REQUIRE(options.levels.Size() == 2);
    CHECK(options.levels[0] == "/Game/A" && options.levels[1] == "/Game/B");

    // 앞에 읽은 것은 남지 않는다.
    CHECK(options.Read({}) && options.levels.IsEmpty() && !options.isCheck);
    for (const StringView wrong : {StringView("--level="), StringView("--level"),
                                   StringView("--rebuild"), StringView("/Game/A")}) {
        const auto refused = options.Read(Span<const StringView>(&wrong, 1));
        CHECK(refused && refused.Value() == wrong);
    }
}

TEST(NavigationBuildCommand_WrongArgumentOpensNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Run({"--all"}) == 2);
    CHECK(scene.Complained("unknown argument '--all'") && scene.Complained("usage: "));
    CHECK(plan.worlds == 0);
}

// 레벨을 주지 않으면 프로젝트의 레벨 모두를 짓는다. 엔진의 레벨은 건드리지 않는다.
TEST(NavigationBuildCommand_BuildsEveryProjectLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.level.MakeLevel(env, EngineLevelPath, EngineLevelId));
    plan.opened.neverBuilt = true;
    CHECK(scene.Run({}) == 0);
    CHECK(plan.worlds == 2 && plan.requests == 2);
    CHECK(scene.Printed("/Game/Maps/Main: built and saved"));
    CHECK(scene.Printed("2 built, 0 skipped, 0 failed"));
    CHECK(!scene.Printed(EngineLevelPath));
    CHECK(scene.capture.err.IsEmpty());
}

// 경계도 데이터도 없거나 navigation을 끈 레벨은 저장하지 않는다.
TEST(NavigationBuildCommand_SkipsLevelsWithoutNavigation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    plan.hasBounds = false;
    CHECK(scene.Run({"--level=/Game/Maps/Main"}) == 0);
    CHECK(scene.Printed("0 built, 1 skipped, 0 failed"));

    // 경계를 지운 뒤 남은 데이터는 지워야 하므로 짓는다.
    plan.opened.storedOutdated = true;
    CHECK(scene.Run({"--level=/Game/Maps/Main"}) == 0);
    CHECK(scene.Printed("1 built, 0 skipped, 0 failed"));
    CHECK(plan.requests == 1);

    plan.hasNavigation = false;
    CHECK(scene.Run({"--level=/Game/Maps/Main"}) == 0);
    CHECK(scene.Printed("0 built, 1 skipped, 0 failed"));
    CHECK(plan.requests == 1);
}

// 읽지 못한 메시가 있는 레벨은 짓지 않고, 나머지 레벨은 계속한다.
TEST(NavigationBuildCommand_RefusesUnreadMeshes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(AddMeshesToLevel(scene.level, env, MainLevelId, {ChairMesh}));
    plan.opened.neverBuilt = true;
    CHECK(scene.Run({}) == 1);
    CHECK(scene.Complained("1 meshes of /Game/Maps/Main could not be read"));
    CHECK(scene.Printed("1 built, 0 skipped, 1 failed"));
    CHECK(plan.worlds == 2 && plan.requests == 1);
}

// 없는 레벨과 끝나지 않은 짓기는 실패다.
TEST(NavigationBuildCommand_CountsFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    plan.opened.neverBuilt = true;
    CHECK(scene.Run({"--level=/Game/Maps/Missing", "--level=/Game/Maps/Main"}) == 1);
    CHECK(scene.Complained("was not found"));
    CHECK(scene.Printed("1 built, 0 skipped, 1 failed"));

    plan.finishes = false;
    CHECK(scene.Run({"--level=/Game/Maps/Main"}) == 1);
    CHECK(scene.Complained("was not finished"));

    // 형상이 오지 않는데 읽어 줄 장면이 없으면 기다리지 않는다.
    plan.finishes = true;
    plan.opened.waitingForGeometry = true;
    CHECK(scene.Run({"--level=/Game/Maps/Main"}) == 1);
    CHECK(scene.Complained("did not finish loading"));
}

TEST(NavigationBuildCommand_CheckOnlyReports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Run({"--check"}) == 0);
    CHECK(scene.Printed("2 up to date, 0 need a rebuild, 0 skipped, 0 failed"));

    plan.opened.unusable = true;
    CHECK(scene.Run({"--check", "--level=/Game/Maps/Main"}) == 1);
    CHECK(scene.Printed("/Game/Maps/Main: needs a rebuild"));
    CHECK(scene.Printed("0 up to date, 1 need a rebuild, 0 skipped, 0 failed"));
    CHECK(plan.requests == 0);
}

} // namespace rocks::test::navigation_build_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
