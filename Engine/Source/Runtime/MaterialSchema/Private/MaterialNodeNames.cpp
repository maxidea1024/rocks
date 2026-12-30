#include "MaterialNodeNames.h"

#include <Core/Move.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialReroute.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::material {

namespace {

constexpr MaterialNodeNameGroup NameGroups[] = {
    {"name", {MaterialRerouteDeclarationNodeTypeName, {}}, false},
    {"inputName", {MaterialFunctionInputNodeTypeName, {}}, true},
    {"outputName", {MaterialFunctionOutputNodeTypeName, MaterialLayerOutputNodeTypeName}, true},
};

} // namespace

Span<const MaterialNodeNameGroup> MaterialNodeNameGroups() noexcept {
    return NameGroups;
}

const MaterialNodeNameGroup* FindMaterialNodeNameGroup(StringView type) noexcept {
    for (const MaterialNodeNameGroup& group : NameGroups) {
        if (group.Contains(type)) {
            return &group;
        }
    }

    return nullptr;
}

StringView DefaultMaterialNodeName(const MaterialNodeDefinition& definition,
                                   StringView field) noexcept {
    for (const MaterialPropertyTextDefault& entry : definition.textDefaults) {
        if (entry.field == field) {
            return entry.text;
        }
    }

    return {};
}

Result<void> CollectMaterialNodeNames(const nodegraph::GraphReadView& view,
                                      const MaterialNodeCatalog& catalog,
                                      const MaterialNodeNameGroup& group, Guid skipped,
                                      Allocator& allocator, Array<String>& names) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const MaterialNodeDefinition* definition = catalog.Find(node.type);
            if (definition == nullptr || !group.Contains(definition->type) ||
                (skipped != Guid{} && node.id == skipped)) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(), definition->propertiesSchema());
            auto name = reader ? reader.Value().ReadText(group.field)
                               : Result<StringView>::Failure(reader.Error());
            if (!name) {
                if (name.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(name.Error());
                }

                continue;
            }

            String copied(allocator);
            Result<void> kept = copied.TryAssign(name.Value());
            if (kept) {
                kept = names.TryPushBack(Move(copied));
            }

            if (!kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material
