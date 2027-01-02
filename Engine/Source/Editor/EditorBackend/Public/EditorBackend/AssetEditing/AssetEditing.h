#pragma once

#include <AssetDatabase/EditorPackageCloseGuard.h>
#include <AssetDatabase/EditorPackageUndoRetention.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditingListener.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHooks.h>
#include <EditorBackend/Documents/AutosaveParticipant.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Documents/PackageDirtyTracker.h>
#include <EditorBackend/RegistryEditing.h>
#include <Object/EditObjects.h>

namespace rocks::editor {

// EditorPackageSet 하나의 편집 기반이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.4절·
// 19.5절). 집합 Registry의 RegistryEditing(기록부 하나)을 소유하고, 기록부의 패키지 dirty
// 추적기(19.3절)와 집합의 닫기 guard가 된다. 그래서 편집이 dirty를 두고(저장 뒤 undo도 fence로
// 정확히), 서비스·명령이 집합을 직접 닫아도 기록부와 문서가 정리된다. 열린 에셋 패키지마다
// 문서(AssetDocument) 하나를 소유하고 EditDocuments에 등록한다. 쓴 경로의 override를
// 기록한다(Undo가 아닌 확정 편집 — RuntimeClassMetadata A5b, dirty는 기록부가 둔다). 자동 저장
// 참여자다(19.7절 — `Autosave()`를 AutosaveService::AddParticipant에 건다). 소유 스레드 전용이다.
//
// 수명: 집합이 Initialize된 뒤 만들고 집합·documents보다 먼저 부순다. 소멸자가 guard·추적기를 떼고
// 문서를 닫는다(끌기가 남은 문서는 Fatal — 셸이 먼저 끌기를 끝낸다).
//
// 사용 예:
//   AssetEditing editing(allocator, set, documents);
//   if (auto started = editing.Start(); !started) { return started; }
//   auto opened = editing.OpenDocument(heroId);
//   ... 명령으로 편집 ...
//   (void)editing.Save(heroId, lock);
class ROCKS_EDITORBACKEND_API AssetEditing final : private PackageDirtyTracker,
                                                   private EditorPackageCloseGuard,
                                                   private EditorPackageUndoRetention,
                                                   private EditObserver,
                                                   private AutosaveParticipant {
public:
    // preSave는 저장 전 hook 표다(Docs/Design/MaterialEditor 5.4절 — null이면 hook 없음). 이
    // 기반보다 오래 산다.
    AssetEditing(Allocator& allocator, EditorPackageSet& set, EditDocuments& documents,
                 TransactionLimits limits = {},
                 const AssetPreSaveHooks* preSave = nullptr) noexcept;
    ~AssetEditing();

    // 새 안쪽 객체를 고치는 함수의 테이블을 건다(InlineObjectInitializers, null이면 없음). 열린
    // 문서에도 바로 듣는다. 이 기반보다 오래 산다.
    void SetInlineObjectInitializers(const InlineObjectInitializers* initializers) noexcept;

    AssetEditing(const AssetEditing&) = delete;
    AssetEditing& operator=(const AssetEditing&) = delete;

    // 편집 기반을 시작하고 자신을 기록부 추적기·집합 닫기 guard·편집 관찰자로 건다. 오류: 이미
    // 시작했으면 InvalidArgument, 집합에 다른 guard가 있으면 Busy, RegistryEditing::Start의
    // 오류(Busy·OutOfMemory), 관찰자 추가 실패 OutOfMemory. 실패하면 다시 부를 수
    // 있다(RegistryEditing은 시작된 채 둔다).
    Result<void> Start() noexcept;

    bool IsStarted() const noexcept {
        return started_;
    }

    EditorPackageSet& Set() const noexcept {
        return set_;
    }

    RegistryEditing& Editing() noexcept {
        return editing_;
    }

    TransactionHistory& History() noexcept {
        return editing_.History();
    }

    const TransactionHistory& History() const noexcept {
        return editing_.History();
    }

    // 여러 에셋을 한꺼번에 고치는 조작(열린 채 재임포트 — Docs/Design/MeshEditor 10.11절)을 지금
    // 시작할 수 있는지다. 오류: 시작 전 NotReady, 문서 닫기 통지 중·기록부가 쉬지 않음(열린
    // Transaction·적용·통지 중)·어느 문서에 끝나지 않은 명령 끌기가 있음 Busy.
    //
    // 사용 예:
    //   if (auto idle = editing.CheckIdle(); !idle) { return idle; }
    Result<void> CheckIdle() const noexcept;

    // 자동 저장 참여자다(19.7절): 시작했고 기록부가 쉬지 않거나(열린 Transaction·적용·통지 중)
    // 문서 닫기 통지 중이거나 어느 문서에 끝나지 않은 명령 끌기가 있으면 미룬다. 에셋 패키지는
    // 집합의 WriteCopy가 쓰므로 레벨을 갖지 않는다.
    //
    // 사용 예:
    //   (void)autosave.AddParticipant(editing.Autosave());
    AutosaveParticipant& Autosave() noexcept {
        return *this;
    }

    // 열린 패키지 id의 문서다(이미 있으면 그것 — UE FindEditorForAsset). 읽기 전용 패키지는 문서도
    // 읽기 전용이다(명령이 ReadOnly로 거부한다). 오류: 시작 전 NotReady, 열리지 않음 NotFound,
    // 레벨 패키지(대표 에셋이 LevelAsset — World 문서로만 연다) InvalidArgument, 대표 에셋 조회
    // 오류, 문서 시작·등록 실패(OutOfMemory). 실패하면 문서를 남기지 않는다.
    Result<AssetDocument*> OpenDocument(AssetId id) noexcept;

    // id의 열린 문서다(없으면 null).
    AssetDocument* FindDocument(AssetId id) const noexcept;

    usize DocumentCount() const noexcept {
        return documents_.Size();
    }

    // 문서를 닫는다(패키지는 열린 채 — 19.5절): 기록부의 그 문서 선택 단계를 떼고
    // (TransactionHistory::DetachSteps — 효과 없는 기록은 빠진다) 구독자에게 알리고 등록을
    // 풀고 부순다. document는 그 뒤 쓰지 않는다. 오류: 이 기반의 문서가 아님 InvalidArgument,
    // 끝나지 않은 명령 끌기 Busy(셸이 EditCommands로 먼저 끝낸다), 기록부 적용·통지 중
    // Busy(아무것도 바꾸지 않는다).
    Result<void> CloseDocument(AssetDocument& document) noexcept;

    // 열린 패키지 id를 저장한다(19.5절). 앞검사(Busy — 아무것도 쓰지 않는다): 기록부의 열린
    // Transaction·적용·통지 중, 그 문서의 끝나지 않은 명령 끌기. 그 뒤 대표 객체 타입의 저장 전
    // hook(MaterialEditor 5.4절 — 표가 있고 그 타입이 등록됐을 때, warnings를 넘긴다)을 기록하지
    // 않는 편집 구간(BeginUnrecorded — undo·redo 목록 그대로) 안에서 부르고
    // EditorPackageSet::Save다(성공하면 집합이 저장 수를 올리고 dirty를 지운다 — 기록부는 그대로라
    // 저장 뒤에도 undo한다). hook이 실패하면 아무것도 쓰지 않고 Error 로그 한 줄과 그
    // 오류다(failure 진단은 code None·error·asset). 오류: 시작 전 NotReady, 앞검사 Busy, 대표 객체
    // 타입 조회 오류, 기록하지 않는 편집 구간을 열지 못함(그 오류 — hook을 부르지 않는다), hook의
    // 오류, 집합 Save의 오류(ExternalModification 포함 — failure 진단).
    //
    // id보다 먼저 저장해야 하는 패키지(EditorPackageSet::PendingSaves — 재임포트의 주 출력)가
    // 있으면 그 순서로 함께 저장하고 그 id를 alsoSaved에 둔다(Docs/Design/MeshEditor 10.10절 5).
    // 앞검사는 모든 대상에 먼저 하고, 하나라도 저장하지 못하면 id를 저장하지 않고 그 오류다(먼저
    // 저장한 것은 저장된 채이고 alsoSaved에 있다). options는 id에만 쓴다(함께 저장하는 것은 기본
    // 옵션이다 — 사용자가 id에 한 선택으로 다른 파일을 덮지 않는다). 다만 approvedDrops는
    // 패키지마다 한 승인이라 함께 저장하는 것에도 쓴다.
    Result<void> Save(AssetId id, const AssetDatabaseLock& lock,
                      const EditorSaveOptions& options = {},
                      Array<EditorWarning>* warnings = nullptr, AssetDiagnostic* failure = nullptr,
                      Array<AssetId>* alsoSaved = nullptr) noexcept;

    // 열린 패키지 id를 파일로 쓰기 전에 맞춘다: Save의 앞검사(Busy)와 저장 전 hook이다. 저장하지
    // 않고 사본을 쓰는 쪽(EditorPackageSet::WriteCopy)이 저장한 파일과 같은 내용을 얻게 먼저
    // 부른다(Docs/Design/RocksStrata 50.3절). hook이 의존 패키지를 열 수 있어 앞서 얻은
    // EditorPackageInfo 참조는 무효다. undo·redo 목록은 그대로다. 오류는 Save의 앞검사·hook과 같다.
    //
    // 사용 예:
    //   if (auto ready = editing.PrepareWrite(id); ready) { (void)set.WriteCopy(id, path); }
    Result<void> PrepareWrite(AssetId id, Array<EditorWarning>* warnings = nullptr,
                              AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 패키지 id를 닫는다(19.5절 — 앞검사를 모두 끝낸 뒤 바꾼다). dirty(저장하지 않은 새 패키지
    // 포함)면 discard가 참이어야 한다. 닫기는 집합 Close가 하고 guard가 기록부를 Reset하고 그
    // 패키지 문서를 닫는다. 오류: 시작 전 NotReady, 열리지 않음 NotFound, dirty인데 discard 거짓
    // InvalidArgument(진단 None), 집합 Close의 오류(다른 열린 패키지가 참조 ReferencedBy / Busy,
    // guard 앞검사 Busy — 기록부 열린 Transaction·적용·통지 중, 그 문서의 끌기).
    Result<void> ClosePackage(AssetId id, bool discard,
                              AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 패키지 id를 디스크에서 다시 읽는다(19.5절 다시 열기 — 외부 변경 반영). 닫을 집합은 id와
    // 그것을 전이적으로 참조하는 열린 패키지다(EditorPackageSet::Referencers). 그 집합을 함께
    // 닫고(guard가 기록부를 Reset하고 그 문서를 닫는다) 파일이 있던 것을 id 순으로 다시 연다(이미
    // 다른 것의 의존으로 열렸으면 건너뛴다). 새 handle이 생기므로 화면은 문서를 다시 연다. 닫을
    // 집합의 저장하지 않은 새 패키지는 버린다(다시 열지 않는다). warnings에는 열기 경고가 붙는다.
    // 오류: 시작 전 NotReady, 열리지 않음 NotFound, id가 저장하지 않은 새 패키지 InvalidArgument,
    // 닫을 집합에 dirty가 있는데 discard 거짓 InvalidArgument(진단 asset = id, related = 첫 dirty —
    // id 순), 앞검사 Busy(기록부 CheckIdle, 닫을 집합 문서의 끌기), Referencers·닫기의
    // 오류(아무것도 닫지 않았거나 닫기 규칙대로), 다시 열기의 오류(그 failure — 멈춘 뒤 남은 것은
    // 닫힌 채).
    //
    // 사용 예(외부 변경 — 깨끗한 패키지):
    //   if (auto reloaded = editing.Reload(heroId, false); !reloaded) { ... }
    Result<void> Reload(AssetId id, bool discard, Array<EditorWarning>* warnings = nullptr,
                        AssetDiagnostic* failure = nullptr) noexcept;

    // 문서 수명 구독자다. 통지 안에서 더하면 Fatal이고, 푸는 것은 통지 안에서도 되며 바로 듣는다.
    // 오류: 이미 있으면 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> AddListener(AssetEditingListener& listener) noexcept;
    void RemoveListener(AssetEditingListener& listener) noexcept;

private:
    // PackageDirtyTracker(19.3절): 객체의 Outermost가 열린 패키지면 그 id, 상태·dirty는 집합에서.
    bool PackageOf(ObjectHandle object, AssetId& package) const noexcept override;
    bool State(AssetId package, PackageDirtyState& state) const noexcept override;
    void SetDirty(AssetId package, bool dirty) noexcept override;

    // EditorPackageCloseGuard(19.5절): 기록부가 쉬고 그 패키지 문서에 끌기가 없어야 닫는다. 닫은
    // 뒤 기록부를 Reset하고(늘 — 다른 패키지 기록이 닫힌 객체를 고정할 수 있다) 문서를 닫는다.
    Result<void> CheckClose(Span<const AssetId> ids) noexcept override;
    void OnClosed(Span<const AssetId> ids) noexcept override;
    void OnContentReplaced(AssetId id) noexcept override;

    // EditorPackageUndoRetention(AssetSystem 23.4절): 기록부가 그 패키지를 건드린 기록의 범위다.
    BulkRetention RetentionOf(AssetId package) const noexcept override;

    // AutosaveParticipant(19.7절).
    bool AutosaveBlocked() noexcept override;

    // EditObserver: Undo가 아닌 확정 쓰기의 경로를 override로 기록한다.
    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;

    // id와 그것을 전이적으로 참조하는 열린 패키지를 out(id 순)에 둔다.
    Result<void> CollectReferencers(AssetId id, Array<AssetId>& out) noexcept;

    // ids 문서의 끌기가 있으면 Busy다.
    Result<void> CheckDrags(Span<const AssetId> ids) const noexcept;

    // documents_의 index를 찾는다(없으면 Size()).
    usize IndexOf(AssetId id) const noexcept;

    // 구독자마다 notify를 부른다. 그동안 문서·패키지 연산은 Busy다.
    template <typename Notify>
    void NotifyListeners(Notify&& notify) noexcept;

    // at의 문서를 알리고 등록을 풀고 부순다(선택 단계는 뗀 뒤).
    void DestroyDocument(usize at) noexcept;

    // 저장·사본 쓰기의 앞검사다: 시작 전 NotReady, 통지 중 Busy, 기록부 CheckIdle의 오류(끌기 중
    // 중간 값이 디스크에 남지 않게 한다).
    Result<void> CheckWriteReady() const noexcept;

    // 열린 문서 id에 끝나지 않은 명령 끌기가 있는지.
    bool IsDragging(AssetId id) const noexcept;

    // 열린 패키지 id 대표 객체의 설정을 정리하고(EditorPackageSet::NormalizeSettings — 명령줄의
    // asset-set과 같은 규칙) 그 타입의 저장 전 hook을 부른다. 둘 다 기록하지 않는 편집 구간
    // 안이다. 정리 hook도 저장 전 hook도 없는 타입이면 바뀌는 것이 없다.
    Result<void> RunPreSave(AssetId id, Span<const EditorApprovedDrop> approvedDrops,
                            Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept;

    Allocator& allocator_;
    const AssetPreSaveHooks* preSave_ = nullptr;
    const InlineObjectInitializers* initializers_ = nullptr;
    EditorPackageSet& set_;
    EditDocuments& registered_;
    RegistryEditing editing_;
    Array<UniquePtr<AssetDocument>> documents_;
    Array<AssetEditingListener*> listeners_;
    // 문서 닫기 통지 중이다(그 안의 문서·패키지 연산은 Busy, 구독 더하기는 Fatal).
    uint32 notifying_ = 0;
    bool observing_ = false;
    bool started_ = false;
};

} // namespace rocks::editor
