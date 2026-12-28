#include "../../AiLog.h"
#include "EnvQueryScriptContextRuntime.h"

#include <Ai/AiTypes.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.generated.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.h>
#include <Object/ScriptOverridable.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>

// 스크립트 context의 실행이다(Docs/Design/AiRuntime 14.15절).
namespace rocks {

namespace {

using MadeContext = Result<UniquePtr<EnvQueryRuntimeContext>>;
using ContextFunction = EnvQueryScriptContextRuntime::Function;

// 재정의 가능 함수 이름이다(Function 순서).
constexpr StringView ScriptContextFunctionNames[] = {"ProvideSingleActor", "ProvideSingleLocation",
                                                     "ProvideActorsSet", "ProvideLocationsSet"};
static_assert(sizeof(ScriptContextFunctionNames) / sizeof(ScriptContextFunctionNames[0]) ==
              EnvQueryScriptContextRuntime::FunctionCount);

StringView ContextFunctionName(ContextFunction function) noexcept {
    return ScriptContextFunctionNames[static_cast<usize>(function)];
}

void ProvideScriptActor(EnvQueryScriptContext& script, WeakObjectRef<Actor> querier,
                        EnvQueryInstance& query, EnvQueryContextData& out) noexcept {
    auto outcome =
        GeneratedType<EnvQueryScriptContext>::RocksScriptCall_ProvideSingleActor(script, querier);
    if (!outcome.called) {
        WarnEnvQueryScriptCallFailed(script, ContextFunctionName(ContextFunction::SingleActor),
                                     outcome.reason);
        return;
    }

    const ObjectHandle actor = outcome.value.Value().Handle();
    if (actor.IsNull()) {
        return;
    }

    if (auto set = EnvQueryItemTypeActor::SetContextHelper(out, actor); !set) {
        query.FailStorage(set.Error());
    }
}

void ProvideScriptLocation(EnvQueryScriptContext& script, WeakObjectRef<Actor> querier,
                           EnvQueryInstance& query, EnvQueryContextData& out) noexcept {
    auto outcome = GeneratedType<EnvQueryScriptContext>::RocksScriptCall_ProvideSingleLocation(
        script, querier);
    if (!outcome.called) {
        WarnEnvQueryScriptCallFailed(script, ContextFunctionName(ContextFunction::SingleLocation),
                                     outcome.reason);
        return;
    }

    EnvQueryScriptCallState& state = script.CallState();
    const Result<Vec3d>& location = outcome.value.Value();
    if (!location && location.Error() != ErrorCode::NotFound) {
        if (state.Once(EnvQueryScriptCallState::ReportedLocationError)) {
            Log::Error(LogEqs, "EQS script {Script} ProvideSingleLocation failed ({Error})",
                       state.label, ErrorCodeName(location.Error()));
        }

        return;
    }

    state.reported &= ~EnvQueryScriptCallState::ReportedLocationError;
    if (!location || !IsValidAiLocation(location.Value())) {
        return;
    }

    if (auto set = EnvQueryItemTypePoint::SetContextHelper(out, location.Value()); !set) {
        query.FailStorage(set.Error());
    }
}

void ProvideScriptActors(EnvQueryScriptContext& script, WeakObjectRef<Actor> querier,
                         EnvQueryInstance& query, EnvQueryContextData& out) noexcept {
    Array<ObjectHandle> actors(query.ScratchAllocator());
    script.CallState().call.actors = &actors;
    const auto outcome =
        GeneratedType<EnvQueryScriptContext>::RocksScriptCall_ProvideActorsSet(script, querier);
    if (!outcome.called) {
        WarnEnvQueryScriptCallFailed(script, ContextFunctionName(ContextFunction::ActorsSet),
                                     outcome.reason);
        return;
    }

    if (actors.IsEmpty()) {
        return;
    }

    if (auto set = EnvQueryItemTypeActor::SetContextHelper(out, actors.View()); !set) {
        query.FailStorage(set.Error());
    }
}

void ProvideScriptLocations(EnvQueryScriptContext& script, WeakObjectRef<Actor> querier,
                            EnvQueryInstance& query, EnvQueryContextData& out) noexcept {
    Array<Vec3d> locations(query.ScratchAllocator());
    script.CallState().call.locations = &locations;
    const auto outcome =
        GeneratedType<EnvQueryScriptContext>::RocksScriptCall_ProvideLocationsSet(script, querier);
    if (!outcome.called) {
        WarnEnvQueryScriptCallFailed(script, ContextFunctionName(ContextFunction::LocationsSet),
                                     outcome.reason);
        return;
    }

    if (locations.IsEmpty()) {
        return;
    }

    if (auto set = EnvQueryItemTypePoint::SetContextHelper(out, locations.View()); !set) {
        query.FailStorage(set.Error());
    }
}

} // namespace

MadeContext EnvQueryScriptContextRuntime::Make(World& world, Allocator& allocator,
                                               TypeId contextClass) noexcept {
    const TypeId base = TypeIdOf<EnvQueryScriptContext>();
    TypeRegistry& types = world.Objects().Types();
    String label(allocator);
    {
        auto lease = types.AcquireDerivedClass(contextClass, base);
        if (!lease) {
            return MadeContext::Failure(ErrorCode::NotFound);
        }

        const Span<const char> name = lease.Value().Schema().name;
        if (auto named = label.TryAssign(StringView(name.Data(), name.Size())); !named) {
            return MadeContext::Failure(named.Error());
        }
    }

    auto instance =
        EnvQueryScriptInstance::Make(world, allocator, contextClass, base, nullptr, label.View());
    if (!instance) {
        return MadeContext::Failure(instance.Error());
    }

    auto made = UniquePtr<EnvQueryScriptContextRuntime>::TryMake(allocator, Move(instance.Value()));
    if (!made) {
        return MadeContext::Failure(made.Error());
    }

    for (usize index = 0; index < FunctionCount; ++index) {
        auto found = FindScriptOverridable(types, base, ScriptContextFunctionNames[index]);
        if (!found) {
            Log::Error(LogEqs, "EQS script {Script} base has no overridable function {Function}",
                       label.View(), ScriptContextFunctionNames[index]);
            return MadeContext::Failure(found.Error());
        }

        made.Value()->functionIds_[index] = found.Value();
    }

    return MadeContext::Success(UniquePtr<EnvQueryRuntimeContext>(Move(made.Value())));
}

EnvQueryScriptContextRuntime::EnvQueryScriptContextRuntime(
    UniquePtr<EnvQueryScriptInstance> instance) noexcept
    : instance_(Move(instance)) {
}

ContextFunction EnvQueryScriptContextRuntime::Pick(EnvQueryScriptContext& script) const noexcept {
    for (usize index = FunctionCount; index-- > 0;) {
        if (EnvQueryScriptOverrides(script, functionIds_[index],
                                    ScriptContextFunctionNames[index])) {
            return static_cast<Function>(index);
        }
    }

    return Function::Count;
}

void EnvQueryScriptContextRuntime::ProvideContext(EnvQueryInstance& query,
                                                  EnvQueryContextData& out) const noexcept {
    // UE: 질의 주인이 없으면 값이 없다.
    World& world = query.GetWorld();
    if (query.owner.IsNull() || !world.Resolve<Object>(query.owner)) {
        return;
    }

    const bool isActor = static_cast<bool>(world.Resolve<Actor>(query.owner));
    const WeakObjectRef<Actor> querier(isActor ? query.owner : ObjectHandle{});
    EnvQueryScriptCall call;
    call.query = &query;
    instance_->Call<EnvQueryScriptContext>(call, [&](EnvQueryScriptContext& script) noexcept {
        switch (Pick(script)) {
        case Function::SingleActor:
            ProvideScriptActor(script, querier, query, out);
            break;
        case Function::SingleLocation:
            ProvideScriptLocation(script, querier, query, out);
            break;
        case Function::ActorsSet:
            ProvideScriptActors(script, querier, query, out);
            break;
        case Function::LocationsSet:
            ProvideScriptLocations(script, querier, query, out);
            break;
        case Function::Count:
            if (script.CallState().Once(EnvQueryScriptCallState::WarnedNotImplemented)) {
                Log::Warning(LogEqs,
                             "EQS script {Script} overrides none of the Provide functions and "
                             "gives no context values",
                             script.CallState().label);
            }

            break;
        }
    });
}

} // namespace rocks
