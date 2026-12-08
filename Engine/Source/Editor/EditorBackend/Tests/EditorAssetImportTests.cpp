#include "../../../Developer/AssetDatabase/Tests/AssetImportTestSupport.h"
#include "EditorAssetSessionTestSupport.h"

#include <AssetDatabase/AssetImportArguments.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetService.h>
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
// 실패한다. ImportStatus는 원본 변경을 보인다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_asset_import_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using namespace rocks::import_test;
using editor::AssetOperationHistory;
using editor::AssetOperationKind;
using editor::AssetOperationRecord;
using editor::AssetOperationReport;
using editor::EditorAssetSession;
using editor::EditorAssetSessionConfig;

namespace {

constexpr uint64 PlainId = 3330;
// 번역기만 아는 확장자다(확장자 표에는 없다).
constexpr StringView TranslatedExtension = ".tstone";

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

bool FileExists(StringView path) noexcept {
    platform::FileInfo info;
    return static_cast<bool>(
        platform::PhysicalFileSystem().Stat(path.Data(), path.ByteCount(), info));
}

// .tstone 원본이면 TestImporter를 고르고, 아니면 고르지 않는 번역기다(원본은 그대로).
Result<bool> TranslateStone(void* state, Allocator& allocator,
                            Span<const AssetImportReservedArgument> reserved,
                            Span<const AssetImportSourceInput> sources, StringView importer,
                            AssetImportTranslation& out) noexcept {
    (void)allocator;
    (void)reserved;
    (void)importer;
    ++*static_cast<uint32*>(state);
    if (sources.Size() == 1 && sources[0].path.EndsWith(TranslatedExtension)) {
        out.importer = "TestImporter";
    }

    return Result<bool>::Success(true);
}

// 시험 임포터 표로 연 세션 장면이다(표·임포터·등록은 세션보다 오래 산다 — 멤버 순서).
struct ImportSessionScene {
    ImportSessionScene(AssetEnv& env, const char* projectTag, const char* engineTag,
                       bool withTable = true, bool withTranslator = false) noexcept
        : allocator(env.allocator), importers(env.allocator, env.types),
          importer(TestImporterInfo()), scene(env, projectTag, engineTag) {
        auto registered = importers.Register(importer);
        if (registered) {
            token = rocks::Move(registered.Value());
        }

        EditorAssetSessionConfig config = scene.Config(env);
        if (withTable) {
            config.importers = &importers;
        }

        if (withTranslator) {
            config.importTranslator = {&TranslateStone, &translations};
        }

        ready = registered && scene.Prepare(env, nullptr) &&
                scene.MakeDirectory(scene.project.Root(), "/SourceArt") &&
                static_cast<bool>(scene.session.Open(config));
    }

    // 프로젝트 SourceArt 아래 name의 절대 경로다(세션 계약 — 레이아웃 루트가 절대 경로다).
    String SourcePath(StringView name) noexcept {
        String path(allocator);
        (void)(path.TryAssign(scene.session.Layout().Root()) && path.TryAppend("/SourceArt/") &&
               path.TryAppend(name));
        return path;
    }

    // SourceArt/name에 text를 쓴다(있으면 바꾼다).
    bool PutSource(StringView name, StringView text) noexcept {
        const String path = SourcePath(name);
        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const bool written = static_cast<bool>(
            file.WriteAll(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()).status);
        return static_cast<bool>(file.Close()) && written;
    }

    // id 패키지를 열어 대표 TestAsset의 value다(못 열면 -1).
    int32 ValueOf(AssetId id) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        if (!set.Open(id)) {
            return -1;
        }

        const EditorPackageInfo* info = set.Find(id);
        TestAsset* asset = info == nullptr ? nullptr : AssetOf(set, info->package);
        return asset == nullptr ? -1 : asset->value;
    }

    Allocator& allocator;
    AssetImporterTable importers;
    TestImporter importer;
    AssetImporterRegistration token;
    uint32 translations = 0;
    SessionScene scene;
    bool ready = false;
};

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

} // namespace editor_asset_import_tests_file

#endif
