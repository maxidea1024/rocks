#include "TerrainAttributeBlend.h"

namespace rocks::terrain_material {

bool HasAttribute(Span<const material::MaterialAttributeEntry> entries, Guid id) noexcept {
    for (const material::MaterialAttributeEntry& entry : entries) {
        if (entry.id == id) {
            return true;
        }
    }

    return false;
}

Result<void> CollectAttributes(Span<const material::MaterialAttributeEntry> entries,
                               Array<Guid>& out) noexcept {
    for (const material::MaterialAttributeEntry& entry : entries) {
        bool known = false;
        for (const Guid& id : out) {
            known = known || id == entry.id;
        }

        if (known) {
            continue;
        }

        if (auto added = out.TryPushBack(entry.id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::terrain_material
