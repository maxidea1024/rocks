#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 볼륨 라이트맵 텍스처를 쓰는 CS의 상수와 자원이다(Docs/Design/Renderer 30.6.10절 RS7e4). 셰이더
// 원문은 /Engine/Private/StaticLighting/이다. 채우는 쪽은 Renderer/VolumeLightmapGpu다.
//
// ambient 대상은 형식마다 하나씩 있고, 퍼뮤테이션(VolumeLightmapAmbientFormat)이 고른 것만 채운다.
namespace rocks::render {

// 벽돌 올리기 CS의 자원이다(엔진 타입 VolumeLightmapUploadCompute): 벽돌마다의 자리, 이어진 texel,
// 쓸 텍스처다.
ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapUpload")
struct alignas(16) VolumeLightmapUploadParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> volumeLightmapUploadSlots;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> volumeLightmapUploadTexels;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        volumeLightmapStackTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        volumeLightmapAmbientTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        volumeLightmapAmbientHalfTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapUploadRoot", RootConstants)
struct alignas(16) VolumeLightmapUploadConstants {
    // 벽돌 수, 테두리를 더한 벽돌 한 변, 가로와 세로의 벽돌 수다.
    shader::ShaderUint4 uploadBricks;
    // 층 하나의 깊이와 0 셋이다.
    shader::ShaderUint4 uploadLayer;
};

// 텍스처를 늘릴 때 벽돌을 옮기는 CS의 자원이다(엔진 타입 VolumeLightmapCopyCompute).
ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapCopy")
struct alignas(16) VolumeLightmapCopyParameters {
    GraphTextureParameter<shader::ShaderTexture3D<>> volumeLightmapPreviousStack;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumeLightmapPreviousAmbient;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        volumeLightmapStackTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        volumeLightmapAmbientTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        volumeLightmapAmbientHalfTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapCopyRoot", RootConstants)
struct alignas(16) VolumeLightmapCopyConstants {
    // 옮길 자리 수, 테두리를 더한 벽돌 한 변, 새 텍스처의 가로와 세로 벽돌 수다.
    shader::ShaderUint4 copyBricks;
    // 새 텍스처와 옛 텍스처의 층 깊이, 옛 텍스처의 가로와 세로 벽돌 수다.
    shader::ShaderUint4 copyLayers;
};

// 합친 색인을 쓰는 CS의 자원이다(엔진 타입 VolumeLightmapIndirectionCompute).
ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapIndirection")
struct alignas(16) VolumeLightmapIndirectionParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> volumeLightmapIndirectionCells;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        volumeLightmapStackTarget;
};

ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapIndirectionRoot", RootConstants)
struct alignas(16) VolumeLightmapIndirectionConstants {
    // 입력의 칸 수, 쌓은 텍스처의 가로와 세로, 색인 구역의 첫 z다.
    shader::ShaderUint4 indirectionRegion;
    // 입력이 (칸 번호, 값) 쌍이면 1이고 색인 전체면 0이다. 나머지는 0이다.
    shader::ShaderUint4 indirectionInput;
};

// 볼륨 라이트맵 표본 구의 자원이다(엔진 타입 VolumeLightmapSamplesVertex·Pixel — Docs/Design/Ignis
// 14.19.5절): 벽돌 목록(벽돌마다 낱말 둘 — Renderer/VolumeLightmapSamples.h
// VolumeLightmapSampleBrick), 볼륨 행 float4 12칸(GPU Scene의 볼륨 행과 같은 값), 층을 쌓은
// 텍스처, ambient.
ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapSamples")
struct alignas(16) VolumeLightmapSamplesParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> volumeLightmapSampleBricks;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> volumeLightmapConstants;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumeLightmapStack;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumeLightmapAmbient;
};

ROCKS_SHADER_PARAMETERS(Name = "VolumeLightmapSamplesRoot", RootConstants)
struct alignas(16) VolumeLightmapSamplesConstants {
    // (반지름 배율, 화면의 최소 크기, 0, 0)이다(VolumeLightmapSampleSettings).
    shader::ShaderFloat4 volumeLightmapSampleScales;
};

} // namespace rocks::render
