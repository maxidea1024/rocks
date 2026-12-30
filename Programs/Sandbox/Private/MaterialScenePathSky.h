#pragma once

#include "MaterialScenePathTracing.h"

// 장면 PA의 하늘을 광원처럼 고르기(Docs/Design/RayScene 11.1절)다. 천정에 밝은 네모가 있는 하늘
// 아래에 바닥 하나를 둔다. 하늘의 테이블을 쓰면 표본 64개로도 잡음이 거의 없고, 끄면 잡음이 크지만
// 평균은 같다.
namespace sandbox {

void CheckPathSunnySky(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                       PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
