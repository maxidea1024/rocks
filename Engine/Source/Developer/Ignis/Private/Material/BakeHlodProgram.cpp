#include "BakeHlodProgram.h"

#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialScan.h"
#include "BakeSupplyInstance.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RenderData/MaterialEnums.h>

namespace rocks::bake_material {

bool BakeHlodProgram::CanShare(const BakeSupplyInstance& a,
                               const BakeSupplyInstance& b) const noexcept {
    if (scan->transform.HasValue()) {
        return false;
    }

    for (usize index = 0; index < material::MaxCustomPrimitiveDataFloats; ++index) {
        const bool isRead = ((scan->customPrimitiveData >> index) & 1u) != 0;
        if (isRead &&
            EvalBits(a.customPrimitiveData[index]) != EvalBits(b.customPrimitiveData[index])) {
            return false;
        }
    }

    return true;
}

Result<void> LinkBakeHlodProgram(BakeHlodProgram& program,
                                 const material::MaterialTraitsDesc& traits) noexcept {
    auto roots = FindBakeHlodRoots(*program.module, traits);
    if (!roots) {
        return Result<void>::Failure(roots.Error());
    }

    program.roots = roots.Value();
    program.options.signedNormal = traits.tangentSpaceNormal;
    program.opacityClip = traits.opacityMaskClipValue;
    program.isTwoSided = traits.twoSided;
    program.isUnlit =
        program.module->ShadingModels() == 1u << static_cast<uint32>(ShadingModel::Unlit);
    return Result<void>::Success();
}

} // namespace rocks::bake_material
