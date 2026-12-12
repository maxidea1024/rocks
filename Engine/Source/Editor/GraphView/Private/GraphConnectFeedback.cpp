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
        return GraphConnectMessage::Conversion;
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
        return GraphConnectIcon::Allowed;
    case GraphConnectMessage::Conversion:
        return GraphConnectIcon::Conversion;
    case GraphConnectMessage::PlaceNode:
        return GraphConnectIcon::PlaceNode;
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
    case GraphConnectMessage::PlaceNode:
        break;
    }

    return Text(Loc("GraphView.ConnectFeedback.PlaceNode", "Place a new node."));
}

Result<void> BuildConnectFeedback(Span<const nodegraph::ConnectCheck> checks, bool hasTarget,
                                  bool dropHandler, Array<GraphConnectMessage>& out) noexcept {
    out.Clear();
    if (!hasTarget) {
        if (!dropHandler) {
            return Result<void>::Success();
        }

        if (auto pushed = out.TryPushBack(GraphConnectMessage::PlaceNode); !pushed) {
            out.Clear();
            return pushed;
        }

        return Result<void>::Success();
    }

    for (const nodegraph::ConnectCheck& check : checks) {
        const Optional<GraphConnectMessage> message = ConnectMessageFor(check);
        if (!message) {
            continue;
        }

        bool seen = false;
        for (const GraphConnectMessage existing : out) {
            if (existing == *message) {
                seen = true;
                break;
            }
        }

        if (seen) {
            continue;
        }

        if (auto pushed = out.TryPushBack(*message); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
