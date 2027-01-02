#include <UiRender/LaneUiRenderer.h>
#include <UiWorld/GameViewportUi.h>

#include <Core/Diagnostics/Log.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiScreens/VirtualJoystickElement.h>
#include <UiWorld/DebugTextLayer.h>
#include <UiWorld/GameViewportUiSubsystem.h>

namespace rocks {

namespace {

constexpr LogCategory LogGameViewportUi{"UiWorld"};
// 어느 플레이어에게도 가지 않은 패드 상태·창 사건을 UI에 알릴 때의 사용자 번호다(플레이어 번호는
// 0부터 빈 번호를 쓰므로 닿지 않는다 — focus가 없어 키 취소가 아무에게도 가지 않는다).
constexpr uint32 GameViewportUnroutedUser = NumericLimits<uint32>::Max();
// 덮는 입력 층의 UI 사용자 번호다. 플레이어 번호와 겹치지 않아 게임이 플레이어의 focus를 바꿔도
// 층은 그대로다.
constexpr uint32 GameViewportOverlayUser = GameViewportUnroutedUser - 1;

// 창 대상의 clear 색이다(장면 위 Load라 쓰이지 않는다 — 계약상 값만 둔다).
constexpr LinearColor GameViewportUnusedClear{0.0f, 0.0f, 0.0f, 1.0f};
// 창 안 viewport 텍스처의 바탕이다(투명 — 장면 위 합성).
constexpr LinearColor GameViewportTextureClear{0.0f, 0.0f, 0.0f, 0.0f};

// 플레이어 layer 묶음의 Overlay z 순서다(전체 화면 canvas 아래).
constexpr int32 PlayerLayersZOrder = 0;
// 월드 위젯은 플레이어가 화면에 붙인 위젯보다 아래다(UE LayerZOrder -100).
constexpr int32 WorldWidgetLayersZOrder = -100;
// 화면 터치 조작은 플레이어가 붙인 위젯(메뉴)보다 아래, 월드 위젯보다 위다.
constexpr int32 TouchControlsZOrder = -50;
// 디버그 글자는 월드 위젯 아래, 장면 바로 위다(Docs/Design/EngineRuntime 45.3절).
constexpr int32 DebugTextLayersZOrder = -200;
// 화면에 바로 그린 것은 디버그 글자 바로 위다(Docs/Design/ScreenCanvas 3.2절).
constexpr int32 ScreenDrawingZOrder = -150;

// viewport 가운데의 비율이다(포인터 위치를 모를 때의 상대 이동 기준점).
constexpr float GameViewportCenterFraction = 0.5f;

// 플레이어 층의 표시 상태다. 층 자신은 보일 때도 포인터를 받지 않는다.
ui::Visibility LayerVisibility(bool isHidden) noexcept {
    return isHidden ? ui::Visibility::Hidden : ui::Visibility::SelfHitTestInvisible;
}

// 화면에 바로 그린 것의 표시 상태다. 안의 것도 포인터를 받지 않는다.
ui::Visibility DrawingVisibility(bool isHidden) noexcept {
    return isHidden ? ui::Visibility::Hidden : ui::Visibility::HitTestInvisible;
}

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

// 무엇을 누르는 사건이다(손가락 포함).
bool IsPress(input::InputEventType type) noexcept {
    return type == input::InputEventType::MouseDown || type == input::InputEventType::TouchBegan;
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

bool IsTouchEvent(input::InputEventType type) noexcept {
    return type == input::InputEventType::TouchBegan || type == input::InputEventType::TouchMoved ||
           type == input::InputEventType::TouchEnded;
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

    if (worldInput_ != nullptr) {
        ViewportWorldInput* input = worldInput_;
        worldInput_ = nullptr;
        input->OnViewportDestroyed();
    }

    overlayActive_ = false;
    ReleaseCapture();
    DetachRenderer();
    app_.SetRoot({});
    entries_.Clear();
    overlay_ = {};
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
    auto overlay = SharedPtr<ui::AnchorCanvas>::TryMake(allocator_, allocator_);
    if (!root || !players || !fullScreen || !overlay) {
        return Result<void>::Failure(!root         ? root.Error()
                                     : !players    ? players.Error()
                                     : !fullScreen ? fullScreen.Error()
                                                   : overlay.Error());
    }

    // 층 묶음 자신은 맞지 않고 자식만 맞는다. 위 층의 빈 자리가 아래 층 Widget의 포인터를 가리지
    // 않게 한다(UE SOverlay·SConstraintCanvas 기본 SelfHitTestInvisible).
    root.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    players.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    fullScreen.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    overlay.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    if (auto added = root.Value()->TryAddSlot(players.Value(), PlayerLayersZOrder); !added) {
        return added;
    }

    if (auto added = root.Value()->TryAddSlot(fullScreen.Value(), FullScreenZOrder); !added) {
        return added;
    }

    if (auto added = root.Value()->TryAddSlot(overlay.Value(), OverlayLayerZOrder); !added) {
        return added;
    }

    root_ = Move(root.Value());
    players_ = Move(players.Value());
    fullScreen_ = Move(fullScreen.Value());
    overlay_ = Move(overlay.Value());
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

Vec2 GameViewportUi::LogicalSize() const noexcept {
    return Vec2(static_cast<float>(width_) / scale_, static_cast<float>(height_) / scale_);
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
    // 창 focus를 잃으면 UI focus도 모두 비워진다. 글자의 첫 IME 기록은 키 사건보다 먼저 지금 켜진
    // 편집 칸으로 가므로 여기서 되돌린다.
    if (overlayActive_) {
        RestoreOverlayFocus();
    }

    if (regained && captureAllowed && ResumePermanentCapture()) {
        return;
    }

    // focus가 있으면 커서는 PC 값을 따른다(GetCursor).
    SyncWindow();
}

bool GameViewportUi::ResumePermanentCapture() noexcept {
    // 크기가 정해지기 전이면 기준점이 없다(UE 마우스 경로도 GetSizeXY() != 0을 본다).
    const bool sized = width_ != 0 && height_ != 0;
    if (overlayActive_ || captured_ || !windowFocused_ || !sized || state_.ignoreInput ||
        !ui::IsPermanentCapture(state_.captureMode)) {
        return false;
    }

    // UE OnFocusReceived는 viewport 가운데에서 capture한다(AcquireFocusAndCapture(Size / 2)).
    BeginCapture(ViewportCenter(), PressCaptureIsRelative());
    return true;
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

    PlayerEntry entry;
    entry.player = player;
    entry.layer = layer.Value();
    entry.user = FreeUser();
    (void)entries_.TryPushBack(Move(entry));
    return Result<SharedPtr<ui::AnchorCanvas>>::Success(layer.Value());
}

Result<void> GameViewportUi::RemovePlayerLayer(ObjectHandle player) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].player != player) {
            continue;
        }

        const PlayerEntry removed = entries_[index];
        if (removed.layer->ChildCount() != 0) {
            Log::Error(LogGameViewportUi,
                       "A player layer still holds {Count} widgets; remove them before the layer",
                       removed.layer->ChildCount());
            return Result<void>::Failure(ErrorCode::Busy);
        }

        // 놓는 동안 focus·hover 처리기가 플레이어를 더하거나 지울 수 있으므로 목록에서 먼저 뺀다.
        // 순서를 지킨다(PlayerLayerAt은 더한 순서다).
        if (auto erased = entries_.TryRemoveAt(index); !erased) {
            return erased;
        }

        if (worldInput_ != nullptr) {
            worldInput_->ReleasePlayers();
        }

        SyncFullScreenVisibility();
        (void)players_->RemoveChild(*removed.layer);
        if (removed.worldWidgets) {
            (void)players_->RemoveChild(*removed.worldWidgets);
        }

        if (removed.debugTexts) {
            (void)players_->RemoveChild(*removed.debugTexts);
        }

        if (removed.screenDrawing) {
            (void)players_->RemoveChild(*removed.screenDrawing);
            // 그린 쪽이 Element를 다른 자리에 다시 걸 수 있게 놓아준다.
            if (removed.drawing) {
                (void)removed.screenDrawing->RemoveChild(*removed.drawing);
            }
        }

        if (removed.touchControls) {
            (void)players_->RemoveChild(*removed.touchControls);
        }

        // 처리기가 같은 번호로 새 플레이어를 더했으면 그 플레이어의 상태를 건드리지 않는다.
        for (const auto& entry : entries_) {
            if (entry.user == removed.user) {
                return Result<void>::Success();
            }
        }

        (void)app_.SetFocus(removed.user, SharedPtr<ui::Element>{});
        app_.ClearHover(removed.user);
        app_.ForgetPointer(removed.user);
        return Result<void>::Success();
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

Result<SharedPtr<ui::AnchorCanvas>> GameViewportUi::EnsureWorldWidgetLayer(uint32 index) noexcept {
    if (index >= entries_.Size()) {
        return Result<SharedPtr<ui::AnchorCanvas>>::Failure(ErrorCode::NotFound);
    }

    auto& widgets = entries_[index].worldWidgets;
    if (!widgets) {
        auto made = SharedPtr<ui::AnchorCanvas>::TryMake(allocator_, allocator_);
        if (!made) {
            return made;
        }

        made.Value()->SetVisibility(LayerVisibility(entries_[index].isUiHidden));
        if (auto added = players_->TryAddSlot(made.Value(), WorldWidgetLayersZOrder); !added) {
            return Result<SharedPtr<ui::AnchorCanvas>>::Failure(added.Error());
        }

        widgets = Move(made.Value());
    }

    return Result<SharedPtr<ui::AnchorCanvas>>::Success(widgets);
}

Result<SharedPtr<ui::DebugTextLayer>> GameViewportUi::EnsureDebugTextLayer(uint32 index) noexcept {
    if (index >= entries_.Size()) {
        return Result<SharedPtr<ui::DebugTextLayer>>::Failure(ErrorCode::NotFound);
    }

    auto& texts = entries_[index].debugTexts;
    if (!texts) {
        auto made = SharedPtr<ui::DebugTextLayer>::TryMake(allocator_, allocator_);
        if (!made) {
            return made;
        }

        if (auto added = players_->TryAddSlot(made.Value(), DebugTextLayersZOrder); !added) {
            return Result<SharedPtr<ui::DebugTextLayer>>::Failure(added.Error());
        }

        texts = Move(made.Value());
    }

    return Result<SharedPtr<ui::DebugTextLayer>>::Success(texts);
}

SharedPtr<ui::DebugTextLayer> GameViewportUi::DebugTextLayerAt(uint32 index) const noexcept {
    return index < entries_.Size() ? entries_[index].debugTexts : SharedPtr<ui::DebugTextLayer>{};
}

ObjectHandle GameViewportUi::PlayerAt(uint32 index) const noexcept {
    return index < entries_.Size() ? entries_[index].player : ObjectHandle{};
}

Result<void> GameViewportUi::SetScreenDrawing(ObjectHandle player,
                                              SharedPtr<ui::Element> drawing) noexcept {
    PlayerEntry* const entry = FindPlayerForWrite(player);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->drawing.Get() == drawing.Get()) {
        return Result<void>::Success();
    }

    if (!entry->screenDrawing) {
        auto made = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->SetVisibility(DrawingVisibility(entry->isUiHidden));
        if (auto added = players_->TryAddSlot(made.Value(), ScreenDrawingZOrder); !added) {
            return added;
        }

        entry->screenDrawing = Move(made.Value());
    }

    if (entry->drawing) {
        const SharedPtr<ui::Element> previous = Move(entry->drawing);
        entry->drawing = {};
        (void)entry->screenDrawing->RemoveChild(*previous);
    }

    if (drawing) {
        if (auto added = entry->screenDrawing->TryAddChild(drawing); !added) {
            return added;
        }

        entry->drawing = Move(drawing);
    }

    return Result<void>::Success();
}

SharedPtr<ui::Element> GameViewportUi::ScreenDrawing(ObjectHandle player) const noexcept {
    const PlayerEntry* const entry = FindPlayer(player);
    return entry != nullptr ? entry->drawing : SharedPtr<ui::Element>{};
}

Result<SharedPtr<ui::VirtualJoystickElement>>
GameViewportUi::EnsureTouchControls(ObjectHandle player) noexcept {
    using Made = Result<SharedPtr<ui::VirtualJoystickElement>>;
    PlayerEntry* entry = FindPlayerForWrite(player);
    if (entry == nullptr) {
        return Made::Failure(ErrorCode::NotFound);
    }

    if (!entry->touchControls) {
        auto made = SharedPtr<ui::VirtualJoystickElement>::TryMake(allocator_, allocator_);
        if (!made) {
            return made;
        }

        if (auto added = players_->TryAddSlot(made.Value(), TouchControlsZOrder); !added) {
            return Made::Failure(added.Error());
        }

        entry->touchControls = Move(made.Value());
    }

    return Made::Success(entry->touchControls);
}

SharedPtr<ui::VirtualJoystickElement>
GameViewportUi::TouchControls(ObjectHandle player) const noexcept {
    const PlayerEntry* entry = FindPlayer(player);
    return entry != nullptr ? entry->touchControls : SharedPtr<ui::VirtualJoystickElement>{};
}

void GameViewportUi::RemoveTouchControls(ObjectHandle player) noexcept {
    PlayerEntry* entry = FindPlayerForWrite(player);
    if (entry == nullptr || !entry->touchControls) {
        return;
    }

    // 떼는 동안 목록이 바뀔 수 있으므로 먼저 비운다.
    const SharedPtr<ui::VirtualJoystickElement> removed = Move(entry->touchControls);
    entry->touchControls = {};
    (void)players_->RemoveChild(*removed);
}

bool GameViewportUi::BlocksGameInput(ObjectHandle player) const noexcept {
    const PlayerEntry* entry = FindPlayer(player);
    return overlayActive_ || state_.ignoreInput ||
           (entry != nullptr && entry->router != nullptr && entry->router->BlocksGameInput());
}

float GameViewportUi::Scale() const noexcept {
    return scale_;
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

const SharedPtr<ui::AnchorCanvas>& GameViewportUi::OverlayLayer() const noexcept {
    return overlay_;
}

Result<void> GameViewportUi::BeginOverlayInput(const SharedPtr<ui::Element>& layer,
                                               const SharedPtr<ui::Element>& focus) noexcept {
    if (!root_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (overlayActive_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!layer || !focus || !layer->IsWithin(*root_) || !focus->IsWithin(*layer)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 여기부터의 알림(조합 확정, hover, focus)이 게임 코드를 부를 수 있다. 그 안에서 보아도 이미
    // 열린 것이다.
    overlayInput_ = layer;
    overlayFocus_ = focus;
    overlayActive_ = true;
    overlayBeginning_ = true;
    overlayEndPending_ = false;
    overlayFocusWarned_ = false;
    // 플레이어의 편집 칸이 조합하던 글자를 확정한다. 팝업이 닫히며 focus를 받는 칸도 IME를 켜지
    // 못하게 가장 먼저 한다.
    if (auto owned = app_.SetTextInputOwner(GameViewportOverlayUser); !owned) {
        // 아직 바꾼 것이 없다.
        overlayActive_ = false;
        overlayBeginning_ = false;
        overlayInput_ = {};
        overlayFocus_ = {};
        return owned;
    }

    app_.DismissPopups();
    app_.CancelAllPointers();
    LeaveWorldPointers(false);
    // 알림이 플레이어를 지울 수 있어 매번 다시 본다.
    for (usize index = 0; index < entries_.Size(); ++index) {
        app_.SuspendUserInput(entries_[index].user);
    }

    captured_ = false;
    auto focused = app_.SetFocus(GameViewportOverlayUser, focus);
    overlayBeginning_ = false;
    if (!focused) {
        overlayEndPending_ = false;
        EndOverlayInput();
        return focused;
    }

    overlayBegan_ = true;
    SyncWindow();
    return Result<void>::Success();
}

void GameViewportUi::EndOverlayInput() noexcept {
    if (!overlayActive_) {
        return;
    }

    if (overlayBeginning_) {
        overlayEndPending_ = true;
        return;
    }

    // 층이 연 팝업을 닫으면 focus가 층으로 돌아온다. 그다음 비운다.
    app_.DismissPopups();
    if (auto cleared = app_.SetFocus(GameViewportOverlayUser, SharedPtr<ui::Element>{}); !cleared) {
        // focus 알림 안이다. 입력은 그때까지 층이 받는다.
        overlayEndPending_ = true;
        return;
    }

    // 비우는 동안 처리기가 먼저 끝냈을 수 있다.
    if (!overlayActive_) {
        return;
    }

    overlayActive_ = false;
    overlayEndPending_ = false;
    overlayInput_ = {};
    overlayFocus_ = {};
    app_.CancelAllPointers();
    app_.SuspendUserInput(GameViewportOverlayUser);
    if (auto released = app_.SetTextInputOwner({}); !released) {
        Log::Warning(LogGameViewportUi,
                     "Text input could not be returned to the game UI after an overlay: {Error}",
                     ErrorCodeName(released.Error()));
    }

    if (!ResumePermanentCapture()) {
        SyncWindow();
    }
}

bool GameViewportUi::HasOverlayInput() const noexcept {
    return overlayActive_;
}

bool GameViewportUi::TakeOverlayInputBegan() noexcept {
    CheckOverlay();
    const bool began = overlayBegan_;
    overlayBegan_ = false;
    return began;
}

bool GameViewportUi::IsOverlayElement(const SharedPtr<ui::Element>& element) const noexcept {
    const SharedPtr<ui::Element> layer = overlayInput_.Lock();
    const ui::Element* at = layer ? element.Get() : nullptr;
    // 팝업 층은 viewport의 뿌리에 붙으므로 그 층을 연 요소로 건너가며 올라간다. 단계 수 한도는
    // 층을 연 요소가 그 층 안에 있는 순환을 끊는다(Application의 누름 경로와 같은 크기).
    constexpr uint32 MaxSteps = 4096;
    for (uint32 step = 0; at != nullptr && step < MaxSteps; ++step) {
        if (at == layer.Get()) {
            return true;
        }

        const ui::Element* const parent = at->Parent();
        if (parent == nullptr) {
            return false;
        }

        const SharedPtr<ui::Element> owner = parent->HostedPopupOwner(*at);
        at = owner ? owner.Get() : parent;
    }

    return false;
}

void GameViewportUi::RestoreOverlayFocus() noexcept {
    // 창 focus가 없으면 키가 오지 않는다. 되찾을 때 되돌린다.
    if (!overlayActive_ || overlayBeginning_ || overlayEndPending_ || !windowFocused_ ||
        IsOverlayElement(app_.GetFocus(GameViewportOverlayUser))) {
        return;
    }

    const SharedPtr<ui::Element> focus = overlayFocus_.Lock();
    if (!focus) {
        return;
    }

    if (auto restored = app_.SetFocus(GameViewportOverlayUser, focus);
        !restored && !overlayFocusWarned_) {
        overlayFocusWarned_ = true;
        Log::Warning(LogGameViewportUi,
                     "The element that covers the game input cannot take keyboard focus: {Error}",
                     ErrorCodeName(restored.Error()));
    }
}

void GameViewportUi::CheckOverlay() noexcept {
    if (!overlayActive_ || overlayBeginning_) {
        return;
    }

    if (overlayEndPending_) {
        EndOverlayInput();
        return;
    }

    const SharedPtr<ui::Element> layer = overlayInput_.Lock();
    const SharedPtr<ui::Element> focus = overlayFocus_.Lock();
    if (layer && focus && layer->IsWithin(*root_) && focus->IsWithin(*layer)) {
        return;
    }

    Log::Warning(LogGameViewportUi,
                 "The element that covers the game input is gone; call EndOverlayInput before "
                 "removing it. The game receives input again");
    EndOverlayInput();
}

Result<InputRoute> GameViewportUi::RouteOverlay(ObjectHandle player,
                                                const input::InputEvent& event) noexcept {
    input::InputEvent routed = event;
    routed.userId = GameViewportOverlayUser;
    if (IsWindowEvent(event.type)) {
        // 라우터는 창 focus를 잃으면 패드 기억을 비운다. UI 알림이 플레이어를 지우기 전에 알린다.
        auto told = Result<bool>::Success(false);
        if (const auto* entry = FindPlayer(player); entry != nullptr) {
            input::InputEvent noted = event;
            noted.userId = entry->user;
            told = RouteUnhandled(entry->router, noted);
        }

        // 라우터가 실패해도 viewport의 focus와 capture 상태는 맞춘다.
        const auto ui = RouteWindow(routed);
        if (!told || !ui) {
            return Result<InputRoute>::Failure(!told ? told.Error() : ui.Error());
        }

        return Result<InputRoute>::Success(InputRoute::ToGame);
    }

    if (event.type == input::InputEventType::GamepadState) {
        // 층은 패드로 조작하지 않는다. 닫은 뒤 누른 채인 단추가 새 누름으로 보이지 않게 UI, 월드
        // 위젯, 라우터가 상태만 기억한다.
        NoteGamepadState(player, event);
        if (const auto* entry = FindPlayer(player); entry != nullptr && entry->router != nullptr) {
            input::InputEvent noted = event;
            noted.userId = entry->user;
            entry->router->NoteHandled(noted);
        }

        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    if (IsPointerEvent(event.type)) {
        TrackPointer(event);
        TrackButtons(event);
    } else {
        RestoreOverlayFocus();
    }

    auto handled = adapter_.Route(routed);
    // 층 밖을 눌렀거나 팝업이 닫혀 focus가 비었을 수 있다. 다음 글자의 첫 IME 기록이 오기 전에
    // 되돌린다.
    RestoreOverlayFocus();
    return handled ? Result<InputRoute>::Success(InputRoute::ToUi)
                   : Result<InputRoute>::Failure(handled.Error());
}

ui::Application& GameViewportUi::App() noexcept {
    return app_;
}

Result<void> GameViewportUi::AttachRenderer(ui::LaneUiRenderer& renderer,
                                            ui::VectorImageResolver* vectorImages) noexcept {
    auto attached = AttachRenderer(static_cast<ui::UiRenderer&>(renderer), vectorImages);
    if (attached) {
        laneRenderer_ = &renderer;
    }

    return attached;
}

Result<void> GameViewportUi::AttachRenderer(ui::UiRenderer& renderer,
                                            ui::VectorImageResolver* vectorImages) noexcept {
    if (surfaces_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 게임 UI는 창과 같은 감마 공간에서 섞는다(53.8절 3항).
    auto surfaces = UniquePtr<ui::SurfaceRecorder>::TryMake(allocator_, allocator_, renderer,
                                                            ui::UiTargetBlendSpace::Gamma);
    if (!surfaces) {
        return Result<void>::Failure(surfaces.Error());
    }

    surfaces_ = Move(surfaces.Value());
    renderer_ = &renderer;
    surfaces_->SetVectorImages(vectorImages);
    app_.SetVectorImageResolver(vectorImages);
    return Result<void>::Success();
}

void GameViewportUi::DetachRenderer() noexcept {
    if (!surfaces_) {
        return;
    }

    app_.SetVectorImageResolver(nullptr);
    surfaces_.Reset();
    renderer_ = nullptr;
    laneRenderer_ = nullptr;
    // 숨긴 화면은 더 기록하지 않을 수 있다. 다시 기록하면 그 프레임 값을 낸다.
    statistics_.Withdraw();
}

void GameViewportUi::InvalidateSurfaces() noexcept {
    if (surfaces_) {
        surfaces_->InvalidateCaptures();
    }
}

void GameViewportUi::AdvanceTextureContentSeen(uint64 beforeUpload) noexcept {
    if (surfaces_) {
        surfaces_->AdvanceTextureContentSeen(beforeUpload);
    }
}

void GameViewportUi::BeginFrame() noexcept {
    if (!recordedFrame_) {
        statistics_.PublishIdle();
    }

    recordedFrame_ = false;
    app_.BeginFrame();
    CheckOverlay();
}

Result<void> GameViewportUi::UpdateBatch(ui::UiDrawBuffer& buffer) noexcept {
    if (!root_ || width_ == 0 || height_ == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 배율은 창 루트 변환으로 준다(ScreenOverlay·UiDemo와 같은 방식 — UiToolkit 19.2절).
    const Vec2 viewport = LogicalSize();
    if (auto arranged = app_.PrepareLayout(
            ui::Geometry::Root(viewport, {.m00 = scale_, .m11 = scale_}), scale_);
        !arranged) {
        return arranged;
    }

    // 표면 텍스처가 바뀌면 그것을 그리는 요소가 다시 기록되므로 그리기 목록보다 먼저다. 프레임마다
    // 대상을 다시 그리는 화면이라 표면이 바뀌었는지는 볼 필요가 없다.
    if (surfaces_) {
        (void)surfaces_->CaptureChangedContent(renderer_->HasPendingMaterialUpdates());
        if (auto recorded = surfaces_->Record(root_, surfaceFrame_++, width_, height_, buffer);
            !recorded) {
            return Result<void>::Failure(recorded.Error());
        }
    }

    auto cache = app_.UpdateArrangedPaintCache();
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    if (auto updated = batch_.Update(*cache.Value()); !updated) {
        return updated;
    }

    statistics_.PublishFrame(app_, surfaces_.Get(), batch_);
    recordedFrame_ = true;
    return Result<void>::Success();
}

void GameViewportUi::DropSurfacePasses(ui::UiDrawBuffer& buffer, usize keep) noexcept {
    buffer.DiscardPending(keep);
    InvalidateSurfaces();
}

Result<void> GameViewportUi::Record(ui::UiWindowSurfaceId window,
                                    ui::UiDrawBuffer& buffer) noexcept {
    const usize before = buffer.PendingPassCount();
    auto recorded = UpdateBatch(buffer);
    if (recorded) {
        recorded = buffer.AddWindow(window, width_, height_, GameViewportUnusedClear, batch_);
    }

    if (!recorded) {
        DropSurfacePasses(buffer, before);
    }

    return recorded;
}

Result<void> GameViewportUi::RecordToTexture(ui::UiTextureId target,
                                             ui::UiDrawBuffer& buffer) noexcept {
    if (target.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize before = buffer.PendingPassCount();
    auto recorded = UpdateBatch(buffer);
    if (recorded) {
        // 투명 바탕이라 장면 위에 그대로 합성된다.
        recorded =
            buffer.AddRetainedPass(target, width_, height_, GameViewportTextureClear, batch_);
    }

    if (!recorded) {
        DropSurfacePasses(buffer, before);
    }

    return recorded;
}

Result<InputRoute> GameViewportUi::RouteInput(ObjectHandle player,
                                              const input::InputEvent& event) noexcept {
    auto routed = RouteEvent(player, event);
    // 라우팅이 UI focus를 바꿨을 수 있다 — 커서 보임은 viewport focus를 본다(GetCursor).
    SyncWindow();
    return routed;
}

void GameViewportUi::ProcessTextInput(uint32 record) noexcept {
    (void)app_.ProcessTextInput(record);
    // 확정의 처리기가 UI focus를 바꿨을 수 있다.
    SyncWindow();
}

Result<InputRoute> GameViewportUi::RouteEvent(ObjectHandle player,
                                              const input::InputEvent& event) noexcept {
    // IME 기록은 활성 문맥의 것이다. 키처럼 초점·월드 위젯·라우터를 거치면 글자를 잃는다.
    if (event.type == input::InputEventType::TextInputMethod) {
        ProcessTextInput(event.textInputRecord);
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    CheckOverlay();
    if (overlayActive_) {
        return RouteOverlay(player, event);
    }

    const auto* entry = FindPlayer(player);
    if (entry == nullptr) {
        return Result<InputRoute>::Failure(ErrorCode::NotFound);
    }

    input::InputEvent routed = event;
    routed.userId = entry->user;
    // 라우팅 중 처리기가 표를 바꿀 수 있어(플레이어 제거 등) 포인터 값을 먼저 복사한다.
    ui::ScreenInputRouter* router = entry->router;
    if (IsWindowEvent(event.type)) {
        if (auto ui = RouteWindow(routed); !ui) {
            return Result<InputRoute>::Failure(ui.Error());
        }

        // 라우터도 패드 추적을 비운다(FocusLost — 처리기가 플레이어를 지웠으면 그 라우터는
        // 부르지 않는다). 창 사건은 늘 게임에도 준다.
        if (FindPlayer(player) == nullptr) {
            return Result<InputRoute>::Success(InputRoute::ToGame);
        }

        if (auto noted = RouteUnhandled(router, routed); !noted) {
            return Result<InputRoute>::Failure(noted.Error());
        }

        return Result<InputRoute>::Success(InputRoute::ToGame);
    }

    return IsPointerEvent(event.type) ? RoutePointer(player, routed, router)
                                      : RouteKey(player, routed, router);
}

Result<bool> GameViewportUi::RouteUnhandled(ui::ScreenInputRouter* router,
                                            const input::InputEvent& event) noexcept {
    return router != nullptr ? router->RouteUnhandled(event) : Result<bool>::Success(false);
}

void GameViewportUi::TrackPointer(const input::InputEvent& event) noexcept {
    // 자리 없는 단추·휠 사건은 마지막 자리에서 일어난 것이다.
    const bool placed =
        event.type == input::InputEventType::MouseMove ? !event.relative : event.hasPointerPosition;
    if (placed) {
        cursorPosition_ = Vec2(event.x, event.y);
        cursorInside_ = true;
    }

    if (placed || IsTouchEvent(event.type)) {
        lastPointer_ = Vec2(event.x, event.y);
        pointerKnown_ = true;
    }
}

Result<InputRoute> GameViewportUi::RoutePointer(ObjectHandle player, const input::InputEvent& event,
                                                ui::ScreenInputRouter* router) noexcept {
    TrackPointer(event);
    TrackButtons(event);
    const uint32 index = PlayerIndex(player);
    // capture 중 마우스는 UI를 거치지 않는다(UE에서 capture한 viewport가 바로 받는다). 그 단추
    // 사건도 viewport InputKey로 라우터를 거치므로 Menu·modal이면 게임에 주지 않는다. 손가락은 UE
    // capture가 포인터마다 따로인 것처럼 화면 UI를 먼저 거친다(TouchInput TD29).
    if (captured_ && !IsTouchEvent(event.type)) {
        if (ReleasesCaptureOn(event)) {
            ReleaseCapture();
        }

        if (worldInput_ != nullptr) {
            worldInput_->LeavePointers(index);
            // 누름 취소 처리기가 이 플레이어를 지웠으면 라우터도 없다.
            if (FindPlayer(player) == nullptr) {
                return Result<InputRoute>::Success(InputRoute::ToUi);
            }
        }

        auto blocked = RouteUnhandled(router, event);
        if (!blocked) {
            return Result<InputRoute>::Failure(blocked.Error());
        }

        return Result<InputRoute>::Success(blocked.Value() ? InputRoute::ToUi : InputRoute::ToGame);
    }

    // 월드 위젯을 누른 채 끌면 화면 UI 위로 가도 그 위젯이 받는다(UE 마우스 capture).
    if (!state_.ignoreInput && WorldHasCapture(index, event)) {
        auto world = RouteWorldPointer(index, event, true);
        if (!world) {
            return Result<InputRoute>::Failure(world.Error());
        }

        if (router != nullptr && FindPlayer(player) != nullptr) {
            router->NoteHandled(event);
        }

        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    auto handled = adapter_.Route(event);
    if (!handled) {
        return Result<InputRoute>::Failure(handled.Error());
    }

    // UI 처리기가 이 플레이어를 지웠다 — 그 누름은 UI 몫으로 끝난다(capture·라우터 없음).
    if (FindPlayer(player) == nullptr) {
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    if (state_.ignoreInput || handled.Value()) {
        if (router != nullptr && handled.Value()) {
            router->NoteHandled(event);
        }

        // 처리기가 다른 플레이어를 지웠으면 번호가 바뀌었다.
        LeaveWorldPointer(PlayerIndex(player), event);
        SyncWorldFocus(PlayerIndex(player), event.userId, IsPress(event.type));
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    auto world = RouteWorldPointer(PlayerIndex(player), event, false);
    if (!world) {
        return Result<InputRoute>::Failure(world.Error());
    }

    // 월드 위젯 처리기가 이 플레이어를 지웠으면 라우터도 없다.
    if (FindPlayer(player) == nullptr) {
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    if (world.Value()) {
        if (router != nullptr) {
            router->NoteHandled(event);
        }

        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    // capture를 거는 누름은 UE OnMouseButtonDown 순서다(SceneViewport.cpp 703–722행 — 51.6절 UG2a
    // 6항): CapturePermanently의 첫 누름은 라우터·게임 어디에도 주지 않고 capture만 건다.
    const bool press = event.type == input::InputEventType::MouseDown && windowFocused_;
    if (press && state_.captureMode == ui::MouseCaptureMode::CapturePermanently &&
        CaptureStartsOn(event.mouseButton)) {
        BeginCapture(PointerAnchor(), PressCaptureIsRelative());
        return Result<InputRoute>::Success(InputRoute::Consumed);
    }

    auto blocked = RouteUnhandled(router, event);
    if (!blocked) {
        return Result<InputRoute>::Failure(blocked.Error());
    }

    // 화면 동작 처리기가 이 플레이어를 지웠다 — capture 없이 UI 몫으로 끝난다.
    if (FindPlayer(player) == nullptr) {
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    // 그 밖의 모드는 라우팅(게임 입력) 뒤에 capture한다. 라우팅이 설정을 바꿨으면(메뉴를 열어
    // capture 없음 — UE bNewMenuWasOpened) 바뀐 상태로 정하고, 이미 capture가 걸렸으면(영구 capture
    // 설정 적용) 다시 걸지 않는다.
    if (press && !captured_ && windowFocused_ && !state_.ignoreInput &&
        CaptureStartsOn(event.mouseButton)) {
        BeginCapture(PointerAnchor(), PressCaptureIsRelative());
    }

    return Result<InputRoute>::Success(blocked.Value() ? InputRoute::ToUi : InputRoute::ToGame);
}

Result<InputRoute> GameViewportUi::RouteKey(ObjectHandle player, const input::InputEvent& event,
                                            ui::ScreenInputRouter* router) noexcept {
    if (state_.ignoreInput) {
        auto handled = adapter_.Route(event);
        return handled ? Result<InputRoute>::Success(InputRoute::ToUi)
                       : Result<InputRoute>::Failure(handled.Error());
    }

    // UI focus가 있으면 focus 경로가 먼저다(UE Slate). 없으면 viewport focus라 키는 viewport
    // InputKey로 간다 — 라우터가 있으면 라우터가 먼저 보고(동작·focus 없는 navigation·뒤로·차단),
    // 없으면 게임이다.
    const bool focused = static_cast<bool>(app_.GetFocus(event.userId));
    if (worldInput_ != nullptr && event.type == input::InputEventType::GamepadState) {
        if (auto noted = worldInput_->NoteGamepad(PlayerIndex(player), event.userId, event);
            !noted) {
            return Result<InputRoute>::Failure(noted.Error());
        }
    }

    SyncWorldFocus(PlayerIndex(player), event.userId);
    // 월드 위젯의 focus 잃음 처리기가 플레이어를 지웠을 수 있다.
    if (FindPlayer(player) == nullptr) {
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    const uint32 index = PlayerIndex(player);
    if (!focused && worldInput_ != nullptr && worldInput_->HasFocus(index)) {
        auto world = worldInput_->RouteKey(index, event.userId, event);
        if (!world) {
            return Result<InputRoute>::Failure(world.Error());
        }

        const bool removed = FindPlayer(player) == nullptr;
        if (world.Value() || removed) {
            // 화면 UI는 이 패드 상태를 받지 않았다(아래와 같은 까닭으로 맞춘다).
            if (event.type == input::InputEventType::GamepadState) {
                app_.SyncGamepadState(removed ? GameViewportUnroutedUser : event.userId,
                                      event.gamepadIndex, event.gamepad);
            }

            if (router != nullptr && !removed) {
                router->NoteHandled(event);
            }

            return Result<InputRoute>::Success(InputRoute::ToUi);
        }
    }

    if (focused) {
        auto handled = adapter_.Route(event);
        if (!handled) {
            return Result<InputRoute>::Failure(handled.Error());
        }

        // UI 처리기가 이 플레이어를 지웠다 — 그 키는 UI 몫으로 끝난다.
        if (FindPlayer(player) == nullptr) {
            return Result<InputRoute>::Success(InputRoute::ToUi);
        }

        if (handled.Value()) {
            if (router != nullptr) {
                router->NoteHandled(event);
            }

            return Result<InputRoute>::Success(InputRoute::ToUi);
        }
    }

    auto blocked = RouteUnhandled(router, event);
    if (!blocked) {
        return Result<InputRoute>::Failure(blocked.Error());
    }

    // focus가 없어 UI가 이 패드 상태를 받지 않았다 — UI의 패드 상태를 맞춘다(같은 상태면 아무것도
    // 바꾸지 않는다). 맞추지 않으면 그동안 놓은 단추를 UI가 눌린 것으로 기억해 다음에 focus를 얻은
    // 뒤의 첫 누름을 새 누름으로 보지 않는다(51.6절 개정 26). 화면 동작 처리기가 이 플레이어를
    // 지웠어도 맞춘다(개정 27 — UI 패드 상태는 패드 번호마다 하나다).
    const bool removed = FindPlayer(player) == nullptr;
    if (!focused && event.type == input::InputEventType::GamepadState) {
        app_.SyncGamepadState(removed ? GameViewportUnroutedUser : event.userId, event.gamepadIndex,
                              event.gamepad);
    }

    // 화면 동작 처리기가 이 플레이어를 지웠다 — UI 몫으로 끝난다.
    if (removed) {
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    return Result<InputRoute>::Success(blocked.Value() ? InputRoute::ToUi : InputRoute::ToGame);
}

Result<void> GameViewportUi::SetWorldInput(ViewportWorldInput* input) noexcept {
    if (input != nullptr && worldInput_ != nullptr && worldInput_ != input) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    worldInput_ = input;
    return Result<void>::Success();
}

uint32 GameViewportUi::PlayerIndex(ObjectHandle player) const noexcept {
    uint32 index = 0;
    while (index < entries_.Size() && entries_[index].player != player) {
        ++index;
    }

    return index;
}

bool GameViewportUi::WorldHasCapture(uint32 player, const input::InputEvent& event) noexcept {
    if (worldInput_ == nullptr) {
        return false;
    }

    const bool touch = IsTouchEvent(event.type);
    return worldInput_->HasPointerCapture(
        player, event.userId, touch ? ui::PointerSource::Touch : ui::PointerSource::Mouse,
        touch ? event.touchIndex : 0);
}

Result<bool> GameViewportUi::RouteWorldPointer(uint32 player, const input::InputEvent& event,
                                               bool captured) noexcept {
    const bool touch = IsTouchEvent(event.type);
    if (worldInput_ == nullptr || (!touch && !pointerKnown_)) {
        return Result<bool>::Success(false);
    }

    const Vec2 position = touch ? Vec2(event.x, event.y) : lastPointer_;
    // 처리하지 않아도 화면 UI 요소가 위에 있으면 가려진 것이다.
    if (!captured && app_.HitTest(position) != nullptr) {
        LeaveWorldPointer(player, event);
        SyncWorldFocus(player, event.userId, IsPress(event.type));
        return Result<bool>::Success(false);
    }

    ui::PointerEvent pointer{ui::PointerEventType::Move, position};
    pointer.userId = event.userId;
    pointer.button = event.mouseButton;
    pointer.clickCount = event.clickCount;
    switch (event.type) {
    case input::InputEventType::MouseDown:
        pointer.type = ui::PointerEventType::Down;
        break;
    case input::InputEventType::MouseUp:
        pointer.type = ui::PointerEventType::Up;
        break;
    case input::InputEventType::MouseWheel:
        pointer.type = ui::PointerEventType::Wheel;
        pointer.wheel = event.wheel;
        break;
    case input::InputEventType::TouchBegan:
        pointer.type = ui::PointerEventType::Down;
        break;
    case input::InputEventType::TouchEnded:
        pointer.type = event.cancelled ? ui::PointerEventType::Cancel : ui::PointerEventType::Up;
        break;
    default:
        break;
    }

    if (touch) {
        pointer.source = ui::PointerSource::Touch;
        pointer.pointerId = event.touchIndex;
        pointer.button = input::MouseButton::Left;
    }

    auto handled = worldInput_->RoutePointer(player, event.userId, pointer);
    // 누름으로 월드 위젯이 focus를 얻었으면 화면 UI의 focus는 없다.
    // 처리기가 창구를 뗐을 수 있다.
    if (handled && pointer.type == ui::PointerEventType::Down && worldInput_ != nullptr &&
        worldInput_->HasFocus(player)) {
        (void)app_.SetFocus(event.userId, SharedPtr<ui::Element>{});
    }

    return handled;
}

void GameViewportUi::LeaveWorldPointer(uint32 player, const input::InputEvent& event) noexcept {
    if (worldInput_ != nullptr) {
        const bool touch = IsTouchEvent(event.type);
        worldInput_->LeavePointer(player,
                                  touch ? ui::PointerSource::Touch : ui::PointerSource::Mouse,
                                  touch ? event.touchIndex : 0);
    }
}

void GameViewportUi::LeaveWorldPointers(bool mouseOnly) noexcept {
    // 취소 처리기가 플레이어를 지우거나 창구를 뗄 수 있어 매번 다시 본다.
    for (uint32 index = 0; index < entries_.Size() && worldInput_ != nullptr; ++index) {
        if (mouseOnly) {
            worldInput_->LeavePointer(index, ui::PointerSource::Mouse, 0);
        } else {
            worldInput_->LeavePointers(index);
        }
    }
}

void GameViewportUi::SyncWorldFocus(uint32 player, uint32 user, bool pressed) noexcept {
    if (worldInput_ != nullptr && (pressed || app_.GetFocus(user))) {
        worldInput_->ClearFocus(player, user);
    }
}

Result<void> GameViewportUi::RouteWindow(const input::InputEvent& routed) noexcept {
    // 화면 UI(InputAdapter)와 같은 규칙이다: 창 focus를 잃으면 모든 누름을 취소하고, 포인터
    // capture를 잃으면 마우스만 취소하고, 커서가 창을 나가면 누르고 있지 않은 마우스의 hover만
    // 지운다. 마우스는 첫 플레이어 몫이다.
    if (routed.type == input::InputEventType::FocusLost) {
        LeaveWorldPointers(false);
    } else if (routed.type == input::InputEventType::PointerCaptureLost ||
               (routed.type == input::InputEventType::MouseLeave && !WorldHasCapture(0, routed))) {
        LeaveWorldPointers(true);
    }

    if (routed.type == input::InputEventType::MouseLeave) {
        cursorInside_ = false;
    }

    if (routed.type == input::InputEventType::FocusLost) {
        LoseWindowFocus();
    } else if (routed.type == input::InputEventType::PointerCaptureLost) {
        pressedButtons_ = 0;
        ReleaseCapture();
    }

    auto ui = adapter_.Route(routed);
    return ui ? Result<void>::Success() : Result<void>::Failure(ui.Error());
}

void GameViewportUi::NoteGamepadState(ObjectHandle player,
                                      const input::InputEvent& event) noexcept {
    if (event.type != input::InputEventType::GamepadState) {
        return;
    }

    if (worldInput_ != nullptr && !player.IsNull() && FindPlayer(player) != nullptr) {
        // 할당에 실패하면 다음 패드 사건이 다시 알린다.
        (void)worldInput_->NoteGamepad(PlayerIndex(player), FindPlayer(player)->user, event);
    }

    // 플레이어가 있으면 그 사용자로 맞춘다 — 라우팅이 이미 맞춘 상태와 navigation 설정이 같아 다시
    // 불러도 스틱 반복 시각을 건드리지 않는다.
    const auto* entry = player.IsNull() ? nullptr : FindPlayer(player);
    app_.SyncGamepadState(entry != nullptr ? entry->user : GameViewportUnroutedUser,
                          event.gamepadIndex, event.gamepad);
}

Result<void> GameViewportUi::NoteWindowEvent(ObjectHandle player,
                                             const input::InputEvent& event) noexcept {
    if (!IsWindowEvent(event.type)) {
        return Result<void>::Success();
    }

    // null 플레이어(거르기 실패 경로 — 플레이어 표를 믿을 수 없음)는 첫 플레이어 layer의 사용자다.
    // 창 사건은 키보드·마우스의 첫 플레이어 몫이라 MouseLeave의 hover 지우기가 그 사용자에게 간다.
    const PlayerEntry* entry = nullptr;
    if (!player.IsNull()) {
        entry = FindPlayer(player);
    } else if (!entries_.IsEmpty()) {
        entry = &entries_[0];
    }

    input::InputEvent routed = event;
    routed.userId = overlayActive_     ? GameViewportOverlayUser
                    : entry != nullptr ? entry->user
                                       : GameViewportUnroutedUser;
    auto noted = RouteWindow(routed);
    // RouteInput처럼 커서 보임·잠금을 바뀐 viewport 상태에 맞춘다.
    SyncWindow();
    return noted;
}

Result<void> GameViewportUi::SetPlayerRouter(ObjectHandle player,
                                             ui::ScreenInputRouter* router) noexcept {
    auto* entry = FindPlayerForWrite(player);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    entry->router = router;
    return Result<void>::Success();
}

Result<void> GameViewportUi::SetPlayerCursor(ObjectHandle player, bool hasController,
                                             bool showCursor) noexcept {
    auto* entry = FindPlayerForWrite(player);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    entry->hasController = hasController;
    entry->showCursor = showCursor;
    SyncWindow();
    return Result<void>::Success();
}

Result<void> GameViewportUi::SetPlayerUiHidden(ObjectHandle player, bool isHidden) noexcept {
    PlayerEntry* const entry = FindPlayerForWrite(player);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->isUiHidden != isHidden) {
        entry->isUiHidden = isHidden;
        entry->layer->SetVisibility(LayerVisibility(isHidden));
        if (entry->worldWidgets) {
            entry->worldWidgets->SetVisibility(LayerVisibility(isHidden));
        }

        if (entry->screenDrawing) {
            entry->screenDrawing->SetVisibility(DrawingVisibility(isHidden));
        }

        SyncFullScreenVisibility();
    }

    return Result<void>::Success();
}

bool GameViewportUi::IsPlayerUiHidden(ObjectHandle player) const noexcept {
    const PlayerEntry* const entry = FindPlayer(player);
    return entry != nullptr && entry->isUiHidden;
}

void GameViewportUi::SyncFullScreenVisibility() noexcept {
    bool isHidden = false;
    for (const PlayerEntry& entry : entries_) {
        isHidden = isHidden || entry.isUiHidden;
    }

    if (fullScreen_) {
        fullScreen_->SetVisibility(LayerVisibility(isHidden));
    }
}

void GameViewportUi::FocusViewport() noexcept {
    if (auto focused = host_.FocusViewport(); !focused) {
        Log::Warning(LogGameViewportUi, "Could not give the game viewport keyboard focus: {Error}",
                     ErrorCodeName(focused.Error()));
    }
}

void GameViewportUi::CenterCursor() noexcept {
    const Vec2 center = ViewportCenter();
    if (auto moved = host_.SetCursorPosition(center.x, center.y); !moved) {
        Log::Warning(LogGameViewportUi,
                     "Could not move the cursor to the game viewport center: {Error}",
                     ErrorCodeName(moved.Error()));
    }
}

void GameViewportUi::SetInputState(const ViewportInputState& state, bool releaseCapture) noexcept {
    state_ = state;
    if (releaseCapture || state_.ignoreInput ||
        state_.captureMode == ui::MouseCaptureMode::NoCapture) {
        captured_ = false;
    }

    // 입력을 무시하는 동안 월드 위젯이 눌리거나 가리켜진 채 남지 않게 한다.
    if (state_.ignoreInput) {
        LeaveWorldPointers(false);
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
    if (overlayActive_ || !windowFocused_ || state_.ignoreInput ||
        state_.captureMode == ui::MouseCaptureMode::NoCapture) {
        return;
    }

    BeginCapture(PointerAnchor(), true);
}

bool GameViewportUi::IsCaptured() const noexcept {
    return captured_;
}

Result<void> GameViewportUi::ClearUserFocus(ObjectHandle player) noexcept {
    const auto* entry = FindPlayer(player);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const uint32 user = entry->user;
    if (worldInput_ != nullptr) {
        worldInput_->ClearFocus(PlayerIndex(player), user);
    }

    auto cleared = app_.SetFocus(user, SharedPtr<ui::Element>{});
    SyncWindow();
    return cleared;
}

const GameViewportUi::PlayerEntry* GameViewportUi::FindPlayer(ObjectHandle player) const noexcept {
    for (const auto& entry : entries_) {
        if (entry.player == player) {
            return &entry;
        }
    }

    return nullptr;
}

GameViewportUi::PlayerEntry* GameViewportUi::FindPlayerForWrite(ObjectHandle player) noexcept {
    for (auto& entry : entries_) {
        if (entry.player == player) {
            return &entry;
        }
    }

    return nullptr;
}

const GameViewportUi::PlayerEntry* GameViewportUi::FirstControllerPlayer() const noexcept {
    // 항목 순서는 AddPlayerLayer 순서이고 GameInstance의 LocalPlayer 순서와 같다(51.6절 UG2a 3항).
    for (const auto& entry : entries_) {
        if (entry.hasController) {
            return &entry;
        }
    }

    return nullptr;
}

bool GameViewportUi::CaptureSeesCursor() const noexcept {
    const auto* first = FirstControllerPlayer();
    return first != nullptr && first->showCursor;
}

bool GameViewportUi::IsPlayerCursorHidden() const noexcept {
    const auto* first = FirstControllerPlayer();
    return first != nullptr && !first->showCursor;
}

bool GameViewportUi::ViewportHasFocus() const noexcept {
    // UE FSceneViewport::HasFocus(SceneViewport.cpp 111–114행): 첫 Slate 사용자의 focus가 viewport
    // Widget이다. Rocks에서는 창 focus가 있고 첫 플레이어 UI 사용자에게 UI focus가 없음이다.
    if (!windowFocused_ || overlayActive_) {
        return false;
    }

    if (entries_.Size() == 0) {
        return true;
    }

    return !app_.GetFocus(entries_[0].user) &&
           (worldInput_ == nullptr || !worldInput_->HasFocus(0));
}

bool GameViewportUi::CursorShown() const noexcept {
    // UE GetCursor(GameViewportClient.cpp 1136–1139행): capture도 viewport focus도 없으면 기본
    // 커서다(메뉴 버튼이 focus를 가지면 PC가 커서를 숨겨도 보인다).
    if (!captured_ && !ViewportHasFocus()) {
        return true;
    }

    const auto* first = FirstControllerPlayer();
    return first == nullptr || first->showCursor;
}

bool GameViewportUi::IsCursorOverWorld() const noexcept {
    return !overlayActive_ && cursorInside_ && CursorShown() &&
           app_.HitTest(cursorPosition_) == nullptr;
}

bool GameViewportUi::PressCaptureIsRelative() const noexcept {
    return state_.hideCursorDuringCapture || !CaptureSeesCursor();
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
    case ui::MouseCaptureMode::NoCapture:
        return false;
    case ui::MouseCaptureMode::CaptureDuringRightMouseDown:
        return button == input::MouseButton::Right;
    default:
        return true;
    }
}

void GameViewportUi::BeginCapture(Vec2 anchor, bool relative) noexcept {
    captured_ = true;
    relativeCapture_ = relative;
    captureAnchor_ = anchor;
    // 이 뒤 포인터는 UI를 거치지 않으므로 UI의 누름·hover 상태를 지운다.
    app_.CancelPointers(ui::PointerSource::Mouse);
    LeaveWorldPointers(true);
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
    // 왼쪽·가운데·오른쪽이 모두 올라간 놓음에서만 푼다(UE 851행). 커서가 보이면(GetCursor) 모드와
    // 상관없이 푼다(UE 822–826행). 그 밖에는 누르는 동안 모드만 풀고, 오른쪽 모드는 그 놓음이
    // 오른쪽일 때만이다. 숨은 커서의 영구 모드는 놓음으로 풀지 않는다(focus 상실·모드 바꿈).
    if (event.type != input::InputEventType::MouseUp || pressedButtons_ != 0) {
        return false;
    }

    if (CursorShown()) {
        return true;
    }

    switch (state_.captureMode) {
    case ui::MouseCaptureMode::CaptureDuringMouseDown:
        return true;
    case ui::MouseCaptureMode::CaptureDuringRightMouseDown:
        return event.mouseButton == input::MouseButton::Right;
    default:
        return false;
    }
}

void GameViewportUi::SyncWindow() noexcept {
    bool lock = false;
    switch (state_.lockMode) {
    case ui::MouseLockMode::DoNotLock:
        break;
    case ui::MouseLockMode::LockOnCapture:
        lock = captured_;
        break;
    case ui::MouseLockMode::LockAlways:
        lock = true;
        break;
    case ui::MouseLockMode::LockInFullscreen:
        // 전체 화면이면 늘, 창 모드여도 capture 중이면 가둔다(UE ShouldAlwaysLockMouse·
        // LockDuringCapture — GameViewportClient.h 798–801행, 51.6절 UG2a 2항).
        lock = fullscreen_ || captured_;
        break;
    }

    // 덮는 층이 열린 동안에는 가두지 않는다(캡처는 BeginOverlayInput이 풀었다).
    lock = lock && !overlayActive_;

    if (lock != mouseLocked_) {
        if (auto set = host_.SetMouseLocked(lock); !set) {
            Log::Warning(LogGameViewportUi, "Could not change the game window mouse lock: {Error}",
                         ErrorCodeName(set.Error()));
        }

        mouseLocked_ = lock;
    }

    // 상대 이동은 capture를 건 쪽이 정했다(BeginCapture — 커서를 숨기는 capture·PC가 숨긴 커서·
    // GameOnly와 영구 capture 설정 적용). 끌기가 화면 끝에서 멈추지 않는다.
    const bool relative = captured_ && relativeCapture_;
    if (relative != pointerLocked_) {
        if (relative) {
            if (auto locked = host_.LockPointer(captureAnchor_.x, captureAnchor_.y); !locked) {
                Log::Warning(
                    LogGameViewportUi,
                    "Could not lock the game window pointer for relative movement: {Error}",
                    ErrorCodeName(locked.Error()));
            }
        } else {
            host_.UnlockPointer();
        }

        pointerLocked_ = relative;
    }

    // 숨김: 상대 이동 중(커서가 기준점에 붙어 움직이지 않는다), capture 중 숨김(PC 커서가 보일 때만
    // 뜻이 있다 — UE bCursorHiddenDueToCapture), PC가 커서를 숨김(focus나 capture가 있을 때 —
    // GetCursor).
    const bool hidden = relative ||
                        (captured_ && state_.hideCursorDuringCapture && CaptureSeesCursor()) ||
                        !CursorShown();
    if (hidden != cursorHidden_) {
        if (auto set = host_.SetCursorVisible(!hidden); !set) {
            Log::Warning(LogGameViewportUi,
                         "Could not change the game window cursor visibility: {Error}",
                         ErrorCodeName(set.Error()));
        }

        cursorHidden_ = hidden;
    }
}

} // namespace rocks
