#include "AbilityInputBinder.h"

#include "AbilitySystemState.h"
#include "AbilityWorldState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Gameplay/Components/InputComponent.generated.h>
#include <Gameplay/Components/InputComponent.h>
#include <InputActions/ActionEvent.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

using input::ActionEvent;

constexpr ActionEvent EndingEvents = ActionEvent::Completed | ActionEvent::Canceled;
constexpr ActionEvent AllEvents =
    ActionEvent::Triggered | ActionEvent::Started | ActionEvent::Ongoing | EndingEvents;

} // namespace

AbilityInputBinder::AbilityInputBinder(AbilitySystemState& owner, Allocator& allocator) noexcept
    : owner_(owner), allocator_(&allocator) {
}

void AbilityInputBinder::Report(const char* problem, AssetId map, ErrorCode error) const noexcept {
    const AbilitySystemComponent& component = owner_.Component();
    Log::Error(LogAbilities,
               "The ability system of actor {Owner} {Problem} Ability Input Map {Asset}: {Error}",
               component.GetWorld().GetEntityId(component.GetOwner()), problem, map,
               ErrorCodeName(error));
}

// --- 잇기 ---

Result<void> AbilityInputBinder::Bind(ObjectHandle input, AssetId map,
                                      AbilityTemplateLease&& lease) noexcept {
    // 앞의 것을 풀며 부른 게임 코드가 컴포넌트를 World에서 뺄 수 있다.
    const SharedPtr<AbilitySystemState> hold = owner_.SharedFromThis();
    Unbind();
    // 그 게임 코드가 새로 이었으면 나중에 끝나는 이쪽이 이긴다. 새것은 아직 누른 것이 없다.
    Unbind();
    if (closed_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto made = SharedPtr<Link>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const SharedPtr<Link> link = Move(made.Value());
    link->input = input;
    link->map = map;
    link->lease = Move(lease);
    auto waiter = AbilityTemplateLease::Finished::TryCreate(
        *allocator_, [weakState = WeakPtr<AbilitySystemState>(hold),
                      weakLink = WeakPtr<Link>(link)](ErrorCode error) noexcept {
            const SharedPtr<AbilitySystemState> state = weakState.Lock();
            const SharedPtr<Link> live = weakLink.Lock();
            if (state && live) {
                state->Input().OnRead(live, error);
            }
        });
    if (!waiter) {
        return Result<void>::Failure(waiter.Error());
    }

    link_ = link;
    // 이미 다 읽은 표면 여기서 바로 잇는다.
    auto waiting = link->lease.OnFinished(Move(waiter.Value()));
    if (!waiting && link_.Get() == link.Get()) {
        link_.Reset();
    }

    return waiting;
}

void AbilityInputBinder::OnRead(const SharedPtr<Link>& link, ErrorCode error) noexcept {
    // 읽는 동안 풀었거나 다른 것에 이었다.
    if (link_.Get() != link.Get()) {
        return;
    }

    if (error != ErrorCode::None) {
        link_.Reset();
        Report("can't read", link->map, error);
        return;
    }

    if (!owner_.Component().GetWorld().Resolve<InputComponent>(link->input)) {
        // 읽는 동안 플레이어가 Pawn을 떠났다.
        link_.Reset();
        return;
    }

    const SharedPtr<const AbilityTemplateSet> map = link->lease.Templates();
    const Span<const AbilityInputTemplate> inputs = map->Inputs();
    auto bound = link->entries.TryReserve(inputs.Size());
    if (bound) {
        for (const AbilityInputTemplate& input : inputs) {
            // 자리는 위에서 잡았다.
            (void)link->entries.TryPushBack(Entry{.tag = input.tag});
        }

        bound = BindEntries(link);
    }

    if (!bound) {
        link_.Reset();
        Report("can't bind", link->map, bound.Error());
    }
}

Result<void> AbilityInputBinder::BindEntries(const SharedPtr<Link>& link) noexcept {
    auto bound = owner_.Component().GetWorld().With<InputComponent>(
        link->input, [&](InputComponent& input) noexcept -> Result<void> {
            for (usize index = 0; index < link->entries.Size(); ++index) {
                const auto binding = BindEntry(link, index, input);
                if (!binding) {
                    return Result<void>::Failure(binding.Error());
                }

                link->entries[index].binding = binding.Value();
            }

            return Result<void>::Success();
        });
    if (!bound) {
        RemoveBindings(*link);
    }

    return bound;
}

Result<input::ActionBindingHandle> AbilityInputBinder::BindEntry(const SharedPtr<Link>& link,
                                                                 usize index,
                                                                 InputComponent& input) noexcept {
    auto callback = input::InputActionBindings::Callback::TryCreate(
        *allocator_,
        [weakState = WeakPtr<AbilitySystemState>(owner_.SharedFromThis()),
         weakLink = WeakPtr<Link>(link), index](const input::ActionEventData& data) noexcept {
            const SharedPtr<AbilitySystemState> state = weakState.Lock();
            const SharedPtr<Link> live = weakLink.Lock();
            if (state && live) {
                state->Input().OnAction(live, index, data);
            }
        });
    if (!callback) {
        return Result<input::ActionBindingHandle>::Failure(callback.Error());
    }

    return input.Bindings().BindAction(link->lease.Templates()->Inputs()[index].action, AllEvents,
                                       Move(callback.Value()));
}

void AbilityInputBinder::ForgetBindings(Link& link) noexcept {
    for (Entry& entry : link.entries) {
        entry.binding = {};
    }
}

void AbilityInputBinder::RemoveBindings(Link& link) noexcept {
    if (link.entries.IsEmpty()) {
        return;
    }

    // 입력 컴포넌트가 이미 사라졌으면 바인딩도 함께 사라졌다.
    (void)owner_.Component().GetWorld().With<InputComponent>(
        link.input, [&](InputComponent& input) noexcept {
            for (const Entry& entry : link.entries) {
                input.Bindings().RemoveBinding(entry.binding);
            }
        });
    ForgetBindings(link);
}

void AbilityInputBinder::Unbind() noexcept {
    const SharedPtr<Link> link = Move(link_);
    link_.Reset();
    if (!link) {
        return;
    }

    RemoveBindings(*link);
    const SharedPtr<AbilitySystemState> hold = owner_.SharedFromThis();
    for (Entry& entry : link->entries) {
        Release(entry);
    }
}

void AbilityInputBinder::Close() noexcept {
    closed_ = true;
    if (const SharedPtr<Link> link = Move(link_)) {
        link_.Reset();
        RemoveBindings(*link);
    }
}

uint32 AbilityInputBinder::RemapHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const SharedPtr<Link> link = link_;
    if (!link) {
        return 0;
    }

    const uint32 changed = RemapRegenerationHandle(link->input, remap, user);
    // 아직 읽고 있으면 다 읽은 뒤에 새것에 건다.
    if (changed == 0 || link->entries.IsEmpty()) {
        return changed;
    }

    // 앞의 바인딩은 옛 컴포넌트와 함께 사라졌다. 그 번호를 새 컴포넌트에 쓰면 남의 것을 푼다.
    ForgetBindings(*link);
    if (auto bound = BindEntries(link); !bound) {
        Report("can't bind again", link->map, bound.Error());
    }

    return changed;
}

// --- 이벤트 ---

void AbilityInputBinder::OnAction(const SharedPtr<Link>& link, usize index,
                                  const input::ActionEventData& data) noexcept {
    // 전달하는 가운데 푼 바인딩도 그 전달에서는 불린다.
    if (link_.Get() != link.Get()) {
        return;
    }

    Entry& entry = link->entries[index];
    entry.heard = true;
    const bool starts = input::HasAnyEvent(data.events, ActionEvent::Started);
    if (starts && entry.held) {
        // 듣지 못한 사이에 끝났던 것이다.
        entry.started = false;
        Release(entry);
        if (link_.Get() != link.Get()) {
            return;
        }
    }

    if (input::HasAnyEvent(data.events, EndingEvents)) {
        entry.started = false;
        Release(entry);
        return;
    }

    if (starts && IsAroundPause()) {
        entry.started = false;
    } else if (starts) {
        const auto listed = owner_.ListForInput();
        if (!listed) {
            Report("can't follow an action of", link->map, listed.Error());
        }

        entry.started = listed.IsOk();
    }

    if (!entry.started || entry.held || !input::HasAnyEvent(data.events, ActionEvent::Triggered)) {
        return;
    }

    // 누르며 부른 게임 코드가 이음을 풀면 그쪽이 뗀다.
    entry.held = true;
    if (const auto pressed = owner_.Abilities().PressInput(entry.tag); !pressed) {
        entry.held = false;
        entry.started = false;
        Report("can't press an input of", link->map, pressed.Error());
    }
}

bool AbilityInputBinder::IsAroundPause() const noexcept {
    const AbilityWorldState* const world = owner_.WorldState();
    return owner_.Component().GetWorld().IsFramePaused() || (world != nullptr && world->wasPaused);
}

void AbilityInputBinder::Release(Entry& entry) noexcept {
    if (entry.held) {
        entry.held = false;
        // 떠나는 가운데면 누른 것이 이미 없다.
        (void)owner_.Abilities().ReleaseInput(entry.tag);
    }
}

bool AbilityInputBinder::IsFollowing() const noexcept {
    if (link_) {
        for (const Entry& entry : link_->entries) {
            if (entry.started || entry.held) {
                return true;
            }
        }
    }

    return false;
}

void AbilityInputBinder::ReleaseSilent() noexcept {
    const SharedPtr<Link> link = link_;
    if (!link) {
        return;
    }

    for (Entry& entry : link->entries) {
        const bool heard = entry.heard;
        entry.heard = false;
        if (!heard) {
            entry.started = false;
            Release(entry);
        }
    }
}

} // namespace rocks::detail
