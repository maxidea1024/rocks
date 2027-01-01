#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../../EditorAssetSource/Tests/EditorAssetSourceTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <EditorAssetSourceHost/EditorAssetSourceProject.h>
#include <TestSupport/Test.h>

// 원천 호스트용 프로젝트 세션 시험이다(Docs/Design/RocksStrata 39.4절 ES2): 연 세션의 칸, 실패
// (빈 디렉터리·이미 열림·기술자 없음·없는 디렉터리), 연 동안 DB 잠금을 쥐지 않음, Registry 문맥
// 상수가 서로 다름(셸 EditorAssetContext와의 비교는 ES4 EditorTests).
namespace rocks::test::editor_asset_source_project_tests_file {

using namespace rocks::commandlet_test;

constexpr StringView ProjectTypeModule = "AssetTestFixtures";

// hook을 걸지 않는다(fixture 타입에는 제품 hook 대상 타입이 없다).
Result<void> ProjectNoHooks(void*, AssetTypeHookTable&,
                            Array<AssetTypeHookRegistration>&) noexcept {
    return Result<void>::Success();
}

EditorAssetSourceProjectOptions ProjectFixtureOptions() noexcept {
    EditorAssetSourceProjectOptions options;
    options.typeModule = ProjectTypeModule;
    options.typeHooks.registerHooks = &ProjectNoHooks;
    return options;
}

// 연 세션: 칸이 채워지고(배치 루트·Game 마운트·엔진 디렉터리·이름 pool·설정 Registry 문맥),
// 연 동안 DB 잠금을 다른 객체가 잡을 수 있다. 이미 열렸으면 InvalidArgument이고 연 세션은 그대로다.
// 닫으면 다시 연다.
TEST(EditorAssetSourceProject_OpenClose) {
    CommandScene scene("source-project-open");
    REQUIRE(scene.ready && scene.MakeDirectory("Content"));
    EditorAssetSourceProject project;
    CHECK(!project.IsOpen());
    project.Close();

    REQUIRE(project.Open(test::ProcessModules(), scene.root.Root(), ProjectFixtureOptions()));
    CHECK(project.IsOpen());
    CHECK(project.Layout().Root().EndsWith(scene.root.Root(), StringComparison::CaseSensitive));
    CHECK(project.Layout().HasMount(AssetMount::Game));
    CHECK(!project.Layout().EngineDirectory().IsEmpty());
    CHECK(project.Index().Count() != 0);
    CHECK(project.ConfigAccess().context == EditorAssetSourceProjectContext);
    CHECK(project.ConfigAccess().context == project.ConfigRegistry().OwnerAccess().context);
    {
        AssetDatabaseLock other;
        CHECK(other.Acquire(project.Layout(), 0));
        other.Release();
    }

    const auto twice =
        project.Open(test::ProcessModules(), scene.root.Root(), ProjectFixtureOptions());
    CHECK(!twice && twice.Error() == ErrorCode::InvalidArgument);
    CHECK(project.IsOpen());

    project.Close();
    CHECK(!project.IsOpen());
    REQUIRE(project.Open(test::ProcessModules(), scene.root.Root(), ProjectFixtureOptions()));
    project.Close();
}

// 실패: 빈 디렉터리(엔진 전용) InvalidArgument, 기술자가 없는 디렉터리 NotFound(위로 올라가
// 찾지 않는다 — 기술자 없음 Error), 없는 디렉터리는 실패다. 실패마다 Error 로그를 남기고 닫힌
// 상태다.
TEST(EditorAssetSourceProject_OpenFailures) {
    editor_source_test::SourceLogs logs;
    EditorAssetSourceProject project;
    auto failed = project.Open(test::ProcessModules(), StringView(), ProjectFixtureOptions());
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(!project.IsOpen());
    CHECK(logs.Count(LogLevel::Error, "could not open (InvalidArgument)") == 1);

    asset_database_test::TempProject bare("source-project-bare");
    REQUIRE(bare.made);
    failed = project.Open(test::ProcessModules(), bare.Root(), ProjectFixtureOptions());
    CHECK(!failed && failed.Error() == ErrorCode::NotFound);
    CHECK(!project.IsOpen());
    CHECK(logs.Count(LogLevel::Error, "There is no '*.rocksproject' in", bare.Root()) == 1);
    CHECK(logs.Count(LogLevel::Error, "could not open (NotFound)") == 1);

    failed = project.Open(test::ProcessModules(), "rocks-editor-source-project-missing",
                          ProjectFixtureOptions());
    CHECK(!failed);
    CHECK(!project.IsOpen());
}

// 프로젝트가 켠 플러그인(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 6항
// b): 링크한 플러그인의 타입은 세션 타입 표에 있고, 링크되지 않은 모듈은 Warning 로그로 계속하며,
// 모르는 플러그인을 켠 기술자는 이유 로그와 실패다.
TEST(EditorAssetSourceProject_StartsProjectPlugins) {
    editor_source_test::SourceLogs logs;
    CommandScene scene("source-project-plugins");
    REQUIRE(scene.ready && scene.MakeDirectory("Content"));
    REQUIRE(scene.MakeDirectory("Plugins") && scene.MakeDirectory("Plugins/Ghost"));
    REQUIRE(scene.WriteFile("Plugins/Ghost/Ghost.rocksplugin",
                            "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                            "\"friendlyName\": \"Ghost\", \"modules\": [ { \"name\": "
                            "\"GhostSourceModule\", \"type\": \"Runtime\" } ] }\n"));
    REQUIRE(scene.WriteFile(
        "Scene.rocksproject",
        "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { \"name\": "
        "\"UiInventorySample\", \"enabled\": true }, { \"name\": \"Ghost\", "
        "\"enabled\": true } ] }\n"));
    EditorAssetSourceProject project;
    REQUIRE(project.Open(test::ProcessModules(), scene.root.Root(), ProjectFixtureOptions()));
    const StringView screen = "InventoryScreen";
    CHECK(static_cast<bool>(
        project.Types().AcquireByToolName(Span<const char>(screen.Data(), screen.ByteCount()))));
    CHECK(logs.Count(LogLevel::Warning, "'GhostSourceModule' is not linked into this host") == 1);
    project.Close();

    REQUIRE(scene.WriteFile("Scene.rocksproject",
                            "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { "
                            "\"name\": \"NoSuchPlugin\", "
                            "\"enabled\": true } ] }\n"));
    const auto failed =
        project.Open(test::ProcessModules(), scene.root.Root(), ProjectFixtureOptions());
    CHECK(!failed && failed.Error() == ErrorCode::CorruptData);
    CHECK(logs.Count(LogLevel::Error, "The project plugin content could not be mounted",
                     "NoSuchPlugin") == 1);
}

// 레벨 타입 모듈(PUD457 — Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.2절):
// 세션이 에셋 명령과 같은 목록(LevelTypeModules)을 시작해, 레벨에 놓는 컴포넌트(EnginePlume 효과,
// Ai 행동 트리, ScriptWorld 스크립트, WorldStreaming 스트리밍 소스)가 세션 타입 표에 있다. 빠지면
// 그 타입이 든 레벨이 읽기 전용으로 열린다.
TEST(EditorAssetSourceProject_StartsLevelTypeModules) {
    CommandScene scene("source-project-level-types");
    REQUIRE(scene.ready && scene.MakeDirectory("Content"));
    EditorAssetSourceProject project;
    REQUIRE(project.Open(test::ProcessModules(), scene.root.Root(), ProjectFixtureOptions()));
    const StringView levelTypes[] = {"EffectComponent", "BehaviorTreeComponent",
                                     "ScriptableComponent", "StreamingSourceComponent"};
    for (const StringView name : levelTypes) {
        CHECK(static_cast<bool>(
            project.Types().AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()))));
    }

    project.Close();
}

// Registry 문맥 상수: 원천·프로젝트 세션·명령은 서로 다르다.
TEST(EditorAssetSourceProject_Contexts) {
    CHECK(!(EditorAssetSourceContext == EditorAssetSourceProjectContext));
    CHECK(!(EditorAssetSourceContext == commandlet_host::CommandletAssetContext));
    CHECK(!(EditorAssetSourceProjectContext == commandlet_host::CommandletAssetContext));
}

} // namespace rocks::test::editor_asset_source_project_tests_file
