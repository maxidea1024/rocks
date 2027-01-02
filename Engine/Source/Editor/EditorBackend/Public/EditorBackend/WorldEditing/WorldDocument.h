#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/Documents/AutosaveParticipant.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/PackageDirtyTracker.h>
#include <EditorBackend/WorldEditing/WorldInheritedTextHook.h>
#include <EditorBackend/WorldEditing/WorldSaveHook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/World.h>

namespace rocks::editor {

namespace detail {
class ActorVisibilityStep;
class CurrentFolderStep;
class PlacedPrefabValues;
} // namespace detail

// 편집 World 하나의 문서다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.3절). World는
// 빌리고(문서보다 오래 산다) 그 Registry의 RegistryEditing을 소유한다. 대상은 World Registry의 살아
// 있는 객체다(Actor·Component는 파괴 대기가 아니어야 한다). 모든 대상은 배치 인스턴스다.
//
// 레벨 패키지(19-EditDocuments.ko.md 19.5절 "ST4e5 구현 세부"): TrackLevels로 편집 집합을 걸면
// 기록부가 편입한 Level의 레벨 패키지 dirty를 추적하고 SaveLevel로 저장한다. 걸지 않은 World(시험·
// 런타임 편집)는 dirty를 추적하지 않는다. 자동 저장 참여자다(Autosave() — 편입한 레벨 패키지의
// 사본을 SaveLevelCopy로 쓴다, 19.7절).
//
// 사용 예:
//   WorldDocument document(allocator, world);
//   if (auto tracked = document.TrackLevels(set); !tracked) { return tracked; }
//   if (auto started = document.Start(); !started) { return started; }
//   (void)SpawnActorRecorded(document.History(), world, params);
//   auto saved = document.SaveLevel(levelId, lock, &failure);
//   (void)autosave.AddParticipant(document.Autosave());
class ROCKS_EDITORBACKEND_API WorldDocument final : public EditDocument,
                                                    private EditGuard,
                                                    private PackageDirtyTracker,
                                                    private AutosaveParticipant {
public:
    WorldDocument(Allocator& allocator, World& world, TransactionLimits limits = {}) noexcept;
    ~WorldDocument() override;

    // RegistryEditing을 시작하고(관찰자 목록을 World Registry에 건다) 문서 구독을 건다. 오류:
    // RegistryEditing::Start·EditDocument::Start의 오류. 문서 구독에서 실패했으면 다시 부를 수
    // 있다(RegistryEditing은 시작된 채 둔다).
    Result<void> Start() noexcept override;

    World& GetWorld() const noexcept {
        return world_;
    }

    // set을 레벨 패키지 집합으로 걸어 기록부의 패키지 dirty 추적을 켠다(편입한 Level의 레벨 패키지
    // — GetLevelAsset). set은 문서보다 오래 산다. 오류: Start 뒤·두 번째 호출 InvalidArgument.
    Result<void> TrackLevels(EditorPackageSet& set) noexcept;

    // level id를 편입한 Level을 그 레벨 패키지로 저장한다(LevelAssetsEditor SaveLevel — 성공하면
    // 집합이 dirty를 지우고 저장 수를 올린다, 기록부는 그대로라 저장 뒤에도 undo한다). lock은 쥔
    // 에셋 DB 잠금이다. 오류(진단은 failure): TrackLevels 전 NotReady, 기록부가 쉬지 않음(열린
    // Transaction·적용 중)·이 문서의 끌기·안전 지점 밖(World::IsSettled 거짓)·저장 전 hook 안
    // Busy, 그 id를 편입한 Level이 없음 NotFound, 그 밖은 SaveLevel의 오류. 검사 뒤 쓰기 전에 저장
    // 전 hook(SetSaveHook)을 부르고, 그 뒤 World가 정착하지 않았으면 Busy다.
    //
    // 사용 예:
    //   AssetDiagnostic failure;
    //   auto saved = document.SaveLevel(levelId, lock, &failure);
    //   if (!saved) { ... failure.code ... }
    Result<LevelSaveResult> SaveLevel(AssetId level, const AssetDatabaseLock& lock,
                                      AssetDiagnostic* failure = nullptr) noexcept;

    // 자동 저장 참여자다(19.7절 — AutosaveService::AddParticipant에 건다, RemoveParticipant 전에
    // 문서를 부수지 않는다). 막힘 = 기록부가 쉬지 않음·끌기·안전 지점 밖, 레벨 = TrackLevels 뒤 그
    // id를 편입한 Level이 있음, 사본 = SaveLevelCopy.
    //
    // 사용 예:
    //   (void)autosave.AddParticipant(document.Autosave());
    AutosaveParticipant& Autosave() noexcept {
        return *this;
    }

    // 저장 전 hook을 건다(40장 40.17절 1 — WorldSaveHook, 빈 hook이면 뗀다). SaveLevel·자동 저장
    // 사본이 검사 뒤 쓰기 전에 부른다. hook의 context는 걸린 동안 산다.
    void SetSaveHook(WorldSaveHook hook) noexcept {
        saveHook_ = hook;
    }

    // 물려받은 Text 질의 hook을 건다(Docs/Design/Localization 6.4절 "LZ5c2b" —
    // WorldInheritedTextHook, query가 null인 빈 hook이면 뗀다). InheritedTextId가 부른다. hook의
    // context는 걸린 동안 산다.
    void SetInheritedTextHook(WorldInheritedTextHook hook) noexcept {
        inheritedTextHook_ = hook;
    }

    // 놓은 prefab 인스턴스의 값 편집을 물어볼 곳을 건다(null이면 뗀다). 걸면 잠근 문서도 레벨이
    // 저장할 수 있는 편집은 받고, 인스턴스의 기본값은 원형의 값이 된다. 걸린 동안 산다(문서가 먼저
    // 사라지면 뗄 필요가 없다).
    void SetPlacedPrefabValues(detail::PlacedPrefabValues* values) noexcept {
        placedValues_ = values;
    }

    // 등록 hook의 답이다(hook이 없으면 null Guid — 물려받는 값을 모른다).
    Result<Guid> InheritedTextId(ObjectHandle target, PropertyPath path) const noexcept override;

    bool Contains(ObjectHandle object) const noexcept override;

    EditScope TargetScope(ObjectHandle object) const noexcept override;

    // Outliner에 보이지 않는 Actor(Level의 WorldSettings, 지형의 grass —
    // Actor::IsListedInOutliner)와 그 Component면 거짓이다(UE AWorldSettings::IsSelectable 거짓 —
    // Docs/Design/RocksStrata 24.5절 세부 14, 41장 41.5절 1). 판정(IsListedInEditor)이 실패하면
    // Warning 뒤 거짓이다.
    bool IsSelectable(ObjectHandle object) const noexcept override;

    // World Tick·hook 안이면(구조 진입 도중 — World::CheckSettle) 선택을 바꾸지 않는다(18.4절 기록
    // 3항 — 생성 단계보다 앞에 선택 단계가 기록되지 않게).
    Result<void> CheckSelectionEntry() const noexcept override;

    // Actor 표시 이름(label — 최상위 필드 하나)은 Actor::MaxLabelBytes를 넘으면 InvalidArgument다
    // (Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 3 — Actor::SetLabel과 같은 상한을
    // 모든 편집 경로에 건다, 명령은 DocumentRule로 거부한다).
    Result<void> CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                           const FieldValue& value) const noexcept override;

    // 놓은 prefab 인스턴스의 객체를 고치지 못하게 잠근다(Docs/Design/Prefab/38-Pf10Stages.ko.md
    // 16.45.16절). 잠그면 명령은 CommandIssue::PlacedPrefab으로 거부하고, 명령을 지나지 않는
    // EditObjects·InteractiveEdit도 Unsupported다. SetPlacedPrefabValues가 걸려 있으면 저장하지
    // 못하는 것만 거부한다. 되돌리기와 전파는 막지 않는다. 기본은 잠그지
    // 않는다. EditorLevelSession이 연 레벨에서만 켠다. 잠근 문서는 ChildActorComponent가 만든
    // 자식 Actor의 값도 CommandIssue::ChildActor로 거부한다(Docs/Design/EngineRuntime 47.13절).
    void SetPlacedPrefabsLocked(bool locked) noexcept;

    bool ArePlacedPrefabsLocked() const noexcept {
        return placedPrefabsLocked_;
    }

    // 잠근 인스턴스의 객체인데 고쳐 저장할 수 없으면 PlacedPrefab이다.
    CommandIssue TargetIssue(ObjectHandle object) const noexcept override;
    CommandIssue FieldIssue(ObjectHandle object, const EditQuery& query) const noexcept override;
    CommandIssue ValueIssue(ObjectHandle object, const FieldValue& value) const noexcept override;
    Result<bool> FindDefaultDifferences(ObjectHandle object, Span<const PropertyPath> paths,
                                        Span<bool> differs) noexcept override;
    // 놓은 인스턴스의 노드는 원형 값으로, 나머지는 노드 기준으로 되돌린다. 두 종류를 함께 주면
    // 편집도 둘이다(앞의 것이 실패하면 뒤의 것은 하지 않는다).
    Result<EditOutcome> RevertToDefault(Span<const ObjectHandle> targets, PropertyPath path,
                                        Allocator& scratch, EditOrigin origin) noexcept override;

    WorldDocument* AsWorldDocument() noexcept override {
        return this;
    }

    // Actor 임시 숨김이 바뀔 때마다 1 오른다(명령·undo·redo — Docs/Design/RocksStrata 44.4.2절 3).
    // 숨김은 문서 내용이 아니라 Revision은 그대로다. 구독자는
    // DocumentListener::OnVisibilityChanged를 받는다.
    uint64 VisibilityRevision() const noexcept {
        return visibilityRevision_;
    }

    // 새 Actor를 놓을 폴더의 id다(Docs/Design/RocksStrata 46.6절 — UE Actor Editor Context의
    // 폴더). 영이면 없다. ActorFolders::SetCurrent가 바꾸고, 저장하지 않으며, 문서와 함께 사라진다.
    // 폴더가 그 뒤 지워졌을 수 있으므로 쓰는 쪽은 ActorFolders::Current로 읽는다.
    const Guid& CurrentFolder() const noexcept {
        return currentFolder_;
    }

    // World의 목록 번호(World::OutlinerListRevision)가 앞에 본 것과 다르면 구독자에게 알린다.
    // 목록에서 빠진 Actor와 그 Component는 선택에서도 기록 없이 뺀다. 편집 World를 한 프레임 돌린
    // 쪽(EditorLevelSession)이 부른다.
    void SyncActorList() noexcept;

private:
    // 숨김 기록이 적용될 때 부른다.
    friend class detail::ActorVisibilityStep;
    friend class detail::CurrentFolderStep;

    void AssignCurrentFolder(const Guid& folder) noexcept {
        currentFolder_ = folder;
        NotifyCurrentFolderChanged();
    }

    void NoteVisibilityChanged() noexcept {
        ++visibilityRevision_;
        NotifyVisibilityChanged();
    }

    // EditGuard(FieldIssue로 답한다): 잠근 인스턴스와 자식 Actor의 객체만 거부한다.
    bool AllowsEdit(ObjectHandle object, const EditQuery& query) const noexcept override;
    bool ChecksResult(ObjectHandle object, Span<const EditItem> items) const noexcept override;
    bool AcceptsResult(ObjectHandle object, Span<const EditItem> items) const noexcept override;
    CommandIssue TakeResultIssue() noexcept override;

    // 잠근 인스턴스의 객체이고 물어볼 곳이 있는지다.
    bool AsksPlacedValues(ObjectHandle object) const noexcept;

    // PackageDirtyTracker(19.5절): object부터 Outer(Actor는 소속 Level)를 따라 처음 만나는 이 World
    // Level의 레벨 패키지다. 빈 AssetId(패키지 없는 Level)·Level 밖 객체는 거짓.
    bool PackageOf(ObjectHandle object, AssetId& package) const noexcept override;
    bool State(AssetId package, PackageDirtyState& state) const noexcept override;
    void SetDirty(AssetId package, bool dirty) noexcept override;

    // AutosaveParticipant(19.7절).
    bool AutosaveBlocked() noexcept override;
    bool OwnsLevel(AssetId id) const noexcept override;
    Result<void> WriteLevelCopy(AssetId id, StringView path,
                                AssetDiagnostic* failure) noexcept override;

    // 저장 전 hook을 부른다(없으면 성공): 돌아온 뒤 기록부가 쉬지 않거나 drag가 열렸으면 Fatal,
    // World가 정착하지 않았으면 Busy다.
    Result<void> RunSaveHook(AssetId level, bool copy) noexcept;

    // id를 편입한 Level을 level에 두고 참이다.
    bool FindLevel(AssetId id, ObjectHandle& level) const noexcept;

    Allocator& allocator_;
    World& world_;
    RegistryEditing editing_;
    EditorPackageSet* levels_ = nullptr;
    WorldSaveHook saveHook_{};
    WorldInheritedTextHook inheritedTextHook_{};
    // 저장 전 hook을 부르는 중인지다(같은 문서 저장 재진입 Busy).
    bool saving_ = false;
    bool placedPrefabsLocked_ = false;
    detail::PlacedPrefabValues* placedValues_ = nullptr;
    // AcceptsResult가 거부한 까닭이다. 편집이 끝나면 알린다.
    mutable CommandIssue resultIssue_ = CommandIssue::None;
    uint64 visibilityRevision_ = 0;
    // 마지막에 본 World::OutlinerListRevision이다.
    uint64 seenListRevision_ = 0;
    Guid currentFolder_{};
};

} // namespace rocks::editor
