#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <EditorBackend/Documents/DocumentId.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Meta/EditorMetadata.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/EditObjects.h>

namespace rocks::editor {

class AssetDocument;
class EditDocumentGate;
class FieldSuggestions;
class InlineObjectEdits;
class WorldDocument;

// 필드 편집 위치 wanted(FieldEditorMeta::scope)가 대상 위치 target(EditDocument::TargetScope)에서
// 편집할 수 있는지다(Docs/Design/RocksStrata 29장 STD115 — 명령 6단계 WrongScope와 Inspector 숨김이
// 함께 쓰는 판정 하나). Any는 어디서나 된다.
//
// 사용 예:
//   if (!AllowsEditScope(field.editor->scope, document.TargetScope(object))) { /* 숨김·거부 */ }
constexpr bool AllowsEditScope(EditScope wanted, EditScope target) noexcept {
    return wanted == EditScope::Any || wanted == target;
}

// 편집 문서의 골격이다(18.3절): 번호, 내용 revision, 읽기 전용, 대상 소속 판정. 문서 하나는
// RegistryEditing 하나 위에 있다(World 문서는 World Registry를 혼자 쓴다). 열기·저장·수정 표시는
// ST4e다. 소유 스레드(게임 스레드) 전용이다.
//
// revision은 문서 내용이 바뀔 때마다 오른다: 편집 관찰자(OnAfterEdit의 changed·OnEditCancelled·
// OnUndoApplied의 쓰인 객체 — 문서 객체만)와 기록부 통지(TransactionEvent::contentChanged — 구조
// 단계 기록·적용·기록 없는 구조 진입)가 올린다. 선택은 내용이 아니라 올리지 않는다. World 실행
// API를 직접 부른 변경은 잡지 못한다(18.3절 한계). 기록부의 객체 교체 구간(15장 15.13절 2) 안의
// undo 적용은 구간을 닫는 통지에서 한 번 올린다(구독자가 아직 잇지 않은 handle을 보지 않게).
//
// 수명: Editing()보다 먼저 Stop해야 한다. 파생 클래스가 RegistryEditing을 소유하면 자기 소멸자
// 첫 줄에서 Stop을 부른다(기반 소멸자는 파생 멤버가 사라진 뒤 돌기 때문이다).
//
// 사용 예:
//   WorldDocument document(allocator, world);
//   if (auto started = document.Start(); !started) { return started; }
//   const uint64 seen = document.Revision();
//   ...
//   if (document.Revision() != seen) { /* 다시 읽는다 */ }
class ROCKS_EDITORBACKEND_API EditDocument : private EditObserver, private TransactionListener {
public:
    EditDocument(Allocator& allocator, RegistryEditing& editing) noexcept;
    virtual ~EditDocument();

    EditDocument(const EditDocument&) = delete;
    EditDocument& operator=(const EditDocument&) = delete;

    // 관찰자·기록부 구독을 건다(Editing()은 시작된 뒤여야 한다). 오류: 이미 시작했으면
    // InvalidArgument, 관찰자·구독 추가 실패(OutOfMemory). 실패하면 아무것도 걸지 않는다. 파생
    // 문서가 RegistryEditing을 소유하면 그것을 먼저 시작하도록 재정의한다.
    virtual Result<void> Start() noexcept;

    // 구독을 뗀다(시작하지 않았으면 아무것도 하지 않는다).
    void Stop() noexcept;

    DocumentId Id() const noexcept {
        return id_;
    }

    RegistryEditing& Editing() const noexcept {
        return editing_;
    }

    TransactionHistory& History() const noexcept {
        return editing_.History();
    }

    uint64 Revision() const noexcept {
        return revision_;
    }

    // 읽기 전용인지다(SetReadOnly 값 — 파생 문서가 원본 상태를 더할 수 있다: 에셋 문서는 패키지의
    // 읽기 전용을 매번 본다).
    virtual bool IsReadOnly() const noexcept {
        return readOnly_;
    }

    void SetReadOnly(bool readOnly) noexcept {
        readOnly_ = readOnly;
    }

    // Remote 출처 명령을 받는지다(기본 거짓 — 18.6절 3단계).
    bool AcceptsRemote() const noexcept {
        return acceptsRemote_;
    }

    void SetAcceptsRemote(bool accepts) noexcept {
        acceptsRemote_ = accepts;
    }

    // 명령이 드나들 때 부를 문이다(EditDocumentGate — 없으면 null, 기본). 문서보다 오래 산다.
    // 명령이 도는 동안 바꾸지 않는다.
    EditDocumentGate* Gate() const noexcept {
        return gate_;
    }

    void SetGate(EditDocumentGate* gate) noexcept {
        gate_ = gate;
    }

    // object가 이 문서의 살아 있는 객체인지다.
    virtual bool Contains(ObjectHandle object) const noexcept = 0;

    // object가 원형인지 배치 인스턴스인지다(EditorMetadata 7.3 (a) 강제 위치).
    virtual EditScope TargetScope(ObjectHandle object) const noexcept = 0;

    // 이 문서의 선택이다(18.4절).
    SelectionSet& Selection() noexcept {
        return selection_;
    }

    const SelectionSet& Selection() const noexcept {
        return selection_;
    }

    // object를 선택에 넣을 수 있는지다(UE AActor::IsSelectable — Docs/Design/RocksStrata 41장
    // 41.5절 1). 선택의 넣는 관문(SelectionSet — Replace·Add·Toggle의 새 원소, 명령 밖 Apply
    // 포함)이 거짓인 handle을 빼고 SelectionOutcome::unselectable로 센다(EditCommands::Select가
    // Warning). 기본은 참이다. World 문서는 WorldSettings 형 Actor면 거짓이다.
    //
    // 사용 예:
    //   if (!document.IsSelectable(actor)) { /* 고르지 않는다 */ }
    virtual bool IsSelectable(ObjectHandle object) const noexcept {
        (void)object;
        return true;
    }

    // 지금 선택을 바꿔도 되는지다(18.4절 기록 3항 — 구조 진입 도중이면 Busy). World 문서는 World
    // Tick·hook 안이면 Busy다. 기본은 통과다.
    virtual Result<void> CheckSelectionEntry() const noexcept {
        return Result<void>::Success();
    }

    // 글 필드에 제안할 값이다(없으면 null). 문서보다 오래 산다. 기본은 null이다.
    virtual const FieldSuggestions* Suggestions() const noexcept {
        return nullptr;
    }

    // 기록부 통지의 패키지 목록(TransactionEvent::packages)이 이 문서
    // 것인지다(Docs/Design/RocksStrata/ 19-EditDocuments.ko.md 19.3절 — 내용 변경 통지에서
    // revision을 올릴지). 빈 목록은 모름이다(참으로 본다). 기본은 참이다(기록부를 혼자 쓰는 문서).
    // 한 기록부를 나눠 쓰는 에셋 문서는 자기 패키지가 있을 때만 참이다.
    virtual bool ConcernsPackages(Span<const AssetId> packages) const noexcept {
        (void)packages;
        return true;
    }

    // 속성 안의 객체(Instanced 필드)를 만들고 지우는 방법이다. 이 문서가 다루지 않으면 null이다.
    virtual InlineObjectEdits* InlineObjects() noexcept {
        return nullptr;
    }

    // World 문서면 자신이다(구조 명령의 문서 종류 판정 — WorldCommands). 기본은 null이다.
    virtual WorldDocument* AsWorldDocument() noexcept {
        return nullptr;
    }

    // 에셋 문서면 자신이다(그래프 명령의 문서 종류 판정 — GraphCommands). 기본은 null이다.
    virtual AssetDocument* AsAssetDocument() noexcept {
        return nullptr;
    }

    // 이 문서에 걸린 끝나지 않은 명령 끌기 수를 바꾼다(EditCommands·GraphCommands bracket만
    // 부른다). 끌기가 남은 채 문서를 부수면 Fatal이다(끌기가 문서의 기록부·Registry를 쥔다 — 먼저
    // Commit·Cancel한다).
    void AdjustOpenDrags(int32 delta) noexcept;

    // 이 문서에 걸린 끝나지 않은 명령 끌기 수다(저장·닫기 앞검사 — 19장 19.5절).
    uint32 OpenDrags() const noexcept {
        return openDrags_;
    }

    // 대상 object의 편집을 통째로 막는 까닭이다(18.6절 5단계 — 명령의 대상 검사가 필드를 보기 전에
    // 묻는다). None이면 막지 않는다. 기본은 None이다.
    virtual CommandIssue TargetIssue(ObjectHandle object) const noexcept {
        (void)object;
        return CommandIssue::None;
    }

    // 대상 object에서 query 자리의 값 편집을 막는 까닭이다(값 명령의 대상 검사). None이면 막지
    // 않는다. 기본은 TargetIssue와 같다.
    virtual CommandIssue FieldIssue(ObjectHandle object, const EditQuery& query) const noexcept {
        (void)query;
        return TargetIssue(object);
    }

    // object에 value를 넣지 못하는 까닭이다. 넣을 값을 미리 아는 명령과 고르는 목록이 쓰기 전에
    // 묻는다. 기본은 None이다.
    virtual CommandIssue ValueIssue(ObjectHandle object, const FieldValue& value) const noexcept {
        (void)object;
        (void)value;
        return CommandIssue::None;
    }

    // object의 기본값을 이 문서가 정하면, paths마다 지금 값이 기본값과 다른지를 differs에 쓰고
    // 참이다. 거짓이면 노드 기준(AcquireObjectBaseline)과 견준다. 기본은 거짓이다. World 문서는
    // 놓은 prefab 인스턴스의 기본값을 원형의 값으로 답한다. 경로는 선택자 없는 필드 단계이고
    // differs는 paths와 길이가 같다. 오류: 구현의 오류(값을 읽지 못함, 할당 실패).
    //
    // 사용 예(Inspector의 되돌리기 화살표):
    //   auto answered = document.FindDefaultDifferences(target, paths.View(), differs);
    //   if (answered && !answered.Value()) { /* FindChangedFields로 견준다 */ }
    virtual Result<bool> FindDefaultDifferences(ObjectHandle object, Span<const PropertyPath> paths,
                                                Span<bool> differs) noexcept {
        (void)object;
        (void)paths;
        (void)differs;
        return Result<bool>::Success(false);
    }

    // targets의 path를 기본값으로 되돌린다(명령 ResetToDefault의 쓰기). 기본은
    // EditRevertToNodeBaseline이고 오류도 같다.
    virtual Result<EditOutcome> RevertToDefault(Span<const ObjectHandle> targets, PropertyPath path,
                                                Allocator& scratch, EditOrigin origin) noexcept;

    // 명령이 issue로 거부했다고 구독자에게 알린다(DocumentListener::OnEditRefused). 명령을 부르지
    // 않고 미리 거부하는 쪽(끌어 놓기, 폴더 옮기기)도 부른다. 그래야 까닭을 보이는 곳이 하나다.
    void NotifyEditRefused(CommandIssue issue) noexcept;

    // 문서 고유 편집 검증이다(18.6절 7단계 — 명령의 다른 검증을 모두 통과한 뒤, 쓰기 전). 실패하면
    // 명령이 DocumentRule로 거부하고 그 오류를 결과에 싣는다. value는 사용자 출처면 범위로 자른
    // 값이다. 기본은 통과다.
    virtual Result<void> CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                                   const FieldValue& value) const noexcept {
        (void)targets;
        (void)path;
        (void)value;
        return Result<void>::Success();
    }

    // 대상 target의 자리 path(Text 필드)가 물려받은 에셋 문구 id를 돌려준다(Docs/Design/
    // Localization 6.4절 "LZ5c2b" — Prefab 인스턴스가 원형에서 물려받은 값). 물려받지 않았으면 null
    // Guid다. 편집 명령 SetText가 id를 둘 수 있는 대상에만 묻고, 지금 id와 같으면 새 id를 준다.
    // 기본은 null Guid(물려받는 값이 없는 문서)이고, World 문서는 등록
    // hook(WorldInheritedTextHook)으로 답한다. 오류: 구현의 오류(예: 원형 본문을 읽지 못함
    // CorruptData, 할당 실패 OutOfMemory) — 그 명령이 그 오류로 실패하고 아무것도 쓰지 않는다.
    //
    // 사용 예:
    //   auto inherited = document.InheritedTextId(target, path);
    //   if (!inherited) { return inherited.Error(); }
    //   const bool fresh = inherited.Value() == currentId;
    virtual Result<Guid> InheritedTextId(ObjectHandle target, PropertyPath path) const noexcept {
        (void)target;
        (void)path;
        return Result<Guid>::Success(Guid{});
    }

    // revision 구독자를 더한다(이미 있으면 InvalidArgument, 할당 실패 OutOfMemory). Remove까지
    // 살아야 한다.
    Result<void> AddListener(DocumentListener& listener) noexcept;
    void RemoveListener(DocumentListener& listener) noexcept;

protected:
    // 구독자에게 표시 상태가 바뀌었다고 알린다(DocumentListener::OnVisibilityChanged — revision은
    // 그대로다).
    void NotifyVisibilityChanged() noexcept;
    // 구독자에게 현재 폴더가 바뀌었다고 알린다(DocumentListener::OnCurrentFolderChanged).
    void NotifyCurrentFolderChanged() noexcept;
    // 구독자에게 목록에 드는 Actor가 바뀌었다고 알린다(DocumentListener::OnActorListChanged).
    void NotifyActorListChanged() noexcept;

    // 방금 끝난 편집에서 쓴 값을 문서가 되돌린 까닭이다(EditGuard::AcceptsResult). 묻고 나면
    // None이다. 끄는 동안의 것은 알리지 않고, 확정한 편집의 것은 OnEditRefused로 알린다. 기본은
    // None이다.
    virtual CommandIssue TakeResultIssue() noexcept {
        return CommandIssue::None;
    }

private:
    friend class EditDocuments;

    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;

    // revision을 올리고 구독자에게 알린다.
    void Bump() noexcept;
    // 구독자마다 notify를 부른다(발행 중 추가는 다음부터, 제거는 즉시).
    template <typename Notify>
    void Publish(Notify&& notify) noexcept;

    RegistryEditing& editing_;
    EditDocumentGate* gate_ = nullptr;
    SelectionSet selection_;
    Array<DocumentListener*> listeners_;
    DocumentId id_{};
    uint64 revision_ = FirstRevision;
    uint32 openDrags_ = 0;
    uint32 emitting_ = 0;
    // 객체 교체 구간에서 미룬 revision 올리기가 있다(OnUndoApplied — 15장 15.13절 2).
    bool deferredBump_ = false;
    bool listenerRemoved_ = false;
    bool started_ = false;
    bool readOnly_ = false;
    bool acceptsRemote_ = false;
};

} // namespace rocks::editor
