# 내비게이션 — 1. 범위·모듈·좌표

[목차](README.ko.md)

## 1. 범위·모듈·좌표

### 1.1 범위

들이는 것(UE `NavigationSystem` 대응):
- navmesh 생성: agent 설정별 tile navmesh(Recast), 정적 빌드, 동적 갱신(dirty 영역 tile 다시 짓기), 쿠킹 저장·로드.
- 질의: 경로 찾기(동기·비동기), 점 투영, navmesh raycast, 반경 안 임의 점, 경로 비용·길이.
- area·filter: area 종류(비용·진입 비용), query filter(포함·제외 flag·area 비용 덮어쓰기).
- 입력 수집: 내비에 관여하는 Primitive의 충돌 형상, navmesh 경계 volume, modifier volume, off-mesh link.
- crowd(DetourCrowd — UE `UCrowdManager`)와 디버그 표시(CR23 렌더 경로 위).

들이지 않는 것(4.4절 UE와 다른 점에 사유):
- UE `UNavigationSystemV1`의 구 `NavGraph`·`AbstractNavData`(그래프 내비 — 카탈로그 8.3절 후속).
- UE가 Recast·Detour를 고친 몫 가운데 upstream에 없는 것: 계층 경로(cluster), segment link, 자동 jump link 생성(`bGenerateNavLinks`), 해상도별 tile(`NavMeshResolutionParams`). 필요해지면 그 단계에서 Rocks 쪽에 더한다.
- World Partition navmesh(`bIsWorldPartitioned` — CR22 뒤).

컴포넌트(`NavModifierComponent`·`NavLinkComponent`·`NavigationInvokerComponent` 등)는 CM16이다. 이 문서는 그 컴포넌트가 쓸 접점(modifier·link·invoker 입력)까지 정한다.

### 1.2 모듈

| 모듈 | 자리 | 내용 |
|---|---|---|
| `Recast`(ThirdParty) | `Engine/Source/ThirdParty/Recast/recastnavigation-1.6.0` | upstream Recast·Detour(zlib 라이선스) 1.6.0. Recast·Detour부터 넣고 DetourCrowd(NV7)는 그 단계에서 더한다(DetourTileCache는 쓰지 않는다 — ND6). `ThirdParty.json`이 소스·정의·라이선스·해시의 단일 원천이고 Rocks 수정은 `Rocks.patch`다(Jolt와 같은 방식). 정의 `DT_POLYREF64`(64 bit poly ref — salt 16·tile 28·poly 20 bit, UE와 같다)는 쓰는 쪽 모든 번역 단위에 같은 값이 보여야 하므로 공개(consumer) 정의다 |
| `Navigation` | `Engine/Source/Runtime/Navigation` | Recast를 감싼 생성·질의, navmesh 데이터, `NavigationWorldSubsystem`(NV2). 공개 헤더에 Recast·Detour 형식이 나오지 않는다(물리 모듈의 Jolt 규칙과 같다) |
| `World` | `World/Navigation/` | World 쪽 접점(NV2): 질의 값 형식(ND7), 추상 `NavigationSystem`(질의 — dirty 영역 통지는 NV4), `World::GetNavigationSystem()`. Primitive 내비 관여 필드(`canEverAffectNavigation`). 컴포넌트·이동은 이 접점만 본다 |

의존: `Navigation` → `Core`·`Recast`(NV1), `World`·`Collision`·`Physics`(convex·쿠킹 형상 표면, ND8)·`Task`(병렬 tile — NV2부터). `World`는 `Navigation`을 모른다(물리 `PhysicsScene`과 같은 구조 — World가 인터페이스, 모듈이 구현, subsystem이 꽂는다). 정적 메시 충돌은 `StaticMeshComponent::BuildBodyGeometry`(가상 함수)가 원소를 내므로 따로 수집 원천을 두지 않는다(2.4절).

### 1.3 좌표·단위·원점

- Rocks 좌표·단위는 UE와 같다(cm, Z 위, 왼손). Recast는 Y 위 오른손이다. 변환은 UE `Unreal2RecastPoint`(`NS/Private/NavMesh/RecastHelpers.cpp:5–8`)와 같다: Recast (x, y, z) = (−X, Z, −Y). 역변환 Rocks (X, Y, Z) = (−x, −z, y).
- 이 변환은 행렬식이 −1이라 손잡이를 바꾼다. 그래서 삼각형 감김도 뒤집는다: 입력 삼각형 (i0, i1, i2)은 대수적 cross(v1 − v0, v2 − v0)가 걸을 면의 바깥(바닥이면 +Z)을 향하는 감김이고, Recast에는 (i0, i2, i1)로 넘긴다(UE trimesh·convex 내보내기는 index를 뒤집고 — `RecastNavMeshGenerator.cpp:417`·`522–524`, 상자·구·캡슐 index 목록은 처음부터 그 감김으로 쓰여 있다 — `:852–863`·`937`·`1001`). 수집 transform의 행렬식이 음수면(거울 scale) 한 번 더 뒤집는다(UE `bFlipCullMode` — `:415–417`, NV2 수집 몫).
- 질의 범위(반 크기 상자)는 부호 없이 (X, Z, Y)로 넘긴다(UE `PImplRecastNavMesh.cpp:1465` — `Unreal2RecastPoint(extent).GetAbs()`).
- 정밀도(ND2): Rocks는 double, upstream Recast·Detour는 float다. navmesh마다 **원점**(navmesh 경계 중심을 tile 격자에 맞춘 점)을 두고 Recast에는 그 원점을 뺀 상대 좌표를 넘긴다. 결과는 원점을 더해 double로 돌린다. 원점은 navmesh 수명 동안 바뀌지 않는다(쿠킹 데이터·동적 tile이 같은 원점을 쓴다). float 상대 좌표의 간격은 원점에서 41 km(2²² cm) 안에서 0.5 cm 이하다. UE는 Recast를 double(`DT_LARGE_WORLD_COORDINATES`)로 고쳐 쓰고 원점 오프셋(`NavMeshOriginOffset`)은 tile 격자 원점에만 쓴다(4.4절 차이 1).
- 각도 설정은 도, 거리 설정은 cm, 비용은 UE와 같은 단위 없는 값(기본 area 비용 1 × cm)이다.

### 1.4 이름 대응

| UE | Rocks |
|---|---|
| `UNavigationSystemV1` | `NavigationWorldSubsystem`(구현) · `NavigationSystem`(World 접점) |
| `ARecastNavMesh`(navigation data Actor) | `NavMesh`(subsystem 소유 native 객체 — 4.3절 ND3) |
| `FNavAgentProperties`(질의 쪽 agent 값) | `NavAgentProperties`(NV2) |
| `FNavDataConfig`(지원 agent 한 칸) | `NavAgentConfig`(이름 + `NavAgentSettings` + `NavMeshGenerationSettings`, NV2) |
| `FNavDataConfig`·`ARecastNavMesh`의 agent 값 | `NavAgentSettings` |
| `ARecastNavMesh`의 생성 속성 | `NavMeshGenerationSettings` |
| `FPathFindingQuery`·`FPathFindingResult` | `NavPathQuery`·`NavPathResult` |
| `FNavMeshPath`·`FNavPathPoint` | `NavPath`·`NavPathPoint` |
| `ENavigationQueryResult` | `NavQueryResult` |
| `UNavArea`(하위 클래스 기본값) | `NavAreaDefinition`(설정 표 한 칸 — ND9), 번호 표 `NavAreaTable`(NV3) |
| `FAreaNavModifier` | `NavAreaModifier`(NV3) |
| `UNavigationQueryFilter`·`FNavigationFilterArea`·`FRecastQueryFilter` | `NavQueryFilter`·`NavFilterArea`(World 값 형식)·Rocks Detour filter(비공개, NV3) |
| `ANavModifierVolume` | `NavModifierVolume`(NV3) |
| `ANavMeshBoundsVolume` | `NavMeshBoundsVolume`(NV2) |
| `ERuntimeGenerationType` | `NavRuntimeGeneration`(NV4) |
| `UCrowdManager` | `CrowdManager`(NV7) |
