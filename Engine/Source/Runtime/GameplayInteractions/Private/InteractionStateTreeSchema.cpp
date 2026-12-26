#include <GameplayInteractions/InteractionAbortContext.generated.h>
#include <GameplayInteractions/InteractionAbortContext.h>
#include <GameplayInteractions/InteractionStateTreeSchema.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <SmartObjects/SmartObjectClaimHandle.generated.h>
#include <SmartObjects/SmartObjectClaimHandle.h>
#include <SmartObjects/SmartObjectEntranceHandle.generated.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <StateTree/StateTreeCondition.generated.h>
#include <StateTree/StateTreeConsideration.generated.h>
#include <StateTree/StateTreeEvaluator.generated.h>
#include <StateTree/StateTreePropertyFunction.generated.h>
#include <StateTree/StateTreeTask.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>

// 자리에서 도는 tree의 스키마다(UE GameplayInteractionStateTreeSchema.cpp —
// Docs/Design/SmartObject 6.1절).
namespace rocks {

namespace {

// 문맥 data의 binding 소스 id다. AiController 말고는 UE와 같은 값이다.
constexpr Guid UserActorId{0xDFB93B9EEDBE4906ull, 0x851C66B27585FA21ull};
constexpr Guid SmartObjectActorId{0x870E433F99314B95ull, 0x982B78B01B63BBD1ull};
constexpr Guid ClaimedHandleId{0x13BAB42726DB4A4Aull, 0xBD5F937EDB39F841ull};
constexpr Guid EntranceHandleId{0x283CBA0995CD42CFull, 0xA11F510E17CB3530ull};
constexpr Guid AbortContextId{0xEED3541185E844A0ull, 0x95BE6DB5B63F51BCull};
constexpr Guid UserControllerId{0x5C1E0A7B3D9446F2ull, 0xA8E27F6419B3D05Cull};

TypeId ActorClassOf(const ClassRef<Actor>& chosen) noexcept {
    return chosen.IsNull() ? TypeIdOf<Actor>() : chosen.Id();
}

} // namespace

bool InteractionStateTreeSchema::IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept {
    return nodeType.IsA(TypeIdOf<StateTreeTask>()) ||
           nodeType.IsA(TypeIdOf<StateTreeCondition>()) ||
           nodeType.IsA(TypeIdOf<StateTreeEvaluator>()) ||
           nodeType.IsA(TypeIdOf<StateTreeConsideration>()) ||
           nodeType.IsA(TypeIdOf<StateTreePropertyFunction>());
}

bool InteractionStateTreeSchema::IsExternalItemAllowed(const TypeLease& type) const noexcept {
    return type.IsA(TypeIdOf<Actor>()) || type.IsA(TypeIdOf<Component>());
}

Span<const StateTreeExternalDataDesc>
InteractionStateTreeSchema::ContextDataDescs() const noexcept {
    descs_[0] = {ActorClassOf(contextActorClass), ActorName, UserActorId};
    descs_[1] = {ActorClassOf(smartObjectActorClass), SmartObjectActorName, SmartObjectActorId};
    descs_[2] = {TypeIdOf<SmartObjectClaimHandle>(), ClaimedHandleName, ClaimedHandleId};
    descs_[3] = {TypeIdOf<SmartObjectEntranceHandle>(), EntranceHandleName, EntranceHandleId};
    descs_[4] = {TypeIdOf<InteractionAbortContext>(), AbortContextName, AbortContextId};
    descs_[5] = {TypeIdOf<AiController>(), AiControllerName, UserControllerId,
                 StateTreeExternalDataRequirement::Optional};
    return Span<const StateTreeExternalDataDesc>(descs_);
}

} // namespace rocks
