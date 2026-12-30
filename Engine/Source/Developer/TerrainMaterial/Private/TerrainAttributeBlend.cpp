#include "TerrainAttributeBlend.h"

#include <MaterialSchema/MaterialAttributeTable.h>

namespace rocks::terrain_material {

namespace {

Result<void> AddAttributeOnce(Guid id, Array<Guid>& out) noexcept {
    for (const Guid& known : out) {
        if (known == id) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(id);
}

bool AcceptsConstant(const material::MaterialAttributeDefinition& definition) noexcept {
    return definition.customOutput.IsEmpty() &&
           definition.type != material::MaterialPinType::ShadingModel &&
           definition.type != material::MaterialPinType::Surface &&
           definition.type != material::MaterialPinType::MaterialAttributes;
}

} // namespace

Result<void> CollectAttributes(Span<const material::MaterialAttributeEntry> entries,
                               Array<Guid>& out) noexcept {
    for (const material::MaterialAttributeEntry& entry : entries) {
        if (auto added = AddAttributeOnce(entry.id, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectConstantAttributes(Array<Guid>& out) noexcept {
    for (const material::MaterialAttributeDefinition& definition :
         material::BuiltinMaterialAttributes()) {
        if (!AcceptsConstant(definition)) {
            continue;
        }

        if (auto added = AddAttributeOnce(definition.id, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::terrain_material
