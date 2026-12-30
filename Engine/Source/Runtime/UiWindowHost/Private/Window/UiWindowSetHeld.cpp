#include <UiWindowHost/Window/UiWindowSet.h>

#include <UiWindowHost/WindowHostLog.h>

#include <Core/Diagnostics/Log.h>

// UiWindowSet의 정지 프레임 몫이다(Docs/Design/SparksDebugger.ko.md 7절 DB-D18): 게임 스레드가
// 프레임 가운데에서 멈춰 있는 동안 창의 배치와 그리기만 돈다.
namespace rocks::ui {

namespace {

enum class HeldInput : uint8 {
    Hover, // 눌린 포인터가 없을 때만 지나간다
    Press, // UI에 가지 않는다. 동작 위에서 누르고 떼면 그 동작을 부른다
    Defer, // 정지가 끝난 뒤의 갱신에 넘긴다
    Drop
};

HeldInput JudgeHeldInput(const input::InputEvent& event) noexcept {
    switch (event.type) {
    case input::InputEventType::MouseMove:
    case input::InputEventType::MouseLeave:
        return HeldInput::Hover;
    case input::InputEventType::MouseDown:
    case input::InputEventType::MouseUp:
    case input::InputEventType::TouchBegan:
    case input::InputEventType::TouchEnded:
        return HeldInput::Press;
    // 정지 앞에 누른 키의 뗌, 입력 끊김과 팝업 닫기는 편집을 확정할 수 있다. IME 기록은 창이 이미
    // 쌓았으므로 버리면 순서가 어긋난다.
    case input::InputEventType::KeyUp:
    case input::InputEventType::GamepadState:
    case input::InputEventType::VirtualGamepadState:
    case input::InputEventType::PointerCaptureLost:
    case input::InputEventType::FocusLost:
    case input::InputEventType::TextInputMethod:
    case input::InputEventType::NonClientPressed:
        return HeldInput::Defer;
    case input::InputEventType::KeyDown:
    case input::InputEventType::Text:
    case input::InputEventType::MouseWheel:
    case input::InputEventType::TouchMoved:
        return HeldInput::Drop;
    }

    return HeldInput::Drop;
}

// 눌러 둔 포인터가 있는지다. 이때의 이동은 끌기라 값을 바꿀 수 있다.
bool HasPressedPointer(const Application& app) noexcept {
    bool pressed = app.HasAnyPointerCapture() || app.IsDragging(0) || app.IsExternalDragging();
    for (uint32 button = 0; button < input::MouseButtonCount; ++button) {
        pressed = pressed || app.IsPointerButtonDown(PointerSource::Mouse, 0, 0,
                                                     static_cast<input::MouseButton>(button));
    }

    return pressed;
}

} // namespace

void UiWindowSet::HoldFrames(HeldFrameActions&& actions) noexcept {
    if (holding_) {
        Log::Error(LogUiWindowHost, "The window frames are already held");
        return;
    }

    holding_ = true;
    heldActions_ = Move(actions);
    heldPress_ = {};
    // 창을 돌고 있는 자리면 그 창의 큐와 버퍼가 쓰이는 중이다.
    heldDrawing_ = frameUpdating_ && !modalFramePumping_ && !immediateRendering_ && !systemModal_ &&
                   !primary_.IsNull();
}

void UiWindowSet::ReleaseFrames() noexcept {
    // 초점, 팝업, 끌기는 건드리지 않았으므로 되돌릴 것이 없다. 미룬 이벤트는 다음 갱신이 먼저
    // 넣는다.
    holding_ = false;
    heldDrawing_ = false;
    heldActions_ = {};
    heldPress_ = {};
}

void UiWindowSet::DeferHeldInput(UiWindow& window, const input::InputEvent& event) noexcept {
    // 새 상태가 앞의 것을 대신하는 이벤트는 하나만 둔다(오래 멈춰 있어도 쌓이지 않는다). IME 기록은
    // 큰 번호가 앞 기록을 모두 처리한다.
    const bool release = event.type == input::InputEventType::KeyUp ||
                         event.type == input::InputEventType::MouseUp ||
                         event.type == input::InputEventType::TouchEnded;
    const bool gamepad = event.type == input::InputEventType::GamepadState ||
                         event.type == input::InputEventType::VirtualGamepadState;
    for (usize at = window.held_.Size(); at > 0 && !release; --at) {
        input::InputEvent& known = window.held_[at - 1];
        if (known.type == event.type && (!gamepad || known.gamepadIndex == event.gamepadIndex)) {
            known = event;
            return;
        }

        // 게임패드 상태만 다른 이벤트와의 순서가 상관없다.
        if (!gamepad) {
            break;
        }
    }

    if (auto kept = window.held_.TryPushBack(event); !kept) {
        Log::Warning(LogUiWindowHost,
                     "A window event was dropped while the frames are held: {Error}",
                     ErrorCodeName(kept.Error()));
    }
}

uint32 UiWindowSet::HeldActionAt(UiWindow& window, const input::InputEvent& event) const noexcept {
    const bool touch = event.type == input::InputEventType::TouchBegan ||
                       event.type == input::InputEventType::TouchEnded;
    if (!heldActions_.find.IsBound() || (!touch && !event.hasPointerPosition)) {
        return 0;
    }

    const Element* const hit = window.app_.HitTest(Vec2(event.x, event.y));
    return hit == nullptr ? 0 : heldActions_.find.Execute(window, *hit);
}

void UiWindowSet::TakeHeldPress(UiWindow& window, const input::InputEvent& event) noexcept {
    const bool touch = event.type == input::InputEventType::TouchBegan ||
                       event.type == input::InputEventType::TouchEnded;
    const uint32 pointer = touch ? 1 + event.touchIndex : 0;
    if (event.type == input::InputEventType::MouseDown ||
        event.type == input::InputEventType::TouchBegan) {
        window.heldPresses_.Add(event);
        if (touch || event.mouseButton == input::MouseButton::Left) {
            heldPress_ = {window.slot_, pointer, HeldActionAt(window, event)};
        }

        return;
    }

    if (!window.heldPresses_.Take(event)) {
        // 정지 앞에 누른 것이다. 끌기를 끝내는 일은 값을 바꾸므로 정지 뒤에 한다.
        DeferHeldInput(window, event);
        return;
    }

    if ((!touch && event.mouseButton != input::MouseButton::Left) ||
        heldPress_.window != window.slot_ || heldPress_.pointer != pointer) {
        return;
    }

    const uint32 action = heldPress_.action;
    heldPress_ = {};
    if (action != 0 && !event.cancelled && HeldActionAt(window, event) == action) {
        heldActions_.run.ExecuteIfBound(action);
    }
}

Span<const input::InputEvent>
UiWindowSet::FilterHeldInput(UiWindow& window, Span<const input::InputEvent> events) noexcept {
    filtered_.Clear();
    if (auto reserved = filtered_.TryReserve(events.Size()); !reserved) {
        Log::Warning(LogUiWindowHost,
                     "Window events were dropped while the frames are held: "
                     "{Error}",
                     ErrorCodeName(reserved.Error()));
        return {};
    }

    for (const input::InputEvent& event : events) {
        switch (JudgeHeldInput(event)) {
        case HeldInput::Hover:
            if (!HasPressedPointer(window.app_)) {
                // 자리를 미리 잡았으므로 실패하지 않는다.
                static_cast<void>(filtered_.TryPushBack(event));
            }

            break;
        case HeldInput::Press:
            TakeHeldPress(window, event);
            break;
        case HeldInput::Defer:
            if (!window.heldPresses_.Take(event)) {
                DeferHeldInput(window, event);
            }

            break;
        case HeldInput::Drop:
            window.heldPresses_.Add(event);
            break;
        }
    }

    return filtered_.View();
}

Span<const input::InputEvent>
UiWindowSet::FilterHeldReleases(UiWindow& window, Span<const input::InputEvent> events) noexcept {
    filtered_.Clear();
    if (auto reserved = filtered_.TryReserve(events.Size()); !reserved) {
        window.heldPresses_ = {};
        return events;
    }

    for (const input::InputEvent& event : events) {
        if (!window.heldPresses_.Take(event)) {
            static_cast<void>(filtered_.TryPushBack(event)); // 자리는 위에서 잡았다
        }
    }

    return filtered_.View();
}

void UiWindowSet::RouteHeldInput(UiWindow& window) noexcept {
    window.queue_.Clear();
    window.window_->TakeEvents(window.queue_);
    const Span<const input::InputEvent> events = FilterHeldInput(window, window.queue_.Events());
    window.app_.BeginFrame();
    window.stats_.Begin();
    // 큐가 넘쳤으면(버린 수가 달라졌다) 다음 보통 갱신이 입력을 정리한다. 그 일은 초점을 풀어
    // 편집을 확정하므로 여기서 하지 않는다.
    for (const input::InputEvent& event : events) {
        if (auto routed = window.adapter_.Route(event); !routed) {
            Log::Error(LogUiWindowHost, "Input routing failed: {Error}",
                       ErrorCodeName(routed.Error()));
        }
    }

    window.queue_.Clear();
    if (!HasPressedPointer(window.app_)) {
        if (auto moved = window.app_.SynthesizePointerMoves(); !moved) {
            Log::Error(LogUiWindowHost, "Synthesized pointer move failed: {Error}",
                       ErrorCodeName(moved.Error()));
        }
    }

    window.window_->SetMouseCursor(window.adapter_.MouseCursor());
    window.stats_.Mark(FrameStage::Input);
}

Result<bool> UiWindowSet::DrawHeldFrame() noexcept {
    if (!heldDrawing_) {
        return Result<bool>::Success(false);
    }

    // 실패한 정지는 더 그리지 않는다. 다음 Step이 같은 오류를 돌려준다.
    const auto fail = [this](ErrorCode error) noexcept {
        heldDrawing_ = false;
        return Result<bool>::Failure(error);
    };
    PumpFontDistanceFields();
    // Step의 공용 버퍼는 앞 Step의 대상을 아직 쥐고 있을 수 있다.
    UiDrawBuffer buffer(allocator_);
    bool painted = false;
    const usize count = windows_.SlotCount();
    for (usize i = 0; i < count; ++i) {
        const SlotHandle handle = windows_.HandleAt(i);
        if (handle.IsNull() || windows_[handle]->removePending_) {
            continue;
        }

        auto updated = Update(*windows_[handle], buffer);
        if (!updated) {
            buffer.DiscardPending();
            return fail(updated.Error());
        }

        painted |= updated.Value();
    }

    if (auto drawn = DrawFrame(buffer); !drawn) {
        return fail(drawn.Error());
    }

    return Result<bool>::Success(painted);
}

} // namespace rocks::ui
