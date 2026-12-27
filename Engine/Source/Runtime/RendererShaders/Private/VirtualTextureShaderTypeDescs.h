#pragma once

#include <RendererShaders/VirtualTextureShaderParameters.h>
#include <RendererShaders/VirtualTextureShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>
#include <Shared/RuntimeVirtualTexturePass.h>

// 가상 텍스처 엔진 셰이더 타입 desc다(Docs/Design/VirtualTexture 4.2절, 6.5절). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::virtual_texture {

inline constexpr char PageTableSource[] = "/Engine/Private/VirtualTexture/PageTableUpdate.rsf";

inline constexpr shader::ShaderParameterLayout PageTableLayouts[] = {
    shader::ShaderParameterLayoutOf<VirtualTexturePageTableParameters>(),
    shader::ShaderParameterLayoutOf<VirtualTexturePageTableConstants>()};

constexpr shader::ShaderTypeDesc MakePageTableType(shader::ShaderTypeName name,
                                                   uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, PageTableSource, name.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = PageTableLayouts;
    return desc;
}

inline constexpr shader::ShaderTypeDesc PageTableVertexDesc =
    MakePageTableType(VirtualTexturePageTableVertexType, shader::ShaderStageVertex);
inline constexpr shader::ShaderTypeDesc PageTablePixelDesc =
    MakePageTableType(VirtualTexturePageTablePixelType, shader::ShaderStagePixel);

// 셰이더 원문의 번호와 같은지 본다.
static_assert(static_cast<uint32>(RuntimeVirtualTexturePassOutput::BaseColor) ==
                      RUNTIME_VIRTUAL_TEXTURE_OUTPUT_BASE_COLOR &&
                  static_cast<uint32>(RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness) ==
                      RUNTIME_VIRTUAL_TEXTURE_OUTPUT_BASE_COLOR_NORMAL_ROUGHNESS &&
                  static_cast<uint32>(RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular) ==
                      RUNTIME_VIRTUAL_TEXTURE_OUTPUT_BASE_COLOR_NORMAL_SPECULAR &&
                  static_cast<uint32>(RuntimeVirtualTexturePassOutput::Mask4) ==
                      RUNTIME_VIRTUAL_TEXTURE_OUTPUT_MASK4 &&
                  static_cast<uint32>(RuntimeVirtualTexturePassOutput::WorldHeight) ==
                      RUNTIME_VIRTUAL_TEXTURE_OUTPUT_WORLD_HEIGHT &&
                  static_cast<uint32>(RuntimeVirtualTexturePassOutput::Displacement) ==
                      RUNTIME_VIRTUAL_TEXTURE_OUTPUT_DISPLACEMENT,
              "RuntimeVirtualTexturePassOutput matches Shared/RuntimeVirtualTexturePass.h");
static_assert(static_cast<uint32>(VirtualTextureContent::BaseColor) ==
                      VIRTUAL_TEXTURE_CONTENT_BASE_COLOR &&
                  static_cast<uint32>(VirtualTextureContent::Mask4) ==
                      VIRTUAL_TEXTURE_CONTENT_MASK4 &&
                  static_cast<uint32>(VirtualTextureContent::BaseColorNormalRoughness) ==
                      VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_ROUGHNESS &&
                  static_cast<uint32>(VirtualTextureContent::BaseColorNormalSpecular) ==
                      VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR &&
                  static_cast<uint32>(VirtualTextureContent::BaseColorNormalSpecularYCoCg) ==
                      VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_YCOCG &&
                  static_cast<uint32>(VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg) ==
                      VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_MASK_YCOCG &&
                  static_cast<uint32>(VirtualTextureContent::WorldHeight) ==
                      VIRTUAL_TEXTURE_CONTENT_WORLD_HEIGHT &&
                  static_cast<uint32>(VirtualTextureContent::Displacement) ==
                      VIRTUAL_TEXTURE_CONTENT_DISPLACEMENT,
              "VirtualTextureContent matches Shared/RuntimeVirtualTexturePass.h");

inline constexpr shader::ShaderPermutationDimension OutputDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(RuntimeVirtualTextureOutputDimension, 0,
                                                 RuntimeVirtualTexturePassOutputCount)};
inline constexpr shader::ShaderPermutationDimension CompressDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(VirtualTextureContentDimension, 0,
                                                 VirtualTextureContentCount),
    shader::ShaderPermutationDimension::Bool(VirtualTextureEtcDimension)};
inline constexpr shader::ShaderPermutationDimension PackDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(VirtualTextureContentDimension, 0,
                                                 VirtualTextureContentCount)};

inline constexpr shader::ShaderParameterLayout CompressLayouts[] = {
    shader::ShaderParameterLayoutOf<RuntimeVirtualTextureTargetParameters>(),
    shader::ShaderParameterLayoutOf<RuntimeVirtualTextureCompressParameters>()};
inline constexpr shader::ShaderParameterLayout PackLayouts[] = {
    shader::ShaderParameterLayoutOf<RuntimeVirtualTextureTargetParameters>(),
    shader::ShaderParameterLayoutOf<RuntimeVirtualTexturePackParameters>()};

// D3D에는 ETC2와 EAC 텍스처가 없다.
inline bool CompressShouldCompile(shader::VertexInputTypeId, uint32 permutationId,
                                  const shader::ShaderFormatFacts& format) noexcept {
    const bool hasEtc = format.backend != shader::ShaderBackend::D3D11 &&
                        format.backend != shader::ShaderBackend::D3D12;
    return permutationId % VirtualTextureContentCount !=
               static_cast<uint32>(VirtualTextureContent::WorldHeight) &&
           (hasEtc || permutationId < VirtualTextureContentCount);
}

inline bool PackShouldCompile(shader::VertexInputTypeId, uint32 permutationId,
                              const shader::ShaderFormatFacts&) noexcept {
    return RuntimeVirtualTextureNeedsPacking(static_cast<VirtualTextureContent>(permutationId));
}

// 페이지를 그리지 못하는 형식(6.3절)에는 이 CS도 없다.
constexpr shader::ShaderTypeDesc
MakePageCompute(shader::ShaderTypeName name, StringView source,
                Span<const shader::ShaderParameterLayout> layouts,
                Span<const shader::ShaderPermutationDimension> dimensions,
                shader::ShaderShouldCompileFunction filter) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.permutation.dimensions = dimensions;
    desc.shouldCompile = filter;
    desc.requiredFeatures = shader::ShaderFeaturePixelStorage;
    return desc;
}

inline constexpr shader::ShaderTypeDesc CompressComputeDesc = MakePageCompute(
    RuntimeVirtualTextureCompressComputeType,
    "/Engine/Private/VirtualTexture/RuntimeVirtualTextureCompress.rsf", CompressLayouts,
    CompressDimensions, &CompressShouldCompile);
inline constexpr shader::ShaderTypeDesc PackComputeDesc = MakePageCompute(
    RuntimeVirtualTexturePackComputeType,
    "/Engine/Private/VirtualTexture/RuntimeVirtualTexturePack.rsf", PackLayouts, PackDimensions,
    &PackShouldCompile);

} // namespace rocks::render::virtual_texture
