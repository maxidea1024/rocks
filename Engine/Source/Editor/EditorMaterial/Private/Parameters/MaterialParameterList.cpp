#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialParameterList.h"

#include <Core/Move.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

Result<void> CollectMaterialParameters(Allocator& allocator, const nodegraph::GraphReadView& view,
                                       const material::MaterialNodeCatalog& catalog,
                                       Array<MaterialParameterEntry>& out) noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const material::MaterialNodeDefinition* definition = catalog.Find(node.type);
            if (definition == nullptr || definition->parameterValue == nullptr ||
                definition->propertiesSchema == nullptr) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(), definition->propertiesSchema());
            material::MaterialParameterMetadata metadata;
            Result<bool> read = reader ? definition->parameterValue(reader.Value(), metadata)
                                       : Result<bool>::Failure(reader.Error());
            if (!read) {
                if (read.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(read.Error());
                }

                continue;
            }

            if (!read.Value()) {
                continue;
            }

            MaterialParameterEntry entry(allocator);
            entry.place = {.graph = graph.id, .node = node.id};
            entry.definition = definition;
            entry.type = metadata.type;
            entry.parameterId = metadata.parameterId;
            entry.sortPriority = metadata.sortPriority;
            entry.primitiveDataIndex = metadata.primitiveDataIndex;
            Result<void> added = entry.name.TryAssign(metadata.name);
            if (added) {
                added = entry.group.TryAssign(metadata.group);
            }

            if (added) {
                added = out.TryPushBack(Move(entry));
            }

            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool SameMaterialParameterName(StringView left, StringView right) noexcept {
    return !left.IsEmpty() && nodegraph::CompareNameText(left, right) == 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
