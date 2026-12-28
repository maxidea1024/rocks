#include "GraphPinValueRead.h"

#include <Core/Math/MathUtility.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

// 해석한 값을 보일 수 있는지다(유한 성분, Enum은 서술 항목에 있는 값 — 아니면 망가진 값).
bool PinValueReadable(const nodegraph::GraphPinValue& value,
                      const nodegraph::GraphPinValueInfo& info) noexcept {
    const uint32 count = nodegraph::GraphPinValueComponentCount(value.kind);
    for (uint32 index = 0; index < count; ++index) {
        if (!math::IsFinite(value.components[index])) {
            return false;
        }
    }

    if (value.kind != nodegraph::GraphPinValueKind::Enum) {
        return true;
    }

    for (const nodegraph::GraphPinEnumEntry& entry : info.enumEntries) {
        if (entry.value == value.enumValue) {
            return true;
        }
    }

    return false;
}

} // namespace

const nodegraph::PropertyRecord* FindStoredGraphPinValue(const nodegraph::GraphNode& node,
                                                         Name pin) noexcept {
    const nodegraph::PinValueEntry* entry = nodegraph::FindInputDefault(node, pin);
    return entry != nullptr ? &entry->value : nullptr;
}

Result<void> FillGraphPinValue(const GraphPinValueSource& source,
                               const nodegraph::GraphSchema& schema, Allocator& allocator,
                               const nodegraph::PinDescriptor* descriptor, Name key,
                               nodegraph::PinTypeId type, const nodegraph::PropertyRecord* stored,
                               bool editable, GraphNodePinValue& out) noexcept {
    nodegraph::GraphPinValueQuery query;
    query.view = &source.view;
    query.graph = source.graph;
    query.node = &source.node;
    query.pin = key;
    query.descriptor = descriptor;
    query.type = type;
    query.allocator = &allocator;

    nodegraph::GraphPinValueInfo info;
    if (auto described = schema.DescribePinValue(query, info); !described) {
        if (described.Error() == ErrorCode::OutOfMemory) {
            return described;
        }

        out.error = described.Error();
        return Result<void>::Success();
    }

    if (info.kind == nodegraph::GraphPinValueKind::None) {
        return Result<void>::Success();
    }

    nodegraph::GraphPinValue value = info.defaultValue;
    if (stored != nullptr) {
        nodegraph::GraphPinValue decoded;
        decoded.kind = info.kind;
        auto read = schema.DecodePinValue(query, stored->bytes.View(), decoded);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (read && decoded.kind == info.kind && PinValueReadable(decoded, info)) {
            value = decoded;
        } else {
            out.corrupt = true;
            out.error = read ? ErrorCode::CorruptData : read.Error();
        }
    }

    // 글은 Text가 쥔다(Decode의 StringView는 저장 byte를 빌린다 — 이 호출 동안만 유효).
    if (info.kind == nodegraph::GraphPinValueKind::Text) {
        out.text = Text::FromValue(value.text);
    }

    value.text = StringView();
    out.info = info;
    out.value = value;
    out.stored = stored != nullptr;
    out.editable = editable;
    return Result<void>::Success();
}

Result<void> ReadGraphPinValue(Allocator& allocator, const nodegraph::GraphReadView& view,
                               const GraphPinValuePlace& place, bool readOnly,
                               GraphPinValueShown& out) noexcept {
    out = GraphPinValueShown{};
    const nodegraph::Graph* const graph = view.FindGraph(place.graph);
    const nodegraph::GraphNode* const node =
        graph != nullptr ? view.FindNode(*graph, place.node) : nullptr;
    const nodegraph::GraphSchema* const schema = view.Registry().FindSchema(view.Document().domain);
    if (node == nullptr || schema == nullptr) {
        return Result<void>::Success();
    }

    nodegraph::PinList pins(allocator);
    if (auto collected = view.CollectPins(*graph, *node, pins); !collected) {
        // 읽지 못하는 노드는 캔버스가 알린다. 여기서는 핀이 없는 것과 같다.
        return collected.Error() == ErrorCode::OutOfMemory ? Move(collected)
                                                           : Result<void>::Success();
    }

    const nodegraph::PinDescriptor* const pin = pins.Find(place.pin);
    if (pin == nullptr || !ShowsGraphPinValue(*pin)) {
        return Result<void>::Success();
    }

    for (const nodegraph::GraphEdge& edge : view.EdgesInto(*graph, node->id)) {
        out.isConnected = out.isConnected || edge.toPin == place.pin;
    }

    const bool editable = pin->valuePolicy == nodegraph::PinValuePolicy::Editable && !readOnly;
    return FillGraphPinValue({view, graph->id, *node}, *schema, allocator, pin, pin->key, pin->type,
                             FindStoredGraphPinValue(*node, pin->key), editable, out.value);
}

} // namespace rocks::editor
