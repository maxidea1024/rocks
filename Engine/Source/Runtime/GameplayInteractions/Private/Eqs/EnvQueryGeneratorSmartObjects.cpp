// Smart Object 자리의 EQS 생성기다(UE EnvQueryGenerator_SmartObjects.cpp — Docs/Design/SmartObject
// 7.1절).
#include "../GameplayInteractionsLog.h"
#include "../SmartObjectSearchSupport.h"

#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryRuntimeGenerator.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <GameplayInteractions/Eqs/EnvQueryGeneratorSmartObjects.h>
#include <GameplayInteractions/Eqs/EnvQueryItemTypeSmartObject.h>
#include <Meta/GeneratedType.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr Vec3d DefaultQueryBoxExtent(2000.0, 2000.0, 500.0);

// 자리마다 다른 값이다.
Guid SlotKey(SmartObjectSlotHandle slot) noexcept {
    constexpr uint64 IndexShift = 32;
    return Guid{(static_cast<uint64>(slot.object.index) << IndexShift) | slot.object.generation,
                slot.slot};
}

class SmartObjectsRuntime final : public EnvQueryRuntimeGenerator {
public:
    explicit SmartObjectsRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeGenerator(allocator, &EnvQueryItemTypeSmartObject::Get()),
          filter(allocator) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        World& world = query.GetWorld();
        auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
        const ObjectHandle user = SmartObjectUserOf(world, query.owner);
        if (objects == nullptr || user.IsNull()) {
            return;
        }

        if (auto made = Generate(query, *objects, user); !made) {
            query.FailStorage(made.Error());
        }
    }

    SmartObjectRequestFilter filter;
    Guid originContext;
    Vec3d extent;
    bool onlyClaimable = true;

private:
    Result<void> Generate(EnvQueryInstance& query, SmartObjectSubsystem& objects,
                          ObjectHandle actor) const noexcept {
        World& world = query.GetWorld();
        Allocator& allocator = query.ScratchAllocator();
        Array<Vec3d> origins(allocator);
        static_cast<void>(query.PrepareContext(originContext, origins));

        SmartObjectRequestFilter request(allocator);
        if (auto copied = CopyRequestFilter(filter, request); !copied) {
            return copied;
        }

        if (request.userTags.tags.IsEmpty()) {
            if (auto copied = CopyOwnedTags(world, actor, request.userTags); !copied) {
                return copied;
            }
        }

        const auto user = MakeSmartObjectActorUser(world, actor);
        if (!user) {
            return Result<void>::Failure(user.Error());
        }

        Array<SmartObjectSlotHandle> found(allocator);
        Array<EnvQueryItemTypeSmartObject::ValueType> items(allocator);
        HashSet<Guid> seen(allocator);
        for (const Vec3d& origin : origins) {
            if (!origin.IsFinite()) {
                continue;
            }

            const Box<double> box{origin - extent, origin + extent};
            if (auto searched = objects.FindSmartObjects(box, request, user.Value(), found);
                !searched) {
                return searched;
            }

            for (const SmartObjectSlotHandle slot : found) {
                if (onlyClaimable && !objects.CanClaim(slot, request.claimPriority)) {
                    continue;
                }

                // 앞의 상자에서 이미 냈다.
                if (origins.Size() > 1) {
                    const auto added = seen.Add(SlotKey(slot));
                    if (!added) {
                        return Result<void>::Failure(added.Error());
                    }

                    if (added.Value() == InsertOutcome::AlreadyPresent) {
                        continue;
                    }
                }

                const auto place = objects.SlotTransform(slot);
                if (!place) {
                    continue;
                }

                if (auto added = items.TryPushBack({place.Value().translation, slot}); !added) {
                    return added;
                }
            }
        }

        query.AddItemData<EnvQueryItemTypeSmartObject>(items.View());
        return Result<void>::Success();
    }
};

} // namespace

EnvQueryGeneratorSmartObjects::EnvQueryGeneratorSmartObjects(Allocator& allocator) noexcept
    : EnvQueryGenerator(allocator), originContext(GeneratedType<EnvQueryContextQuerier>::Id()),
      filter(allocator), queryBoxExtent(DefaultQueryBoxExtent) {
}

Result<UniquePtr<EnvQueryRuntimeGenerator>> EnvQueryGeneratorSmartObjects::CreateRuntimeGenerator(
    EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    if (auto checked = context.CheckContextType(originContext, "originContext"); !checked) {
        return Created::Failure(checked.Error());
    }

    if (!queryBoxExtent.IsFinite() || queryBoxExtent.x <= 0.0 || queryBoxExtent.y <= 0.0 ||
        queryBoxExtent.z <= 0.0) {
        Log::Error(LogGameplayInteractions,
                   "Query [{Query}] node [{Node}] queryBoxExtent is invalid: each axis must be "
                   "finite and greater than 0",
                   context.QueryName(), context.NodeName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (!filter.activityRequirements.IsEmpty() &&
        !tags::IsWellFormed(filter.activityRequirements)) {
        Log::Error(LogGameplayInteractions,
                   "Query [{Query}] node [{Node}] has a broken activity tag query",
                   context.QueryName(), context.NodeName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.NodeAllocator();
    auto made = UniquePtr<SmartObjectsRuntime>::TryMake(allocator, allocator);
    if (!made) {
        return Created::Failure(made.Error());
    }

    SmartObjectsRuntime& runtime = *made.Value();
    if (auto copied = CopyRequestFilter(filter, runtime.filter); !copied) {
        return Created::Failure(copied.Error());
    }

    runtime.originContext = originContext;
    runtime.extent = queryBoxExtent;
    runtime.onlyClaimable = onlyClaimable;
    return Created::Success(UniquePtr<EnvQueryRuntimeGenerator>(Move(made.Value())));
}

} // namespace rocks
