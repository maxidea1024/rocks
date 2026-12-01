#include "DragChip.h"

#include "ChipDragOperation.h"
#include "DragDropReport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogDragChip{"UiDemo.DragDrop"};

} // namespace

DragChip::DragChip(GalleryContext& context, SharedPtr<TextShaper> shaper,
                   SharedPtr<DragDropStatus> status) noexcept
    : Element(context.allocator), context_(context), shaper_(Move(shaper)), status_(Move(status)),
      name_(context.allocator) {
}

Result<void> DragChip::Initialize(StringView name, ThemeSlot color) noexcept {
    auto block = MakeBlock(context_, name, color);
    if (!block) {
        return Result<void>::Failure(block.Error());
    }

    auto added = TryAddChild(block.Value());
    if (added) {
        added = name_.TryAssign(name);
    }

    return added;
}

StringView DragChip::Name() const noexcept {
    return name_.View();
}

Vec2 DragChip::ComputeDesiredSize(float) const noexcept {
    const Element* block = ChildAt(0);
    return block ? block->GetDesiredSize() : Vec2{};
}

Result<void> DragChip::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Element* block = ChildAt(0);
    return block ? block->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                 : Result<void>::Success();
}

PointerReply DragChip::OnPointerEvent(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Down && event.button == input::MouseButton::Left) {
        pressed_ = true;
        return {.handled = true, .capture = true, .detectDrag = true};
    }

    // 문턱 전에 놓으면 끌기가 아니라 클릭이다(16.2절).
    if (event.type == PointerEventType::Up && pressed_ &&
        event.button == input::MouseButton::Left) {
        pressed_ = false;
        StringBuilder<> text(context_.allocator);
        if (text.TryAppend("Clicked ") && text.TryAppend(name_.View())) {
            status_->Report(text.View());
        }

        return {.handled = true, .releaseCapture = true};
    }

    return Element::OnPointerEvent(event);
}

void DragChip::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    pressed_ = false;
    Element::OnPointerCaptureLost(source, user, pointer);
}

PointerReply DragChip::OnDragDetected(const PointerEvent&) noexcept {
    // 이동으로 놓이면 이 칩을 접는다(연산은 칩을 약한 참조로만 가진다).
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    auto made = SharedPtr<ChipDragOperation>::TryMake(context_.allocator, context_.allocator,
                                                      shaper_, WeakPtr<Element>(self));
    auto named = made ? made.Value()->SetName(name_.View()) : Result<void>::Failure(made.Error());
    if (!named) {
        Log::Warning(LogDragChip, "A chip drag could not start: {Error}",
                     ErrorCodeName(named.Error()));
        return {};
    }

    made.Value()->SetOnEnded(MakeEndedReporter(status_));
    return {.handled = true, .beginDrag = made.Value()};
}

} // namespace rocks::ui::gallery
