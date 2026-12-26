#pragma once

#include <RenderBase/UtilityShaderTypes.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::render::testing {

// mip 생성 셰이더 둘에만 그 바인딩을 적는다(도우미가 이름으로 자리를 찾는다). RegistryShaderSet의
// 채우는 함수다:
//   RegistryShaderSet shaders(allocator, device, registry, &FillMipLayout);
inline bool FillMipLayout(const shader::ShaderTypeDesc& type,
                          shader::ShaderBindingLayout& layout) noexcept {
    const bool isCompute = type.nameHash == GenerateMipsComputeType.hash;
    if (!isCompute && type.nameHash != GenerateMipsPixelType.hash) {
        return true;
    }

    shader::ShaderBindingResource source;
    source.kind = shader::ShaderResourceKind::SampledTexture;
    source.name = MipSourceName;
    source.shape = shader::ShaderResourceShape::Texture2D;
    source.component = shader::ShaderComponentType::Float;
    shader::ShaderBindingResource second;
    if (isCompute) {
        second.kind = shader::ShaderResourceKind::StorageImage;
        second.name = MipTargetName;
        second.shape = shader::ShaderResourceShape::Texture2D;
        second.component = shader::ShaderComponentType::Float;
    } else {
        // cube 원본만 쓴다.
        second.kind = shader::ShaderResourceKind::Sampler;
        second.name = "MipSourceSampler";
    }

    return layout.resources.TryPushBack(source) && layout.resources.TryPushBack(second);
}

} // namespace rocks::render::testing
