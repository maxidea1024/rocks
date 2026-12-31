#include "../../../Developer/AssetDatabase/Tests/AssetImportTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/PluginTypeTestSupport.h"
#include "EditorAssetImportTestSupport.h"
#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/PluginTypeOwners.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <TestSupport/Test.h>

// 기록된 임포터가 없을 때 세션이 그 플러그인을 찾는 시험이다(Docs/Design/BuildTargets 3.15절 BD69):
// 플러그인의 상태 넷, 플러그인을 모르는 세션, 옵션이 없는 기록, 닫힌 에셋과 열린 에셋, 다른 조작
// 뒤에 비는 것, 임포터가 다시 생긴 것.
#if ROCKS_WITH_EDITOR_DATA

namespace editor_asset_missing_importer_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using namespace rocks::editor_import_test;
using namespace rocks::import_test;
using editor::AssetOperationReport;
using editor::EditorAssetSession;
using editor::MissingImporter;
using plugin_type_test::PluginTypeScene;

namespace {

bool IsMissing(const MissingImporter& missing, StringView importer, StringView plugin) noexcept {
    return missing.isMissing && missing.importer.View() == importer &&
           missing.plugin.View() == plugin;
}

} // namespace

TEST(EditorAssetMissingImporter_NamesPluginAndState) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "missing-importer", "missing-importer-engine");
    REQUIRE(fixture.ready);
    EditorAssetSession& session = fixture.scene.session;
    AssetOperationReport report(env.allocator);
    REQUIRE(fixture.PutSource("Rock.trock", "value=3\n"));
    const String source = fixture.SourcePath("Rock.trock");
    REQUIRE(session.Import(source.View(), "/Game/Rock", report));
    const AssetId rock = report.id;

    // 임포터가 있으면 비어 있다.
    AssetImportStatus status(env.allocator);
    REQUIRE(session.ReimportStatus("/Game/Rock", status, report));
    CHECK(!report.missingImporter.isMissing &&
          status.optionsType == GeneratedType<TestImportOptions>::Id() &&
          session.CanPickSource(status));

    // 플러그인을 모르는 세션은 임포터 이름만 안다.
    fixture.token = AssetImporterRegistration{};
    REQUIRE(session.ReimportStatus("/Game/Rock", status, report));
    CHECK(status.importer == AssetDiagnosticCode::UnsupportedSourceFormat &&
          IsMissing(report.missingImporter, "TestImporter", StringView()) &&
          !session.CanPickSource(status));
    CHECK(!session.FindPluginType(status.optionsType).HasValue() &&
          session.ProjectFile().IsEmpty());

    constexpr PluginTypeState States[] = {PluginTypeState::Disabled, PluginTypeState::NotInBuild,
                                          PluginTypeState::Retired, PluginTypeState::Available};
    for (const PluginTypeState state : States) {
        PluginTypeScene stones(env.allocator, "missing-importer-plugin",
                               GeneratedType<TestImportOptions>::Id(), state);
        REQUIRE(stones.ready);
        session.SetPlugins(stones.plugins, *stones.loader);
        CHECK(session.ProjectFile().EndsWith("Quarry.rocksproject"));
        REQUIRE(session.ReimportStatus("/Game/Rock", status, report));
        CHECK(IsMissing(report.missingImporter, "TestImporter", "Stones and Moss") &&
              report.missingImporter.state == state);

        // 재임포트는 오류 코드와 진단을 바꾸지 않고 까닭만 더한다.
        const uint32 calls = fixture.importer.calls;
        CHECK(ErrorOf(session.Reimport("/Game/Rock", StringView(), false, report)) ==
              ErrorCode::Unsupported);
        CHECK(report.diagnostic.code == AssetDiagnosticCode::UnsupportedSourceFormat &&
              IsMissing(report.missingImporter, "TestImporter", "Stones and Moss") &&
              report.missingImporter.state == state && fixture.importer.calls == calls);

        // 열린 에셋은 메모리의 기록으로 찾는다.
        REQUIRE(session.Packages().Open(rock));
        REQUIRE(session.ReimportStatus("/Game/Rock", status, report));
        CHECK(IsMissing(report.missingImporter, "TestImporter", "Stones and Moss") &&
              report.missingImporter.state == state);
        REQUIRE(session.Packages().Close(rock));
    }
}

// 옵션이 없는 기록은 플러그인을 알 수 없다. 까닭은 다음 조작에 남지 않는다.
TEST(EditorAssetMissingImporter_WithoutOptions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "missing-importer-plain", "missing-importer-plain-engine");
    REQUIRE(fixture.ready);
    EditorAssetSession& session = fixture.scene.session;
    constexpr StringView PlainExtensions[] = {"tplain"};
    AssetImporterInfo info = TestImporterInfo();
    info.id = PlainImporterId;
    info.name = "PlainImporter";
    info.extensions = PlainExtensions;
    info.optionsType = {};
    TestImporter plain(info);
    auto token = fixture.importers.Register(plain);
    REQUIRE(token);
    PluginTypeScene stones(env.allocator, "missing-importer-plain-plugin",
                           GeneratedType<TestImportOptions>::Id(), PluginTypeState::Disabled);
    REQUIRE(stones.ready);
    session.SetPlugins(stones.plugins, *stones.loader);

    AssetOperationReport report(env.allocator);
    REQUIRE(fixture.PutSource("Slab.tplain", "value=4\n") &&
            fixture.PutSource("Rock.trock", "value=3\n"));
    const String slab = fixture.SourcePath("Slab.tplain");
    const String rock = fixture.SourcePath("Rock.trock");
    REQUIRE(session.Import(slab.View(), "/Game/Slab", report));
    REQUIRE(session.Import(rock.View(), "/Game/Rock", report));

    token.Value() = AssetImporterRegistration{};
    AssetImportStatus status(env.allocator);
    REQUIRE(session.ReimportStatus("/Game/Slab", status, report));
    CHECK(status.optionsType == TypeId{} &&
          IsMissing(report.missingImporter, "PlainImporter", StringView()));

    // 임포터가 있는 다른 에셋을 재임포트하면 앞의 까닭이 남지 않는다.
    REQUIRE(session.Reimport("/Game/Rock", StringView(), false, report));
    CHECK(!report.missingImporter.isMissing && report.missingImporter.importer.IsEmpty());

    // 임포터가 다시 생기면 없는 것이 아니다.
    auto again = fixture.importers.Register(plain);
    REQUIRE(again);
    REQUIRE(session.ReimportStatus("/Game/Slab", status, report));
    CHECK(!report.missingImporter.isMissing);
}

} // namespace editor_asset_missing_importer_tests_file

#endif
