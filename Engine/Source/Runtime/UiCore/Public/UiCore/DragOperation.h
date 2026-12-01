#pragma once

#include <Base/TypeTraits.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Input/InputTypes.h>
#include <UiCore/DragEndReason.h>
#include <UiCore/DragOperationType.h>
#include <UiCore/DragOverReply.h>

namespace rocks::ui {

class Element;
struct DragEvent;

// 커서에서 장식 왼쪽 위까지의 기본 거리다(커서 그림을 가리지 않게 — 29.2절).
inline constexpr Vec2 DefaultDragDecoratorOffset{12, 12};

// 끌기 연산이다(Docs/Design/UiToolkit 29.2절 — UE FDragDropOperation). 끄는 내용(색·행·파일 등)을
// 파생 클래스가 가지고, OnDragDetected reply의 beginDrag로 Application에 넘긴다. 놓을 곳은
// DragOperationCast로 받을 형식인지 본다. Application이 SharedPtr로 끌기 동안 붙잡는다(끌기를
// 시작한 요소가 사라져도 연산은 산다 — 요소는 약한 참조로만 가진다).
//
// 사용 예:
//   class RowDragOperation final : public DragOperation {
//       ROCKS_UI_DRAG_OPERATION(RowDragOperation, DragOperation)
//   public:
//       usize row = 0;
//   };
//   PointerReply Row::OnDragDetected(const PointerEvent&) noexcept {
//       auto op = SharedPtr<RowDragOperation>::TryMake(allocator_);
//       return op ? PointerReply{.handled = true, .beginDrag = op.Value()} : PointerReply{};
//   }
class ROCKS_UICORE_API DragOperation {
public:
    using ThisClass = DragOperation;
    static const DragOperationType& StaticType() noexcept;
    virtual const DragOperationType& GetType() const noexcept;
    // T(ROCKS_UI_DRAG_OPERATION을 쓴 형식)이거나 그 파생인지다.
    template <typename T>
    bool IsA() const noexcept;

    DragOperation() noexcept = default;
    DragOperation(const DragOperation&) = delete;
    DragOperation& operator=(const DragOperation&) = delete;
    virtual ~DragOperation() noexcept;

    // 끌기 중 이동마다 부른다(놓을 곳 처리 뒤). 장식 내용을 바꿔도 된다(장식은 다시 측정된다).
    virtual void OnDragged(const DragEvent& event) noexcept;
    // 끝에 한 번 부른다. 놓은 끝(Dropped·NotHandled)의 event는 놓은 위치·수정키이고, Cancelled면
    // null이다. 경로 요소의 OnDragLeave 뒤에 온다.
    virtual void OnDropped(DragEndReason reason, const DragEvent* event) noexcept;
    // 끌기 중 커서다. 비우면 마지막 Over 응답으로 정한다(Accept는 놓을 곳 커서, 그 밖은
    // Unavailable — 29.1절).
    virtual Optional<input::MouseCursor> QueryCursor(DragOverReply last) const noexcept;
    // 커서 옆 장식이다(끌기 시작 때 한 번 — 빈 포인터면 장식 없음). 메모리가 모자라면 OutOfMemory를
    // 돌려준다(끌기는 장식 없이 계속된다).
    virtual Result<SharedPtr<Element>> MakeDecorator(Allocator& allocator) noexcept;
    // 커서에서 장식 왼쪽 위까지다(창 좌표).
    virtual Vec2 DecoratorOffset() const noexcept;
};

namespace detail {

inline bool SameDragOperationTypeName(const char* x, const char* y) noexcept {
    while (*x && *x == *y) {
        ++x;
        ++y;
    }

    return *x == *y;
}

// 주소가 같거나 부모 사슬 전체의 이름이 같으면 같은 형식이다(ElementType 규칙과 같다).
inline bool SameDragOperationType(const DragOperationType& a, const DragOperationType& b) noexcept {
    const DragOperationType* x = &a;
    const DragOperationType* y = &b;
    while (x && y) {
        if (x == y) {
            return true;
        }

        if (!SameDragOperationTypeName(x->name, y->name)) {
            return false;
        }

        x = x->parent;
        y = y->parent;
    }

    return x == y;
}

} // namespace detail

template <typename T>
bool DragOperation::IsA() const noexcept {
    static_assert(IsSameV<typename T::ThisClass, T>,
                  "Drag operation type is missing ROCKS_UI_DRAG_OPERATION");
    const DragOperationType& wanted = T::StaticType();
    for (const DragOperationType* type = &GetType(); type; type = type->parent) {
        if (detail::SameDragOperationType(*type, wanted)) {
            return true;
        }
    }

    return false;
}

// 끌기 연산 하향 변환이다(UE StaticCastSharedPtr + IsOfType). 형식이 아니면 nullptr이다.
//
// 사용 예(놓을 곳):
//   if (auto* row = DragOperationCast<RowDragOperation>(event.operation.Get())) { ... }
template <typename T>
T* DragOperationCast(DragOperation* operation) noexcept {
    return operation && operation->IsA<T>() ? static_cast<T*>(operation) : nullptr;
}

template <typename T>
const T* DragOperationCast(const DragOperation* operation) noexcept {
    return operation && operation->IsA<T>() ? static_cast<const T*>(operation) : nullptr;
}

} // namespace rocks::ui
