#include <ControlRigTools/ControlRigNodeFactory.h>

#include <Core/Move.h>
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

} // namespace rocks
