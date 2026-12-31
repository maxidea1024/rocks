#include "GraphConnectFeedback.h"

#include <Localization/Loc.h>

namespace rocks::editor {

Optional<GraphConnectMessage> ConnectMessageFor(const nodegraph::ConnectCheck& check) noexcept {
    switch (check.block) {
    case nodegraph::ConnectBlock::MissingEnd:
        return {};
    case nodegraph::ConnectBlock::SameDirection:
        return GraphConnectMessage::SameDirection;
    case nodegraph::ConnectBlock::EdgeExists:
        return GraphConnectMessage::AlreadyConnected;
    case nodegraph::ConnectBlock::RerouteCycle:
        return GraphConnectMessage::RerouteLoop;
    case nodegraph::ConnectBlock::EdgeLimit:
        return GraphConnectMessage::EdgeLimit;
    case nodegraph::ConnectBlock::ConversionInvalid:
        return GraphConnectMessage::ConversionInvalid;
    case nodegraph::ConnectBlock::SinglePerDocument:
        return GraphConnectMessage::ConversionExists;
    case nodegraph::ConnectBlock::GraphFull:
        return GraphConnectMessage::GraphFull;
    case nodegraph::ConnectBlock::None:
        break;
    }

    switch (check.verdict.action) {
    case nodegraph::ConnectAction::Make:
        return GraphConnectMessage::Connect;
    case nodegraph::ConnectAction::MakeReplacingInput:
        return GraphConnectMessage::ReplaceInput;
    case nodegraph::ConnectAction::MakeReplacingOutput:
        return GraphConnectMessage::ReplaceOutput;
    case nodegraph::ConnectAction::MakeReplacingBoth:
        return GraphConnectMessage::ReplaceBoth;
    case nodegraph::ConnectAction::MakeWithConversion:
        return check.replacesInput ? GraphConnectMessage::ConversionReplacing
                                   : GraphConnectMessage::Conversion;
    case nodegraph::ConnectAction::Deny:
        break;
    }

    if (check.sameNode) {
        return GraphConnectMessage::SameNode;
    }

    return check.defaultCompatible ? GraphConnectMessage::Denied
                                   : GraphConnectMessage::Incompatible;
}

GraphConnectIcon ConnectMessageIcon(GraphConnectMessage message) noexcept {
    switch (message) {
    case GraphConnectMessage::Connect:
    case GraphConnectMessage::ReplaceInput:
    case GraphConnectMessage::ReplaceOutput:
    case GraphConnectMessage::ReplaceBoth:
    case GraphConnectMessage::Relink:
        return GraphConnectIcon::Allowed;
    case GraphConnectMessage::Conversion:
    case GraphConnectMessage::ConversionReplacing:
        return GraphConnectIcon::Conversion;
    case GraphConnectMessage::PlaceNode:
        return GraphConnectIcon::PlaceNode;
    case GraphConnectMessage::DomainReason:
    case GraphConnectMessage::SameNode:
    case GraphConnectMessage::Incompatible:
    case GraphConnectMessage::Denied:
    case GraphConnectMessage::SameDirection:
    case GraphConnectMessage::AlreadyConnected:
    case GraphConnectMessage::RerouteLoop:
    case GraphConnectMessage::EdgeLimit:
    case GraphConnectMessage::ConversionInvalid:
    case GraphConnectMessage::ConversionExists:
    case GraphConnectMessage::GraphFull:
    case GraphConnectMessage::RelinkMismatch:
    case GraphConnectMessage::RelinkBreaksOthers:
        break;
    }

    return GraphConnectIcon::Denied;
}

Text ConnectMessageText(GraphConnectMessage message) noexcept {
    switch (message) {
    case GraphConnectMessage::Connect:
        return Text(Loc("GraphView.ConnectFeedback.Connect", "Connect"));
    case GraphConnectMessage::ReplaceInput:
        return Text(
            Loc("GraphView.ConnectFeedback.ReplaceInput", "Replace existing input connections"));
    case GraphConnectMessage::ReplaceOutput:
        return Text(
            Loc("GraphView.ConnectFeedback.ReplaceOutput", "Replace existing output connections"));
    case GraphConnectMessage::ReplaceBoth:
        return Text(Loc("GraphView.ConnectFeedback.ReplaceBoth", "Replace existing connections"));
    case GraphConnectMessage::Conversion:
        return Text(
            Loc("GraphView.ConnectFeedback.Conversion", "Connect through a conversion node"));
    case GraphConnectMessage::ConversionReplacing:
        return Text(Loc("GraphView.ConnectFeedback.ConversionReplacing",
                        "Replace existing input connections through a conversion node"));
    case GraphConnectMessage::SameNode:
        return Text(Loc("GraphView.ConnectFeedback.SameNode", "Both pins are on the same node"));
    case GraphConnectMessage::Incompatible:
        return Text(Loc("GraphView.ConnectFeedback.Incompatible", "Pin types are not compatible"));
    case GraphConnectMessage::Denied:
        return Text(Loc("GraphView.ConnectFeedback.Denied", "Cannot connect these pins"));
    case GraphConnectMessage::SameDirection:
        return Text(
            Loc("GraphView.ConnectFeedback.SameDirection", "Directions are not compatible"));
    case GraphConnectMessage::AlreadyConnected:
        return Text(Loc("GraphView.ConnectFeedback.AlreadyConnected", "Already connected"));
    case GraphConnectMessage::RerouteLoop:
        return Text(Loc("GraphView.ConnectFeedback.RerouteLoop", "Would create a reroute loop"));
    case GraphConnectMessage::EdgeLimit:
        return Text(
            Loc("GraphView.ConnectFeedback.EdgeLimit", "The pin accepts no more connections"));
    case GraphConnectMessage::ConversionInvalid:
        return Text(Loc("GraphView.ConnectFeedback.ConversionInvalid",
                        "The conversion node type is not usable"));
    case GraphConnectMessage::ConversionExists:
        return Text(Loc("GraphView.ConnectFeedback.ConversionExists",
                        "The conversion node already exists in this document"));
    case GraphConnectMessage::GraphFull:
        return Text(Loc("GraphView.ConnectFeedback.GraphFull", "The graph is full"));
    case GraphConnectMessage::DomainReason:
        // 사유 문구는 줄이 쥔다(GraphConnectLine::text) — 열거값만으로는 근사 문구다.
        return Text(Loc("GraphView.ConnectFeedback.Denied", "Cannot connect these pins"));
    case GraphConnectMessage::Relink:
        return Text(Loc("GraphView.ConnectFeedback.Relink", "Move connection"));
    case GraphConnectMessage::RelinkMismatch:
        return Text(
            Loc("GraphView.ConnectFeedback.RelinkMismatch", "This connection cannot go there"));
    case GraphConnectMessage::RelinkBreaksOthers:
        return Text(
            Loc("GraphView.ConnectFeedback.RelinkBreaksOthers", "Would break another connection"));
    case GraphConnectMessage::PlaceNode:
        break;
    }

    return Text(Loc("GraphView.ConnectFeedback.PlaceNode", "Place a new node."));
}

Result<void> BuildConnectFeedback(Span<const nodegraph::ConnectCheck> checks, bool hasTarget,
                                  bool placeNode, const nodegraph::GraphSchema* schema,
                                  Array<GraphConnectLine>& out) noexcept {
    out.Clear();
    const auto push = [&out](GraphConnectMessage message, uint32 reasonCode,
                             Text&& text) noexcept -> Result<void> {
        for (const GraphConnectLine& existing : out) {
            if (existing.message == message && existing.reasonCode == reasonCode) {
                return Result<void>::Success();
            }
        }

        if (auto pushed = out.TryPushBack(GraphConnectLine{message, reasonCode, Move(text)});
            !pushed) {
            out.Clear();
            return pushed;
        }

        return Result<void>::Success();
    };

    if (!hasTarget) {
        return placeNode ? push(GraphConnectMessage::PlaceNode, 0,
                                ConnectMessageText(GraphConnectMessage::PlaceNode))
                         : Result<void>::Success();
    }

    for (const nodegraph::ConnectCheck& check : checks) {
        const Optional<GraphConnectMessage> message = ConnectMessageFor(check);
        if (!message) {
            continue;
        }

        // 도메인 거부 사유다(같은 노드는 기본 규칙 문구가 더 정확하다 — schema 판정 전 거부).
        if (schema != nullptr && check.block == nodegraph::ConnectBlock::None &&
            check.verdict.action == nodegraph::ConnectAction::Deny && !check.sameNode &&
            check.verdict.reasonCode != 0) {
            const StringView reason = schema->ConnectReasonMessage(check.verdict.reasonCode);
            if (!reason.IsEmpty()) {
                if (auto pushed = push(GraphConnectMessage::DomainReason, check.verdict.reasonCode,
                                       Text::FromValue(reason));
                    !pushed) {
                    return pushed;
                }

                continue;
            }
        }

        if (auto pushed = push(*message, 0, ConnectMessageText(*message)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
