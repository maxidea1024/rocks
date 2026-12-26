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

// 거울 바닥의 position에서 되비친 방향 direction으로 보이는 것이다. 둘레의 방향이 다른 것을 보면
// Mixed다.
enum class PathMirrorView : rocks::uint8 {
    Sky,
    Object,
    Mixed
};

PathMirrorView PathMirroredOf(const rocks::Vec3d& position, const rocks::Vec3d& direction) noexcept;
// 그 방향의 거울(M_SsrMirror)의 반사율이다.
double PathMirrorReflectanceOf(const rocks::Vec3d& direction) noexcept;

void CheckPathMirrorWithoutBounces(const PathTracingSceneReadback& run,
                                   PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
