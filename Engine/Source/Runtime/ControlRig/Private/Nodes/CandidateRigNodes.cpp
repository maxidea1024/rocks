#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"

#include <ControlRig/RigConnectorCandidates.h>
#include <ControlRig/RigExecutionContext.h>

// Connect 이벤트에서 커넥터를 이을 곳을 고르는 노드다(Docs/Design/ControlRig 18.8, 18.9절).
namespace rocks::rig_nodes {

namespace candidate_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));

constexpr RigNodePin GetPins[] = {RigOutputPin("Connector", Type::Name),
                                  RigArrayPin(RigOutputPin("Items", Type::Element))};
constexpr RigNodePin DiscardPins[] = {RigExecuteInputPin(), ItemsPin,
                                      RigInputPin("Message", Type::Name), RigExecuteOutputPin()};
constexpr RigNodePin DefaultPins[] = {RigExecuteInputPin(), ItemsPin, RigExecuteOutputPin()};

void EvaluateGet(RigNodeContext& context, const void*, Inputs, Outputs outputs) noexcept {
    const RigConnectorCandidates* const candidates = context.Candidates();
    if (candidates == nullptr) {
        context.Fail(RigNodeError::NotAllowed);
        return;
    }

    outputs[0].Get<Name>() = candidates->Connector();
    if (!context.Spend(candidates->All().Size()) ||
        !context.Resize(outputs[1], candidates->RemainingCount())) {
        return;
    }

    const Span<RigElementRef> items = outputs[1].Values<RigElementRef>();
    uint32 written = 0;
    for (const RigConnectorCandidates::Candidate& candidate : candidates->All()) {
        if (!candidate.isDiscarded) {
            items[written++] =
                RigElementRef{context.Hierarchy().Key(candidate.element), candidate.element};
        }
    }
}

// 거짓이면 Connect가 아니거나 한도를 넘었다.
bool Begin(RigExecutionContext& context, Span<const RigElementRef> items) noexcept {
    if (context.Candidates() == nullptr) {
        context.Fail(RigNodeError::NotAllowed);
        return false;
    }

    return context.Spend(items.Size());
}

void ExecuteDiscard(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    if (!Begin(context, items)) {
        return;
    }

    // 빼려는 것이 처음부터 후보가 아니어도 뜻한 대로다.
    const Name message = inputs[1].Get<Name>();
    for (const RigElementRef& item : items) {
        if (const uint32 element = context.TryFindElement(item); element != NoElement) {
            (void)context.Candidates()->Discard(element, message);
        }
    }
}

void ExecuteDefault(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    if (!Begin(context, items)) {
        return;
    }

    RigConnectorCandidates& candidates = *context.Candidates();
    candidates.ClearDefaults();
    for (const RigElementRef& item : items) {
        const uint32 element = context.FindElement(item);
        if (element == NoElement) {
            continue;
        }

        if (const auto added = candidates.AddDefault(element); !added) {
            context.Fail(added.Error() == ErrorCode::OutOfMemory ? RigNodeError::OutOfMemory
                                                                 : RigNodeError::InvalidValue,
                         context.Hierarchy().Key(element));
        }
    }
}

constexpr StringView Category = "Modules";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.GetCandidates", "Get Candidates", Category, GetPins, &EvaluateGet,
             "Connector Matches Resolve Targets",
             "Returns the connector that the editor is connecting and the items that it can use. "
             "Items that were discarded are not in the list. Only use this node in the connect "
             "event."),
    ExecutionNode("Rig.DiscardCandidates", "Discard Candidates", Category, DiscardPins,
                  &ExecuteDiscard, "Connector Matches Exclude Remove Filter",
                  "Removes items from the candidates of the connector. The editor shows Message as "
                  "the reason. Items that are not candidates are ignored. Only use this node in "
                  "the connect event."),
    ExecutionNode("Rig.SetDefaultTargets", "Set Default Targets", Category, DefaultPins,
                  &ExecuteDefault, "Connector Match Resolve Auto Connect",
                  "Chooses the items that the editor connects automatically. This replaces the "
                  "earlier choice. A connector with a single target uses the first item. Reports "
                  "an error for an item that is not a candidate. Only use this node in the "
                  "connect event."),
};

} // namespace

} // namespace candidate_rig_nodes_file

Span<const RigNodeType> CandidateNodes() noexcept {
    return candidate_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
