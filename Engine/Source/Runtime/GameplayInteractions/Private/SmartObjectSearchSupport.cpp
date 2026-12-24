#include "SmartObjectSearchSupport.h"

#include <Core/Move.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/FindTagOwner.h>
#include <Object/Interface.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <Tags/ITagOwner.generated.h>
#include <Tags/ITagOwner.h>
#include <Tags/TagValues.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

Result<void> CopyTagQuery(const tags::TagQuery& source, tags::TagQuery& out) noexcept {
    if (auto copied = out.expressions.TryAppend(source.expressions.View()); !copied) {
        return copied;
    }

    return out.tags.TryAppend(source.tags.View());
}

Result<void> CopyRequestFilter(const SmartObjectRequestFilter& source,
                               SmartObjectRequestFilter& out) noexcept {
    if (auto copied = out.userTags.tags.TryAppend(source.userTags.tags.View()); !copied) {
        return copied;
    }

    if (auto copied = CopyTagQuery(source.activityRequirements, out.activityRequirements);
        !copied) {
        return copied;
    }

    if (auto copied = out.behaviorClasses.TryAppend(source.behaviorClasses.View()); !copied) {
        return copied;
    }

    out.claimPriority = source.claimPriority;
    out.evaluateConditions = source.evaluateConditions;
    out.includeClaimedSlots = source.includeClaimedSlots;
    out.includeDisabledSlots = source.includeDisabledSlots;
    out.predicate = source.predicate;
    out.predicateData = source.predicateData;
    out.rejections = source.rejections;
    return Result<void>::Success();
}

ObjectHandle SmartObjectUserOf(World& world, ObjectHandle owner) noexcept {
    const auto pawn = world.With<Controller>(
        owner, [](Controller& controller) noexcept { return controller.PawnHandle(); });
    return pawn ? pawn.Value() : owner;
}

Result<void> CopyOwnedTags(World& world, ObjectHandle actor, tags::TagSet& out) noexcept {
    const ObjectHandle holder = FindTagOwner(world, actor);
    // 태그를 가질 수 없는 Actor와 사라진 Actor는 다르다.
    auto borrow = world.Resolve<Object>(holder.IsNull() ? actor : holder);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    if (holder.IsNull()) {
        return Result<void>::Success();
    }

    const auto owner = ObjectCast<tags::ITagOwner>(borrow.Value());
    if (!owner || owner.Value() == nullptr) {
        return Result<void>::Success();
    }

    const tags::TagIdSet* const owned = owner.Value()->OwnedTags();
    return owned != nullptr ? tags::TryFromTagIdSet(*owned, out) : Result<void>::Success();
}

Result<InstancedStruct<>> MakeSmartObjectActorUser(World& world, ObjectHandle actor) noexcept {
    using Made = Result<InstancedStruct<>>;
    InstancedStruct<> user;
    if (actor.IsNull()) {
        return Made::Success(Move(user));
    }

    ObjectRegistry& registry = world.Objects();
    if (auto made =
            user.Emplace<SmartObjectActorUser>(registry.Types(), registry.ObjectAllocator());
        !made) {
        return Made::Failure(made.Error());
    }

    user.Get<SmartObjectActorUser>()->userActor = WeakObjectRef<Actor>(actor);
    return Made::Success(Move(user));
}

Result<SmartObjectClaimHandle> ClaimFirstSlot(World& world, SmartObjectSubsystem& objects,
                                              ObjectHandle actor,
                                              Span<const SmartObjectSlotHandle> slots,
                                              SmartObjectClaimPriority priority) noexcept {
    using Claimed = Result<SmartObjectClaimHandle>;
    for (const SmartObjectSlotHandle slot : slots) {
        auto user = MakeSmartObjectActorUser(world, actor);
        if (!user) {
            return Claimed::Failure(user.Error());
        }

        const auto claim = objects.ClaimSlot(slot, priority, Move(user.Value()));
        if (claim) {
            return Claimed::Success(claim.Value());
        }

        // 찾은 뒤에 그 자리를 못 쓰게 되었으면 다음 자리로 간다.
        const ErrorCode error = claim.Error();
        const bool slotIsLost = error == ErrorCode::Busy || error == ErrorCode::NotReady ||
                                error == ErrorCode::StaleHandle;
        if (!slotIsLost || objects.IsBeingRead()) {
            return Claimed::Failure(error);
        }
    }

    return Claimed::Success(SmartObjectClaimHandle{});
}

} // namespace rocks
