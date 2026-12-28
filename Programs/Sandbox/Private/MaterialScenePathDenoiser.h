#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Renderer/PathTracingDenoiser.h>

#include "MaterialScenePathTracing.h"

// 장면 PA의 잡음 제거(Docs/Design/RayScene 11.5절)다. 바닥이 거울인 방에 시험용 잡음 제거기를
// 넣는다. 그것은 안내 그림 하나를 그대로 결과로 내므로, 불렀는가와 안내 그림의 값을 화면에서 함께
// 본다.
namespace sandbox {

bool PathSceneIsDenoised(PathTracingSceneContent content) noexcept;

// calls는 불릴 때마다 는다. 만든 것보다 오래 산다.
rocks::Result<rocks::UniquePtr<rocks::render::PathTracingDenoiser>>
MakePathSceneDenoiser(rocks::Allocator& allocator, PathTracingSceneContent content,
                      rocks::uint32& calls) noexcept;

void CheckPathDenoised(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                       PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
