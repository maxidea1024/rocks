#include "MaterialNodeNames.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialFunctionPinName.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraph/UniqueNodeName.h>

namespace rocks::material {

StringView MaterialFunctionPinNameField(StringView type) noexcept {
    const MaterialNodeNameGroup* group = FindMaterialNodeNameGroup(type);
    return group != nullptr && group->hasId ? group->field : StringView();
}

Result<void> MakeMaterialFunctionPinName(const nodegraph::GraphReadView& view,
                                         const MaterialNodeCatalog& catalog, StringView type,
                                         StringView base, Guid node, Span<const String> taken,
                                         Allocator& allocator, StringBuilder<>& out) noexcept {
    const MaterialNodeNameGroup* group = FindMaterialNodeNameGroup(type);
    const auto name = view.Registry().Names().TryFind(type);
    const MaterialNodeDefinition* definition = name ? catalog.Find(name.Value()) : nullptr;
    if (group == nullptr || !group->hasId || definition == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> names(allocator);
    if (auto collected = CollectMaterialNodeNames(view, catalog, *group, node, allocator, names);
        !collected) {
        return collected;
    }

    for (const String& other : taken) {
        String copied(allocator);
        Result<void> kept = copied.TryAssign(other.View());
        if (kept) {
            kept = names.TryPushBack(Move(copied));
        }

        if (!kept) {
            return kept;
        }
    }

    return nodegraph::MakeUniqueNodeName(
        names.View(), base.IsEmpty() ? DefaultMaterialNodeName(*definition, group->field) : base,
        out);
}

} // namespace rocks::material
