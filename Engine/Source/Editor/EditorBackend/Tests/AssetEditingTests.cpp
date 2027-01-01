#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 에셋 편집 시험이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.4절·19.5절·19.10절 ST4e2a·
// ST4e2b — Reload·끌기 취소·공유 Registry Busy는 파일 끝):
// 실제 EditorPackageSet과 시험 에셋으로 명령 편집 → dirty → 저장 → 깨끗 → undo → dirty, override
// 기록, 끌기 중 저장·닫기 Busy, 문서 닫기의 선택 단계 떼기(효과 없는 기록 빼기·장벽 보정), 직접
// set.Close 뒤 기록부·문서 정리와 열린 Transaction의 닫기 거부, 에셋 문서 사이 revision 격리, 같은
// 패키지 문서 하나, 레벨 패키지·읽기 전용 거부.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_editing_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using asset_fixture::EditableAsset;
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::AssetEditingListener;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::SelectionMode;
using editor::TransactionHistory;
using editor::TransactionScope;

namespace {

constexpr uint64 HeroEditId = 2950;
constexpr uint64 OtherEditId = 2951;
constexpr uint64 LevelEditId = 2952;
constexpr uint64 BulkEditId = 2953;
constexpr int32 EditedLevel = 5;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

CommandIssue RejectedIssue(const CommandResult& result) noexcept {
    return result.status == CommandStatus::Rejected ? result.issue : CommandIssue::None;
}

FieldValue Int32Value(Allocator& allocator, int32 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

// 문서 닫기 통지를 센다.
class ClosingCounter final : public AssetEditingListener {
public:
    void OnDocumentClosing(AssetDocument& document) noexcept override {
        ++count;
        last = document.GetAssetId();
    }

    uint32 count = 0;
    AssetId last{};
};

// 닫기 통지 안에서 다른 문서·패키지 연산을 부른다(Busy여야 한다).
class ReentrantListener final : public AssetEditingListener {
public:
    void OnDocumentClosing(AssetDocument& document) noexcept override {
        (void)document;
        if (editing == nullptr || other == nullptr) {
            return;
        }

        auto closed = editing->CloseDocument(*other);
        closeError = closed ? ErrorCode::None : closed.Error();
        auto opened = editing->OpenDocument(other->GetAssetId());
        openError = opened ? ErrorCode::None : opened.Error();
        auto packaged = editing->ClosePackage(other->GetAssetId(), true);
        packageError = packaged ? ErrorCode::None : packaged.Error();
    }

    AssetEditing* editing = nullptr;
    AssetDocument* other = nullptr;
    ErrorCode closeError = ErrorCode::None;
    ErrorCode openError = ErrorCode::None;
    ErrorCode packageError = ErrorCode::None;
};

// 닫기 통지 안에서 자신과 다음 구독자를 푼다.
class LeavingListener final : public AssetEditingListener {
public:
    void OnDocumentClosing(AssetDocument& document) noexcept override {
        (void)document;
        ++count;
        editing->RemoveListener(*this);
        editing->RemoveListener(*next);
    }

    AssetEditing* editing = nullptr;
    AssetEditingListener* next = nullptr;
    uint32 count = 0;
};

// level을 InteractiveEdit로 쓴다.
struct LevelWrite {
    Allocator& allocator;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    PropertyPath path;
    int32 value = 0;
};

EditWrite WriteLevel(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<LevelWrite*>(user);
    if (auto written = PathWrite(write.registry, write.access, object, write.path,
                                 Int32Value(write.allocator, write.value));
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

// 편집 장면이다: 디스크 임시 루트(잠금), 메모리 Content, 빈 hook 표로 연 집합, 저장한 EditableAsset
// 패키지 둘(Hero·Other), 문서 표·명령, 시작한 AssetEditing.
struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), root("asset-editing"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), documents(env.allocator),
          commands(env.allocator, documents), preSave(env.allocator) {
    }

    // 타입 등록(레벨 — 거부 시험)·집합·패키지·편집 기반을 만든다. sources가 있으면 시험 원본
    // 패키지 파일(Base·Derived·Hero·Villain·Leaf — 참조가 있다)도 둔다.
    bool Start(AssetEnv& env, const Sources* sources = nullptr,
               editor::TransactionLimits limits = {}) noexcept {
        if (sources != nullptr &&
            (!project.files.AddFile("Base.rasset", sources->base.View()) ||
             !project.files.AddFile("Derived.rasset", sources->derived.View()) ||
             !project.files.AddFile("Hero.rasset", sources->hero.View()) ||
             !project.files.AddFile("Villain.rasset", sources->villain.View()) ||
             !project.files.AddFile("Leaf.rasset", sources->leaf.View()))) {
            return false;
        }

        if (!project.ready || !project.files.Ready() || !project.Rebuild() || !root.made ||
            !RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules)) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(made.Value());
        if (!CreateSaved(env, "/Game/Edit/Hero", HeroEditId) ||
            !CreateSaved(env, "/Game/Edit/Other", OtherEditId)) {
            return false;
        }

        auto editingMade = UniquePtr<AssetEditing>::TryMake(allocator, allocator, *set, documents,
                                                            limits, &preSave);
        if (!editingMade) {
            return false;
        }

        editing = Move(editingMade.Value());
        return static_cast<bool>(editing->Start());
    }

    bool CreateSaved(AssetEnv& env, StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        return path && set->Create(path.Value(), GeneratedType<EditableAsset>::Id(), FixedId(id)) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{});
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    const EditorPackageInfo& Info(uint64 id) noexcept {
        return *set->Find(FixedId(id));
    }

    AssetDocument* Open(uint64 id) noexcept {
        auto opened = editing->OpenDocument(FixedId(id));
        return opened ? opened.Value() : nullptr;
    }

    ObjectHandle Representative(uint64 id) noexcept {
        return RepresentativeOf(*set, id);
    }

    int32 Level(uint64 id) noexcept {
        int32 value = -1;
        (void)WithBorrow<EditableAsset>(set->Registry(), Representative(id),
                                        [&](EditableAsset& asset) noexcept {
                                            value = asset.level;
                                            return true;
                                        });
        return value;
    }

    bool LevelPath(uint64 id, PropertyPathBuffer& out) noexcept {
        return ParsePropertyPath(set->Registry(), set->Access(), Representative(id), "level", out)
            .IsOk();
    }

    CommandHeader Header(const AssetDocument& document, uint64 transaction = 0) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document.Id();
        header.expectedRevision = AnyRevision;
        header.transactionId = transaction;
        return header;
    }

    // id의 대표 에셋 level을 명령으로 value로 쓴다.
    CommandResult SetLevel(AssetDocument& document, uint64 id, int32 value,
                           uint64 transaction = 0) noexcept {
        PropertyPathBuffer path;
        if (!LevelPath(id, path)) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        const ObjectHandle targets[] = {Representative(id)};
        return commands.SetProperty(Header(document, transaction), targets, path.View(),
                                    Int32Value(allocator, value));
    }

    CommandResult Select(AssetDocument& document, uint64 id, uint64 transaction = 0) noexcept {
        const ObjectHandle pick[] = {Representative(id)};
        return commands.Select(Header(document, transaction), {SelectionMode::Replace, pick});
    }

    Allocator& allocator;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    EditDocuments documents;
    EditCommands commands;
    // 저장 전 hook 표다(비면 hook 없음 — 편집 기반보다 오래 산다).
    editor::AssetPreSaveHooks preSave;
    // 집합보다 먼저 부순다(멤버 역순).
    UniquePtr<AssetEditing> editing;
    uint64 requests = 0;
};

} // namespace

// 명령 편집이 패키지를 dirty로 두고 저장이 지운다. 저장 뒤 undo는 저장 수가 바뀌어 dirty다(fence —
// 19.3절). 확정 편집의 경로는 override로 남는다. 다른 에셋 문서의 revision은 오르지 않는다.
TEST(AssetEditing_EditSaveUndoDirty) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroEditId);
    AssetDocument* other = scene.Open(OtherEditId);
    REQUIRE(hero != nullptr && other != nullptr);
    CHECK(scene.editing->DocumentCount() == 2 && scene.documents.Count() == 2);
    CHECK(hero->TargetScope(scene.Representative(HeroEditId)) == EditScope::Archetype);
    CHECK(hero->Contains(scene.Representative(HeroEditId)) &&
          !hero->Contains(scene.Representative(OtherEditId)));
    CHECK(!scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == 1);
    const uint64 heroStart = hero->Revision();
    const uint64 otherStart = other->Revision();

    REQUIRE(scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    CHECK(scene.Level(HeroEditId) == EditedLevel);
    CHECK(scene.Info(HeroEditId).dirty && !scene.Info(OtherEditId).dirty);
    CHECK(hero->Revision() > heroStart && other->Revision() == otherStart);
    CHECK(scene.History().UndoCount() == 1);
    const OverrideSet* overrides = scene.set->FindOverrides(scene.Representative(HeroEditId));
    REQUIRE(overrides != nullptr);
    PropertyPathBuffer path;
    REQUIRE(scene.LevelPath(HeroEditId, path));
    CHECK(overrides->Contains(path.View().steps));

    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(!scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == 2);
    CHECK(scene.History().UndoCount() == 1);

    // 저장 뒤 undo는 디스크와 다르다.
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    CHECK(scene.Level(HeroEditId) == 0 && scene.Info(HeroEditId).dirty);
    CHECK(other->Revision() == otherStart);

    // undo 뒤 저장하고 redo하면 다시 dirty다. 저장 없이 undo하면 기록 때처럼 깨끗하다.
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    REQUIRE(scene.commands.Redo(scene.Header(*hero)).IsSuccess());
    CHECK(scene.Level(HeroEditId) == EditedLevel && scene.Info(HeroEditId).dirty);
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    REQUIRE(scene.SetLevel(*other, OtherEditId, EditedLevel).IsSuccess());
    CHECK(scene.Info(OtherEditId).dirty && !scene.Info(HeroEditId).dirty);
    REQUIRE(scene.commands.Undo(scene.Header(*other)).IsSuccess());
    CHECK(!scene.Info(OtherEditId).dirty && scene.Level(OtherEditId) == 0);
}

// 끌기 중(열린 Transaction·문서 끌기)에는 저장·문서 닫기·패키지 닫기·집합 직접 닫기가 Busy이고
// 아무것도 바꾸지 않는다. 끌기를 끝내면 된다.
TEST(AssetEditing_BusyDuringDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    PropertyPathBuffer path;
    REQUIRE(scene.LevelPath(HeroEditId, path));
    const ObjectHandle targets[] = {scene.Representative(HeroEditId)};
    auto begun = scene.commands.BeginInteractive(scene.Header(*hero), targets, path.View());
    REQUIRE(begun.IsSuccess());
    CommandHeader drag = scene.Header(*hero, begun.transactionId);
    REQUIRE(scene.commands.UpdateInteractive(drag, Int32Value(scene.allocator, 9)).IsSuccess());
    CHECK(hero->OpenDrags() == 1);

    CHECK(ErrorOf(scene.editing->Save(FixedId(HeroEditId), scene.lock)) == ErrorCode::Busy);
    CHECK(scene.Info(HeroEditId).saves == 1 && scene.Info(HeroEditId).dirty);
    CHECK(ErrorOf(scene.editing->CloseDocument(*hero)) == ErrorCode::Busy);
    CHECK(ErrorOf(scene.editing->ClosePackage(FixedId(HeroEditId), true)) == ErrorCode::Busy);
    CHECK(ErrorOf(scene.set->Close(FixedId(HeroEditId))) == ErrorCode::Busy);
    CHECK(scene.set->Find(FixedId(HeroEditId)) != nullptr && scene.editing->DocumentCount() == 1);
    // 다른 패키지 저장도 열린 Transaction 동안은 Busy다(그 Registry의 기록부가 쉬지 않는다).
    CHECK(ErrorOf(scene.editing->Save(FixedId(OtherEditId), scene.lock)) == ErrorCode::Busy);

    // 끌기 Commit은 확정 편집이라 override·기록이 남는다.
    REQUIRE(scene.commands.CommitInteractive(drag, Int32Value(scene.allocator, 9)).IsSuccess());
    CHECK(hero->OpenDrags() == 0 && scene.Level(HeroEditId) == 9);
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(!scene.Info(HeroEditId).dirty);
    REQUIRE(scene.editing->CloseDocument(*hero));
    CHECK(scene.editing->DocumentCount() == 0 && scene.documents.Count() == 0);
    CHECK(scene.History().UndoCount() == 2);
}

// 먼저 저장할 패키지가 있는 저장(Docs/Design/MeshEditor 10.10절 5): 집합의 저장은 Busy로 거부하고,
// AssetEditing::Save가 그것부터 저장해 alsoSaved로 준다. 앞선 저장이 실패하면 거기서 멈추고 순서가
// 남는다. 앞선 패키지가 깨끗하면 함께 저장하지 않는다.
TEST(AssetEditing_SavesPendingPackagesFirst) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroEditId);
    AssetDocument* other = scene.Open(OtherEditId);
    REQUIRE(hero != nullptr && other != nullptr);
    const auto edit = [&](int32 value) noexcept {
        EditorImportState state(env.allocator);
        return scene.SetLevel(*hero, HeroEditId, value).IsSuccess() &&
               scene.SetLevel(*other, OtherEditId, value).IsSuccess() &&
               scene.set->CopyImportState(FixedId(HeroEditId), state) &&
               state.saveFirst.TryPushBack(FixedId(OtherEditId)) &&
               scene.set->SetImportState(FixedId(HeroEditId), Move(state));
    };
    REQUIRE(edit(EditedLevel));
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.set->Save(FixedId(HeroEditId), scene.lock, EditorSaveOptions{}, nullptr,
                                  &failure)) == ErrorCode::Busy);
    CHECK(failure.related == FixedId(OtherEditId));

    Array<AssetId> also(env.allocator);
    scene.project.files.faults.replace = asset_database_test::MemoryError;
    CHECK(ErrorOf(scene.editing->Save(FixedId(HeroEditId), scene.lock, EditorSaveOptions{}, nullptr,
                                      nullptr, &also)) != ErrorCode::None);
    scene.project.files.faults.replace = platform::FileStatus{};
    CHECK(also.IsEmpty() && scene.Info(OtherEditId).saves == 1);
    CHECK(scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == 1);
    CHECK(scene.Info(HeroEditId).saveFirst.Size() == 1);

    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock, EditorSaveOptions{}, nullptr,
                                nullptr, &also));
    CHECK(also.Size() == 1 && also[0] == FixedId(OtherEditId));
    CHECK(!scene.Info(HeroEditId).dirty && !scene.Info(OtherEditId).dirty);
    CHECK(scene.Info(HeroEditId).saves == 2 && scene.Info(OtherEditId).saves == 2);
    CHECK(scene.Info(HeroEditId).saveFirst.IsEmpty());

    REQUIRE(edit(EditedLevel + 1));
    REQUIRE(scene.editing->Save(FixedId(OtherEditId), scene.lock));
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock, EditorSaveOptions{}, nullptr,
                                nullptr, &also));
    CHECK(also.IsEmpty() && scene.Info(OtherEditId).saves == 3);

    // 서로 먼저 저장하라고 가리켜도 어느 쪽에서 시작하든 둘 다 저장된다.
    const auto pointBack = [&]() noexcept {
        EditorImportState state(env.allocator);
        return scene.set->CopyImportState(FixedId(OtherEditId), state) &&
               state.saveFirst.TryPushBack(FixedId(HeroEditId)) &&
               scene.set->SetImportState(FixedId(OtherEditId), Move(state));
    };
    const uint64 starts[] = {HeroEditId, OtherEditId};
    int32 level = EditedLevel + 2;
    for (uint64 start : starts) {
        REQUIRE(edit(level++) && pointBack());
        REQUIRE(scene.editing->Save(FixedId(start), scene.lock, EditorSaveOptions{}, nullptr,
                                    nullptr, &also));
        CHECK(also.Size() == 1 && !scene.Info(HeroEditId).dirty && !scene.Info(OtherEditId).dirty);
        CHECK(scene.Info(HeroEditId).saveFirst.IsEmpty() &&
              scene.Info(OtherEditId).saveFirst.IsEmpty());
    }

    // 먼저 저장할 문서가 끌기 중이면 아무것도 저장하지 않는다.
    REQUIRE(edit(level));
    PropertyPathBuffer path;
    REQUIRE(scene.LevelPath(OtherEditId, path));
    const ObjectHandle targets[] = {scene.Representative(OtherEditId)};
    auto begun = scene.commands.BeginInteractive(scene.Header(*other), targets, path.View());
    REQUIRE(begun.IsSuccess());
    const uint64 saves = scene.Info(HeroEditId).saves;
    CHECK(ErrorOf(scene.editing->Save(FixedId(HeroEditId), scene.lock, EditorSaveOptions{}, nullptr,
                                      nullptr, &also)) == ErrorCode::Busy);
    CHECK(also.IsEmpty() && scene.Info(HeroEditId).saves == saves && scene.Info(OtherEditId).dirty);
    REQUIRE(scene.commands.CancelDocumentDrags(other->Id()));
}

// 문서 닫기는 그 문서의 선택 단계를 뗀다: 선택만 있던 기록(되돌린 것 포함)은 빠지고 장벽은
// 내려간다. 내용 단계가 함께 든 기록은 남아 undo된다(뗀 선택은 바꾸지 않는다).
TEST(AssetEditing_CloseDocumentDetachesSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroEditId);
    AssetDocument* other = scene.Open(OtherEditId);
    REQUIRE(hero != nullptr && other != nullptr);
    TransactionHistory& history = scene.History();

    // 선택만(1), 장벽, 선택 + 다른 문서 편집(2), 선택만 되돌림(redo 목록 3).
    REQUIRE(scene.Select(*hero, HeroEditId).IsSuccess());
    REQUIRE(history.PushUndoBarrier());
    auto begun = scene.commands.BeginTransaction(scene.Header(*hero), "Mixed");
    REQUIRE(begun.IsSuccess());
    REQUIRE(
        scene.commands.Select(scene.Header(*hero, begun.transactionId), {SelectionMode::Clear, {}})
            .IsSuccess());
    REQUIRE(scene.SetLevel(*other, OtherEditId, EditedLevel, begun.transactionId).IsSuccess());
    REQUIRE(scene.commands.EndTransaction(scene.Header(*hero, begun.transactionId)).IsSuccess());
    REQUIRE(scene.Select(*hero, HeroEditId).IsSuccess());
    REQUIRE(history.Undo());
    CHECK(history.UndoCount() == 2 && history.RedoCount() == 1);

    REQUIRE(scene.editing->CloseDocument(*hero));
    CHECK(history.UndoCount() == 1 && history.RedoCount() == 0);
    CHECK(StringView(history.NextUndoTitle()) == "Mixed");

    // 섞인 기록은 undo된다(장벽은 빠진 선택 기록만큼 내려가 그 기록을 막지 않는다).
    REQUIRE(history.Undo());
    CHECK(scene.Level(OtherEditId) == 0 && history.UndoCount() == 0);
    CHECK(ErrorOf(history.Undo()) != ErrorCode::None);
    REQUIRE(history.Redo());
    CHECK(scene.Level(OtherEditId) == EditedLevel);
    CHECK(other->Selection().Count() == 0);
}

// 집합을 직접 닫으면(guard) 기록부가 비고 그 패키지 문서가 닫힌다. 열린 Transaction 동안은 아무것도
// 닫지 않는다. ClosePackage는 dirty면 discard가 필요하다.
TEST(AssetEditing_CloseCleansHistoryAndDocuments) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    ClosingCounter closing;
    REQUIRE(scene.editing->AddListener(closing));
    CHECK(ErrorOf(scene.editing->AddListener(closing)) == ErrorCode::InvalidArgument);
    AssetDocument* hero = scene.Open(HeroEditId);
    AssetDocument* other = scene.Open(OtherEditId);
    REQUIRE(hero != nullptr && other != nullptr);
    REQUIRE(scene.SetLevel(*other, OtherEditId, EditedLevel).IsSuccess());
    TransactionHistory& history = scene.History();
    {
        TransactionScope scope(history, "Open");
        CHECK(ErrorOf(scene.set->Close(FixedId(HeroEditId))) == ErrorCode::Busy);
        const AssetId none[] = {FixedId(LevelEditId)};
        CHECK(ErrorOf(scene.set->CloseOpened(none)) == ErrorCode::Busy);
    }

    CHECK(scene.set->Count() == 2 && scene.editing->DocumentCount() == 2 && closing.count == 0);

    // 직접 닫기: 다른 패키지의 기록도 지운다(Reset — 닫힌 객체를 고정할 수 있다). 닫기 통지 안의
    // 문서·패키지 연산은 Busy다.
    ReentrantListener reentrant;
    reentrant.editing = scene.editing.Get();
    reentrant.other = other;
    REQUIRE(scene.editing->AddListener(reentrant));
    REQUIRE(scene.set->Close(FixedId(HeroEditId)));
    scene.editing->RemoveListener(reentrant);
    CHECK(reentrant.closeError == ErrorCode::Busy && reentrant.openError == ErrorCode::Busy &&
          reentrant.packageError == ErrorCode::Busy);
    CHECK(scene.editing->FindDocument(FixedId(OtherEditId)) == other);
    CHECK(closing.count == 1 && closing.last == FixedId(HeroEditId));
    CHECK(scene.editing->FindDocument(FixedId(HeroEditId)) == nullptr);
    CHECK(scene.editing->DocumentCount() == 1 && scene.documents.Count() == 1);
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 0);

    // ClosePackage: dirty면 discard가 있어야 한다.
    CHECK(scene.Info(OtherEditId).dirty);
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.editing->ClosePackage(FixedId(OtherEditId), false, &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(failure.asset == FixedId(OtherEditId) && scene.editing->DocumentCount() == 1);
    CHECK(ErrorOf(scene.editing->ClosePackage(FixedId(HeroEditId), true)) == ErrorCode::NotFound);
    REQUIRE(scene.editing->ClosePackage(FixedId(OtherEditId), true));
    CHECK(closing.count == 2 && scene.editing->DocumentCount() == 0 && scene.set->Count() == 0);
    scene.editing->RemoveListener(closing);
}

// 닫기 통지 안에서 구독을 풀면 바로 듣고, 남은 구독자는 계속 받는다. 푼 구독자는 다시 걸 수 있다.
TEST(AssetEditing_ListenersMayLeaveDuringTheNotice) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetEditing& editing = *scene.editing;
    ClosingCounter skipped;
    ClosingCounter last;
    LeavingListener leaving;
    leaving.editing = &editing;
    leaving.next = &skipped;
    REQUIRE(editing.AddListener(leaving));
    REQUIRE(editing.AddListener(skipped));
    REQUIRE(editing.AddListener(last));
    AssetDocument* const hero = scene.Open(HeroEditId);
    AssetDocument* const other = scene.Open(OtherEditId);
    REQUIRE(hero != nullptr && other != nullptr);

    REQUIRE(editing.CloseDocument(*hero));
    CHECK(leaving.count == 1 && skipped.count == 0 && last.count == 1);
    REQUIRE(editing.CloseDocument(*other));
    CHECK(leaving.count == 1 && skipped.count == 0 && last.count == 2);

    REQUIRE(editing.AddListener(skipped));
    REQUIRE(scene.Open(HeroEditId) != nullptr);
    REQUIRE(editing.CloseDocument(*editing.FindDocument(FixedId(HeroEditId))));
    CHECK(skipped.count == 1 && last.count == 3);
    editing.RemoveListener(skipped);
    editing.RemoveListener(last);
}

// 문서 열기 규칙: 같은 패키지는 같은 문서, 열리지 않은 패키지 NotFound, 레벨 패키지
// InvalidArgument, 읽기 전용 패키지의 문서는 명령이 ReadOnly로 거부한다. 시작 전 NotReady, 다른
// guard가 있으면 Busy.
TEST(AssetEditing_OpenDocumentRules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetEditing& editing = *scene.editing;
    CHECK(ErrorOf(editing.Start()) == ErrorCode::InvalidArgument);
    {
        AssetEditing second(scene.allocator, *scene.set, scene.documents);
        CHECK(ErrorOf(second.OpenDocument(FixedId(HeroEditId))) == ErrorCode::NotReady);
        CHECK(ErrorOf(second.Save(FixedId(HeroEditId), scene.lock)) == ErrorCode::NotReady);
        CHECK(ErrorOf(second.Start()) == ErrorCode::Busy);
    }

    CHECK(scene.set->CloseGuard() != nullptr);
    AssetDocument* hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    CHECK(scene.Open(HeroEditId) == hero && editing.DocumentCount() == 1);
    CHECK(editing.FindDocument(FixedId(HeroEditId)) == hero);
    CHECK(ErrorOf(editing.OpenDocument(FixedId(NowhereId))) == ErrorCode::NotFound);

    auto levelPath = ParseLogicalPath(env.allocator, "/Game/Edit/Level");
    REQUIRE(levelPath);
    REQUIRE(scene.set->Create(levelPath.Value(), GeneratedType<LevelAsset>::Id(),
                              FixedId(LevelEditId)));
    CHECK(ErrorOf(editing.OpenDocument(FixedId(LevelEditId))) == ErrorCode::InvalidArgument);
    CHECK(editing.DocumentCount() == 1 && scene.documents.Count() == 1);

    REQUIRE(scene.set->MarkReadOnly(FixedId(OtherEditId)));
    AssetDocument* other = scene.Open(OtherEditId);
    REQUIRE(other != nullptr);
    CHECK(other->IsReadOnly() && !hero->IsReadOnly());
    // 연 뒤의 읽기 전용도 문서에 보인다(패키지 상태를 매번 본다).
    REQUIRE(scene.set->MarkReadOnly(FixedId(HeroEditId)));
    CHECK(hero->IsReadOnly());
    const CommandResult refused = scene.SetLevel(*other, OtherEditId, EditedLevel);
    CHECK(refused.status == CommandStatus::Rejected && refused.issue == CommandIssue::ReadOnly);
    CHECK(scene.Level(OtherEditId) == 0 && !scene.Info(OtherEditId).dirty);
    CHECK(editing.CloseDocument(*other).IsOk() && editing.DocumentCount() == 1);
}

// Reload는 id와 그 참조자(전이)를 함께 닫고 다시 연다: 새 handle, 참조는 새 handle로 다시 이어지고,
// 참조자가 아닌 의존은 그대로, 문서는 닫히고 기록부는 빈다. 닫을 집합에 dirty가 있으면 discard가
// 필요하다(related = 첫 dirty). 새 패키지·열리지 않은 패키지·열린 Transaction은 거부한다.
TEST(AssetEditing_ReloadWithReferencers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    Scene scene(env);
    REQUIRE(scene.Start(env, &sources));
    EditorPackageSet& set = *scene.set;
    REQUIRE(set.Open(FixedId(VillainId)));
    REQUIRE(set.Open(FixedId(LeafId)));
    ClosingCounter closing;
    REQUIRE(scene.editing->AddListener(closing));
    REQUIRE(scene.Open(HeroId) != nullptr && scene.Open(LeafId) != nullptr);
    REQUIRE(scene.SetLevel(*scene.Open(HeroEditId), HeroEditId, EditedLevel).IsSuccess());
    const ObjectHandle oldHero = set.Find(FixedId(HeroId))->package;
    const ObjectHandle oldVillain = set.Find(FixedId(VillainId))->package;
    const ObjectHandle oldBase = set.Find(FixedId(BaseId))->package;
    const ObjectHandle oldLeaf = set.Find(FixedId(LeafId))->package;

    // 거부: 열리지 않음, 새 패키지, 열린 Transaction, 닫을 집합의 dirty.
    CHECK(ErrorOf(scene.editing->Reload(FixedId(NowhereId), true)) == ErrorCode::NotFound);
    auto freshPath = ParseLogicalPath(env.allocator, "/Game/Edit/Fresh");
    REQUIRE(freshPath);
    REQUIRE(
        set.Create(freshPath.Value(), GeneratedType<EditableAsset>::Id(), FixedId(LevelEditId)));
    CHECK(ErrorOf(scene.editing->Reload(FixedId(LevelEditId), true)) == ErrorCode::InvalidArgument);
    {
        TransactionScope scope(scene.History(), "Open");
        CHECK(ErrorOf(scene.editing->Reload(FixedId(HeroId), true)) == ErrorCode::Busy);
    }

    REQUIRE(set.MarkDirty(FixedId(VillainId)));
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.editing->Reload(FixedId(HeroId), false, nullptr, &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(failure.asset == FixedId(HeroId) && failure.related == FixedId(VillainId));
    CHECK(set.Find(FixedId(HeroId))->package == oldHero && closing.count == 0);
    CHECK(scene.History().UndoCount() == 1);

    // discard: Hero·Villain만 새로 열린다(Base·Leaf 그대로). Hero 문서는 닫히고 기록부는 빈다.
    REQUIRE(scene.editing->Reload(FixedId(HeroId), true));
    const EditorPackageInfo* hero = set.Find(FixedId(HeroId));
    const EditorPackageInfo* villain = set.Find(FixedId(VillainId));
    REQUIRE(hero != nullptr && villain != nullptr);
    CHECK(hero->package != oldHero && villain->package != oldVillain);
    CHECK(set.Find(FixedId(BaseId))->package == oldBase);
    CHECK(set.Find(FixedId(LeafId))->package == oldLeaf);
    CHECK(!villain->dirty && !hero->dirty);
    CHECK(closing.count == 1 && closing.last == FixedId(HeroId));
    CHECK(scene.editing->FindDocument(FixedId(HeroId)) == nullptr);
    CHECK(scene.editing->FindDocument(FixedId(LeafId)) != nullptr);
    CHECK(scene.History().UndoCount() == 0);
    const ObjectHandle heroAsset = RepresentativeOf(set, HeroId);
    bool relinked = false;
    REQUIRE(WithBorrow<TestAsset>(set.Registry(), RepresentativeOf(set, VillainId),
                                  [&](TestAsset& value) noexcept {
                                      relinked = value.hard.Handle() == heroAsset;
                                      return true;
                                  }));
    CHECK(relinked);
    Array<AssetId> referencers(env.allocator);
    REQUIRE(set.Referencers(FixedId(HeroId), referencers));
    CHECK(referencers.Size() == 1 && referencers[0] == FixedId(VillainId));

    // 참조자가 없는 깨끗한 패키지는 discard 없이 그것만 다시 연다.
    REQUIRE(scene.editing->Reload(FixedId(LeafId), false));
    CHECK(set.Find(FixedId(LeafId))->package != oldLeaf && closing.count == 2);
    scene.editing->RemoveListener(closing);
}

// 셸의 문서 닫기 흐름: CancelDocumentDrags가 그 문서의 끌기를 시작 값으로 되돌리고 끝낸 뒤 문서를
// 닫는다. 다른 문서 번호는 아무것도 하지 않는다. 끌기 자신의 갱신 관찰자 안에서는 Busy다. 한
// Registry를 나눠 쓰는 다른 문서의 명령은 끌기 동안 Busy다(18장 미룬 시험 — 공유 Registry).
TEST(AssetEditing_CancelDocumentDragsThenClose) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroEditId);
    AssetDocument* other = scene.Open(OtherEditId);
    REQUIRE(hero != nullptr && other != nullptr);
    PropertyPathBuffer path;
    REQUIRE(scene.LevelPath(HeroEditId, path));
    const ObjectHandle targets[] = {scene.Representative(HeroEditId)};
    // 끌기 갱신의 관찰자 안 취소는 Busy다(관찰자는 끌기 시작 전에 건다 — Before를 받은 관찰자만
    // 갱신 통지를 받는다).
    struct InsideCancel final : public EditObserver {
        void OnBeforeEdit(const EditBatch& batch) noexcept override {
            (void)batch;
        }

        void OnAfterEdit(const EditBatch& batch) noexcept override {
            if (batch.kind == EditChangeKind::Interactive && commands != nullptr) {
                auto canceled = commands->CancelDocumentDrags(document);
                seen = canceled ? ErrorCode::None : canceled.Error();
            }
        }

        void OnEditCancelled(const EditBatch& batch) noexcept override {
            (void)batch;
        }

        EditCommands* commands = nullptr;
        editor::DocumentId document{};
        ErrorCode seen = ErrorCode::None;
    } inside;
    inside.commands = &scene.commands;
    inside.document = hero->Id();
    REQUIRE(scene.editing->Editing().Observers().Add(inside));
    auto begun = scene.commands.BeginInteractive(scene.Header(*hero), targets, path.View());
    REQUIRE(begun.IsSuccess());
    const CommandHeader drag = scene.Header(*hero, begun.transactionId);
    REQUIRE(scene.commands.UpdateInteractive(drag, Int32Value(scene.allocator, 8)).IsSuccess());
    scene.editing->Editing().Observers().Remove(inside);
    CHECK(inside.seen == ErrorCode::Busy && hero->OpenDrags() == 1);
    CHECK(scene.Level(HeroEditId) == 8);

    // 공유 Registry: 다른 문서의 명령도 끌기 동안 Busy다.
    const CommandResult shared = scene.SetLevel(*other, OtherEditId, EditedLevel);
    CHECK(shared.status == CommandStatus::Rejected && shared.issue == CommandIssue::Busy);
    CHECK(scene.Level(OtherEditId) == 0);

    auto none = scene.commands.CancelDocumentDrags(other->Id());
    REQUIRE(none);
    CHECK(none.Value() == 0 && hero->OpenDrags() == 1);
    auto canceled = scene.commands.CancelDocumentDrags(hero->Id());
    REQUIRE(canceled);
    CHECK(canceled.Value() == 1 && hero->OpenDrags() == 0);
    CHECK(scene.Level(HeroEditId) == 0 && !scene.History().IsOpen());
    CHECK(scene.History().UndoCount() == 0 && !scene.Info(HeroEditId).dirty);
    CHECK(RejectedIssue(scene.commands.CommitInteractive(drag, Int32Value(scene.allocator, 3))) ==
          CommandIssue::TransactionMismatch);
    REQUIRE(scene.editing->CloseDocument(*hero));
    CHECK(scene.editing->DocumentCount() == 1);
}

// 효과 없는 기록을 빼면 그 패키지 기록(dirty fence)을 뒤의 같은 패키지 기록에 넘긴다: 선택과
// 철회한 끌기(Other dirty, 기록 때 깨끗)만 든 기록을 문서 닫기로 빼도, 뒤의 Other 편집을 undo하면
// Other가 깨끗하다. 열린 Transaction 중 문서를 닫아 뗀 선택만 남은 기록은 End가 버린다.
TEST(AssetEditing_DetachHandsOverDirtyFence) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroEditId);
    AssetDocument* other = scene.Open(OtherEditId);
    REQUIRE(hero != nullptr && other != nullptr);
    TransactionHistory& history = scene.History();
    PropertyPathBuffer path;
    REQUIRE(scene.LevelPath(OtherEditId, path));
    const ObjectHandle objects[] = {scene.Representative(OtherEditId)};
    const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
    const ObjectHandle pick[] = {scene.Representative(HeroEditId)};
    {
        TransactionScope scope(history, "Select And Withdraw");
        REQUIRE(hero->Selection().Apply({SelectionMode::Replace, pick}));
        auto begun = InteractiveEdit::Begin(scene.set->Registry(), scene.set->Access(),
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        LevelWrite write{scene.allocator, scene.set->Registry(), scene.set->Access(), path.View(),
                         7};
        REQUIRE(edit.Update(&WriteLevel, &write));
        REQUIRE(edit.Cancel());
    }

    CHECK(history.UndoCount() == 1 && scene.Info(OtherEditId).dirty);
    REQUIRE(scene.SetLevel(*other, OtherEditId, EditedLevel).IsSuccess());
    CHECK(history.UndoCount() == 2);

    REQUIRE(scene.editing->CloseDocument(*hero));
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(scene.Level(OtherEditId) == 0 && !scene.Info(OtherEditId).dirty);
    REQUIRE(history.Redo());
    CHECK(scene.Info(OtherEditId).dirty);

    // 열린 Transaction 중 문서 닫기: 떼기만 하고, End가 효과 없는 기록을 버린다.
    hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    {
        TransactionScope scope(history, "Select Then Close");
        REQUIRE(hero->Selection().Apply({SelectionMode::Replace, pick}));
        REQUIRE(scene.editing->CloseDocument(*hero));
        CHECK(history.IsOpen());
    }

    CHECK(history.UndoCount() == 1 && StringView(history.NextUndoTitle()) != "Select Then Close");

    // 확정 경로: 선택만 든 닫힌 기록 T1 뒤 열린 T2 동안 문서를 닫으면, T2의 End(효과 있음)가 뗀
    // T1을 뺀다(ST4e2b2 리뷰 권장 1).
    hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    const usize base = history.UndoCount();
    {
        TransactionScope scope(history, "Select Only");
        REQUIRE(hero->Selection().Apply({SelectionMode::Replace, pick}));
    }

    CHECK(history.UndoCount() == base + 1);
    {
        TransactionScope scope(history, "Edit While Closing");
        REQUIRE(scene.editing->CloseDocument(*hero));
        REQUIRE(scene.SetLevel(*other, OtherEditId, EditedLevel + 1).IsSuccess());
    }

    CHECK(history.UndoCount() == base + 1 &&
          StringView(history.NextUndoTitle()) == "Edit While Closing");

    // 버리기 경로: redo 쪽의 선택만 든 기록은, 빈 Transaction 동안 문서를 닫으면 End가 되살린 뒤
    // 뺀다(ST4e2b1 리뷰 참고 2).
    hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    {
        TransactionScope scope(history, "Select For Redo");
        REQUIRE(hero->Selection().Apply({SelectionMode::Replace, pick}));
    }

    REQUIRE(history.Undo());
    CHECK(history.RedoCount() == 1);
    {
        TransactionScope scope(history, "Empty While Closing");
        REQUIRE(scene.editing->CloseDocument(*hero));
    }

    CHECK(history.RedoCount() == 0 && history.UndoCount() == base + 1);
}

// 외부 변경 반영(19.6절 — ST4e3): 저장한 파일을 밖에서 옛 byte로 되돌리면 대조 Modified이고
// Reload가 디스크 값을 연다. 지운 파일은 Missing → MarkMissing(늘 dirty) → Reload 거부
// (InvalidArgument), 저장이 같은 이름으로 다시 쓴다.
TEST(AssetEditing_ReloadAfterExternalChange) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    EditorPackageSet& set = *scene.set;
    MemoryFileSystem& files = scene.project.files;
    AssetDocument* hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    // 디스크로 되돌릴 값이다(EditedLevel과 달라야 한다).
    constexpr int32 DiskLevel = EditedLevel + 2;
    REQUIRE(scene.SetLevel(*hero, HeroEditId, DiskLevel).IsSuccess());
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    String fileName(env.allocator);
    REQUIRE(fileName.TryAssign(scene.Info(HeroEditId).fileName.View()));
    Array<uint8> older(env.allocator);
    REQUIRE(older.TryAppend(files.Bytes(fileName.View())));
    REQUIRE(scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));

    // 밖에서 옛 byte로 되돌렸다.
    files.Remove(fileName.View());
    REQUIRE(files.AddFile(fileName.View(), older.View()));
    auto modified = set.CheckFile(FixedId(HeroEditId));
    REQUIRE(modified);
    CHECK(modified.Value() == EditorFileCheck::Modified);
    REQUIRE(scene.editing->Reload(FixedId(HeroEditId), false));
    CHECK(scene.Level(HeroEditId) == DiskLevel);
    auto same = set.CheckFile(FixedId(HeroEditId));
    CHECK(same && same.Value() == EditorFileCheck::Same);

    // 지운 파일.
    files.Remove(fileName.View());
    auto missing = set.CheckFile(FixedId(HeroEditId));
    CHECK(missing && missing.Value() == EditorFileCheck::Missing);
    REQUIRE(set.MarkMissing(FixedId(HeroEditId)));
    CHECK(scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).missing);
    AssetDiagnostic failure;
    auto refused = scene.editing->Reload(FixedId(HeroEditId), true, nullptr, &failure);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(files.Has(fileName.View()) && !scene.Info(HeroEditId).missing);
    CHECK(!scene.Info(HeroEditId).dirty);
}

namespace {

// 저장 전 hook이 본 인자와 부른 수다.
struct PreSaveProbe {
    usize calls = 0;
    AssetId asset{};
    ObjectHandle object{};
    const EditorPackageSet* packages = nullptr;
    Array<EditorWarning>* warnings = nullptr;
    // 부를 때 그 패키지가 아직 저장 전(dirty)이었는지다.
    bool dirtyAtCall = false;
    ErrorCode fail = ErrorCode::None;
};

// 저장 전 hook 실패 Error 로그를 센다(MaterialEditor 5.4절 — 에셋 id·타입·단계·오류 한 줄).
class PreSaveLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        failures += event.level == LogLevel::Error &&
                            event.messageTemplate ==
                                StringView("Preparing {Asset} (type {Type}) for saving failed "
                                           "({Stage}): {Error}")
                        ? 1u
                        : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 failures = 0;
};

// 시험 하나 동안 설치하는 Manual LogSystem이다.
struct PreSaveLogCapture {
    PreSaveLogCapture() noexcept : logs(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    SystemAllocator allocator;
    PreSaveLogSink sink;
    LogSystem logs;
};

editor::AssetPreSaveHook ProbeHook(PreSaveProbe& probe) noexcept {
    return editor::AssetPreSaveHook::CreateLambda(
        [&probe](const editor::AssetPreSaveArgs& args) noexcept {
            ++probe.calls;
            probe.asset = args.asset;
            probe.object = args.object;
            probe.packages = &args.packages;
            probe.warnings = args.warnings;
            const EditorPackageInfo* info = args.packages.Find(args.asset);
            probe.dirtyAtCall = info != nullptr && info->dirty;
            return probe.fail == ErrorCode::None ? Result<void>::Success()
                                                 : Result<void>::Failure(probe.fail);
        });
}

} // namespace

// 표 등록: 빈 타입·hook 없음 InvalidArgument, 같은 타입 AlreadyExists, 토큰을 놓으면(옮긴 토큰
// 포함) 뗀다(MaterialEditor 5.4절).
TEST(AssetEditing_PreSaveHookTableRules) {
    SystemAllocator allocator;
    editor::AssetPreSaveHooks table(allocator);
    PreSaveProbe probe;
    const TypeId type = GeneratedType<EditableAsset>::Id();
    CHECK(ErrorOf(table.Register(TypeId{}, ProbeHook(probe))) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(table.Register(type, editor::AssetPreSaveHook{})) == ErrorCode::InvalidArgument);
    auto token = table.Register(type, ProbeHook(probe));
    REQUIRE(token);
    CHECK(token.Value().IsActive() && table.Count() == 1 && table.Find(type) != nullptr);
    CHECK(ErrorOf(table.Register(type, ProbeHook(probe))) == ErrorCode::AlreadyExists);
    CHECK(table.Find(GeneratedType<LevelAsset>::Id()) == nullptr);
    editor::AssetPreSaveToken moved = Move(token.Value());
    CHECK(!token.Value().IsActive() && moved.IsActive());
    token.Value().Reset();
    CHECK(table.Count() == 1);
    moved.Reset();
    moved.Reset();
    CHECK(table.Count() == 0 && table.Find(type) == nullptr);
    auto again = table.Register(type, ProbeHook(probe));
    CHECK(again && table.Count() == 1);
}

// 저장은 앞검사 뒤 대표 객체 타입의 hook을 부르고(저장 전 — 패키지는 아직 dirty) 집합 Save다.
// hook에는 에셋·대표 객체·집합·경고 목록이 간다. 다른 타입 hook은 부르지 않는다.
TEST(AssetEditing_PreSaveHookRunsBeforeSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    PreSaveProbe probe;
    PreSaveProbe levelProbe;
    auto token = scene.preSave.Register(GeneratedType<EditableAsset>::Id(), ProbeHook(probe));
    auto levelToken =
        scene.preSave.Register(GeneratedType<LevelAsset>::Id(), ProbeHook(levelProbe));
    REQUIRE(token && levelToken);
    AssetDocument* hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    Array<EditorWarning> warnings(scene.allocator);
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock, {}, &warnings));
    CHECK(probe.calls == 1 && levelProbe.calls == 0);
    CHECK(probe.asset == FixedId(HeroEditId));
    CHECK(probe.object == scene.Representative(HeroEditId));
    CHECK(probe.packages == scene.set.Get() && probe.warnings == &warnings);
    CHECK(probe.dirtyAtCall);
    CHECK(!scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == 2);

    // 저장하지 않고 쓰기 전에 맞추기도 같은 hook이다. 패키지와 undo 목록은 그대로다.
    REQUIRE(scene.SetLevel(*hero, HeroEditId, EditedLevel + 1).IsSuccess());
    const usize undos = scene.History().UndoCount();
    REQUIRE(scene.editing->PrepareWrite(FixedId(HeroEditId)));
    CHECK(probe.calls == 2 && probe.asset == FixedId(HeroEditId) && probe.dirtyAtCall);
    CHECK(scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == 2);
    CHECK(scene.History().UndoCount() == undos);
    probe.calls = 1;

    // 끌기 중 앞검사 Busy면 hook을 부르지 않는다.
    PropertyPathBuffer path;
    REQUIRE(scene.LevelPath(HeroEditId, path));
    const ObjectHandle targets[] = {scene.Representative(HeroEditId)};
    auto begun = scene.commands.BeginInteractive(scene.Header(*hero), targets, path.View());
    REQUIRE(begun.IsSuccess());
    CHECK(ErrorOf(scene.editing->Save(FixedId(HeroEditId), scene.lock)) == ErrorCode::Busy);
    CHECK(probe.calls == 1);
    REQUIRE(scene.commands.CancelInteractive(scene.Header(*hero, begun.transactionId)).IsSuccess());

    // 토큰을 놓으면 부르지 않는다.
    token.Value().Reset();
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(probe.calls == 1);
}

// hook이 실패하면 그 오류로 저장이 실패하고 아무것도 쓰지 않는다(진단 code None·error·asset).
TEST(AssetEditing_PreSaveHookFailureWritesNothing) {
    PreSaveLogCapture capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    PreSaveProbe probe;
    probe.fail = ErrorCode::NotFound;
    auto token = scene.preSave.Register(GeneratedType<EditableAsset>::Id(), ProbeHook(probe));
    REQUIRE(token);
    AssetDocument* hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    AssetDiagnostic failure;
    failure.code = AssetDiagnosticCode::CorruptPackage;
    auto saved = scene.editing->Save(FixedId(HeroEditId), scene.lock, {}, nullptr, &failure);
    CHECK(ErrorOf(saved) == ErrorCode::NotFound);
    CHECK(probe.calls == 1 && probe.warnings == nullptr);
    CHECK(failure.code == AssetDiagnosticCode::None && failure.error == ErrorCode::NotFound);
    CHECK(failure.asset == FixedId(HeroEditId));
    CHECK(scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == 1);
    capture.logs.Pump();
    CHECK(capture.sink.failures == 1);
    // hook이 성공하면 같은 저장이 된다.
    probe.fail = ErrorCode::None;
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(!scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == 2);
}

namespace {

// 설정 정리 hook이다. level을 NormalizedLevelLimit 아래로 자른다.
constexpr int32 NormalizedLevelLimit = 3;
uint32 normalizeCalls = 0;
usize normalizeAssigned = 0;
ErrorCode normalizeError = ErrorCode::None;

Result<void> LimitLevel(const AssetTypeHookContext& context,
                        Span<const StringView> assignedFields) noexcept {
    ++normalizeCalls;
    normalizeAssigned = assignedFields.Size();
    if (normalizeError != ErrorCode::None) {
        return Result<void>::Failure(normalizeError);
    }

    const bool wrote = WithBorrow<EditableAsset>(
        context.registry, context.object, [](EditableAsset& asset) noexcept {
            asset.level = asset.level > NormalizedLevelLimit ? NormalizedLevelLimit : asset.level;
            return true;
        });
    return wrote ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace

// 저장이 타입의 설정 정리 hook을 부른다(명령줄 asset-set과 같은 규칙). 저장 전 hook은 정리한 값을
// 본다. 정리는 undo 목록에 남지 않고, 실패하면 아무것도 쓰지 않는다.
TEST(AssetEditing_SaveNormalizesSettings) {
    constexpr int32 Excessive = NormalizedLevelLimit + 10;
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    AssetTypeHooks hooks;
    hooks.normalizeSettings = &LimitLevel;
    auto registration = scene.hooks.Register(GeneratedType<EditableAsset>::Id(), hooks);
    REQUIRE(registration);
    REQUIRE(scene.Start(env));
    normalizeCalls = 0;
    normalizeError = ErrorCode::None;
    AssetDocument* hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);

    // 저장 전 hook이 없는 타입도 정리한다.
    REQUIRE(scene.SetLevel(*hero, HeroEditId, Excessive).IsSuccess());
    const usize undoCount = scene.History().UndoCount();
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(normalizeCalls == 1 && normalizeAssigned == 0);
    CHECK(scene.Level(HeroEditId) == NormalizedLevelLimit && !scene.Info(HeroEditId).dirty);
    CHECK(scene.History().UndoCount() == undoCount && !scene.History().IsUnrecordedOpen());

    int32 seen = 0;
    auto token =
        scene.preSave.Register(GeneratedType<EditableAsset>::Id(),
                               editor::AssetPreSaveHook::CreateLambda(
                                   [&scene, &seen](const editor::AssetPreSaveArgs& args) noexcept {
                                       (void)args;
                                       seen = scene.Level(HeroEditId);
                                       return Result<void>::Success();
                                   }));
    REQUIRE(token);
    REQUIRE(scene.SetLevel(*hero, HeroEditId, Excessive).IsSuccess());
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(normalizeCalls == 2 && seen == NormalizedLevelLimit);

    normalizeError = ErrorCode::Unsupported;
    seen = 0;
    const uint64 saves = scene.Info(HeroEditId).saves;
    REQUIRE(scene.SetLevel(*hero, HeroEditId, Excessive).IsSuccess());
    CHECK(ErrorOf(scene.editing->Save(FixedId(HeroEditId), scene.lock)) == ErrorCode::Unsupported);
    CHECK(seen == 0 && scene.Info(HeroEditId).dirty && scene.Info(HeroEditId).saves == saves);
    CHECK(!scene.History().IsUnrecordedOpen());
    normalizeError = ErrorCode::None;
}

// hook은 기록하지 않는 편집 구간 안에서 돈다: 대표 객체에 쓴 값이 저장되고 undo·redo 목록은
// 그대로다. hook이 연 의존 패키지는 열린 채라 저장 뒤에도 앞 편집을 undo한다(MaterialEditor
// 5.4절 — 닫으면 기록부가 비워진다).
TEST(AssetEditing_PreSaveHookIsUnrecorded) {
    constexpr int32 DerivedLevel = EditedLevel + 1;
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.set->Close(FixedId(OtherEditId)));
    struct UnrecordedProbe {
        TransactionHistory* history = nullptr;
        ObjectRegistry* registry = nullptr;
        bool unrecordedAtCall = false;
        bool wrote = false;
        bool openedDependency = false;
    } probe;
    probe.history = &scene.History();
    probe.registry = &scene.set->Registry();
    auto token = scene.preSave.Register(
        GeneratedType<EditableAsset>::Id(),
        editor::AssetPreSaveHook::CreateLambda([&probe](
                                                   const editor::AssetPreSaveArgs& args) noexcept {
            probe.unrecordedAtCall = probe.history->IsUnrecordedOpen();
            probe.openedDependency = static_cast<bool>(args.packages.Open(FixedId(OtherEditId)));
            probe.wrote = WithBorrow<EditableAsset>(*probe.registry, args.object,
                                                    [](EditableAsset& asset) noexcept {
                                                        asset.level = DerivedLevel;
                                                        return true;
                                                    });
            return Result<void>::Success();
        }));
    REQUIRE(token);
    AssetDocument* hero = scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    const usize undoCount = scene.History().UndoCount();
    REQUIRE(scene.editing->Save(FixedId(HeroEditId), scene.lock));
    CHECK(probe.unrecordedAtCall && probe.wrote && probe.openedDependency);
    CHECK(!scene.History().IsUnrecordedOpen());
    CHECK(scene.Level(HeroEditId) == DerivedLevel && !scene.Info(HeroEditId).dirty);
    CHECK(scene.set->Find(FixedId(OtherEditId)) != nullptr);
    CHECK(scene.History().UndoCount() == undoCount);
    REQUIRE(scene.commands.Undo(scene.Header(*hero)).IsSuccess());
    CHECK(scene.Level(HeroEditId) == 0);

    // 열린 Transaction이 있으면 구간을 열지 못한다 — 앞검사 Busy와 같은 결과다(hook을 부르지
    // 않는다).
    probe.wrote = false;
    PropertyPathBuffer path;
    REQUIRE(scene.LevelPath(HeroEditId, path));
    const ObjectHandle targets[] = {scene.Representative(HeroEditId)};
    auto begun = scene.commands.BeginInteractive(scene.Header(*hero), targets, path.View());
    REQUIRE(begun.IsSuccess());
    CHECK(ErrorOf(scene.editing->Save(FixedId(HeroEditId), scene.lock)) == ErrorCode::Busy);
    CHECK(!probe.wrote);
    REQUIRE(scene.commands.CancelInteractive(scene.Header(*hero, begun.transactionId)).IsSuccess());
}

namespace {

// TestAsset pixels를 기록하는 편집 하나로 바꾼다(EditObjects 쓰기 함수).
struct PixelsWrite {
    EditorPackageSet& set;
    BulkDataRef ref;
};

EditWrite WritePixels(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<PixelsWrite*>(user);
    const bool done =
        WithBorrow<TestAsset>(write.set.Registry(), object, [&write](TestAsset& asset) noexcept {
            asset.pixels = write.ref;
            return true;
        });
    return done ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                : EditWrite{EditWriteState::NotWritten, false, ErrorCode::NotFound};
}

// bulk 하나(pixels)를 가진 TestAsset 패키지를 저장해 둔 장면이다(23장 — 저장 뒤 실행 취소).
struct BulkScene {
    explicit BulkScene(AssetEnv& env) noexcept : scene(env), bytes(env.allocator) {
    }

    bool Start(AssetEnv& env, editor::TransactionLimits limits = {}) noexcept {
        auto path = ParseLogicalPath(env.allocator, "/Game/Edit/Bulk");
        if (!path || !scene.Start(env, nullptr, limits) ||
            !scene.set->Create(path.Value(), GeneratedType<TestAsset>::Id(), FixedId(BulkEditId))) {
            return false;
        }

        FillIncompressible(bytes, 256, 23);
        auto staged = scene.set->StageBulk(FixedId(BulkEditId), Copy(env.allocator, bytes.View()));
        if (!staged) {
            return false;
        }

        original = staged.Value();
        PixelsWrite write{*scene.set, original};
        return WritePixels(&write, scene.Representative(BulkEditId), 0).state ==
                   EditWriteState::Written &&
               scene.set->MarkDirty(FixedId(BulkEditId)) && Save();
    }

    bool Save() noexcept {
        return static_cast<bool>(scene.editing->Save(FixedId(BulkEditId), scene.lock));
    }

    // pixels를 ref로 바꾸는 Transaction 하나다.
    bool SetPixels(const BulkDataRef& ref) noexcept {
        PropertyPathBuffer path;
        const ObjectHandle target = scene.Representative(BulkEditId);
        if (!ParsePropertyPath(scene.set->Registry(), scene.set->Access(), target, "pixels",
                               path)) {
            return false;
        }

        TransactionScope scope(scene.History(), "Set Pixels");
        PixelsWrite write{*scene.set, ref};
        const ObjectHandle objects[] = {target};
        const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
        auto edited = EditObjects(scene.set->Registry(), scene.set->Access(),
                                  {objects, items, EditOrigin::User}, &WritePixels, &write);
        return edited && edited.Value().written == 1;
    }

    BulkDataRef Pixels() noexcept {
        BulkDataRef ref;
        (void)WithBorrow<TestAsset>(scene.set->Registry(), scene.Representative(BulkEditId),
                                    [&ref](TestAsset& asset) noexcept {
                                        ref = asset.pixels;
                                        return true;
                                    });
        return ref;
    }

    // pixels가 처음 내용으로 읽히는지다.
    bool ReadsOriginal() noexcept {
        auto read = scene.Info(BulkEditId).store->Read(Pixels());
        return read && read.Value().Size() == bytes.Size() &&
               memcmp(read.Value().Data(), bytes.Data(), bytes.Size()) == 0;
    }

    // 닫고 다시 연다(처음 bulk를 아직 읽지 않은 파일 entry로 둔다).
    bool Reopen() noexcept {
        return scene.editing->ClosePackage(FixedId(BulkEditId), false) &&
               scene.set->Open(FixedId(BulkEditId));
    }

    Scene scene;
    Array<uint8> bytes;
    BulkDataRef original;
};

} // namespace

// bulk 참조를 지우고 저장한 뒤 실행 취소하면 데이터가 돌아오고, 다시 저장해 다시 열어도 같다.
// 저장 뒤 다시 하기와 두 번 저장한 뒤 실행 취소도 된다(AssetSystem 23장).
TEST(AssetEditing_UndoAfterSaveRestoresBulk) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BulkScene bulk(env);
    REQUIRE(bulk.Start(env));
    REQUIRE(bulk.Reopen());
    TransactionHistory& history = bulk.scene.History();
    REQUIRE(bulk.SetPixels(BulkDataRef{}));
    REQUIRE(bulk.Save());
    CHECK(bulk.scene.set->RetainedBulkBytes(0) > 0);
    REQUIRE(bulk.Save());
    REQUIRE(history.Undo());
    CHECK(bulk.ReadsOriginal());
    REQUIRE(bulk.Save());
    CHECK(bulk.scene.set->RetainedBulkBytes(0) == 0);

    // 다시 하기 → 저장 → 실행 취소다.
    REQUIRE(history.Redo());
    CHECK(bulk.Pixels().IsEmpty());
    REQUIRE(bulk.Save());
    REQUIRE(history.Undo());
    CHECK(bulk.ReadsOriginal());
    REQUIRE(bulk.Save());
    REQUIRE(bulk.Reopen());
    CHECK(bulk.ReadsOriginal());
}

// 실행 취소로 되살린 bulk를 저장 전에 다시 지우면(지운 첫 기록은 다시 하기 목록과 함께 없어진다)
// 새 기록이 되살릴 수 있어야 한다. 다른 bulk로 바꾸는 편집도 같다.
TEST(AssetEditing_RemovedAgainAfterUndoIsKept) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BulkScene bulk(env);
    REQUIRE(bulk.Start(env));
    TransactionHistory& history = bulk.scene.History();
    const bool imports[] = {false, true};
    for (const bool import : imports) {
        REQUIRE(bulk.Reopen());
        const BulkDataRef empty{};
        BulkDataRef next[2] = {empty, empty};
        for (uint32 index = 0; import && index < 2; ++index) {
            Array<uint8> bytes(env.allocator);
            FillIncompressible(bytes, 64, 41 + index);
            auto staged = bulk.scene.set->StageBulk(FixedId(BulkEditId), Move(bytes));
            REQUIRE(staged);
            next[index] = staged.Value();
        }

        REQUIRE(bulk.SetPixels(next[0]));
        REQUIRE(bulk.Save());
        REQUIRE(history.Undo());
        REQUIRE(bulk.SetPixels(next[1]));
        CHECK(history.UndoCount() == 1 && history.RedoCount() == 0);
        REQUIRE(bulk.Save());
        CHECK(bulk.scene.set->RetainedBulkBytes(0) > 0);
        REQUIRE(history.Undo());
        CHECK(bulk.ReadsOriginal());
        REQUIRE(bulk.Save());
    }

    REQUIRE(bulk.Reopen());
    CHECK(bulk.ReadsOriginal());
}

// 새로 둔 bulk(임포트)를 실행 취소하고 저장한 뒤 다시 하면 그 bulk가 돌아온다.
TEST(AssetEditing_RedoAfterSaveRestoresNewBulk) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BulkScene bulk(env);
    REQUIRE(bulk.Start(env));
    Array<uint8> imported(env.allocator);
    FillIncompressible(imported, 128, 31);
    auto staged =
        bulk.scene.set->StageBulk(FixedId(BulkEditId), Copy(env.allocator, imported.View()));
    REQUIRE(staged);
    REQUIRE(bulk.SetPixels(staged.Value()));
    TransactionHistory& history = bulk.scene.History();
    REQUIRE(history.Undo());
    CHECK(bulk.ReadsOriginal());
    REQUIRE(bulk.scene.set->MarkDirty(FixedId(BulkEditId)));
    REQUIRE(bulk.Save());
    REQUIRE(history.Redo());
    auto read = bulk.scene.Info(BulkEditId).store->Read(bulk.Pixels());
    REQUIRE(read);
    CHECK(read.Value().Size() == imported.Size() &&
          memcmp(read.Value().Data(), imported.Data(), imported.Size()) == 0);
    REQUIRE(bulk.Save());
}

// 남기지 않는 경우와 놓기: 다른 패키지만 건드린 기록은 이 패키지의 bulk를 남기지 않는다. 기록이
// 비워진 뒤의 저장은 놓는다. 되살린 뒤 기록이 비워지면 데이터는 그대로다.
TEST(AssetEditing_RetainedBulkFollowsHistory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BulkScene bulk(env);
    REQUIRE(bulk.Start(env));
    REQUIRE(bulk.Reopen());
    TransactionHistory& history = bulk.scene.History();
    AssetDocument* hero = bulk.scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    REQUIRE(bulk.scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    uint64 oldest = 0;
    uint64 newest = 0;
    CHECK(!history.PackageRange(FixedId(BulkEditId), oldest, newest));
    CHECK(history.PackageRange(FixedId(HeroEditId), oldest, newest) && oldest == newest);

    REQUIRE(bulk.SetPixels(BulkDataRef{}));
    REQUIRE(bulk.Save());
    CHECK(bulk.scene.set->RetainedBulkBytes(0) > 0);
    REQUIRE(history.Undo());
    REQUIRE(history.Reset());
    CHECK(bulk.ReadsOriginal());
    REQUIRE(bulk.Save());
    CHECK(bulk.ReadsOriginal());

    REQUIRE(bulk.SetPixels(BulkDataRef{}));
    REQUIRE(bulk.Save());
    // 이미 푼 raw로 남아 쥔 저장 byte는 없다.
    CHECK(bulk.scene.Info(BulkEditId).store->Count() == 1);
    REQUIRE(history.Reset());
    REQUIRE(bulk.scene.set->MarkDirty(FixedId(BulkEditId)));
    REQUIRE(bulk.Save());
    CHECK(bulk.scene.set->RetainedBulkBytes(0) == 0);
    CHECK(bulk.scene.Info(BulkEditId).store->Count() == 0);
}

// 쥔 bulk가 예산을 넘으면 새 Transaction을 열 때 그 bulk를 되찾을 기록까지만 오래된 것부터 버리고,
// 다음 저장이 놓는다.
TEST(AssetEditing_RetainedBulkBudget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BulkScene bulk(env);
    editor::TransactionLimits limits;
    limits.maxRetainedBulkBytes = 16;
    REQUIRE(bulk.Start(env, limits));
    REQUIRE(bulk.Reopen());
    TransactionHistory& history = bulk.scene.History();
    REQUIRE(bulk.SetPixels(BulkDataRef{}));
    AssetDocument* hero = bulk.scene.Open(HeroEditId);
    REQUIRE(hero != nullptr);
    REQUIRE(bulk.scene.SetLevel(*hero, HeroEditId, EditedLevel).IsSuccess());
    REQUIRE(bulk.Save());
    CHECK(history.UndoCount() == 2 && bulk.scene.set->RetainedBulkBytes(0) > 16);
    // 가장 오래된 기록 하나만 버린다: Hero의 앞 편집은 남는다.
    REQUIRE(bulk.scene.SetLevel(*hero, HeroEditId, EditedLevel + 1).IsSuccess());
    CHECK(history.UndoCount() == 2);
    REQUIRE(bulk.scene.set->MarkDirty(FixedId(BulkEditId)));
    REQUIRE(bulk.Save());
    CHECK(bulk.scene.set->RetainedBulkBytes(0) == 0);
}

// 편집 가능 콘텐츠 판정(Docs/Design/MaterialEditor 5.7절 ME1b4 세부 1, AssetSystem 4.8절 4):
// 프로젝트 소유 마운트(`/Game`·프로젝트 플러그인)만 쓸 수 있고 엔진 소유 마운트(`/Engine`·엔진
// 플러그인)는 읽기 전용으로 연다. 배치에 없는 마운트는 거짓이다.
TEST(EditableContent_Mounts) {
    SystemAllocator allocator;
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize("C:/EditableContent/Project", "C:/EditableContent/Engine"));
    const PluginMountDesc plugins[] = {
        {.name = "Fishing", .directory = "C:/EditableContent/Project/Plugins/Fishing"},
        {.name = "Water",
         .directory = "C:/EditableContent/Engine/Plugins/Water",
         .owner = AssetMountOwner::Engine}};
    REQUIRE(layout.SetPlugins(plugins));
    CHECK(editor::IsEditableContentMount(layout, AssetMount::Game));
    CHECK(!editor::IsEditableContentMount(layout, AssetMount::Engine));
    CHECK(editor::IsEditableContentMount(layout, layout.FindMount("fishing")));
    CHECK(!editor::IsEditableContentMount(layout, layout.FindMount("water")));
    CHECK(!editor::IsEditableContentMount(layout, AssetMount::None));
}

} // namespace asset_editing_tests_file

#endif
