#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::render::testing {

namespace parameter_layout_fill_detail {

// 셰이더에 묶이는 자원 멤버가 바인딩 layout의 어느 종류인가다.
inline shader::ShaderResourceKind
BoundKindOf(const shader::ShaderParameterResource& resource) noexcept {
    const bool write = resource.kind == shader::ShaderParameterResourceKind::GraphTextureUav ||
                       resource.kind == shader::ShaderParameterResourceKind::GraphBufferUav;
    if (resource.component != shader::ShaderComponentType::None) {
        return write ? shader::ShaderResourceKind::StorageImage
                     : shader::ShaderResourceKind::SampledTexture;
    }

    return write ? shader::ShaderResourceKind::StorageBufferReadWrite
                 : shader::ShaderResourceKind::StorageBufferRead;
}

inline bool AddParameterResource(const shader::ShaderParameterLayout& table,
                                 const shader::ShaderParameterResource& resource,
                                 shader::ShaderResourceKind kind, uint16 slot,
                                 shader::ShaderBindingLayout& layout) noexcept {
    shader::ShaderBindingResource bound;
    bound.kind = kind;
    bound.slot = slot;
    bound.structId = table.structId;
    bound.memberOffset = resource.offset;
    if (kind == shader::ShaderResourceKind::Sampler) {
        bound.name = resource.samplerName;
    } else {
        bound.name = resource.name;
        bound.samplerSource = resource.samplerName.IsEmpty() ? shader::ShaderSamplerSource::None
                                                             : shader::ShaderSamplerSource::Own;
        bound.shape = resource.shape;
        bound.component = resource.component;
        bound.structureStride = resource.structureStride;
    }

    return static_cast<bool>(layout.resources.TryPushBack(bound));
}

} // namespace parameter_layout_fill_detail

// 셰이더 타입의 파라미터 표에 있는 상수와 자원을 모두 바인딩 layout에 더한다(RegistryShaderSet::
// LayoutFill). 실제 컴파일은 쓰지 않는 자원을 빼지만 여기서는 모두 있다. 이름이나 구조체로 자원을
// 찾는 렌더러 pass를 셰이더 컴파일 없이 여는 시험에 쓴다. 표에 없는 자원(머티리얼 텍스처, 공유
// 샘플러)은 없다.
//
// 사용 예:
//   testing::RegistryShaderSet shaders(allocator, device, registry, testing::FillParameterLayout);
inline bool FillParameterLayout(const shader::ShaderTypeDesc& type,
                                shader::ShaderBindingLayout& layout) noexcept {
    for (uint32 value = 0; value < shader::ShaderResourceKindCount; ++value) {
        const auto kind = static_cast<shader::ShaderResourceKind>(value);
        uint16 slot = 0;
        for (const shader::ShaderParameterLayout& table : type.parameterLayouts) {
            if (kind == shader::ShaderResourceKind::ConstantBuffer) {
                if (table.rootConstants) {
                    layout.rootConstantBytes = table.totalBytes;
                    layout.rootConstantStructId = table.structId;
                } else if (table.totalBytes != 0) {
                    shader::ShaderBindingResource bound;
                    bound.slot = slot++;
                    bound.name = table.name;
                    bound.constantBufferBytes = table.totalBytes;
                    bound.structId = table.structId;
                    if (!layout.resources.TryPushBack(bound)) {
                        return false;
                    }
                }

                continue;
            }

            for (const shader::ShaderParameterResource& resource : table.resources) {
                if (!shader::IsShaderBoundResource(resource.kind)) {
                    continue;
                }

                const bool wanted =
                    kind == shader::ShaderResourceKind::Sampler
                        ? !resource.samplerName.IsEmpty()
                        : parameter_layout_fill_detail::BoundKindOf(resource) == kind;
                if (wanted && !parameter_layout_fill_detail::AddParameterResource(
                                  table, resource, kind, slot++, layout)) {
                    return false;
                }
            }
        }
    }

    return true;
}

} // namespace rocks::render::testing
