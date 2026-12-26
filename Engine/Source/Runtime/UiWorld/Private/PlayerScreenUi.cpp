#include <UiWorld/PlayerScreenUi.h>

#include "PlayerScreenCVars.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Engine/Engine.h>
#include <Gameplay/PlayerController.h>
#include <Localization/Loc.h>
#include <UiScreens/BoundScreenAction.h>
#include <UiScreens/ScreenActionKeys.h>
#include <UiScreens/ScreenContainerWidget.generated.h>
#include <UiScreens/ScreenDeviceKeys.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiScreens/Screen.generated.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSettings.generated.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/PlayerScreenInfo.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlayerScreenUi)

namespace rocks {

namespace {

constexpr LogCategory LogPlayerScreenUi{"UiWorld"};

// 설정의 지원 장치 마스크다(51.7절 UG3a 2·3항).
uint8 PlayerScreenSupportedDevices(const InputIconSettings& settings) noexcept {
    uint8 mask = 0;
    mask |= settings.supportsKeyboardMouse
                ? ui::ScreenInputDeviceBit(ui::ScreenInputDevice::KeyboardMouse)
                : 0;
    mask |= settings.supportsGamepad ? ui::ScreenInputDeviceBit(ui::ScreenInputDevice::Gamepad) : 0;
    mask |= settings.supportsTouch ? ui::ScreenInputDeviceBit(ui::ScreenInputDevice::Touch) : 0;
    return mask;
}

// 설정의 지원 장치를 장치 상태에 넣는다. 기본 장치가 지원 밖이면(설정 모순) Warning 뒤 모든 장치를
// 지원으로 둔다.
void PlayerScreenApplySupportedDevices(ui::ScreenDeviceState& device,
                                       const InputIconSettings& settings) noexcept {
    if (auto applied = device.SetSupportedDevices(PlayerScreenSupportedDevices(settings),
                                                  settings.defaultDevice);
        !applied) {
        Log::Warning(LogPlayerScreenUi,
                     "InputIcons.defaultDevice {Device} is not one of the supported devices; "
                     "every input device stays supported",
                     static_cast<uint32>(settings.defaultDevice));
        (void)device.SetSupportedDevices(ui::AllScreenInputDevices, settings.defaultDevice);
    }
}

constinit CVar<bool> PlayerScreenIgnoreOptOutVar =
    cvar::Var("ui.action_bar.ignore_opt_out", false)
        .Help("Shows screen actions on the action bar even when their binding opts out (UE "
              "ActionBar.IgnoreOptOut).");

constexpr TextLiteral PlayerScreenBackText = Loc("UiScreens.Back", "Back");

// 설정 문맥이 없거나 UiWorld RegisterSettings를 거치지 않은 문맥에는 이 CVar가 없으므로 기본값이다
// (RegisterInputIconSettings가 InputIconSettings와 함께 등록한다 — 51.7절 "UG3b2 구현 세부" 6항).
bool PlayerScreenReadIgnoreOptOut(Engine& engine) noexcept {
    return FindInputIconSettings(engine.Settings()) != nullptr
               ? PlayerScreenIgnoreOptOutVar.Get()
               : PlayerScreenIgnoreOptOutVar.DefaultValue();
}

// 라우팅이 쌓은 주입 하나다(쌓을 때 Sync가 마지막으로 본 PC handle).
struct PlayerScreenInjection {
    ObjectHandle controller{};
    Guid action{};
};

// 활성 동작 목록의 바뀜 지문이다(51.7절 UG3b 6항, "UG3b2 구현 세부" 7항). 다르면 목록을 다시
// 만들고 알린다.
struct PlayerScreenFingerprint {
    const ui::ScreenInputRouter* router = nullptr;
    ObjectHandle controller{};
    ObjectHandle screen{};
    uint64 screenRevision = 0;
    bool displayBack = false;
    Text backName;
    uint64 mappingRevision = 0;
    ui::ScreenInputDevice device = ui::ScreenInputDevice::KeyboardMouse;
    uint64 deviceNotices = 0;
    uint32 userIndex = 0;
    uint64 actionInfoGeneration = 0;
    bool ignoreOptOut = false;
};

bool PlayerScreenSameFingerprint(const PlayerScreenFingerprint& left,
                                 const PlayerScreenFingerprint& right) noexcept {
    return left.router == right.router && left.controller == right.controller &&
           left.screen == right.screen && left.screenRevision == right.screenRevision &&
           left.displayBack == right.displayBack && left.backName.IsIdentical(right.backName) &&
           left.mappingRevision == right.mappingRevision && left.device == right.device &&
           left.deviceNotices == right.deviceNotices && left.userIndex == right.userIndex &&
           left.actionInfoGeneration == right.actionInfoGeneration &&
           left.ignoreOptOut == right.ignoreOptOut;
}

// 모은 동작 하나를 정렬 자리에 넣는다: 뒤로 key 동작이 끝, 그다음 navBarPriority 오름차순, 같으면
// 먼저 모은 것(mapping 순서)이 앞이다(UE CommonBoundActionBar.cpp 223–311행 — UE의 마지막 기준
// handle hash 대신 결정적 순서). backKeys는 out과 같은 자리의 뒤로 key 여부다.
Result<void> PlayerScreenInsertSorted(Array<ui::BoundScreenAction>& out, Array<bool>& backKeys,
                                      ui::BoundScreenAction&& action, bool backKey) noexcept {
    usize at = out.Size();
    for (usize index = 0; index < out.Size(); ++index) {
        const bool later = backKeys[index] != backKey
                               ? backKeys[index]
                               : out[index].navBarPriority > action.navBarPriority;
        if (later) {
            at = index;
            break;
        }
    }

    if (auto reserved = backKeys.TryReserve(backKeys.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto inserted = out.TryInsert(Move(action), at); !inserted) {
        return inserted;
    }

    // 자리는 위에서 잡았다.
    (void)backKeys.TryInsert(backKey, at);
    return Result<void>::Success();
}

// 활성 화면의 표시 동작을 모은다(51.7절 UG3b 4항 — UE GatherActiveBindings와 표시줄 거르기·정렬).
// router의 mapping을 우선순위 순서로 보고, 화면 domain을 받고 그 화면에 바인딩이 있으며 표시하는
// (또는 ignoreOptOut) 것만 둔다. 면제 장치가 아니면 지금 장치의 key가 없는 동작을 뺀다. 끝에 화면
// 뒤로 항목을 더한다. 오류: 할당 실패(out은 일부만 찼을 수 있다 — 부르는 쪽이 버린다).
Result<void> PlayerScreenGather(const ui::ScreenInputRouter& router, const ui::Screen& screen,
                                ObjectHandle screenHandle, const ui::ScreenActionKeys& keys,
                                ui::ScreenInputDevice device, bool ignoreOptOut,
                                Array<ui::BoundScreenAction>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<bool> backKeys(allocator);
    for (const ui::ScreenActionMapping& mapping : router.Mappings()) {
        if (mapping.domain != Guid{} && mapping.domain != screen.ActionDomain()) {
            continue;
        }

        const ui::ScreenActionDisplay* display = screen.FindActionDisplay(mapping.action);
        if (display == nullptr || (!display->displayInActionBar && !ignoreOptOut)) {
            continue;
        }

        // 평가기 표에 없는 action은 설명·key가 없고 priority 0이다(5항).
        ui::ScreenActionInfo info(allocator);
        if (auto known = keys.InfoFor(mapping.action, info); !known) {
            return Result<void>::Failure(known.Error());
        }

        const input::InputKey key = ui::FirstKeyForScreenDevice(info.keys.View(), device);
        if ((display->exemptDevices & ui::ScreenInputDeviceBit(device)) == 0 &&
            key.kind == input::InputKeyKind::None) {
            continue;
        }

        // Touch에서 key가 없으면 키보드 첫 key로 뒤로를 판정한다(UE 227–249행).
        const input::InputKey backProbe =
            device == ui::ScreenInputDevice::Touch && key.kind == input::InputKeyKind::None
                ? ui::FirstKeyForScreenDevice(info.keys.View(),
                                              ui::ScreenInputDevice::KeyboardMouse)
                : key;
        ui::BoundScreenAction action;
        action.domain = mapping.domain;
        action.action = mapping.action;
        action.displayName = display->displayName.IsEmpty() ? info.description.Clone()
                                                            : display->displayName.Clone();
        action.key = key;
        action.navBarPriority = info.navBarPriority;
        action.screen = screenHandle;
        action.screenRevision = screen.BindingRevision();
        if (auto inserted = PlayerScreenInsertSorted(out, backKeys, Move(action),
                                                     ui::IsScreenBackKey(backProbe));
            !inserted) {
            return inserted;
        }
    }

    if (!screen.DisplayBackInActionBar()) {
        return Result<void>::Success();
    }

    ui::BoundScreenAction back;
    back.displayName = screen.OverrideBackDisplayName().IsEmpty()
                           ? Text(PlayerScreenBackText)
                           : screen.OverrideBackDisplayName().Clone();
    back.key = ui::ScreenBackKeyFor(device);
    back.back = true;
    back.screen = screenHandle;
    back.screenRevision = screen.BindingRevision();
    return out.TryPushBack(Move(back));
}

// 화면 mapping context 하나다(원하는 집합의 layer는 같은 에셋의 우선순위 고르기에만 쓴다).
struct PlayerScreenContext {
    AssetId asset{};
    int32 priority = 0;
    int32 layer = 0;
};

// 표에서 에셋의 자리다(없으면 Size).
usize PlayerScreenFindContext(const Array<PlayerScreenContext>& contexts, AssetId asset) noexcept {
    for (usize index = 0; index < contexts.Size(); ++index) {
        if (contexts[index].asset == asset) {
            return index;
        }
    }

    return contexts.Size();
}

// 그 에셋의 첫 기록인지다(참이면 기록한다 — 자리를 못 잡으면 다음에 다시 기록한다).
bool PlayerScreenFirstWarning(Array<AssetId>& warned, AssetId asset) noexcept {
    for (const AssetId& entry : warned) {
        if (entry == asset) {
            return false;
        }
    }

    // 기록하지 못하면 다음 실패도 경고한다.
    (void)warned.TryPushBack(asset);
    return true;
}

// 성공한 에셋의 경고 기록을 지운다(다시 실패하면 다시 경고한다).
void PlayerScreenForgetWarning(Array<AssetId>& warned, AssetId asset) noexcept {
    for (usize index = 0; index < warned.Size(); ++index) {
        if (warned[index] == asset) {
            (void)warned.TryRemoveAtSwap(index);
            return;
        }
    }
}

// 마지막으로 적용한 화면 설정에서 PC 커서 값을 정한다(UE ApplyUIInputConfig 1907–1925행 —
// 영구 capture면 숨김의 반대, 아니면 보임).
bool PlayerScreenCursorFor(const ui::ScreenInputConfig& config) noexcept {
    return ui::IsPermanentCapture(config.captureMode) ? !config.hideCursorDuringCapture : true;
}

} // namespace

// 등록·라우터·PC 의도다. Subsystem은 기본 생성자로 만들어지므로 Initialize가 엔진 allocator로
// 만든다.
struct PlayerScreenUi::State {
    struct Screens {
        ObjectHandle widget;
        int32 layer = 0;
        // 라우터가 참조하는 컨테이너다(라우터보다 오래 산다).
        SharedPtr<ui::ScreenContainer> container;
        UniquePtr<ui::ScreenInputRouter> router;
    };

    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), mappings(allocator), injections(allocator), screens(allocator),
          appliedContexts(allocator), desiredContexts(allocator), warnedContexts(allocator),
          failedContexts(allocator) {
    }

    Allocator& allocator;
    // 모든 라우터가 나누는 동작 키 원천(화면 동작 snapshot — 51.7절 "UG3b2 구현 세부" 3항)과 동작
    // mapping이다(라우터보다 먼저 선언 — 늦게 파괴된다).
    SharedPtr<PlayerScreenInfo> info;
    Array<ui::ScreenActionMapping> mappings;
    // Add/RemoveActionMapping마다 오른다(바뀜 지문).
    uint64 mappingRevision = 0;
    // 마지막으로 알린 활성 동작 목록의 지문이다(없으면 아직 알리기 전).
    PlayerScreenFingerprint fingerprint;
    bool fingerprinted = false;
    // 라우팅이 쌓은 generic 아닌 동작의 주입이다(다음 Sync가 넣는다 — "UG3b3 구현 세부" 5·6항).
    Array<PlayerScreenInjection> injections;
    Array<Screens> screens;
    ui::ScreenInputRouter* active = nullptr;
    // 활성 라우터에 입력 호스트를 걸었는지다(활성 화면이 없으면 뗀다).
    bool hostAttached = false;
    uint64 generation = 0;
    bool routing = false;
    // Sync 중이다(설정 적용이 UI 처리기를 부를 수 있다 — focus 잃음).
    bool syncing = false;
    // RouteInput·Sync 중 Deinitialize됐다(이 Subsystem은 이미 없다 — 돌아온 RouteInput·Sync는
    // this를 쓰지 않는다).
    bool removed = false;

    // 라우팅이나 Sync 중이다(UI 처리기가 돌 수 있다 — 라우터를 지우거나 바꾸지 않는다).
    bool Busy() const noexcept {
        return routing || syncing;
    }

    // 마지막으로 적용한 화면 설정이다(없으면 아직 적용 전 — 가운데로 옮기기·PC 교체 때 커서).
    Optional<ui::ScreenInputConfig> lastConfig;
    bool showCursor = false;
    // showCursor가 어느 PC의 값인지다. null이면 다음에 보는 PC의 값이다(첫 Sync 전에 정한 값 —
    // UE는 BeginPlay에서 켠 bShowMouseCursor가 그 PC에 남는다).
    ObjectHandle cursorController{};
    // 이 플레이어의 라우터들이 나누는 입력 장치다(UE LocalPlayer마다 UCommonInputSubsystem 하나).
    SharedPtr<ui::ScreenDeviceState> device;
    // 장치 설정(InputIconSettings — 51.7절 UG3a 2·3항)을 따르는 설정 문맥과 구독이다. 바뀌면 다음
    // Sync가 지원 장치를 다시 넣는다.
    config::ConfigContext* settings = nullptr;
    DelegateHandle settingsSynced{};
    bool deviceSettingsChanged = false;
    bool canChangeGamepadType = true;

    ObjectHandle controller{};
    // 마지막 Sync에서 PC를 풀었는지다(viewport의 PC 있음 — UE GetFirstLocalPlayerController).
    bool hasController = false;
    bool desiredIgnoreMove = false;
    bool desiredIgnoreLook = false;
    // controller에 적용한 무시다(Controller 무시는 수를 센다).
    bool appliedIgnoreMove = false;
    bool appliedIgnoreLook = false;
    bool flushRequested = false;
    bool flushDue = false;

    // controller에 넣은 화면 mapping context(에셋·우선순위)다. PC가 바뀌면 빈다.
    Array<PlayerScreenContext> appliedContexts;
    // Sync마다 다시 모으는 원하는 집합이다(자리를 다시 쓴다).
    Array<PlayerScreenContext> desiredContexts;
    // 다시 시도하는 실패(상주 아님)를 경고한 에셋이다(에셋마다 한 번).
    Array<AssetId> warnedContexts;
    // 고정된 실패로 멈춘 에셋이다(원하는 집합에서 빠지면 지운다).
    Array<AssetId> failedContexts;
    bool warnedNoInputAssets = false;
};

PlayerScreenUi::PlayerScreenUi() noexcept = default;

PlayerScreenUi::~PlayerScreenUi() noexcept = default;

Result<void> PlayerScreenUi::Initialize(LocalPlayer& player) noexcept {
    Engine& engine = player.GetEngine();
    auto* viewports = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (viewports == nullptr) {
        Log::Error(LogPlayerScreenUi,
                   "PlayerScreenUi needs GameViewportUiSubsystem in EngineConfig::subsystems");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto state = SharedPtr<State>::TryMake(engine.GetAllocator(), engine.GetAllocator());
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    // 장치 상태는 설정의 기본 장치·지원 장치·기본 패드 이름으로 시작한다(51.7절 UG3a 3항 — 설정
    // 문맥이 없는 엔진은 KeyboardMouse·모든 장치·Generic).
    config::ConfigContext* settings = engine.Settings();
    const InputIconSettings* icons = FindInputIconSettings(settings);
    if (settings != nullptr && icons == nullptr) {
        Log::Warning(LogPlayerScreenUi,
                     "InputIconSettings is not registered in the settings context; the player "
                     "starts with KeyboardMouse, every device supported and the Generic gamepad");
    }
    auto device = SharedPtr<ui::ScreenDeviceState>::TryMake(
        engine.GetAllocator(), engine.GetAllocator(),
        icons != nullptr ? icons->defaultDevice : ui::ScreenInputDevice::KeyboardMouse);
    if (!device) {
        return Result<void>::Failure(device.Error());
    }

    if (icons != nullptr) {
        PlayerScreenApplySupportedDevices(*device.Value(), *icons);
        state.Value()->canChangeGamepadType = icons->canChangeGamepadType;
    }

    if (auto named = device.Value()->SetGamepadName(
            icons != nullptr ? icons->StartGamepadName() : InputIconSettings::GenericGamepad);
        !named) {
        return named;
    }

    auto info = SharedPtr<PlayerScreenInfo>::TryMake(engine.GetAllocator(),
                                                     PlayerScreenInfo::ConstructKey{},
                                                     engine.GetAllocator(), device.Value());
    if (!info) {
        return Result<void>::Failure(info.Error());
    }

    if (auto followed = info.Value()->FollowDevice(); !followed) {
        return followed;
    }

    info.Value()->player_ = player.Handle();
    state.Value()->info = Move(info.Value());
    state.Value()->device = Move(device.Value());

    // AddPlayer의 추가 알림 처리기가 이 플레이어의 문맥(Info)을 찾을 수 있게 먼저 채운다
    // (aeff2f473 리뷰 L1). 실패하면 되돌린다. 세대도 먼저 넣는다(AddPlayer는 세대를 바꾸지 않는다 —
    // e017351df 리뷰 L4).
    state.Value()->generation = viewports->AttachGeneration();
    state_ = Move(state.Value());
    engine_ = &engine;
    viewports_ = viewports;
    player_ = player.Handle();
    if (auto added = viewports->AddPlayer(player.Handle()); !added) {
        state_.Reset();
        engine_ = nullptr;
        viewports_ = nullptr;
        player_ = {};
        return added;
    }

    // 설정 다시 읽기는 프레임 시작 sync 안에서 온다 — 표시만 하고 다음 Sync가 지원 장치를 넣는다.
    if (settings != nullptr) {
        auto subscribed = settings->OnSynced().TryAddLambda(
            [state = state_.Get()](const config::SyncChanges& changes) noexcept {
                for (const TypeId& type : changes.settings) {
                    if (type == GeneratedType<InputIconSettings>::Id()) {
                        state->deviceSettingsChanged = true;
                    }
                }
            });
        if (subscribed) {
            state_->settings = settings;
            state_->settingsSynced = subscribed.Value();
        } else {
            Log::Warning(LogPlayerScreenUi,
                         "Could not follow InputIcons settings changes: {Error}; supported "
                         "devices stay as they started",
                         ErrorCodeName(subscribed.Error()));
        }
    }

    return Result<void>::Success();
}

SharedPtr<ui::ScreenDeviceState> PlayerScreenUi::DeviceState() const noexcept {
    return state_ ? state_->device : SharedPtr<ui::ScreenDeviceState>{};
}

SharedPtr<PlayerScreenInfo> PlayerScreenUi::Info() const noexcept {
    return state_ ? state_->info : SharedPtr<PlayerScreenInfo>{};
}

Result<void> PlayerScreenUi::SetGamepadName(StringView name) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!state_->canChangeGamepadType) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return state_->device->SetGamepadName(name);
}

void PlayerScreenUi::Deinitialize(LocalPlayer&) noexcept {
    if (state_ && state_->settings != nullptr) {
        (void)state_->settings->OnSynced().Remove(state_->settingsSynced);
        state_->settings = nullptr;
    }

    if (state_) {
        if (GameViewportUi* viewport = LiveViewport(); viewport != nullptr) {
            (void)viewport->SetPlayerRouter(player_, nullptr);
        }

        if (state_->Busy()) {
            // 이 Subsystem은 Deinitialize 뒤 바로 파괴된다. 라우팅·Sync 중(UI 처리기가 이
            // 플레이어를 지움)이면 지금 도는 라우터가 이 객체를 입력 호스트로 부르지 않게 떼기만
            // 하고, 라우터는 돌아온 RouteInput이 State 사본을 놓을 때 지운다(51.6절 "UG2b 세부"
            // 빌림 순서 2).
            if (state_->active != nullptr && state_->hostAttached) {
                state_->active->SetInputHost(nullptr);
            }

            // 도는 라우터는 처리기 다음 단계에서 막은 것으로 끝난다(뒤로·focus 복구 없음).
            for (auto& screens : state_->screens) {
                if (screens.router) {
                    screens.router->Abandon();
                }
            }

            state_->active = nullptr;
            state_->hostAttached = false;
            state_->removed = true;
        } else {
            DropRouters();
        }
    }

    if (viewports_ != nullptr) {
        viewports_->RemovePlayer(player_);
    }

    // 위젯이 쥔 snapshot에 지움을 한 번 알린다(목록을 비우고 Player()가 null — "UG3b2 구현 세부"
    // 8항). 처리기는 다시 만들기를 표시만 한다.
    if (state_) {
        state_->info->Remove();
    }

    state_.Reset();
    engine_ = nullptr;
    viewports_ = nullptr;
    player_ = {};
}

Result<void> PlayerScreenUi::SetInputMode(const InputModeUiOnly& mode) noexcept {
    GameViewportUi* viewport = LiveViewport();
    if (viewport == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // UE FInputModeUIOnly::ApplyInputMode: focus·잠금 → capture 풀기 → 입력 무시·capture 없음.
    ViewportInputState state = viewport->InputState();
    state.ignoreInput = true;
    state.captureMode = ui::MouseCaptureMode::NoCapture;
    state.lockMode = mode.lockMode;
    viewport->SetInputState(state, true);
    return mode.focus.IsNull() ? Result<void>::Success() : FocusWidget(mode.focus);
}

Result<void> PlayerScreenUi::SetInputMode(const InputModeGameAndUi& mode) noexcept {
    GameViewportUi* viewport = LiveViewport();
    if (viewport == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // UE FInputModeGameAndUI::ApplyInputMode: 누르는 동안 capture, capture 중 커서 숨김.
    ViewportInputState state = viewport->InputState();
    state.ignoreInput = false;
    state.captureMode = ui::MouseCaptureMode::CaptureDuringMouseDown;
    state.lockMode = mode.lockMode;
    state.hideCursorDuringCapture = mode.hideCursorDuringCapture;
    viewport->SetInputState(state, true);
    return mode.focus.IsNull() ? Result<void>::Success() : FocusWidget(mode.focus);
}

Result<void> PlayerScreenUi::SetInputMode(const InputModeGameOnly& mode) noexcept {
    GameViewportUi* viewport = LiveViewport();
    if (viewport == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // UE FInputModeGameOnly::ApplyInputMode: viewport focus·high precision·capture 때 잠금·영구
    // capture(첫 누름 소비 여부). 바로 capture는 늘 상대 이동이다.
    if (auto cleared = viewport->ClearUserFocus(player_); !cleared) {
        return cleared;
    }

    ViewportInputState state = viewport->InputState();
    state.ignoreInput = false;
    state.captureMode = mode.consumeCaptureMouseDown
                            ? ui::MouseCaptureMode::CapturePermanently
                            : ui::MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown;
    state.lockMode = ui::MouseLockMode::LockOnCapture;
    viewport->SetInputState(state);
    viewport->FocusViewport();
    viewport->CaptureNow();
    return Result<void>::Success();
}

Result<void> PlayerScreenUi::AddScreens(ObjectHandle container, int32 layer) noexcept {
    GameViewportUi* viewport = LiveViewport();
    if (viewport == nullptr || !state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (container.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& screens : state_->screens) {
        if (screens.widget == container) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto user = viewport->PlayerUser(player_);
    if (!user) {
        return Result<void>::Failure(user.Error());
    }

    if (auto reserved = state_->screens.TryReserve(state_->screens.Size() + 1); !reserved) {
        return reserved;
    }

    {
        ObjectRegistry& objects = engine_->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto borrowed = objects.ResolveForWrite<ui::ScreenContainerWidget>(access, container);
        if (!borrowed) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto bound = borrowed.Value().Get().Value()->BindPlayer(user.Value()); !bound) {
            return bound;
        }
    }

    State::Screens screens;
    screens.widget = container;
    screens.layer = layer;
    return state_->screens.TryPushBack(Move(screens));
}

Result<void> PlayerScreenUi::RemoveScreens(ObjectHandle container) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (state_->Busy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    GameViewportUi* viewport = LiveViewport();
    for (usize index = 0; index < state_->screens.Size(); ++index) {
        auto& screens = state_->screens[index];
        if (screens.widget != container) {
            continue;
        }

        if (screens.router && screens.router.Get() == state_->active) {
            screens.router->SetInputHost(nullptr);
            state_->active = nullptr;
            state_->hostAttached = false;
            if (viewport != nullptr) {
                (void)viewport->SetPlayerRouter(player_, nullptr);
            }
        }

        return state_->screens.TryRemoveAt(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PlayerScreenUi::AddActionMapping(ui::ScreenActionMapping mapping) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    if (state.Busy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (mapping.action == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ui::ScreenActionMapping& other : state.mappings) {
        if (other.domain == mapping.domain && other.action == mapping.action) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto reserved = state.mappings.TryReserve(state.mappings.Size() + 1); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < state.screens.Size(); ++index) {
        ui::ScreenInputRouter* router = state.screens[index].router.Get();
        if (router == nullptr) {
            continue;
        }

        if (auto added = router->AddMapping(mapping); !added) {
            // 앞 라우터에 넣은 것을 되돌린다(실패하면 아무 라우터에도 남지 않는다).
            for (usize undo = 0; undo < index; ++undo) {
                if (state.screens[undo].router) {
                    (void)state.screens[undo].router->RemoveMapping(mapping.domain, mapping.action);
                }
            }

            return added;
        }
    }

    // 자리는 위에서 잡았다.
    (void)state.mappings.TryPushBack(mapping);
    ++state.mappingRevision;
    return Result<void>::Success();
}

Result<void> PlayerScreenUi::RemoveActionMapping(Guid domain, Guid action) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    if (state.Busy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < state.mappings.Size(); ++index) {
        if (state.mappings[index].domain != domain || state.mappings[index].action != action) {
            continue;
        }

        for (auto& screens : state.screens) {
            if (screens.router) {
                (void)screens.router->RemoveMapping(domain, action);
            }
        }

        ++state.mappingRevision;
        return state.mappings.TryRemoveAt(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<InputRoute> PlayerScreenUi::RouteInput(const input::InputEvent& event) noexcept {
    GameViewportUi* viewport = LiveViewport();
    if (viewport == nullptr || !state_) {
        return Result<InputRoute>::Failure(ErrorCode::NotReady);
    }

    if (state_->Busy()) {
        return Result<InputRoute>::Failure(ErrorCode::Busy);
    }

    // 처리기가 이 플레이어를 지우면 this가 파괴된다 — 라우터 고르기(설정 적용이 focus 잃음
    // 처리기를 부를 수 있다)부터 라우팅 끝까지 State(라우터 포함)를 사본으로 쥐고, 지워졌으면
    // this를 쓰지 않는다. 지운 플레이어의 사건은 UI 몫으로 끝난다(다른 플레이어의 게임 입력이
    // 되지 않는다).
    const SharedPtr<State> keep = state_;
    const ObjectHandle player = player_;
    keep->routing = true;
    SelectRouter(*viewport);
    if (keep->removed) {
        keep->routing = false;
        return Result<InputRoute>::Success(InputRoute::ToUi);
    }

    auto routed = viewport->RouteInput(player, event);
    keep->routing = false;
    if (keep->removed) {
        return routed && routed.Value() == InputRoute::ToGame
                   ? Result<InputRoute>::Success(InputRoute::ToUi)
                   : Move(routed);
    }

    // 라우팅 중 창이 떨어졌으면 미룬 라우터 지우기를 지금 한다.
    (void)LiveViewport();
    return routed;
}

void PlayerScreenUi::Sync(ObjectHandle controllerHandle, PlayerController* controller) noexcept {
    if (!state_) {
        return;
    }

    if (state_->Busy()) {
        // UI 처리기 안의 Sync는 라우팅 중인 라우터를 지울 수 있다 — 하지 않는다(호스트 순서 위반).
        Log::Warning(LogPlayerScreenUi,
                     "PlayerScreenUi::Sync was called while routing input or syncing; it is "
                     "skipped");
        return;
    }

    // 설정 적용이 UI 처리기(focus 잃음)를 부르고 그 처리기가 이 플레이어를 지울 수 있다 — State를
    // 사본으로 쥐고, 지워졌으면 this를 쓰지 않는다. 창이 떨어졌으면 Sync 표시 전에 옛 라우터를
    // 지운다(Sync 중의 LiveViewport는 라우터를 지우지 않는다).
    (void)LiveViewport();
    const SharedPtr<State> keep = state_;
    State& state = *keep;
    state.syncing = true;
    ROCKS_ON_SCOPE_EXIT {
        keep->syncing = false;
    };

    // 설정 다시 읽기(InputIcons 절)의 지원 장치·패드 종류 바꾸기 허용을 넣는다. 지금 패드 이름은
    // 그대로다(UE PostReloadConfig도 지금 패드 종류를 바꾸지 않는다).
    if (state.deviceSettingsChanged && state.settings != nullptr) {
        state.deviceSettingsChanged = false;
        // 바뀜 알림은 등록된 struct에서만 오므로 여기서는 늘 있다.
        if (const InputIconSettings* icons = FindInputIconSettings(state.settings)) {
            state.canChangeGamepadType = icons->canChangeGamepadType;
            PlayerScreenApplySupportedDevices(*state.device, *icons);
        }
    }

    const bool controllerChanged = controllerHandle != state.controller;
    if (controllerChanged) {
        // 새 PC의 무시 수는 0부터이고 커서는 그 PC 값이다 — 마지막 설정에서 PC 부분을 다시 적용한다
        // (UE는 다시 적용하지 않는다 — 51.6절 "UE와 다른 점"). PC를 보기 전에 정한 커서 값은 이
        // PC의 것이다.
        if (!state.cursorController.IsNull()) {
            state.showCursor = state.lastConfig ? PlayerScreenCursorFor(*state.lastConfig) : false;
        }

        state.controller = controllerHandle;
        state.cursorController = controllerHandle;
        state.appliedIgnoreMove = false;
        state.appliedIgnoreLook = false;
        // 새 PC에는 화면 context가 없다(옛 PC의 것은 옛 PC가 끝나며 놓는다). 실패 기록도 PC마다다
        // (끝난 PC·그 PC의 다른 원천 같은 id).
        state.appliedContexts.Clear();
        state.failedContexts.Clear();
        state.warnedContexts.Clear();
    } else if (state.cursorController.IsNull()) {
        // Sync 사이에 정한 커서 값은 이 PC의 것이 된다.
        state.cursorController = controllerHandle;
    }

    state.hasController = controller != nullptr;
    state.info->RefreshKeys(controller, controllerChanged, controllerHandle.IsNull());
    ReportCursor();
    if (GameViewportUi* viewport = LiveViewport(); viewport != nullptr) {
        SelectRouter(*viewport);
        if (!state.removed) {
            // layer가 아직 없으면 숨길 것도 없다. 생긴 다음 Sync가 맞춘다.
            (void)viewport->SetPlayerUiHidden(player_, controller != nullptr &&
                                                           controller->IsGameUiHidden());
        }
    }

    // 라우터를 고른 뒤 활성 동작 목록의 지문을 본다(PC가 없어도 — "UG3b2 구현 세부" 7항).
    if (!state.removed) {
        RefreshActions(state);
    }

    if (state.removed || controller == nullptr) {
        state.flushDue = false;
        state.flushRequested = false;
        if (!state.removed) {
            ApplyInjections(state, controllerHandle, nullptr);
        }

        return;
    }

    if (state.appliedIgnoreMove != state.desiredIgnoreMove) {
        controller->SetIgnoreMoveInput(state.desiredIgnoreMove);
        state.appliedIgnoreMove = state.desiredIgnoreMove;
    }

    if (state.appliedIgnoreLook != state.desiredIgnoreLook) {
        controller->SetIgnoreLookInput(state.desiredIgnoreLook);
        state.appliedIgnoreLook = state.desiredIgnoreLook;
    }

    // UE SetTimerForNextTick(1900–1905행): 앞 프레임에 요청한 Flush를 지금 한다. 그래서 요청한
    // 프레임의 평가가 눌림으로 본 게임 키도 풀린다.
    if (state.flushDue) {
        controller->ActionInput().Flush();
    }

    state.flushDue = state.flushRequested;
    state.flushRequested = false;
    // 평가 전에 넣는다(UE CommonUI 주입 — 그 프레임 평가가 본다).
    ApplyInjections(state, controllerHandle, controller);
    SyncInputContexts(state, *controller);
}

void PlayerScreenUi::SyncInputContexts(State& state, PlayerController& controller) noexcept {
    // 원하는 집합: 컨테이너마다 활성 화면의 mapping context다. 같은 에셋은 높은 layer(같으면
    // 나중에 더한 컨테이너 — 활성 라우터 고르기와 같다)의 우선순위다.
    state.desiredContexts.Clear();
    {
        ObjectRegistry& objects = engine_->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        for (const auto& screens : state.screens) {
            const ObjectHandle active =
                screens.container ? screens.container->ActiveScreen() : ObjectHandle{};
            if (active.IsNull()) {
                continue;
            }

            // 읽지 못한 화면은 컨테이너의 설정 읽기가 이미 경고한다(화면마다 한 번).
            auto screen = objects.Resolve<ui::Screen>(access, active);
            if (!screen) {
                continue;
            }

            const ui::Screen& resolved = *screen.Value().Get().Value();
            const PlayerScreenContext wanted{resolved.InputMapping(),
                                             resolved.InputMappingPriority(), screens.layer};
            if (wanted.asset.IsNull()) {
                continue;
            }

            const usize found = PlayerScreenFindContext(state.desiredContexts, wanted.asset);
            if (found < state.desiredContexts.Size()) {
                if (wanted.layer >= state.desiredContexts[found].layer) {
                    state.desiredContexts[found] = wanted;
                }

                continue;
            }

            if (auto pushed = state.desiredContexts.TryPushBack(wanted); !pushed) {
                Log::Warning(LogPlayerScreenUi,
                             "Could not gather the screen input contexts: {Error}; the applied "
                             "contexts stay as they are",
                             ErrorCodeName(pushed.Error()));
                return;
            }
        }
    }

    // 원하는 집합에서 빠진 에셋의 경고·실패 기록을 지운다(화면이 바뀌어 다시 원하면 다시 시도한다).
    Array<AssetId>* const recordLists[] = {&state.warnedContexts, &state.failedContexts};
    for (Array<AssetId>* records : recordLists) {
        for (usize index = records->Size(); index > 0; --index) {
            if (PlayerScreenFindContext(state.desiredContexts, (*records)[index - 1]) ==
                state.desiredContexts.Size()) {
                (void)records->TryRemoveAtSwap(index - 1);
            }
        }
    }

    // 빠진 것을 뺀다. NotFound는 다른 길로 이미 빠진 것이다. 그 밖의 실패는 다시 해도 같으므로
    // Error를 남기고 표에서 지운다.
    for (usize index = state.appliedContexts.Size(); index > 0; --index) {
        const AssetId asset = state.appliedContexts[index - 1].asset;
        if (PlayerScreenFindContext(state.desiredContexts, asset) < state.desiredContexts.Size()) {
            continue;
        }

        if (auto removed = controller.RemoveInputContext(asset);
            !removed && removed.Error() != ErrorCode::NotFound) {
            Log::Error(LogPlayerScreenUi,
                       "Could not remove the screen input context {High}:{Low}: {Error}",
                       asset.value.high, asset.value.low, ErrorCodeName(removed.Error()));
        }

        (void)state.appliedContexts.TryRemoveAt(index - 1);
    }

    // 새것과 우선순위가 바뀐 것을 넣는다. 로드하지 않는다 — 상주가 아니면(NotReady) Warning 한
    // 번 뒤 다음 Sync에 다시 본다. 고정된 실패(매니페스트에 없음·형식·다른 원천의 같은 id)는 Error
    // 한 번 뒤 그 화면의 inputMapping이 바뀔 때까지 다시 하지 않는다.
    AssetManager* assets = nullptr;
    for (const PlayerScreenContext& wanted : state.desiredContexts) {
        const usize found = PlayerScreenFindContext(state.appliedContexts, wanted.asset);
        const bool known = found < state.appliedContexts.Size();
        if (known && state.appliedContexts[found].priority == wanted.priority) {
            continue;
        }

        bool failedBefore = false;
        for (const AssetId& failed : state.failedContexts) {
            failedBefore = failedBefore || failed == wanted.asset;
        }

        if (failedBefore) {
            continue;
        }

        if (assets == nullptr) {
            assets = viewports_->InputAssets();
            if (assets == nullptr) {
                if (!state.warnedNoInputAssets) {
                    state.warnedNoInputAssets = true;
                    Log::Warning(LogPlayerScreenUi,
                                 "Screen input contexts need an AssetManager: set "
                                 "GameViewportUiSubsystem::SetInputAssets or add "
                                 "EngineAssetsSubsystem; they are not applied");
                }

                return;
            }
        }

        // 넣은 뒤 표에 적지 못하면 다음 Sync가 다시 넣는다 — 자리를 먼저 잡는다.
        if (auto reserved = state.appliedContexts.TryReserve(state.appliedContexts.Size() + 1);
            !reserved) {
            Log::Warning(LogPlayerScreenUi,
                         "Could not record the screen input contexts: {Error}; they are retried",
                         ErrorCodeName(reserved.Error()));
            return;
        }

        auto lease = assets->AcquireResidentLease(wanted.asset);
        if (!lease) {
            if (lease.Error() != ErrorCode::NotReady && lease.Error() != ErrorCode::OutOfMemory) {
                (void)PlayerScreenFirstWarning(state.failedContexts, wanted.asset);
                Log::Error(LogPlayerScreenUi,
                           "Could not hold the screen input context {High}:{Low}: {Error}",
                           wanted.asset.value.high, wanted.asset.value.low,
                           ErrorCodeName(lease.Error()));
            } else if (PlayerScreenFirstWarning(state.warnedContexts, wanted.asset)) {
                Log::Warning(LogPlayerScreenUi,
                             "The screen input context {High}:{Low} is not resident ({Error}); "
                             "the screen creator keeps it loaded. It is retried",
                             wanted.asset.value.high, wanted.asset.value.low,
                             ErrorCodeName(lease.Error()));
            }

            continue;
        }

        if (known) {
            // 우선순위 바꿈은 빼고 다시 넣는다. 같은 에셋을 다시 넣으면 등록 횟수를 세는
            // 컨텍스트는 횟수만 늘고 우선순위는 그대로다(InputActions 4.1절).
            if (auto removed = controller.RemoveInputContext(wanted.asset);
                !removed && removed.Error() != ErrorCode::NotFound) {
                (void)PlayerScreenFirstWarning(state.failedContexts, wanted.asset);
                Log::Error(LogPlayerScreenUi,
                           "Could not change the priority of the screen input context "
                           "{High}:{Low}: {Error}",
                           wanted.asset.value.high, wanted.asset.value.low,
                           ErrorCodeName(removed.Error()));
                continue;
            }

            (void)state.appliedContexts.TryRemoveAt(found);
        }

        if (auto added = controller.AddInputContext(*assets, Move(lease.Value()), wanted.priority);
            !added) {
            if (added.Error() != ErrorCode::OutOfMemory) {
                (void)PlayerScreenFirstWarning(state.failedContexts, wanted.asset);
                Log::Error(LogPlayerScreenUi,
                           "Could not add the screen input context {High}:{Low}: {Error}",
                           wanted.asset.value.high, wanted.asset.value.low,
                           ErrorCodeName(added.Error()));
            } else if (PlayerScreenFirstWarning(state.warnedContexts, wanted.asset)) {
                Log::Warning(LogPlayerScreenUi,
                             "Could not add the screen input context {High}:{Low}: {Error}; it "
                             "is retried",
                             wanted.asset.value.high, wanted.asset.value.low,
                             ErrorCodeName(added.Error()));
            }

            continue;
        }

        // 자리는 위에서 잡았다.
        (void)state.appliedContexts.TryPushBack(PlayerScreenContext{wanted.asset, wanted.priority});
        PlayerScreenForgetWarning(state.warnedContexts, wanted.asset);
    }
}

void PlayerScreenUi::SetShowMouseCursor(bool show) noexcept {
    if (!state_) {
        return;
    }

    // 다음 Sync가 보는 PC의 값이다 — PC가 바뀐 직후(Sync 전) 새 PC 시작 코드가 켠 값이 남는다
    // (UE BeginPlay의 bShowMouseCursor).
    state_->showCursor = show;
    state_->cursorController = {};
    ReportCursor();
}

bool PlayerScreenUi::ShowMouseCursor() const noexcept {
    return state_ && state_->showCursor;
}

ObjectHandle PlayerScreenUi::Player() const noexcept {
    return player_;
}

ui::ScreenInputRouter* PlayerScreenUi::ActiveRouter() const noexcept {
    return state_ ? state_->active : nullptr;
}

void PlayerScreenUi::SetIgnoreMoveInput(bool ignore) noexcept {
    if (state_) {
        state_->desiredIgnoreMove = ignore;
    }
}

void PlayerScreenUi::SetIgnoreLookInput(bool ignore) noexcept {
    if (state_) {
        state_->desiredIgnoreLook = ignore;
    }
}

void PlayerScreenUi::ApplyViewportInput(const ui::ScreenInputConfig& config,
                                        bool touchDevice) noexcept {
    if (!state_) {
        return;
    }

    State& state = *state_;
    const bool firstApply = !state.lastConfig;
    const bool wasHidden = !state.showCursor;
    state.lastConfig = config;
    state.showCursor = PlayerScreenCursorFor(config);
    state.cursorController = state.controller;
    GameViewportUi* viewport = LiveViewport();
    if (viewport == nullptr) {
        return;
    }

    ReportCursor();
    // UE 1907–1950행: capture 모드·잠금 모드·capture 중 숨김은 viewport에, 입력 무시는 쓰지 않는다
    // (메뉴 차단은 라우터 결과다).
    ViewportInputState input = viewport->InputState();
    input.captureMode = config.captureMode;
    input.lockMode = config.lockMode;
    input.hideCursorDuringCapture = config.hideCursorDuringCapture;
    if (ui::IsPermanentCapture(config.captureMode)) {
        // PC 커서가 숨으면 UE는 이 적용에서 한 번 잠근다. Rocks viewport는 잠금을 상태에서
        // 계산하므로 capture 때 잠금으로 쓴다(다시 capture할 때도 잠근다 — 51.6절 "UE와 다른 점").
        if (!state.showCursor && input.lockMode == ui::MouseLockMode::DoNotLock) {
            input.lockMode = ui::MouseLockMode::LockOnCapture;
        }

        viewport->SetInputState(input);
        // UE 1921–1924행: 그 사용자의 Widget focus를 viewport로 옮긴다(UI focus를 비운다). focus
        // 잃음 처리기가 이 플레이어를 지울 수 있다 — 그 뒤로는 this를 쓰지 않는다(state·viewport는
        // RouteInput·Sync가 쥔 사본과 지역 포인터다).
        if (auto cleared = viewport->ClearUserFocus(player_); !cleared) {
            Log::Warning(LogPlayerScreenUi,
                         "Could not move the player focus to the viewport: {Error}",
                         ErrorCodeName(cleared.Error()));
        }

        if (state.removed) {
            return;
        }

        viewport->FocusViewport();
        viewport->CaptureNow();
    } else {
        viewport->SetInputState(input, true);
    }

    // UE 1957–1985행: 커서가 다시 보이면 가운데로 옮긴다. 이 호스트의 첫 적용(bForceRefresh)과
    // 터치는 옮기지 않는다.
    if (wasHidden && state.showCursor && !firstApply && !touchDevice) {
        viewport->CenterCursor();
    }
}

void PlayerScreenUi::FlushPressedKeys() noexcept {
    if (state_) {
        state_->flushRequested = true;
    }
}

bool PlayerScreenUi::InjectScreenAction(Guid action) noexcept {
    if (!state_) {
        return false;
    }

    if (auto pushed =
            state_->injections.TryPushBack(PlayerScreenInjection{state_->controller, action});
        !pushed) {
        Log::Warning(LogPlayerScreenUi,
                     "Could not queue the injection of screen action {High}:{Low}: {Error}",
                     action.high, action.low, ErrorCodeName(pushed.Error()));
        return false;
    }

    return true;
}

void PlayerScreenUi::ApplyInjections(State& state, ObjectHandle controllerHandle,
                                     PlayerController* controller) noexcept {
    // 같은 PC handle을 이 프레임에 풀지 못했으면 PC 교체가 아니다(51.6절 개정 20) — 다음 Sync까지
    // 남긴다(325bab754 리뷰 L2).
    if (controller == nullptr && !controllerHandle.IsNull()) {
        usize kept = 0;
        for (usize index = 0; index < state.injections.Size(); ++index) {
            const PlayerScreenInjection injection = state.injections[index];
            if (injection.controller == controllerHandle) {
                state.injections[kept++] = injection;
                continue;
            }

            Log::Debug(LogPlayerScreenUi,
                       "Dropped the injection of screen action {High}:{Low}: its player "
                       "controller is gone",
                       injection.action.high, injection.action.low);
        }

        // 줄이기만 한다(할당 없음).
        (void)state.injections.TryResize(kept);
        return;
    }

    for (const PlayerScreenInjection& injection : state.injections) {
        if (controller == nullptr || injection.controller != controllerHandle) {
            // 쌓을 때의 PC가 아니다 — 다른 PC에 넣지 않는다(UG3b 7항).
            Log::Debug(LogPlayerScreenUi,
                       "Dropped the injection of screen action {High}:{Low}: its player "
                       "controller is gone",
                       injection.action.high, injection.action.low);
            continue;
        }

        input::PlayerActionInput& input = controller->ActionInput();
        const input::InputActionSettings* settings = input.ActionSettings(injection.action);
        if (settings == nullptr) {
            Log::Debug(LogPlayerScreenUi,
                       "Dropped the injection of screen action {High}:{Low}: the controller has "
                       "no such input action",
                       injection.action.high, injection.action.low);
            continue;
        }

        // 크기 1 값이다(Boolean 참, Axis1D 1, Axis2D (1, 0), Axis3D (1, 0, 0) — UE
        // FInputActionValue(true)를 그 형식으로 바꾼 값).
        const input::InputValue value =
            input::InputValue::FromBool(true).ConvertTo(settings->valueType);
        if (auto injected = input.InjectValue(injection.action, value); !injected) {
            // 위에서 설정을 찾았으므로 NotFound는 평가기 계약이 바뀔 때를 위한 방어다.
            if (injected.Error() == ErrorCode::NotFound) {
                Log::Debug(LogPlayerScreenUi,
                           "Dropped the injection of screen action {High}:{Low}: the controller "
                           "has no such input action",
                           injection.action.high, injection.action.low);
            } else {
                Log::Warning(
                    LogPlayerScreenUi, "Could not inject screen action {High}:{Low}: {Error}",
                    injection.action.high, injection.action.low, ErrorCodeName(injected.Error()));
            }
        }
    }

    state.injections.Clear();
}

Result<void> PlayerScreenUi::FocusWidget(ObjectHandle widget) noexcept {
    return viewports_->FocusWidget(player_, widget);
}

GameViewportUi* PlayerScreenUi::LiveViewport() noexcept {
    if (viewports_ == nullptr || !state_) {
        return nullptr;
    }

    // 창을 떼면 플레이어 layer와 그 Element가 사라진다 — 라우터는 옛 Application을 가리키므로
    // 지운다.
    if (const uint64 generation = viewports_->AttachGeneration();
        generation != state_->generation) {
        if (state_->Busy()) {
            // 라우팅·Sync 중인 라우터는 지우지 않는다 — RouteInput 끝과 다음 Sync 앞에서 다시
            // 본다.
            return nullptr;
        }

        DropRouters();
        state_->generation = generation;
    }

    return viewports_->Viewport();
}

void PlayerScreenUi::SelectRouter(GameViewportUi& viewport) noexcept {
    State& state = *state_;
    State::Screens* best = nullptr;
    // 컨테이너와 라우터는 엔진 Registry의 화면을 읽는다(설정 적용 포함). Sync는 World 빌림 안에서
    // 불리므로 엔진 Registry 범위를 끝까지 연다(범위는 Registry 사이에 겹칠 수 있다).
    ObjectRegistry& objects = engine_->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    for (auto& screens : state.screens) {
        SharedPtr<ui::ScreenContainer> native;
        auto borrowed = objects.ResolveForWrite<ui::ScreenContainerWidget>(access, screens.widget);
        if (borrowed) {
            native = borrowed.Value().Get().Value()->NativeContainer();
        }

        if (native.Get() != screens.container.Get()) {
            // Element가 새로 생겼거나 다시 만들어졌거나 사라졌다 — 라우터를 그 컨테이너에
            // 맞춘다.
            if (screens.router && screens.router.Get() == state.active) {
                screens.router->SetInputHost(nullptr);
                state.active = nullptr;
                state.hostAttached = false;
            }

            screens.router.Reset();
            screens.container = {};
            if (native) {
                auto router = UniquePtr<ui::ScreenInputRouter>::TryMake(
                    state.allocator, state.allocator, viewport.App(), *native);
                if (!router) {
                    Log::Warning(LogPlayerScreenUi,
                                 "Could not create the screen input router: {Error}",
                                 ErrorCodeName(router.Error()));
                    continue;
                }

                if (auto shared = router.Value()->ShareDevice(state.device); !shared) {
                    Log::Warning(LogPlayerScreenUi,
                                 "Could not share the player input device with a screen "
                                 "router: {Error}",
                                 ErrorCodeName(shared.Error()));
                    continue;
                }

                router.Value()->SetActionKeys(state.info.Get());
                bool mapped = true;
                for (const ui::ScreenActionMapping& mapping : state.mappings) {
                    if (auto added = router.Value()->AddMapping(mapping); !added) {
                        Log::Warning(LogPlayerScreenUi,
                                     "Could not add the screen actions to a screen router: "
                                     "{Error}",
                                     ErrorCodeName(added.Error()));
                        mapped = false;
                        break;
                    }
                }

                if (!mapped) {
                    continue;
                }

                screens.router = Move(router.Value());
                screens.container = Move(native);
            }
        }

        // 활성 화면이 있는 컨테이너 중 layer가 가장 큰 것, 같으면 나중에 더한 것이다.
        if (screens.router && !screens.container->ActiveScreen().IsNull() &&
            (best == nullptr || screens.layer >= best->layer)) {
            best = &screens;
        }
    }

    if (best == nullptr) {
        // 활성 화면이 없으면 마지막 라우터가 라우팅만 한다. 설정은 마지막 적용 그대로다(UE
        // 1622–1632행).
        if (state.active != nullptr && state.hostAttached) {
            state.active->SetInputHost(nullptr);
            state.hostAttached = false;
        }

        (void)viewport.SetPlayerRouter(player_, state.active);
        return;
    }

    if (best->router.Get() != state.active || !state.hostAttached) {
        if (state.active != nullptr && state.hostAttached) {
            state.active->SetInputHost(nullptr);
        }

        // 새 라우터는 이 호스트에 마지막으로 적용한 설정에서 이어 간다(UE 라우터 하나 — 같은 모드면
        // 키 풀기·패드 키 취소를 다시 하지 않고, 무시는 바뀐 것만 부른다).
        state.active = best->router.Get();
        state.active->SetInputHost(this, state.lastConfig);
        state.hostAttached = true;
    }

    (void)viewport.SetPlayerRouter(player_, state.active);
    (void)state.active->ApplyInputConfig();
}

void PlayerScreenUi::DropRouters() noexcept {
    State& state = *state_;
    if (state.active != nullptr && state.hostAttached) {
        state.active->SetInputHost(nullptr);
    }

    state.active = nullptr;
    state.hostAttached = false;
    state.screens.Clear();
}

void PlayerScreenUi::ReportCursor() noexcept {
    GameViewportUi* viewport = viewports_ != nullptr ? viewports_->Viewport() : nullptr;
    if (viewport != nullptr && state_) {
        (void)viewport->SetPlayerCursor(player_, state_->hasController, state_->showCursor);
    }
}

void PlayerScreenUi::RefreshActions(State& state) noexcept {
    PlayerScreenInfo& info = *state.info;
    if (GameViewportUi* viewport = viewports_->Viewport(); viewport != nullptr) {
        if (auto user = viewport->PlayerUser(player_)) {
            info.userIndex_ = user.Value();
        }
    }

    PlayerScreenFingerprint print;
    print.router = state.active;
    print.controller = state.controller;
    print.mappingRevision = state.mappingRevision;
    print.device = state.device->Device();
    print.deviceNotices = info.deviceNotices_;
    print.userIndex = info.userIndex_;
    print.actionInfoGeneration = info.actionInfoGeneration_;
    print.ignoreOptOut = PlayerScreenReadIgnoreOptOut(*engine_);

    const ui::ScreenContainer* container = nullptr;
    for (const auto& screens : state.screens) {
        if (screens.router && screens.router.Get() == state.active) {
            container = screens.container.Get();
        }
    }

    Array<ui::BoundScreenAction> actions(state.allocator);
    {
        ObjectRegistry& objects = engine_->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        const ObjectHandle active =
            container != nullptr ? container->ActiveScreen() : ObjectHandle{};
        // 읽지 못한 화면은 컨테이너의 설정 읽기가 이미 경고한다 — 빈 목록이다(5항).
        auto screen = active.IsNull() ? Result<Borrow<ui::Screen>>::Failure(ErrorCode::NotFound)
                                      : objects.Resolve<ui::Screen>(access, active);
        const ui::Screen* resolved = screen ? screen.Value().Get().Value() : nullptr;
        if (resolved != nullptr) {
            print.screen = active;
            print.screenRevision = resolved->BindingRevision();
            print.displayBack = resolved->DisplayBackInActionBar();
            print.backName = resolved->OverrideBackDisplayName().Clone();
        }

        if (state.fingerprinted && PlayerScreenSameFingerprint(state.fingerprint, print)) {
            return;
        }

        if (resolved != nullptr) {
            if (auto gathered = PlayerScreenGather(*state.active, *resolved, active, info,
                                                   print.device, print.ignoreOptOut, actions);
                !gathered) {
                Log::Warning(LogPlayerScreenUi,
                             "Could not gather the active screen actions: {Error}; the previous "
                             "list stays until the next sync",
                             ErrorCodeName(gathered.Error()));
                return;
            }
        }
    }

    state.fingerprint = Move(print);
    state.fingerprinted = true;
    info.Publish(Move(actions));
}

Result<void> RegisterPlayerScreenCVars(config::ConfigContext& context) noexcept {
    return context.Register(PlayerScreenIgnoreOptOutVar);
}

} // namespace rocks
