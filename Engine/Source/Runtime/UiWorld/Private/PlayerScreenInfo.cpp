#include <UiWorld/PlayerScreenInfo.h>

#include <Core/Diagnostics/Log.h>
#include <Gameplay/PlayerController.h>
#include <UiScreens/ScreenActionMetadata.generated.h>
#include <UiScreens/ScreenActionMetadata.h>

namespace rocks {

namespace {

constexpr LogCategory LogPlayerScreenInfo{"UiWorld"};

} // namespace

PlayerScreenInfo::PlayerScreenInfo(ConstructKey, Allocator& allocator,
                                   SharedPtr<ui::ScreenDeviceState> device) noexcept
    : device_(Move(device)), keys_(allocator), actionInfo_(allocator), actions_(allocator),
      changed_(allocator) {
}

PlayerScreenInfo::~PlayerScreenInfo() noexcept {
    if (followingDevice_) {
        (void)device_->OnChanged().Remove(deviceSubscription_);
    }
}

SharedPtr<ui::ScreenDeviceState> PlayerScreenInfo::DeviceState() const noexcept {
    return device_;
}

ObjectHandle PlayerScreenInfo::Player() const noexcept {
    return player_;
}

uint32 PlayerScreenInfo::UserIndex() const noexcept {
    return userIndex_;
}

Span<const ui::BoundScreenAction> PlayerScreenInfo::Actions() const noexcept {
    return actions_.View();
}

uint64 PlayerScreenInfo::Revision() const noexcept {
    return revision_;
}

MulticastDelegate<void()>& PlayerScreenInfo::OnChanged() noexcept {
    return changed_;
}

Result<void> PlayerScreenInfo::KeysFor(const Guid& action,
                                       Array<input::InputKey>& keys) const noexcept {
    for (const BoundKey& entry : keys_) {
        if (entry.action != action) {
            continue;
        }

        if (auto pushed = keys.TryPushBack(entry.key); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<bool> PlayerScreenInfo::InfoFor(const Guid& action,
                                       ui::ScreenActionInfo& out) const noexcept {
    for (const ActionEntry& entry : actionInfo_) {
        if (entry.action == action) {
            if (auto assigned = out.TryAssign(entry.info); !assigned) {
                return Result<bool>::Failure(assigned.Error());
            }

            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

bool PlayerScreenInfo::IsGenericAction(const Guid& action) const noexcept {
    for (const ActionEntry& entry : actionInfo_) {
        if (entry.action == action) {
            return entry.info.isGeneric;
        }
    }

    return true;
}

Result<void> PlayerScreenInfo::FollowDevice() noexcept {
    auto subscribed = device_->OnChanged().TryAddLambda(
        [this](ui::ScreenInputDevice) noexcept { ++deviceNotices_; });
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    deviceSubscription_ = subscribed.Value();
    followingDevice_ = true;
    return Result<void>::Success();
}

void PlayerScreenInfo::ClearTables() noexcept {
    // 비울 것이 있을 때만 세대를 올린다 — PC가 없는 동안 매 Sync 알리지 않는다(f09d1ac7b 리뷰 M1).
    if (keys_.IsEmpty() && actionInfo_.IsEmpty() && !actionInfoCopied_) {
        return;
    }

    keys_.Clear();
    actionInfo_.Clear();
    actionInfoCopied_ = false;
    ++actionInfoGeneration_;
}

void PlayerScreenInfo::RefreshKeys(const PlayerController* controller, bool controllerChanged,
                                   bool noController) noexcept {
    if (controller == nullptr) {
        if (controllerChanged || noController) {
            ClearTables();
        }

        return;
    }

    const input::PlayerActionInput& input = controller->ActionInput();
    if (auto reserved = keys_.TryReserve(input.BindingCount()); !reserved) {
        // PC가 바뀌었으면 옛 PC의 키·자료를 남기지 않는다(리뷰 L4).
        if (controllerChanged) {
            ClearTables();
        }

        Log::Warning(LogPlayerScreenInfo,
                     "Could not copy the input bindings for screen actions: {Error}; {Kept}",
                     ErrorCodeName(reserved.Error()),
                     controllerChanged ? "they are empty until the next sync"
                                       : "the previous keys stay");
        return;
    }

    keys_.Clear();
    for (usize index = 0; index < input.BindingCount(); ++index) {
        const input::InputBindingView binding = input.Binding(index);
        if (binding.action == Guid{} || !binding.key.IsValid()) {
            continue;
        }

        bool known = false;
        for (const BoundKey& entry : keys_) {
            known = known || (entry.action == binding.action && entry.key == binding.key);
        }

        if (!known) {
            // 자리는 위에서 잡았다.
            (void)keys_.TryPushBack(BoundKey{binding.action, binding.key});
        }
    }

    RefreshActionInfo(input, controllerChanged);
}

void PlayerScreenInfo::RefreshActionInfo(const input::PlayerActionInput& input,
                                         bool controllerChanged) noexcept {
    // 표 구성(주입 전용 항목 더하기·끝난 항목 지우기)은 BindingRevision과 상관없이 바뀐다 — id 열이
    // 같은지도 본다(3abe2574c 리뷰 M1).
    if (!controllerChanged && actionInfoCopied_ && input.BindingRevision() == actionInfoRevision_ &&
        SameActionTable(input)) {
        return;
    }

    Allocator& allocator = actionInfo_.GetAllocator();
    Array<ActionEntry> copied(allocator);
    Result<void> built = copied.TryReserve(input.ActionCount());
    for (usize index = 0; built && index < input.ActionCount(); ++index) {
        const Guid id = input.ActionId(index);
        const input::InputActionSettings* settings = input.ActionSettings(id);
        if (id == Guid{} || settings == nullptr) {
            continue;
        }

        ActionEntry entry(allocator);
        entry.action = id;
        built = KeysFor(id, entry.info.keys);
        ui::ReadScreenActionInfo(*settings, entry.info);
        if (built) {
            // 자리는 위에서 잡았다.
            (void)copied.TryPushBack(Move(entry));
        }
    }

    if (!built) {
        // 다음 Sync에 다시 복사한다. PC가 바뀌었으면 옛 PC의 자료를 남기지 않는다(리뷰 L4).
        actionInfoCopied_ = false;
        if (controllerChanged && !actionInfo_.IsEmpty()) {
            actionInfo_.Clear();
            ++actionInfoGeneration_;
        }

        Log::Warning(LogPlayerScreenInfo,
                     "Could not copy the input action display data: {Error}; {Kept}",
                     ErrorCodeName(built.Error()),
                     controllerChanged ? "it is empty until the next sync"
                                       : "the previous action data stays");
        return;
    }

    actionInfo_ = Move(copied);
    actionInfoRevision_ = input.BindingRevision();
    actionInfoCopied_ = true;
    ++actionInfoGeneration_;
}

bool PlayerScreenInfo::SameActionTable(const input::PlayerActionInput& input) const noexcept {
    usize copied = 0;
    for (usize index = 0; index < input.ActionCount(); ++index) {
        // 표 항목은 늘 설정을 가지므로 0 id만 거른다(RefreshActionInfo와 같은 열 — O(A)).
        const Guid id = input.ActionId(index);
        if (id == Guid{}) {
            continue;
        }

        if (copied >= actionInfo_.Size() || actionInfo_[copied].action != id) {
            return false;
        }

        ++copied;
    }

    return copied == actionInfo_.Size();
}

void PlayerScreenInfo::Publish(Array<ui::BoundScreenAction>&& actions) noexcept {
    actions_ = Move(actions);
    ++revision_;
    changed_.Broadcast();
}

void PlayerScreenInfo::Remove() noexcept {
    actions_.Clear();
    keys_.Clear();
    actionInfo_.Clear();
    actionInfoCopied_ = false;
    player_ = {};
    ++revision_;
    changed_.Broadcast();
}

} // namespace rocks
