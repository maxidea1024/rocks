#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/PropertyBagIdentical.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 자식 Actor 컴포넌트다(Docs/Design/EngineRuntime 47장). 만들고 없애는 일은 WorldChildActors.cpp다.
namespace rocks {

Result<void> ChildActorComponent::SetChildActorClass(ClassRef<Actor> childClass) noexcept {
    if (childActorClass_ == childClass) {
        return Result<void>::Success();
    }

    // 실행 중 API는 생성 setter를 지나고 효과를 바로 한다(Docs/Design/WorldEditing.ko.md 3.1절).
    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignChildActorClass(childClass);
    if (childActorClass_ != childClass) {
        ReleaseEditEffect(EditEffect::Rebuild);
        return assigned;
    }

    (void)TakeEditEffect(EditEffect::Rebuild);
    if (IsRegistered()) {
        if (auto created = CreateChildActor(); !created) {
            return Result<void>::Failure(created.Error());
        }
    }

    return assigned;
}

Result<bool>
ChildActorComponent::HasSameTemplate(Span<const ChildActorTemplatePart> parts) const noexcept {
    if (parts.Size() != childActorTemplate_.Size()) {
        return Result<bool>::Success(false);
    }

    World& world = GetWorld();
    for (usize index = 0; index < parts.Size(); ++index) {
        const ChildActorTemplatePart& left = childActorTemplate_[index];
        const ChildActorTemplatePart& right = parts[index];
        if (left.subobject != right.subobject || left.values.Size() != right.values.Size() ||
            left.lazyValues.Size() != right.lazyValues.Size()) {
            return Result<bool>::Success(false);
        }

        const usize count = left.values.Size() + left.lazyValues.Size();
        for (usize at = 0; at < count; ++at) {
            const bool lazy = at >= left.values.Size();
            const usize place = lazy ? at - left.values.Size() : at;
            auto same = PropertyBagIdentical(childActorTemplate_.GetAllocator(), world.Objects(),
                                             world.Access(),
                                             lazy ? left.lazyValues[place] : left.values[place],
                                             lazy ? right.lazyValues[place] : right.values[place]);
            if (!same || !same.Value()) {
                return same;
            }
        }
    }

    return Result<bool>::Success(true);
}

Result<void>
ChildActorComponent::SetChildActorTemplate(const Array<ChildActorTemplatePart>& parts) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto same = HasSameTemplate(parts.View());
    if (!same) {
        return Result<void>::Failure(same.Error());
    }

    if (same.Value()) {
        return Result<void>::Success();
    }

    // SetChildActorClass와 같이 효과를 바로 한다.
    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignChildActorTemplate(parts);
    if (ConsumeEditEffectHold(EditEffect::Rebuild)) {
        // Apply가 돌지 않았다. 값이 바뀌지 않은 실패다.
        return assigned;
    }

    (void)TakeEditEffect(EditEffect::Rebuild);
    if (IsRegistered()) {
        if (auto created = CreateChildActor(); !created) {
            return Result<void>::Failure(created.Error());
        }
    }

    return assigned;
}

ObjectHandle ChildActorComponent::ChildActor() const noexcept {
    return HasWorld() ? GetWorld().ChildActorOf(Handle()) : ObjectHandle{};
}

WeakObjectRef<Actor> ChildActorComponent::ScriptChildActor() const noexcept {
    return WeakObjectRef<Actor>(ChildActor());
}

Result<ObjectHandle>
ChildActorComponent::CreateChildActor(const ChildActorConfigure& configure) noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return GetWorld().MakeChildActor(Handle(), configure);
}

Result<void> ChildActorComponent::DestroyChildActor() noexcept {
    return HasWorld() ? GetWorld().ReleaseChildActor(Handle()) : Result<void>::Success();
}

void ChildActorComponent::OnVisibilityChanged() noexcept {
    SceneComponent::OnVisibilityChanged();
    // 자식이 보이는지는 이 컴포넌트도 본다(SceneComponent::IsVisible — 47.5절).
    if (const ObjectHandle child = ChildActor(); !child.IsNull()) {
        GetWorld().ApplyActorVisibility(child);
    }
}

void ChildActorComponent::OnChildActorClassAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void ChildActorComponent::ApplyEditEffects(uint16 effects) noexcept {
    SceneComponent::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) == 0 || !IsRegistered()) {
        return;
    }

    // Unsupported는 서버에서 올 자식이다.
    if (auto created = CreateChildActor(); !created && created.Error() != ErrorCode::Unsupported) {
        Log::Warning(LogWorld,
                     "Child actor component #{Slot} could not create its child actor after its "
                     "class or template was edited ({Error})",
                     Handle().slot, ErrorCodeName(created.Error()));
    }
}

} // namespace rocks
