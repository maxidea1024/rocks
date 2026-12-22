#include "AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 에셋 명령의 프로젝트 플러그인 모듈 시작 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 b — UH3e2): 프로젝트가 켠 플러그인의 Runtime 모듈이 실행
// 파일에 없으면 NotFound 줄과 1, 끈 플러그인(기본 꺼짐·기술자에서 끔)과 Runtime이 아닌 모듈은
// 시작하지 않음, 기술자·플러그인 해석이 실패하면 그 경로나 이름이 든 줄과 1, 이 실행 파일이 링크한
// 플러그인(UiInventorySample)은 모듈이 시작돼 그 타입이 세션 타입 표에 있음.
using namespace rocks;
namespace asset_plugin_module_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

// 이 실행 파일에 없는 Runtime 모듈 이름이다.
constexpr StringView GhostModule = "GhostInventoryModule";

struct PluginRun {
    explicit PluginRun(Allocator& allocator) noexcept : allocator(allocator), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "AssetTestFixtures";
    }

    // project를 열고 실패 코드(성공이면 0)를 돌려준다. session은 pluginModules 확인용이다.
    int32 Open(StringView project, EditSession& session) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        Result<int32> failure = Result<int32>::Success(1);
        if (OpenSession(output, allocator, "plugin-test", project, StringView(), StringView(),
                        false, session, failure)) {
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

// scene/Plugins/Ghost에 Ghost 플러그인(모듈 GhostInventoryModule — 형식 moduleType)을 쓴다.
bool WriteGhostPlugin(CommandScene& scene, bool enabledByDefault, StringView moduleType) noexcept {
    char text[512] = {};
    FixedStringBuilder descriptor{Span<char>(text)};
    return (scene.Exists("Plugins") || scene.MakeDirectory("Plugins")) &&
           (scene.Exists("Plugins/Ghost") || scene.MakeDirectory("Plugins/Ghost")) &&
           descriptor.TryAppendFormat(
               "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
               "\"friendlyName\": \"Ghost\", \"enabledByDefault\": {}, \"modules\": [ {{ "
               "\"name\": \"{}\", \"type\": \"{}\" }} ] }}\n",
               enabledByDefault ? "true" : "false", GhostModule, moduleType) &&
           scene.WriteFile("Plugins/Ghost/Ghost.rocksplugin", descriptor.View());
}

} // namespace

// 엔진 플러그인 폴더의 견본 플러그인을 켜면 제품 명령처럼 에셋 타입 모듈 전부 다음에 그 Runtime
// 모듈이 시작된다. 이 시험 모듈은 플러그인 헤더를 볼 수 없어 타입은 도구 이름으로 찾는다.
TEST(AssetPluginModules_StartsEnabledPlugin) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-start");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Scene.rocksproject",
                            "{ \"fileVersion\": 1, \"plugins\": [ { \"name\": "
                            "\"UiInventorySample\", \"enabled\": true } ] }\n"));

    PluginRun run(allocator);
    run.context.typeModule = StringView();
    EditSession session(run.context);
    const int32 opened = run.Open(scene.root.Root(), session);
    INFO(run.Error());
    REQUIRE(opened == 0);
    REQUIRE(session.pluginModules.Size() == 1);
    CHECK(session.pluginModules[0] == "UiInventorySample");

    const StringView names[] = {"InventoryItemViewModel", "InventoryViewModel", "InventoryScreen",
                                "InventoryEntryWidget"};
    for (const StringView name : names) {
        INFO(name);
        CHECK(static_cast<bool>(session.types.Types().AcquireByToolName(
            Span<const char>(name.Data(), name.ByteCount()))));
    }
}

TEST(AssetPluginModules_NotLinkedModuleFails) {
    SystemAllocator allocator;
    CommandScene scene("asset-plugin-not-linked");
    REQUIRE(scene.ready);
    REQUIRE(WriteGhostPlugin(scene, false, "Runtime"));
    REQUIRE(scene.WriteFile("Scene.rocksproject",
                            "{ \"fileVersion\": 1, \"plugins\": [ { \"name\": \"Ghost\", "
                            "\"enabled\": true } ] }\n"));

    // 기술자에서 켠 플러그인의 Runtime 모듈이 실행 파일에 없다.
    PluginRun run(allocator);
    EditSession session(run.context);
    CHECK(run.Open(scene.root.Root(), session) == 1);
    CHECK(run.Error().Contains(
        "plugin-test: NotFound: GhostInventoryModule: plugin module is not linked into this host"));
    REQUIRE(session.pluginModules.Size() == 1);
    CHECK(session.pluginModules[0] == GhostModule);

    // 기본 켬 플러그인도 같다(기술자에 없어도 enabledByDefault).
    REQUIRE(WriteGhostPlugin(scene, true, "Runtime"));
    REQUIRE(scene.WriteFile("Scene.rocksproject", MinimalProjectDescriptor));
    EditSession byDefault(run.context);
    CHECK(run.Open(scene.root.Root(), byDefault) == 1);
    CHECK(run.Error().Contains("NotFound: GhostInventoryModule: plugin module is not linked"));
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
        CHECK(session.pluginModules.IsEmpty());
        CHECK(run.Error().IsEmpty());
    }

    // 기본 켬이어도 기술자가 끄면 시작하지 않는다.
    REQUIRE(WriteGhostPlugin(scene, true, "Runtime"));
    REQUIRE(scene.WriteFile("Scene.rocksproject",
                            "{ \"fileVersion\": 1, \"plugins\": [ { \"name\": \"Ghost\", "
                            "\"enabled\": false } ] }\n"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(session.pluginModules.IsEmpty());
    }

    // 켠 플러그인이라도 Developer·Editor 모듈은 시작하지 않는다(호스트가 등록한다).
    const StringView kinds[] = {"Developer", "Editor"};
    for (const StringView kind : kinds) {
        REQUIRE(WriteGhostPlugin(scene, true, kind));
        REQUIRE(scene.WriteFile("Scene.rocksproject", MinimalProjectDescriptor));
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 0);
        CHECK(session.pluginModules.IsEmpty());
    }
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
                            "{ \"fileVersion\": 1, \"plugins\": [ { \"name\": \"NoSuchPlugin\", "
                            "\"enabled\": true } ] }\n"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 1);
        CHECK(run.Error().Contains("NoSuchPlugin"));
    }

    // 플러그인 기술자가 깨졌으면 카탈로그 실패 줄이다.
    REQUIRE(scene.WriteFile("Scene.rocksproject", MinimalProjectDescriptor));
    REQUIRE(scene.Exists("Plugins") || scene.MakeDirectory("Plugins"));
    REQUIRE(scene.MakeDirectory("Plugins/Broken"));
    REQUIRE(scene.WriteFile("Plugins/Broken/Broken.rocksplugin", "{ \"fileVersion\": 1 }\n"));
    {
        EditSession session(run.context);
        CHECK(run.Open(scene.root.Root(), session) == 1);
        CHECK(run.Error().Contains("Broken.rocksplugin"));
    }
}

} // namespace asset_plugin_module_tests_file
