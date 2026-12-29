#pragma once

#include <Core/Containers/Span.h>
#include <RenderData/RenderLightDesc.h>

#include "MaterialScenePathTranslucency.h"

// 장면 PA에서 국소 광원이 비추는 안개(Docs/Design/RayScene 13.10절)와 볼륨 조명을 받는 반투명 판
// (13.11절)이다. 안개는 MaterialScenePathFog.h의 것이고, 점광원과 스폿이 그 안에 있다. 광원에
// 가까운 광선은 산란할 자리를 밀도로만 고르면 잡음이 크므로, 광선 위에서 광원을 고르는지가 그림에
// 보인다.
namespace sandbox {

bool PathSceneHasFogLights(PathTracingSceneContent content) noexcept;
bool PathSceneHasVolumeLitPlates(PathTracingSceneContent content) noexcept;

rocks::Span<const PathTranslucencyBox> PathVolumeLitBoxes() noexcept;
// 위의 내용 가운데 하나여야 한다. 광원은 둘씩이다.
rocks::render::RenderLightDesc PathVolumeLitLight(PathTracingSceneContent content,
                                                  rocks::uint32 light) noexcept;

void CheckPathFogLights(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                        PathTracingSceneCheckFn check) noexcept;
void CheckPathVolumeLitPlates(const PathTracingSceneReadback& run,
                              PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
