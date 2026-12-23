#include "GameplayStateTreeLog.h"

#include <GameplayStateTree/StateTreeActorContext.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeDataDesc.h>
#include <StateTree/StateTreeTemplate.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

// Actor에서 도는 tree의 문맥 data와 외부 data다(UE StateTreeComponentSchema.cpp — Docs/Design/
// StateTree 12.4절).
namespace rocks {

namespace {

// 로그에 쓸 클래스 이름을 읽는 lease다.
class ClassName {
public:
    ClassName(World& world, TypeId type) noexcept
        : lease_(world.Objects().AcquireRegisteredType(world.Access(), type)) {
    }

    StringView View() const noexcept {
        return lease_ ? lease_.Value().Name() : StringView("(unregistered class)");
    }

private:
    Result<TypeLease> lease_;
};

} // namespace

bool StateTreeActorContext::Apply(StateTreeExecutionContext& context, bool logErrors) noexcept {
    context.SetObjectAccess(&access_);
    context.SetExternalDataCollector(this);
    const StateTreeTemplate* const tree = context.Template();
    if (tree == nullptr) {
        return false;
    }

    const StateTreeIndex16 actorIndex = tree->FindContextData(StateTreeComponentSchema::ActorName);
    if (actorIndex.IsValid()) {
        const TypeId classType = tree->ContextDataDescs()[actorIndex.value].type;
        const ObjectHandle actor = FindContextActor(classType);
        if (actor.IsNull() && logErrors) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) can't find a context actor of class {Class} for "
                       "actor {Owner}",
                       tree->AssetName(), ClassName(access_.GetWorld(), classType).View(),
                       access_.GetWorld().GetEntityId(access_.Owner()));
        }

        static_cast<void>(
            context.SetContextDataByName(StateTreeComponentSchema::ActorName, ViewOf(actor)));
    }

    // 이 문맥 data가 없는 스키마면 아무 일도 없다.
    static_cast<void>(context.SetContextDataByName(StateTreeAiComponentSchema::AiControllerName,
                                                   ViewOf(aiController_)));
    if (context.AreContextDataViewsValid()) {
        return true;
    }

    if (logErrors) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) is missing context data for actor {Owner} and will not "
                   "update",
                   tree->AssetName(), access_.GetWorld().GetEntityId(access_.Owner()));
    }

    return false;
}

bool StateTreeActorContext::SetObject(StateTreeExecutionContext& context, StringView name,
                                      ObjectHandle object) noexcept {
    return context.SetContextDataByName(name, ViewOf(object));
}

ObjectHandle StateTreeActorContext::PawnOf(ObjectHandle controller) const noexcept {
    const auto pawn = access_.GetWorld().With<AiController>(
        controller, [](const AiController& value) noexcept { return value.PawnHandle(); });
    return pawn && access_.IsValid(pawn.Value()) ? pawn.Value() : access_.ExitActor();
}

ObjectHandle StateTreeActorContext::ControlledActor() const noexcept {
    return aiController_.IsNull() ? access_.Owner() : PawnOf(aiController_);
}

ObjectHandle StateTreeActorContext::FindContextActor(TypeId classType) const noexcept {
    if (access_.IsA(aiController_, classType)) {
        return aiController_;
    }

    const ObjectHandle actor = ControlledActor();
    return access_.IsA(actor, classType) ? actor : ObjectHandle{};
}

ObjectHandle StateTreeActorContext::FindExternalObject(TypeId type) const noexcept {
    World& world = access_.GetWorld();
    const ObjectHandle owner = access_.Owner();
    const auto wanted = world.Objects().AcquireRegisteredType(world.Access(), type);
    if (!wanted) {
        return {};
    }

    if (wanted.Value().IsA(TypeIdOf<Component>())) {
        return world.FindComponent(owner, type);
    }

    const bool ownerIsController = access_.IsA(owner, TypeIdOf<AiController>());
    const bool wantsController = wanted.Value().IsA(TypeIdOf<AiController>());
    const ObjectHandle found = ownerIsController && !wantsController ? PawnOf(owner) : owner;
    return access_.IsA(found, type) ? found : ObjectHandle{};
}

StateTreeDataView StateTreeActorContext::ViewOf(ObjectHandle object) noexcept {
    if (!access_.IsValid(object)) {
        return {};
    }

    World& world = access_.GetWorld();
    auto acquired = world.Objects().AcquireType(world.Access(), object);
    if (!acquired) {
        Log::Error(LogGameplayStateTree, "State Tree can't open the class of an object ({Code})",
                   ErrorCodeName(acquired.Error()));
        return {};
    }

    for (const TypeLease& lease : leases_) {
        if (lease.Id() == acquired.Value().Id() &&
            lease.Revision() == acquired.Value().Revision()) {
            return StateTreeDataView::Object(lease, object);
        }
    }

    auto kept = leases_.TryEmplaceBack(Move(acquired.Value()));
    if (!kept) {
        Log::Error(LogGameplayStateTree,
                   "State Tree context can't hold objects of more than {Limit} classes",
                   StateTreeMaxContextDataViews);
        return {};
    }

    return StateTreeDataView::Object(*kept.Value(), object);
}

bool StateTreeActorContext::CollectExternalData(const StateTreeExecutionContext&,
                                                const StateTreeTemplate& tree,
                                                Span<const StateTreeDataDesc> descs,
                                                Span<StateTreeDataView> out) noexcept {
    bool complete = true;
    for (usize index = 0; index < descs.Size(); ++index) {
        out[index] = ViewOf(FindExternalObject(descs[index].type));
        if (!out[index].IsValid() &&
            descs[index].requirement == StateTreeExternalDataRequirement::Required) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) can't find the required {Class} of actor {Owner}",
                       tree.AssetName(), ClassName(access_.GetWorld(), descs[index].type).View(),
                       access_.GetWorld().GetEntityId(access_.Owner()));
            complete = false;
        }
    }

    return complete;
}

} // namespace rocks
