#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/DocumentId.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <Object/EditObjects.h>

namespace rocks::editor {

// 명령 출처다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.5절). User는 코어
// EditOrigin::User(범위를 자른다), Script·Remote는 EditOrigin::Tool(그대로 쓴다 — EditorMetadata
// 규칙 6)이 된다. Remote는 문서가 AcceptsRemote일 때만 받는다.
enum class CommandOrigin : uint8 {
    User,
    Script,
    Remote,
};

// 명령 결과 상태다(18.5절). Conflict·Rejected는 아무것도 하지 않았고, Failed는 적용을 시작한 뒤의
// 실패다(쓴 것이 있으면 기록이 남는다).
enum class CommandStatus : uint8 {
    Success,
    Conflict,
    Rejected,
    Failed,
};

// 컨테이너 구조 변경 종류다(EditCommands::EditContainer — 18.6절 명령 표, Docs/Design/RocksStrata
// 29장 ST6b3b 세부 2). Add·Clear는 컨테이너 필드 경로, Insert·Delete·Duplicate는 원소 경로를
// 받는다. Insert·Duplicate는 배열만이다(UE도 Duplicate는 배열만).
enum class ContainerOp : uint8 {
    // 끝에 기본 원소(Set·Map은 기본 키 — 이미 있으면 거부)를 넣는다.
    Add,
    // 모든 원소를 지운다.
    Clear,
    // 그 원소 앞에 기본 원소를 넣는다.
    Insert,
    // 그 원소(Set·Map은 그 키)를 지운다.
    Delete,
    // 그 원소 값을 다음 자리에 복사해 넣는다.
    Duplicate,
};

// Rejected의 이유다(18.6절 검증 순서 — 가장 앞의 하나만 알린다).
enum class CommandIssue : uint8 {
    None,
    // 문서와 상태.
    UnknownDocument,
    WrongThread,
    Busy,
    ReadOnly,
    NotPermitted,
    TransactionMismatch,
    // Registry가 종료 중이다(코어 편집 진입 ShuttingDown).
    ShuttingDown,
    // Undo·Redo: 그 방향으로 적용할 Transaction이 없다.
    NoHistory,
    // Undo·Redo: undo 장벽에 막혔다(TransactionHistory::CanUndo의 Unsupported).
    UndoBarrier,
    // 대상.
    NoTargets,
    StaleTarget,
    NotInDocument,
    InvalidTarget,
    // 문서 종류: 그 명령을 받지 않는 문서다(구조 명령은 World 문서만).
    UnsupportedDocument,
    // 필드와 값.
    UnknownField,
    NotEditable,
    WrongScope,
    Disabled,
    TypeMismatch,
    InvalidValue,
    // 문서 고유 검증(EditDocument::CheckEdit).
    DocumentRule,
    // 대상이 레벨에 놓은 prefab 인스턴스의 객체다(IsPlacedPrefabObject). 그 인스턴스나
    // 대상에는 이 편집을 할 수 없다.
    PlacedPrefab,
    // 놓은 인스턴스에서 고칠 수 없는 값이다(레벨이 저장하지 못한다 — Docs/Design/Prefab/
    // 38-Pf10Stages.ko.md 16.45.17절 "막기(E8)"). 차례로 최상위 루트의 자리(인스턴스를 통째로
    // 옮긴다), Actor의 이름과 폴더(인스턴스가 갖는다), 인스턴스 밖의 객체를 가리키는 참조, 이벤트
    // 바인딩이다.
    PlacedPrefabTransform,
    PlacedPrefabIdentity,
    PlacedPrefabReference,
    PlacedPrefabEvent,
    // 놓은 인스턴스에서 받지 않는 부착이다: 인스턴스 밖과의 부착, 안쪽 Actor의 루트.
    PlacedPrefabAttachment,
    // 놓은 인스턴스의 루트 없는 Actor에 SceneComponent를 더하려 했다(새 루트가 된다).
    PlacedPrefabRoot,
    // 대상이 ChildActorComponent가 만든 자식 Actor의 객체다. 자식은 저장하지 않고 컴포넌트가 다시
    // 만들므로 고친 값이 남지 않는다.
    ChildActor,
};

// 명령 머리다(18.5절). transactionId가 0이면 명령이 자기 범위를 연다(열린 Transaction이 있으면 그
// 안에 중첩된다). 0이 아니면 열린 Transaction 번호와 같아야 한다.
struct CommandHeader {
    // 부른 쪽 번호다(결과에 그대로 돌려준다).
    uint64 requestId = 0;
    DocumentId document{};
    // AnyRevision이면 검사하지 않는다.
    uint64 expectedRevision = AnyRevision;
    uint64 transactionId = 0;
    CommandOrigin origin = CommandOrigin::User;
};

// 명령 결과다(18.5절).
// SetProperty가 대상 말고 함께 바꾼 것이다(컴포넌트의 Mobility —
// Docs/Design/WorldEditing.ko.md 3.1절 6항). 부른 쪽이 사용자에게 알린다.
struct CommandSideEffects {
    // Mobility가 함께 바뀐 부모와 자식의 수다.
    uint32 mobilityChanges = 0;
    // 부모가 Static이 될 수 없어 뗀 컴포넌트의 수와, 그 가운데 처음 것과 그 옛 부모다.
    uint32 detachedCount = 0;
    ObjectHandle detached{};
    ObjectHandle detachedFrom{};
};

struct CommandResult {
    uint64 requestId = 0;
    CommandStatus status = CommandStatus::Success;
    // Rejected의 이유다.
    CommandIssue issue = CommandIssue::None;
    // Failed의 오류, Rejected의 원인 오류(있으면 — DocumentRule·코어 거부)다.
    ErrorCode error = ErrorCode::None;
    // 성공·실패면 지금 revision(명령 뒤), Conflict면 지금 revision이다.
    uint64 revision = 0;
    // 거부한 대상의 색인이다(NoTargetIndex면 특정 대상이 아니다).
    uint32 targetIndex = NoTargetIndex;
    // BeginTransaction이 연 Transaction 번호다.
    uint64 transactionId = 0;
    // SetProperty의 객체별 결과다.
    EditOutcome outcome{};
    // Select의 결과다.
    SelectionOutcome selection{};
    // SpawnActor·AddComponent가 만든 객체다.
    ObjectHandle created{};
    // SetProperty가 대상 말고 함께 바꾼 것이다.
    CommandSideEffects sideEffects{};
    // User 출처 값을 편집 범위 안으로 잘랐다.
    bool clamped = false;

    bool IsSuccess() const noexcept {
        return status == CommandStatus::Success;
    }
};

// 상태·거부 이유의 영어 이름이다(로그·알림용 — 열거자 이름과 같다, 예 "Conflict", "WrongScope").
// 범위 밖 값은 "Unknown"이다.
//
// 사용 예:
//   Log::Warning(LogInspector, "The edit was rejected ({Issue})", CommandIssueName(result.issue));
ROCKS_EDITORBACKEND_API StringView CommandStatusName(CommandStatus status) noexcept;
ROCKS_EDITORBACKEND_API StringView CommandIssueName(CommandIssue issue) noexcept;

// 출처를 코어 편집 출처로 바꾼다.
constexpr EditOrigin ToEditOrigin(CommandOrigin origin) noexcept {
    return origin == CommandOrigin::User ? EditOrigin::User : EditOrigin::Tool;
}

// SetText가 만들 Text의 형태다(Docs/Design/Localization 6.4절 표 — 에셋 문구·번역 안 함·코드 문구).
enum class TextEditForm : uint8 {
    // 에셋 문구(Localized — 무작위 Guid id, 원문 파생 revision).
    Asset,
    // 번역 안 함(Invariant — Text::FromValue).
    Invariant,
    // 코드 문구 참조(CodeLiteral — 키로 지금 원문을 찾는다).
    Code,
    // 그 대상을 쓰지 않는다(대상별 요청에서 바꿀 것이 없는 대상 — Localize·Unlink처럼 형태가
    // 맞는 대상만 바꾸는 동작). 지금 값이 Text가 아니면 거부는 다른 형태와 같다.
    Keep
};

// SetText 요청이다. source는 Asset·Invariant의 원문(빈 글자면 빈 Text), key는 Code의 코드 문구
// 키다(다른 형태에서는 보지 않는다). 둘 다 호출 동안만 빌린다.
struct TextEditRequest {
    TextEditForm form = TextEditForm::Asset;
    StringView source;
    StringView key;
};

} // namespace rocks::editor
