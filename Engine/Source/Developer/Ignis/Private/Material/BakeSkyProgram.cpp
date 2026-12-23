#include "BakeSkyProgram.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RenderData/MaterialEnums.h>

namespace rocks::bake_material {

bool IsBakeSkyMaterial(const material::MaterialTraitsDesc& traits,
                       const material::IrModule& module) noexcept {
    const bool isOpaque =
        traits.blendMode == BlendMode::Opaque || traits.blendMode == BlendMode::Masked;
    return traits.isSky && traits.domain == MaterialDomain::Surface && isOpaque &&
           module.ShadingModels() == 1u << static_cast<uint32>(ShadingModel::Unlit);
}

void LinkBakeSkyProgram(BakeSkyProgram& program,
                        const material::MaterialTraitsDesc& traits) noexcept {
    constexpr StringView EmissiveSlot = "Emissive";
    program.emissive = material::NoIrValue;
    for (const material::IrResult& result : program.module->Results()) {
        if (result.entry == material::IrEntry::Surface && result.slot == EmissiveSlot) {
            program.emissive = result.value;
        }
    }

    program.options.signedNormal = traits.tangentSpaceNormal;
    program.isTwoSided = traits.twoSided;
}

} // namespace rocks::bake_material
