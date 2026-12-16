#include <UiWorld/GameViewportUi.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiWorld/GameViewportUiSubsystem.h>

namespace rocks {

namespace {

constexpr LogCategory LogGameViewportUi{"UiWorld"};

// 창 대상의 clear 색이다(장면 위 Load라 쓰이지 않는다 — 계약상 값만 둔다).
constexpr LinearColor GameViewportUnusedClear{0.0f, 0.0f, 0.0f, 1.0f};
// 창 안 viewport 텍스처의 바탕이다(투명 — 장면 위 합성).
constexpr LinearColor GameViewportTextureClear{0.0f, 0.0f, 0.0f, 0.0f};

// 플레이어 layer 묶음의 Overlay z 순서다(전체 화면 canvas 아래).
constexpr int32 PlayerLayersZOrder = 0;

// viewport 가운데의 비율이다(포인터 위치를 모를 때의 상대 이동 기준점).
constexpr float GameViewportCenterFraction = 0.5f;

// 창 사건이다(UI에 알리고 게임에도 준다).
bool IsWindowEvent(input::InputEventType type) noexcept {
    switch (type) {
    case input::InputEventType::FocusLost:
    case input::InputEventType::PointerCaptureLost:
    case input::InputEventType::MouseLeave:
    case input::InputEventType::NonClientPressed:
        return true;
    default:
        return false;
    }
}

// 포인터 사건이다(capture 상태 기계가 본다).
bool IsPointerEvent(input::InputEventType type) noexcept {
    switch (type) {
    case input::InputEventType::MouseMove:
    case input::InputEventType::MouseDown:
    case input::InputEventType::MouseUp:
    case input::InputEventType::MouseWheel:
    case input::InputEventType::TouchBegan:
    case input::InputEventType::TouchMoved:
    case input::InputEventType::TouchEnded:
        return true;
    default:
        return false;
    }
}

} // namespace

GameViewportUi::GameViewportUi(Allocator& allocator, GameViewportHost& host,
                               const ViewportInputState& initial) noexcept
    : allocator_(allocator), host_(host), app_(allocator), adapter_(app_), batch_(allocator),
      entries_(allocator), state_(initial) {
}

GameViewportUi::~GameViewportUi() noexcept {
    if (attachedTo_ != nullptr) {
        Log::Error(LogGameViewportUi,
                   "A game viewport was destroyed while attached; detach it from "
                   "GameViewportUiSubsystem first");
        attachedTo_->Detach();
    }

    ReleaseCapture();
    app_.SetRoot({});
    entries_.Clear();
    fullScreen_ = {};
    players_ = {};
    root_ = {};
    app_.Shutdown();
}

Result<void> GameViewportUi::Create() noexcept {
    if (root_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto root = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto players = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto fullScreen = SharedPtr<ui::AnchorCanvas>::TryMake(allocator_, allocator_);
    if (!root || !players || !fullScreen) {
        return Result<void>::Failure(!root      ? root.Error()
                                     : !players ? players.Error()
                                                : fullScreen.Error());
    }

    // 층 묶음 자신은 맞지 않고 자식만 맞는다. 위 층의 빈 자리가 아래 층 Widget의 포인터를 가리지
    // 않게 한다(UE SOverlay·SConstraintCanvas 기본 SelfHitTestInvisible).
    root.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    players.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    fullScreen.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    if (auto added = root.Value()->TryAddSlot(players.Value(), PlayerLayersZOrder); !added) {
        return added;
    }

    if (auto added = root.Value()->TryAddSlot(fullScreen.Value(), FullScreenZOrder); !added) {
        return added;
    }

    root_ = Move(root.Value());
    players_ = Move(players.Value());
    fullScreen_ = Move(fullScreen.Value());
    app_.SetRoot(root_);
    // 첫 상태의 잠금(LockAlways 등)을 건다.
    SyncWindow();
    return Result<void>::Success();
}

Result<void> GameViewportUi::Resize(uint32 width, uint32 height, float scale) noexcept {
    if (width == 0 || height == 0 || !math::IsFinite(scale) || scale <= 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    width_ = width;
    height_ = height;
    scale_ = scale;
    return Result<void>::Success();
}

void GameViewportUi::SetFullscreen(bool fullscreen) noexcept {
    fullscreen_ = fullscreen;
    SyncWindow();
}

void GameViewportUi::SetWindowFocused(bool focused, bool captureAllowed) noexcept {
    if (!focused) {
        LoseWindowFocus();
        return;
    }

    const bool regained = !windowFocused_;
    windowFocused_ = true;
    const bool permanent =
        state_.captureMode == MouseCaptureMode::CapturePermanently ||
        state_.captureMode == MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown;
    // 크기가 정해지기 전이면 기준점이 없다(UE 마우스 경로도 GetSizeXY() != 0을 본다).
    const bool sized = width_ != 0 && height_ != 0;
    if (regained && captureAllowed && permanent && sized && !state_.ignoreInput && !captured_) {
        // UE OnFocusReceived는 viewport 가운데에서 capture한다(AcquireFocusAndCapture(Size / 2)).
        BeginCapture(ViewportCenter());
    }
}

void GameViewportUi::LoseWindowFocus() noexcept {
    windowFocused_ = false;
    pressedButtons_ = 0;
    ReleaseCapture();
}

Result<SharedPtr<ui::AnchorCanvas>> GameViewportUi::AddPlayerLayer(ObjectHandle player) noexcept {
    if (!root_) {
        return Result<SharedPtr<ui::AnchorCanvas>>::Failure(ErrorCode::NotReady);
    }

    if (player.IsNull()) {
        return Result<SharedPtr<ui::AnchorCanvas>>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindPlayer(player) != nullptr) {
        return Result<SharedPtr<ui::AnchorCanvas>>::Failure(ErrorCode::AlreadyExists);
    }

    auto layer = SharedPtr<ui::AnchorCanvas>::TryMake(allocator_, allocator_);
    if (!layer) {
        return Result<SharedPtr<ui::AnchorCanvas>>::Failure(layer.Error());
    }

    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return Result<SharedPtr<ui::AnchorCanvas>>::Failure(reserved.Error());
    }

    layer.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    // 더한 순서로 쌓는다(같은 z 순서 안에서 뒤에 더한 것이 위).
    if (auto added = players_->TryAddSlot(layer.Value(), PlayerLayersZOrder); !added) {
        return Result<SharedPtr<ui::AnchorCanvas>>::Failure(added.Error());
    }

    const uint32 user = FreeUser();
    (void)entries_.TryPushBack(PlayerEntry{player, layer.Value(), user});
    return Result<SharedPtr<ui::AnchorCanvas>>::Success(layer.Value());
}

Result<void> GameViewportUi::RemovePlayerLayer(ObjectHandle player) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].player != player) {
            continue;
        }

        auto& layer = entries_[index].layer;
        if (layer->ChildCount() != 0) {
            Log::Error(LogGameViewportUi,
                       "A player layer still holds {Count} widgets; remove them before the layer",
                       layer->ChildCount());
            return Result<void>::Failure(ErrorCode::Busy);
        }

        const uint32 user = entries_[index].user;
        (void)players_->RemoveChild(*layer);
        (void)app_.SetFocus(user, SharedPtr<ui::Element>{});
        app_.ClearHover(user);
        app_.ForgetPointer(user);
        // 순서를 지킨다(PlayerLayerAt은 더한 순서다).
        return entries_.TryRemoveAt(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

SharedPtr<ui::AnchorCanvas> GameViewportUi::PlayerLayer(ObjectHandle player) const noexcept {
    const auto* entry = FindPlayer(player);
    return entry != nullptr ? entry->layer : SharedPtr<ui::AnchorCanvas>{};
}

SharedPtr<ui::AnchorCanvas> GameViewportUi::PlayerLayerAt(uint32 index) const noexcept {
    return index < entries_.Size() ? entries_[index].layer : SharedPtr<ui::AnchorCanvas>{};
}

uint32 GameViewportUi::PlayerLayerCount() const noexcept {
    return static_cast<uint32>(entries_.Size());
}

Result<uint32> GameViewportUi::PlayerUser(ObjectHandle player) const noexcept {
    const auto* entry = FindPlayer(player);
    return entry != nullptr ? Result<uint32>::Success(entry->user)
                            : Result<uint32>::Failure(ErrorCode::NotFound);
}

const SharedPtr<ui::AnchorCanvas>& GameViewportUi::FullScreenLayer() const noexcept {
    return fullScreen_;
}

ui::Application& GameViewportUi::App() noexcept {
    return app_;
}

void GameViewportUi::BeginFrame() noexcept {
    app_.BeginFrame();
}

Result<void> GameViewportUi::UpdateBatch() noexcept {
    if (!root_ || width_ == 0 || height_ == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 배율은 창 루트 변환으로 준다(ScreenOverlay·UiDemo와 같은 방식 — UiToolkit 19.2절).
    const Vec2 viewport(static_cast<float>(width_) / scale_, static_cast<float>(height_) / scale_);
    auto cache =
        app_.UpdatePaintCache(ui::Geometry::Root(viewport, {.m00 = scale_, .m11 = scale_}), scale_);
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    return batch_.Update(*cache.Value());
}

Result<void> GameViewportUi::Record(ui::UiWindowSurfaceId window,
                                    ui::UiDrawBuffer& buffer) noexcept {
    if (auto updated = UpdateBatch(); !updated) {
        return updated;
    }

    return buffer.AddWindow(window, width_, height_, GameViewportUnusedClear, batch_);
}

Result<void> GameViewportUi::RecordToTexture(ui::UiTextureId target,
                                             ui::UiDrawBuffer& buffer) noexcept {
    if (target.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto updated = UpdateBatch(); !updated) {
        return updated;
    }

    // 투명 바탕이라 장면 위에 그대로 합성된다.
    return buffer.AddRetainedPass(target, width_, height_, GameViewportTextureClear, batch_);
}

Result<InputRoute> GameViewportUi::RouteInput(ObjectHandle player,
                                              const input::InputEvent& event) noexcept {
    const auto* entry = FindPlayer(player);
    if (entry == nullptr) {
        return Result<InputRoute>::Failure(ErrorCode::NotFound);
    }

    input::InputEvent routed = event;
    routed.userId = entry->user;
    if (IsWindowEvent(event.type)) {
        if (event.type == input::InputEventType::FocusLost) {
            LoseWindowFocus();
        } else if (event.type == input::InputEventType::PointerCaptureLost) {
            pressedButtons_ = 0;
            ReleaseCapture();
        }

        auto ui = adapter_.Route(routed);
        if (!ui) {
            return Result<InputRoute>::Failure(ui.Error());
        }

        return Result<InputRoute>::Success(InputRoute::ToGame);
    }

    return IsPointerEvent(event.type) ? RoutePointer(routed) : RouteKey(routed);
}

Result<InputRoute> GameViewportUi::RoutePointer(const input::InputEvent& event) noexcept {
    if (event.type != input::InputEventType::MouseMove || !event.relative) {
        lastPointer_ = Vec2(event.x, event.y);
        pointerKnown_ = true;
    }

    TrackButtons(event);
    // capture 중 포인터는 UI를 거치지 않는다(UE에서 capture한 viewport가 바로 받는다).
    if (captured_) {
        if (ReleasesCaptureOn(event)) {
            ReleaseCapture();
        }

        return Result<InputRoute>::Success(InputRoute::ToGame);
    }

    auto handled = adapter_.Route(event);
    if (!handled) {
        return Result<InputRoute>::Failure(handled.Error());
    }

    if (state_.ignoreInput || handled.Value()) {
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    if (event.type == input::InputEventType::MouseDown && windowFocused_ &&
        CaptureStartsOn(event.mouseButton)) {
        BeginCapture(PointerAnchor());
        if (state_.captureMode == MouseCaptureMode::CapturePermanently) {
            return Result<InputRoute>::Success(InputRoute::Consumed);
        }
    }

    return Result<InputRoute>::Success(InputRoute::ToGame);
}

Result<InputRoute> GameViewportUi::RouteKey(const input::InputEvent& event) noexcept {
    if (state_.ignoreInput) {
        auto handled = adapter_.Route(event);
        return handled ? Result<InputRoute>::Success(InputRoute::ToUi)
                       : Result<InputRoute>::Failure(handled.Error());
    }

    // UI focus가 없으면 viewport focus다 — 키는 게임으로 간다(UE focus 경로가 viewport).
    if (!app_.GetFocus(event.userId)) {
        return Result<InputRoute>::Success(InputRoute::ToGame);
    }

    auto handled = adapter_.Route(event);
    if (!handled) {
        return Result<InputRoute>::Failure(handled.Error());
    }

    return Result<InputRoute>::Success(handled.Value() ? InputRoute::ToUi : InputRoute::ToGame);
}

void GameViewportUi::SetInputState(const ViewportInputState& state, bool releaseCapture) noexcept {
    state_ = state;
    if (releaseCapture || state_.ignoreInput || state_.captureMode == MouseCaptureMode::NoCapture) {
        captured_ = false;
    }

    SyncWindow();
}

const ViewportInputState& GameViewportUi::InputState() const noexcept {
    return state_;
}

void GameViewportUi::ReleaseCapture() noexcept {
    captured_ = false;
    SyncWindow();
}

void GameViewportUi::CaptureNow() noexcept {
    if (!windowFocused_ || state_.ignoreInput ||
        state_.captureMode == MouseCaptureMode::NoCapture) {
        return;
    }

    BeginCapture(PointerAnchor());
}

bool GameViewportUi::IsCaptured() const noexcept {
    return captured_;
}

Result<void> GameViewportUi::ClearUserFocus(ObjectHandle player) noexcept {
    const auto* entry = FindPlayer(player);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return app_.SetFocus(entry->user, SharedPtr<ui::Element>{});
}

const GameViewportUi::PlayerEntry* GameViewportUi::FindPlayer(ObjectHandle player) const noexcept {
    for (const auto& entry : entries_) {
        if (entry.player == player) {
            return &entry;
        }
    }

    return nullptr;
}

uint32 GameViewportUi::FreeUser() const noexcept {
    // 쓰지 않는 가장 작은 번호다(플레이어가 빠져도 남은 플레이어의 번호는 그대로다).
    for (uint32 user = 0;; ++user) {
        bool used = false;
        for (const auto& entry : entries_) {
            used = used || entry.user == user;
        }

        if (!used) {
            return user;
        }
    }
}

bool GameViewportUi::CaptureStartsOn(input::MouseButton button) const noexcept {
    switch (state_.captureMode) {
    case MouseCaptureMode::NoCapture:
        return false;
    case MouseCaptureMode::CaptureDuringRightMouseDown:
        return button == input::MouseButton::Right;
    default:
        return true;
    }
}

void GameViewportUi::BeginCapture(Vec2 anchor) noexcept {
    captured_ = true;
    captureAnchor_ = anchor;
    // 이 뒤 포인터는 UI를 거치지 않으므로 UI의 누름·hover 상태를 지운다.
    app_.CancelPointers(ui::PointerSource::Mouse);
    SyncWindow();
}

Vec2 GameViewportUi::PointerAnchor() const noexcept {
    return pointerKnown_ ? lastPointer_ : ViewportCenter();
}

Vec2 GameViewportUi::ViewportCenter() const noexcept {
    return Vec2(static_cast<float>(width_) * GameViewportCenterFraction,
                static_cast<float>(height_) * GameViewportCenterFraction);
}

void GameViewportUi::TrackButtons(const input::InputEvent& event) noexcept {
    if (event.type != input::InputEventType::MouseDown &&
        event.type != input::InputEventType::MouseUp) {
        return;
    }

    switch (event.mouseButton) {
    case input::MouseButton::Left:
    case input::MouseButton::Right:
    case input::MouseButton::Middle:
        break;
    default:
        return;
    }

    const auto bit = static_cast<uint8>(1u << static_cast<uint32>(event.mouseButton));
    if (event.type == input::InputEventType::MouseDown) {
        pressedButtons_ = static_cast<uint8>(pressedButtons_ | bit);
    } else {
        pressedButtons_ = static_cast<uint8>(pressedButtons_ & ~bit);
    }
}

bool GameViewportUi::ReleasesCaptureOn(const input::InputEvent& event) const noexcept {
    // 왼쪽·가운데·오른쪽이 모두 올라간 놓음에서만 푼다(UE 851행). 오른쪽 모드는 그 놓음이
    // 오른쪽일 때만이다. 영구 모드는 놓음으로 풀지 않는다(focus 상실·모드 바꿈).
    if (event.type != input::InputEventType::MouseUp || pressedButtons_ != 0) {
        return false;
    }

    switch (state_.captureMode) {
    case MouseCaptureMode::CaptureDuringMouseDown:
        return true;
    case MouseCaptureMode::CaptureDuringRightMouseDown:
        return event.mouseButton == input::MouseButton::Right;
    default:
        return false;
    }
}

void GameViewportUi::SyncWindow() noexcept {
    bool lock = false;
    switch (state_.lockMode) {
    case MouseLockMode::DoNotLock:
        break;
    case MouseLockMode::LockOnCapture:
        lock = captured_;
        break;
    case MouseLockMode::LockAlways:
        lock = true;
        break;
    case MouseLockMode::LockInFullscreen:
        lock = fullscreen_;
        break;
    }

    if (lock != mouseLocked_) {
        if (auto set = host_.SetMouseLocked(lock); !set) {
            Log::Warning(LogGameViewportUi, "Could not change the game window mouse lock: {Error}",
                         set.Error());
        }

        mouseLocked_ = lock;
    }

    // 커서를 숨기는 capture는 늘 상대 이동이다(UE AcquireFocusAndCapture — SceneViewport.cpp
    // 756–783행). 끌기가 화면 끝에서 멈추지 않는다.
    const bool relative = captured_ && (state_.relativeMovement || state_.hideCursorDuringCapture);
    if (relative != pointerLocked_) {
        if (relative) {
            if (auto locked = host_.LockPointer(captureAnchor_.x, captureAnchor_.y); !locked) {
                Log::Warning(
                    LogGameViewportUi,
                    "Could not lock the game window pointer for relative movement: {Error}",
                    locked.Error());
            }
        } else {
            host_.UnlockPointer();
        }

        pointerLocked_ = relative;
    }

    const bool hidden = captured_ && (state_.hideCursorDuringCapture || state_.relativeMovement);
    if (hidden != cursorHidden_) {
        if (auto set = host_.SetCursorVisible(!hidden); !set) {
            Log::Warning(LogGameViewportUi,
                         "Could not change the game window cursor visibility: {Error}",
                         set.Error());
        }

        cursorHidden_ = hidden;
    }
}

} // namespace rocks
