#pragma once

#include "ParameterLayoutFill.h"

#include <RenderBase/UtilityShaderTypes.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::render::testing {

// 셰이더 타입의 파라미터 표에 더해, 표에 없는 유틸리티 셰이더(mip 생성, 쓰기 자원 clear, 간접 인자
// 초기화)의 자원까지 바인딩 layout에 적는다. 이 셰이더를 쓰는 도우미는 이름으로 slot을 찾고 상수
// 크기를 layout에서 얻는다. 조합마다 다른 자원 모양은 가리지 않고 모두 2D 텍스처로 적는다.
// RegistryShaderSet의 채우는 함수다:
//   RegistryShaderSet shaders(allocator, device, registry, &FillUtilityLayout);
inline bool FillUtilityLayout(const shader::ShaderTypeDesc& type,
                              shader::ShaderBindingLayout& layout) noexcept {
    if (!FillParameterLayout(type, layout)) {
        return false;
    }

    shader::ShaderBindingResource target;
    target.kind = shader::ShaderResourceKind::StorageImage;
    target.shape = shader::ShaderResourceShape::Texture2D;
    target.component = shader::ShaderComponentType::Float;
    if (type.nameHash == ClearWritableComputeType.hash) {
        target.name = ClearTargetName;
        return static_cast<bool>(layout.resources.TryPushBack(target));
    }

    if (type.nameHash == InitializeDispatchArgumentsComputeType.hash) {
        target.kind = shader::ShaderResourceKind::StorageBufferReadWrite;
        target.shape = shader::ShaderResourceShape::RawBuffer;
        target.component = shader::ShaderComponentType::None;
        target.name = DispatchArgumentsTargetName;
        return static_cast<bool>(layout.resources.TryPushBack(target));
    }

    const bool isCompute = type.nameHash == GenerateMipsComputeType.hash;
    if (!isCompute && type.nameHash != GenerateMipsPixelType.hash) {
        return true;
    }

    shader::ShaderBindingResource source;
    source.kind = shader::ShaderResourceKind::SampledTexture;
    source.name = MipSourceName;
    source.shape = shader::ShaderResourceShape::Texture2D;
    source.component = shader::ShaderComponentType::Float;
    target.name = MipTargetName;
    // cube 원본만 쓴다.
    shader::ShaderBindingResource sampler;
    sampler.kind = shader::ShaderResourceKind::Sampler;
    sampler.name = "MipSourceSampler";
    return layout.resources.TryPushBack(source) &&
           layout.resources.TryPushBack(isCompute ? target : sampler);
}

} // namespace rocks::render::testing
