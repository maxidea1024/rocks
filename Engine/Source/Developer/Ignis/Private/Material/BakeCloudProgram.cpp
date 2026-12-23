#include "BakeCloudProgram.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <Renderer/VolumetricCloud.h>

namespace rocks::bake_material {

Result<void> LinkBakeCloudProgram(BakeCloudProgram& program,
                                  render::VolumetricCloudTraceInput& input) noexcept {
    const material::IrModule& module = *program.module;
    auto roots = FindBakeCloudRoots(module);
    if (!roots) {
        return Result<void>::Failure(roots.Error());
    }

    // 정의가 없으면 0이다(셰이더의 defined 검사).
    const auto define = [&module](StringView name) noexcept {
        for (const material::IrDefine& item : module.Defines()) {
            if (item.name == name) {
                return item.value;
            }
        }

        return uint32{0};
    };

    program.roots = roots.Value();
    program.advanced = define("MATERIAL_VOLUMETRIC_ADVANCED") != 0;
    program.hasConservativeDensity =
        define("MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY") != 0;
    if (program.advanced || program.hasConservativeDensity) {
        for (const material::IrValueId output : program.roots.outputs) {
            if (output == material::NoIrValue) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    input.advanced = program.advanced;
    input.octaveCount = define("MATERIAL_VOLUMETRIC_ADVANCED_MULTISCATTERING_OCTAVE_COUNT");
    input.perSamplePhase = define("MATERIAL_VOLUMETRIC_ADVANCED_PHASE_PERSAMPLE") != 0;
    input.overridesAmbientOcclusion =
        define("MATERIAL_VOLUMETRIC_ADVANCED_OVERRIDE_AMBIENT_OCCLUSION") != 0;
    input.clampsMultiScattering =
        define("MATERIAL_VOLUMETRIC_ADVANCED_CLAMP_MULTISCATTERING_CONTRIBUTION") != 0;
    input.hasConservativeDensity = program.hasConservativeDensity;
    input.groundContribution = define("MATERIAL_VOLUMETRIC_ADVANCED_GROUND_CONTRIBUTION") != 0;
    input.lightTransmittance = define("MATERIAL_VOLUMETRIC_ADVANCED_RAYMARCH_VOLUME_SHADOW") != 0
                                   ? render::VolumetricCloudLightTransmittance::RayMarch
                                   : render::VolumetricCloudLightTransmittance::ShadowMap;
    return Result<void>::Success();
}

} // namespace rocks::bake_material
