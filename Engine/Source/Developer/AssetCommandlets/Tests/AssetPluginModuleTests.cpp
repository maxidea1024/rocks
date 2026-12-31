#include "AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/AssetCookCommandlet.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/Test.h>

// 에셋 명령의 프로젝트 플러그인 모듈 시작 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 b — UH3e2): 이 실행 파일이 링크한 플러그인
// (UiInventorySample)은 모듈이 시작돼 그 타입이 세션 타입 표에 있음, 켠 플러그인의 모듈이 실행
// 파일에 없으면 경고 줄(Developer 모듈이면 안내 줄)을 쓰고 계속, 끈 플러그인(기본 꺼짐·기술자에서
// 끔)·Editor 모듈·loadingPhase None·엔진 전용 세션은 모으지 않음, 호스트가 출시 플랫폼이 아닌
// 프로젝트와 조건 있는 참조, 기술자·플러그인 해석이 실패하면 그 경로나 이름이 든 줄과 1,
// asset-load-cooked <대상>도 같은 규칙.
using namespace rocks;
namespace asset_plugin_module_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

// 이 실행 파일에 없는 Runtime 모듈 이름과 그 경고 줄이다.
constexpr StringView GhostModule = "GhostInventoryModule";
constexpr StringView GhostWarning =
    "plugin-test: warning: GhostInventoryModule: plugin module is not linked into this host; its "
    "asset types are not available\n";
// 없는 Developer 모듈의 안내 줄이다.
constexpr StringView GhostNote =
    "plugin-test: note: GhostInventoryModule: plugin tool module is not linked into this host; its "
    "cook processors and asset hooks are not available\n";
// 호스트와 다른 플랫폼 이름이다(호스트 도구 규칙 시험).
constexpr StringView ForeignPlatform = "Android";

struct PluginRun {
    explicit PluginRun(Allocator& allocator) noexcept : allocator(allocator), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "AssetTestFixtures";
    }

    // project를 열고 실패 코드(성공이면 0)를 돌려준다. session은 모은 모듈 확인용이다.
    int32 Open(StringView project, EditSession& session,
               AssetSessionScope scope = AssetSessionScope::Project) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        Result<int32> failure = Result<int32>::Success(1);
        if (OpenSession(output, allocator, "plugin-test", project, StringView(), StringView(),
                        false, session, failure, scope)) {
            return 0;
        }

        return failure ? failure.Value() : -1;
    }

    StringView Error() const noexcept {
        return StringView(captured.error.View());
    }

    Allocator& allocator;
    AssetCommandContext context;
    Captured captured;
};

// names에 name이 있는지다.
bool HasName(Span<const StringView> names, StringView name) noexcept {
    for (const StringView entry : names) {
        if (entry == name) {
            return true;
        }
    }

    return false;
}

// 이 시험의 플러그인(Ghost)이 어느 목록에도 없는지다. 기본으로 켜진 엔진 플러그인(임포터)의
// Developer 모듈은 이 실행 파일이 링크하므로 Linked에 늘 있다.
bool HasNoGhost(const ProjectPluginModules& plugins) noexcept {
    return !HasName(plugins.Linked(), GhostModule) && plugins.NotLinked().IsEmpty() &&
           plugins.NotLinkedTools().IsEmpty();
}

// scene/Plugins/Ghost에 Ghost 플러그인(모듈 GhostInventoryModule — 형식 moduleType, 모듈 항목에
// 더할 칸 moduleExtra, 기술자에 더할 칸 pluginExtra — 둘 다 ", "로 시작)을 쓴다.
bool WriteGhostPlugin(CommandScene& scene, bool enabledByDefault, StringView moduleType,
                      StringView moduleExtra = {}, StringView pluginExtra = {}) noexcept {
    char text[512] = {};
    FixedStringBuilder descriptor{Span<char>(text)};
    return (scene.DirectoryExists("Plugins") || scene.MakeDirectory("Plugins")) &&
           (scene.DirectoryExists("Plugins/Ghost") || scene.MakeDirectory("Plugins/Ghost")) &&
           descriptor.TryAppendFormat(
               "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
               "\"friendlyName\": \"Ghost\", \"enabledByDefault\": {}, \"modules\": [ {{ "
               "\"name\": \"{}\", \"type\": \"{}\"{} }} ]{} }}\n",
               enabledByDefault ? "true" : "false", GhostModule, moduleType, moduleExtra,
               pluginExtra) &&
           scene.WriteFile("Plugins/Ghost/Ghost.rocksplugin", descriptor.View());
}

} // namespace

// 엔진 플러그인 폴더의 견본 플러그인을 켜면 제품 명령처럼 에셋 타입 모듈 전부 다음에 그 Runtime
// 모듈이 시작된다. 이 시험 모듈은 플러그인 헤더를 볼 수 없어 타입은 도구 이름으로 찾는다.
TEST(AssetPluginModules_StartsEnabledPlugin) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-start");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile(
        "Scene.rocksproject",
        "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { \"name\": "
        "\"UiInventorySample\", \"enabled\": true } ] }\n"));

    PluginRun run(allocator);
    run.context.typeModule = StringView();
    EditSession session(run.context);
    const int32 opened = run.Open(scene.root.Root(), session);
    CHECK(run.Error().IsEmpty());
    REQUIRE(opened == 0);
    // 도구 모듈과 기본으로 켜진 임포터 플러그인의 Developer 모듈도
    // 시작한다(Docs/Design/BuildTargets 3.13절 BD53).
    const StringView started[] = {"UiInventorySample", "UiInventorySampleTools", "GltfImporter",
                                  "UsdImporter"};
    for (const StringView name : started) {
        CHECK(HasName(session.plugins.Linked(), name));
        CHECK(run.context.modules->IsStarted(name));
    }

    CHECK(session.plugins.NotLinked().IsEmpty() && session.plugins.NotLinkedTools().IsEmpty());

    const StringView names[] = {"InventoryItemViewModel", "InventoryViewModel", "InventoryScreen",
                                "InventoryEntryWidget"};
    for (const StringView name : names) {
        CHECK(static_cast<bool>(session.types.Types().AcquireByToolName(
            Span<const char>(name.Data(), name.ByteCount()))));
    }
}

// UncookedOnly 모듈(머티리얼 노드)도 프로젝트를 여는 명령이 시작한다. 빠지면 그 노드를 쓰는
// 머티리얼이 출력 없이 쿠킹된다(Docs/Design/MaterialSystem 21.4절).
TEST(AssetPluginModules_StartsUncookedOnlyModule) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-uncooked");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Scene.rocksproject",
                            "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { "
                            "\"name\": \"RenderTrace\", \"enabled\": true } ] }\n"));
    PluginRun run(allocator);
    run.context.typeModule = StringView();
    EditSession session(run.context);
    const int32 opened = run.Open(scene.root.Root(), session);
    CHECK(run.Error().IsEmpty());
    REQUIRE(opened == 0);
    // 기본으로 켜진 임포터 플러그인의 모듈도 함께 시작한다.
    constexpr StringView Module = "RenderTraceMaterial";
    CHECK(HasName(session.plugins.Linked(), Module));
    CHECK(run.context.modules->IsStarted(Module));
    CHECK(session.plugins.NotLinked().IsEmpty() && session.plugins.NotLinkedTools().IsEmpty());
    constexpr StringView Properties = "RenderTracePhysicalMaterialOutputProperties";
    CHECK(static_cast<bool>(session.types.Types().AcquireByToolName(
        Span<const char>(Properties.Data(), Properties.ByteCount()))));
}

// 켠 플러그인의 모듈이 실행 파일에 없으면 경고 줄을 쓰고 세션은 열린다(에셋 타입이 없는 플러그인을
// 켠 프로젝트가 모든 명령에서 막히지 않게).
TEST(AssetPluginModules_NotLinkedModuleWarns) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-not-linked");
    REQUIRE(scene.ready);
    PluginRun run(allocator);
    // Runtime뿐 아니라 ClientOnly·ServerOnly·UncookedOnly 모듈도 모은다(UE 에디터 쿠커와 같다).
    const StringView kinds[] = {"Runtime", "ClientOnly", "ServerOnly", "UncookedOnly"};
    for (const StringView kind : kinds) {
        REQUIRE(WriteGhostPlugin(scene, false, kind));
        REQUIRE(scene.WriteFile("Scene.rocksproject",
                                "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
                                "{ \"name\": \"Ghost\", "
                                "\"enabled\": true } ] }\n"));
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(run.Error() == GhostWarning);
        CHECK(!HasName(session.plugins.Linked(), GhostModule));
        REQUIRE(session.plugins.NotLinked().Size() == 1);
        CHECK(session.plugins.NotLinked()[0] == GhostModule);
    }

    // 기본 켬 플러그인도 같다(기술자에 없어도 enabledByDefault).
    REQUIRE(WriteGhostPlugin(scene, true, "Runtime"));
    REQUIRE(scene.WriteFile("Scene.rocksproject", MinimalProjectDescriptor));
    EditSession byDefault(run.context);
    CHECK(run.Open(scene.root.Root(), byDefault) == 0);
    CHECK(run.Error() == GhostWarning);

    // 경고 줄을 쓰지 못하면 명령 오류다.
    EditSession unwritable(run.context);
    run.captured.error.Clear();
    run.captured.failWrites = true;
    run.captured.failStream = CommandletStream::Error;
    CommandletOutput output = run.captured.Output();
    Result<int32> failure = Result<int32>::Success(1);
    CHECK(!OpenSession(output, allocator, "plugin-test", scene.root.Root(), StringView(),
                       StringView(), false, unwritable, failure));
    CHECK(!failure && failure.Error() == ErrorCode::Busy);
}

// 엔진 전용 세션은 프로젝트 기술자를 읽지 않는다(플러그인도 모으지 않는다).
TEST(AssetPluginModules_EngineOnlySessionSkipsPlugins) {
    SystemAllocator allocator;
    CommandScene engine("asset-plugin-engine-only");
    REQUIRE(engine.ready);
    REQUIRE(WriteGhostPlugin(engine, true, "Runtime"));
    PluginRun run(allocator);
    CommandletOutput output = run.captured.Output();
    Result<int32> failure = Result<int32>::Success(1);
    EditSession session(run.context);
    CHECK(OpenSession(output, allocator, "plugin-test", StringView(), engine.root.Root(),
                      StringView(), false, session, failure, AssetSessionScope::EngineOnly));
    CHECK(run.Error().IsEmpty());
    CHECK(session.plugins.Linked().IsEmpty());
    CHECK(session.plugins.NotLinked().IsEmpty());
}

// 도구는 호스트에서 돈다: 출시 플랫폼에 호스트가 없는 프로젝트도 열고, 호스트를 지원하지 않는
// 플러그인과 다른 플랫폼 조건의 참조는 오류 없이 뺀다.
TEST(AssetPluginModules_ProjectForAnotherPlatformOpens) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-foreign");
    REQUIRE(scene.ready);
    PluginRun run(allocator);
    char text[512] = {};
    char platforms[128] = {};
    FixedStringBuilder platformsText{Span<char>(platforms)};
    REQUIRE(platformsText.TryAppendFormat(", \"platforms\": [ \"{}\" ]", ForeignPlatform));

    // 호스트가 targetPlatforms에 없어도 켠 플러그인을 모은다.
    REQUIRE(WriteGhostPlugin(scene, false, "Runtime"));
    FixedStringBuilder foreign{Span<char>(text)};
    REQUIRE(foreign.TryAppendFormat(
        "{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"targetPlatforms\": [ \"{}\" ], "
        "\"plugins\": [ {{ \"name\": \"Ghost\", \"enabled\": true "
        "}} ] }}\n",
        ForeignPlatform));
    REQUIRE(scene.WriteFile("Scene.rocksproject", foreign.View()));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(run.Error() == GhostWarning);
    }

    // 플러그인이 호스트를 지원하지 않으면(명시해 켰어도) 뺀다.
    REQUIRE(WriteGhostPlugin(scene, false, "Runtime", StringView(), platformsText.View()));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(run.Error().IsEmpty());
        CHECK(session.plugins.NotLinked().IsEmpty());
    }

    // 참조의 플랫폼 조건이 호스트와 다르면 뺀다.
    REQUIRE(WriteGhostPlugin(scene, false, "Runtime"));
    FixedStringBuilder conditioned{Span<char>(text)};
    REQUIRE(conditioned.TryAppendFormat(
        "{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ {{ \"name\": "
        "\"Ghost\", \"enabled\": true{} }} ] }}\n",
        platformsText.View()));
    REQUIRE(scene.WriteFile("Scene.rocksproject", conditioned.View()));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(run.Error().IsEmpty());
        CHECK(session.plugins.NotLinked().IsEmpty());
    }
}

TEST(AssetPluginModules_DisabledAndNonRuntimeNotStarted) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-disabled");
    REQUIRE(scene.ready);
    PluginRun run(allocator);

    // 기본 꺼짐이고 기술자가 켜지 않았다.
    REQUIRE(WriteGhostPlugin(scene, false, "Runtime"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(HasNoGhost(session.plugins));
        CHECK(run.Error().IsEmpty());
    }

    // 기본 켬이어도 기술자가 끄면 시작하지 않는다.
    REQUIRE(WriteGhostPlugin(scene, true, "Runtime"));
    REQUIRE(scene.WriteFile(
        "Scene.rocksproject",
        "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { \"name\": \"Ghost\", "
        "\"enabled\": false } ] }\n"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(HasNoGhost(session.plugins));
    }

    // 켠 플러그인이라도 Editor 모듈은 시작하지 않는다.
    REQUIRE(scene.WriteFile("Scene.rocksproject", MinimalProjectDescriptor));
    REQUIRE(WriteGhostPlugin(scene, true, "Editor"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(HasNoGhost(session.plugins));
        CHECK(run.Error().IsEmpty());
    }

    // Developer 모듈은 모은다. 이 실행 파일에 없으면 경고가 아니라 안내다.
    REQUIRE(WriteGhostPlugin(scene, true, "Developer"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(session.plugins.NotLinked().IsEmpty());
        CHECK(HasName(session.plugins.NotLinkedTools(), GhostModule));
        CHECK(run.Error() == GhostNote);
    }

    // loadingPhase None은 스스로 올릴 때만 뜨는 모듈이다(엔진 단계가 시작하지 않는다).
    REQUIRE(WriteGhostPlugin(scene, true, "Runtime", ", \"loadingPhase\": \"None\""));
    EditSession manual(run.context);
    CHECK(run.Open(scene.root.Root(), manual) == 0);
    CHECK(run.Error().IsEmpty());
    CHECK(manual.plugins.NotLinked().IsEmpty());
}

// asset-load-cooked <대상>은 세션 없이 타입만 연다. 플러그인 규칙은 같다(쿠킹이 없어 그다음
// 매니페스트에서 실패한다).
TEST(AssetPluginModules_LoadCookedTargetCollectsPlugins) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-load-cooked");
    REQUIRE(scene.ready);
    REQUIRE(WriteGhostPlugin(scene, true, "Runtime"));
    PluginRun run(allocator);
    char option[512] = {};
    FixedStringBuilder project{Span<char>(option)};
    REQUIRE(project.TryAppendFormat("--project={}", scene.root.Root()));
    CommandletOutput output = run.captured.Output();
    const StringView whole[] = {project.View(), "--profile=Windows", "--verify-sidecars"};
    auto ran = RunAssetLoadCookedCommand(&run.context, whole, output);
    REQUIRE(ran);
    CHECK(ran.Value() == 1);
    CHECK(!run.Error().Contains(GhostModule));

    run.captured.error.Clear();
    const StringView targeted[] = {project.View(), "--profile=Windows", "/Game/Items/Base"};
    ran = RunAssetLoadCookedCommand(&run.context, targeted, output);
    REQUIRE(ran);
    CHECK(ran.Value() == 1);
    CHECK(run.Error().Contains(
        "asset-load-cooked: warning: GhostInventoryModule: plugin module is not linked"));
}

TEST(AssetPluginModules_DescriptorErrors) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-descriptor");
    REQUIRE(scene.ready);
    PluginRun run(allocator);

    // 필수 fileVersion이 없는 기술자는 그 경로와 이유의 줄이다.
    REQUIRE(scene.WriteFile("Scene.rocksproject", "{}\n"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 1);
        CHECK(run.Error().Contains("plugin-test: "));
        CHECK(run.Error().Contains("Scene.rocksproject"));
    }

    // 기술자가 모르는 플러그인을 켜면 해석 실패 줄이다.
    REQUIRE(scene.WriteFile("Scene.rocksproject",
                            "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ { "
                            "\"name\": \"NoSuchPlugin\", "
                            "\"enabled\": true } ] }\n"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 1);
        CHECK(run.Error().Contains("NoSuchPlugin"));
    }

    // 플러그인 기술자가 깨졌으면 카탈로그 실패 줄이다.
    REQUIRE(scene.WriteFile("Scene.rocksproject", MinimalProjectDescriptor));
    REQUIRE(scene.DirectoryExists("Plugins") || scene.MakeDirectory("Plugins"));
    REQUIRE(scene.MakeDirectory("Plugins/Broken"));
    REQUIRE(scene.WriteFile("Plugins/Broken/Broken.rocksplugin", "{ \"fileVersion\": 1 }\n"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 1);
        CHECK(run.Error().Contains("Broken.rocksplugin"));
    }
}

} // namespace asset_plugin_module_tests_file
