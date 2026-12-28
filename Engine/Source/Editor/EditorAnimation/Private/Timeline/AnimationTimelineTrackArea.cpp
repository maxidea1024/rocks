#include "AnimationTimelineTrackArea.h"

#include <Core/Move.h>
#include <Input/InputEvent.h>
#include <ToolElements/Editing/ElementInput.h>
#include <ToolElements/Editing/ReplaceHandler.h>
#include <UiCore/DragEvent.h>

namespace rocks::editor {

AnimationTimelineTrackArea::AnimationTimelineTrackArea(Allocator& allocator) noexcept
    : ui::Overlay(allocator), allocator_(allocator) {
}

Result<void> AnimationTimelineTrackArea::Initialize() noexcept {
    if (menu_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    menu_ = Move(menu.Value());
    return Result<void>::Success();
}

void AnimationTimelineTrackArea::SetOnPressed(
    Delegate<void(const ui::PointerEvent&)>&& handler) noexcept {
    onPressed_ = Move(handler);
}

void AnimationTimelineTrackArea::SetOnKey(KeyHandler&& handler) noexcept {
    ui::ReplaceHandler(onKey_, Move(handler));
}

void AnimationTimelineTrackArea::SetDropHandler(AnimationTimelineDropHandler&& handler) noexcept {
    ui::ReplaceHandler(dropHandler_.over, Move(handler.over));
    ui::ReplaceHandler(dropHandler_.drop, Move(handler.drop));
    ui::ReplaceHandler(dropHandler_.leave, Move(handler.leave));
}

void AnimationTimelineTrackArea::SetMenuFactory(ui::MenuAnchor::MenuFactory&& factory) noexcept {
    if (!menu_) {
        return;
    }

    if (factory.IsBound()) {
        menu_->SetMenuFactory(Move(factory));
    } else {
        menu_->DisconnectMenu();
    }
}

Result<void> AnimationTimelineTrackArea::OpenMenu(Vec2 position, uint32 user) noexcept {
    const Optional<Vec2> local = ui::LocalPoint(*this, position);
    if (!menu_ || !local) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    menu_->Close();
    return menu_->OpenAt(*local, user, ui::FocusCause::Pointer);
}

ui::MenuAnchor* AnimationTimelineTrackArea::Menu() const noexcept {
    return menu_.Get();
}

bool AnimationTimelineTrackArea::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                                   ui::KeyChord chord) noexcept {
    const ui::KeyEvent key{.user = user, .input = event, .chord = chord};
    return (event.type == input::InputEventType::KeyDown && onKey_.IsBound() &&
            onKey_.Execute(key)) ||
           Overlay::OnPreviewKeyChord(user, event, chord);
}

ui::PointerReply
AnimationTimelineTrackArea::OnPreviewPointerDown(const ui::PointerEvent& event) noexcept {
    onPressed_.ExecuteIfBound(event);
    return Overlay::OnPreviewPointerDown(event);
}

ui::DragOverReply AnimationTimelineTrackArea::OnDragOver(const ui::DragEvent& event) noexcept {
    return dropHandler_.over.IsBound() ? dropHandler_.over.Execute(event)
                                       : Overlay::OnDragOver(event);
}

bool AnimationTimelineTrackArea::OnDrop(const ui::DragEvent& event) noexcept {
    return dropHandler_.drop.IsBound() ? dropHandler_.drop.Execute(event) : Overlay::OnDrop(event);
}

void AnimationTimelineTrackArea::OnDragLeave(const ui::DragEvent& event) noexcept {
    dropHandler_.leave.ExecuteIfBound(event);
    Overlay::OnDragLeave(event);
}

} // namespace rocks::editor
