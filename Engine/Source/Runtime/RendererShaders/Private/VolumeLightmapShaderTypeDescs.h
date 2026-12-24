#pragma once

#include <RendererShaders/VolumeLightmapShaderParameters.h>
#include <RendererShaders/VolumeLightmapShaderParameters.shaderparams.h>
#include <RendererShaders/VolumeLightmapShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 볼륨 라이트맵 엔진 셰이더 타입 desc다(Docs/Design/Renderer 30.6.10절 RS7e4).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더
// 시스템 SSD2).
namespace rocks::render::volume_lightmap {

inline constexpr char UploadSource[] = "/Engine/Private/StaticLighting/VolumeLightmapUpload.rsf";
inline constexpr char CopySource[] = "/Engine/Private/StaticLighting/VolumeLightmapCopy.rsf";
inline constexpr char IndirectionSource[] =
    "/Engine/Private/StaticLighting/VolumeLightmapIndirection.rsf";

inline constexpr shader::ShaderParameterLayout UploadLayouts[] = {
    shader::ShaderParameterLayoutOf<VolumeLightmapUploadParameters>(),
    shader::ShaderParameterLayoutOf<VolumeLightmapUploadConstants>()};
inline constexpr shader::ShaderParameterLayout CopyLayouts[] = {
    shader::ShaderParameterLayoutOf<VolumeLightmapCopyParameters>(),
    shader::ShaderParameterLayoutOf<VolumeLightmapCopyConstants>()};
inline constexpr shader::ShaderParameterLayout IndirectionLayouts[] = {
    shader::ShaderParameterLayoutOf<VolumeLightmapIndirectionParameters>(),
    shader::ShaderParameterLayoutOf<VolumeLightmapIndirectionConstants>()};

// VolumeLightmapAmbientFormat 순서다.
inline constexpr StringView AmbientFormatNames[] = {"R11g11b10f", "Rgba16f"};
static_assert(sizeof(AmbientFormatNames) / sizeof(AmbientFormatNames[0]) ==
                  VolumeLightmapAmbientFormatCount,
              "AmbientFormatNames must list every VolumeLightmapAmbientFormat");
inline constexpr shader::ShaderPermutationDimension AmbientDimensions[] = {
    shader::ShaderPermutationDimension::Enum("VOLUME_LIGHTMAP_AMBIENT_FORMAT", AmbientFormatNames)};

// GLES는 r11g11b10f storage 텍스처를 받지 않는다(형식 정의의 unsupportedImageFormats).
constexpr bool ShouldCompileAmbient(shader::VertexInputTypeId, uint32 permutation,
                                    const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL ||
           permutation == static_cast<uint32>(VolumeLightmapAmbientFormat::Rgba16f);
}

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = layouts;
    return desc;
}

constexpr shader::ShaderTypeDesc
MakeAmbientType(shader::ShaderTypeName name, StringView source,
                Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = MakeType(name, source, layouts);
    desc.permutation.dimensions = AmbientDimensions;
    desc.shouldCompile = &ShouldCompileAmbient;
    return desc;
}

inline constexpr shader::ShaderTypeDesc UploadComputeDesc =
    MakeAmbientType(VolumeLightmapUploadComputeType, UploadSource, UploadLayouts);
inline constexpr shader::ShaderTypeDesc CopyComputeDesc =
    MakeAmbientType(VolumeLightmapCopyComputeType, CopySource, CopyLayouts);
inline constexpr shader::ShaderTypeDesc IndirectionComputeDesc =
    MakeType(VolumeLightmapIndirectionComputeType, IndirectionSource, IndirectionLayouts);

} // namespace rocks::render::volume_lightmap
