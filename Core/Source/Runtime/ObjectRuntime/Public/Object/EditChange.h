#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Base/Guid.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectHandle.h>

// 편집 통지의 형식이다(Docs/Design/ChangeNotification.ko.md CN-D16 — 3.3절). 형식은 모든 빌드에
// 있고(함수표 칸·Registry 자리의 배치가 조합마다 같게), 편집 hook 감지·관찰자·편집 진입점은 에디터
// 데이터 빌드(ROCKS_WITH_EDITOR_DATA — CN-D26, Object/EditObjects.h)만이다.
namespace rocks {

class DetachedValue;

// 변경 종류다(UE EPropertyChangeType 대응 — 비트, 조합 허용).
enum class EditChangeKind : uint32 {
    // 종류 미정(UE Unspecified)이다.
    General = 0,
    // 확정 값(UE ValueSet)이다.
    Committed = 1u << 0,
    // 드래그 중의 값이다(끝나면 Committed가 이어진다).
    Interactive = 1u << 1,
    ElementAdded = 1u << 2,
    ElementRemoved = 1u << 3,
    Cleared = 1u << 4,
    ElementMoved = 1u << 5,
    ElementDuplicated = 1u << 6,
    ResetToDefault = 1u << 7,
    // 에셋 통합·reload로 참조가 바뀌었다(UE Redirected).
    ReferenceReplaced = 1u << 8,
    // 편집 가능 여부가 바뀌었다(UE ToggleEditable).
    EditabilityToggled = 1u << 9
};

constexpr EditChangeKind operator|(EditChangeKind left, EditChangeKind right) noexcept {
    return static_cast<EditChangeKind>(static_cast<uint32>(left) | static_cast<uint32>(right));
}

constexpr bool HasEditKind(EditChangeKind kind, EditChangeKind bit) noexcept {
    return (static_cast<uint32>(kind) & static_cast<uint32>(bit)) != 0;
}

// 편집 출처다. 관찰자가 거른다(override 기록은 User·Tool만 — 전파·undo 쓰기가 사용자 편집으로
// 잡히지 않게).
enum class EditOrigin : uint8 {
    // Inspector의 사용자 편집이다.
    User,
    // 원형 → 인스턴스 전파다(Prefab PF7).
    Propagation,
    // undo·redo 적용이다.
    Undo,
    // 명령·스크립트 도구다(asset-set).
    Tool
};

// 객체 하나의 쓰기 결과다(CN-D19 — 되돌리기처럼 비원자인 쓰기는 일부만 될 수 있다. Partial은 쓰인
// 것으로 다룬다 — Transaction이 기록한다).
enum class EditWriteState : uint8 {
    NotWritten,
    Partial,
    Written
};

// 원소 번호가 없음이다(EditItem·EditChange의 elementIndex 기본값).
inline constexpr uint32 NoEditElement = NumericLimits<uint32>::Max();

// 편집 항목 하나다: 바꾸는 경로(최상위 필드부터 — 하위 경로 포함)와 그 변경 종류.
struct EditItem {
    PropertyPath path;
    EditChangeKind kind = EditChangeKind::Committed;
    // 배열 원소 편집의 원소 번호다(CN-D16 개정 27 — UE FPropertyChangedEvent::GetArrayIndex):
    // ElementAdded는 새 원소, ElementRemoved는 지운 원소, ElementDuplicated는 원본(사본은 바로
    // 뒤)이고, 그때 path는 컨테이너 경로다. 끝에 더하기·값 편집·keyed 컨테이너·번호를 모르는 도구
    // 편집은 NoEditElement다.
    uint32 elementIndex = NoEditElement;
};

// 타입 hook(BeforeEdit·AfterEdit)이 받는 편집 하나(객체 하나 × 항목 하나)다. path는 호출자 버퍼를
// 가리키는 view라 hook 동안만 유효하다(보관하려면 복사한다). write·changed·cancelled·result는
// AfterEdit에서만 뜻이 있다.
struct EditChange {
    ObjectHandle object{};
    // 항목 경로의 최상위 필드다(path.steps[0].fieldId).
    Guid memberField{};
    PropertyPath path{};
    // 편집 항목 순번이다(EditRequest::items의 index).
    uint32 pathIndex = 0;
    EditChangeKind kind = EditChangeKind::General;
    // 배열 원소 편집의 원소 번호다(EditItem::elementIndex를 옮긴다 — 없으면 NoEditElement).
    uint32 elementIndex = NoEditElement;
    EditOrigin origin = EditOrigin::User;
    // 다중 선택의 순번과 같은 편집의 객체 수다.
    uint32 objectIndex = 0;
    uint32 batchSize = 0;
    EditWriteState write = EditWriteState::NotWritten;
    // 값이 바뀌었는지다(쓰기가 알린다).
    bool changed = false;
    // 쓰기 전에 취소됐는지다(뒤 객체의 BeforeEdit 실패·Interactive Cancel — Cancel이면 되돌린 뒤).
    bool cancelled = false;
    // 쓰기 실패면 그 오류다.
    ErrorCode result = ErrorCode::None;
};

// 편집 동반 필드 하나다(Docs/Design/ChangeNotification.ko.md CN-D31 — 관찰자는
// EditBatch::companions로 받는다). objectIndex는 그 편집의 objects 색인, field는 그 객체 형의
// 최상위 FieldId다.
struct EditCompanion {
    uint32 objectIndex = 0;
    Guid field{};
};

// 동반 필드 hook(CollectEditCompanions)이 받는 질문과 답이다(CN-D31 — UE는 Modify가 객체 전체를
// 기록해 PostEditChangeProperty가 함께 쓴 속성도 undo가 되돌린다). 형의 AfterEdit가 편집 항목 말고
// 다른 최상위 필드도 쓰면 그 필드를 편집 전에 Add로 알린다 — Transaction이 항목 필드와 같은
// 규칙으로 기록하고 Interactive Cancel이 함께 되쓴다. origin으로만 거르고 kind로 거르지 않는다:
// Interactive 편집은 Begin에서 kind Interactive로 한 번만 묻고 그 답을 Update·Commit의 AfterEdit가
// 쓰는 필드에도 쓴다(Committed일 때만 알리면 drag가 쓴 필드가 기록되지 않는다). hook 동안만
// 유효하다.
//
// 사용 예(덮어쓰기 가능 필드를 사용자가 바꾸면 덮어쓰기 표지도 쓴다):
//   Result<void> CollectEditCompanions(EditCompanions& out) const noexcept {
//       const EditChange& change = out.Change();
//       if (change.origin != EditOrigin::User && change.origin != EditOrigin::Tool) {
//           return Result<void>::Success();
//       }
//       return IsOverridable(change.memberField) ? out.Add(OverriddenFieldId)
//                                                : Result<void>::Success();
//   }
class EditCompanions {
public:
    EditCompanions(const EditChange& change, Array<Guid>& fields) noexcept
        : change_(change), fields_(fields) {
    }

    EditCompanions(const EditCompanions&) = delete;
    EditCompanions& operator=(const EditCompanions&) = delete;

    // 이 편집 항목이다(같은 편집의 BeforeEdit가 받는 값과 같다 — write 이하 칸은 뜻이 없다).
    const EditChange& Change() const noexcept {
        return change_;
    }

    // 함께 쓰는 최상위 FieldId를 더한다(형의 최상위 필드가 아니면 편집이 InvalidArgument로 실패한다
    // — 중복과 편집 항목 필드는 편집이 뺀다). 오류: 할당 실패 OutOfMemory.
    Result<void> Add(Guid field) noexcept {
        return fields_.TryPushBack(field);
    }

private:
    const EditChange& change_;
    Array<Guid>& fields_;
};

// 편집 가능 판정(CanEdit — UE CanEditChange)의 질문이다. path는 질문 동안만 유효하다. origin은 이
// 편집의 출처다(Docs/Design/ChangeNotification.ko.md CN-D17 개정 22 — 편집 진입점은 요청 출처,
// Inspector 행 잠금 질문은 User). 형은 출처를 보고 잠글 수 있다 — 예: 지형 region은 사용자·도구
// 편집만 잠그고 주인 → region 복사(Propagation)는 받는다(UE CopyProperty는 CanEditChange를
// 거치지 않는다).
struct EditQuery {
    Guid memberField{};
    PropertyPath path{};
    EditOrigin origin = EditOrigin::User;
    // 하려는 변경의 종류다. 기본값으로 되돌리기만 받는 거부가 이것으로 가린다.
    EditChangeKind kind = EditChangeKind::Committed;
};

// undo·redo가 객체 하나에 되쓴 필드들이다(AfterUndo — UE PostEditUndo, 관찰자 OnUndoApplied —
// Docs/Design/ChangeNotification.ko.md CN-D28). fields는 되쓴 최상위 FieldId, previous는 fields와
// 같은 순서의 상자 주소로 되돌리기 전 값을 담는다(교환 뒤 — UE PreEditUndo에서 기억하던 옛 상태를
// 비교할 때 쓴다). referenceFields는 되쓴 강한 참조 최상위 FieldId다(옛 참조 값은 넘기지 않는다 —
// hook은 지금 값을 읽는다, Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절). 모든 view는
// hook·관찰자 콜백 동안만 유효하다.
struct UndoEvent {
    ObjectHandle object{};
    Span<const Guid> fields{};
    Span<const DetachedValue* const> previous{};
    Span<const Guid> referenceFields{};
};

} // namespace rocks
