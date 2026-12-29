#include "ControlRigNodeBuilder.h"

#include <ControlRigTools/ControlRigNodeFactory.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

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
