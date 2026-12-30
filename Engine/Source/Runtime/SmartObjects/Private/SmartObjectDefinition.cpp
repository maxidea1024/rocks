#include "SmartObjectCommands.h"
#include "SmartObjectsSettingsRegistration.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectConditionSchema.generated.h>
#include <SmartObjects/SmartObjectConditionSchema.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectHandle.generated.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectRuntimeBehavior.h>
#include <SmartObjects/SmartObjectSettings.generated.h>
#include <SmartObjects/SmartObjectSettings.h>
#include <SmartObjects/SmartObjectSlotHandle.generated.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldConditions/WorldCondition.generated.h>
#include <WorldConditions/WorldCondition.h>

// 정의 에셋과 그 하위 형식의 작은 함수들이다(Docs/Design/SmartObject 3장).
namespace rocks {

SmartObjectRuntimeBehavior::~SmartObjectRuntimeBehavior() noexcept = default;

Result<void> InitializeNewSmartObjectDefinition(ObjectRegistry& assets,
                                                const ObjectAccessContext& access,
                                                ObjectHandle definition,
                                                const SmartObjectSettings& settings) noexcept {
    auto borrowed = assets.Resolve<SmartObjectDefinition>(access, definition);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    SmartObjectDefinition& target = *data.Value();
    target.userTagsFilteringPolicy = settings.defaultUserTagsFilteringPolicy;
    target.activityTagsMergingPolicy = settings.defaultActivityTagsMergingPolicy;
    if (!target.conditionSchema.Handle().IsNull()) {
        return Result<void>::Success();
    }

    auto schema = assets.NewObject<SmartObjectConditionSchema>(
        access, TypeIdOf<SmartObjectConditionSchema>(), definition, "ConditionSchema");
    if (!schema) {
        return Result<void>::Failure(schema.Error());
    }

    return assets.SetReference(access, definition, target.conditionSchema, schema.Value().Handle());
}

namespace {

constinit CVar<bool> SmartObjectsEnabledVar =
    cvar::Var("smart_object.enabled", true)
        .Help("Let worlds find and use smart objects. Read when a world starts.");

constexpr double DefaultDebuggerDistance = 5000.0;
constexpr double MaxDebuggerDistance = 1.0e7;

constinit CVar<double> SmartObjectsDebuggerDistanceVar =
    cvar::Var("smart_object.debugger_distance", DefaultDebuggerDistance)
        .Range(0.0, MaxDebuggerDistance)
        .Help("How far from the view the gameplay debugger draws smart objects (cm).");

constinit CVar<bool> SmartObjectsDrawVar =
    cvar::Var("smart_object.draw", false).Help("Draw a box around every registered smart object.");

} // namespace

Result<void> RegisterSmartObjectSettings(config::ConfigContext& context) noexcept {
    if (auto registered = context.RegisterSettings<SmartObjectSettings>(); !registered) {
        return registered;
    }

    // 기본 표에 없는 콘솔 영역이다. 이미 있으면 그대로 쓴다.
    if (auto region = context.RegisterConsoleRegion("smart_object");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto registered = context.Register(SmartObjectsEnabledVar, SmartObjectsDebuggerDistanceVar,
                                           SmartObjectsDrawVar);
        !registered) {
        return registered;
    }

    return detail::RegisterSmartObjectCommands(context);
}

bool AreSmartObjectsEnabled() noexcept {
    return SmartObjectsEnabledVar.GetOrDefault();
}

double SmartObjectDebuggerDistance() noexcept {
    return SmartObjectsDebuggerDistanceVar.GetOrDefault();
}

bool AreSmartObjectsDrawn() noexcept {
    return SmartObjectsDrawVar.GetOrDefault();
}

const SmartObjectSettings* SmartObjectSettings::Find(const World& world) noexcept {
    const config::ConfigContext* const context = world.Settings();
    return context != nullptr ? static_cast<const SmartObjectSettings*>(
                                    context->FindSettings(TypeIdOf<SmartObjectSettings>()))
                              : nullptr;
}

Span<const WorldConditionDataDesc> SmartObjectConditionSchema::ContextDataDescs() const noexcept {
    static const WorldConditionDataDesc Descs[] = {
        {UserActorName, TypeIdOf<Actor>(), WorldConditionContextType::Dynamic},
        {SmartObjectActorName, TypeIdOf<Actor>(), WorldConditionContextType::Persistent},
        {SmartObjectHandleName, TypeIdOf<SmartObjectHandle>(),
         WorldConditionContextType::Persistent},
        {SlotHandleName, TypeIdOf<SmartObjectSlotHandle>(), WorldConditionContextType::Persistent}};
    return Span<const WorldConditionDataDesc>(Descs);
}

bool SmartObjectConditionSchema::IsConditionAllowed(const TypeLease& type) const noexcept {
    return type.IsA(TypeIdOf<WorldCondition>());
}

} // namespace rocks
