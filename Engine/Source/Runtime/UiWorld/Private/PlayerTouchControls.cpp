#include <UiWorld/PlayerTouchControls.h>

#include "PlayerTouchControlsCVars.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <UiScreens/TouchControlsAsset.generated.h>
#include <UiScreens/TouchControlsAsset.h>
#include <UiScreens/VirtualJoystickElement.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSettings.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlayerTouchControls)

namespace rocks {

namespace {

constexpr LogCategory LogTouchControls{"UiWorld.TouchControls"};

constinit CVar<bool> TouchControlsAlwaysShowVar =
    cvar::Var("input.always_show_touch_controls", false)
        .Help("Shows the on-screen touch controls on platforms without a touch screen too (UE "
              "bAlwaysShowTouchInterface).");

constinit CVar<String> TouchControlsDefaultVar =
    cvar::Var("input.default_touch_controls", EngineDefaultTouchControlsPath)
        .Help("Package path of the touch controls asset every player starts with. Empty shows no "
              "touch controls (UE DefaultTouchInterface).");

// 설정 문맥이 없거나 UiWorld RegisterSettings를 거치지 않은 문맥에는 이 CVar들이 없으므로
// 기본값이다(RegisterInputIconSettings가 InputIconSettings와 함께 등록한다).
bool TouchControlsRegistered(Engine& engine) noexcept {
    return FindInputIconSettings(engine.Settings()) != nullptr;
}

const char* TouchControlsDiagnosticText(ui::TouchControlsDiagnosticKind kind) noexcept {
    switch (kind) {
    case ui::TouchControlsDiagnosticKind::UnknownKey:
        return "names a key that does not exist";
    case ui::TouchControlsDiagnosticKind::UnsupportedKey:
        return "names a key that touch controls cannot send";
    case ui::TouchControlsDiagnosticKind::UnusedAltKey:
        return "is a button and never sends its alternate key";
    case ui::TouchControlsDiagnosticKind::ButtonWithoutKey:
        return "is a button without a key and sends nothing";
    case ui::TouchControlsDiagnosticKind::NoInteractionArea:
        return "has no interaction area and cannot be touched";
    case ui::TouchControlsDiagnosticKind::NoStickRange:
        return "is a stick without a background size and always sends 0";
    }

    return "has an unknown problem";
}

// 늦은 OnReady callback이 Subsystem이 사라진 뒤에 와도 안전하게 버리도록 나눠 쥐는 상자다.
struct TouchControlsInbox {
    PlayerTouchControls* owner = nullptr;
};

// 그림 참조의 에셋 이름이다. 비었거나 에셋이 아니면 빈 이름이다(그리지 않는다).
ui::UiAssetKey TouchControlsImage(ObjectRegistry& registry, ObjectHandle image) noexcept {
    if (image.IsNull()) {
        return {};
    }

    auto asset = registry.Resolve<Asset>(registry.OwnerAccess(), image);
    if (!asset) {
        Log::Warning(LogTouchControls,
                     "An image of the touch controls is not an asset and is not "
                     "drawn: {Error}",
                     ErrorCodeName(asset.Error()));
        return {};
    }

    return ui::UiAssetKey{asset.Value().Get().Value()->Id().value};
}

} // namespace

struct PlayerTouchControls::State {
    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), defaultPath(allocator), controls(allocator), images(allocator) {
    }

    Allocator& allocator;
    Engine* engine = nullptr;
    GameViewportUiSubsystem* viewports = nullptr;
    ObjectHandle player;
    SharedPtr<TouchControlsInbox> inbox;

    // 원하는 에셋이다. useDefault면 설정의 것, 아니면 chosen이다.
    bool useDefault = true;
    AssetId chosen;
    // 마지막으로 찾은 설정 경로와 그 결과다.
    String defaultPath;
    AssetId defaultAsset;
    bool defaultKnown = false;
    bool defaultFailed = false;

    // 마지막으로 맞춘 에셋이다(읽는 중·준비됨·실패·꺼짐). requestKnown이 거짓이면 다시 맞춘다.
    AssetId requested;
    bool requestKnown = false;
    AssetManager* assets = nullptr;
    LoadTicket ticket;
    uint64 serial = 0;
    bool pending = false;
    bool failed = false;

    // 준비된 컨트롤과 그 에셋이다. 그림은 lease가 상주시킨다.
    AssetId shown;
    AssetLease lease;
    Array<ui::VirtualJoystickControl> controls;
    Array<ui::VirtualJoystickImages> images;
    ui::VirtualJoystickSettings settings;
    // 화면의 Element에 아직 넣지 않았다.
    bool changed = false;

    // 마지막으로 흘린 UI 프레임의 시각이다.
    double lastFrame = 0.0;
    bool visible = true;
    bool warnedNoAssets = false;
    bool warnedElement = false;
};

Result<void> RegisterPlayerTouchControlsCVars(config::ConfigContext& context) noexcept {
    if (auto registered = context.Register(TouchControlsAlwaysShowVar); !registered) {
        return registered;
    }

    return context.Register(TouchControlsDefaultVar);
}

PlayerTouchControls::PlayerTouchControls() noexcept = default;

PlayerTouchControls::~PlayerTouchControls() noexcept = default;

Result<void> PlayerTouchControls::Initialize(LocalPlayer& player) noexcept {
    Engine& engine = player.GetEngine();
    auto* viewports = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (viewports == nullptr) {
        Log::Error(LogTouchControls, "PlayerTouchControls needs GameViewportUiSubsystem in "
                                     "EngineConfig::subsystems");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto state = UniquePtr<State>::TryMake(engine.GetAllocator(), engine.GetAllocator());
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    auto inbox = SharedPtr<TouchControlsInbox>::TryMake(engine.GetAllocator());
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox.Value()->owner = this;
    state.Value()->engine = &engine;
    state.Value()->viewports = viewports;
    state.Value()->player = player.Handle();
    state.Value()->inbox = Move(inbox.Value());
    state_ = Move(state.Value());
    return Result<void>::Success();
}

void PlayerTouchControls::Deinitialize(LocalPlayer&) noexcept {
    if (!state_) {
        return;
    }

    // 남은 callback은 상자에서 버려진다.
    state_->inbox->owner = nullptr;
    if (GameViewportUi* viewport = state_->viewports->Viewport(); viewport != nullptr) {
        viewport->RemoveTouchControls(state_->player);
    }

    state_.Reset();
}

void PlayerTouchControls::Activate(AssetId controls) noexcept {
    if (!state_) {
        return;
    }

    state_->useDefault = false;
    state_->chosen = controls;
    state_->requestKnown = state_->requestKnown && !state_->failed;
}

void PlayerTouchControls::ActivateDefault() noexcept {
    if (!state_) {
        return;
    }

    state_->useDefault = true;
    // 찾지 못한 경로와 실패한 읽기를 다시 해 본다.
    state_->defaultKnown = state_->defaultKnown && !state_->defaultFailed;
    state_->requestKnown = state_->requestKnown && !state_->failed;
}

void PlayerTouchControls::SetVisible(bool visible) noexcept {
    if (state_) {
        state_->visible = visible;
    }
}

bool PlayerTouchControls::IsVisible() const noexcept {
    return state_ && state_->visible;
}

bool PlayerTouchControls::IsLoading() const noexcept {
    return state_ && state_->pending;
}

ui::VirtualJoystickOutput PlayerTouchControls::Update(GameViewportUi& viewport,
                                                      bool mouseActsAsTouch) noexcept {
    if (!state_) {
        return {};
    }

    State& state = *state_;
    const bool alwaysShow = TouchControlsRegistered(*state.engine)
                                ? TouchControlsAlwaysShowVar.Get()
                                : TouchControlsAlwaysShowVar.DefaultValue();
    // UE APlayerController::ShouldDisplayTouchInterface(PlayerController.cpp)와 같은 조건이다.
    if (!ROCKS_PLATFORM_ANDROID && !ROCKS_PLATFORM_IOS && !alwaysShow && !mouseActsAsTouch) {
        Withdraw(viewport);
        return {};
    }

    FollowAsset();
    if (state.controls.IsEmpty()) {
        viewport.RemoveTouchControls(state.player);
        return {};
    }

    auto element = viewport.EnsureTouchControls(state.player);
    if (!element) {
        // 플레이어 layer가 없으면(창이 붙지 않음) 다음 프레임에 다시 본다.
        if (element.Error() != ErrorCode::NotFound && !state.warnedElement) {
            state.warnedElement = true;
            Log::Error(LogTouchControls, "Could not show the touch controls: {Error}",
                       ErrorCodeName(element.Error()));
        }

        return {};
    }

    ui::VirtualJoystickElement& joystick = *element.Value();
    // 창을 다시 붙이면 빈 새 Element가 온다.
    if (state.changed || joystick.State().ControlCount() == 0) {
        auto applied =
            joystick.SetControls(state.controls.View(), state.images.View(), state.settings);
        state.changed = !applied;
        if (!applied && !state.warnedElement) {
            state.warnedElement = true;
            Log::Error(LogTouchControls, "Could not build the touch controls: {Error}",
                       ErrorCodeName(applied.Error()));
        }
    }

    joystick.SetMouseActsAsTouch(mouseActsAsTouch);
    joystick.SetShown(state.visible && !viewport.IsPlayerUiHidden(state.player));
    // UI 프레임 사이에 여러 번 불려도 시간은 한 번만 흐른다.
    const ui::FrameTime& time = viewport.App().GetFrameTime();
    if (time.current != state.lastFrame) {
        state.lastFrame = time.current;
        joystick.Advance(static_cast<float>(time.delta));
    }

    return joystick.TakeOutput();
}

void PlayerTouchControls::Withdraw(GameViewportUi& viewport) noexcept {
    if (!state_) {
        return;
    }

    CancelRequest();
    DropControls();
    state_->requestKnown = false;
    state_->defaultKnown = false;
    viewport.RemoveTouchControls(state_->player);
}

void PlayerTouchControls::ReleaseHeld(GameViewportUi& viewport) noexcept {
    if (!state_) {
        return;
    }

    // 잡고 있는 손가락은 모두 capture이고, capture를 잃은 손가락은 취소다.
    if (auto element = viewport.TouchControls(state_->player); element) {
        viewport.App().ReleasePointerCaptures(*element);
    }
}

void PlayerTouchControls::FollowAsset() noexcept {
    State& state = *state_;
    if (state.useDefault && !ResolveDefault()) {
        // 앞서 고른 에셋이 뒤늦게 뜨지 않게 한다.
        CancelRequest();
        state.requestKnown = false;
        return;
    }

    const AssetId wanted = state.useDefault ? state.defaultAsset : state.chosen;
    if (state.requestKnown && wanted == state.requested) {
        return;
    }

    CancelRequest();
    state.requested = wanted;
    state.requestKnown = true;
    state.failed = false;
    if (wanted == AssetId{}) {
        DropControls();
        return;
    }

    if (wanted == state.shown) {
        return;
    }

    Request(wanted);
}

bool PlayerTouchControls::ResolveDefault() noexcept {
    State& state = *state_;
    const StringView path = TouchControlsRegistered(*state.engine)
                                ? TouchControlsDefaultVar.Get()
                                : TouchControlsDefaultVar.DefaultValue();
    if (state.defaultKnown && path == state.defaultPath.View()) {
        return !state.defaultFailed;
    }

    if (path.IsEmpty()) {
        state.defaultPath.Clear();
        state.defaultAsset = AssetId{};
        state.defaultKnown = true;
        state.defaultFailed = false;
        return true;
    }

    AssetManager* assets = state.viewports->InputAssets();
    if (assets == nullptr) {
        if (!state.warnedNoAssets) {
            state.warnedNoAssets = true;
            Log::Warning(LogTouchControls,
                         "The touch controls {Path} need an AssetManager: add "
                         "EngineAssetsSubsystem or call SetInputAssets",
                         path);
        }

        return false;
    }

    if (auto copied = state.defaultPath.TryAssign(path); !copied) {
        return false;
    }

    state.defaultKnown = true;
    auto found = assets->FindByPath(path);
    state.defaultFailed = !found;
    if (!found) {
        Log::Error(LogTouchControls,
                   "The touch controls {Path} are not in the asset manifest: {Error}", path,
                   ErrorCodeName(found.Error()));
        return false;
    }

    state.defaultAsset = found.Value();
    return true;
}

void PlayerTouchControls::Request(AssetId asset) noexcept {
    State& state = *state_;
    state.assets = state.viewports->InputAssets();
    if (state.assets == nullptr) {
        // 매니저가 생기는 프레임에 다시 요청한다.
        state.requestKnown = false;
        if (!state.warnedNoAssets) {
            state.warnedNoAssets = true;
            Log::Warning(LogTouchControls, "Touch controls need an AssetManager: add "
                                           "EngineAssetsSubsystem or call SetInputAssets");
        }

        return;
    }

    AssetRequest request;
    request.id = asset;
    request.expectedType = GeneratedType<ui::TouchControlsAsset>::Id();
    auto ticket = state.assets->RequestAsset(request);
    if (!ticket) {
        state.failed = true;
        Log::Error(LogTouchControls, "Could not request the touch controls: {Error}",
                   ErrorCodeName(ticket.Error()));
        return;
    }

    state.ticket = Move(ticket.Value());
    state.pending = true;
    const uint64 serial = ++state.serial;
    auto callback = AssetReadyCallback::TryCreate(
        state.allocator,
        [inbox = state.inbox, serial](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (inbox->owner != nullptr) {
                inbox->owner->OnControlsReady(serial, Move(lease));
            }
        });
    const Result<void> registered =
        callback ? state.assets->OnReady(state.ticket, TaskLane::Game, Move(callback.Value()))
                 : Result<void>::Failure(callback.Error());
    if (!registered) {
        CancelRequest();
        state.failed = true;
        Log::Error(LogTouchControls, "Could not wait for the touch controls: {Error}",
                   ErrorCodeName(registered.Error()));
    }
}

void PlayerTouchControls::CancelRequest() noexcept {
    state_->pending = false;
    state_->ticket = LoadTicket{};
}

void PlayerTouchControls::OnControlsReady(uint64 serial, Result<AssetLease> lease) noexcept {
    State& state = *state_;
    // 다른 에셋으로 바꾼 뒤에 온 앞 요청의 결과는 놓기만 한다.
    if (!state.pending || serial != state.serial) {
        return;
    }

    CancelRequest();
    const Result<void> adopted =
        lease ? Adopt(Move(lease.Value())) : Result<void>::Failure(lease.Error());
    if (!adopted) {
        state.failed = true;
        Log::Error(LogTouchControls, "Could not load the touch controls: {Error}",
                   ErrorCodeName(adopted.Error()));
    }
}

Result<void> PlayerTouchControls::Adopt(AssetLease&& lease) noexcept {
    State& state = *state_;
    Array<ui::VirtualJoystickControl> controls(state.allocator);
    Array<ui::VirtualJoystickImages> images(state.allocator);
    Array<ui::TouchControlsDiagnostic> diagnostics(state.allocator);
    ui::VirtualJoystickSettings settings;
    Result<void> read = Result<void>::Success();
    auto opened = state.assets->With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = state.assets->Registry();
        auto resolved = registry.Resolve<ui::TouchControlsAsset>(registry.OwnerAccess(), object);
        if (!resolved) {
            read = Result<void>::Failure(resolved.Error());
            return;
        }

        const ui::TouchControlsAsset& asset = *resolved.Value().Get().Value();
        settings = asset.JoystickSettings();
        read = asset.BuildControls(controls);
        if (read) {
            read = images.TryReserve(asset.controls.Size());
        }

        if (!read) {
            return;
        }

        for (usize index = 0; index < asset.controls.Size(); ++index) {
            const ui::TouchControl& control = asset.controls[index];
            (void)images.TryPushBack(
                {TouchControlsImage(registry, control.backgroundImage.Handle()),
                 TouchControlsImage(registry, control.thumbImage.Handle())});
        }

        if (auto diagnosed = asset.Diagnose(diagnostics); !diagnosed) {
            Log::Warning(LogTouchControls, "Could not check the touch controls: {Error}",
                         ErrorCodeName(diagnosed.Error()));
        }
    });
    if (!opened) {
        return opened;
    }

    if (!read) {
        return read;
    }

    for (const ui::TouchControlsDiagnostic& diagnostic : diagnostics) {
        Log::Warning(LogTouchControls, "Touch control {Index} {Problem} ({Field})",
                     diagnostic.control, TouchControlsDiagnosticText(diagnostic.kind),
                     diagnostic.altKey ? "altKey" : "mainKey");
    }

    state.controls = Move(controls);
    state.images = Move(images);
    state.settings = settings;
    state.lease = Move(lease);
    state.shown = state.requested;
    state.changed = true;
    state.warnedElement = false;
    return Result<void>::Success();
}

void PlayerTouchControls::DropControls() noexcept {
    state_->controls.Clear();
    state_->images.Clear();
    state_->lease = AssetLease{};
    state_->shown = AssetId{};
    state_->changed = false;
}

} // namespace rocks
