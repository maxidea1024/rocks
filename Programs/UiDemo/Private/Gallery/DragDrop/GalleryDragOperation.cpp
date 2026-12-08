#include "GalleryDragOperation.h"

#include "../GalleryParts.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Styles/CoreIcons.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogGalleryDrag{"UiDemo.DragDrop"};
constexpr StringView MoveCaption = "Move ";
constexpr StringView CopyCaption = "Copy ";

} // namespace

GalleryDragOperation::GalleryDragOperation(Allocator& allocator,
                                           SharedPtr<TextShaper> shaper) noexcept
    : shaper_(Move(shaper)), name_(allocator), caption_(allocator) {
}

Result<void> GalleryDragOperation::SetName(StringView name) noexcept {
    return name_.TryAssign(name);
}

StringView GalleryDragOperation::Name() const noexcept {
    return name_.View();
}

void GalleryDragOperation::SetVerdict(Optional<bool> accepted) noexcept {
    const bool same = accepted.HasValue() == verdict_.HasValue() &&
                      (!accepted || accepted.Value() == verdict_.Value());
    if (!same) {
        verdict_ = accepted;
        UpdateDecorator();
    }
}

Optional<bool> GalleryDragOperation::Verdict() const noexcept {
    return verdict_;
}

void GalleryDragOperation::Observe(const DragEvent& event) noexcept {
    if (copy_ != event.modifiers.control) {
        copy_ = event.modifiers.control;
        UpdateDecorator();
    }
}

bool GalleryDragOperation::IsCopy() const noexcept {
    return copy_;
}

void GalleryDragOperation::RemoveFromSource() noexcept {
}

void GalleryDragOperation::SetOnEnded(EndedHandler&& handler) noexcept {
    ended_ = Move(handler);
}

DragDecorator* GalleryDragOperation::Decorator() const noexcept {
    return decorator_.Get();
}

void GalleryDragOperation::OnDragged(const DragEvent& event) noexcept {
    Observe(event);
}

void GalleryDragOperation::OnDropped(DragEndReason reason, const DragEvent*) noexcept {
    EndedHandler ended = Move(ended_);
    ended.ExecuteIfBound(reason, name_.View());
}

Result<SharedPtr<Element>> GalleryDragOperation::MakeDecorator(Allocator& allocator) noexcept {
    auto made = SharedPtr<DragDecorator>::TryMake(allocator, allocator, shaper_);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    auto ready = made.Value()->Initialize({.fontSize = NormalFontSize});
    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    decorator_ = made.Value();
    UpdateDecorator();
    return Result<SharedPtr<Element>>::Success(made.Value());
}

void GalleryDragOperation::UpdateDecorator() noexcept {
    if (!decorator_) {
        return;
    }

    // UE FDecoratedDragDropOp처럼 놓을 곳 판정은 아이콘, 동작은 글자다.
    Optional<VectorImageKey> icon{};
    if (verdict_) {
        icon = verdict_.Value() ? icons::MenuCheck : icons::CloseSmall;
    }

    caption_.Clear();
    auto updated = caption_.TryAppend(copy_ ? CopyCaption : MoveCaption);
    if (updated) {
        updated = caption_.TryAppend(name_.View());
    }

    if (updated) {
        updated = decorator_->SetText(Text::FromValue(caption_.View()));
    }

    if (updated) {
        updated = decorator_->SetIcon(icon);
    }

    if (!updated) {
        Log::Warning(LogGalleryDrag, "The drag decorator could not be updated: {Error}",
                     ErrorCodeName(updated.Error()));
    }
}

} // namespace rocks::ui::gallery
