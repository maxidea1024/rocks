#pragma once

#include <Renderer/RenderLightTable.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

// 장면 상수 slot `Scene`의 값이다(Docs/Design/Renderer 21.7·53.6절). 머티리얼의 대기 광원 노드와 주
// 방향 광원 노드가 읽는 값을 광원 테이블에서 만든다.
//
// - 대기 광원 0·1: 방향, 지면 조도(대기가 없으면 색), 우주 조도(색)다. 광원이 없으면 조도 0에 방향
// (0,
//   0, 1)이고, 0번은 대표 directional이 있으면 그 방향이다(UE ClearAtmosphereLightData).
// - 주 방향 광원: 대표 directional(RenderLightTable::FirstDirectionalLight)의 조명 색과 방향이다.
//   없으면 0과 (0, 0, 1)이다.
//
// 예: const SceneConstants constants = ComputeSceneConstants(scene.Lights(),
// gpuScene.InstanceCount());
ROCKS_RENDERER_API SceneConstants ComputeSceneConstants(const RenderLightTable& lights,
                                                        uint32 instanceCount) noexcept;

} // namespace rocks::render
