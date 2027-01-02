# 1. 범위와 이름

## 1.1 범위

| 넣는 것 | 단계 |
|---|---|
| 강체 StaticMesh, Opaque·Masked, Surface 도메인, Deferred 경로 | PY1–PY7 |
| 섹션별 머티리얼, 섹션 숨김·끔, 양면, WPO, pixel depth offset | PY6–PY8 |
| 그림자(CSM·atlas), velocity, custom depth, 선택·외곽선, Radia 카드 캡처, 정적 조명 | PY8–PY9 |
| 인스턴스 메시(ISM) | 그린다. 그릴 인스턴스마다 후보 하나다(Renderer 55.5절 RSI3c, PYD42). 가상 그림자에서는 이어진 인스턴스의 구간이다(VirtualShadows 14.9절) |
| Terrain | TN15가 정한다 |
| 시각화, 통계, 에디터 표시 | PY10 |
| 스킨 메시 | PY11([8장](08-Skinned.ko.md)) |
| 변위 tessellation | PY12([9장](09-Displacement.ko.md)) |
| 스플라인 메시 | 그린다(Renderer 56.10절 CM6b5) |
| voxel | PY14([10장](10-Voxel.ko.md)) |
| 조립 메시(assembly) | PY15([11장](11-Assembly.ko.md)) |
| 반투명 | PY16(1.4절) |

| 넣지 않는 것 | 이유 |
|---|---|
| Forward+ 경로의 Polyte | UE도 forward 셰이딩에서는 대체 메시로 그린다. Forward+·MSAA·모바일은 대체 메시(3.5절)다 |
| D3D11·OpenGL ES | 64비트 이미지 atomic이 없다. 대체 메시다 |
| Curve(머리카락) cluster, work graph 머티리얼 | UE에서도 기본 끔·실험이다 |

## 1.2 이름 대응

| Rocks | UE | 뜻 |
|---|---|---|
| Polyte | Nanite | 기능 전체 |
| `PolyteCluster` | `FCluster`, `FPackedCluster` | 삼각형 128개·정점 256개 이하 묶음 |
| `PolyteGroup` | `FClusterGroup` | 함께 줄이는 cluster 묶음. 경계 정점을 잠그는 단위 |
| 계층(hierarchy) 노드 | `FHierarchyNode` | 자식 4개짜리 bounds·오차 트리 |
| 루트 page, 스트리밍 page | root page, streaming page | 32 KiB 상주, 128 KiB 요청 |
| 대체 메시 | fallback mesh, coarse representation | 보통 메시 경로가 그리는 줄인 메시 |
| visibility buffer | VisBuffer64 | 깊이 32비트 + cluster·삼각형 번호 32비트 |
| `PolyteViewRecord` | `FPackedNaniteView` | culling·래스터 view 하나 |
| 래스터 bin, 셰이딩 bin | raster bin, shading bin | 같은 래스터·셰이딩 프로그램 묶음 |
| `virtualGeometry` 설정(기존 이름 유지) | `FMeshNaniteSettings` | 메시의 빌드 설정 |
| `disallowNanite`·`forceDisableNanite`·`forceNaniteForMasked` 컴포넌트 필드(기존 이름 유지) | 같음 | 컴포넌트별 켬·끔 |

## 1.3 Polyte로 그리는 조건

아래가 모두 참인 인스턴스만 Polyte로 그린다. 하나라도 거짓이면 그 인스턴스 전체를 대체 메시로 그린다. 조건은 섹션 단위가 아니라 인스턴스 단위다(UE와 같다: 한 섹션이라도 지원하지 않는 머티리얼이면 프록시 전체가 보통 프록시다).

1. 장치: `DeviceFeatures::atomic64`가 참이고 `render.polyte.enabled`가 켜져 있다. backend는 D3D12·Vulkan이다.
2. view: 렌더 경로가 Deferred이고 표본 수가 1이다. Wireframe view mode는 대체 메시를 쓴다.
3. 메시: 쿠킹 데이터에 Polyte가 있고 루트 page가 상주한다.
4. 컴포넌트: `disallowNanite`·`forceDisableNanite`가 거짓이다.
5. 머티리얼(모든 섹션): 도메인 Surface, 블렌드 Opaque 또는 Masked, 셰이딩 모델에 Single Layer Water가 없고, 하늘(Is Sky) 머티리얼이 아니다. 하늘은 Rocks에서 자기 pass로 그리기 때문이다(UE 조건에는 없는 이름 붙인 차이). 머티리얼이 아직 준비되지 않은 섹션이 있으면 준비될 때까지 거짓이다. Masked는 `render.polyte.allow_masked`(기본 켬)이거나 컴포넌트의 `forceNaniteForMasked`가 참이다.

`virtualizedGeometryOverride` 머티리얼이 있으면 Polyte로 그릴 때 그 머티리얼을 쓴다(UE `NaniteOverrideMaterial`). 5번 판정도 그 머티리얼로 한다. 자세한 규칙은 [12장](12-MaterialOverride.ko.md)이다.

한 view에서 어떤 인스턴스가 Polyte인지는 view와 무관한 조건(1·3·4·5)과 view 조건(2)으로 나눈다. 같은 프레임에 Deferred view는 Polyte로, Forward+ view는 대체 메시로 같은 인스턴스를 그릴 수 있다. 그래서 GPU Scene 항목에는 두 표현이 함께 있고, CPU 가시성 V1과 보통 메시 그리기 목록은 view마다 Polyte 인스턴스를 뺀다.

조건이 바뀌어도(머티리얼 교체, 컴포넌트 필드 변경) 화면에서 사라지는 프레임이 없어야 한다. 루트 page가 아직 올라오지 않았으면 대체 메시로 그린다.

## 1.4 나중 단계

| 항목 | 전제 |
|---|---|
| 변위 tessellation | [9장](09-Displacement.ko.md). 변위 텍스처를 빌드 때 굽는 `DisplacementMaps`도 PY12f에서 한다 |
| Voxel(`Voxelize`) | [10장](10-Voxel.ko.md) |
| 조립 메시 | [11장](11-Assembly.ko.md) |
| 반투명 | UE도 기본 끔 |
| 가상 그림자 | [별도 스펙](../VirtualShadows/README.ko.md). Polyte의 다중 view culling(5.2절)이 그 입력이다 |

이 항목이 켜진 메시·머티리얼은 조용히 틀리게 그리지 않는다. morph나 천이 있는 스킨 메시는 보통 경로로(8.1절), 변위가 켜진 머티리얼은 PY12d가 끝날 때까지 변위 없이 그리고 머티리얼마다 Warning을 한 번 낸다.
