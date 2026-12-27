// Sparks가 쓰는 Smart Object의 World 객체다(UE SmartObjectBlueprintFunctionLibrary.cpp —
// Docs/Design/SmartObject 7.2절).
#include "../GameplayInteractionsLog.h"
#include "../SmartObjectSearchSupport.h"

#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <GameplayInteractions/Ai/AiTaskUseSmartObject.h>
#include <GameplayInteractions/Ai/UseSmartObjectSetup.h>
#include <GameplayInteractions/Script/SmartObjectSystem.generated.h>
#include <GameplayInteractions/Script/SmartObjectSystem.h>
#include <GameplayInteractions/Script/SmartObjectUse.generated.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectClaimHandle.generated.h>
#include <SmartObjects/SmartObjectEntranceRequest.h>
#include <SmartObjects/SmartObjectEntranceResult.h>
#include <SmartObjects/SmartObjectRequestFilter.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <Tags/TagQueryBuilder.h>
#include <World/World.h>

namespace rocks {

namespace {

// search의 활동 태그 목록을 질의 하나로 만든다. 모두 비었으면 빈 질의다.
Result<void> MakeActivityQuery(const SmartObjectSearch& search, tags::TagQuery& out) noexcept {
    struct List {
        tags::TagQueryExpressionType type;
        const tags::TagSet& tags;
    };

    const List lists[] = {{tags::TagQueryExpressionType::AnyTagsMatch, search.anyActivityTags},
                          {tags::TagQueryExpressionType::AllTagsMatch, search.allActivityTags},
                          {tags::TagQueryExpressionType::NoTagsMatch, search.noActivityTags}};
    bool any = false;
    for (const List& list : lists) {
        any = any || !list.tags.tags.IsEmpty();
    }

    if (!any) {
        return Result<void>::Success();
    }

    tags::TagQueryBuilder builder(out);
    builder.Begin(tags::TagQueryExpressionType::AllExprMatch);
    for (const List& list : lists) {
        if (!list.tags.tags.IsEmpty()) {
            builder.Begin(list.type).Add(list.tags.tags.View()).End();
        }
    }

    return builder.End().Finish();
}

// user가 쓸 찾기 조건이다. user가 null이면 사용자 태그는 search의 것뿐이다.
Result<void> MakeFilter(World& world, const SmartObjectSearch& search, ObjectHandle user,
                        SmartObjectRequestFilter& out) noexcept {
    if (auto made = MakeActivityQuery(search, out.activityRequirements); !made) {
        return made;
    }

    if (auto copied = out.userTags.tags.TryAppend(search.userTags.tags.View()); !copied) {
        return copied;
    }

    if (out.userTags.tags.IsEmpty() && !user.IsNull()) {
        if (auto copied = CopyOwnedTags(world, user, out.userTags); !copied) {
            return copied;
        }
    }

    if (!search.behavior.IsNull()) {
        if (auto added = out.behaviorClasses.TryPushBack(search.behavior); !added) {
            return added;
        }
    }

    out.claimPriority = search.claimPriority;
    out.evaluateConditions = search.evaluateConditions;
    out.includeClaimedSlots = search.includeClaimedSlots;
    out.includeDisabledSlots = search.includeDisabledSlots;
    return Result<void>::Success();
}

struct SlotAtDistance {
    SmartObjectSlotHandle slot;
    double distanceSquared = 0.0;
    // 찾은 순서다. 거리가 같으면 이 순서로 고른다.
    usize order = 0;
};

// 이 프레임에 본 쓰기의 상태다.
enum class UseProgress : uint8 {
    Running,
    JustEnded,
    // 앞의 프레임에 알렸지만 목록에서 빼지 못했다.
    Reported
};

} // namespace

SmartObjectSystem::SmartObjectSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), allocator_(&allocator), uses_(allocator), ended_(allocator) {
}

SmartObjectSystem::~SmartObjectSystem() noexcept = default;

void SmartObjectSystem::OnReleased() noexcept {
    // World가 task와 자리를 정리한다. 기다리던 스크립트도 World가 취소한다.
    World& world = *BoundWorld();
    static_cast<void>(world.Objects().ClearReferences(world.Access(), Handle(), uses_));
    static_cast<void>(world.Objects().ClearReferences(world.Access(), Handle(), ended_));
}

Result<void> SmartObjectSystem::Hold(ObjectHandle use) const noexcept {
    World& world = *BoundWorld();
    Result<void> held = Result<void>::Failure(ErrorCode::NotFound);
    static_cast<void>(
        world.With<SmartObjectSystem>(Handle(), [&](SmartObjectSystem& self) noexcept {
            held = world.Objects().AddReference(world.Access(), self.Handle(), self.uses_, use);
        }));
    return held;
}

SmartObjectSubsystem* SmartObjectSystem::Objects() const noexcept {
    World* const world = BoundWorld();
    auto* const objects = world != nullptr ? world->GetSubsystem<SmartObjectSubsystem>() : nullptr;
    if (objects == nullptr && !warnedMissing_) {
        warnedMissing_ = true;
        Log::Warning(LogGameplayInteractions, "Sparks 'SmartObjectSystem' does nothing: {Reason}",
                     world != nullptr ? StringView("its world has no smart objects")
                                      : StringView("its world was released"));
    }

    return objects;
}

bool SmartObjectSystem::Fail(StringView function, ErrorCode error) const noexcept {
    switch (error) {
    case ErrorCode::StaleHandle:
    case ErrorCode::NotFound:
    case ErrorCode::NotReady:
    // 남이 쓰는 자리다. 찾는 동안의 고치기도 Busy이고 저장소가 Error를 남긴다.
    case ErrorCode::Busy:
        return false;
    default:
        break;
    }

    Log::Warning(LogGameplayInteractions, "Sparks 'SmartObjectSystem.{Function}' failed: {Error}",
                 function, ErrorCodeName(error));
    return false;
}

template <class Search>
Array<SmartObjectSlotHandle>
SmartObjectSystem::FindWith(StringView function, const SmartObjectSearch& search, ObjectHandle user,
                            Search&& find) const noexcept {
    Array<SmartObjectSlotHandle> found(*allocator_);
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return found;
    }

    World& world = *BoundWorld();
    const ObjectHandle actor = SmartObjectUserOf(world, user);
    SmartObjectRequestFilter filter(*allocator_);
    if (!Check(function, MakeFilter(world, search, actor, filter))) {
        return found;
    }

    const auto owner = MakeSmartObjectActorUser(world, actor);
    if (!Check(function, owner)) {
        return found;
    }

    static_cast<void>(Check(function, find(*objects, filter, owner.Value(), found)));
    return found;
}

Array<SmartObjectSlotHandle> SmartObjectSystem::Find(const SmartObjectSearch& search, Vec3d center,
                                                     Vec3d extent,
                                                     WeakObjectRef<Actor> user) const noexcept {
    const Box<double> box{center - extent, center + extent};
    return FindWith("Find", search, user.Handle(),
                    [&box](SmartObjectSubsystem& objects, const SmartObjectRequestFilter& filter,
                           const InstancedStruct<>& owner,
                           Array<SmartObjectSlotHandle>& out) noexcept {
                        return objects.FindSmartObjects(box, filter, owner, out);
                    });
}

Array<SmartObjectSlotHandle>
SmartObjectSystem::FindInActor(const SmartObjectSearch& search, WeakObjectRef<Actor> actor,
                               WeakObjectRef<Actor> user) const noexcept {
    const ObjectHandle searched = actor.Handle();
    return FindWith(
        "FindInActor", search, user.Handle(),
        [&searched](SmartObjectSubsystem& objects, const SmartObjectRequestFilter& filter,
                    const InstancedStruct<>& owner, Array<SmartObjectSlotHandle>& out) noexcept {
            return objects.FindSmartObjectsInActors(Span<const ObjectHandle>(&searched, 1), filter,
                                                    owner, out);
        });
}

bool SmartObjectSystem::IsSameObject(const SmartObjectHandle& a,
                                     const SmartObjectHandle& b) const noexcept {
    return a == b;
}

bool SmartObjectSystem::IsSameSlot(const SmartObjectSlotHandle& a,
                                   const SmartObjectSlotHandle& b) const noexcept {
    return a == b;
}

bool SmartObjectSystem::IsObjectValid(const SmartObjectHandle& object) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->IsValid(object);
}

bool SmartObjectSystem::IsSlotValid(const SmartObjectSlotHandle& slot) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->IsValid(slot);
}

Array<SmartObjectSlotHandle>
SmartObjectSystem::Slots(const SmartObjectHandle& object) const noexcept {
    Array<SmartObjectSlotHandle> slots(*allocator_);
    const SmartObjectSubsystem* const objects = Objects();
    const auto count = objects != nullptr ? objects->SlotCount(object)
                                          : Result<uint32>::Failure(ErrorCode::NotReady);
    for (uint32 slot = 0; count && slot < count.Value(); ++slot) {
        if (!Check("Slots",
                   slots.TryPushBack(SmartObjectSlotHandle{object, static_cast<uint16>(slot)}))) {
            slots.Clear();
            break;
        }
    }

    return slots;
}

bool SmartObjectSystem::CanClaim(const SmartObjectSlotHandle& slot,
                                 SmartObjectClaimPriority priority) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->CanClaim(slot, priority);
}

Optional<SmartObjectClaimHandle>
SmartObjectSystem::Claim(const SmartObjectSlotHandle& slot, WeakObjectRef<Actor> user,
                         SmartObjectClaimPriority priority) const noexcept {
    using Claimed = Optional<SmartObjectClaimHandle>;
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return Claimed();
    }

    World& world = *BoundWorld();
    auto owner = MakeSmartObjectActorUser(world, SmartObjectUserOf(world, user.Handle()));
    if (!Check("Claim", owner)) {
        return Claimed();
    }

    const auto claim = objects->ClaimSlot(slot, priority, Move(owner.Value()));
    return Check("Claim", claim) ? Claimed(claim.Value()) : Claimed();
}

Optional<SmartObjectClaimHandle>
SmartObjectSystem::ClaimNearest(const SmartObjectSearch& search, Vec3d center, Vec3d extent,
                                WeakObjectRef<Actor> user) const noexcept {
    using Claimed = Optional<SmartObjectClaimHandle>;
    constexpr StringView Function("ClaimNearest");
    const Array<SmartObjectSlotHandle> found = Find(search, center, extent, user);
    if (found.IsEmpty()) {
        return Claimed();
    }

    // 자리를 찾았으므로 저장소가 있다.
    SmartObjectSubsystem& objects = *Objects();
    Array<SlotAtDistance> placed(*allocator_);
    for (usize order = 0; order < found.Size(); ++order) {
        const auto place = objects.SlotTransform(found[order]);
        if (!place) {
            continue;
        }

        const double distanceSquared = DistanceSquared(place.Value().translation, center);
        if (!Check(Function, placed.TryPushBack({found[order], distanceSquared, order}))) {
            return Claimed();
        }
    }

    algo::Sort(placed.View(), [](const SlotAtDistance& a, const SlotAtDistance& b) noexcept {
        return a.distanceSquared != b.distanceSquared ? a.distanceSquared < b.distanceSquared
                                                      : a.order < b.order;
    });
    Array<SmartObjectSlotHandle> nearest(*allocator_);
    for (const SlotAtDistance& each : placed) {
        if (!Check(Function, nearest.TryPushBack(each.slot))) {
            return Claimed();
        }
    }

    World& world = *BoundWorld();
    const auto claim = ClaimFirstSlot(world, objects, SmartObjectUserOf(world, user.Handle()),
                                      nearest.View(), search.claimPriority);
    return Check(Function, claim) && claim.Value().IsSet() ? Claimed(claim.Value()) : Claimed();
}

bool SmartObjectSystem::IsClaimValid(const SmartObjectClaimHandle& claim) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->IsClaimValid(claim);
}

bool SmartObjectSystem::Occupy(const SmartObjectClaimHandle& claim,
                               ClassRef<SmartObjectBehaviorDefinition> behavior) const noexcept {
    return IsClaimValid(claim) && Check("Occupy", Objects()->OccupySlot(claim, behavior.Id()));
}

bool SmartObjectSystem::Release(const SmartObjectClaimHandle& claim) const noexcept {
    return IsClaimValid(claim) && Check("Release", Objects()->ReleaseSlot(claim));
}

Optional<SmartObjectSlotState>
SmartObjectSystem::SlotState(const SmartObjectSlotHandle& slot) const noexcept {
    using State = Optional<SmartObjectSlotState>;
    const SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return State();
    }

    const auto state = objects->SlotState(slot);
    return state ? State(state.Value()) : State();
}

Optional<Transform>
SmartObjectSystem::SlotTransform(const SmartObjectSlotHandle& slot) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return Optional<Transform>();
    }

    const auto place = objects->SlotTransform(slot);
    return Check("SlotTransform", place) ? Optional<Transform>(place.Value())
                                         : Optional<Transform>();
}

WeakObjectRef<Actor> SmartObjectSystem::OwnerActor(const SmartObjectHandle& object) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return WeakObjectRef<Actor>(objects != nullptr ? objects->OwnerActor(object) : ObjectHandle{});
}

bool SmartObjectSystem::SetObjectEnabled(const SmartObjectHandle& object,
                                         bool enabled) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && Check("SetObjectEnabled", objects->SetEnabled(object, enabled));
}

bool SmartObjectSystem::SetObjectEnabledForReason(const SmartObjectHandle& object,
                                                  const tags::Tag& reason,
                                                  bool enabled) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && Check("SetObjectEnabledForReason",
                                       objects->SetEnabledForReason(object, reason, enabled));
}

bool SmartObjectSystem::IsObjectEnabled(const SmartObjectHandle& object) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->IsEnabled(object);
}

bool SmartObjectSystem::SetSlotEnabled(const SmartObjectSlotHandle& slot,
                                       bool enabled) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && Check("SetSlotEnabled", objects->SetSlotEnabled(slot, enabled));
}

bool SmartObjectSystem::IsSlotEnabled(const SmartObjectSlotHandle& slot) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->IsSlotEnabled(slot);
}

int32 SmartObjectSystem::SetActorEnabled(WeakObjectRef<Actor> actor, bool enabled) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return 0;
    }

    const auto changed = objects->SetActorSmartObjectsEnabled(actor.Handle(), enabled);
    return Check("SetActorEnabled", changed) ? static_cast<int32>(changed.Value()) : 0;
}

bool SmartObjectSystem::HasTag(const SmartObjectHandle& object,
                               const tags::Tag& tag) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->HasTag(object, tag);
}

bool SmartObjectSystem::AddTag(const SmartObjectHandle& object,
                               const tags::Tag& tag) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return false;
    }

    const auto changed = objects->AddTag(object, tag);
    return Check("AddTag", changed) && changed.Value();
}

bool SmartObjectSystem::RemoveTag(const SmartObjectHandle& object,
                                  const tags::Tag& tag) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return false;
    }

    const auto changed = objects->RemoveTag(object, tag);
    return Check("RemoveTag", changed) && changed.Value();
}

bool SmartObjectSystem::HasSlotTag(const SmartObjectSlotHandle& slot,
                                   const tags::Tag& tag) const noexcept {
    const SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr && objects->HasSlotTag(slot, tag);
}

bool SmartObjectSystem::AddSlotTag(const SmartObjectSlotHandle& slot,
                                   const tags::Tag& tag) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return false;
    }

    const auto changed = objects->AddSlotTag(slot, tag);
    return Check("AddSlotTag", changed) && changed.Value();
}

bool SmartObjectSystem::RemoveSlotTag(const SmartObjectSlotHandle& slot,
                                      const tags::Tag& tag) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return false;
    }

    const auto changed = objects->RemoveSlotTag(slot, tag);
    return Check("RemoveSlotTag", changed) && changed.Value();
}

bool SmartObjectSystem::SendSlotEvent(const SmartObjectSlotHandle& slot,
                                      const tags::Tag& tag) const noexcept {
    SmartObjectSubsystem* const objects = Objects();
    return objects != nullptr &&
           Check("SendSlotEvent", objects->SendSlotEvent(slot, tag, InstancedStruct<>{}));
}

Optional<SmartObjectEntrance>
SmartObjectSystem::FindEntrance(const SmartObjectSlotHandle& slot, WeakObjectRef<Actor> user,
                                SmartObjectLocationType locationType,
                                SmartObjectEntranceSelection selection, Vec3d from) const noexcept {
    using Found = Optional<SmartObjectEntrance>;
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return Found();
    }

    SmartObjectEntranceRequest request;
    request.user = SmartObjectUserOf(*BoundWorld(), user.Handle());
    request.locationType = locationType;
    request.selection = selection;
    request.searchLocation = from;
    auto found = objects->FindEntrance(slot, request);
    if (!Check("FindEntrance", found)) {
        return Found();
    }

    SmartObjectEntrance entrance(*allocator_);
    entrance.location = found.Value().location.location;
    entrance.rotation = found.Value().rotation;
    entrance.tags = Move(found.Value().tags);
    entrance.entrance = found.Value().entrance;
    return Found(Move(entrance));
}

bool SmartObjectSystem::SetBlackboardClaim(WeakObjectRef<BlackboardComponent> blackboard,
                                           StringView key,
                                           const SmartObjectClaimHandle& claim) const noexcept {
    World* const world = BoundWorld();
    if (world == nullptr) {
        return false;
    }

    const auto set = world->With<BlackboardComponent>(
        blackboard.Handle(), [&](BlackboardComponent& board) noexcept {
            return board.SetValueAsStruct(board.KeyIdByText(key), claim);
        });
    return Check("SetBlackboardClaim", set);
}

Optional<SmartObjectClaimHandle>
SmartObjectSystem::BlackboardClaim(WeakObjectRef<BlackboardComponent> blackboard,
                                   StringView key) const noexcept {
    using Read = Optional<SmartObjectClaimHandle>;
    World* const world = BoundWorld();
    if (world == nullptr) {
        return Read();
    }

    const auto read = world->With<BlackboardComponent>(
        blackboard.Handle(), [&](BlackboardComponent& board) noexcept {
            const auto* const claim =
                board.GetValueAsStruct<SmartObjectClaimHandle>(board.KeyIdByText(key));
            return claim != nullptr ? *claim : SmartObjectClaimHandle{};
        });
    return Check("BlackboardClaim", read) && read.Value().IsSet() ? Read(read.Value()) : Read();
}

WeakObjectRef<SmartObjectUse>
SmartObjectSystem::Use(WeakObjectRef<AiController> controller,
                       const SmartObjectClaimHandle& claim) const noexcept {
    return StartUse("Use", controller.Handle(), claim, SmartObjectMoveTarget::Entrance);
}

WeakObjectRef<SmartObjectUse>
SmartObjectSystem::UseAt(WeakObjectRef<AiController> controller,
                         const SmartObjectClaimHandle& claim) const noexcept {
    return StartUse("UseAt", controller.Handle(), claim, SmartObjectMoveTarget::None);
}

WeakObjectRef<SmartObjectUse>
SmartObjectSystem::StartUse(StringView function, ObjectHandle controller,
                            const SmartObjectClaimHandle& claim,
                            SmartObjectMoveTarget moveTo) const noexcept {
    using Started = WeakObjectRef<SmartObjectUse>;
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return Started();
    }

    if (objects->IsBeingRead()) {
        // 시작할 수도 예약을 풀 수도 없으므로 손대지 않는다.
        Log::Warning(LogGameplayInteractions,
                     "Sparks 'SmartObjectSystem.{Function}' can't be called from a smart object "
                     "condition; the claim is kept",
                     function);
        return Started();
    }

    const auto fail = [&](ErrorCode error) noexcept {
        Log::Warning(LogGameplayInteractions,
                     "Sparks 'SmartObjectSystem.{Function}' could not use the slot: {Error}",
                     function, ErrorCodeName(error));
        if (objects->IsClaimValid(claim)) {
            static_cast<void>(objects->ReleaseSlot(claim));
        }

        return Started();
    };

    World& world = *BoundWorld();
    auto made =
        world.Objects().NewObject<SmartObjectUse>(world.Access(), TypeIdOf<SmartObjectUse>());
    if (!made) {
        return fail(made.Error());
    }

    UseSmartObjectSetup setup;
    setup.claim = claim;
    setup.moveTo = moveTo;
    auto task = AiTaskUseSmartObject::UseSmartObject(world, controller, setup);
    if (!task) {
        return fail(task.Error());
    }

    const ObjectHandle use = made.Value().Handle();
    // 시작하는 동안 스크립트가 이 함수를 다시 부를 수 있으므로 먼저 목록에 넣는다.
    if (auto added = Hold(use); !added) {
        return fail(added.Error());
    }

    static_cast<void>(world.With<SmartObjectUse>(
        use, [&](SmartObjectUse& value) noexcept { value.task_ = task.Value(); }));
    task.Value()->ReadyForActivation();
    return Started(use);
}

void SmartObjectSystem::OnFrame() const noexcept {
    World& world = *BoundWorld();
    static_cast<void>(world.With<SmartObjectSystem>(
        Handle(), [&](SmartObjectSystem& self) noexcept { self.FinishUses(world); }));
}

void SmartObjectSystem::FinishUses(World& world) noexcept {
    ObjectRegistry& objects = world.Objects();
    // 지난 프레임에 끝을 알린 것들이다.
    static_cast<void>(objects.ClearReferences(world.Access(), Handle(), ended_));
    // 순서를 지키며 뺀다. 빼지 못한 것은 다음 프레임에 다시 본다.
    const auto drop = [&](usize index) noexcept {
        return objects.RemoveReferenceAt(world.Access(), Handle(), uses_, index).IsOk();
    };
    // 알림을 받은 C++가 새로 시작한 것은 뒤에 붙고 다음 프레임에 본다.
    usize left = uses_.Size();
    for (usize index = 0; index < left;) {
        const ObjectHandle handle = uses_[index];
        const auto progress = world.With<SmartObjectUse>(handle, [](SmartObjectUse& use) noexcept {
            if (use.finished_) {
                return UseProgress::Reported;
            }

            if (!use.task_ || !use.task_->IsFinished()) {
                return UseProgress::Running;
            }

            use.succeeded_ = use.task_->WasSuccessful();
            use.abortReason_ = use.task_->AbortReason();
            use.finished_ = true;
            use.task_.Reset();
            return UseProgress::JustEnded;
        });
        if (progress && progress.Value() == UseProgress::Running) {
            ++index;
            continue;
        }

        // 스크립트가 알림을 받는 이 프레임 동안 붙잡는다. 자리를 얻지 못하면 바로 놓는다.
        const bool ended = progress && progress.Value() == UseProgress::JustEnded;
        if (ended) {
            if (auto kept = objects.AddReference(world.Access(), Handle(), ended_, handle); !kept) {
                static_cast<void>(Fail("OnFrame", kept.Error()));
            }
        }

        if (drop(index)) {
            --left;
        } else {
            ++index;
        }

        // C++가 없앤 객체는 알릴 곳이 없다.
        if (!ended) {
            continue;
        }

        static_cast<void>(world.With<SmartObjectUse>(handle, [&](SmartObjectUse& use) noexcept {
            use.finished.Broadcast(EventContext{world.Objects(), world.Access(), handle});
        }));
    }
}

} // namespace rocks
