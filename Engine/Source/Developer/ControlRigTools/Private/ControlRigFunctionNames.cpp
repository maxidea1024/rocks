#include "ControlRigFunctionNames.h"

#include <ControlRigTools/ControlRigFunctionEntry.h>
#include <Core/Move.h>
#include <NodeGraph/UniqueNodeName.h>

namespace rocks {

Result<void> ControlRigUniqueNames::Add(StringView name) noexcept {
    String added(names_.GetAllocator());
    auto assigned = added.TryAssign(name);
    return assigned ? names_.TryPushBack(Move(added)) : Move(assigned);
}

Result<void> ControlRigUniqueNames::AddFunctions(const nodegraph::GraphDocument& document,
                                                 const ControlRigCatalog& catalog,
                                                 Guid except) noexcept {
    Array<ControlRigFunctionEntry> functions(names_.GetAllocator());
    if (auto collected = CollectControlRigFunctions(document, catalog, functions); !collected) {
        return collected;
    }

    for (const ControlRigFunctionEntry& each : functions) {
        if (each.nodes.graph->id == except) {
            continue;
        }

        if (auto added = Add(each.name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigUniqueNames::Choose(StringView name, StringView fallback,
                                           StringBuilder<>& out) noexcept {
    auto made = nodegraph::MakeUniqueNodeName(names_.View(), name.IsEmpty() ? fallback : name, out);
    return made ? Add(out.View()) : Move(made);
}

} // namespace rocks
