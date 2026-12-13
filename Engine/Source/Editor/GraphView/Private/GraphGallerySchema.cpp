#include "GraphGallerySchema.h"

#include <Core/Math/MathUtility.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphSemantic.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

namespace {

constexpr nodegraph::PinTypeInfo GalleryPinTypeInfos[GraphGalleryPinTypeCount] = {
    {.name = "Float"}, {.name = "Vector"}, {.name = "Flow"}};
const nodegraph::PinTypeTable GalleryPinTypes{
    Span<const nodegraph::PinTypeInfo>(GalleryPinTypeInfos, GraphGalleryPinTypeCount)};

constexpr StringView GalleryFlowMismatchMessage = "Flow pins only connect to flow pins";

} // namespace

const nodegraph::PinTypeTable& GraphGallerySchema::PinTypes() const noexcept {
    return GalleryPinTypes;
}

Result<void>
GraphGallerySchema::NormalizeSemanticNode(const nodegraph::GraphNode& node,
                                          nodegraph::SemanticNodeWriter& writer) const noexcept {
    return writer.WriteNode(node);
}

nodegraph::ConnectVerdict
GraphGallerySchema::CanConnect(const nodegraph::GraphReadView& view,
                               const nodegraph::ConnectQuery& query) const noexcept {
    nodegraph::ConnectVerdict verdict = GraphSchema::CanConnect(view, query);
    if (verdict.action == nodegraph::ConnectAction::Deny && query.fromPin != nullptr &&
        query.toPin != nullptr &&
        (query.fromPin->type == GraphGalleryFlowType) !=
            (query.toPin->type == GraphGalleryFlowType)) {
        verdict.reasonCode = GraphGalleryFlowMismatchReason;
    }

    return verdict;
}

Result<void> GraphGallerySchema::CollectMenuActions(const nodegraph::GraphMenuQuery& query,
                                                    nodegraph::GraphMenuSink& sink) const noexcept {
    if (!query.fromPins.IsEmpty()) {
        return Result<void>::Success();
    }

    nodegraph::GraphMenuAction macro;
    macro.displayName = "Constant Clamp";
    macro.category = "Macros";
    macro.keywords = "macro pair limit";
    macro.tooltip = "Adds a Constant wired into a Clamp.";
    macro.action = GraphGalleryConstantClampAction;
    return sink.Add(macro);
}

Result<void>
GraphGallerySchema::BuildMenuActionCommands(const nodegraph::GraphMenuQuery& query, uint32 action,
                                            nodegraph::GraphIdSource& ids,
                                            nodegraph::GraphCommandList& out) const noexcept {
    if (action != GraphGalleryConstantClampAction) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto constantId = ids.Next();
    if (!constantId) {
        return Result<void>::Failure(constantId.Error());
    }

    auto clampId = ids.Next();
    if (!clampId) {
        return Result<void>::Failure(clampId.Error());
    }

    Allocator& allocator = out.GetAllocator();
    const Vec2 origin{math::GridSnap(query.position.x, nodegraph::GraphActionSnap),
                      math::GridSnap(query.position.y, nodegraph::GraphActionSnap)};
    nodegraph::GraphNode constant(allocator);
    constant.id = constantId.Value();
    constant.type = constantType;
    constant.typeSchemaVersion = GraphGalleryTypeSchemaVersion;
    nodegraph::NodeLayout constantLayout(allocator);
    constantLayout.position = origin;
    if (auto added = out.AddNode(query.graph, constant, constantLayout); !added) {
        return added;
    }

    nodegraph::GraphNode clamp(allocator);
    clamp.id = clampId.Value();
    clamp.type = clampType;
    clamp.typeSchemaVersion = GraphGalleryTypeSchemaVersion;
    nodegraph::NodeLayout clampLayout(allocator);
    clampLayout.position = {origin.x + GraphGalleryMacroNodeGap, origin.y};
    if (auto added = out.AddNode(query.graph, clamp, clampLayout); !added) {
        return added;
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = constant.id;
    edge.fromPin = valuePin;
    edge.toNode = clamp.id;
    edge.toPin = inPin;
    return out.Connect(query.graph, edge);
}

StringView GraphGallerySchema::ConnectReasonMessage(uint32 reasonCode) const noexcept {
    return reasonCode == GraphGalleryFlowMismatchReason ? GalleryFlowMismatchMessage : StringView();
}

} // namespace rocks::editor
