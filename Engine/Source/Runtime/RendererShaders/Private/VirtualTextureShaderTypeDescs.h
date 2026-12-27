#pragma once

#include <RendererShaders/VirtualTextureShaderParameters.h>
#include <RendererShaders/VirtualTextureShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 가상 텍스처 엔진 셰이더 타입 desc다(Docs/Design/VirtualTexture 4.2절). RendererShaderTypes.cpp만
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

} // namespace rocks::render::virtual_texture
