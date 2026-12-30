#include "BakeCloudRoots.h"

#include <MaterialCompiler/MaterialIrModule.h>

namespace rocks::bake_cloud_roots {

namespace {

using bake_material::BakeCloudOutputs;
using bake_material::BakeCloudRoots;
using material::IrEntry;
using material::IrResult;
using material::IrValueId;

struct SurfaceRoot {
    StringView slot;
    IrValueId BakeCloudRoots::* root;
    uint8 components;
};

constexpr SurfaceRoot SurfaceRoots[] = {
    {"SubsurfaceColor", &BakeCloudRoots::extinction, 3},
    {"BaseColor", &BakeCloudRoots::albedo, 3},
    {"Emissive", &BakeCloudRoots::emissive, 3},
    {"AmbientOcclusion", &BakeCloudRoots::ambientOcclusion, 1},
};

constexpr StringView OutputSlots[BakeCloudOutputs] = {
    "VolumetricAdvancedMaterialOutput0", "VolumetricAdvancedMaterialOutput1",
    "VolumetricAdvancedMaterialOutput2", "VolumetricAdvancedMaterialOutput3",
    "VolumetricAdvancedMaterialOutput4", "VolumetricAdvancedMaterialOutput5",
    "VolumetricAdvancedMaterialOutput6"};
constexpr uint8 OutputComponents = 4;

// result가 채우는 칸이다. 뿌리가 아니면 null이다.
IrValueId* RootOf(BakeCloudRoots& roots, const IrResult& result, uint8& components) noexcept {
    if (result.entry == IrEntry::Surface) {
        for (const SurfaceRoot& item : SurfaceRoots) {
            if (result.slot == item.slot) {
                components = item.components;
                return &(roots.*item.root);
            }
        }
    }

    if (result.entry == IrEntry::CustomOutput) {
        for (uint32 output = 0; output < BakeCloudOutputs; ++output) {
            if (result.slot == OutputSlots[output]) {
                components = OutputComponents;
                return &roots.outputs[output];
            }
        }
    }

    return nullptr;
}

} // namespace

} // namespace rocks::bake_cloud_roots

namespace rocks::bake_material {

bool IsBakeCloudResult(const material::IrResult& result) noexcept {
    BakeCloudRoots roots;
    uint8 components = 0;
    return bake_cloud_roots::RootOf(roots, result, components) != nullptr;
}

Result<BakeCloudRoots> FindBakeCloudRoots(const material::IrModule& module) noexcept {
    BakeCloudRoots roots;
    for (const material::IrResult& result : module.Results()) {
        uint8 components = 0;
        material::IrValueId* root = bake_cloud_roots::RootOf(roots, result, components);
        if (root == nullptr) {
            continue;
        }

        if (result.value >= module.Values().Size() ||
            module.Values()[result.value].type != material::IrFloat(components)) {
            return Result<BakeCloudRoots>::Failure(ErrorCode::InvalidArgument);
        }

        *root = result.value;
    }

    return Result<BakeCloudRoots>::Success(roots);
}

} // namespace rocks::bake_material
