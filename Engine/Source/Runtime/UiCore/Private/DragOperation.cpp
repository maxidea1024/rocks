#include <UiCore/DragEvent.h>
#include <UiCore/DragOperation.h>

namespace rocks::ui {

const DragOperationType& DragOperation::StaticType() noexcept {
    static const DragOperationType type{"DragOperation", nullptr};
    return type;
}

const DragOperationType& DragOperation::GetType() const noexcept {
    return StaticType();
}

DragOperation::~DragOperation() noexcept = default;

void DragOperation::OnDragged(const DragEvent&) noexcept {
}

void DragOperation::OnDropped(DragEndReason, const DragEvent*) noexcept {
}

Optional<input::MouseCursor> DragOperation::QueryCursor(DragOverReply) const noexcept {
    return {};
}

Result<SharedPtr<Element>> DragOperation::MakeDecorator(Allocator&) noexcept {
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
}

Vec2 DragOperation::DecoratorOffset() const noexcept {
    return DefaultDragDecoratorOffset;
}

} // namespace rocks::ui
