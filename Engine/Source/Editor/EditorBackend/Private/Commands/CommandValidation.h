#pragma once

#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditObjects.h>

// 명령 계층 공용 검사다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 —
// EditCommands· WorldCommands가 같은 1–5·8단계와 범위 규칙을 쓴다). 모듈 내부 전용이다.
namespace rocks::editor {

// 요청 번호를 담은 성공 결과다.
CommandResult StartResult(const CommandHeader& header) noexcept;

// 결과를 Rejected로 채운다(target은 거부한 대상 색인, error는 원인 오류).
void Reject(CommandResult& result, CommandIssue issue, uint32 target = NoTargetIndex,
            ErrorCode error = ErrorCode::None) noexcept;

// 결과를 Failed로 채운다(적용을 시작한 뒤의 실패).
void Fail(CommandResult& result, ErrorCode error) noexcept;

// 명령 진입 거부 오류의 이유다(WrongThread·ShuttingDown·Busy).
CommandIssue EntryIssue(ErrorCode error) noexcept;

// 값 명령 하나가 도는 동안 쥔 문서다. CheckDocument가 채우고 문서의 문(EditDocumentGate)이 있으면
// 연다. 소멸할 때 닫는다. 명령 함수의 지역 변수로만 쓴다.
class DocumentEntry final {
public:
    DocumentEntry() = default;

    ~DocumentEntry() {
        if (gate_ != nullptr) {
            gate_->Leave();
        }
    }

    DocumentEntry(const DocumentEntry&) = delete;
    DocumentEntry& operator=(const DocumentEntry&) = delete;

    // document를 쥐고 문을 연다. 오류: 문의 오류(쥐지 않는다).
    Result<void> Enter(EditDocument& document) noexcept {
        if (EditDocumentGate* gate = document.Gate(); gate != nullptr) {
            if (auto entered = gate->Enter(); !entered) {
                return entered;
            }

            gate_ = gate;
        }

        document_ = &document;
        return Result<void>::Success();
    }

    EditDocument* Get() const noexcept {
        return document_;
    }

    EditDocument* operator->() const noexcept {
        return document_;
    }

    EditDocument& operator*() const noexcept {
        return *document_;
    }

private:
    EditDocument* document_ = nullptr;
    EditDocumentGate* gate_ = nullptr;
};

// 18.6절 1–4단계다. 통과하면 document에 문서를 둔다. mutates면 읽기 전용 문서를 거부한다.
// allowInteractive면 진행 중인 끌기를 Busy로 보지 않는다(끌기 자신의 갱신). allowExclusive면 배타
// 상호작용을 Busy로 보지 않는다(그래프 bracket 자신의 갱신 — Docs/Design/NodeGraph 8.7절).
bool CheckDocument(const EditDocuments& documents, const CommandHeader& header, bool mutates,
                   EditDocument*& document, CommandResult& result, bool allowInteractive = false,
                   bool allowExclusive = false) noexcept;

// 값 명령의 1–4단계다. 위와 같고, 끝으로 문서의 문을 연다(열지 못하면 그 이유로 거부한다). 위의
// 것은 문이 있는 문서를 UnsupportedDocument로 거부한다.
bool CheckDocument(const EditDocuments& documents, const CommandHeader& header, bool mutates,
                   DocumentEntry& document, CommandResult& result,
                   bool allowInteractive = false) noexcept;

// 대상이 레벨에 놓은 prefab의 객체일 때 할 일이다. Allow는 객체를 고치지 않는 명령(Actor 복제,
// 임시로 숨기기)만 쓴다.
enum class PlacedTargets : uint8 {
    Refuse,
    Allow
};

// 18.6절 5단계다(대상 없음·handle·생존·문서 소속·EditDocument::TargetIssue). TargetIssue로 거부하면
// 문서 구독자에게 알린다.
bool CheckTargets(EditDocument& document, ObjectRegistry& registry,
                  const ObjectAccessContext& access, Span<const ObjectHandle> targets,
                  CommandResult& result, PlacedTargets placed = PlacedTargets::Refuse) noexcept;

// 놓은 prefab 인스턴스처럼 일부 값만 고칠 수 있는 대상의 path를 문서에 묻는다
// (EditDocument::FieldIssue). 막으면 거부하고 문서 구독자에게 알린다.
bool CheckFieldIssue(EditDocument& document, Span<const ObjectHandle> targets, PropertyPath path,
                     EditOrigin origin, CommandResult& result,
                     EditChangeKind kind = EditChangeKind::Committed) noexcept;

// 값 명령의 5단계다. CheckTargets에서 대상을 통째로 막는 대신 CheckFieldIssue로 path를 본다. path가
// 비면 대상만 본다(그 거부는 명령이 한다).
bool CheckValueTargets(EditDocument& document, ObjectRegistry& registry,
                       const ObjectAccessContext& access, Span<const ObjectHandle> targets,
                       PropertyPath path, EditOrigin origin, CommandResult& result,
                       EditChangeKind kind = EditChangeKind::Committed) noexcept;

// targets가 value를 받지 않으면(EditDocument::ValueIssue) 거부하고 문서 구독자에게 알린다.
bool CheckValueIssue(EditDocument& document, Span<const ObjectHandle> targets,
                     const FieldValue& value, CommandResult& result) noexcept;

// 18.6절 6단계의 필드 몫이다(경로 마디마다 — 노출·ReadOnly·canEdit·편집 위치·EnableIf). 값은 보지
// 않는다(끌기 시작은 값 없이 본다, EditContainer는 컨테이너 필드 경로로 본다). canEdit 질문 출처는
// origin이다(명령 머리 출처 — ToEditOrigin, 코어 진입점과 같은 출처로 묻는다, 40.11절).
// editedTogether는 같은 명령이 함께 고치는 최상위 필드다. 그 가운데 하나를 읽는 최상위 EnableIf는
// 보지 않는다(명령이 조건까지 정한다). 비지 않으면 함수 편집이라 노출이 없는 필드도 받는다. kind는
// canEdit에 묻는 변경 종류다.
bool CheckField(const EditDocument& document, ObjectRegistry& registry,
                const ObjectAccessContext& access, Allocator& allocator,
                Span<const ObjectHandle> targets, PropertyPath path, EditOrigin origin,
                CommandResult& result, Span<const Guid> editedTogether = {},
                EditChangeKind kind = EditChangeKind::Committed) noexcept;

// path의 끝 단계가 원소(Index)나 Map 값(Key)이면 대상마다 그 원소가 있는지 본다(쓰기 전에 모두 —
// 18.6절 STD23). fieldPath는 끝 선택자를 뗀 경로다. 없으면 InvalidValue로 거부한다.
bool CheckElement(ObjectRegistry& registry, const ObjectAccessContext& access,
                  Span<const ObjectHandle> targets, PropertyPath fieldPath, PropertyPath path,
                  CommandResult& result) noexcept;

// 기대 revision이 다르면 Conflict로 채우고 참이다(18.6절 8단계).
bool CheckRevision(const CommandHeader& header, const EditDocument& document,
                   CommandResult& result) noexcept;

// 명령이 연 범위를 닫는다(18.6절 범위 규칙 — 늘 End).
void CloseScope(TransactionHistory& history, uint64 id) noexcept;

// 경로 연산 결과의 EditObjects 쓰기 결과다(성공은 Written·changed, 실패는 NotWritten + 오류).
EditWrite WrittenOf(Result<void> done) noexcept;

// 경로 쓰기 검사(PathCheckWrite) 거부의 이유다(18.6절 6단계 형식 — ReadOnly·경로 thunk 없음·
// struct 통째 쓰기·검증 hook struct 안은 편집할 수 없음, 값 종류·enum·참조 타입은 형식, 그 밖의 값
// 거부는 값).
CommandIssue WriteCheckIssue(ErrorCode error, const PropertyPathFailure& failure) noexcept;

} // namespace rocks::editor
