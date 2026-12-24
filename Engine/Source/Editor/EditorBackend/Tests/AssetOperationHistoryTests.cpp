#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <EditorBackend/AssetEditing/AssetOperationHistory.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 에셋 조작 되돌리기 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5a): 디스크
// 임시 프로젝트(시험 원본 Base·Derived·Hero·Villain·Leaf — Hero가 Base·Derived를, Villain이 Hero를
// 참조)에서 종류마다 조작 → undo → redo의 경로·색인·파일, 디렉터리 이동 undo, 새 기록이 redo를
// 비우고 복제 휴지통 파일을 지움, 상한 밀어내기가 삭제 휴지통 파일을 지움, 실패한 undo가
// 제자리(열린 dirty 사본 — mode로 다시), 휴지통 없는 삭제는 기록 없음, 할 것 없는 undo·redo
// NotFound, Close가 기록을 비움. 교차검증 보강: 묶음 하나가 기록 하나(거꾸로 undo, 중간 실패 뒤
// 남은 단계부터, 새 기록이 중간 실패 기록을 정리, 열린 묶음의 Undo NotReady, 상한보다 큰 묶음),
// peers로 참조 사슬 삭제·undo·redo, id 불일치·휴지통 파일 없음은 그 단계만 뺌(ST8a5a 리뷰 — 묶음
// 중간 영구 실패 뒤 남은 삭제 단계는 계속 되돌림, redo 중간 실패 기록을 새 기록이 정리).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_operation_history_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using asset_fixture::EditableAsset;
using editor::AssetDeleteMode;
using editor::AssetOperationGroup;
using editor::AssetOperationHistory;
using editor::AssetOperationHistoryLimit;
using editor::AssetOperationKind;
using editor::AssetOperationRecord;
using editor::AssetOperationReport;
using editor::AssetOperationStep;
using editor::EditorAssetSession;

namespace {

constexpr uint64 FreshId = 3320;
constexpr uint64 BlockerId = 3321;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 기록의 단계 하나다(시험은 단계 수를 먼저 본다).
const AssetOperationStep& StepOf(const AssetOperationRecord* record, usize index = 0) noexcept {
    return record->steps[index];
}

bool FileExists(StringView path) noexcept {
    platform::FileInfo info;
    return static_cast<bool>(
        platform::PhysicalFileSystem().Stat(path.Data(), path.ByteCount(), info));
}

// 시험 원본 다섯으로 연 장면이다.
struct HistoryScene {
    HistoryScene(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : sources(env.allocator), scene(env, projectTag, engineTag) {
        ready = MakeSources(env, sources) && scene.Prepare(env, &sources) && scene.Open(env);
    }

    Sources sources;
    SessionScene scene;
    bool ready = false;
};

} // namespace

TEST(AssetOperationHistory_UndoRedoKinds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HistoryScene fixture(env, "history-kinds", "history-kinds-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    CHECK(!history.CanUndo() && !history.CanRedo() && history.PeekUndo() == nullptr);
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::NotFound &&
          ErrorOf(session.Redo(report)) == ErrorCode::NotFound);

    // 이름 바꾸기 → undo → redo.
    REQUIRE(session.Rename("/Game/Leaf", "Stone", report));
    CHECK(report.recorded && history.UndoCount() == 1);
    const AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr);
    REQUIRE(top->steps.Size() == 1 && top->applied == 1);
    CHECK(StepOf(top).kind == AssetOperationKind::Move &&
          StepOf(top).before.View() == "/Game/Leaf" && StepOf(top).after.View() == "/Game/Stone" &&
          StepOf(top).id == FixedId(LeafId) && StepOf(top).trashFile.IsEmpty());
    REQUIRE(session.Undo(report));
    CHECK(report.path.View() == "/Game/Leaf" && !report.recorded);
    CHECK(FileExists(scene.ContentPath("Leaf.rasset").View()) &&
          !FileExists(scene.ContentPath("Stone.rasset").View()));
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 1 && history.PeekRedo()->applied == 0);
    REQUIRE(session.Redo(report));
    CHECK(report.path.View() == "/Game/Stone" && scene.Entry("/Game/Stone") != nullptr &&
          scene.Entry("/Game/Leaf") == nullptr);
    CHECK(history.UndoCount() == 1 && history.RedoCount() == 0);

    // 디렉터리 이동 undo.
    REQUIRE(session.Move("/Game/Stone", "/Game/Dir/Stone", report));
    REQUIRE(session.Rename("/Game/Dir", "Folder", report));
    CHECK(report.recorded && StepOf(history.PeekUndo()).id.IsNull());
    REQUIRE(session.Undo(report));
    CHECK(report.path.View() == "/Game/Dir" &&
          FileExists(scene.ContentPath("Dir/Stone.rasset").View()) &&
          !FileExists(scene.ContentPath("Folder/Stone.rasset").View()));

    // 복제 → undo(사본을 휴지통으로) → redo(같은 id로 되살림).
    REQUIRE(session.Duplicate("/Game/Base", report));
    const AssetId copy = report.id;
    CHECK(report.recorded && report.path.View() == "/Game/Base1");
    top = history.PeekUndo();
    REQUIRE(top != nullptr);
    CHECK(StepOf(top).kind == AssetOperationKind::Duplicate &&
          StepOf(top).before.View() == "/Game/Base" && StepOf(top).after.View() == "/Game/Base1" &&
          StepOf(top).id == copy);
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Base1") == nullptr &&
          !FileExists(scene.ContentPath("Base1.rasset").View()));
    const AssetOperationRecord* redo = history.PeekRedo();
    REQUIRE(redo != nullptr);
    CHECK(StepOf(redo).kind == AssetOperationKind::Duplicate && !StepOf(redo).trashFile.IsEmpty() &&
          FileExists(StepOf(redo).trashFile.View()));
    REQUIRE(session.Redo(report));
    CHECK(report.path.View() == "/Game/Base1" && report.id == copy &&
          scene.Entry("/Game/Base1") != nullptr && StepOf(history.PeekUndo()).trashFile.IsEmpty());

    // 삭제 → undo(휴지통에서 되살림) → redo(새 휴지통 파일).
    REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::Normal, report));
    CHECK(report.recorded);
    top = history.PeekUndo();
    REQUIRE(top != nullptr);
    CHECK(StepOf(top).kind == AssetOperationKind::Delete &&
          StepOf(top).before.View() == "/Game/Villain" && StepOf(top).after.IsEmpty() &&
          StepOf(top).id == FixedId(VillainId) && FileExists(StepOf(top).trashFile.View()));
    String trash(env.allocator);
    REQUIRE(trash.TryAssign(StepOf(top).trashFile.View()));
    REQUIRE(session.Undo(report));
    CHECK(report.path.View() == "/Game/Villain" && report.id == FixedId(VillainId) &&
          scene.Entry("/Game/Villain") != nullptr && !FileExists(trash.View()) &&
          StepOf(history.PeekRedo()).trashFile.IsEmpty());
    REQUIRE(session.Redo(report));
    CHECK(scene.Entry("/Game/Villain") == nullptr &&
          FileExists(StepOf(history.PeekUndo()).trashFile.View()));

    // 끝까지 되돌리면 할 것이 없다.
    while (history.CanUndo()) {
        REQUIRE(session.Undo(report));
    }

    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::NotFound);
    CHECK(scene.Entry("/Game/Leaf") != nullptr && scene.Entry("/Game/Villain") != nullptr &&
          scene.Entry("/Game/Base1") == nullptr);
}

TEST(AssetOperationHistory_TrashLifetime) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HistoryScene fixture(env, "history-trash", "history-trash-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);

    // redo의 복제 항목은 사본을 휴지통에 쥔다 — 새 기록이 redo를 비우며 그 파일을 지운다.
    REQUIRE(session.Duplicate("/Game/Base", report));
    REQUIRE(session.Undo(report));
    String copyTrash(env.allocator);
    REQUIRE(copyTrash.TryAssign(StepOf(history.PeekRedo()).trashFile.View()));
    CHECK(FileExists(copyTrash.View()));
    REQUIRE(session.Rename("/Game/Leaf", "Stone", report));
    CHECK(!history.CanRedo() && !FileExists(copyTrash.View()));

    // 상한을 넘으면 가장 오래된 삭제 항목을 밀어내며 그 휴지통 파일을 지운다.
    REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::Normal, report));
    String villainTrash(env.allocator);
    REQUIRE(villainTrash.TryAssign(report.trashFile.View()));
    const usize kept = history.UndoCount();
    for (usize at = 0; at + kept < AssetOperationHistoryLimit; ++at) {
        REQUIRE(at % 2 == 0 ? session.Rename("/Game/Stone", "Leaf", report)
                            : session.Rename("/Game/Leaf", "Stone", report));
    }

    CHECK(history.UndoCount() == AssetOperationHistoryLimit && FileExists(villainTrash.View()));
    // 다음 기록 하나가 맨 아래 Rename을, 그다음이 삭제 항목을 밀어낸다.
    const bool atLeaf = scene.Entry("/Game/Leaf") != nullptr;
    REQUIRE(
        session.Rename(atLeaf ? "/Game/Leaf" : "/Game/Stone", atLeaf ? "Stone" : "Leaf", report));
    CHECK(FileExists(villainTrash.View()));
    REQUIRE(
        session.Rename(atLeaf ? "/Game/Stone" : "/Game/Leaf", atLeaf ? "Leaf" : "Stone", report));
    CHECK(history.UndoCount() == AssetOperationHistoryLimit && !FileExists(villainTrash.View()));

    // 휴지통 파일이 없는 삭제(저장하지 않은 새 패키지)는 기록하지 않는다.
    auto fresh = ParseLogicalPath(env.allocator, "/Game/Fresh");
    REQUIRE(fresh);
    REQUIRE(session.Packages().Create(fresh.Value(), GeneratedType<EditableAsset>::Id(),
                                      FixedId(FreshId)));
    const usize before = history.UndoCount();
    REQUIRE(session.Delete("/Game/Fresh", AssetDeleteMode::DiscardChanges, report));
    CHECK(!report.recorded && report.trashFile.IsEmpty() && history.UndoCount() == before);

    // Close가 기록을 비운다.
    session.Close();
    CHECK(!history.CanUndo() && !history.CanRedo());
}

TEST(AssetOperationHistory_FailedUndoStays) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HistoryScene fixture(env, "history-failed", "history-failed-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    EditorPackageSet& set = session.Packages();
    AssetOperationReport report(env.allocator);

    // 사본이 열린 채 dirty면 복제 undo(Normal 휴지통 삭제)가 실패하고 항목은 제자리다.
    REQUIRE(session.Duplicate("/Game/Base", report));
    const AssetId copy = report.id;
    REQUIRE(set.Open(copy));
    REQUIRE(set.MarkDirty(copy));
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::Busy && report.unsavedEdits);
    CHECK(history.UndoCount() == 1 && history.RedoCount() == 0 &&
          StepOf(history.PeekUndo()).kind == AssetOperationKind::Duplicate &&
          scene.Entry("/Game/Base1") != nullptr);
    // 편집을 버리는 mode로 다시 하면 된다.
    REQUIRE(session.Undo(report, AssetDeleteMode::DiscardChanges));
    CHECK(report.discardedEdits && set.Find(copy) == nullptr);
    CHECK(scene.Entry("/Game/Base1") == nullptr && history.RedoCount() == 1);
    REQUIRE(session.Redo(report));

    // 되살릴 자리를 다른 에셋이 차지하면 삭제 undo가 실패하고 항목·휴지통 파일은 그대로다.
    REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::Normal, report));
    String trash(env.allocator);
    REQUIRE(trash.TryAssign(report.trashFile.View()));
    REQUIRE(scene.CreateSaved("/Game/Villain", BlockerId));
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::AlreadyExists);
    CHECK(StepOf(history.PeekUndo()).kind == AssetOperationKind::Delete &&
          StepOf(history.PeekUndo()).trashFile.View() == trash.View() && FileExists(trash.View()) &&
          !report.droppedRecord);
}

TEST(AssetOperationHistory_Groups) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HistoryScene fixture(env, "history-groups", "history-groups-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    EditorPackageSet& set = session.Packages();
    AssetOperationReport report(env.allocator);

    // 묶음 하나가 기록 하나다(겹친 묶음은 가장 바깥이 끝날 때). 열린 동안 Undo는 NotReady다.
    {
        auto outer = session.BeginGroup();
        REQUIRE(outer);
        REQUIRE(session.Duplicate("/Game/Base", report));
        CHECK(report.recorded && history.UndoCount() == 0);
        {
            auto inner = session.BeginGroup();
            REQUIRE(inner && session.GroupDepth() == 2);
            REQUIRE(session.Duplicate("/Game/Derived", report));
            REQUIRE(session.Duplicate("/Game/Leaf", report));
        }

        CHECK(history.UndoCount() == 0 && ErrorOf(session.Undo(report)) == ErrorCode::NotReady);
    }

    CHECK(session.GroupDepth() == 0 && history.UndoCount() == 1);
    const AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 3 && top->applied == 3);
    CHECK(StepOf(top, 0).after.View() == "/Game/Base1" &&
          StepOf(top, 1).after.View() == "/Game/Derived1" &&
          StepOf(top, 2).after.View() == "/Game/Leaf1");
    // undo는 거꾸로 — 보고는 마지막으로 다룬 첫 단계다.
    REQUIRE(session.Undo(report));
    CHECK(report.path.View() == "/Game/Base1" && scene.Entry("/Game/Base1") == nullptr &&
          scene.Entry("/Game/Derived1") == nullptr && scene.Entry("/Game/Leaf1") == nullptr);
    const AssetOperationRecord* redo = history.PeekRedo();
    REQUIRE(redo != nullptr && redo->applied == 0 && history.RedoCount() == 1);
    CHECK(!StepOf(redo, 0).trashFile.IsEmpty() && !StepOf(redo, 2).trashFile.IsEmpty());
    REQUIRE(session.Redo(report));
    CHECK(report.path.View() == "/Game/Leaf1" && scene.Entry("/Game/Base1") != nullptr &&
          scene.Entry("/Game/Leaf1") != nullptr && history.PeekUndo()->applied == 3);

    // 중간에 실패해 멈춘 동작은 성공한 단계만 기록 하나로 남는다.
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Rename("/Game/Leaf1", "Pebble", report));
        CHECK(!session.Rename("/Game/Leaf1", "Other", report));
    }

    REQUIRE(history.UndoCount() == 2 && history.PeekUndo()->steps.Size() == 1);
    REQUIRE(session.Undo(report));
    REQUIRE(scene.Entry("/Game/Leaf1") != nullptr);

    // 중간에 실패한 undo: 뒤 단계(Derived1)는 되돌리고 앞 단계(열린 dirty Base1)에서 멈춘다.
    const AssetId baseCopy = scene.Entry("/Game/Base1")->id;
    REQUIRE(set.Open(baseCopy) && set.MarkDirty(baseCopy));
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::Busy && !report.droppedRecord);
    top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 3 && top->applied == 1);
    CHECK(history.PeekRedo() == top && scene.Entry("/Game/Base1") != nullptr &&
          scene.Entry("/Game/Derived1") == nullptr && scene.Entry("/Game/Leaf1") == nullptr);
    // 다시 하면 남은 단계부터 — mode로 편집을 버린다.
    REQUIRE(session.Undo(report, AssetDeleteMode::DiscardChanges));
    CHECK(scene.Entry("/Game/Base1") == nullptr && history.PeekRedo()->applied == 0);
    REQUIRE(session.Redo(report));

    // 새 기록은 중간 실패 기록의 되돌린 뒤쪽 단계를 버린다(그 휴지통 파일을 지움).
    REQUIRE(set.Open(baseCopy) && set.MarkDirty(baseCopy));
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::Busy);
    String leafTrash(env.allocator);
    REQUIRE(leafTrash.TryAssign(StepOf(history.PeekUndo(), 2).trashFile.View()));
    CHECK(FileExists(leafTrash.View()));
    REQUIRE(set.Close(baseCopy));
    const usize undoCount = history.UndoCount();
    REQUIRE(session.Rename("/Game/Leaf", "Stone", report));
    CHECK(!history.CanRedo() && history.UndoCount() == undoCount + 1 &&
          !FileExists(leafTrash.View()));
    REQUIRE(session.Undo(report));
    top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 1 && top->applied == 1);
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Base1") == nullptr);

    // 상한보다 큰 묶음도 기록 하나다(상한은 기록 수로 센다).
    const usize steps = AssetOperationHistoryLimit + 1;
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        for (usize at = 0; at < steps; ++at) {
            REQUIRE(at % 2 == 0 ? session.Rename("/Game/Leaf", "Stone", report)
                                : session.Rename("/Game/Stone", "Leaf", report));
        }
    }

    REQUIRE(history.PeekUndo() != nullptr && history.PeekUndo()->steps.Size() == steps);
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Leaf") != nullptr && scene.Entry("/Game/Stone") == nullptr);
}

TEST(AssetOperationHistory_PeersAndStale) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HistoryScene fixture(env, "history-peers", "history-peers-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);

    // Villain이 Hero를 참조한다 — peers 없이는 Hero를 먼저 지울 수 없고, 참조자가 peers에 없어도
    // 그대로다.
    const AssetId leafId = FixedId(LeafId);
    CHECK(!session.Delete("/Game/Hero", AssetDeleteMode::Normal, report,
                          Span<const AssetId>(&leafId, 1)) &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy);
    const AssetId peers[] = {FixedId(HeroId), FixedId(VillainId)};
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Delete("/Game/Hero", AssetDeleteMode::Normal, report,
                               Span<const AssetId>(peers)));
        REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::Normal, report,
                               Span<const AssetId>(peers)));
    }

    REQUIRE(history.PeekUndo() != nullptr && history.PeekUndo()->steps.Size() == 2);
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Hero") != nullptr && scene.Entry("/Game/Villain") != nullptr);
    // redo도 같은 기록의 삭제 단계 id를 peers로 쓴다(Hero를 먼저 지운다).
    REQUIRE(session.Redo(report));
    CHECK(scene.Entry("/Game/Hero") == nullptr && scene.Entry("/Game/Villain") == nullptr);
    REQUIRE(session.Undo(report));

    // 휴지통 파일이 사라진 삭제 기록은 버린다(영구 실패).
    REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::Normal, report));
    String trash(env.allocator);
    REQUIRE(trash.TryAssign(report.trashFile.View()));
    REQUIRE(platform::PhysicalFileSystem().Delete(trash.View().Data(), trash.View().ByteCount()));
    const usize undoCount = history.UndoCount();
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::NotFound && report.staleRecord &&
          report.droppedStep && report.droppedRecord && history.UndoCount() == undoCount - 1);

    // 손댈 경로의 에셋이 기록과 다르면(그 사이 바깥에서 지우고 다른 에셋을 만듦) 하지 않고 버린다.
    REQUIRE(session.Rename("/Game/Leaf", "Stone", report));
    const String stoneFile = scene.ContentPath("Stone.rasset");
    REQUIRE(platform::PhysicalFileSystem().Delete(stoneFile.View().Data(),
                                                  stoneFile.View().ByteCount()));
    REQUIRE(scene.gameSource.Push(platform::DirectoryChangeKind::Removed, "Stone.rasset"));
    session.Tick();
    REQUIRE(scene.Entry("/Game/Stone") == nullptr);
    REQUIRE(scene.CreateSaved("/Game/Stone", BlockerId));
    const usize beforeStale = history.UndoCount();
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::StaleHandle && report.staleRecord &&
          report.droppedStep && report.droppedRecord && report.id == FixedId(BlockerId) &&
          history.UndoCount() == beforeStale - 1);
    CHECK(scene.Entry("/Game/Stone") != nullptr && scene.Entry("/Game/Leaf") == nullptr);
}

TEST(AssetOperationHistory_PartialAndPermanent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HistoryScene fixture(env, "history-partial", "history-partial-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    const AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);

    // 묶음 중간 영구 실패: 뒤 단계(Villain)의 휴지통 파일이 없으면 그 단계만 빠지고, 앞
    // 단계(Leaf)의 휴지통 파일과 기록은 남아 계속 되돌릴 수 있다.
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Delete("/Game/Leaf", AssetDeleteMode::Normal, report));
        REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::Normal, report));
    }

    String leafTrash(env.allocator);
    String villainTrash(env.allocator);
    REQUIRE(leafTrash.TryAssign(StepOf(history.PeekUndo(), 0).trashFile.View()));
    REQUIRE(villainTrash.TryAssign(StepOf(history.PeekUndo(), 1).trashFile.View()));
    REQUIRE(platform::PhysicalFileSystem().Delete(villainTrash.View().Data(),
                                                  villainTrash.View().ByteCount()));
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::NotFound && report.staleRecord &&
          report.droppedStep && !report.droppedRecord && report.path.View() == "/Game/Villain");
    const AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 1 && top->applied == 1);
    CHECK(FileExists(leafTrash.View()));
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Leaf") != nullptr && history.RedoCount() == 1);

    // redo 중간 실패(되살릴 자리 점유 — 영구 실패 아님)는 기록을 redo 목록에 남긴다. 새 기록은 그
    // 기록의 다시 한 앞쪽만 undo 기록으로 옮기고 뒤쪽 단계의 휴지통 파일을 지운다.
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Duplicate("/Game/Base", report));
        REQUIRE(session.Duplicate("/Game/Derived", report));
    }

    REQUIRE(session.Undo(report));
    const AssetOperationRecord* redo = history.PeekRedo();
    REQUIRE(redo != nullptr && redo->steps.Size() == 2 && redo->applied == 0);
    String derivedTrash(env.allocator);
    REQUIRE(derivedTrash.TryAssign(StepOf(redo, 1).trashFile.View()));
    REQUIRE(scene.CreateSaved("/Game/Derived1", BlockerId));
    CHECK(ErrorOf(session.Redo(report)) == ErrorCode::AlreadyExists && !report.droppedStep);
    redo = history.PeekRedo();
    REQUIRE(redo != nullptr && redo->applied == 1 && history.PeekUndo() == redo);
    CHECK(scene.Entry("/Game/Base1") != nullptr && FileExists(derivedTrash.View()));
    const usize undoCount = history.UndoCount();
    REQUIRE(session.Rename("/Game/Leaf", "Stone", report));
    CHECK(!history.CanRedo() && history.UndoCount() == undoCount + 2 &&
          !FileExists(derivedTrash.View()));
    REQUIRE(session.Undo(report));
    top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 1 && top->applied == 1 &&
            StepOf(top).after.View() == "/Game/Base1");
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Base1") == nullptr);

    // 첫 단계에서 영구 실패해도 나머지가 모두 되돌려졌으면 기록은 바로 redo 목록으로 간다(다음
    // Ctrl+Z가 할 일 없이 옮기기만 하지 않는다).
    REQUIRE(session.Duplicate("/Game/Leaf", report) && report.path.View() == "/Game/Leaf1");
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Delete("/Game/Leaf", AssetDeleteMode::Normal, report));
        REQUIRE(session.Delete("/Game/Leaf1", AssetDeleteMode::Normal, report));
    }

    String firstTrash(env.allocator);
    REQUIRE(firstTrash.TryAssign(StepOf(history.PeekUndo(), 0).trashFile.View()));
    REQUIRE(platform::PhysicalFileSystem().Delete(firstTrash.View().Data(),
                                                  firstTrash.View().ByteCount()));
    const usize before = history.UndoCount();
    CHECK(ErrorOf(session.Undo(report)) == ErrorCode::NotFound && report.droppedStep &&
          !report.droppedRecord);
    CHECK(scene.Entry("/Game/Leaf1") != nullptr && history.UndoCount() == before - 1 &&
          history.RedoCount() == 1 && history.PeekRedo()->steps.Size() == 1 &&
          history.PeekRedo()->applied == 0);
}

} // namespace asset_operation_history_tests_file

#endif
