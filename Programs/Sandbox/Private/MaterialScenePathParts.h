#pragma once

#include <RenderData/PostPathTracingSettings.h>

#include "MaterialScenePathTracing.h"

// 장면 PA의 빛의 몫(Docs/Design/RayScene 11.2절)이다. 확산이나 반사만 본 직접광, 튕긴 빛이 없는 방,
// 튕긴 빛만 있는 방은 CPU 답에서 그 몫만 구해 견준다. 반사로 튕긴 빛을 끈 거울 바닥은 하늘과 해만
// 비추고 물체는 검게 비춘다.
namespace sandbox {

rocks::render::PostPathTracingParts PathPartsOf(PathTracingSceneContent content) noexcept;
// 튕긴 광선이 만난 자체발광을 더하는가다.
bool PathPartsKeepBouncedEmission(PathTracingSceneContent content) noexcept;

void CheckPathMirrorWithoutBounces(const PathTracingSceneReadback& run,
                                   PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
