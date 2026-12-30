#pragma once

#include <Core/Result.h>
#include <Renderer/RadiaProbeGpu.h>

// 카드가 하나도 없는 Radia 장면이다(Docs/Design/RayScene 9.2.2절). surface cache 없이 광선만 쏘는
// view가 같은 셰이더를 쓰게 한다. 렌더 lane에서만 부른다.
namespace rocks::render {

class RenderGraph;

// inputs의 scene, surface, lighting, feedback을 채운다. 거리장은 채우지 않으므로 거리장을 추적하는
// pass에는 넘기지 못한다. 오류: 그래프 자원 만들기 실패.
Result<void> FillEmptyRadiaScene(RenderGraph& graph, RadiaProbeInputs& inputs) noexcept;

} // namespace rocks::render
