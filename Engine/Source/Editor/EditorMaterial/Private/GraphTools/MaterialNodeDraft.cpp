#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeDraft.h"

#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

Result<void> MakeMaterialNodeDraft(const MaterialGraphEditContext& context, StringView type,
                                   Vec2 position, MaterialNodeDraft& out) noexcept {
    const nodegraph::NodeTypeRegistry& registry = context.view.Registry();
    const Name domain = context.view.Document().domain;
    const auto name = registry.Names().TryFind(type);
    const nodegraph::RegisteredNodeType* registered =
        name ? registry.FindNodeType(domain, name.Value()) : nullptr;
    const nodegraph::GraphSchema* schema = registry.FindSchema(domain);
    if (registered == nullptr || schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto id = context.ids.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    const nodegraph::NodeTypeDescriptor& descriptor = registered->descriptor;
    out.definition = context.catalog.Find(descriptor.type);
    out.node.id = id.Value();
    out.node.type = descriptor.type;
    out.node.typeSchemaVersion = descriptor.schemaVersion;
    out.layout.node = id.Value();
    out.layout.position = position;
    out.layout.collapsed = !descriptor.bodyExpanded;
    if (descriptor.propertiesStruct == Guid{}) {
        return Result<void>::Success();
    }

    return schema->WriteNewNodeProperties(context.view, descriptor, &context.ids, context.allocator,
                                          out.node.properties.bytes);
}

const nodegraph::GraphNode* FindMaterialNode(const MaterialGraphEditContext& context,
                                             Guid node) noexcept {
    const nodegraph::Graph* graph = context.view.FindGraph(context.graph);
    return graph != nullptr ? context.view.FindNode(*graph, node) : nullptr;
}

const material::MaterialNodeDefinition*
FindMaterialNodeDefinition(const MaterialGraphEditContext& context, Guid node) noexcept {
    const nodegraph::GraphNode* found = FindMaterialNode(context, node);
    return found != nullptr ? context.catalog.Find(found->type) : nullptr;
}

Vec2 MaterialNodePosition(const MaterialGraphEditContext& context, Guid node) noexcept {
    const nodegraph::NodeLayout* layout =
        nodegraph::FindNodeLayout(context.layout, context.graph, node);
    return layout != nullptr ? layout->position : Vec2{};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
