#pragma once

#include <Base/Types.h>

// 정적 메시 라이트맵 해상도·LOD 규칙이다(Docs/Design/Ignis 5.4절·4.1절·14.7.4절). 굽기 장면
// 추출(IG3)이 컴포넌트·LOD마다 부른다.
namespace rocks {

class StaticMesh;

// LOD 1 이상 라이트맵 해상도의 하한이다(UE StaticMeshLight.cpp:373–375 — FMath::Max(…, 32)).
inline constexpr int32 StaticMeshLodLightmapResolutionFloor = 32;

// 컴포넌트의 라이트맵 해상도다(UE UStaticMeshComponent::GetLightMapResolution): useOverride가
// 참이면 overridden, 아니면 메시 값 meshResolution이다. 범위(0 < res ≤ 4096) 판정은 호출자가
// IGN002·IGN004로 낸다.
//
// 예: StaticMeshLightmapResolution(mesh.lightMapResolution, component.OverridesLightMapRes(),
//                                  component.OverriddenLightMapRes())
ROCKS_MESHTOOLS_API int32 StaticMeshLightmapResolution(int32 meshResolution, bool useOverride,
                                                       int32 overridden) noexcept;

// LOD lod의 라이트맵 해상도다: lod 0이면 resolution, 아니면 max(resolution / 2^lod, 32)다(UE
// StaticMeshLight.cpp:373–375 — 정수 나눗셈). 전제: resolution > 0(호출자가 먼저 확인한다 — 0이면
// 라이트맵을 받지 않는다), lod < StaticMeshMaxLods(어기면 assert). 나눗셈은 부호 없는 값으로 한다.
// lod는 쿠킹 렌더 LOD 번호다(원본 LOD 번호가 아니다 — 쿠킹이 빼는 LOD가 있으면 둘이 다르다).
//
// 예: StaticMeshLodLightmapResolution(64, 1) = 32, StaticMeshLodLightmapResolution(256, 2) = 64,
//     StaticMeshLodLightmapResolution(100, 3) = 32(12는 하한 32로).
ROCKS_MESHTOOLS_API int32 StaticMeshLodLightmapResolution(int32 resolution, uint32 lod) noexcept;

// 메시의 LOD들이 LOD 0의 정적 조명을 나눠 쓰는지다(UE UStaticMesh::CanLODsShareStaticLighting —
// StaticMesh.cpp:10277–10292): LOD 1 이상이 모두 원본 없음(hasSource 거짓 — UE
// !IsMeshDescriptionValid)이고 baked 원본도 없으면 참이다. LOD가 하나면 참이다. 원본 없는 LOD는
// 늘 생성 LOD(IsStaticMeshLodGenerated)라 baked가 있으면 쿠킹이 그것으로 빌드한다 — 판정이 쿠킹
// LOD 선택과 맞는다.
// - 축소 설정이 켜진 LOD라도 원본이 있으면 따로 굽는다(UE와 같고, 생성 LOD 판정과 다르다).
// - baked LOD가 있으면 따로 굽는다. baked LOD의 라이트맵 UV는 UE가 만든 것이라 Rocks가 만든 LOD 0
//   UV와 맞지 않는다(Docs/Design/Ignis 15.2절). SpeedTree 예외는 Rocks에 없다.
// - 조립 메시(StaticMesh::assembly)는 늘 참이다. 라이트맵이 없고, 구운 그림자의 항목은 LOD 0에만
//   있다(Docs/Design/Ignis 14.8.9절).
ROCKS_MESHTOOLS_API bool StaticMeshLodsShareStaticLighting(const StaticMesh& mesh) noexcept;

} // namespace rocks
