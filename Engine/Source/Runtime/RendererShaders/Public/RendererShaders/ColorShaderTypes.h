#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// 톤 매핑 LUT와 색 보정 가시화의 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 51.8절 PP5). 원문은
// /Engine/Private/PostProcess/Color/, 파라미터 구조체는 RendererShaders/ColorShaderParameters.h다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::CombineLutComputeType.hash, shader::NoVertexInputType);
namespace rocks::render {

// 흰색 균형·색 보정·톤 매핑을 3D LUT 하나로 만드는 CS다. tone map PS가 읽는다.
ROCKS_SHADER_TYPE_NAME(CombineLutComputeType, "CombineLutCompute");

// ACES 1.3·2.0 출력 변환을 3D LUT로 만드는 CS다. CombineLutCompute가 읽는다.
ROCKS_SHADER_TYPE_NAME(AcesOutputLut1ComputeType, "AcesOutputLut1Compute");
ROCKS_SHADER_TYPE_NAME(AcesOutputLut2ComputeType, "AcesOutputLut2Compute");

// 색 보정 가시화(51.8.7절 PP5b)의 칸 세기와 그리기 CS다.
ROCKS_SHADER_TYPE_NAME(VisualizeColorGradingBinComputeType, "VisualizeColorGradingBinCompute");
ROCKS_SHADER_TYPE_NAME(VisualizeColorGradingDrawComputeType, "VisualizeColorGradingDrawCompute");

} // namespace rocks::render
