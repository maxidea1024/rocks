#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <RenderData/RenderInstanceMatrix.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.h>

// 인스턴스 값을 렌더러에 보낼 배열로 바꾸는 함수다(Docs/Design/EngineRuntime 43.12절 값 테이블).
// InstancedRenderChanges와 InstancedStaticMeshInstances가 같이 쓴다.
namespace rocks::instanced_render {

// local 변환을 float 행 벡터 행렬의 열 셋으로 바꾼다.
render::RenderInstanceMatrix ToMatrix(const Transform& transform) noexcept;

// 번호 first부터의 random을 out에 채운다(번호 i의 값은 UE FRandomStream(seed)의 i번째
// GetFraction이다).
void FillRandoms(int32 seed, uint32 first, Span<float> out) noexcept;

// 번호 하나의 random이다(O(log 번호)).
float RandomAt(int32 seed, uint32 index) noexcept;

} // namespace rocks::instanced_render
