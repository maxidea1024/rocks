#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// meshoptimizer 호출에 공통으로 쓰는 것이다(Docs/Design/Polyte 2.1절).
namespace rocks::mesh_reduction {

// 라이브러리의 할당 함수를 엔진 힙으로 바꾼다. 라이브러리를 부르기 전에 부른다. 여러 스레드가 함께
// 불러도 한 번만 바꾼다.
void EnsureMeshOptimizerRuntime() noexcept;

// 함수 안에서만 쓰는 임시 배열의 할당기다. 프로세스가 끝날 때까지 산다.
Allocator& ReductionAllocator() noexcept;

// 라이브러리가 받는 float 셋 배열이다.
inline const float* PositionData(Span<const Vec3> positions) noexcept {
    static_assert(sizeof(Vec3) == sizeof(float) * 3);
    return positions.IsEmpty() ? nullptr : &positions[0].x;
}

// 정점과 삼각형 목록이 라이브러리에 넘길 수 있는 값인지다: index 수가 3의 배수, index가 정점 수보다
// 작음, 위치가 유한함.
bool ValidMeshInput(Span<const Vec3> positions, Span<const uint32> indices) noexcept;

} // namespace rocks::mesh_reduction
