#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditObjects.h>

namespace rocks::editor {

// 열린 편집 문서의 프로세스 안 번호다(EditDocuments가 등록 때 준다 — 저장하지 않는다). 0은
// 없음이다.
struct DocumentId {
    uint64 value = 0;

    bool IsValid() const noexcept {
        return value != 0;
    }

    bool operator==(const DocumentId&) const noexcept = default;
};

// 명령 머리의 "revision을 검사하지 않음"이다(Docs/Design/RocksStrata/18-SelectionAndCommands.ko.md
// 18.3절). 문서 revision은 FirstRevision부터 오른다.
inline constexpr uint64 AnyRevision = 0;
inline constexpr uint64 FirstRevision = 1;

class EditDocument;

// 문서 revision 구독자다(Inspector·Outliner 갱신). 소유 스레드에서 revision이 오를 때마다 불린다.
// 발행 중 추가는 다음 발행부터, 제거는 즉시다(EditObservers와 같은 규칙).
class DocumentListener {
public:
    virtual void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept = 0;

protected:
    ~DocumentListener() = default;
};

// 편집 문서의 골격이다(18.3절): 번호, 내용 revision, 읽기 전용, 대상 소속 판정. 문서 하나는
// RegistryEditing 하나 위에 있다(World 문서는 World Registry를 혼자 쓴다). 열기·저장·수정 표시는
// ST4e다. 소유 스레드(게임 스레드) 전용이다.
//
// revision은 문서 내용이 바뀔 때마다 오른다: 편집 관찰자(OnAfterEdit의 changed·OnEditCancelled·
// OnUndoApplied의 쓰인 객체 — 문서 객체만)와 기록부 통지(TransactionEvent::contentChanged — 구조
// 단계 기록·적용·기록 없는 구조 진입)가 올린다. 선택은 내용이 아니라 올리지 않는다. World 실행
// API를 직접 부른 변경은 잡지 못한다(18.3절 한계).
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
    // InvalidArgument, 관찰자·구독 추가 실패(OutOfMemory). 실패하면 아무것도 걸지 않는다.
    Result<void> Start() noexcept;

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

    bool IsReadOnly() const noexcept {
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

    // object가 이 문서의 살아 있는 객체인지다.
    virtual bool Contains(ObjectHandle object) const noexcept = 0;

    // object가 원형인지 배치 인스턴스인지다(EditorMetadata 7.3 (a) 강제 위치).
    virtual EditScope TargetScope(ObjectHandle object) const noexcept = 0;

    // revision 구독자를 더한다(이미 있으면 InvalidArgument, 할당 실패 OutOfMemory). Remove까지
    // 살아야 한다.
    Result<void> AddListener(DocumentListener& listener) noexcept;
    void RemoveListener(DocumentListener& listener) noexcept;

private:
    friend class EditDocuments;

    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;

    // revision을 올리고 구독자에게 알린다.
    void Bump() noexcept;

    RegistryEditing& editing_;
    Array<DocumentListener*> listeners_;
    DocumentId id_{};
    uint64 revision_ = FirstRevision;
    uint32 emitting_ = 0;
    bool listenerRemoved_ = false;
    bool started_ = false;
    bool readOnly_ = false;
    bool acceptsRemote_ = false;
};

// 열린 문서 표다(18.3절). 등록이 DocumentId를 주고 명령이 번호로 문서를 찾는다. 등록한 문서는
// 해제 전에 Unregister해야 한다. 소유 스레드 전용이다.
class ROCKS_EDITORBACKEND_API EditDocuments {
public:
    explicit EditDocuments(Allocator& allocator) noexcept;
    ~EditDocuments();

    EditDocuments(const EditDocuments&) = delete;
    EditDocuments& operator=(const EditDocuments&) = delete;

    // 등록하고 번호를 준다(1부터 오르고 다시 쓰지 않는다). 오류: 이미 등록된 문서 InvalidArgument,
    // 할당 실패 OutOfMemory.
    Result<DocumentId> Register(EditDocument& document) noexcept;

    // 표에서 떼고 번호를 지운다(등록되지 않았으면 아무것도 하지 않는다).
    void Unregister(EditDocument& document) noexcept;

    // 번호의 문서다(없으면 null).
    EditDocument* Find(DocumentId id) const noexcept;

    usize Count() const noexcept {
        return documents_.Size();
    }

private:
    Array<EditDocument*> documents_;
    uint64 nextId_ = 1;
};

} // namespace rocks::editor
