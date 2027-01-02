#pragma once

#include <Base/Compiler.h>
#include <Object/EditObjects.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditUndoReferences.h"
#include "PropertyPathInternal.h"

#include <Base/PlacementNew.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>

// 편집이 값을 떠 두었다가 setter 없이 되쓰는 부분이다(Docs/Design/ChangeNotification.ko.md CN-D28).
// undo 적용, Interactive 취소, 편집 결과의 거부(EditGuard::AcceptsResult)가 함께 쓴다.
namespace rocks::detail {

inline constexpr LogCategory LogObjectEdit{"Object.Edit"};

// PreparedAttach 작업 배열이다(이동할 수 없는 형식이라 Array 대신 — 할당은 Reserve 한 번). Fresh가
// 앞 자리를 빈 준비로 되돌려 준다(대상마다 다시 쓴다).
class PreparedSlots {
public:
    explicit PreparedSlots(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    PreparedSlots(const PreparedSlots&) = delete;
    PreparedSlots& operator=(const PreparedSlots&) = delete;

    ~PreparedSlots() {
        for (usize index = count_; index > 0; --index) {
            slots_[index - 1].~PreparedAttach();
        }

        if (slots_) {
            (void)allocator_->Deallocate(slots_);
        }
    }

    // count 자리를 확보한다(한 번만 부른다 — 할당 실패 OutOfMemory).
    Result<void> Reserve(usize count) noexcept {
        if (count == 0) {
            return Result<void>::Success();
        }

        auto memory = allocator_->Allocate(sizeof(PreparedAttach) * count, alignof(PreparedAttach));
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        slots_ = static_cast<PreparedAttach*>(memory.Value());
        for (; count_ < count; ++count_) {
            ::new (slots_ + count_) PreparedAttach();
        }

        return Result<void>::Success();
    }

    // 처음 count 자리(확보한 수 이하)를 빈 준비로 되돌린 view다.
    Span<PreparedAttach> Fresh(usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            slots_[index].~PreparedAttach();
            ::new (slots_ + index) PreparedAttach();
        }

        return Span<PreparedAttach>(slots_, count);
    }

private:
    Allocator* allocator_;
    PreparedAttach* slots_ = nullptr;
    usize count_ = 0;
};

// 대상 하나를 원자 교환한다(CN-D19·CN-D28 — undo·Interactive 취소의 setter 없는 되쓰기): 모든
// 최상위 필드 자리를 준비(기록 상자 — CaptureUndoValue가 되쓰기 표시를 켰다: ReadOnly 허용, 검증
// hook 없이 — 기록 당시 유효했던 값)한 뒤 묶음 게시 하나에서 상자와 맞바꾼다. 참조 기록(plan이
// 있으면 — Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절)은 같은 묶음에 간선 변경과 새
// 대상 재확인을 선언하고 함께 바꾼다. 실패는 준비 단계와 구간 열기(새 대상이 죽었거나 기대 타입이
// 아님)에서만 나고 그때 아무것도 바꾸지 않는다(게시는 무할당 교환이고 서로 다른 최상위 필드의
// 자리는 겹치지 않는다 — 기록도 그대로다). 성공하면 상자·참조 기록에는 바꾸기 전 객체 값이
// 남는다. Apply·통지는 부르지 않는다(ApplyFields — 모든 교환 뒤).
Result<void> SwapTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, Span<const Guid> fields,
                        Span<DetachedValue* const> boxes, Span<PreparedAttach> prepared,
                        Span<const Guid> referenceFields = {},
                        Span<UndoReferenceValue* const> references = {},
                        detail::UndoReferencePlan* plan = nullptr) noexcept;

// 교환된 대상의 필드마다 Apply(CN-D13)를 부르고 notify면 필드 통지를 예약한다(열린 통지 묶음이면
// 묶음이 닫힐 때 — 모든 교환 뒤에 부른다, CN-D28). 교환 뒤라 객체 조회 실패는 계약 밖이다 — 원인을
// 남긴다.
void ApplyFields(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
                 Span<const Guid> fields, bool notify = true) noexcept;

// 객체의 최상위 필드들의 지금 값이다. 강한 참조를 담아 값 상자가 거절하는 필드는 참조 기록에 둔다.
// 두 목록은 저마다 더한 순서다.
struct EditStartValues {
    explicit EditStartValues(Allocator& allocator) noexcept
        : boxFields(allocator), boxes(allocator), boxPointers(allocator),
          referenceFields(allocator), records(allocator), recordPointers(allocator) {
    }

    // object의 field를 더한다. 어느 쪽도 담지 못하는 모양은 Unsupported다.
    Result<void> Add(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle object, Guid field) noexcept;

    Array<Guid> boxFields;
    Array<UniquePtr<DetachedValue>> boxes;
    // boxes 원소의 주소 목록이다(UndoTarget::values와 같은 view).
    Array<DetachedValue*> boxPointers;
    Array<Guid> referenceFields;
    Array<UniquePtr<UndoReferenceValue>> records;
    // records 원소의 주소 목록이다(UndoTarget::references와 같은 view).
    Array<UndoReferenceValue*> recordPointers;
};

} // namespace rocks::detail

#endif
