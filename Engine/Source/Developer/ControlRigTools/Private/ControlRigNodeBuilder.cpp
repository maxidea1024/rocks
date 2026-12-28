#include "ControlRigNodeBuilder.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

Result<nodegraph::GraphNode> MakeControlRigNode(const ControlRigCatalog& catalog, StringView key,
                                                Guid id, Span<const uint8> properties,
                                                Allocator& allocator) noexcept {
    using Made = Result<nodegraph::GraphNode>;
    const ControlRigCatalogNode* const type = catalog.Find(catalog.FindName(key));
    if (type == nullptr) {
        return Made::Failure(ErrorCode::NotFound);
    }

    nodegraph::GraphNode node(allocator);
    node.id = id;
    node.type = type->type;
    node.typeSchemaVersion = type->Version();
    const RigPropertiesSchemaFn schema = type->Properties();
    if (!properties.IsEmpty()) {
        if (auto copied = node.properties.bytes.TryAppend(properties); !copied) {
            return Made::Failure(copied.Error());
        }
    } else if (schema != nullptr) {
        auto bytes = nodegraph::NodePropertyWriter(allocator, schema()).Finish();
        if (!bytes) {
            return Made::Failure(bytes.Error());
        }

        node.properties.bytes = Move(bytes.Value());
    }

    return Made::Success(Move(node));
}

Result<void> AddControlRigPinValue(nodegraph::GraphNode& node, Name pin,
                                   Span<const uint8> value) noexcept {
    nodegraph::PinValueEntry entry(node.inputDefaults.GetAllocator());
    entry.pin = pin;
    auto copied = entry.value.bytes.TryAppend(value);
    return copied ? node.inputDefaults.TryPushBack(Move(entry)) : Move(copied);
}

Result<Guid> ControlRigNodeBuilder::Add(StringView key, Vec2 position,
                                        Span<const uint8> properties) noexcept {
    auto id = ids_.Next();
    if (!id) {
        return id;
    }

    auto node = MakeControlRigNode(catalog_, key, id.Value(), properties, scratch_);
    if (!node) {
        return Result<Guid>::Failure(node.Error());
    }

    nodegraph::NodeLayout layout(scratch_);
    layout.node = id.Value();
    layout.position = position;
    auto added = out_.AddNode(graph_, node.Value(), layout);
    return added ? Move(id) : Result<Guid>::Failure(added.Error());
}

Result<void> ControlRigNodeBuilder::Connect(Guid from, StringView fromPin, Guid to,
                                            StringView toPin) noexcept {
    auto output = catalog_.Names().TryIntern(fromPin);
    auto input = catalog_.Names().TryIntern(toPin);
    if (!output || !input) {
        return Result<void>::Failure(!output ? output.Error() : input.Error());
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = output.Value();
    edge.toNode = to;
    edge.toPin = input.Value();
    return out_.Connect(graph_, edge);
}

} // namespace rocks
