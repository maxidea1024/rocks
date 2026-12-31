#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/AssetImportTestSupport.h"
#include "AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <Core/Commandlet/Commandlet.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/Test.h>

// 끈 플러그인의 임포터 시험이다(Docs/Design/BuildTargets 3.15절 BD68·BD69): 명령은 프로젝트가 켠
// 플러그인의 임포터만 쓰고, 끈 플러그인의 것이면 asset-import·asset-reimport·asset-info --import가
// 그 플러그인과 프로젝트 파일을 표준 오류에 알린다. 엔진 전용 세션은 모두 쓴다.
using namespace rocks;
namespace disabled_importer_commandlet_tests_file {

using namespace rocks::asset_test;
using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

// 시험 플러그인 Stones의 모듈이다. 이 실행 파일에는 없고 임포터 묶음만 이 이름으로 올린다.
constexpr StringView StonesModule = "StonesImporter";
constexpr StringView StonesOn = "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
                                "{ \"name\": \"Stones\", \"enabled\": true } ] }\n";
constexpr StringView NoteTail = " by TestImporter of the Stone Files plugin, which ";

// 프로세스의 등록부에 시험 임포터 묶음을 올렸다가 뺀다.
struct StonesSet {
    StonesSet() noexcept {
        ModuleLoader& modules = test::ProcessModules();
        if (modules.Load("AssetDatabase").IsOk()) {
            registry = modules.Services().Find<AssetImporterSetRegistry>();
        }

        added = registry != nullptr &&
                static_cast<bool>(registry->Add(StonesModule, &RegisterTestImporters, &importers));
    }

    ~StonesSet() {
        if (added) {
            (void)registry->Remove(StonesModule);
        }
    }

    ImporterState importers;
    AssetImporterSetRegistry* registry = nullptr;
    bool added = false;
};

struct Run {
    explicit Run(Allocator& allocator) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "AssetTestFixtures";
    }

    int32 Call(Result<int32> (*command)(void*, Span<const StringView>, CommandletOutput&),
               Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        auto ran = command(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    // 표준 오류가 target에서 시작해 플러그인과 프로젝트 파일을 알리는 줄을 담는지다.
    bool Notes(StringView target) const noexcept {
        const StringView error = captured.error.View();
        return error.Contains(target) && error.Contains(NoteTail) &&
               error.Contains("Scene.rocksproject turns off\n");
    }

    bool HasNote() const noexcept {
        return StringView(captured.error.View()).Contains(": note: /Game") ||
               StringView(captured.error.View()).Contains(NoteTail);
    }

    AssetCommandContext context;
    Captured captured;
};

bool WriteStonesPlugin(CommandScene& scene) noexcept {
    return scene.MakeDirectory("Plugins") && scene.MakeDirectory("Plugins/Stones") &&
           scene.WriteFile("Plugins/Stones/Stones.rocksplugin",
                           "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                           "\"friendlyName\": \"Stone Files\", \"modules\": [ { \"name\": "
                           "\"StonesImporter\", \"type\": \"Developer\" } ] }\n");
}

} // namespace

TEST(DisabledImporterCommand_NamesThePlugin) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StonesSet stones;
    REQUIRE(stones.added);
    CommandScene scene("disabled-importer");
    REQUIRE(scene.ready && WriteStonesPlugin(scene));
    REQUIRE(scene.WriteFile("Scene.rocksproject", StonesOn));
    REQUIRE(scene.WriteFile("Rock.trock", "value=2"));
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char source[512] = {};
    FixedStringBuilder sourcePath{Span<char>(source)};
    REQUIRE(sourcePath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    const StringView import[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
    const StringView importNew[] = {"/Game/New", sourcePath.View(), projectOption.View()};
    const StringView importNamed[] = {"/Game/New", sourcePath.View(), "--importer=testimporter",
                                      projectOption.View()};
    const StringView importUnknown[] = {"/Game/New", sourcePath.View(), "--importer=Nobody",
                                        projectOption.View()};
    const StringView reimport[] = {"/Game/Rock", projectOption.View()};
    const StringView info[] = {"/Game/Rock", "--import", projectOption.View()};
    const StringView infoJson[] = {"/Game/Rock", "--import", "--json", projectOption.View()};

    // 켠 프로젝트에서는 플러그인의 임포터를 쓴다.
    {
        Run run(env.allocator);
        REQUIRE(run.Call(&RunAssetImportCommand, import) == 0);
        CHECK(!run.HasNote() && stones.importers.test.calls == 1);
        Run again(env.allocator);
        CHECK(again.Call(&RunAssetReimportCommand, reimport) == 0);
        CHECK(!again.HasNote() && stones.importers.test.calls == 2);
        Run shown(env.allocator);
        CHECK(shown.Call(&RunAssetInfoCommand, info) == 0 && !shown.HasNote());
    }

    // 끄면 쓰지 않고 이름을 알린다. 오류 코드와 종료 코드는 임포터가 없을 때와 같다.
    REQUIRE(scene.WriteFile("Scene.rocksproject", MinimalProjectDescriptor));
    {
        Run run(env.allocator);
        CHECK(run.Call(&RunAssetReimportCommand, reimport) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-reimport: UnsupportedSourceFormat: /Game/Rock"));
        CHECK(run.Notes("asset-reimport: note: /Game/Rock was imported"));
    }

    const Span<const StringView> imports[] = {importNew, importNamed};
    for (const Span<const StringView> args : imports) {
        Run run(env.allocator);
        CHECK(run.Call(&RunAssetImportCommand, args) == 1);
        CHECK(run.Notes("Rock.trock can be imported"));
    }

    {
        Run run(env.allocator);
        CHECK(run.Call(&RunAssetImportCommand, importUnknown) == 1 && !run.HasNote());
        Run shown(env.allocator);
        CHECK(shown.Call(&RunAssetInfoCommand, info) == 0);
        CHECK(shown.Notes("asset-info: note: /Game/Rock was imported") &&
              StringView(shown.captured.out.View())
                  .Contains("import.importer=TestImporter 4 UnsupportedSourceFormat\n"));
        Run json(env.allocator);
        CHECK(json.Call(&RunAssetInfoCommand, infoJson) == 0);
        CHECK(json.Notes("/Game/Rock was imported") && json.captured.out.View().StartsWith("{") &&
              json.captured.out.View().EndsWith("}\n"));
    }

    // 알림을 쓰지 못하면 명령 오류다.
    {
        Run run(env.allocator);
        run.captured.failWrites = true;
        run.captured.failStream = CommandletStream::Error;
        CHECK(run.Call(&RunAssetInfoCommand, info) == -1);
    }

    CHECK(stones.importers.test.calls == 2 && !scene.Exists("Content/New.rasset"));
}

// 엔진만 여는 세션은 프로젝트가 없으므로 올라온 묶음을 모두 쓴다.
TEST(DisabledImporterCommand_EngineOnlySessionUsesEverySet) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StonesSet stones;
    REQUIRE(stones.added);
    CommandScene engine("disabled-importer-engine");
    REQUIRE(engine.ready && WriteStonesPlugin(engine));
    Run run(env.allocator);
    CommandletOutput output = run.captured.Output();
    Result<int32> failure = Result<int32>::Success(1);
    EditSession session(run.context);
    REQUIRE(OpenSession(output, env.allocator, "importer-test", StringView(), engine.root.Root(),
                        StringView(), false, session, failure, AssetSessionScope::EngineOnly));
    CHECK(session.importers.FindByName("TestImporter") != nullptr &&
          session.disabledImporters.Count() == 0);
}

} // namespace disabled_importer_commandlet_tests_file
