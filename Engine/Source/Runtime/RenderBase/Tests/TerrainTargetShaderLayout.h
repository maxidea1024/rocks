#pragma once

#include <RenderBase/UtilityShaderTypes.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::render::testing {

// 지형을 render target에 그리는 셰이더 둘에만 그 바인딩을 적는다(RegistryShaderSet의 채우는
// 함수 — MipShaderLayout.h와 같다).
inline bool FillTerrainTargetLayout(const shader::ShaderTypeDesc& type,
                                    shader::ShaderBindingLayout& layout) noexcept {
    uint32 count = 0;
    if (type.nameHash == TerrainTargetHeightPixelType.hash) {
        count = 1;
    } else if (type.nameHash == TerrainTargetWeightPixelType.hash) {
        count = TerrainTargetSourceCount;
    }

    for (uint32 index = 0; index < count; ++index) {
        shader::ShaderBindingResource source;
        source.kind = shader::ShaderResourceKind::SampledTexture;
        source.name = TerrainTargetSourceNames[index];
        source.shape = shader::ShaderResourceShape::Texture2D;
        source.component = shader::ShaderComponentType::Float;
        source.slot = static_cast<uint16>(index);
        if (!layout.resources.TryPushBack(source)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::render::testing
