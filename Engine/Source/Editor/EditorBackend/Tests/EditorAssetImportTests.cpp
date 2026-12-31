#include "../../../Developer/AssetDatabase/Tests/AssetImportInspectTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/AssetImportTestSupport.h"
#include "EditorAssetImportTestSupport.h"
#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetImportArguments.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <EditorBackend/AssetEditing/AssetOperationHistory.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 에디터 에셋 세션 임포트·재임포트 시험이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장
// STD51·23.3절 4 ST8c1): 디스크 임시 프로젝트의 SourceArt 원본을 시험 임포터(TestImporter —
// 확장자 trock)로 /Game에 임포트하면 출력마다 Import 단계 하나인 기록이 남고, undo가 만든
// 패키지를 모두 휴지통으로 보내며(출력끼리의 참조는 peers, 열린 출력은 먼저 닫고 dirty면 Busy),
// redo가 같은 id로 되살리고, 새 기록이 redo 휴지통 파일을 지운다. 임포터
// 표 없는 세션·/Engine 대상·잘못된 경로·고를 임포터 없음은 거부, 번역기가 확장자보다 먼저
// 임포터를 고른다. 재임포트는 기록 원본·새 원본으로 되고(기록하지 않음), 주 출력·추가 출력
// 중 하나라도 dirty면 아무것도 닫지 않고 Busy, 버리기면 닫고 되며, 임포트 기록 없는 에셋은
// 실패한다. ImportStatus는 원본 변경을 보인다. 거부될 재임포트·undo(원본 없음·참조 기록·peers 밖
// 디스크·열린 참조자)는 버리기여도 아무것도 닫지 않고(개정 5), 묶음 안 삭제 + 임포트(Replace)는
// 기록 하나로 되돌리고 다시 한다. FindFreePath는 복제 규칙 후보 중 빈 경로(예약 키 제외),
// IsPathAvailable은 경로 자체의 점유,
// RevertGroupStep은 묶음 대기 기록의 마지막 단계를 되돌리고 뺀다(23장 23.4절 세부 3·4).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_asset_import_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using namespace rocks::import_test;
using namespace rocks::editor_import_test;
using editor::AssetOperationHistory;
using editor::AssetOperationKind;
using editor::AssetOperationRecord;
using editor::AssetOperationReport;
using editor::EditorAssetSession;
using editor::EditorAssetSessionConfig;

namespace {

constexpr uint64 PlainId = 3330;

} // namespace

TEST(EditorAssetImport_ImportUndoRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-undo", "import-undo-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    CHECK(session.CanImport() && session.Importers() == &fixture.importers);

    // 주 출력이 추가 출력을 참조한다(undo가 둘을 peers로 함께 지운다).
    REQUIRE(fixture.PutSource("Rock.trock", "value=3\noutputs=extra\nreference=extra\n"));
    const String source = fixture.SourcePath("Rock.trock");
    CHECK(session.FindImporter(source.View()) == &fixture.importer);
    REQUIRE(session.Import(source.View(), "/Game/Rock", report));
    CHECK(report.recorded && report.path.View() == "/Game/Rock" && report.imported.Size() == 2 &&
          report.imported[0].View() == "/Game/Rock" && fixture.importer.calls == 1);
    const AssetId main = report.id;
    String extraPath(env.allocator);
    REQUIRE(extraPath.TryAssign(report.imported[1].View()));
    const AssetIndexEntry* extraEntry = scene.Entry(extraPath.View());
    REQUIRE(extraEntry != nullptr);
    const AssetId extra = extraEntry->id;
    CHECK(scene.Entry("/Game/Rock") != nullptr && fixture.ValueOf(main) == 3);

    // 출력마다 Import 단계 하나다(before는 원본, after는 만든 패키지 — 주 출력 먼저).
    REQUIRE(history.UndoCount() == 1);
    const AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 2 && top->applied == 2);
    CHECK(top->steps[0].kind == AssetOperationKind::Import && top->steps[0].id == main &&
          top->steps[0].before.View() == source.View() &&
          top->steps[0].after.View() == "/Game/Rock");
    CHECK(top->steps[1].kind == AssetOperationKind::Import && top->steps[1].id == extra &&
          top->steps[1].after.View() == extraPath.View());

    // undo는 만든 패키지를 모두 휴지통으로 보낸다(열린 주 출력이 추가 출력을 참조해도 먼저
    // 닫는다 — ValueOf가 주 출력을 열어 두었다).
    REQUIRE(session.Packages().Find(main) != nullptr);
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Rock") == nullptr && scene.Entry(extraPath.View()) == nullptr);
    CHECK(session.Packages().Find(main) == nullptr && history.RedoCount() == 1);
    const AssetOperationRecord* redo = history.PeekRedo();
    REQUIRE(redo != nullptr && redo->steps.Size() == 2);
    CHECK(!redo->steps[0].trashFile.IsEmpty() && !redo->steps[1].trashFile.IsEmpty());

    // redo는 같은 id로 되살린다(임포터를 다시 부르지 않는다).
    REQUIRE(session.Redo(report));
    const AssetIndexEntry* restored = scene.Entry("/Game/Rock");
    CHECK(restored != nullptr && restored->id == main && scene.Entry(extraPath.View()) != nullptr);
    CHECK(fixture.importer.calls == 1 && fixture.ValueOf(main) == 3);
    CHECK(history.UndoCount() == 1 && history.RedoCount() == 0);

    // 만든 패키지가 열린 채 dirty면 undo는 아무것도 하지 않고 Busy다(버리기 모드로 다시 하면 된다).
    EditorPackageSet& set = session.Packages();
    REQUIRE(set.MarkDirty(main));
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::Busy && report.unsavedEdits &&
          report.id == main && report.path.View() == "/Game/Rock");
    CHECK(set.Find(main) != nullptr && scene.Entry("/Game/Rock") != nullptr &&
          scene.Entry(extraPath.View()) != nullptr && history.UndoCount() == 1);
    REQUIRE(session.Undo(report, editor::AssetDeleteMode::DiscardChanges));
    CHECK(set.Find(main) == nullptr && scene.Entry("/Game/Rock") == nullptr &&
          scene.Entry(extraPath.View()) == nullptr && history.RedoCount() == 1);

    // 새 기록은 redo 목록을 비우며 Import 단계의 휴지통 파일을 지운다.
    String mainTrash(env.allocator);
    String extraTrash(env.allocator);
    REQUIRE(mainTrash.TryAssign(history.PeekRedo()->steps[0].trashFile.View()) &&
            extraTrash.TryAssign(history.PeekRedo()->steps[1].trashFile.View()));
    CHECK(FileExists(mainTrash.View()) && FileExists(extraTrash.View()));
    REQUIRE(fixture.PutSource("Pebble.trock", "value=1\n"));
    const String pebble = fixture.SourcePath("Pebble.trock");
    REQUIRE(session.Import(pebble.View(), "/Game/Pebble", report));
    CHECK(!history.CanRedo() && history.UndoCount() == 1 && !FileExists(mainTrash.View()) &&
          !FileExists(extraTrash.View()));
}

TEST(EditorAssetImport_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    {
        // 임포터 표 없는 세션은 임포트·재임포트를 받지 않는다.
        ImportSessionScene fixture(env, "import-none", "import-none-engine", false);
        REQUIRE(fixture.ready);
        EditorAssetSession& session = fixture.scene.session;
        AssetOperationReport report(env.allocator);
        REQUIRE(fixture.PutSource("Rock.trock", "value=1\n"));
        const String source = fixture.SourcePath("Rock.trock");
        CHECK(!session.CanImport() && session.Importers() == nullptr &&
              session.FindImporter(source.View()) == nullptr);
        CHECK(ErrorOf(session.Import(source.View(), "/Game/Rock", report)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(session.Reimport("/Game/Rock", StringView(), false, report)) ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.importer.calls == 0 && session.History().UndoCount() == 0);
    }

    ImportSessionScene fixture(env, "import-refuse", "import-refuse-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    AssetOperationReport report(env.allocator);
    REQUIRE(fixture.PutSource("Rock.trock", "value=1\n"));
    REQUIRE(fixture.PutSource("Rock.unknown", "value=1\n"));
    REQUIRE(fixture.PutSource("Bare", "value=1\n"));
    const String source = fixture.SourcePath("Rock.trock");

    // /Engine 대상은 명령 도구 몫이다.
    CHECK(ErrorOf(session.Import(source.View(), "/Engine/Rock", report)) ==
          ErrorCode::InvalidArgument);
    // 규칙에 맞지 않는 논리 경로는 InvalidPath 진단이다.
    CHECK(ErrorOf(session.Import(source.View(), "/Game/He.ro", report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath);
    // 고를 임포터가 없으면(모르는 확장자·확장자 없음) UnsupportedSourceFormat이다.
    const String unknown = fixture.SourcePath("Rock.unknown");
    const String bare = fixture.SourcePath("Bare");
    CHECK(session.FindImporter(unknown.View()) == nullptr &&
          session.FindImporter(bare.View()) == nullptr);
    CHECK(ErrorOf(session.Import(unknown.View(), "/Game/Rock", report)) == ErrorCode::Unsupported &&
          report.diagnostic.code == AssetDiagnosticCode::UnsupportedSourceFormat);
    CHECK(ErrorOf(session.Import(bare.View(), "/Game/Rock", report)) == ErrorCode::Unsupported);
    CHECK(fixture.importer.calls == 0 && session.History().UndoCount() == 0 &&
          scene.Entry("/Game/Rock") == nullptr);
}

TEST(EditorAssetImport_TranslatorChoosesFirst) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-translate", "import-translate-engine", true, true);
    REQUIRE(fixture.ready);
    EditorAssetSession& session = fixture.scene.session;
    AssetOperationReport report(env.allocator);

    // 확장자 표에 없는 .tstone도 번역기가 고르면 그 임포터다.
    REQUIRE(fixture.PutSource("Pebble.tstone", "value=7\n"));
    const String stone = fixture.SourcePath("Pebble.tstone");
    CHECK(session.FindImporter(stone.View()) == &fixture.importer && fixture.translations == 1);
    REQUIRE(session.Import(stone.View(), "/Game/Pebble", report));
    CHECK(fixture.translations == 2 && fixture.importer.calls == 1 &&
          fixture.ValueOf(report.id) == 7);

    // 번역기가 고르지 않으면 확장자 표다.
    REQUIRE(fixture.PutSource("Rock.trock", "value=2\n"));
    const String rock = fixture.SourcePath("Rock.trock");
    CHECK(session.FindImporter(rock.View()) == &fixture.importer && fixture.translations == 3);
}

TEST(EditorAssetImport_Reimport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-reimport", "import-reimport-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    AssetOperationReport report(env.allocator);
    REQUIRE(fixture.PutSource("Rock.trock", "value=3\noutputs=extra\n"));
    const String source = fixture.SourcePath("Rock.trock");
    REQUIRE(session.Import(source.View(), "/Game/Rock", report));
    const AssetId main = report.id;
    String extraPath(env.allocator);
    REQUIRE(report.imported.Size() == 2 && extraPath.TryAssign(report.imported[1].View()));
    const AssetIndexEntry* extraEntry = scene.Entry(extraPath.View());
    REQUIRE(extraEntry != nullptr);
    const AssetId extra = extraEntry->id;

    // 갓 임포트한 기록은 원본이 같다.
    AssetImportStatus status(env.allocator);
    REQUIRE(session.ImportStatus("/Game/Rock", status, report));
    CHECK(status.Owned() && status.id == main && status.importerName.View() == "TestImporter" &&
          status.sources.Size() == 1 && status.sources[0].state == AssetDiagnosticCode::None &&
          status.sources[0].relative.View() == "SourceArt/Rock.trock");
    // 추가 출력은 참조 기록이다(owner가 주 출력).
    AssetImportStatus outputStatus(env.allocator);
    REQUIRE(session.ImportStatus(extraPath.View(), outputStatus, report));
    CHECK(!outputStatus.Owned() && outputStatus.owner == main);

    // 원본이 바뀌면 SourceChanged이고, 기록 원본으로 재임포트하면 값이 따라온다(기록 없음).
    REQUIRE(fixture.PutSource("Rock.trock", "value=5\noutputs=extra\n"));
    AssetImportStatus changed(env.allocator);
    REQUIRE(session.ImportStatus("/Game/Rock", changed, report));
    REQUIRE(changed.sources.Size() == 1);
    CHECK(changed.sources[0].state == AssetDiagnosticCode::SourceChanged);
    REQUIRE(session.Reimport("/Game/Rock", StringView(), false, report));
    CHECK(report.id == main && report.path.View() == "/Game/Rock" && report.imported.Size() == 2 &&
          !report.recorded && fixture.importer.lastReimport && fixture.importer.calls == 2);
    CHECK(session.History().UndoCount() == 1 && fixture.ValueOf(main) == 5);

    // 주 출력이 열린 채 dirty면 아무것도 닫지 않고 Busy다.
    REQUIRE(set.Open(main) && set.MarkDirty(main));
    CHECK(ErrorOf(session.Reimport("/Game/Rock", StringView(), false, report)) == ErrorCode::Busy &&
          report.unsavedEdits && report.id == main && set.Find(main) != nullptr &&
          fixture.importer.calls == 2);
    // 추가 출력만 dirty여도 같다(주 출력도 닫지 않는다).
    REQUIRE(set.Open(extra) && set.MarkDirty(extra));
    CHECK(ErrorOf(session.Reimport("/Game/Rock", StringView(), false, report)) == ErrorCode::Busy &&
          report.unsavedEdits && set.Find(main) != nullptr && set.Find(extra) != nullptr);
    // 버리기면 모두 닫고 재임포트한다.
    REQUIRE(session.Reimport("/Game/Rock", StringView(), true, report));
    CHECK(report.closedPackage && report.discardedEdits && fixture.importer.calls == 3);

    // 새 원본으로 바꾸기는 기록 원본을 바꾼다.
    REQUIRE(fixture.PutSource("Other.trock", "value=9\noutputs=extra\n"));
    const String other = fixture.SourcePath("Other.trock");
    REQUIRE(session.Reimport("/Game/Rock", other.View(), false, report));
    AssetImportStatus replaced(env.allocator);
    REQUIRE(session.ImportStatus("/Game/Rock", replaced, report));
    REQUIRE(replaced.sources.Size() == 1);
    CHECK(replaced.sources[0].relative.View() == "SourceArt/Other.trock" &&
          replaced.sources[0].state == AssetDiagnosticCode::None && fixture.ValueOf(main) == 9);

    // 임포트 기록 없는 에셋과 없는 경로는 실패한다(기록 없음).
    REQUIRE(scene.CreateSaved("/Game/Plain", PlainId));
    CHECK(!session.Reimport("/Game/Plain", StringView(), false, report));
    CHECK(!session.Reimport("/Game/Missing", StringView(), false, report));
    CHECK(session.History().UndoCount() == 1 && fixture.importer.calls == 4);
}

// 임포트 기록 없는 에셋에 처음 넣기다(Docs/Design/AssetSystem 7.1절 32): CanImportInto의 조건, 없는
// 파일이면 아무것도 닫지 않음, 넣은 뒤에는 보통 재임포트다.
TEST(EditorAssetImport_FirstImport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ImportSessionScene fixture(env, "import-first", "import-first-engine", true, false, &sources);
    REQUIRE(fixture.ready);
    EditorAssetSession& session = fixture.scene.session;
    EditorPackageSet& set = session.Packages();
    // 채우는 임포터가 없으면 넣을 수 없다.
    CHECK(!session.CanImportInto("/Game/Leaf"));
    AssetImporterInfo info = TestImporterInfo();
    info.id = PlainImporterId;
    info.name = "Filler";
    info.extensions = {};
    info.fillsExistingAsset = true;
    TestImporter filler(info);
    auto token = fixture.importers.Register(filler);
    REQUIRE(token);
    CHECK(session.CanImportInto("/Game/Leaf"));
    CHECK(!session.CanImportInto("/Game/Base") && !session.CanImportInto("/Game/Missing") &&
          !session.CanImportInto("not a path"));

    const AssetId leaf = FixedId(LeafId);
    AssetOperationReport report(env.allocator);
    REQUIRE(set.Open(leaf) && set.MarkDirty(leaf));
    const String source = fixture.SourcePath("Leaf.trock");
    CHECK(ErrorOf(session.Reimport("/Game/Leaf", source.View(), true, report)) ==
          ErrorCode::NotFound);
    CHECK(report.diagnostic.code == AssetDiagnosticCode::MissingSource &&
          set.Find(leaf) != nullptr && filler.calls == 0);
    REQUIRE(fixture.PutSource("Leaf.trock", "value=12\n"));
    CHECK(ErrorOf(session.Reimport("/Game/Leaf", source.View(), false, report)) == ErrorCode::Busy);
    CHECK(report.unsavedEdits && filler.calls == 0);
    REQUIRE(session.Reimport("/Game/Leaf", source.View(), true, report));
    CHECK(report.id == leaf && filler.calls == 1 && fixture.ValueOf(leaf) == 12 &&
          !session.CanImportInto("/Game/Leaf"));
    AssetImportStatus status(env.allocator);
    REQUIRE(session.ImportStatus("/Game/Leaf", status, report));
    CHECK(status.Owned() && status.importerName.View() == "Filler");
    REQUIRE(session.Reimport("/Game/Leaf", StringView(), true, report));
    CHECK(filler.calls == 2 && fixture.importer.calls == 0);
}

// 다른 파일을 가리키는 문서다(Docs/Design/MeshEditor 10.12절 5·7): 내용이 임포터를 고르고,
// 재임포트는 지금 문서가 가리키는 파일을 읽는다. 기록의 옛 파일이 없는 것으로 거부하지 않는다. 주
// 원본이 없으면 아무것도 닫지 않고 거부한다.
TEST(EditorAssetImport_DocumentSources) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-document", "import-document-engine");
    REQUIRE(fixture.ready);
    SceneImporter plain(false);
    SceneImporter rig(true);
    auto plainToken = fixture.importers.Register(plain);
    auto rigToken = fixture.importers.Register(rig);
    REQUIRE(plainToken && rigToken);
    EditorAssetSession& session = fixture.scene.session;
    AssetOperationReport report(env.allocator);
    REQUIRE(fixture.PutSource("A.tpart", "value=10") && fixture.PutSource("B.tpart", "value=200"));
    REQUIRE(fixture.PutSource("House.tscene", "value=1\nrig=1\nparts=?A.tpart"));
    const String source = fixture.SourcePath("House.tscene");
    CHECK(session.FindImporter(source.View()) == &rig);
    REQUIRE(session.Import(source.View(), "/Game/House", report));
    const AssetId main = report.id;
    CHECK(rig.inner.calls == 1 && plain.inner.calls == 0 && fixture.ValueOf(main) == 11);

    REQUIRE(fixture.PutSource("House.tscene", "value=2\nrig=1\nparts=?B.tpart") &&
            fixture.RemoveSource("A.tpart"));
    REQUIRE(session.Reimport("/Game/House", StringView(), false, report));
    CHECK(rig.inner.calls == 2 && fixture.ValueOf(main) == 202);

    // 없어도 되는 파일이 없으면 경고하고 진행한다.
    REQUIRE(fixture.RemoveSource("B.tpart"));
    REQUIRE(session.Reimport("/Game/House", StringView(), false, report));
    usize missing = 0;
    for (const EditorWarning& warning : report.warnings) {
        missing += warning.diagnostic.code == AssetDiagnosticCode::MissingSourceIgnored ? 1 : 0;
    }

    CHECK(missing == 1 && fixture.ValueOf(main) == 2);

    REQUIRE(fixture.RemoveSource("House.tscene"));
    CHECK(ErrorOf(session.Reimport("/Game/House", StringView(), false, report)) ==
              ErrorCode::NotFound &&
          report.diagnostic.code == AssetDiagnosticCode::MissingSource && report.id == main &&
          session.Packages().Find(main) != nullptr && rig.inner.calls == 3);
}

TEST(EditorAssetImport_RefusalsKeepEdits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-keep", "import-keep-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);

    // Cliff를 먼저 임포트한다(나중에 Rock을 참조하게 재임포트한다 — 기록 아래쪽).
    REQUIRE(fixture.PutSource("Cliff.trock", "value=1\n"));
    const String cliffSource = fixture.SourcePath("Cliff.trock");
    REQUIRE(session.Import(cliffSource.View(), "/Game/Cliff", report));
    const AssetId cliff = report.id;
    REQUIRE(fixture.PutSource("Rock.trock", "value=3\noutputs=extra\n"));
    const String rockSource = fixture.SourcePath("Rock.trock");
    REQUIRE(session.Import(rockSource.View(), "/Game/Rock", report));
    const AssetId main = report.id;
    String extraPath(env.allocator);
    REQUIRE(report.imported.Size() == 2 && extraPath.TryAssign(report.imported[1].View()));
    const AssetIndexEntry* extraEntry = scene.Entry(extraPath.View());
    REQUIRE(extraEntry != nullptr);
    const AssetId extra = extraEntry->id;
    auto dirty = [&set](AssetId id) noexcept {
        const EditorPackageInfo* info = set.Find(id);
        return info != nullptr && info->dirty;
    };

    // 재임포트가 거부될 조건이면 버리기여도 아무것도 닫지 않는다(편집이 남는다 — 개정 5).
    REQUIRE(set.Open(main) && set.MarkDirty(main));
    REQUIRE(static_cast<bool>(platform::PhysicalFileSystem().Delete(
        rockSource.View().Data(), rockSource.View().ByteCount())));
    CHECK(ErrorOf(session.Reimport("/Game/Rock", StringView(), true, report)) ==
              ErrorCode::NotFound &&
          report.diagnostic.code == AssetDiagnosticCode::MissingSource &&
          report.diagnostic.detail == 0 && report.id == main && !report.closedPackage);
    CHECK(dirty(main));
    const String nowhere = fixture.SourcePath("Nowhere.trock");
    CHECK(ErrorOf(session.Reimport("/Game/Rock", nowhere.View(), true, report)) ==
              ErrorCode::NotFound &&
          report.diagnostic.code == AssetDiagnosticCode::MissingSource && dirty(main));
    // 참조 기록(추가 출력 경로)은 재임포트 대상이 아니다(owner가 related).
    REQUIRE(set.Open(extra) && set.MarkDirty(extra));
    CHECK(ErrorOf(session.Reimport(extraPath.View(), StringView(), true, report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.related == main && dirty(extra) && dirty(main));
    // 원본이 돌아오면 버리기 재임포트가 된다.
    REQUIRE(fixture.PutSource("Rock.trock", "value=4\noutputs=extra\n"));
    REQUIRE(session.Reimport("/Game/Rock", StringView(), true, report));
    CHECK(report.discardedEdits && !dirty(main) && !dirty(extra) && fixture.ValueOf(main) == 4);

    // Cliff가 디스크에서 Rock을 참조하게 재임포트한다(기록하지 않으므로 맨 위는 Rock 임포트다).
    auto cliffText = TryFormat(env.allocator, "value=1\nopen={}\n", main);
    REQUIRE(cliffText && fixture.PutSource("Cliff.trock", cliffText.Value().View()));
    REQUIRE(session.Reimport("/Game/Cliff", StringView(), false, report));
    REQUIRE(history.UndoCount() == 2);
    const AssetIndexEntry* cliffEntry = scene.Entry("/Game/Cliff");
    REQUIRE(cliffEntry != nullptr && cliffEntry->id == cliff);

    // peers 밖 디스크 참조자가 있으면 임포트 undo는 버리기 모드여도 닫지 않고 거부한다.
    REQUIRE(set.Open(main) && set.MarkDirty(main));
    CHECK(ErrorOf(session.Undo(report, editor::AssetDeleteMode::DiscardChanges)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy &&
          report.diagnostic.related == cliff && report.referencerPaths.Size() == 1 &&
          report.referencerPaths[0].View() == "/Game/Cliff" && report.path.View() == "/Game/Rock");
    CHECK(dirty(main) && history.UndoCount() == 2 && scene.Entry("/Game/Rock") != nullptr);
    // Force여도 peers 밖 열린 참조자(메모리 참조)가 있으면 거부한다.
    REQUIRE(set.Open(cliff));
    CHECK(ErrorOf(session.Undo(report, editor::AssetDeleteMode::ForceDiscardChanges)) ==
              ErrorCode::Busy &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy &&
          report.diagnostic.related == cliff);
    CHECK(dirty(main) && history.UndoCount() == 2);
    // 참조자를 닫으면 Force 버리기 undo가 된다.
    REQUIRE(set.Close(cliff));
    REQUIRE(session.Undo(report, editor::AssetDeleteMode::ForceDiscardChanges));
    CHECK(set.Find(main) == nullptr && scene.Entry("/Game/Rock") == nullptr &&
          scene.Entry(extraPath.View()) == nullptr && history.RedoCount() == 1);
}

TEST(EditorAssetImport_GroupReplace) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-group", "import-group-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    REQUIRE(fixture.PutSource("Rock.trock", "value=1\n"));
    const String source = fixture.SourcePath("Rock.trock");
    REQUIRE(session.Import(source.View(), "/Game/Rock", report));
    const AssetId old = report.id;

    // Replace(ST8c3)의 순서: 한 묶음 안에서 지우고 같은 경로에 새로 임포트한다 — 기록 하나.
    REQUIRE(fixture.PutSource("Rock.trock", "value=2\n"));
    AssetId fresh;
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Delete("/Game/Rock", editor::AssetDeleteMode::Normal, report));
        REQUIRE(session.Import(source.View(), "/Game/Rock", report));
        fresh = report.id;
    }

    CHECK(!(fresh == old) && history.UndoCount() == 2);
    const AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 2 && top->applied == 2);
    CHECK(top->steps[0].kind == AssetOperationKind::Delete && top->steps[0].id == old &&
          top->steps[0].before.View() == "/Game/Rock");
    CHECK(top->steps[1].kind == AssetOperationKind::Import && top->steps[1].id == fresh &&
          top->steps[1].after.View() == "/Game/Rock");

    // undo: 새 것을 휴지통으로 → 옛 것을 되살린다. redo: 옛 것을 지우고 → 새 것을 되살린다.
    REQUIRE(session.Undo(report));
    const AssetIndexEntry* restored = scene.Entry("/Game/Rock");
    CHECK(restored != nullptr && restored->id == old && fixture.ValueOf(old) == 1);
    REQUIRE(session.Redo(report));
    restored = scene.Entry("/Game/Rock");
    CHECK(restored != nullptr && restored->id == fresh && fixture.ValueOf(fresh) == 2);
    CHECK(history.UndoCount() == 2 && history.RedoCount() == 0);
}

// 함께 만든 독립 에셋(Docs/Design/Font 14.3절)도 임포트와 같은 기록에 든다. 주 출력을 가리키므로
// 빠지면 임포트를 되돌릴 수 없다.
TEST(EditorAssetImport_CompanionUndoRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-companion", "import-companion-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    REQUIRE(fixture.PutSource("Rock.trock", "value=3\noutputs=extra\ncompanion=_Font\n"));
    const String source = fixture.SourcePath("Rock.trock");
    REQUIRE(session.Import(source.View(), "/Game/Rock", report));
    REQUIRE(report.imported.Size() == 3 && report.companionCount == 1);
    CHECK(report.recorded && report.imported[0].View() == "/Game/Rock" &&
          report.imported[2].View() == "/Game/Rock_Font");
    const AssetId main = report.id;
    const AssetIndexEntry* entry = scene.Entry("/Game/Rock_Font");
    REQUIRE(entry != nullptr);
    const AssetId companion = entry->id;
    REQUIRE(history.UndoCount() == 1);
    const AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 3);
    CHECK(top->steps[2].kind == AssetOperationKind::Import && top->steps[2].id == companion &&
          top->steps[2].after.View() == "/Game/Rock_Font");

    // 독립 에셋 → 주 출력 → 추가 출력으로 가리키며 모두 열려 있어도 가리키는 쪽부터 닫는다.
    REQUIRE(fixture.ValueOf(companion) == 3 && session.Packages().Find(companion) != nullptr &&
            session.Packages().Find(main) != nullptr);
    REQUIRE(session.Undo(report));
    CHECK(report.closedPackage && scene.Entry("/Game/Rock") == nullptr &&
          scene.Entry("/Game/Rock_Font") == nullptr && scene.Entry("/Game/Rock_extra") == nullptr);
    REQUIRE(session.Redo(report));
    entry = scene.Entry("/Game/Rock_Font");
    CHECK(entry != nullptr && entry->id == companion && fixture.ValueOf(companion) == 3 &&
          scene.Entry("/Game/Rock") != nullptr);

    // 열린 독립 에셋이 가리키면 재임포트는 아무것도 닫지 않고 거부한다.
    CHECK(ErrorOf(session.Reimport("/Game/Rock", StringView(), false, report)) == ErrorCode::Busy &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy &&
          report.diagnostic.related == companion && !report.closedPackage &&
          session.Packages().Find(main) != nullptr);

    // 재임포트는 만들지 않는다.
    REQUIRE(session.Packages().Close(companion) && session.Packages().Close(main));
    REQUIRE(session.Reimport("/Game/Rock", StringView(), false, report));
    CHECK(report.imported.Size() == 2 && report.companionCount == 0 && history.UndoCount() == 1);

    // Replace 묶음(지우고 새로 임포트)도 한 번에 되돌리고 다시 한다. 옛 독립 에셋이 옛 주 출력을
    // 가리키므로 함께 지운다.
    AssetId fresh;
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Delete("/Game/Rock_Font", editor::AssetDeleteMode::Normal, report));
        REQUIRE(session.Delete("/Game/Rock_extra", editor::AssetDeleteMode::Normal, report));
        REQUIRE(session.Delete("/Game/Rock", editor::AssetDeleteMode::Normal, report));
        REQUIRE(session.Import(source.View(), "/Game/Rock", report));
        fresh = report.id;
    }

    entry = scene.Entry("/Game/Rock_Font");
    REQUIRE(entry != nullptr && history.UndoCount() == 2);
    const AssetId freshCompanion = entry->id;
    CHECK(!(freshCompanion == companion) && !(fresh == main));
    REQUIRE(session.Undo(report));
    entry = scene.Entry("/Game/Rock_Font");
    CHECK(entry != nullptr && entry->id == companion && scene.Entry("/Game/Rock") != nullptr &&
          scene.Entry("/Game/Rock")->id == main);
    REQUIRE(session.Redo(report));
    entry = scene.Entry("/Game/Rock_Font");
    CHECK(entry != nullptr && entry->id == freshCompanion && scene.Entry("/Game/Rock") != nullptr &&
          scene.Entry("/Game/Rock")->id == fresh);
}

TEST(EditorAssetImport_FreePathAndRevert) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportSessionScene fixture(env, "import-free", "import-free-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    String free(env.allocator);

    // 비었으면 그 경로(정규화한 텍스트), 차 있으면 복제 규칙 다음 후보, 예약 키는 건너뛴다.
    REQUIRE(session.FindFreePath("/game/Rock", {}, free, report));
    CHECK(free.View() == "/Game/Rock");
    REQUIRE(fixture.PutSource("Rock.trock", "value=1\n"));
    const String source = fixture.SourcePath("Rock.trock");
    REQUIRE(session.Import(source.View(), "/Game/Rock", report));
    const AssetId old = report.id;
    REQUIRE(session.FindFreePath("/Game/Rock", {}, free, report));
    CHECK(free.View() == "/Game/Rock1");
    const StringView reserved[] = {"game/rock1", "game/rock2"};
    REQUIRE(session.FindFreePath("/Game/Rock", reserved, free, report));
    CHECK(free.View() == "/Game/Rock3");
    CHECK(ErrorOf(session.FindFreePath("/Game/Bad Name", {}, free, report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath && free.IsEmpty());

    // IsPathAvailable은 그 경로 자체만 본다 — 숫자만인 이름도 그대로다(FindFreePath는 `_2`부터).
    auto rockFree = session.IsPathAvailable("/game/rock", report);
    CHECK(rockFree && !rockFree.Value());
    auto digitsFree = session.IsPathAvailable("/Game/2024", report);
    CHECK(digitsFree && digitsFree.Value());
    REQUIRE(session.FindFreePath("/Game/2024", {}, free, report));
    CHECK(free.View() == "/Game/2024_2");
    auto badFree = session.IsPathAvailable("/Game/Bad Name", report);
    CHECK(ErrorOf(badFree) == ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath);

    // 묶음 밖·빈 묶음은 되돌릴 단계가 없다.
    CHECK(ErrorOf(session.RevertGroupStep(report)) == ErrorCode::NotReady);
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        CHECK(ErrorOf(session.RevertGroupStep(report)) == ErrorCode::NotFound);

        // 묶음 안 삭제를 되돌리면 옛 에셋이 휴지통에서 돌아오고 단계가 빠진다(Replace 실패 복구).
        REQUIRE(session.Delete("/Game/Rock", editor::AssetDeleteMode::Normal, report));
        CHECK(report.recorded && scene.Entry("/Game/Rock") == nullptr);
        REQUIRE(session.RevertGroupStep(report));
        const AssetIndexEntry* restored = scene.Entry("/Game/Rock");
        CHECK(restored != nullptr && restored->id == old);
        CHECK(ErrorOf(session.RevertGroupStep(report)) == ErrorCode::NotFound);
    }

    // 단계가 남지 않은 묶음은 기록하지 않는다.
    CHECK(history.UndoCount() == 1 &&
          history.PeekUndo()->steps[0].kind == AssetOperationKind::Import);
}

} // namespace editor_asset_import_tests_file

#endif
