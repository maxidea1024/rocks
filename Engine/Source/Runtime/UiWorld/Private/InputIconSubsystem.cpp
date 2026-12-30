#include "PlayerScreenCVars.h"
#include "PlayerTouchControlsCVars.h"
#include "WorldWidgetCVars.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <UiScreens/InputIconSet.generated.h>
#include <UiScreens/InputIconSet.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSettings.generated.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/InputIconSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::InputIconSubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogInputIcons{"UiWorld.InputIcons"};

constinit CVar<bool> InputIconShowKeysVar =
    cvar::Var("ui.input.show_keys", true)
        .Help("Shows input key icons on action icon widgets. Off collapses every icon (UE "
              "CommonInput.ShowKeys).");

// 설정 문맥이 없는 엔진은 게임 lane에 snapshot이 묶이지 않고, UiWorld RegisterSettings를 거치지
// 않은 문맥에는 이 CVar가 없으므로 둘 다 기본값이다(RegisterInputIconSettings가 설정 struct와
// CVar를 함께 등록한다 — 문맥 없음·등록 없음은 Rebuild가 한 번 알린다).
bool InputIconReadShowKeys(Engine& engine) noexcept {
    return FindInputIconSettings(engine.Settings()) != nullptr
               ? InputIconShowKeysVar.Get()
               : InputIconShowKeysVar.DefaultValue();
}

const char* InputIconDeviceName(ui::ScreenInputDevice device) noexcept {
    switch (device) {
    case ui::ScreenInputDevice::KeyboardMouse:
        return "KeyboardMouse";
    case ui::ScreenInputDevice::Gamepad:
        return "Gamepad";
    case ui::ScreenInputDevice::Touch:
        return "Touch";
    }

    return "Unknown";
}

const char* InputIconDiagnosticText(ui::InputIconDiagnosticKind kind) noexcept {
    switch (kind) {
    case ui::InputIconDiagnosticKind::MissingImage:
        return "has no image and is never used";
    case ui::InputIconDiagnosticKind::UnknownKey:
        return "names a key that does not exist";
    case ui::InputIconDiagnosticKind::DuplicateKey:
        return "repeats a key that an earlier entry with an image already covers and is never "
               "used";
    case ui::InputIconDiagnosticKind::DuplicateKeySet:
        return "repeats the keys of an earlier key set with an image and is never used";
    case ui::InputIconDiagnosticKind::ShortKeySet:
        return "has fewer than two keys and is never used";
    case ui::InputIconDiagnosticKind::GamepadNameOnNonGamepad:
        return "sets a gamepad name on a set that is not for gamepads";
    }

    return "has an unknown problem";
}

} // namespace

// 자료 하나다(설정 경로 하나 또는 AddIconSet 하나). 준비되면 lease와 장치·패드 이름 사본을 쥔다.
struct InputIconSlot {
    explicit InputIconSlot(Allocator& allocator) noexcept
        : path(allocator), gamepadName(allocator) {
    }

    String path;
    AssetManager* assets = nullptr;
    LoadTicket ticket;
    AssetLease lease;
    ui::ScreenInputDevice device = ui::ScreenInputDevice::KeyboardMouse;
    String gamepadName;
    uint64 serial = 0;
    bool pending = false;
    bool failed = false;
};

namespace {

// 늦은 OnReady callback이 Subsystem이 사라진 뒤에 와도 안전하게 버리도록 나눠 쥐는 상자다.
struct InputIconInbox {
    InputIconSubsystem* owner = nullptr;
};

// 없는 key 진단을 이미 남긴 (key 묶음, 장치, 패드 이름)이다(값 자체로 비교한다 — 51.7절 UG3a 5항).
struct InputIconMissing {
    explicit InputIconMissing(Allocator& allocator) noexcept
        : keys(allocator), gamepadName(allocator) {
    }

    bool Matches(Span<const input::InputKey> otherKeys, ui::ScreenInputDevice otherDevice,
                 StringView otherGamepadName) const noexcept {
        if (device != otherDevice || keys.Size() != otherKeys.Size()) {
            return false;
        }

        for (usize index = 0; index < keys.Size(); ++index) {
            if (!(keys[index] == otherKeys[index])) {
                return false;
            }
        }

        return device != ui::ScreenInputDevice::Gamepad ||
               EqualsIgnoringAsciiCase(gamepadName.View(), otherGamepadName);
    }

    Array<input::InputKey> keys;
    ui::ScreenInputDevice device = ui::ScreenInputDevice::KeyboardMouse;
    String gamepadName;
};

using InputIconSlotList = Array<UniquePtr<InputIconSlot>>;

} // namespace

struct InputIconSubsystem::State {
    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), slots(allocator), extra(allocator), retiring(allocator),
          changed(allocator), warnedMissing(allocator) {
    }

    Allocator& allocator;
    Engine* engine = nullptr;
    SharedPtr<InputIconInbox> inbox;
    // 설정 순서의 자료, AddIconSet 자료, 다시 읽기 동안 상주와 답을 이어 주는 옛 자료다.
    InputIconSlotList slots;
    InputIconSlotList extra;
    InputIconSlotList retiring;
    MulticastDelegate<void()> changed;
    Array<InputIconMissing> warnedMissing;
    config::ConfigContext* settings = nullptr;
    DelegateHandle synced{};
    uint64 nextSerial = 1;
    bool started = false;
    bool rebuildPending = false;
    // 설정에 자료가 있는데 AssetManager가 없어 읽지 못했다(매니저가 생기면 다시 만든다).
    bool waitingForAssets = false;
    bool shutDown = false;
    bool showKeys = true;
    bool warnedNoSettings = false;
    bool warnedUnregistered = false;
    bool warnedNoAssets = false;
};

Result<void> RegisterInputIconSettings(config::ConfigContext& context) noexcept {
    if (auto registered = context.RegisterSettings<InputIconSettings>(); !registered) {
        return registered;
    }

    if (auto registered = context.Register(InputIconShowKeysVar); !registered) {
        return registered;
    }

    if (auto registered = RegisterPlayerScreenCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterPlayerTouchControlsCVars(context); !registered) {
        return registered;
    }

    return ui::RegisterWorldWidgetCVars(context);
}

const InputIconSettings* FindInputIconSettings(const config::ConfigContext* context) noexcept {
    return context != nullptr ? static_cast<const InputIconSettings*>(
                                    context->FindSettings(GeneratedType<InputIconSettings>::Id()))
                              : nullptr;
}

EngineSubsystemType InputIconSubsystemType() noexcept {
    static const SubsystemKey order[] = {SubsystemKeyOf<EngineAssetsSubsystem>(),
                                         SubsystemKeyOf<GameViewportUiSubsystem>()};
    return MakeSubsystemType<EngineSubsystem, InputIconSubsystem>("InputIcons", {}, order);
}

InputIconSubsystem::InputIconSubsystem() noexcept = default;

InputIconSubsystem::~InputIconSubsystem() noexcept = default;

Result<void> InputIconSubsystem::Initialize(Engine& engine) noexcept {
    auto state = UniquePtr<State>::TryMake(engine.GetAllocator(), engine.GetAllocator());
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    auto inbox = SharedPtr<InputIconInbox>::TryMake(engine.GetAllocator());
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox.Value()->owner = this;
    state.Value()->engine = &engine;
    state.Value()->inbox = Move(inbox.Value());
    state.Value()->showKeys = InputIconReadShowKeys(engine);
    state_ = Move(state.Value());
    return Result<void>::Success();
}

void InputIconSubsystem::OnFrameBegin(Engine&) noexcept {
    if (!state_ || state_->shutDown) {
        return;
    }

    Start();
    if (state_->rebuildPending) {
        state_->rebuildPending = false;
        Rebuild();
    } else if (state_->waitingForAssets) {
        // 호스트가 매니저를 나중에 정했으면(SetInputAssets·EngineAssets) 그때 읽는다.
        auto* viewports = state_->engine->GetSubsystem<GameViewportUiSubsystem>();
        if (viewports != nullptr && viewports->InputAssets() != nullptr) {
            Rebuild();
        }
    }

    if (const bool showKeys = InputIconReadShowKeys(*state_->engine);
        showKeys != state_->showKeys) {
        state_->showKeys = showKeys;
        state_->changed.Broadcast();
    }
}

void InputIconSubsystem::BeginShutdown(Engine&) noexcept {
    Release();
}

void InputIconSubsystem::Deinitialize(Engine&) noexcept {
    Release();
    state_.Reset();
}

void InputIconSubsystem::Release() noexcept {
    if (!state_ || state_->shutDown) {
        return;
    }

    // 모든 Subsystem의 BeginShutdown이 어느 Deinitialize보다 먼저라 EngineAssetsSubsystem 정리 전에
    // lease·티켓을 놓는다(목록 순서와 무관 — 51.7절 UG3a 4항). 남은 callback은 Cancelled로 오고
    // inbox에서 버려진다.
    state_->shutDown = true;
    state_->inbox->owner = nullptr;
    if (state_->settings != nullptr) {
        (void)state_->settings->OnSynced().Remove(state_->synced);
        state_->settings = nullptr;
    }

    state_->retiring.Clear();
    state_->slots.Clear();
    state_->extra.Clear();
}

MulticastDelegate<void()>& InputIconSubsystem::OnIconsChanged() noexcept {
    return state_->changed;
}

bool InputIconSubsystem::ShowKeys() const noexcept {
    return state_ ? state_->showKeys : InputIconShowKeysVar.DefaultValue();
}

usize InputIconSubsystem::PendingIconSets() const noexcept {
    usize pending = 0;
    if (!state_) {
        return pending;
    }

    for (const auto& slot : state_->slots) {
        pending += slot->pending ? 1 : 0;
    }

    return pending;
}

void InputIconSubsystem::Start() noexcept {
    if (state_->started) {
        return;
    }

    state_->started = true;
    state_->settings = state_->engine->Settings();
    if (state_->settings != nullptr) {
        // 다시 읽기는 프레임 시작 sync 안에서 오므로 표시만 하고 다음 OnFrameBegin이 다시 만든다.
        auto subscribed = state_->settings->OnSynced().TryAddLambda(
            [state = state_.Get()](const config::SyncChanges& changes) noexcept {
                for (const TypeId& type : changes.settings) {
                    if (type == GeneratedType<InputIconSettings>::Id()) {
                        state->rebuildPending = true;
                    }
                }
            });
        if (subscribed) {
            state_->synced = subscribed.Value();
        } else {
            Log::Warning(LogInputIcons,
                         "Could not follow InputIcons settings changes: {Error}; reloads are "
                         "ignored",
                         ErrorCodeName(subscribed.Error()));
        }
    }

    Rebuild();
}

void InputIconSubsystem::Rebuild() noexcept {
    State& state = *state_;
    // 옛 자료는 새 목록이 준비될 때까지 상주와 답을 이어 준다(같은 자료면 다시 읽지 않는다). 앞
    // 다시 읽기가 아직 끝나지 않았으면 답하던 옛 자료(retiring)를 그대로 두고 준비 전 목록만 버린다
    // — 연달아 온 다시 읽기가 옛 답을 잃지 않는다.
    if (state.retiring.IsEmpty() || PendingIconSets() == 0) {
        state.retiring.Clear();
        for (auto& slot : state.slots) {
            slot->serial = 0;
            if (!state.retiring.TryPushBack(Move(slot))) {
                Log::Warning(LogInputIcons, "Could not keep the previous input icon sets resident "
                                            "while the new ones load");
            }
        }
    }

    state.slots.Clear();
    state.warnedMissing.Clear();
    state.waitingForAssets = false;

    const InputIconSettings* settings = FindInputIconSettings(state.settings);
    if (settings == nullptr) {
        if (state.settings == nullptr && !state.warnedNoSettings) {
            state.warnedNoSettings = true;
            Log::Warning(LogInputIcons, "The engine has no settings context; input icons use the "
                                        "default InputIcons settings (no icon sets)");
        } else if (state.settings != nullptr && !state.warnedUnregistered) {
            state.warnedUnregistered = true;
            Log::Warning(LogInputIcons,
                         "InputIconSettings is not registered in the settings context (UiWorld "
                         "RegisterSettings did not run); input icons use the default settings "
                         "(no icon sets)");
        }

        state.retiring.Clear();
        state.changed.Broadcast();
        return;
    }

    AssetManager* assets = nullptr;
    if (!settings->iconSets.IsEmpty()) {
        auto* viewports = state.engine->GetSubsystem<GameViewportUiSubsystem>();
        assets = viewports != nullptr ? viewports->InputAssets() : nullptr;
        state.waitingForAssets = assets == nullptr;
        if (assets == nullptr && !state.warnedNoAssets) {
            state.warnedNoAssets = true;
            Log::Warning(LogInputIcons,
                         "Input icon sets need an AssetManager: add GameViewportUiSubsystem and "
                         "EngineAssetsSubsystem or call SetInputAssets; {Count} icon sets load "
                         "when one appears",
                         settings->iconSets.Size());
        }
    }

    for (const String& path : settings->iconSets) {
        auto made = UniquePtr<InputIconSlot>::TryMake(state.allocator, state.allocator);
        if (!made || !made.Value()->path.TryAssign(path.View())) {
            Log::Error(LogInputIcons, "Could not record the input icon set {Path}: out of memory",
                       path.View());
            continue;
        }

        InputIconSlot& slot = *made.Value();
        slot.assets = assets;
        slot.serial = state.nextSerial++;
        slot.failed = assets == nullptr;
        if (assets != nullptr) {
            auto id = assets->FindByPath(path.View());
            if (!id) {
                slot.failed = true;
                Log::Error(LogInputIcons,
                           "The input icon set {Path} is not in the asset manifest: "
                           "{Error}",
                           path.View(), ErrorCodeName(id.Error()));
            } else {
                AssetRequest request;
                request.id = id.Value();
                request.expectedType = GeneratedType<ui::InputIconSet>::Id();
                auto ticket = assets->RequestAsset(request);
                if (!ticket) {
                    slot.failed = true;
                    Log::Error(LogInputIcons,
                               "Could not request the input icon set {Path}: {Error}", path.View(),
                               ErrorCodeName(ticket.Error()));
                } else {
                    slot.ticket = Move(ticket.Value());
                    slot.pending = true;
                }
            }
        }

        if (!state.slots.TryPushBack(Move(made.Value()))) {
            Log::Error(LogInputIcons, "Could not record the input icon set {Path}: out of memory",
                       path.View());
            continue;
        }

        InputIconSlot& stored = *state.slots[state.slots.Size() - 1];
        if (!stored.pending) {
            continue;
        }

        const uint64 serial = stored.serial;
        auto callback = AssetReadyCallback::TryCreate(
            state.allocator, [inbox = state.inbox, serial](Result<AssetLease> lease,
                                                           const AssetDiagnostic&) noexcept {
                if (inbox->owner != nullptr) {
                    inbox->owner->OnIconSetReady(serial, Move(lease));
                }
            });
        Result<void> registered =
            callback ? stored.assets->OnReady(stored.ticket, TaskLane::Game, Move(callback.Value()))
                     : Result<void>::Failure(callback.Error());
        if (!registered) {
            stored.pending = false;
            stored.failed = true;
            stored.ticket = LoadTicket{};
            Log::Error(LogInputIcons, "Could not wait for the input icon set {Path}: {Error}",
                       stored.path.View(), ErrorCodeName(registered.Error()));
        }
    }

    if (PendingIconSets() == 0) {
        state.retiring.Clear();
    }

    state.changed.Broadcast();
}

void InputIconSubsystem::OnIconSetReady(uint64 serial, Result<AssetLease> lease) noexcept {
    State& state = *state_;
    InputIconSlot* slot = nullptr;
    for (auto& candidate : state.slots) {
        if (candidate->serial == serial) {
            slot = candidate.Get();
        }
    }

    // 다시 읽기로 버린 요청의 늦은 결과는 놓기만 한다.
    if (slot == nullptr || !slot->pending) {
        return;
    }

    slot->pending = false;
    slot->ticket = LoadTicket{};
    if (!lease) {
        slot->failed = true;
        Log::Error(LogInputIcons, "Could not load the input icon set {Path}: {Error}",
                   slot->path.View(), ErrorCodeName(lease.Error()));
    } else if (auto adopted = Adopt(*slot, Move(lease.Value())); !adopted) {
        slot->failed = true;
        Log::Error(LogInputIcons, "Could not read the input icon set {Path}: {Error}",
                   slot->path.View(), ErrorCodeName(adopted.Error()));
    }

    if (PendingIconSets() == 0) {
        state.retiring.Clear();
    }

    state.changed.Broadcast();
}

Result<void> InputIconSubsystem::Adopt(InputIconSlot& slot, AssetLease&& lease) noexcept {
    Result<void> read = Result<void>::Success();
    Array<ui::InputIconDiagnostic> diagnostics(state_->allocator);
    AssetManager& assets = *slot.assets;
    auto opened = assets.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        auto set = registry.Resolve<ui::InputIconSet>(registry.OwnerAccess(), object);
        if (!set) {
            read = Result<void>::Failure(set.Error());
            return;
        }

        const ui::InputIconSet& value = *set.Value().Get().Value();
        slot.device = value.device;
        if (auto copied = slot.gamepadName.TryAssign(value.gamepadName.View()); !copied) {
            read = Result<void>::Failure(copied.Error());
            return;
        }

        if (auto diagnosed = value.Diagnose(diagnostics); !diagnosed) {
            Log::Warning(LogInputIcons, "Could not check the input icon set {Path}: {Error}",
                         slot.path.View(), ErrorCodeName(diagnosed.Error()));
        }
    });
    if (!opened) {
        return opened;
    }

    if (!read) {
        return read;
    }

    for (const ui::InputIconDiagnostic& diagnostic : diagnostics) {
        Log::Warning(
            LogInputIcons, "Input icon set {Path}: {List} entry {Index} (key {Key}) {Problem}",
            slot.path.View(), diagnostic.keySet ? "keySetIcons" : "keyIcons", diagnostic.index,
            diagnostic.keyIndex, InputIconDiagnosticText(diagnostic.kind));
    }

    slot.lease = Move(lease);
    return Result<void>::Success();
}

Result<void> InputIconSubsystem::AddIconSet(AssetManager& assets, AssetLease&& lease) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_->shutDown) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (!lease.IsValid()) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Start();
    auto made = UniquePtr<InputIconSlot>::TryMake(state_->allocator, state_->allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->assets = &assets;
    if (auto adopted = Adopt(*made.Value(), Move(lease)); !adopted) {
        return adopted;
    }

    if (auto pushed = state_->extra.TryPushBack(Move(made.Value())); !pushed) {
        return pushed;
    }

    state_->changed.Broadcast();
    return Result<void>::Success();
}

Result<InputIcon> InputIconSubsystem::FindIn(InputIconSlotList& list,
                                             Span<const input::InputKey> keys,
                                             ui::ScreenInputDevice device, StringView gamepadName,
                                             bool waitForPending) noexcept {
    for (auto& slot : list) {
        // 앞 자료가 아직 준비되지 않았으면 그 장치를 몰라 뒤 자료의 답을 줄 수 없다(UE 동기
        // 로드처럼 늘 앞 자료가 이긴다).
        if (slot->pending) {
            if (waitForPending) {
                return Result<InputIcon>::Failure(ErrorCode::NotReady);
            }

            continue;
        }

        if (slot->failed || !slot->lease.IsValid() || slot->device != device ||
            (device == ui::ScreenInputDevice::Gamepad &&
             !EqualsIgnoringAsciiCase(slot->gamepadName.View(), gamepadName))) {
            continue;
        }

        Result<InputIcon> found = Result<InputIcon>::Failure(ErrorCode::NotFound);
        bool imageNotAsset = false;
        AssetManager& assets = *slot->assets;
        auto opened = assets.With(slot->lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = assets.Registry();
            const ObjectAccessContext access = registry.OwnerAccess();
            auto set = registry.Resolve<ui::InputIconSet>(access, object);
            if (!set) {
                found = Result<InputIcon>::Failure(set.Error());
                return;
            }

            const ui::InputIconBrush* brush = set.Value().Get().Value()->FindIcon(keys);
            if (brush == nullptr) {
                return;
            }

            auto image = registry.Resolve<Asset>(access, brush->image.Handle());
            if (!image) {
                imageNotAsset = true;
                found = Result<InputIcon>::Failure(ErrorCode::TypeMismatch);
                return;
            }

            InputIcon icon;
            icon.image = image.Value().Get().Value()->Id();
            icon.imageSize = brush->imageSize;
            icon.tint = brush->tint;
            found = Result<InputIcon>::Success(icon);
        });
        if (!opened) {
            Log::Warning(LogInputIcons, "Could not read the input icon set {Path}: {Error}",
                         slot->path.View(), ErrorCodeName(opened.Error()));
            continue;
        }

        if (found || found.Error() != ErrorCode::NotFound) {
            if (imageNotAsset) {
                Log::Warning(LogInputIcons,
                             "The icon of {Key} in the input icon set {Path} is not an asset "
                             "and is not drawn",
                             input::InputKeyName(keys[0]), slot->path.View());
            } else if (!found) {
                Log::Warning(LogInputIcons,
                             "The input icon set {Path} could not be resolved as an "
                             "InputIconSet: {Error}",
                             slot->path.View(), ErrorCodeName(found.Error()));
            }

            return found;
        }
    }

    return Result<InputIcon>::Failure(ErrorCode::NotFound);
}

Result<InputIcon> InputIconSubsystem::FindIcon(Span<const input::InputKey> keys,
                                               ui::ScreenInputDevice device,
                                               StringView gamepadName) noexcept {
    if (!state_ || keys.IsEmpty()) {
        return Result<InputIcon>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_->shutDown) {
        return Result<InputIcon>::Failure(ErrorCode::ShuttingDown);
    }

    Start();
    // 다시 읽는 동안(새 자료 준비 중)은 옛 목록과 AddIconSet 자료가 답한다 — 아이콘이 접혔다 다시
    // 보이지 않는다.
    if (!state_->retiring.IsEmpty() && PendingIconSets() != 0) {
        InputIconSlotList* const previousLists[] = {&state_->retiring, &state_->extra};
        for (InputIconSlotList* list : previousLists) {
            auto previous = FindIn(*list, keys, device, gamepadName, false);
            if (previous || previous.Error() != ErrorCode::NotFound) {
                return previous;
            }
        }
    }

    InputIconSlotList* const lists[] = {&state_->slots, &state_->extra};
    for (InputIconSlotList* list : lists) {
        auto found = FindIn(*list, keys, device, gamepadName, true);
        if (found || found.Error() != ErrorCode::NotFound) {
            return found;
        }
    }

    for (const InputIconMissing& missing : state_->warnedMissing) {
        if (missing.Matches(keys, device, gamepadName)) {
            return Result<InputIcon>::Failure(ErrorCode::NotFound);
        }
    }

    // 진단 문구의 key 이름들("A+B")이다. 기록 할당이 실패하면 다음 조회가 다시 알린다.
    String names(state_->allocator);
    for (usize index = 0; index < keys.Size(); ++index) {
        (void)names.TryAppend(index == 0 ? StringView() : StringView("+"));
        (void)names.TryAppend(input::InputKeyName(keys[index]));
    }

    if (device == ui::ScreenInputDevice::Gamepad) {
        Log::Warning(LogInputIcons, "No input icon for {Keys} on {Device}/{Gamepad}", names.View(),
                     InputIconDeviceName(device), gamepadName);
    } else {
        Log::Warning(LogInputIcons, "No input icon for {Keys} on {Device}", names.View(),
                     InputIconDeviceName(device));
    }

    InputIconMissing record(state_->allocator);
    record.device = device;
    bool recorded = record.gamepadName.TryAssign(gamepadName).IsOk();
    for (const input::InputKey& key : keys) {
        recorded = recorded && record.keys.TryPushBack(key).IsOk();
    }

    if (recorded) {
        (void)state_->warnedMissing.TryPushBack(Move(record));
    }

    return Result<InputIcon>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
