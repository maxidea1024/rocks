#include "../../AiLog.h"
#include "../../BehaviorTree/BtSpatialRules.h"

#include <Ai/AiTypes.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.h>
#include <Ai/Eqs/Script/EnvQueryScriptGenerator.h>
#include <Core/Error.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// EQS 스크립트 기반 클래스 셋의 본문이다(Docs/Design/AiRuntime 14.15절).
namespace rocks {

// --- EnvQueryScriptObject ---

EnvQueryScriptObject::EnvQueryScriptObject(Allocator& allocator) noexcept : allocator_(&allocator) {
}

WeakObjectRef<Object> EnvQueryScriptObject::Querier() const noexcept {
    const EnvQueryInstance* query = state_.call.query;
    return WeakObjectRef<Object>(query != nullptr ? query->owner : ObjectHandle{});
}

WeakObjectRef<Actor> EnvQueryScriptObject::QuerierActor() const noexcept {
    const EnvQueryInstance* query = state_.call.query;
    const bool isActor =
        query != nullptr && static_cast<bool>(query->GetWorld().Resolve<Actor>(query->owner));
    return WeakObjectRef<Actor>(isActor ? query->owner : ObjectHandle{});
}

void EnvQueryScriptObject::WarnOutsideCall(uint32 bit, StringView function) noexcept {
    if (state_.Once(bit)) {
        Log::Warning(LogEqs,
                     "EQS script {Script} called {Function} outside the function that uses it; "
                     "the call is ignored",
                     state_.label, function);
    }
}

// --- EnvQueryScriptContext ---

EnvQueryScriptContext::EnvQueryScriptContext(Allocator& allocator) noexcept
    : EnvQueryScriptObject(allocator) {
}

WeakObjectRef<Actor>
EnvQueryScriptContext::ProvideSingleActor(WeakObjectRef<Actor> querier) noexcept {
    static_cast<void>(querier);
    return WeakObjectRef<Actor>();
}

Result<Vec3d> EnvQueryScriptContext::ProvideSingleLocation(WeakObjectRef<Actor> querier) noexcept {
    static_cast<void>(querier);
    return Result<Vec3d>::Failure(ErrorCode::NotFound);
}

void EnvQueryScriptContext::ProvideActorsSet(WeakObjectRef<Actor> querier) noexcept {
    static_cast<void>(querier);
}

void EnvQueryScriptContext::ProvideLocationsSet(WeakObjectRef<Actor> querier) noexcept {
    static_cast<void>(querier);
}

void EnvQueryScriptContext::AddActor(WeakObjectRef<Actor> actor) noexcept {
    const EnvQueryScriptCall& call = state_.call;
    if (call.actors == nullptr) {
        WarnOutsideCall(EnvQueryScriptCallState::WarnedAddActor, "AddActor");
        return;
    }

    if (actor.Handle().IsNull()) {
        return;
    }

    if (auto added = call.actors->TryPushBack(actor.Handle()); !added) {
        call.query->FailStorage(added.Error());
    }
}

void EnvQueryScriptContext::AddLocation(Vec3d location) noexcept {
    const EnvQueryScriptCall& call = state_.call;
    if (call.locations == nullptr) {
        WarnOutsideCall(EnvQueryScriptCallState::WarnedAddLocation, "AddLocation");
        return;
    }

    if (!IsValidAiLocation(location)) {
        return;
    }

    if (auto added = call.locations->TryPushBack(location); !added) {
        call.query->FailStorage(added.Error());
    }
}

// --- EnvQueryScriptGenerator ---

EnvQueryScriptGenerator::EnvQueryScriptGenerator(Allocator& allocator) noexcept
    : EnvQueryScriptObject(allocator) {
}

void EnvQueryScriptGenerator::DoItemGeneration() noexcept {
}

EnvQueryInstance* EnvQueryScriptGenerator::ActiveQuery(uint32 bit, StringView function) noexcept {
    if (state_.call.query == nullptr) {
        WarnOutsideCall(bit, function);
    }

    return state_.call.query;
}

Array<Vec3d> EnvQueryScriptGenerator::ContextLocations() noexcept {
    Array<Vec3d> locations(ResultAllocator());
    EnvQueryInstance* query =
        ActiveQuery(EnvQueryScriptCallState::WarnedContextLocations, "ContextLocations");
    if (query != nullptr) {
        static_cast<void>(query->PrepareContext(state_.call.context, locations));
    }

    return locations;
}

Array<WeakObjectRef<Actor>> EnvQueryScriptGenerator::ContextActors() noexcept {
    Array<WeakObjectRef<Actor>> actors(ResultAllocator());
    EnvQueryInstance* query =
        ActiveQuery(EnvQueryScriptCallState::WarnedContextActors, "ContextActors");
    if (query == nullptr) {
        return actors;
    }

    Array<ObjectHandle> handles(query->ScratchAllocator());
    static_cast<void>(query->PrepareContext(state_.call.context, handles));
    for (const ObjectHandle handle : handles) {
        if (auto added = actors.TryPushBack(WeakObjectRef<Actor>(handle)); !added) {
            query->FailStorage(added.Error());
            break;
        }
    }

    return actors;
}

void EnvQueryScriptGenerator::AddGeneratedVector(Vec3d location) noexcept {
    EnvQueryInstance* query =
        ActiveQuery(EnvQueryScriptCallState::WarnedAddVector, "AddGeneratedVector");
    if (query == nullptr) {
        return;
    }

    if (state_.call.itemType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
        if (state_.Once(EnvQueryScriptCallState::ReportedItemType)) {
            Log::Error(LogEqs,
                       "EQS script {Script} added a location, but its generator makes Actor "
                       "items; the location is ignored",
                       state_.label);
        }

        return;
    }

    query->AddItemData<EnvQueryItemTypePoint>(NavLocation{location, InvalidNavPolyRef});
}

void EnvQueryScriptGenerator::AddGeneratedActor(WeakObjectRef<Actor> actor) noexcept {
    EnvQueryInstance* query =
        ActiveQuery(EnvQueryScriptCallState::WarnedAddActor, "AddGeneratedActor");
    if (query == nullptr) {
        return;
    }

    if (state_.call.itemType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
        query->AddItemData<EnvQueryItemTypeActor>(actor.Handle());
        return;
    }

    // UE: 형식이 어긋나면 알리고 Actor의 위치를 쓴다.
    if (state_.Once(EnvQueryScriptCallState::ReportedItemType)) {
        Log::Error(LogEqs,
                   "EQS script {Script} added an Actor, but its generator makes Point items; the "
                   "Actor's location is used",
                   state_.label);
    }

    const Optional<Vec3d> location =
        bt_spatial::LiveActorLocation(query->GetWorld(), actor.Handle());
    if (location.HasValue()) {
        query->AddItemData<EnvQueryItemTypePoint>(NavLocation{location.Value(), InvalidNavPolyRef});
    }
}

} // namespace rocks
