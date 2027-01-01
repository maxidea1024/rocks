#include "EditorAssetImportTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/OpenedPackages.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <TestSupport/Test.h>

// 스스로 연 패키지를 닫는 세션 동작이 다른 창의 실행 취소 기록을 지우지 않는지 본다(Docs/Design/
// RocksStrata/19-EditDocuments.ko.md 19.5절 개정 19): 임포트, 재임포트, 복제, 고급 복사, 새 에셋
// 만들기와 그 실패. 임포트가 열려 있던 에셋을 기록 없이 고치면 반대로 기록을 비운다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_undo_kept_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using namespace rocks::editor_import_test;
using editor::AssetCreateInitArgs;
using editor::AssetCreateInitializer;
using editor::AssetEditing;
using editor::AssetOperationReport;
using editor::EditDocuments;
using editor::TransactionHistory;

namespace {

constexpr StringView RockPath = "/Game/Rock";
constexpr StringView GemPath = "/Game/Gem";
constexpr StringView OtherPath = "/Game/Other";

// 임포트한 Rock과 Gem을 창 둘처럼 열고 이름을 하나씩 고쳐 실행 취소 기록 둘을 만든 장면이다.
// Other는 임포트만 해 두고 닫혀 있다.
struct UndoKeptFixture {
    UndoKeptFixture(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : scene(env, projectTag, engineTag), documents(env.allocator),
          editing(env.allocator, scene.scene.session.Packages(), documents), report(env.allocator) {
        ready = scene.ready && Import("Rock.trock", "value=3\n", RockPath);
        rock = report.id;
        ready = ready && Import("Other.trock", "value=20\n", OtherPath);
        other = report.id;
        ready = ready && Import("Gem.trock", "value=7\n", GemPath);
        gem = report.id;
        ready = ready && editing.Start() && Set().Open(rock) && editing.OpenDocument(rock) &&
                Set().Open(gem) && editing.OpenDocument(gem) && Rename(gem) && Rename(rock);
    }

    EditorAssetSession& Session() noexcept {
        return scene.scene.session;
    }

    EditorPackageSet& Set() noexcept {
        return Session().Packages();
    }

    TestAsset* Asset(AssetId id) noexcept {
        const EditorPackageInfo* info = Set().Find(id);
        return info == nullptr ? nullptr : AssetOf(Set(), info->package);
    }

    bool Import(StringView file, StringView text, StringView path) noexcept {
        if (!scene.PutSource(file, text)) {
            return false;
        }

        const String source = scene.SourcePath(file);
        return static_cast<bool>(Session().Import(source.View(), path, report));
    }

    // id의 note를 고친 기록 하나를 만든다.
    bool Rename(AssetId id) noexcept {
        EditorPackageSet& set = Set();
        auto object = set.Registry().FindChild(set.Access(), set.Find(id)->package, "");
        TransactionHistory& history = editing.History();
        auto begun = history.Begin("Rename");
        return object && begun && history.RecordObject(object.Value()) &&
               Asset(id)->note.TryAssign("Mine") && history.End(begun.Value());
    }

    // 두 창의 기록을 차례로 되돌리면 두 에셋이 모두 처음 값이고 깨끗한지다.
    bool UndoesBoth() noexcept {
        TransactionHistory& history = editing.History();
        const bool undone = history.Undo() && Asset(rock)->note.View().IsEmpty() &&
                            Asset(gem)->note.View() == "Mine" && history.Undo();
        return undone && Asset(gem)->note.View().IsEmpty() && !Set().Find(rock)->dirty &&
               !Set().Find(gem)->dirty && history.UndoCount() == 0;
    }

    // 기록이 그대로이고 연 패키지가 남지 않았는지다.
    bool IsKept() noexcept {
        TransactionHistory& history = editing.History();
        return history.UndoCount() == 2 && Set().Count() == 2 &&
               editing.FindDocument(rock) != nullptr && editing.FindDocument(gem) != nullptr;
    }

    ImportSessionScene scene;
    EditDocuments documents;
    AssetEditing editing;
    AssetOperationReport report;
    AssetId rock{};
    AssetId gem{};
    AssetId other{};
    bool ready = false;
};

// 임포트가 바꾼 패키지의 통지(Unrecorded)를 센다.
struct ReplacedRecorder final : editor::TransactionListener {
    ReplacedRecorder(TransactionHistory& owner, AssetId wanted) noexcept
        : history(owner), package(wanted) {
        isListening = static_cast<bool>(history.AddListener(*this));
    }

    ~ReplacedRecorder() noexcept {
        if (isListening) {
            history.RemoveListener(*this);
        }
    }

    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override {
        if (event.kind != editor::TransactionEventKind::Unrecorded) {
            return;
        }

        const bool isWanted =
            event.contentChanged && event.packages.Size() == 1 && event.packages[0] == package;
        replaced += isWanted ? 1 : 0;
        hasOthers = hasOthers || !isWanted;
        undoCount = history.UndoCount();
    }

    TransactionHistory& history;
    AssetId package;
    usize undoCount = 0;
    uint32 replaced = 0;
    bool hasOthers = false;
    bool isListening = false;
};

Result<void> FailFill(const AssetCreateInitArgs& args) noexcept {
    // 다른 패키지를 연 뒤 실패한다. 만든 것과 연 것이 모두 닫혀야 한다.
    (void)args.packages.MarkDirty(args.asset);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

// 임포트와 재임포트: 성공해도 실패해도 기록이 남고, 남은 기록으로 되돌릴 수 있다.
TEST(AssetUndoKept_Import) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UndoKeptFixture at(env, "undo-kept-import", "undo-kept-import-engine");
    REQUIRE(at.ready && at.IsKept());

    REQUIRE(at.Import("New.trock", "value=1\noutputs=extra\nreference=extra\n", "/Game/New"));
    CHECK(at.IsKept());
    REQUIRE(at.scene.PutSource("Other.trock", "value=21\n"));
    REQUIRE(at.Session().Reimport(OtherPath, {}, false, at.report));
    CHECK(at.IsKept());

    // 없는 에셋을 고치려다 실패한다.
    StringBuilder<128> text(env.allocator);
    REQUIRE(text.TryAppendFormat("value=9\noutputs=extra\nedit={}\n", FixedId(0xDEAD)));
    CHECK(!at.Import("Broken.trock", text.View(), "/Game/Broken"));
    CHECK(at.IsKept());

    // 닫혀 있던 에셋을 함께 고친 임포트도 마찬가지다.
    StringBuilder<128> edit(env.allocator);
    REQUIRE(edit.TryAppendFormat("value=9\nedit={}\n", at.other));
    REQUIRE(at.Import("Editor.trock", edit.View(), "/Game/Editor"));
    CHECK(at.IsKept());

    CHECK(at.UndoesBoth());
}

// 임포트가 열려 있던 에셋을 기록 없이 고친다: 앞의 기록을 되돌리면 새 값을 덮으므로 기록을 비운다.
// 편집 기록을 만드는 중이면 그 기록을 닫은 뒤에 비운다. 고친 에셋의 창과 그것을 쓰는 화면이 새 값을
// 읽게, 그 패키지가 바뀌었다고 알린다.
TEST(AssetUndoKept_ImportEditsOpenAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UndoKeptFixture at(env, "undo-kept-open", "undo-kept-open-engine");
    REQUIRE(at.ready);
    REQUIRE(at.Set().Open(at.other));
    auto otherDocument = at.editing.OpenDocument(at.other);
    REQUIRE(otherDocument);
    TransactionHistory& history = at.editing.History();
    REQUIRE(history.UndoCount() == 2);
    ReplacedRecorder heard(history, at.other);
    const uint64 otherStart = otherDocument.Value()->Revision();
    const uint64 rockStart = at.editing.FindDocument(at.rock)->Revision();
    StringBuilder<128> edit(env.allocator);
    REQUIRE(edit.TryAppendFormat("value=9\nedit={}\n", at.other));
    REQUIRE(at.Import("Editor.trock", edit.View(), "/Game/Editor"));
    CHECK(at.Asset(at.other)->value == 21 && at.Set().Count() == 3);
    CHECK(history.UndoCount() == 0 && at.editing.FindDocument(at.rock) != nullptr);
    CHECK(at.Asset(at.rock)->note.View() == "Mine");
    // 통지는 기록을 비운 뒤 한 번이고, 저장한 에셋을 다시 dirty로 두지 않는다.
    CHECK(heard.replaced == 1 && heard.undoCount == 0 && !heard.hasOthers);
    CHECK(otherDocument.Value()->Revision() > otherStart && !at.Set().Find(at.other)->dirty);
    CHECK(at.editing.FindDocument(at.rock)->Revision() == rockStart);

    REQUIRE(at.Rename(at.rock));
    auto begun = history.Begin("Open");
    REQUIRE(begun);
    REQUIRE(at.Import("Editor2.trock", edit.View(), "/Game/Editor2"));
    CHECK(at.Asset(at.other)->value == 22 && history.IsOpen() && history.ResetRequested());
    CHECK(heard.replaced == 2);
    REQUIRE(history.End(begun.Value()));
    CHECK(history.UndoCount() == 0 && !history.ResetRequested());
}

// 복제, 고급 복사, 새 에셋 만들기와 만들기의 실패.
TEST(AssetUndoKept_CopyAndCreate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UndoKeptFixture at(env, "undo-kept-copy", "undo-kept-copy-engine");
    REQUIRE(at.ready);
    EditorAssetSession& session = at.Session();
    REQUIRE(session.Duplicate(OtherPath, at.report));
    CHECK(at.IsKept());

    const editor::AssetCopyRequest items[] = {{OtherPath, "/Game/Kit/Other"}};
    REQUIRE(session.AdvancedCopy(items, at.report));
    CHECK(at.IsKept());

    const TypeId type = GeneratedType<EditableAsset>::Id();
    REQUIRE(session.CreateAsset("/Game/Made", type, AssetCreateInitializer{}, at.report));
    CHECK(at.IsKept());
    CHECK(ErrorOf(session.CreateAsset("/Game/Failed", type,
                                      AssetCreateInitializer::CreateStatic(&FailFill),
                                      at.report)) == ErrorCode::CorruptData);
    CHECK(at.IsKept() && at.scene.scene.Entry("/Game/Failed") == nullptr);

    CHECK(at.UndoesBoth());
}

// 사용자가 볼 수 있는 패키지를 정말 닫을 때는 그대로다: 기록 중이면 닫기를 거부하고, 쉬고 있으면
// 닫으면서 기록을 비우고 그 문서도 닫는다. 그사이 다른 호출이 연 패키지를 닫는 것은 막지 않는다.
TEST(AssetUndoKept_RealCloseStillAsks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UndoKeptFixture at(env, "undo-kept-close", "undo-kept-close-engine");
    REQUIRE(at.ready);
    EditorPackageSet& set = at.Set();
    TransactionHistory& history = at.editing.History();
    auto begun = history.Begin("Open");
    REQUIRE(begun);
    CHECK(ErrorOf(set.Close(at.gem)) == ErrorCode::Busy);
    CHECK(ErrorOf(set.CloseOpened({})) == ErrorCode::Busy);
    CHECK(set.Count() == 2 && at.editing.DocumentCount() == 2);
    {
        OpenedPackages opened(env.allocator, set);
        REQUIRE(opened.Begin() && set.Open(at.other));
        CHECK(set.Count() == 3);
    }

    CHECK(set.Find(at.other) == nullptr && history.IsOpen());
    REQUIRE(history.End(begun.Value()));
    REQUIRE(at.IsKept());
    REQUIRE(set.Close(at.gem));
    CHECK(history.UndoCount() == 0 && at.editing.FindDocument(at.gem) == nullptr &&
          at.editing.FindDocument(at.rock) != nullptr);
}

} // namespace asset_undo_kept_tests_file

#endif
