#pragma once

#include <ShaderCore/ShaderType.h>

// 거친 굴절 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 53.10절 FU10). 원문은
// /Engine/Private/Distortion/, 파라미터 구조체는
// RendererShaders/RoughRefractionShaderParameters.h다. 누적은 머티리얼 타입 DistortionPixel이 한다.
//
// 사용 예:
//   auto entry =
//       set.FindEntry(render::RoughRefractionFilterComputeType.hash, shader::NoVertexInputType);
namespace rocks::render {

// 장면 색과 카메라 거리를 배경 밉 0에 옮기는 CS다.
ROCKS_SHADER_TYPE_NAME(RoughRefractionCopyComputeType, "RoughRefractionCopyCompute");

// 배경 밉 하나를 만드는 CS다: 표본 하나면 윗밉을 반으로 줄이고, 여섯이면 한 축으로 흐린다.
ROCKS_SHADER_TYPE_NAME(RoughRefractionFilterComputeType, "RoughRefractionFilterCompute");

// 흐린 배경으로 장면 색을 다시 쓰는 PS다(FullscreenTriangleVertex와 짝): 기본, 분리 반투명
// 합성(1표본만), 표본별(퍼뮤테이션 MSAA_SAMPLE_COUNT).
ROCKS_SHADER_TYPE_NAME(RoughRefractionApplyPixelType, "RoughRefractionApplyPixel");
ROCKS_SHADER_TYPE_NAME(RoughRefractionApplyCompositePixelType,
                       "RoughRefractionApplyCompositePixel");
ROCKS_SHADER_TYPE_NAME(RoughRefractionApplyMsaaPixelType, "RoughRefractionApplyMsaaPixel");

} // namespace rocks::render
