#include "GameplayStateTreeSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <GameplayStateTree/Conditions/StateTreeAiCondition.generated.h>
#include <GameplayStateTree/Conditions/StateTreeAiCondition.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.h>
#include <GameplayStateTree/StateTreeComponentSchema.h>
#include <GameplayStateTree/Tasks/StateTreeAiTask.generated.h>
#include <GameplayStateTree/Tasks/StateTreeAiTask.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <StateTree/StateTreeCondition.generated.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeConsideration.generated.h>
#include <StateTree/StateTreeConsideration.h>
#include <StateTree/StateTreeEvaluator.generated.h>
#include <StateTree/StateTreeEvaluator.h>
#include <StateTree/StateTreePropertyFunction.generated.h>
#include <StateTree/StateTreePropertyFunction.h>
#include <StateTree/StateTreeTask.generated.h>
#include <StateTree/StateTreeTask.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Component.h>

// 컴포넌트가 돌리는 tree의 스키마 둘이다(UE StateTreeComponentSchema.cpp·
// StateTreeAIComponentSchema.cpp — Docs/Design/StateTree 12.3절).
namespace rocks {

namespace {

// 문맥 data의 binding 소스 id다(UE와 같은 값).
constexpr Guid ActorContextId{0x1D971B0028884FDEull, 0xB543680236984FD5ull};
constexpr Guid AiControllerContextId{0xEDB3CD9795F94E0Aull, 0xBD15207B98645CDCull};

constinit CVar<bool> DefaultScheduledTickAllowedVar =
    cvar::Var("state_tree.component.default_scheduled_tick_allowed", true)
        .Help("Let the state trees of components sleep and delay their tick unless the schema "
              "chooses otherwise. Read when a tree is compiled.");

constinit CVar<bool> ScheduledTickEnabledVar =
    cvar::Var("state_tree.component.scheduled_tick_enabled", true)
        .Help(
            "Let state tree components skip their tick while the tree has nothing to do. When off, "
            "every running tree ticks each frame.");

bool IsAiNodeType(const TypeLease& nodeType) noexcept {
    return nodeType.IsA(TypeIdOf<StateTreeAiTask>()) ||
           nodeType.IsA(TypeIdOf<StateTreeAiCondition>());
}

} // namespace

Result<void> RegisterGameplayStateTreeSettings(config::ConfigContext& context) noexcept {
    // 기본 표에 없는 콘솔 영역이다. 이미 있으면 그대로 쓴다.
    if (auto region = context.RegisterConsoleRegion("state_tree");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto registered = context.Register(DefaultScheduledTickAllowedVar); !registered) {
        return registered;
    }

    return context.Register(ScheduledTickEnabledVar);
}

bool IsStateTreeScheduledTickEnabled() noexcept {
    return ScheduledTickEnabledVar.GetOrDefault();
}

bool StateTreeComponentSchema::IsStandardNodeType(const TypeLease& nodeType) noexcept {
    return nodeType.IsA(TypeIdOf<StateTreeTask>()) ||
           nodeType.IsA(TypeIdOf<StateTreeCondition>()) ||
           nodeType.IsA(TypeIdOf<StateTreeEvaluator>()) ||
           nodeType.IsA(TypeIdOf<StateTreeConsideration>()) ||
           nodeType.IsA(TypeIdOf<StateTreePropertyFunction>());
}

bool StateTreeComponentSchema::IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept {
    return IsStandardNodeType(nodeType) && !IsAiNodeType(nodeType);
}

bool StateTreeComponentSchema::IsExternalItemAllowed(const TypeLease& type) const noexcept {
    return type.IsA(TypeIdOf<Actor>()) || type.IsA(TypeIdOf<Component>());
}

bool StateTreeComponentSchema::IsScheduledTickAllowed() const noexcept {
    switch (scheduledTickPolicy) {
    case StateTreeScheduledTickPolicy::Allowed:
        return true;
    case StateTreeScheduledTickPolicy::Denied:
        return false;
    case StateTreeScheduledTickPolicy::Default:
        break;
    }

    // 쿠킹 도구처럼 설정 문맥이 없는 곳에서도 컴파일한다.
    return DefaultScheduledTickAllowedVar.GetOrDefault();
}

TypeId StateTreeComponentSchema::DefaultContextActorClass() const noexcept {
    return TypeIdOf<Actor>();
}

StateTreeExternalDataDesc StateTreeComponentSchema::ActorDesc() const noexcept {
    StateTreeExternalDataDesc desc;
    desc.type = contextActorClass.IsNull() ? DefaultContextActorClass() : contextActorClass.Id();
    desc.name = ActorName;
    desc.id = ActorContextId;
    return desc;
}

Span<const StateTreeExternalDataDesc> StateTreeComponentSchema::ContextDataDescs() const noexcept {
    desc_ = ActorDesc();
    return Span<const StateTreeExternalDataDesc>(&desc_, 1);
}

bool StateTreeAiComponentSchema::IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept {
    return IsStandardNodeType(nodeType);
}

TypeId StateTreeAiComponentSchema::DefaultContextActorClass() const noexcept {
    return TypeIdOf<Pawn>();
}

Span<const StateTreeExternalDataDesc>
StateTreeAiComponentSchema::ContextDataDescs() const noexcept {
    aiDescs_[0] = ActorDesc();
    aiDescs_[1].type =
        aiControllerClass.IsNull() ? TypeIdOf<AiController>() : aiControllerClass.Id();
    aiDescs_[1].name = AiControllerName;
    aiDescs_[1].id = AiControllerContextId;
    return Span<const StateTreeExternalDataDesc>(aiDescs_);
}

} // namespace rocks
