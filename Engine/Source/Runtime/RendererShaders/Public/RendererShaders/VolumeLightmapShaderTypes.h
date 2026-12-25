#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// 볼륨 라이트맵 텍스처를 쓰는 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 30.6.10절 RS7e4).
// 원문은 /Engine/Private/StaticLighting/, 파라미터 구조체는
// RendererShaders/VolumeLightmapShaderParameters.h다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::VolumeLightmapUploadComputeType.hash,
//                              shader::NoVertexInputType,
//                              static_cast<uint32>(render::VolumeLightmapAmbientFormat::Rgba16f));
namespace rocks::render {

// ambient 텍스처의 형식이고 퍼뮤테이션 VOLUME_LIGHTMAP_AMBIENT_FORMAT의 값이다. storage 텍스처의
// 형식은 셰이더를 컴파일할 때 정해진다.
enum class VolumeLightmapAmbientFormat : uint8 {
    // GLES는 storage 텍스처로 쓰지 못해 컴파일하지 않는다.
    R11g11b10f = 0,
    Rgba16f = 1
};

inline constexpr uint32 VolumeLightmapAmbientFormatCount = 2;

// 벽돌의 texel을 두 텍스처에 쓰는 CS와, 텍스처를 늘릴 때 벽돌을 새 배치로 옮기는 CS다. ambient
// 형식마다 하나다.
ROCKS_SHADER_TYPE_NAME(VolumeLightmapUploadComputeType, "VolumeLightmapUploadCompute");
ROCKS_SHADER_TYPE_NAME(VolumeLightmapCopyComputeType, "VolumeLightmapCopyCompute");

// 합친 색인을 쌓은 텍스처의 색인 구역에 쓰는 CS다.
ROCKS_SHADER_TYPE_NAME(VolumeLightmapIndirectionComputeType, "VolumeLightmapIndirectionCompute");

// 볼륨 라이트맵 표본 구(Docs/Design/Ignis 14.19.5절)의 VS와 PS다. 개발 전용이고 파라미터는
// View·VolumeLightmapSamples·root 상수 VolumeLightmapSamplesRoot다.
ROCKS_SHADER_TYPE_NAME(VolumeLightmapSamplesVertexType, "VolumeLightmapSamplesVertex");
ROCKS_SHADER_TYPE_NAME(VolumeLightmapSamplesPixelType, "VolumeLightmapSamplesPixel");

// 색인 CS의 묶음 하나의 스레드 수다.
inline constexpr uint32 VolumeLightmapIndirectionGroupSize = 64;

} // namespace rocks::render
