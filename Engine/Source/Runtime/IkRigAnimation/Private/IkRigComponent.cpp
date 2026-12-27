#include "IkGoalDrawSource.h"
#include "IkRigAnimationLog.h"
#include "IkRigAnimationSettings.h"

#include <AnimationGraph/AnimationNodeInputs.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <IkRig/IkGoalResolver.h>
#include <IkRigAnimation/IkRigComponent.h>
#include <World/World.h>

namespace rocks {

IkRigComponent::IkRigComponent(Allocator& allocator) noexcept
    : Component(allocator), allocator_(&allocator), goals_(allocator) {
}

IkRigComponent::~IkRigComponent() noexcept = default;

Result<void> IkRigComponent::SetGoal(const IkGoal& goal) noexcept {
    if (goal.name == Name{} || !IsValidIkGoal(goal)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IkGoal* const known = FindGoal(goal.name)) {
        *known = goal;
        return Result<void>::Success();
    }

    return goals_.TryPushBack(goal);
}

bool IkRigComponent::ClearGoal(Name name) noexcept {
    IkGoal* const goal = FindGoal(name);
    return goal != nullptr &&
           goals_.TryRemoveAtSwap(static_cast<usize>(goal - goals_.begin())).IsOk();
}

void IkRigComponent::ClearGoals() noexcept {
    goals_.Clear();
}

bool IkRigComponent::HasGoal(Name name) const noexcept {
    for (const IkGoal& goal : goals_) {
        if (goal.name == name) {
            return true;
        }
    }

    return false;
}

void IkRigComponent::SetTargetMesh(WeakObjectRef<SkeletalMeshComponent> mesh) noexcept {
    targetMesh = mesh;
}

void IkRigComponent::SetDrawsGoals(bool draws) noexcept {
    drawsGoals = draws;
}

bool IkRigComponent::IsDrawingGoals() const noexcept {
    return drawing_ && (drawsGoals || DrawsAllIkGoals());
}

void IkRigComponent::ProvideAnimationInputs(const SkeletalMeshComponent& mesh,
                                            AnimationNodeInputs& out) noexcept {
    const ObjectHandle target = targetMesh.Handle();
    if (!target.IsNull() && target != mesh.Handle()) {
        return;
    }

    input_.goals = goals_.View();
    input_.recorder = IsDrawingGoals() ? &drawing_->Recorder() : nullptr;
    const bool isTaken = out.Find<IkGoalInput>() != nullptr;
    if (!out.Add(input_)) {
        WarnUnused(mesh, isTaken ? "another component gives it goals first"
                                 : "its components give too many kinds of input");
    }
}

Result<void> IkRigComponent::ScriptSetGoal(const IkGoalScriptValue& goal) noexcept {
    NamePool* const names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    IkGoal given;
    const struct {
        StringView text;
        Name* name;
    } texts[] = {{goal.name.View(), &given.name}, {goal.sourceBone.View(), &given.sourceBone}};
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

    given.position = goal.position;
    given.rotation = goal.rotation;
    given.positionSpace = goal.positionSpace;
    given.rotationSpace = goal.rotationSpace;
    given.positionAlpha = goal.positionAlpha;
    given.rotationAlpha = goal.rotationAlpha;
    given.isEnabled = goal.isEnabled;
    return SetGoal(given);
}

bool IkRigComponent::ScriptClearGoal(StringView name) noexcept {
    const NamePool* const names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return false;
    }

    const auto known = names->TryFind(name);
    return known && ClearGoal(known.Value());
}

Result<void> IkRigComponent::OnRegister() noexcept {
    if (auto registered = Component::OnRegister(); !registered) {
        return registered;
    }

#if ROCKS_DEBUG_DRAWING
    auto made = UniquePtr<detail::IkGoalDrawSource>::TryMake(*allocator_, GetWorld(), Handle(),
                                                             *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    drawing_ = Move(made.Value());
    drawing_->Attach();
#endif
    return Result<void>::Success();
}

void IkRigComponent::OnUnregister() noexcept {
    drawing_.Reset();
    Component::OnUnregister();
}

IkGoal* IkRigComponent::FindGoal(Name name) noexcept {
    for (IkGoal& goal : goals_) {
        if (goal.name == name) {
            return &goal;
        }
    }

    return nullptr;
}

void IkRigComponent::WarnUnused(const SkeletalMeshComponent& mesh, const char* reason) noexcept {
    if (warnedUnused_) {
        return;
    }

    warnedUnused_ = true;
    Log::Warning(LogIkRigAnimation,
                 "The goals of IK rig component #{Component} are not used by skeletal mesh "
                 "component #{Mesh}: {Reason}",
                 Handle().slot, mesh.Handle().slot, reason);
}

} // namespace rocks
