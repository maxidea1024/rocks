#include "GraphGallerySchema.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphSemantic.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

namespace {

constexpr nodegraph::PinTypeInfo GalleryPinTypeInfos[GraphGalleryPinTypeCount] = {
    {.name = "Float"}, {.name = "Vector"}, {.name = "Flow"}};
const nodegraph::PinTypeTable GalleryPinTypes{
    Span<const nodegraph::PinTypeInfo>(GalleryPinTypeInfos, GraphGalleryPinTypeCount)};

constexpr StringView GalleryFlowMismatchMessage = "Flow pins only connect to flow pins";
constexpr StringView GalleryValueRangeMessage = "The value is outside the 32-bit float range";

// 핀 값 Record(Vec4) 성분 필드 이름이다.
constexpr uint32 GalleryPinValueFieldCount = 4;
constexpr StringView GalleryPinValueFields[GalleryPinValueFieldCount] = {"x", "y", "z", "w"};

// 갤러리 핀 타입의 값 편집기 종류다.
nodegraph::GraphPinValueKind GalleryPinValueKind(nodegraph::PinTypeId type) noexcept {
    switch (type) {
    case GraphGalleryFloatType:
        return nodegraph::GraphPinValueKind::Float;
    case GraphGalleryVectorType:
        return nodegraph::GraphPinValueKind::Vector3;
    default:
        return nodegraph::GraphPinValueKind::None;
    }
}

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

Result<void>
GraphGallerySchema::DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                     nodegraph::GraphPinValueInfo& out) const noexcept {
    out.kind = GalleryPinValueKind(query.type);
    out.defaultValue.kind = out.kind;
    if (out.kind == nodegraph::GraphPinValueKind::Float && query.node != nullptr &&
        query.node->type == clampType && query.pin == maxPin) {
        out.defaultValue.components[0] = GraphGalleryClampMaxDefault;
    }

    return Result<void>::Success();
}

Result<void> GraphGallerySchema::DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                                Span<const uint8> record,
                                                nodegraph::GraphPinValue& out) const noexcept {
    const nodegraph::GraphPinValueKind kind = GalleryPinValueKind(query.type);
    if (kind == nodegraph::GraphPinValueKind::None || query.allocator == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto reader = nodegraph::NodePropertyReader::Open(*query.allocator, record,
                                                      GeneratedType<Vec4>::Schema());
    if (!reader) {
        return Result<void>::Failure(
            reader.Error() == ErrorCode::OutOfMemory ? reader.Error() : ErrorCode::CorruptData);
    }

    nodegraph::GraphPinValue value;
    value.kind = kind;
    const uint32 count = nodegraph::GraphPinValueComponentCount(kind);
    for (uint32 index = 0; index < count; ++index) {
        auto component = reader.Value().ReadFloat(GalleryPinValueFields[index], 0.0f);
        if (!component) {
            return Result<void>::Failure(component.Error() == ErrorCode::OutOfMemory
                                             ? component.Error()
                                             : ErrorCode::CorruptData);
        }

        if (!math::IsFinite(component.Value())) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        value.components[index] = static_cast<double>(component.Value());
    }

    out = value;
    return Result<void>::Success();
}

Result<void>
GraphGallerySchema::EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                   const nodegraph::GraphPinValue& value, Array<uint8>& out,
                                   nodegraph::GraphPinValueReject& reject) const noexcept {
    const nodegraph::GraphPinValueKind kind = GalleryPinValueKind(query.type);
    if (kind == nodegraph::GraphPinValueKind::None || value.kind != kind ||
        query.allocator == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double limit = static_cast<double>(NumericLimits<float>::Max());
    nodegraph::NodePropertyWriter writer(*query.allocator, GeneratedType<Vec4>::Schema());
    const uint32 count = nodegraph::GraphPinValueComponentCount(kind);
    for (uint32 index = 0; index < GalleryPinValueFieldCount; ++index) {
        const double component = index < count ? value.components[index] : 0.0;
        if (component > limit || component < -limit) {
            reject.reasonCode = GraphGalleryValueRangeReason;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto written =
                writer.WriteFloat(GalleryPinValueFields[index], static_cast<float>(component));
            !written) {
            return written;
        }
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    return out.TryAppend(bytes.Value().View());
}

StringView GraphGallerySchema::PinValueRejectMessage(uint32 reasonCode) const noexcept {
    return reasonCode == GraphGalleryValueRangeReason ? GalleryValueRangeMessage : StringView();
}

} // namespace rocks::editor
