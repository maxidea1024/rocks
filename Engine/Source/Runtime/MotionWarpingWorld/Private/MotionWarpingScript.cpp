#include "MotionWarpingLog.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MotionWarping/MotionWarpWindowEnd.generated.h>
#include <MotionWarpingWorld/MotionWarpTargetScriptValue.generated.h>
#include <MotionWarpingWorld/MotionWarpWindowInfo.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Component.generated.h>
#include <World/World.h>

#include <Base/InitializerList.h>

// Sparks가 부르는 함수와 알림이다(Docs/Design/MotionWarping 4.3절).
namespace rocks {

namespace motion_warping_script {

NamePool* WorldNames(const Component& component) noexcept {
    return component.HasWorld() ? component.GetWorld().Objects().Names() : nullptr;
}

// 이미 있는 이름만 찾는다. 없으면 비어 있다.
Name FindName(const Component& component, StringView text) noexcept {
    const NamePool* const names = WorldNames(component);
    const auto known = names != nullptr && !text.IsEmpty()
                           ? names->TryFind(text)
                           : Result<Name>::Failure(ErrorCode::NotFound);
    return known ? known.Value() : Name{};
}

} // namespace motion_warping_script

Result<void>
MotionWarpingComponent::ScriptSetTarget(const MotionWarpTargetScriptValue& target) noexcept {
    NamePool* const names = motion_warping_script::WorldNames(*this);
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    MotionWarpTarget given;
    const struct {
        StringView text;
        Name* name;
    } texts[] = {{target.name.View(), &given.name}, {target.bone.View(), &given.bone}};
    for (const auto& [text, name] : texts) {
        if (text.IsEmpty()) {
            continue;
        }

        const auto interned = names->TryIntern(text);
        if (!interned) {
            return Result<void>::Failure(interned.Error());
        }

        *name = interned.Value();
    }

    given.location = target.location;
    given.rotation = target.rotation;
    given.mode = target.mode;
    given.component = target.component;
    given.follows = target.follows;
    given.offsetSpace = target.offsetSpace;
    given.locationOffset = target.locationOffset;
    given.rotationOffset = target.rotationOffset;
    return SetTarget(given);
}

Result<void> MotionWarpingComponent::ScriptRemoveTarget(StringView name) noexcept {
    return RemoveTarget(motion_warping_script::FindName(*this, name));
}

Result<void>
MotionWarpingComponent::ScriptAddTargetRule(StringView target, MotionWarpRuleEffect effect,
                                            const Array<MotionWarpCondition>& conditions) noexcept {
    NamePool* const names = motion_warping_script::WorldNames(*this);
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (target.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto interned = names->TryIntern(target);
    return interned ? AddTargetRule(interned.Value(), effect, conditions.View())
                    : Result<void>::Failure(interned.Error());
}

void MotionWarpingComponent::ScriptRemoveTargetRules(StringView target) noexcept {
    RemoveTargetRules(motion_warping_script::FindName(*this, target));
}

bool MotionWarpingComponent::ScriptHasTarget(StringView name) const noexcept {
    return FindTarget(motion_warping_script::FindName(*this, name)) != nullptr;
}

bool MotionWarpingComponent::ScriptIsInWindow(StringView name) const noexcept {
    return IsInWindow(motion_warping_script::FindName(*this, name));
}

void MotionWarpingComponent::SendScriptNotice(const MotionWarpWindowInfo& window, bool began,
                                              MotionWarpWindowEnd reason) noexcept {
    if (!HasWorld() || !(began ? scriptWindowBegan.IsBound() : scriptWindowEnded.IsBound())) {
        return;
    }

    World& world = GetWorld();
    String target(*allocator_);
    if (!window.target.IsNone()) {
        NamePool* const names = world.Objects().Names();
        const auto lease =
            names != nullptr
                ? names->Acquire(window.target)
                : decltype(names->Acquire(window.target))::Failure(ErrorCode::Unsupported);
        const auto copied =
            lease ? target.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
        if (!copied) {
            Log::Warning(LogMotionWarping,
                         "A warp window event of motion warping component #{Component} is not sent "
                         "to scripts: {Error}",
                         Handle().slot, ErrorCodeName(copied.Error()));
            return;
        }
    }

    const EventContext context{world.Objects(), world.Access(), Handle()};
    if (began) {
        scriptWindowBegan.Broadcast(context, window, target);
    } else {
        scriptWindowEnded.Broadcast(context, window, target, reason);
    }
}

} // namespace rocks
