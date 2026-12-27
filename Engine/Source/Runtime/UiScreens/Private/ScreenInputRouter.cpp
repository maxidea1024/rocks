#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiScreens/ScreenInputRouter.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogScreenInputRouter{"UiScreens"};

uint32 Mask(input::GamepadButton button) noexcept {
    return button < input::GamepadButton::Count ? uint32{1} << static_cast<uint32>(button) : 0;
}
} // namespace

ScreenInputRouter::ScreenInputRouter(Allocator& allocator, Application& application,
                                     ScreenContainer& screens) noexcept
    : app_(application), screens_(screens), adapter_(application), mappings_(allocator),
      keyScratch_(allocator), keylessLogged_(allocator), injectWarned_(allocator) {
}

Result<void> ScreenInputRouter::AddMapping(ScreenActionMapping mapping) noexcept {
    if (routing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (mapping.action == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize insertion = mappings_.Size();
    for (usize i = 0; i < mappings_.Size(); ++i) {
        const auto& other = mappings_[i];
        if (other.domain == mapping.domain && other.action == mapping.action) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        if (insertion == mappings_.Size() && other.priority < mapping.priority) {
            insertion = i;
        }
    }

    return mappings_.TryInsert(mapping, insertion);
}

Result<void> ScreenInputRouter::RemoveMapping(Guid domain, Guid action) noexcept {
    if (routing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize i = 0; i < mappings_.Size(); ++i) {
        if (mappings_[i].domain == domain && mappings_[i].action == action) {
            return mappings_.TryRemoveAt(i);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Span<const ScreenActionMapping> ScreenInputRouter::Mappings() const noexcept {
    return mappings_.View();
}

void ScreenInputRouter::SetActionKeys(const ScreenActionKeys* keys) noexcept {
    actionKeys_ = keys;
}

void ScreenInputRouter::Abandon() noexcept {
    abandoned_ = true;
}

void ScreenInputRouter::SetInputHost(ScreenInputHost* host,
                                     const Optional<ScreenInputConfig>& applied) noexcept {
    inputHost_ = host;
    appliedConfig_ = host != nullptr ? applied : Optional<ScreenInputConfig>{};
}

bool ScreenInputRouter::ApplyInputConfig() noexcept {
    if (!inputHost_) {
        return false;
    }

    const ScreenInputConfig next = screens_.InputConfig();
    if (appliedConfig_ && *appliedConfig_ == next) {
        return false;
    }

    // 앞선 값이 없으면 무시하지 않던 상태다 — true를 부른 적 없이 false를 부르지 않는다
    // (1888–1899행).
    const bool oldIgnoreMove = appliedConfig_ && appliedConfig_->ignoreMove;
    const bool oldIgnoreLook = appliedConfig_ && appliedConfig_->ignoreLook;
    // 앞선 값이 없으면 GameAndMenu다(UE GetActiveInputMode 기본 인자 ECommonInputMode::All —
    // CommonUIActionRouterBase.h 94행).
    const ScreenInputMode oldMode =
        appliedConfig_ ? appliedConfig_->mode : ScreenInputMode::GameAndMenu;
    appliedConfig_ = next;
    if (oldIgnoreMove != next.ignoreMove) {
        inputHost_->SetIgnoreMoveInput(next.ignoreMove);
    }

    if (oldIgnoreLook != next.ignoreLook) {
        inputHost_->SetIgnoreLookInput(next.ignoreLook);
    }

    // Menu로 들어가면 눌린 채 남은 게임 입력을 푼다(1901–1906행). 이 호출은 다음 입력을 처리하기
    // 앞이다(Route 맨 앞 또는 호스트의 프레임 시작). 눌린 UI 패드 키·아날로그 반복도 푼다.
    if (next.mode != oldMode) {
        if (next.mode == ScreenInputMode::Menu) {
            inputHost_->FlushPressedKeys();
        }

        app_.CancelGamepadKeys(screens_.UserId());
    }

    // viewport capture·잠금·커서와 PC 커서 표시다(1907–1985행).
    inputHost_->ApplyViewportInput(next, device_ == ScreenInputDevice::Touch);
    return true;
}

Result<SharedPtr<ScreenDeviceState>> ScreenInputRouter::ObserveDevice() noexcept {
    if (!deviceState_) {
        auto state = SharedPtr<ScreenDeviceState>::TryMake(mappings_.GetAllocator(),
                                                           mappings_.GetAllocator(), device_);
        if (!state) {
            return state;
        }

        if (auto shared = ShareDevice(Move(state.Value())); !shared) {
            return Result<SharedPtr<ScreenDeviceState>>::Failure(shared.Error());
        }
    }

    return Result<SharedPtr<ScreenDeviceState>>::Success(deviceState_);
}

Result<void> ScreenInputRouter::ShareDevice(SharedPtr<ScreenDeviceState> state) noexcept {
    if (!state) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (routing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (state.Get() == deviceState_.Get()) {
        return Result<void>::Success();
    }

    // 상태가 바뀌면(입력 관찰이든 바깥 SetDevice든) 라우터 장치와 알림을 맞춘다. 상태는 패드
    // 이름만 바뀌어도 알리므로(51.7절 UG3a 3항) 장치가 실제로 바뀐 것만 넘긴다.
    auto subscribed = state->OnChanged().TryAddLambda([this](ScreenInputDevice device) noexcept {
        if (device_ == device) {
            return;
        }

        device_ = device;
        deviceChanged_.ExecuteIfBound(device);
    });
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    if (deviceState_) {
        deviceState_->OnChanged().Remove(deviceSubscription_);
    }

    deviceSubscription_ = subscribed.Value();
    deviceState_ = Move(state);
    if (device_ != deviceState_->Device()) {
        device_ = deviceState_->Device();
        deviceChanged_.ExecuteIfBound(device_);
    }

    return Result<void>::Success();
}

ScreenInputRouter::~ScreenInputRouter() noexcept {
    if (deviceState_) {
        deviceState_->OnChanged().Remove(deviceSubscription_);
    }
}

ScreenInputDevice ScreenInputRouter::Device() const noexcept {
    return device_;
}

void ScreenInputRouter::SetOnDeviceChanged(Delegate<void(ScreenInputDevice)>&& callback) noexcept {
    deviceChanged_ = Move(callback);
}

void ScreenInputRouter::Observe(ScreenInputDevice device) noexcept {
    // 상태가 있으면 상태가 기준이다 — 구독이 device_와 알림을 맞춘다(바깥 SetDevice 뒤에도 어긋나지
    // 않게).
    if (deviceState_) {
        deviceState_->SetDevice(device);
        return;
    }

    if (device_ != device) {
        device_ = device;
        deviceChanged_.ExecuteIfBound(device);
    }
}

Result<bool> ScreenInputRouter::Dispatch(Span<const input::InputKey> pressed) noexcept {
    // 앞 단계의 처리기가 플레이어를 지웠으면 지운 플레이어의 화면 동작을 부르지 않는다.
    if (abandoned_) {
        return Result<bool>::Success(true);
    }

    // 처리기가 원천을 바꿔도 이 사건은 처음 원천으로 맞춘다(다음 사건부터 — SetActionKeys).
    const ScreenActionKeys* source = actionKeys_;
    if (source == nullptr || pressed.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    for (const auto& mapping : mappings_) {
        keyScratch_.Clear();
        if (auto keys = source->KeysFor(mapping.action, keyScratch_); !keys) {
            return Result<bool>::Failure(keys.Error());
        }

        if (keyScratch_.IsEmpty()) {
            // context가 아직 들지 않았으면 정상일 수 있다 — action마다 한 번만 남긴다.
            bool logged = false;
            for (const Guid& action : keylessLogged_) {
                logged = logged || action == mapping.action;
            }

            if (!logged && keylessLogged_.TryPushBack(mapping.action)) {
                Log::Debug(LogScreenInputRouter,
                           "Screen action {High}:{Low} has no key in the current input "
                           "bindings; it matches no press",
                           mapping.action.high, mapping.action.low);
            }

            continue;
        }

        bool matched = false;
        for (const input::InputKey& key : keyScratch_) {
            for (const input::InputKey& press : pressed) {
                matched = matched || key == press;
            }
        }

        if (!matched) {
            continue;
        }

        // generic이 아닌 동작은 화면 콜백 대신 게임 입력 액션으로 주입한다 — 활성 화면에 그
        // 바인딩이 있을 때만이다(UE UIActionRouterTypes.cpp 846–885행, 51.7절 "UG3b3 구현 세부"
        // 4항).
        if (!source->IsGenericAction(mapping.action) &&
            screens_.HasBoundAction(mapping.domain, mapping.action)) {
            if (inputHost_ != nullptr && inputHost_->InjectScreenAction(mapping.action)) {
                return Result<bool>::Success(true);
            }

            bool warned = false;
            for (const Guid& action : injectWarned_) {
                warned = warned || action == mapping.action;
            }

            // action마다 한 번이다(조용히 대체하지 않는다 — 325bab754 리뷰 L3). 기록하지 못하면
            // 다음 누름도 경고한다.
            if (!warned) {
                (void)injectWarned_.TryPushBack(mapping.action);
                Log::Warning(LogScreenInputRouter,
                             "Screen action {High}:{Low} is not generic but the input host does "
                             "not inject it; the screen binding handles it instead",
                             mapping.action.high, mapping.action.low);
            }
        }

        auto result = screens_.DispatchAction(mapping.domain, mapping.action);
        // 처리기가 이 라우터의 플레이어를 지웠으면 막은 것으로 끝난다.
        if (abandoned_) {
            return Result<bool>::Success(true);
        }

        if (!result || result.Value()) {
            return result;
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> ScreenInputRouter::DispatchGamepad(uint32 pressed) noexcept {
    input::InputKey keys[input::GamepadButtonCount];
    usize count = 0;
    for (uint32 button = 0; button < input::GamepadButtonCount; ++button) {
        if (pressed & (uint32{1} << button)) {
            keys[count++] =
                input::InputKey::FromGamepadButton(static_cast<input::GamepadButton>(button));
        }
    }

    return Dispatch(Span<const input::InputKey>(keys, count));
}

uint32 ScreenInputRouter::TrackGamepad(const input::InputEvent& event) noexcept {
    const auto index = event.gamepadIndex;
    const auto old = pads_[index];
    const auto& pad = event.gamepad;
    pads_[index] = pad;
    const auto buttons = pad.connected ? pad.buttons : 0u;
    const uint32 pressed = buttons & ~old.buttons;
    bool active = pressed != 0;
    for (usize i = 0; i < input::GamepadAxisCount && pad.connected; ++i) {
        if (math::Abs(pad.axes[i]) > 0.25f && math::Abs(old.axes[i] - pad.axes[i]) > 0.02f) {
            active = true;
        }
    }

    if (active) {
        Observe(ScreenInputDevice::Gamepad);
    }

    return pressed;
}

void ScreenInputRouter::ObservePointerOrKey(const input::InputEvent& event) noexcept {
    using input::InputEventType;
    // 모바일 뒤로(Key::Back)는 기기 단추라 Touch다(UE FCommonInputPreprocessor::GetInputType —
    // IsMobileGamepadKey, Docs/Design/UiToolkit 51.7절 UG3b 5항).
    if (event.type == InputEventType::TouchBegan || event.type == InputEventType::TouchMoved ||
        (event.type == InputEventType::KeyDown && event.key == input::Key::Back)) {
        Observe(ScreenInputDevice::Touch);
    } else if (event.type == InputEventType::MouseDown || event.type == InputEventType::MouseMove ||
               event.type == InputEventType::MouseWheel || event.type == InputEventType::KeyDown) {
        Observe(ScreenInputDevice::KeyboardMouse);
    }
}

void ScreenInputRouter::NoteHandled(const input::InputEvent& event) noexcept {
    if (routing_ || abandoned_) {
        return;
    }

    routing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        routing_ = false;
    };
    (void)ApplyInputConfig();
    if (event.type == input::InputEventType::GamepadState) {
        if (event.gamepadIndex < input::MaxGamepads) {
            (void)TrackGamepad(event);
        }

        return;
    }

    ObservePointerOrKey(event);
}

Result<bool> ScreenInputRouter::Gamepad(const input::InputEvent& event, bool allowUi,
                                        bool routeUi) noexcept {
    const auto index = event.gamepadIndex;
    if (index >= input::MaxGamepads) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const auto& pad = event.gamepad;
    const uint32 pressed = TrackGamepad(event);
    if (!allowUi) {
        // UI가 받지 않아도 패드 상태는 맞춘다(다음에 UI가 받을 때 누른 버튼을 새 누름으로 보지
        // 않게).
        app_.SyncGamepadState(screens_.UserId(), index, pad);
        return Result<bool>::Success(false);
    }

    // 초점이 사라진 채 방향·확인이 오면 화면의 원하는 초점 대상에 초점을 준다(20.8절 — UE는 초점
    // 없는 navigation을 하지 않는다).
    const uint32 user = screens_.UserId();
    const uint32 navigationButtons =
        Mask(input::GamepadButton::DPadLeft) | Mask(input::GamepadButton::DPadRight) |
        Mask(input::GamepadButton::DPadUp) | Mask(input::GamepadButton::DPadDown) |
        Mask(input::GamepadButton::South);
    const bool stick = static_cast<bool>(app_.GetNavigationConfig(user).DirectionFromAnalog(
        pad.axes[static_cast<uint32>(input::GamepadAxis::LeftX)],
        pad.axes[static_cast<uint32>(input::GamepadAxis::LeftY)]));
    if (((pressed & navigationButtons) || stick) && !app_.GetFocus(user) &&
        screens_.FocusDesiredTarget()) {
        app_.SyncGamepadState(screens_.UserId(), index, pad);
        return Result<bool>::Success(true);
    }

    // 버튼·스틱은 키 경로로 간다(D-pad navigation, South 확인, East 뒤로 — 20.8절). 게임
    // viewport(RouteUnhandled)에서는 UI가 이미 받았으므로 다시 보내지 않는다.
    const auto root = screens_.ActiveRoot();
    if (routeUi && root) {
        auto routed = app_.RouteGamepadState(user, index, pad, root);
        if (abandoned_) {
            return Result<bool>::Success(true);
        }

        if (!routed || routed.Value()) {
            return routed;
        }
    }

    if (!pressed) {
        return Result<bool>::Success(false);
    }

    // UI가 처리하지 않은 새 누름을 화면 동작에 맞춘다(51.6절 "UG2c 세부"). 받으면 패드 상태만
    // 맞춘다.
    auto mapped = DispatchGamepad(pressed);
    if (!mapped || mapped.Value()) {
        if (!abandoned_) {
            app_.SyncGamepadState(user, index, pad);
        }

        return mapped;
    }

    // 아무도 받지 않은 뒤로는 화면 뒤로 가기다.
    if (pressed & Mask(input::GamepadButton::East)) {
        return screens_.Back();
    }

    return Result<bool>::Success(false);
}

Result<bool> ScreenInputRouter::Route(const input::InputEvent& event) noexcept {
    return RouteImpl(event, true);
}

Result<bool> ScreenInputRouter::RouteUnhandled(const input::InputEvent& event) noexcept {
    return RouteImpl(event, false);
}

bool ScreenInputRouter::BlocksGameInput() const noexcept {
    const auto mode = screens_.InputConfig().mode;
    return mode != ScreenInputMode::Game && (mode == ScreenInputMode::Menu || screens_.IsModal());
}

Result<bool> ScreenInputRouter::RouteImpl(const input::InputEvent& event, bool routeUi) noexcept {
    if (routing_) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    if (abandoned_) {
        return Result<bool>::Success(true);
    }

    routing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        routing_ = false;
    };
    // 설정 적용의 focus 비우기가 focus 잃음 처리기를 부르고 그 처리기가 플레이어를 지울 수 있다.
    (void)ApplyInputConfig();
    if (abandoned_) {
        return Result<bool>::Success(true);
    }

    using input::InputEventType;
    const bool allowUi = screens_.InputConfig().mode != ScreenInputMode::Game;
    const bool block = BlocksGameInput();
    if (event.type == InputEventType::FocusLost) {
        for (usize i = 0; i < input::MaxGamepads; ++i) {
            pads_[i] = {};
        }

        app_.ResetGamepads();
        // 게임 viewport에서는 창 사건을 이미 UI에 알렸다(GameViewportUi::RouteInput).
        return routeUi ? adapter_.Route(event) : Result<bool>::Success(false);
    }

    if (event.type == InputEventType::PointerCaptureLost) {
        return routeUi ? adapter_.Route(event) : Result<bool>::Success(false);
    }

    if (event.type == InputEventType::GamepadState) {
        auto handled = Gamepad(event, allowUi, routeUi);
        return handled && block ? Result<bool>::Success(true) : Move(handled);
    }

    ObservePointerOrKey(event);
    if (!allowUi) {
        return Result<bool>::Success(false);
    }

    auto local = event;
    local.userId = screens_.UserId();
    if (routeUi) {
        auto handled = adapter_.RouteWithin(local, screens_.ActiveRoot());
        if (abandoned_) {
            return Result<bool>::Success(true);
        }

        if (!handled || handled.Value()) {
            return handled;
        }
    }

    // UI가 처리하지 않은 누름을 화면 동작에 맞춘다(UE Slate가 처리하지 않은 키만 viewport
    // InputKey로 와서 라우터가 본다 — 51.6절 "UG2c 세부").
    if ((event.type == InputEventType::KeyDown && !event.repeat) ||
        event.type == InputEventType::MouseDown) {
        const input::InputKey press = event.type == InputEventType::KeyDown
                                          ? input::InputKey::FromKey(event.key)
                                          : input::InputKey::FromMouseButton(event.mouseButton);
        auto mapped = Dispatch(Span<const input::InputKey>(&press, 1));
        if (!mapped || mapped.Value()) {
            return mapped;
        }
    }

    // 초점이 사라진 채 방향·Tab·확인 키가 오면 화면의 원하는 초점 대상에 초점을 준다(20.8절).
    if (event.type == InputEventType::KeyDown && !app_.GetFocus(local.userId)) {
        const NavigationConfig& config = app_.GetNavigationConfig(local.userId);
        KeyChord chord;
        chord.shift = app_.IsShiftDown(local.userId);
        chord.control = app_.IsControlDown(local.userId);
        chord.alt = app_.IsAltDown(local.userId);
        if ((config.DirectionFromKey(event, chord) ||
             config.ActionFromKey(event) == NavigationAction::Accept) &&
            screens_.FocusDesiredTarget()) {
            return Result<bool>::Success(true);
        }

        if (abandoned_) {
            return Result<bool>::Success(true);
        }
    }

    // 뒤로 key는 Escape와 모바일 뒤로(UE Android_Back)다 — 패드 East는 위 패드 경로가 본다(UE
    // CommonUI 뒤로 key 셋, 51.7절 UG3b 5항).
    if (event.type == InputEventType::KeyDown &&
        (event.key == input::Key::Escape || event.key == input::Key::Back) && !event.repeat) {
        return screens_.Back();
    }

    return Result<bool>::Success(block);
}

} // namespace rocks::ui
