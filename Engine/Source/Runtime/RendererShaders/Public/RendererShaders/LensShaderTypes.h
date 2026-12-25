#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// 렌즈·필름 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 51.7절 PP4). 원문은
// /Engine/Private/PostProcess/Lens/, 파라미터 구조체는 RendererShaders/LensShaderParameters.h다.
// 모든 형식에서 컴파일한다. tone map 안의 효과는 PostTonemapPixel이 한다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::FilmGrainReduceComputeType.hash, shader::NoVertexInputType);
namespace rocks::render {

// film grain 텍스처의 8 × 8 texel을 더하는 CS다. 1 × 1이 될 때까지 되풀이하면 텍스처의 합이다.
ROCKS_SHADER_TYPE_NAME(FilmGrainReduceComputeType, "FilmGrainReduceCompute");

// lens flare의 밝은 texel마다 보케 모양 사각형을 그리는 VS·PS다.
ROCKS_SHADER_TYPE_NAME(LensFlareBlurVertexType, "LensFlareBlurVertex");
ROCKS_SHADER_TYPE_NAME(LensFlareBlurPixelType, "LensFlareBlurPixel");

// 흐린 그림으로 상 여덟 개를 만들어 bloom에 더하는 CS다.
ROCKS_SHADER_TYPE_NAME(LensFlareCompositeComputeType, "LensFlareCompositeCompute");

// 렌즈 왜곡이다: LUT를 만드는 CS, 다 그린 화면을 옮기는 PS(FullscreenTriangleVertex와 짝), hit
// proxy를 같은 자리로 옮기는 CS다.
ROCKS_SHADER_TYPE_NAME(LensDistortionLutComputeType, "LensDistortionLutCompute");
ROCKS_SHADER_TYPE_NAME(LensDistortionPixelType, "LensDistortionPixel");
ROCKS_SHADER_TYPE_NAME(HitProxyDistortComputeType, "HitProxyDistortCompute");

// 장면 크기의 선형 색을 곧은 화면과 왜곡한 화면 사이에서 옮기는 CS다(54.8절 TS5c).
ROCKS_SHADER_TYPE_NAME(LensWarpComputeType, "LensWarpCompute");

} // namespace rocks::render
