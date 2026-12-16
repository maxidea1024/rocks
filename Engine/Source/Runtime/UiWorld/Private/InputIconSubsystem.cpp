#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SharedPtr.h>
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

// 설정 문맥이 없는 엔진은 게임 lane에 snapshot이 묶이지 않으므로 CVar 기본값이다(문맥 없음은
// Rebuild가 한 번 알린다).
bool InputIconReadShowKeys(Engine& engine) noexcept {
    return engine.Settings() != nullptr ? InputIconShowKeysVar.Get()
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
        return "repeats an earlier key and is never used";
    case ui::InputIconDiagnosticKind::ShortKeySet:
        return "has fewer than two keys and is never used";
    case ui::InputIconDiagnosticKind::GamepadNameOnNonGamepad:
        return "sets a gamepad name on a set that is not for gamepads";
    }

    return "has an unknown problem";
}

// 없는 key 진단을 한 번만 남기려는 (key 묶음, 장치, 패드 이름) 지문이다.
uint64 InputIconMissingKey(Span<const input::InputKey> keys, ui::ScreenInputDevice device,
                           StringView gamepadName) noexcept {
    uint64 hash = HashCombine(static_cast<uint64>(device), keys.Size());
    for (const input::InputKey& key : keys) {
        hash = HashCombine(hash, input::InputKeySlot(key));
    }

    return device == ui::ScreenInputDevice::Gamepad
               ? HashCombine(hash, HashStringBytesIgnoringAsciiCase(gamepadName))
               : hash;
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

// 늦은 OnReady callback이 Subsystem이 사라진 뒤에 와도 안전하게 버리도록 나눠 쥐는 상자다.
struct InputIconInbox {
    InputIconSubsystem* owner = nullptr;
};

struct InputIconSubsystem::State {
    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), slots(allocator), extra(allocator), retiring(allocator),
          changed(allocator), warnedMissing(allocator) {
    }

    Allocator& allocator;
    Engine* engine = nullptr;
    SharedPtr<InputIconInbox> inbox;
    // 설정 순서의 자료, AddIconSet 자료, 다시 읽기 동안 상주를 이어 잡는 옛 자료다.
    Array<UniquePtr<InputIconSlot>> slots;
    Array<UniquePtr<InputIconSlot>> extra;
    Array<UniquePtr<InputIconSlot>> retiring;
    MulticastDelegate<void()> changed;
    Array<uint64> warnedMissing;
    config::ConfigContext* settings = nullptr;
    DelegateHandle synced{};
    uint64 nextSerial = 1;
    bool started = false;
    bool rebuildPending = false;
    bool showKeys = true;
    bool warnedNoSettings = false;
    bool warnedNoAssets = false;
};

Result<void> RegisterInputIconSettings(config::ConfigContext& context) noexcept {
    if (auto registered = context.RegisterSettings<InputIconSettings>(); !registered) {
        return registered;
    }

    return context.Register(InputIconShowKeysVar);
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
    if (!state_) {
        return;
    }

    Start();
    if (state_->rebuildPending) {
        state_->rebuildPending = false;
        Rebuild();
    }

    if (const bool showKeys = InputIconReadShowKeys(*state_->engine);
        showKeys != state_->showKeys) {
        state_->showKeys = showKeys;
        state_->changed.Broadcast();
    }
}

void InputIconSubsystem::Deinitialize(Engine&) noexcept {
    if (!state_) {
        return;
    }

    state_->inbox->owner = nullptr;
    if (state_->settings != nullptr) {
        (void)state_->settings->OnSynced().Remove(state_->synced);
    }

    // lease·티켓은 AssetManager보다 먼저 놓는다(남은 callback은 Cancelled로 inbox에서 버려진다).
    state_.Reset();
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
                         subscribed.Error());
        }
    }

    Rebuild();
}

void InputIconSubsystem::Rebuild() noexcept {
    State& state = *state_;
    // 옛 자료는 새 목록이 준비될 때까지 상주를 이어 잡는다(같은 자료면 다시 읽지 않는다).
    state.retiring.Clear();
    for (auto& slot : state.slots) {
        slot->serial = 0;
        if (!state.retiring.TryPushBack(Move(slot))) {
            Log::Warning(LogInputIcons, "Could not keep the previous input icon sets resident "
                                        "while the new ones load");
        }
    }

    state.slots.Clear();
    state.warnedMissing.Clear();

    if (state.settings == nullptr) {
        if (!state.warnedNoSettings) {
            state.warnedNoSettings = true;
            Log::Warning(LogInputIcons, "The engine has no settings context; input icons use the "
                                        "default InputIcons settings (no icon sets)");
        }

        state.changed.Broadcast();
        return;
    }

    const InputIconSettings& settings = state.settings->Get<InputIconSettings>();
    AssetManager* assets = nullptr;
    if (!settings.iconSets.IsEmpty()) {
        auto* viewports = state.engine->GetSubsystem<GameViewportUiSubsystem>();
        assets = viewports != nullptr ? viewports->InputAssets() : nullptr;
        if (assets == nullptr && !state.warnedNoAssets) {
            state.warnedNoAssets = true;
            Log::Warning(LogInputIcons,
                         "Input icon sets need an AssetManager: add GameViewportUiSubsystem and "
                         "EngineAssetsSubsystem or call SetInputAssets; {Count} icon sets are not "
                         "loaded",
                         settings.iconSets.Size());
        }
    }

    for (const String& path : settings.iconSets) {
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
                           path.View(), id.Error());
            } else {
                AssetRequest request;
                request.id = id.Value();
                request.expectedType = GeneratedType<ui::InputIconSet>::Id();
                auto ticket = assets->RequestAsset(request);
                if (!ticket) {
                    slot.failed = true;
                    Log::Error(LogInputIcons,
                               "Could not request the input icon set {Path}: {Error}", path.View(),
                               ticket.Error());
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
                       stored.path.View(), registered.Error());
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
                   slot->path.View(), lease.Error());
    } else if (auto adopted = Adopt(*slot, Move(lease.Value())); !adopted) {
        slot->failed = true;
        Log::Error(LogInputIcons, "Could not read the input icon set {Path}: {Error}",
                   slot->path.View(), adopted.Error());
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
                         slot.path.View(), diagnosed.Error());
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

Result<InputIcon> InputIconSubsystem::FindIcon(Span<const input::InputKey> keys,
                                               ui::ScreenInputDevice device,
                                               StringView gamepadName) noexcept {
    if (!state_ || keys.IsEmpty()) {
        return Result<InputIcon>::Failure(ErrorCode::InvalidArgument);
    }

    Start();
    bool waiting = false;
    Array<UniquePtr<InputIconSlot>>* const lists[] = {&state_->slots, &state_->extra};
    for (Array<UniquePtr<InputIconSlot>>* list : lists) {
        for (auto& slot : *list) {
            waiting = waiting || slot->pending;
            if (slot->pending || slot->failed || !slot->lease.IsValid() || slot->device != device ||
                (device == ui::ScreenInputDevice::Gamepad &&
                 !EqualsIgnoringAsciiCase(slot->gamepadName.View(), gamepadName))) {
                continue;
            }

            Result<InputIcon> found = Result<InputIcon>::Failure(ErrorCode::NotFound);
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
                             slot->path.View(), opened.Error());
                continue;
            }

            if (found || found.Error() != ErrorCode::NotFound) {
                if (!found) {
                    Log::Warning(LogInputIcons,
                                 "The icon of {Key} in the input icon set {Path} is not an asset "
                                 "and is not drawn",
                                 input::InputKeyName(keys[0]), slot->path.View());
                }

                return found;
            }
        }
    }

    if (waiting) {
        return Result<InputIcon>::Failure(ErrorCode::NotReady);
    }

    const uint64 missing = InputIconMissingKey(keys, device, gamepadName);
    if (!state_->warnedMissing.Contains(missing) && state_->warnedMissing.TryPushBack(missing)) {
        Log::Warning(LogInputIcons, "No input icon for {Key} ({Count} keys) on {Device} {Gamepad}",
                     input::InputKeyName(keys[0]), keys.Size(), InputIconDeviceName(device),
                     device == ui::ScreenInputDevice::Gamepad ? gamepadName : StringView());
    }

    return Result<InputIcon>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
