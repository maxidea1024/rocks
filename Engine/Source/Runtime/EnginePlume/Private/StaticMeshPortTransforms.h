#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>

namespace rocks {

class World;
struct StaticMeshPortInstanceData;

// 법선 변환 행렬이다: transform 행렬(S·R·T, 행 벡터)의 역행렬의 전치(Docs/Design/Plume/
// 09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절 "변환"). 역행렬은 T⁻¹·R⁻¹·S⁻¹이고 scale
// 역수는 회전 앞 로컬 축에 둔다. |s| ≤ 1e−8인 성분의 역수는 0이다(UE GetSafeScaleReciprocal). UE는
// scale 역수가 회전 뒤 축에 걸려 비균등 scale·회전에서 법선이 틀린다(고침, PUD349).
// 예: Z 90° 회전·scale (2, 1, 1)·로컬 법선 (1, 1, 0)/√2 → 정규화한 결과 (−0.894, 0.447, 0).
Mat4d StaticMeshPortInverseTransposed(const Transform& transform) noexcept;

// 원천 컴포넌트·시스템에서 변환 원천을 읽는다(UE UpdateTransforms 761–781): systemWorldTransform,
// tileOffset, componentWorldTransform, ismTransforms. world가 null이거나 컴포넌트가 정적 메시
// 컴포넌트가 아니면 시스템 변환을 쓴다. 스레드: World 소유 스레드(앞 tick·초기화).
void StaticMeshPortReadTransforms(StaticMeshPortInstanceData& state, World* world) noexcept;

// physicsVelocity를 원천 컴포넌트 물리 속도로 둔다(UE Tick 1114–1117 — 컴포넌트가 없으면 0).
// 스레드: World 소유 스레드.
void StaticMeshPortReadPhysicsVelocity(StaticMeshPortInstanceData& state, World* world) noexcept;

// 변환 원천과 instanceIndex로 지금 변환(행렬 둘·회전·scale·ownerToMeshVector)을 채운다(UE
// UpdateTransforms 783–800·UpdateTransformsInstanceIndexChanged 804–818). 메시 변환은
// ismTransforms[instanceIndex](범위 밖이면 componentWorldTransform)에 tileOffset을 더한 것이다.
// World를 읽지 않으므로 VM worker(SetInstanceIndex)에서도 부른다.
ROCKS_ENGINEPLUME_API void
StaticMeshPortApplyTransforms(StaticMeshPortInstanceData& state) noexcept;

// 지금 변환을 이전 변환 칸 넷에 옮긴다.
ROCKS_ENGINEPLUME_API void StaticMeshPortKeepPrevious(StaticMeshPortInstanceData& state) noexcept;

} // namespace rocks
