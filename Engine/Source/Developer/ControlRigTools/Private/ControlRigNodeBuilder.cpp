#include "ControlRigNodeBuilder.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

Result<Guid> ControlRigNodeBuilder::Add(StringView key, Vec2 position,
                                        Span<const uint8> properties) noexcept {
    const ControlRigCatalogNode* type = catalog_.Find(catalog_.FindName(key));
    if (type == nullptr) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    auto id = ids_.Next();
    if (!id) {
        return id;
    }

    nodegraph::GraphNode node(scratch_);
    node.id = id.Value();
    node.type = type->type;
    node.typeSchemaVersion = type->Version();
    const RigPropertiesSchemaFn schema = type->Properties();
    if (!properties.IsEmpty()) {
        if (auto copied = node.properties.bytes.TryAppend(properties); !copied) {
            return Result<Guid>::Failure(copied.Error());
        }
    } else if (schema != nullptr) {
        auto bytes = nodegraph::NodePropertyWriter(scratch_, schema()).Finish();
        if (!bytes) {
            return Result<Guid>::Failure(bytes.Error());
        }

        node.properties.bytes = Move(bytes.Value());
    }

    nodegraph::NodeLayout layout(scratch_);
    layout.node = node.id;
    layout.position = position;
    auto added = out_.AddNode(graph_, node, layout);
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
