#include "AbilityInputBinder.h"

#include "AbilitySystemState.h"
#include "AbilityWorldState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityInputTemplate.h>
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

    auto bound = FillLink(*link);
    if (bound) {
        bound = BindActions(link);
    }

    if (!bound) {
        link_.Reset();
        Report("can't bind", link->map, bound.Error());
    }
}

Result<void> AbilityInputBinder::FillLink(Link& link) noexcept {
    link.templates = link.lease.Templates();
    const Span<const AbilityInputTemplate> inputs = link.templates->Inputs();
    if (auto reserved = link.entries.TryReserve(inputs.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = link.actions.TryReserve(inputs.Size()); !reserved) {
        return reserved;
    }

    // 자리는 위에서 잡았다.
    for (const AbilityInputTemplate& input : inputs) {
        usize action = 0;
        while (action < link.actions.Size() && link.actions[action].id != input.action) {
            ++action;
        }

        if (action == link.actions.Size()) {
            (void)link.actions.TryPushBack(Action{.id = input.action});
        }

        (void)link.entries.TryPushBack(Entry{.action = action, .use = input.use, .tag = input.tag});
    }

    return Result<void>::Success();
}

Result<void> AbilityInputBinder::BindActions(const SharedPtr<Link>& link) noexcept {
    auto bound = owner_.Component().GetWorld().With<InputComponent>(
        link->input, [&](InputComponent& input) noexcept -> Result<void> {
            for (usize index = 0; index < link->actions.Size(); ++index) {
                const auto binding = BindAction(link, index, input);
                if (!binding) {
                    return Result<void>::Failure(binding.Error());
                }

                link->actions[index].binding = binding.Value();
            }

            return Result<void>::Success();
        });
    if (!bound) {
        RemoveBindings(*link);
    }

    return bound;
}

Result<input::ActionBindingHandle> AbilityInputBinder::BindAction(const SharedPtr<Link>& link,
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

    return input.Bindings().BindAction(link->actions[index].id, AllEvents, Move(callback.Value()));
}

void AbilityInputBinder::ForgetBindings(Link& link) noexcept {
    for (Action& action : link.actions) {
        action.binding = {};
    }
}

void AbilityInputBinder::RemoveBindings(Link& link) noexcept {
    if (link.actions.IsEmpty()) {
        return;
    }

    // 입력 컴포넌트가 이미 사라졌으면 바인딩도 함께 사라졌다.
    (void)owner_.Component().GetWorld().With<InputComponent>(
        link.input, [&](InputComponent& input) noexcept {
            for (const Action& action : link.actions) {
                input.Bindings().RemoveBinding(action.binding);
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

    Drop(*link);
}

void AbilityInputBinder::Drop(Link& link) noexcept {
    const SharedPtr<AbilitySystemState> hold = owner_.SharedFromThis();
    RemoveBindings(link);
    for (Entry& entry : link.entries) {
        Release(entry);
    }
}

Result<SharedPtr<AbilityInputBinder::Link>>
AbilityInputBinder::Relink(const SharedPtr<Link>& link) noexcept {
    using Made = Result<SharedPtr<Link>>;
    auto made = SharedPtr<Link>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return made;
    }

    const SharedPtr<Link> fresh = Move(made.Value());
    fresh->input = link->input;
    fresh->map = link->map;
    fresh->lease = Move(link->lease);
    auto bound = FillLink(*fresh);
    if (bound) {
        bound = BindActions(fresh);
    }

    if (!bound) {
        link->lease = Move(fresh->lease);
        return Made::Failure(bound.Error());
    }

    return Made::Success(SharedPtr<Link>(fresh));
}

void AbilityInputBinder::FollowTemplates() noexcept {
    const SharedPtr<Link> previous = link_;
    // 읽고 있으면 다 읽은 뒤에 새 표로 잇는다. 입력 컴포넌트가 사라졌으면 들을 것이 없다.
    if (!previous || !previous->templates ||
        previous->lease.Templates().Get() == previous->templates.Get() ||
        !owner_.Component().GetWorld().Resolve<InputComponent>(previous->input)) {
        return;
    }

    auto fresh = Relink(previous);
    if (!fresh) {
        Report("can't bind the new version of", previous->map, fresh.Error());
        return;
    }

    // 떼며 부른 게임 코드가 이음을 풀거나 새로 이으면 그것이 이긴다.
    link_ = Move(fresh.Value());
    Drop(*previous);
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
    if (changed == 0 || link->actions.IsEmpty()) {
        return changed;
    }

    // 앞의 바인딩은 옛 컴포넌트와 함께 사라졌다. 그 번호를 새 컴포넌트에 쓰면 남의 것을 푼다.
    ForgetBindings(*link);
    if (auto bound = BindActions(link); !bound) {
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

    Action& action = link->actions[index];
    action.heard = true;
    const bool starts = input::HasAnyEvent(data.events, ActionEvent::Started);
    if (starts && action.pressed) {
        // 듣지 못한 사이에 끝났던 것이다.
        EndPress(*link, index);
        if (link_.Get() != link.Get()) {
            return;
        }
    }

    if (input::HasAnyEvent(data.events, EndingEvents)) {
        EndPress(*link, index);
        return;
    }

    if (starts && IsAroundPause()) {
        action.started = false;
    } else if (starts) {
        const auto listed = owner_.ListForInput();
        if (!listed) {
            Report("can't follow an action of", link->map, listed.Error());
        }

        action.started = listed.IsOk();
    }

    if (action.started && !action.pressed &&
        input::HasAnyEvent(data.events, ActionEvent::Triggered)) {
        action.pressed = true;
        Press(link, index);
    }
}

void AbilityInputBinder::Press(const SharedPtr<Link>& link, usize index) noexcept {
    // 부른 게임 코드가 이음을 풀면 그쪽이 누른 것을 뗀다.
    for (const Entry& entry : link->entries) {
        if (entry.action != index || entry.use == AbilityInputUse::Ability) {
            continue;
        }

        if (Answer(*link, entry.use) || link_.Get() != link.Get()) {
            return;
        }
    }

    for (Entry& entry : link->entries) {
        if (entry.action != index || entry.use != AbilityInputUse::Ability) {
            continue;
        }

        entry.held = true;
        if (const auto pressed = owner_.Abilities().PressInput(entry.tag); !pressed) {
            entry.held = false;
            Report("can't press an input of", link->map, pressed.Error());
        }

        if (link_.Get() != link.Get()) {
            return;
        }
    }
}

bool AbilityInputBinder::Answer(const Link& link, AbilityInputUse use) noexcept {
    const auto heard = owner_.Abilities().Answer(
        use == AbilityInputUse::Confirm ? ConfirmAnswer::Confirmed : ConfirmAnswer::Cancelled);
    if (!heard) {
        Report("can't confirm or cancel with", link.map, heard.Error());
    }

    return heard && heard.Value() != 0;
}

bool AbilityInputBinder::IsAroundPause() const noexcept {
    const SharedPtr<AbilityWorldState>& world = owner_.WorldState();
    return owner_.Component().GetWorld().IsFramePaused() || (world && world->wasPaused);
}

void AbilityInputBinder::EndPress(Link& link, usize index) noexcept {
    link.actions[index].started = false;
    link.actions[index].pressed = false;
    for (Entry& entry : link.entries) {
        if (entry.action == index) {
            Release(entry);
        }
    }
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
        for (const Action& action : link_->actions) {
            if (action.started || action.pressed) {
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

    for (usize index = 0; index < link->actions.Size(); ++index) {
        Action& action = link->actions[index];
        const bool heard = action.heard;
        action.heard = false;
        if (!heard) {
            EndPress(*link, index);
        }
    }
}

} // namespace rocks::detail
