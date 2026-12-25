#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialParameterGroups.h"

#include "MaterialParameterList.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <GraphView/GraphSessionModel.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace {

constexpr StringView ParameterGroupField = "group";

} // namespace

MaterialParameterGroups::MaterialParameterGroups(
    Allocator& allocator, SharedPtr<GraphSessionModel> model,
    const material::MaterialNodeCatalog& catalog) noexcept
    : allocator_(allocator), model_(Move(model)), catalog_(catalog) {
}

MaterialParameterGroups::~MaterialParameterGroups() noexcept = default;

bool MaterialParameterGroups::Offers(const Guid& field) const noexcept {
    for (const Span<const material::MaterialNodeDefinition> group :
         material::BuiltinMaterialNodeGroups()) {
        for (const material::MaterialNodeDefinition& definition : group) {
            if (definition.parameterValue == nullptr || definition.propertiesSchema == nullptr) {
                continue;
            }

            for (const FieldSchema& candidate : definition.propertiesSchema().fields) {
                if (candidate.id == field) {
                    return StringView(candidate.name.Data(), candidate.name.Size()) ==
                           ParameterGroupField;
                }
            }
        }
    }

    return false;
}

Result<void> MaterialParameterGroups::List(const Guid&, Array<String>& out) const noexcept {
    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    Array<MaterialParameterEntry> entries(allocator_);
    if (auto listed = CollectMaterialParameters(allocator_, read.Value().View(), catalog_, entries);
        !listed) {
        return listed;
    }

    for (MaterialParameterEntry& entry : entries) {
        bool isListed = entry.group.IsEmpty();
        for (usize index = 0; index < out.Size() && !isListed; ++index) {
            isListed = nodegraph::CompareNameText(out[index].View(), entry.group.View()) == 0;
        }

        if (isListed) {
            continue;
        }

        if (auto added = out.TryPushBack(Move(entry.group)); !added) {
            return added;
        }
    }

    algo::Sort(out.View(), [](const String& left, const String& right) noexcept {
        return nodegraph::CompareNameText(left.View(), right.View()) < 0;
    });
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
