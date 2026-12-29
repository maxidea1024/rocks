#include "ControlRigModuleNames.h"

#include "ControlRigFunctionNames.h"
#include "ControlRigModuleDraft.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRigModuleOrder.h>
#include <Core/Text/StringBuilder.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

Result<RigElementKey> WithModuleName(const RigElementKey& key, Name module, NamePool& names,
                                     Allocator& allocator) noexcept {
    using Named = Result<RigElementKey>;
    auto prefix = names.Acquire(module);
    if (!prefix) {
        return Named::Failure(prefix.Error());
    }

    auto lease = names.Acquire(key.name);
    if (!lease) {
        return Named::Failure(lease.Error());
    }

    const StringView text = lease.Value().View();
    const usize first = RigModuleNameOf(text).ByteCount();
    StringBuilder<> built(allocator);
    if (auto appended =
            built.TryAppendFormat("{}{}", prefix.Value().View(),
                                  StringView(text.Data() + first, text.ByteCount() - first));
        !appended) {
        return Named::Failure(appended.Error());
    }

    auto name = names.TryIntern(built.View());
    return name ? Named::Success(RigElementKey{key.kind, name.Value()})
                : Named::Failure(name.Error());
}

Result<Name> ChooseModuleName(const ControlRigModuleDraft& draft, StringView wanted) noexcept {
    NamePool& names = draft.Context().names;
    ControlRigUniqueNames taken(draft.GetAllocator());
    for (const ControlRigModuleDraftEntry& entry : draft.Entries()) {
        auto name = names.Acquire(entry.name);
        if (!name) {
            return Result<Name>::Failure(name.Error());
        }

        if (auto added = taken.Add(name.Value().View()); !added) {
            return Result<Name>::Failure(added.Error());
        }
    }

    StringBuilder<> chosen(draft.GetAllocator());
    auto made = taken.Choose(wanted, "Module", chosen);
    return made ? names.TryIntern(chosen.View()) : Result<Name>::Failure(made.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
