#pragma once

#include "MaterialScenePathTracing.h"

// 장면 PA의 적응 표본(Docs/Design/RayScene 11.4절)이다. 쉰 픽셀은 이력을 그대로 옮기므로, 여덟째
// 표본의 그림과 다 쌓은 그림의 byte가 같으면 쉰 것이다.
namespace sandbox {

bool PathSceneIsAdaptive(PathTracingSceneContent content) noexcept;
// 이 내용의 오차 문턱이다. AdaptiveStopped의 것은 모든 픽셀이 최소 표본 수에서 쉴 만큼 크다.
float PathAdaptiveThreshold(PathTracingSceneContent content) noexcept;

// 쉰 픽셀과 이어 쏜 픽셀의 수를 본다.
void CheckPathAdaptive(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                       PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
