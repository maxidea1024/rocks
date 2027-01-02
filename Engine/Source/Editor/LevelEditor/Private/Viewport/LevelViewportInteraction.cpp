#include "LevelViewportInteraction.h"

#include "LevelViewportGizmo.h"

#include <Core/Move.h>
#include <EditorViewport/EditorViewportSnapKeys.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Platform/Clock.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

ui::KeyChord ViewportModeChord(const EditorViewportKey& key) noexcept {
    return {.key = key.key,
            .shift = key.modifiers.shift,
            .control = key.modifiers.control,
            .alt = key.modifiers.alt,
            .super = key.modifiers.super};
}

} // namespace

void LevelViewportInteraction::SetOnClick(ClickHandler&& handler) noexcept {
    onClick_ = Move(handler);
}

void LevelViewportInteraction::SetOnMarquee(MarqueeHandler&& handler) noexcept {
    onMarquee_ = Move(handler);
}

void LevelViewportInteraction::SetYieldQuery(YieldQuery&& query) noexcept {
    yields_ = Move(query);
}

void LevelViewportInteraction::SetOnModeInput(ModeInputHandler&& handler) noexcept {
    onModeInput_ = Move(handler);
}

template <typename Call>
void LevelViewportInteraction::WithMode(const Call& call) noexcept {
    if (modes_ == nullptr || skipsModes_) {
        call(static_cast<EditorMode*>(nullptr));
        return;
    }

    EditorModeCall scope(*modes_);
    call(scope.Mode());
}

bool LevelViewportInteraction::HasModeTarget() const noexcept {
    return gizmo_.ModeTarget() != nullptr;
}

Optional<EditorViewportGizmoMode> LevelViewportInteraction::GizmoMode() const noexcept {
    return gizmo_.Mode();
}

void LevelViewportInteraction::NotifyModeInput(bool redraw) noexcept {
    onModeInput_.ExecuteIfBound(redraw);
}

void LevelViewportInteraction::DropBlockedDrag() noexcept {
    // 선택을 끄는 것은 셸이 Tryout을 시작하며 레벨 문서에서 거둔다. 모드의 대상은 자기 문서를 쓴다.
    if (press_ == PressOwner::Gizmo && modes_ != nullptr &&
        modes_->Block() != EditorModeBlock::None && gizmo_.CancelTargetDrag()) {
        press_ = PressOwner::Dropped;
    }
}

void LevelViewportInteraction::SkipModes(bool skips) noexcept {
    if (skips && !skipsModes_) {
        // 끝내는 도중 모드가 다른 모드를 켜면 WithMode가 끝날 때 바뀐다. 새 모드도 건너뛴다.
        WithMode([this](EditorMode* mode) noexcept {
            EndMode(mode);
            skipsModes_ = true;
        });
    }

    skipsModes_ = skips;
}

void LevelViewportInteraction::SetSnapKeys(EditorViewportSnapKeys& keys,
                                           const ui::CommandList& commands) noexcept {
    snapKeys_ = &keys;
    snapCommands_ = &commands;
}

void LevelViewportInteraction::EndMode(EditorMode* mode) noexcept {
    // 건너뛰는 동안 모드가 쥔 것은 없다. 끌던 선택은 이어진다.
    if (skipsModes_) {
        return;
    }

    DropBlockedDrag();
    if (press_ == PressOwner::Mode) {
        press_ = PressOwner::Dropped;
        mode->OnPressLost(view_);
    } else if (press_ == PressOwner::Gizmo) {
        press_ = PressOwner::Dropped;
        gizmo_.OnPressLost();
    }

    // Selection은 누름, 키, hover를 쥐지 않는다. 선택을 끄던 gizmo만 끝낸다.
    if (mode == nullptr) {
        return;
    }

    for (usize index = 0; index < input::KeyCount; ++index) {
        HeldKey& held = keys_[index];
        const KeyOwner owner = held.owner;
        if (owner == KeyOwner::None || owner == KeyOwner::Snap) {
            continue;
        }

        held.owner = KeyOwner::Dropped;
        if (owner == KeyOwner::Mode) {
            (void)mode->OnKey(view_, {.key = static_cast<input::Key>(index), .user = held.user});
        }
    }

    if (isModeHovered_) {
        isModeHovered_ = false;
        mode->OnHover(view_, {});
    }
}

void LevelViewportInteraction::RefreshHover() noexcept {
    // 단추를 누르고 있으면 뗀 뒤의 움직임이 다시 정한다.
    if (hover_ && press_ == PressOwner::None) {
        const Optional<EditorViewportPointer> pointer = hover_;
        OnHover(pointer);
    }
}

bool LevelViewportInteraction::OnKey(const EditorViewportKey& key) noexcept {
    const usize index = static_cast<usize>(key.key);
    if (index >= input::KeyCount) {
        return false;
    }

    HeldKey& held = keys_[index];
    const KeyOwner owner = held.owner;
    if (!key.down) {
        held.owner = KeyOwner::None;
        if (owner == KeyOwner::Mode) {
            WithMode([&](EditorMode* mode) noexcept {
                if (mode != nullptr) {
                    (void)mode->OnKey(view_, key);
                }
            });
            NotifyModeInput(true);
        } else if (owner == KeyOwner::Snap) {
            (void)snapKeys_->OnKey(key, *snapCommands_, gizmo_.Mode(),
                                   platform::MonotonicNanoseconds());
        }

        return owner != KeyOwner::None;
    }

    // gizmo를 끄는 동안에는 이미 쥔 키의 되풀이도 편집하지 않는다. 뗌은 위에서 그대로 준다.
    if (owner == KeyOwner::Dropped || owner == KeyOwner::Snap ||
        (owner != KeyOwner::None && press_ == PressOwner::Gizmo)) {
        return true;
    }

    // 선택을 끄는 동안 새로 누른 Alt는 마우스가 멈춰 있어도 gizmo가 받는다(61장 61.6절). 뗄
    // 때까지 버린다.
    if (press_ == PressOwner::Gizmo && !key.repeat &&
        (key.key == input::Key::LeftAlt || key.key == input::Key::RightAlt) &&
        gizmo_.OnAltPressed(key.modifiers.control)) {
        held = {.owner = KeyOwner::Dropped, .user = key.user};
        return true;
    }

    // 모드의 대상을 끄는 동안 Esc는 끌기 전으로 되돌린다. 단추와 이 키를 뗄 때까지 버린다.
    if (press_ == PressOwner::Gizmo && key.key == input::Key::Escape && gizmo_.CancelTargetDrag()) {
        press_ = PressOwner::Dropped;
        held = {.owner = KeyOwner::Dropped, .user = key.user};
        NotifyModeInput(true);
        return true;
    }

    const ui::KeyChord chord = ViewportModeChord(key);
    if (owner == KeyOwner::None) {
        if (yields_.IsBound() && yields_.Execute(chord)) {
            return false;
        }

        if (press_ == PressOwner::Gizmo) {
            return PressSnapKey(held, key);
        }
    }

    bool taken = false;
    WithMode([&](EditorMode* mode) noexcept {
        if (mode == nullptr) {
            return;
        }

        if (owner != KeyOwner::Command) {
            // 모드가 받는 동안 초점을 옮기면 뗌이 그 자리에서 온다. 그래서 부르기 전에 적는다.
            held = {.owner = KeyOwner::Mode, .user = key.user};
            taken = mode->OnKey(view_, key);
            if (taken || owner == KeyOwner::Mode) {
                return;
            }

            held.owner = KeyOwner::None;
        }

        const SharedPtr<const ui::CommandList> commands = mode->Commands();
        if (!commands) {
            return;
        }

        held = {.owner = KeyOwner::Command, .user = key.user};
        taken = commands->Process(chord, key.repeat);
        if (!taken && owner != KeyOwner::Command) {
            held.owner = KeyOwner::None;
        }
    });
    NotifyModeInput(taken);

    // 쥔 키의 되풀이는 이번에 받지 않았어도 다른 쪽에 가지 않는다.
    return taken || owner != KeyOwner::None || PressSnapKey(held, key);
}

bool LevelViewportInteraction::PressSnapKey(HeldKey& held, const EditorViewportKey& key) noexcept {
    if (snapKeys_ == nullptr ||
        !snapKeys_->OnKey(key, *snapCommands_, gizmo_.Mode(), platform::MonotonicNanoseconds())) {
        return false;
    }

    held = {.owner = KeyOwner::Snap, .user = key.user};
    return true;
}

bool LevelViewportInteraction::PressMode(EditorMode* mode,
                                         const EditorViewportPointer& pointer) noexcept {
    if (mode == nullptr) {
        return false;
    }

    // 모드가 받는 동안 초점을 옮기면 OnPressLost가 그 자리에서 온다. 그래서 부르기 전에 적는다.
    press_ = PressOwner::Mode;
    if (mode->OnPress(view_, pointer)) {
        return true;
    }

    press_ = PressOwner::None;
    return false;
}

bool LevelViewportInteraction::PressGizmo(const EditorViewportPointer& pointer) noexcept {
    press_ = PressOwner::Gizmo;
    if (gizmo_.OnPress(pointer)) {
        return true;
    }

    press_ = PressOwner::None;
    return false;
}

bool LevelViewportInteraction::OnPress(const EditorViewportPointer& pointer) noexcept {
    bool isTaken = false;
    bool isMode = false;
    WithMode([&](EditorMode* mode) noexcept {
        if (HasModeTarget()) {
            isTaken = PressGizmo(pointer) || (isMode = PressMode(mode, pointer));
        } else {
            isTaken = (isMode = PressMode(mode, pointer)) || PressGizmo(pointer);
        }
    });
    NotifyModeInput(isMode);
    return isTaken;
}

void LevelViewportInteraction::OnDrag(const EditorViewportPointer& pointer) noexcept {
    hover_ = pointer;
    DropBlockedDrag();
    if (press_ != PressOwner::Mode && press_ != PressOwner::Gizmo) {
        return;
    }

    WithMode([&](EditorMode* mode) noexcept {
        if (press_ == PressOwner::Gizmo) {
            gizmo_.OnDrag(pointer);
        } else if (mode != nullptr) {
            mode->OnDrag(view_, pointer);
        }
    });
    NotifyModeInput(false);
}

void LevelViewportInteraction::OnRelease(const EditorViewportPointer& pointer) noexcept {
    hover_ = pointer;
    DropBlockedDrag();
    const PressOwner owner = press_;
    press_ = PressOwner::None;
    if (owner != PressOwner::Mode && owner != PressOwner::Gizmo) {
        return;
    }

    WithMode([&](EditorMode* mode) noexcept {
        if (owner == PressOwner::Gizmo) {
            gizmo_.OnRelease(pointer);
        } else if (mode != nullptr) {
            mode->OnRelease(view_, pointer);
        }
    });
    NotifyModeInput(owner == PressOwner::Mode);
}

void LevelViewportInteraction::OnPressLost() noexcept {
    DropBlockedDrag();
    const PressOwner owner = press_;
    press_ = PressOwner::None;
    if (owner != PressOwner::Mode && owner != PressOwner::Gizmo) {
        return;
    }

    WithMode([&](EditorMode* mode) noexcept {
        if (owner == PressOwner::Gizmo) {
            gizmo_.OnPressLost();
        } else if (mode != nullptr) {
            mode->OnPressLost(view_);
        }
    });
    NotifyModeInput(owner == PressOwner::Mode);
}

bool LevelViewportInteraction::OnWheel(const EditorViewportPointer& pointer,
                                       float notches) noexcept {
    // 휠로 바꾸는 값이 끄는 중인 gizmo의 편집에 섞이지 않는다.
    if (press_ != PressOwner::None && press_ != PressOwner::Mode) {
        return false;
    }

    bool isTaken = false;
    WithMode([&](EditorMode* mode) noexcept {
        isTaken = mode != nullptr && mode->OnWheel(view_, pointer, notches);
    });
    if (isTaken) {
        NotifyModeInput(true);
    }

    return isTaken;
}

void LevelViewportInteraction::HoverMode(EditorMode* mode,
                                         const Optional<EditorViewportPointer>& pointer) noexcept {
    if (mode == nullptr || (!pointer && !isModeHovered_)) {
        return;
    }

    isModeHovered_ = pointer.HasValue();
    mode->OnHover(view_, pointer);
}

void LevelViewportInteraction::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    hover_ = pointer;
    WithMode([&](EditorMode* mode) noexcept {
        if (!HasModeTarget()) {
            HoverMode(mode, pointer);
            gizmo_.OnHover(pointer);
            return;
        }

        // gizmo가 먼저 잡을 자리에는 모드의 표시(브러시 등)를 두지 않는다.
        gizmo_.OnHover(pointer);
        const bool isOverGizmo = gizmo_.Hovered() != EditorViewportGizmoPart::None;
        HoverMode(mode, isOverGizmo ? Optional<EditorViewportPointer>() : pointer);
    });
    NotifyModeInput(false);
}

Optional<input::MouseCursor>
LevelViewportInteraction::Cursor(const EditorViewportPointer& pointer) const noexcept {
    const EditorMode* mode = modes_ != nullptr && !skipsModes_ ? modes_->Active() : nullptr;
    const bool isGizmo =
        press_ == PressOwner::Gizmo || (press_ == PressOwner::None && HasModeTarget() &&
                                        gizmo_.Hovered() != EditorViewportGizmoPart::None);
    if (mode != nullptr && !isGizmo && press_ != PressOwner::Dropped) {
        if (const Optional<input::MouseCursor> cursor = mode->Cursor(view_, pointer)) {
            return cursor;
        }
    }

    return gizmo_.Cursor(pointer);
}

void LevelViewportInteraction::OnClick(const EditorViewportClick& click) noexcept {
    bool isTaken = false;
    WithMode([&](EditorMode* mode) noexcept {
        isTaken = mode != nullptr && mode->OnClick(view_, click);
    });
    NotifyModeInput(isTaken);
    if (!isTaken) {
        onClick_.ExecuteIfBound(click);
    }
}

bool LevelViewportInteraction::OnPicked(const EditorViewportClick& click,
                                        const EditorPickedItem& item) noexcept {
    bool isTaken = false;
    WithMode([&](EditorMode* mode) noexcept {
        isTaken = mode != nullptr && mode->OnPicked(view_, click, item);
    });
    NotifyModeInput(isTaken);
    return isTaken;
}

void LevelViewportInteraction::OnMarquee(const EditorViewportMarquee& marquee) noexcept {
    bool isTaken = false;
    WithMode([&](EditorMode* mode) noexcept {
        isTaken = mode != nullptr && mode->OnMarquee(view_, marquee);
    });
    NotifyModeInput(isTaken);
    if (!isTaken) {
        onMarquee_.ExecuteIfBound(marquee);
    }
}

void LevelViewportInteraction::OnViewFocusLost() noexcept {
    if (snapKeys_ != nullptr) {
        snapKeys_->Cancel();
    }

    // 받은 누름과 키의 끝은 이미 왔다.
    gizmo_.OnViewFocusLost();
}

} // namespace rocks::editor
