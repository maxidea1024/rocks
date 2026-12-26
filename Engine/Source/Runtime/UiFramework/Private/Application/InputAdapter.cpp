#include <UiFramework/Application/InputAdapter.h>

namespace rocks::ui {

InputAdapter::InputAdapter(Application& application) noexcept : application_(application) {
}

input::MouseCursor InputAdapter::MouseCursor() const noexcept {
    return hasPosition_ ? application_.QueryMouseCursor(position_, mouseUserId_)
                        : input::MouseCursor::Arrow;
}

Result<bool> InputAdapter::Route(const input::InputEvent& event) noexcept {
    return RouteWithin(event, {});
}

Result<bool> InputAdapter::RouteWithin(const input::InputEvent& event,
                                       const SharedPtr<Element>& scope) noexcept {
    const auto pointer = [&](PointerEvent value) noexcept {
        value.userId = event.userId;
        return application_.RoutePointerWithin(value, scope);
    };
    // 터치는 Input의 손가락 번호(touchIndex)를 pointer 번호로 쓴다. OS 취소(cancelled)는 Cancel이다
    // (Docs/Design/TouchInput.ko.md 3.1절).
    if (event.type == input::InputEventType::TouchBegan ||
        event.type == input::InputEventType::TouchMoved ||
        event.type == input::InputEventType::TouchEnded) {
        PointerEventType type = PointerEventType::Move;
        if (event.type == input::InputEventType::TouchBegan) {
            type = PointerEventType::Down;
        } else if (event.type == input::InputEventType::TouchEnded) {
            type = event.cancelled ? PointerEventType::Cancel : PointerEventType::Up;
        }

        return pointer(
            {type, Vec2(event.x, event.y), event.touchIndex, event.userId, PointerSource::Touch});
    }

    if (event.type == input::InputEventType::GamepadState) {
        // 버튼 변화와 스틱 navigation은 Application이 반영한다(Docs/Design/UiToolkit 20.8절).
        return application_.RouteGamepadState(event.userId, event.gamepadIndex, event.gamepad,
                                              scope);
    }

    if (event.type == input::InputEventType::MouseLeave) {
        hasPosition_ = false;
        // 닿아 있는 손가락의 hover는 그대로 둔다(20.18절).
        application_.ClearHover(PointerSource::Mouse, event.userId, 0);
        // 창 밖 커서로 합성 이동을 보내지 않는다(Win32는 capture가 없으면 창 밖 이동을 보내지
        // 않는다 — 20.14절).
        application_.ForgetPointer(event.userId);
        return Result<bool>::Success(false);
    }

    if (event.type == input::InputEventType::PointerCaptureLost) {
        // capture를 풀면 기억은 "다시 구함"이 된다 — 커서가 창 안에 남았으면 다음 합성 이동이
        // hover를 고치고, 창 밖이면 아무것도 맞히지 않는다(20.14절).
        application_.CancelPointers(PointerSource::Mouse);
        return Result<bool>::Success(false);
    }

    if (event.type == input::InputEventType::NonClientPressed) {
        application_.DismissPopups();
        return Result<bool>::Success(false);
    }

    if (event.type == input::InputEventType::FocusLost) {
        // 다른 창(다른 앱 포함)이 초점을 가져갔다 — 열린 메뉴·콤보·툴팁을 닫는다. 메뉴는 이 창 안
        // 팝업 층이라 메뉴로 초점이 가서 잃는 일은 없다(UE FMenuStack::OnWindowActivated — 메뉴가
        // 아닌 창이 활성화되면 DismissAll, 앱 전환은 FSlateApplication::OnApplicationActivated).
        application_.DismissPopups();
        application_.ResetGamepads();

        hasPosition_ = false;
        application_.ResetInput();
        return Result<bool>::Success(false);
    }

    if (event.type == input::InputEventType::TextInputMethod) {
        // IME 기록 마커다(Docs/Design/UiToolkit 19.2절). 이 자리에서 창의 기록을 문맥에 적용해 앞뒤
        // 키·문자 이벤트와 순서를 지킨다(확정 "한" 뒤의 Left는 확정 뒤에 움직인다).
        return Result<bool>::Success(application_.ProcessTextInput(event.textInputRecord));
    }

    if (event.type == input::InputEventType::KeyDown ||
        event.type == input::InputEventType::KeyUp || event.type == input::InputEventType::Text) {
        // 방향키·Tab은 초점 경로가 처리하지 않으면 Application의 창 단계가 navigation으로 바꾼다
        // (Docs/Design/UiToolkit 20.7절 — UE SWindow 단계와 같다). 창 초점의 navigation은 scope
        // 없는 라우팅만이다.
        auto routed = application_.RouteKeyWithin(event.userId, event, scope);
        if (!routed || routed.Value() || event.type != input::InputEventType::KeyDown) {
            return routed;
        }

        // 닫힌 툴팁을 키보드로 다시 연다(UE에 없음 — 9.1절 UW4t).
        if (event.key == input::Key::F1) {
            return Result<bool>::Success(application_.IsControlDown(event.userId) &&
                                         application_.ShowFocusToolTip(event.userId));
        }

        return routed;
    }

    if (event.type == input::InputEventType::MouseMove) {
        mouseUserId_ = event.userId;
        position_ = Vec2(event.x, event.y);
        hasPosition_ = true;
        PointerEvent move{PointerEventType::Move, position_};
        // 커서 잠금 중이면 창이 잰 이동량이다(23.5절 — 위치는 잠금 자리).
        if (event.relative) {
            move.hasDelta = true;
            move.delta = Vec2(event.deltaX, event.deltaY);
        }

        return pointer(move);
    }

    if (event.type == input::InputEventType::MouseWheel && event.hasPointerPosition) {
        mouseUserId_ = event.userId;
        position_ = Vec2(event.x, event.y);
        hasPosition_ = true;
    }

    if (event.type == input::InputEventType::MouseWheel && hasPosition_) {
        PointerEvent wheel{PointerEventType::Wheel, position_};
        wheel.wheel = event.wheel;
        return pointer(wheel);
    }

    if (event.type == input::InputEventType::MouseDown ||
        event.type == input::InputEventType::MouseUp) {
        if (event.hasPointerPosition) {
            mouseUserId_ = event.userId;
            position_ = Vec2(event.x, event.y);
            hasPosition_ = true;
        }

        if (!hasPosition_) {
            return Result<bool>::Success(false);
        }

        const PointerEventType type = event.type == input::InputEventType::MouseDown
                                          ? PointerEventType::Down
                                          : PointerEventType::Up;
        PointerEvent press{type, position_, 0, 0, PointerSource::Mouse, event.mouseButton};
        press.clickCount = event.clickCount;
        return pointer(press);
    }

    return Result<bool>::Success(false);
}

Result<void> InputAdapter::RouteBatch(Span<const input::InputEvent> events, Span<uint8> consumed,
                                      uint64 droppedCount) noexcept {
    if (events.Size() != consumed.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (droppedCount != droppedCount_) {
        // 배치를 버려도 IME 기록은 처리한다 — 가장 큰 마커 하나가 앞 기록을 모두 처리한다(19.2절).
        for (usize i = events.Size(); i > 0; --i) {
            if (events[i - 1].type == input::InputEventType::TextInputMethod) {
                (void)application_.ProcessTextInput(events[i - 1].textInputRecord);
                break;
            }
        }

        droppedCount_ = droppedCount;
        application_.ResetGamepads();

        hasPosition_ = false;
        application_.ResetInput();
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize i = 0; i < events.Size(); ++i) {
        auto routed = Route(events[i]);
        if (!routed) {
            return Result<void>::Failure(routed.Error());
        }

        consumed[i] = routed.Value() ? 1 : 0;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
