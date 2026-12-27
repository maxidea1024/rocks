#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Navigation/NavMesh.h>

#include <DetourStatus.h>

// navmesh 질의가 함께 쓰는 입력 다루기와 로그다(Docs/Design/Navigation 3.1·3.6절).
namespace rocks::navigation {

class NavDetourFilter;
struct NavQueryContext;

// 질의 범위(월드 반 크기)다: 인자가 없으면 agent 기본 범위, 높이에 수직 보정을 더한다(3.1절 — UE
// GetModifiedQueryExtent).
Vec3d ModifiedQueryExtent(const NavMesh::State& state, const Optional<Vec3d>& extent) noexcept;

// 질의 범위(Recast 반 크기)다. out은 float 셋이다.
void QueryExtent(const NavMesh::State& state, const Optional<Vec3d>& extent, float* out) noexcept;

// 질의 filter를 고른다(3.6절): null·덮어쓰기 없음은 기본 filter, 덮어쓰기는 질의 문맥의 filter
// 자리에 적용한다(6.5절 — 문맥마다 따로). 잘못된 filter는 nullptr이고 Warning은 navmesh마다 한
// 번이다.
const NavDetourFilter* ResolveFilter(NavMesh::State& state, NavQueryContext& context,
                                     const NavQueryFilter* filter, const char* query) noexcept;

// FindPath가 받는 입력인지다. 유한한 위치, 0 이상의 비용 상한, 쓸 수 있는 범위다. filter는 보지
// 않는다.
bool IsValidPathQuery(const NavPathQuery& query) noexcept;

// 비용 상한의 Detour 값이다. float 범위를 넘으면(상한 없음 포함) float 최댓값이다.
float DetourCostLimit(double costLimit) noexcept;

// Detour 질의 실패를 알린다(내부 오류 — 원인 Warning).
void DetourQueryFailed(const char* query, dtStatus status) noexcept;

void EmptyNavMesh(const char* query) noexcept;

} // namespace rocks::navigation
