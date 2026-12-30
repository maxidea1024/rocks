#include <UiWidget/Scrolling/ScrollBarWidget.h>
#include <UiWidget/Scrolling/ScrollBarWidget.generated.h>
#include <UiFramework/Scrolling/ScrollBar.h>

namespace rocks::ui {

ScrollBarWidget::ScrollBarWidget(Allocator& allocator) noexcept : scrolled_(allocator) {
}

Result<void> ScrollBarWidget::SetState(float offset, float thumbSize) noexcept {
    if (!math::IsFinite(offset) || !math::IsFinite(thumbSize) || thumbSize < 0 || thumbSize > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    thumbSize_ = thumbSize;
    offset_ = math::Clamp(offset, 0.0f, 1.0f - thumbSize);
    if (auto live = CachedElement()) {
        return StaticElementCast<ScrollBar>(*live).SetState(offset_, thumbSize_);
    }

    return Result<void>::Success();
}

float ScrollBarWidget::Offset() const noexcept {
    return offset_;
}

float ScrollBarWidget::ThumbSize() const noexcept {
    return thumbSize_;
}

void ScrollBarWidget::SetHorizontal(bool horizontal) noexcept {
    orientation_ = ToWidgetOrientation(!horizontal);
    if (auto live = CachedElement()) {
        StaticElementCast<ScrollBar>(*live).SetHorizontal(horizontal);
    }
}

Event<float>& ScrollBarWidget::OnScrolled() noexcept {
    return scrolled_;
}

Result<SharedPtr<Element>> ScrollBarWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    auto made = SharedPtr<ScrollBar>::TryMake(allocator, allocator);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    auto& bar = *made.Value();
    auto initialized = bar.SetState(offset_, thumbSize_);
    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    bar.SetHorizontal(!IsVertical(orientation_));
    bar.SetOnScrolled(Delegate<void(float)>::CreateLambda(
        [&objects, owner = Handle(), native = &bar](float value) noexcept {
            auto widget = objects.ResolveForWrite<ScrollBarWidget>(objects.OwnerAccess(), owner);
            if (widget) {
                auto* current = widget.Value().Get().Value();
                if (current->CachedElement().Get() == native) {
                    current->offset_ = value;
                    current->scrolled_.Broadcast({objects, objects.OwnerAccess(), owner}, value);
                }
            }
        }));
    return Result<SharedPtr<Element>>::Success(Move(made.Value()));
}

} // namespace rocks::ui
