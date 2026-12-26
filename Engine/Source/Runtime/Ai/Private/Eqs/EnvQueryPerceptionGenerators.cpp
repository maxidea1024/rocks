// perception 생성기다(UE UEnvQueryGenerator_PerceivedActors — Docs/Design/AiRuntime 12.5절).
#include "../AiLog.h"

#include <Ai/AiTypes.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryRuntimeGenerator.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorPerceivedActors.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorPerceivedActors.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Gameplay/Ai/IAiPerceptionListener.generated.h>
#include <Gameplay/Ai/IAiPerceptionListener.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Meta/GeneratedType.h>
#include <Object/Interface.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

namespace {

// object가 IAiPerceptionListener인지와 그 perception component다.
bool EqsListenerOf(World& world, ObjectHandle object, ObjectHandle& perception) noexcept {
    perception = {};
    if (object.IsNull()) {
        return false;
    }

    auto borrow = world.Resolve<Object>(object);
    if (!borrow) {
        return false;
    }

    auto listener = ObjectCast<IAiPerceptionListener>(borrow.Value());
    if (!listener || listener.Value() == nullptr) {
        return false;
    }

    perception = listener.Value()->PerceptionComponent();
    return true;
}

class PerceivedActorsRuntime final : public EnvQueryRuntimeGenerator {
public:
    explicit PerceivedActorsRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeGenerator(allocator, &EnvQueryItemTypeActor::Get()), sense(allocator) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        if (query.owner.IsNull()) {
            return;
        }

        World& world = query.GetWorld();
        // 감각 이름은 World perception의 이름 pool로 찾는다(template Name pool과 다를 수 있다 —
        // 12.5절 개정 49).
        Name senseName;
        if (!sense.IsEmpty()) {
            AiPerceptionSystem* system = world.GetSubsystem<AiPerceptionSystem>();
            const AiSenseId id =
                system != nullptr ? system->SenseIdOf(sense.View()) : InvalidAiSenseId;
            if (id == InvalidAiSenseId) {
                Log::Error(LogEqs,
                           "Query [{Query}]: perceived actors sense {Sense} is not registered",
                           query.QueryName(), sense.View());
                return;
            }

            senseName = system->SenseNameOf(id);
        }

        Array<ObjectHandle> listeners(query.ScratchAllocator());
        (void)query.PrepareContext(listenerContext, listeners);
        const float radius = searchRadius.Value(query.BindContext());
        const double radiusSquared = static_cast<double>(radius) * static_cast<double>(radius);
        Array<ObjectHandle> found(query.ScratchAllocator());
        Array<ObjectHandle> local(query.ScratchAllocator());
        for (const ObjectHandle listenerActor : listeners) {
            ObjectHandle perception;
            bool isListener = EqsListenerOf(world, listenerActor, perception);
            if (!isListener) {
                // Pawn이면 그 Controller를 본다(UE는 querier를 Pawn으로 본다 — 12.9절 차이 5).
                auto controller = world.With<Pawn>(
                    listenerActor, [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
                isListener = controller && EqsListenerOf(world, controller.Value(), perception);
            }

            if (!isListener) {
                Log::Error(LogEqs,
                           "Query [{Query}]: perceived actors listener #{Slot} is not a "
                           "perception listener",
                           query.QueryName(), listenerActor.slot);
                continue;
            }

            if (perception.IsNull()) {
                Log::Error(LogEqs,
                           "Query [{Query}]: perceived actors listener #{Slot} has no perception "
                           "component",
                           query.QueryName(), listenerActor.slot);
                continue;
            }

            local.Clear();
            auto listed = world.With<AiPerceptionComponent>(
                perception, [&](AiPerceptionComponent& component) noexcept {
                    return includeKnownActors
                               ? component.KnownPerceivedActors(senseName, local)
                               : component.CurrentlyPerceivedActors(senseName, local);
                });
            if (!listed) {
                if (listed.Error() == ErrorCode::OutOfMemory) {
                    query.FailStorage(listed.Error());
                    return;
                }

                continue;
            }

            auto listenerLocation = world.With<Actor>(
                listenerActor, [](Actor& actor) noexcept { return actor.ActorLocation(); });
            for (const ObjectHandle actor : local) {
                if (actor.IsNull() || world.IsPendingDestroy(actor)) {
                    continue;
                }

                auto accepted = world.With<Actor>(actor, [&](Actor& value) noexcept {
                    if (radius > 0.0f &&
                        (!listenerLocation ||
                         DistanceSquared(listenerLocation.Value(), value.ActorLocation()) >=
                             radiusSquared)) {
                        return false;
                    }

                    return allowedClass == Guid{} || value.GetType().IsA(allowedClass);
                });
                if (accepted && accepted.Value()) {
                    if (auto pushed = found.TryPushBack(actor); !pushed) {
                        query.FailStorage(pushed.Error());
                        return;
                    }
                }
            }
        }

        // handle 순으로 정렬하고 같은 Actor를 하나로 줄인다(UE 포인터 순 — 차이 5).
        algo::Sort(found.View(), &ObjectHandleLess);
        Array<ObjectHandle> unique(query.ScratchAllocator());
        for (const ObjectHandle actor : found) {
            if (!unique.IsEmpty() && unique[unique.Size() - 1] == actor) {
                continue;
            }

            if (auto pushed = unique.TryPushBack(actor); !pushed) {
                query.FailStorage(pushed.Error());
                return;
            }
        }

        query.AddItemData<EnvQueryItemTypeActor>(unique.View());
    }

    AiDataProviderFloatValue searchRadius;
    String sense;
    Guid allowedClass;
    Guid listenerContext;
    bool includeKnownActors = true;
};

} // namespace

EnvQueryGeneratorPerceivedActors::EnvQueryGeneratorPerceivedActors(Allocator& allocator) noexcept
    : EnvQueryGenerator(allocator), listenerContext(GeneratedType<EnvQueryContextQuerier>::Id()) {
    searchRadius.defaultValue = -1.0f;
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorPerceivedActors::CreateRuntimeGenerator(
    EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    if (auto checked = context.CheckContextType(listenerContext, "listenerContext"); !checked) {
        return Created::Failure(checked.Error());
    }

    if (allowedActorClass != Guid{}) {
        if (auto checked = context.CheckActorClass(allowedActorClass, "allowedActorClass");
            !checked) {
            return Created::Failure(checked.Error());
        }
    }

    Allocator& allocator = context.NodeAllocator();
    auto made = UniquePtr<PerceivedActorsRuntime>::TryMake(allocator, allocator);
    if (!made) {
        return Created::Failure(made.Error());
    }

    PerceivedActorsRuntime& runtime = *made.Value();
    runtime.allowedClass = allowedActorClass;
    runtime.listenerContext = listenerContext;
    runtime.includeKnownActors = includeKnownActors;
    if (!senseToUse.IsNone()) {
        NamePool* names = context.Assets().Names();
        auto lease = names != nullptr ? names->Acquire(senseToUse)
                                      : Result<NameLease>::Failure(ErrorCode::NotFound);
        if (!lease) {
            Log::Error(LogEqs, "Query [{Query}] node [{Node}] sense name can't be read",
                       context.QueryName(), context.NodeName());
            return Created::Failure(ErrorCode::InvalidArgument);
        }

        if (auto assigned = runtime.sense.TryAssign(lease.Value().View()); !assigned) {
            return Created::Failure(assigned.Error());
        }
    }

    if (auto copied = runtime.searchRadius.TryCopyFrom(searchRadius, allocator); !copied) {
        return Created::Failure(copied.Error());
    }

    return Created::Success(UniquePtr<EnvQueryRuntimeGenerator>(Move(made.Value())));
}

} // namespace rocks
