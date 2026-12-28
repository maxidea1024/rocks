# 지형 — 4. 충돌·물리 머티리얼·질의·내비

[목차](README.ko.md)

## 4. 충돌·물리 머티리얼·질의·내비

### 4.1 UE 5.8 방식(확인한 사실)

1. **충돌 component.** 렌더 component마다 `ULandscapeHeightfieldCollisionComponent` 하나(`Within=LandscapeProxy` — `L/Classes/LandscapeHeightfieldCollisionComponent.h:40`). 렌더 component와 서로 가리킨다(`RenderComponentRef` — `:97`, `CollisionComponentRef` — `LandscapeComponent.h:525`).
2. **해상도와 단순·복잡 구분.** 복잡 충돌은 heightmap mip `CollisionMipLevel`, 단순 충돌은 `SimpleCollisionMipLevel`이다. `CollisionSizeQuads` = 그 mip의 subsection quad 수 × subsection 수, `CollisionScale` = `ComponentSizeQuads / CollisionSizeQuads`(`L/Private/LandscapeEdit.cpp:1730–1732`). 단순 충돌 배율 = `CollisionScale × CollisionSizeQuads / SimpleCollisionSizeQuads`(`L/Private/LandscapeCollision.cpp:385`). 단순·복잡은 채널이 아니라 **shape filter 마커**로 나뉜다: 단순 형상을 따로 만들지 않으면 heightfield 하나가 SimpleCollision·ComplexCollision 마커를 모두 갖고, 따로 만들면 복잡 형상은 Complex만, 단순 형상은 Simple만 갖는다(`LandscapeCollision.cpp:418–450`). 질의가 trace-complex인지, 시뮬레이션인지가 어느 형상을 볼지 정한다. Pawn·Visibility는 렌더 충돌 보기 대응일 뿐이다(`LandscapeRender.cpp:1607–1608`). 높이 표본은 그 mip의 높이다(`UpdateCollisionHeightData` — `LandscapeEdit.cpp:1515`).
3. **칸 마커는 쓰지 않는다.** `ECollisionQuadFlags`(`…CollisionComponent.h:188–193` — 하위 6 bit 물리 머티리얼 번호, 64 대각선 뒤집힘, 128 구멍)는 5.8에서 선언만 있고 Landscape 모듈 어디서도 쓰지 않는다(개정 78 정정). 실제 데이터는 충돌 정점마다의 우세 layer 번호 `DominantLayerData`(255 = 없음)와 그 번호가 가리키는 `ComponentLayerInfos`(`…CollisionComponent.h:51–52`)이고, 칸 물리 머티리얼·구멍은 형상을 만들 때 그것으로 정한다(4).
4. **우세 layer와 구멍**(`UpdateDominantLayerBuffer` — `LandscapeEdit.cpp:1831–1900`): 충돌 정점마다 weight가 가장 큰 칠 layer. `MinimumCollisionRelevanceWeight` × 255 미만 weight는 후보에서 뺀다(`:1881`, `:1891`). **구멍 layer는 weight 경쟁에 끼지 않는다**: 그 정점의 구멍 weight가 170(255 × 2/3)을 넘으면 다른 layer와 상관없이 구멍이 이긴다(`:1883–1889`). 칸의 물리 머티리얼·구멍은 **그 칸 왼쪽 위 정점**의 우세 layer로 정하고(마지막 행·열 정점은 칸을 갖지 않는다), 구멍이면 Chaos 재질 번호 255를 쓴다(`LandscapeCollision.cpp:1266–1279`). 그 밖은 그 layer의 `PhysMaterial`, 없으면 `DefaultPhysMaterial`이다.
5. **질의 소스**(`EHeightfieldSource` — `:32–38`): None·Simple·Complex·Editor. Editor는 편집 중 최신 높이를 쓰는 에디터 전용 형상이다(`EditorHeightfieldGeometry` — `:117`).
6. **높이 질의**(`ALandscapeProxy::GetHeightAtLocation` — `LandscapeCollision.cpp:2714–2733`): Actor 공간 좌표로 component를 찾고 그 충돌 형상에서 높이를 읽어 world Z로 돌린다. 물리 머티리얼 질의 `GetPhysicalMaterialAtLocation`(`:2735`). 형상 없으면 값 없음.
7. **쿠킹.** 충돌 형상을 쿠킹해(`CookedCollisionData` — `:167`) 런타임에 그대로 만든다. `bStripPhysicsWhenCookedClient/Server`면 그 쪽 쿠킹에서 뺀다.
8. **내비.** 충돌 component가 heightfield 표본을 navmesh 수집에 낸다(`CachedHeightFieldSamples` — `:186`). `bFillCollisionUnderLandscapeForNavmesh`는 지형 아래를 채운다(`LandscapeProxy.h:937`). 수집 시점은 `NavigationGeometryGatheringMode`(Default·Instant·Lazy — `:941`, 읽는 곳 `LandscapeCollision.cpp:2005`)다.

### 4.2 Rocks 구조

- **`TerrainCollisionComponent`**(`PrimitiveComponent` 하위, World 모듈 물리 접점 사용): `collisionSizeQuads`·`collisionScale`·`simpleCollisionSizeQuads`, 칠 layer info id 테이블 `componentLayerInfos`, 풀어 둔 칸 재질과 재질 테이블, 충돌 정점 높이 `uint16[(collisionSizeQuads + 1)²]`과 우세 layer `uint8[(collisionSizeQuads + 1)²]`(UE 3·4 — 칸 마커가 아니다), 단순 충돌 같은 쌍, `cachedLocalBox`. 큰 배열은 리플렉션 밖 데이터이고 에디터에서는 병합 결과에서 만든다(모두 리플렉션 밖 — 세부 4.6절, 게임은 쿠킹 bulk — TN12).
- **물리 형상**: 물리 모듈의 heightfield 형상(PA07 — [물리 단계](../PhysicsModule/07a-StageDetailsPH1-PH3.ko.md) 테이블). 지형은 형상 데이터(높이 16 bit 정사각 격자, 칸 물리 머티리얼 번호, 칸 구멍)만 넘기고 Jolt를 모른다. Jolt 사상은 물리 어댑터 J7(`PhysicsJoltAdapter.ko.md` heightfield 항목)을 따른다: `mBitsPerSample` 16, 양자화 범위 uint16 전체 고정, 블록 배수 올림 표본은 Jolt가 충돌 없음으로 채운다(물리 모듈 [12장](../PhysicsModule/12-Heightfield.ko.md) PH13 — 개정 75).
- **단순·복잡 구분.** Rocks body 형상 원소의 질의 마커 `simpleQuery`·`complexQuery`(`BodyShapeElement.h:50·78–79`)로 사상한다: 단순 mip이 복잡 mip과 같으면 형상 하나에 두 마커를 모두, 다르면 복잡 형상은 `complexQuery`만, 단순 형상은 `simpleQuery`만 세운다(UE 2와 같다). 원소 마커로 질의마다 거르는 것은 물리에 이미 있다(물리 모듈 7.1.29절 — Jolt 원소 user data bit, 개정 74 확인). TNR8은 heightfield 원소가 같은 마커를 받게만 하면 된다.
- **칸 구멍(TND11).** UE는 칸 단위, Jolt는 표본 단위 구멍이다(어댑터 문서 "구멍(한계)"). Jolt를 Rocks patch로 고쳐 **칸 재질 번호의 예약 값(255)이 그 칸 두 삼각형을 뺀다**는 규칙을 더했다(UE Chaos도 재질 번호 255를 구멍으로 쓴다 — 어댑터 문서 `HeightField.cpp:83` 인용, 물리 PH13a). 우세 layer가 구멍 layer인 칸이 형상을 만들 때 재질 번호 255가 된다. patch는 CastRay·CastShape·CollideShape와 삼각형 열거(내비 수집 — 4.5절)를 모두 덮는다. 대안(구멍 칸 주변을 mesh 조각으로 대신)은 형상이 둘로 갈라져 질의·접촉 일관성이 나빠 버렸다.
- **우세 layer.** UE 4 규칙 그대로다: 구멍 layer는 경쟁 밖에서 weight > 170이면 무조건 이기고, 칸 값은 왼쪽 위 정점의 우세 layer다.
- **충돌 갱신.** 에디터 병합(5.4절)이 끝난 component의 충돌 높이·우세 layer를 다시 만들고 형상을 바꾼다(`PhysicsScene::ReplaceHeightfield` — 물리 PH13c). 에디터 전용 형상(UE `Editor` 소스)은 두지 않는다(TND12 — 붓 trace는 편집 높이와 직접 교차, TND14). 세부 4.6절.
- **쿠킹.** `TerrainTools`가 충돌 형상을 물리 모듈 쿠킹 함수로 쿠킹해 레벨 패키지 쿠킹 bulk(TNR13)에 둔다. 서버·클라이언트 strip 마커는 쿠킹 프로필 종류(빌드 타깃 문서의 서버·클라이언트 프로필)로 판단한다.

### 4.3 물리 머티리얼

- 첫 판은 UE 4의 우세 layer 방식이다. `TerrainLayerInfo::physicalMaterial`, 없으면 `defaultPhysicalMaterial`.
- `Terrain.PhysicalMaterialOutput` 노드가 있는 머티리얼이면 칸 물리 머티리얼은 그 출력에서 온다([4.7절](04-MaterialCollision.ko.md), TN15e — UE `PhysicalMaterialRenderData`).
- 표면 종류 응답(발소리·효과)은 물리 질의 결과의 물리 머티리얼로 다른 시스템과 같은 길을 쓴다.

### 4.4 높이·표면 질의 API

`Terrain` 모듈 공개 함수(게임 스레드, 렌더·충돌 형상 없이도 되는 것과 형상을 쓰는 것을 나눈다):

| 함수 | 소스 | 결과 |
| --- | --- | --- |
| `TerrainProxy::GetHeightAtLocation(worldPos, source = Complex) → Optional<double>` | 충돌 형상(UE 6과 같다) | world Z. component·형상 없으면 비움 |
| `TerrainProxy::GetPhysicalMaterialAtLocation(worldPos, source)` | 충돌 데이터의 칸 재질(4.6절 5) | 물리 머티리얼 또는 null |
| `TerrainWorldSubsystem::SampleHeight(terrainGuid, vertex)` | 병합 높이 배열(에디터 — TN2c2b) 또는 쿠킹 충돌 높이(게임 — TN3) | 정수 격자 높이(cm, 로컬) |
| `TerrainWorldSubsystem::SampleHeightAt(terrainGuid, x, y)`·`SampleNormalAt` | 같음, 칸 삼각형 보간(대각선 (x, y)–(x + 1, y + 1) — 물리 U3) | 로컬 높이·world 법선 |
| `TerrainWorldSubsystem::HeightAtLocation(terrainGuid, worldLocation)` | 같음 | 표면 점의 world Z |
| `TerrainWorldSubsystem::RayCast(terrainGuid, worldOrigin, worldDirection, maxDistance, holes)`(구멍은 기본으로 지나가고, 편집 도구는 `TerrainRayHoles::Solid`로 막는다 — 8.9.6절) | `SampleHeight`와 같은 소스(7.4절 — TND14) | 맞은 위치·법선(world)·component |
| `TerrainWorldSubsystem::GetLayerWeightAt(terrainGuid, layerInfo, x, y)` | 병합 weight — 에디터 전용(`#if ROCKS_WITH_EDITOR_DATA`) | 0–1 |

- 게임에서는 칠 layer weight를 질의하지 않는다(UE `GetLayerWeightAtLocation`도 `WITH_EDITOR` — 1.3절). 게임에서 표면 종류가 필요하면 물리 머티리얼 질의를 쓴다. grass map에는 grass type별 밀도와 높이만 있고 칠 weight는 없다(6.6절).
- 삼각형 보간은 충돌·렌더와 같은 대각선을 쓴다(렌더 index buffer도 같은 대각선 — TN4 시험).
- 질의는 world → 지형 로컬(frame `TerrainToWorld`의 역 — 주인, 없으면 첫 region의 root 변환에서 `sectionBase`만큼 되돌린 것, 2.7절 TN2c2b) → quad 좌표다. 범위 밖이면 비움(오류 아님). `TerrainInfo`는 World를 빌릴 수 없어 함수는 subsystem의 GUID 함수다(2.7절 TN2c2b).

**TN1f 세부(World 없는 핵심 `TerrainHeightQuery`).** `Terrain` 모듈(게임·에디터 공용)의 높이 질의 핵심이다. TN2의 `TerrainInfo`가 component 높이 배열(에디터는 병합 높이, 게임은 쿠킹 충돌 높이)과 transform을 넣어 이것을 부른다.

- **좌표.** 지형 로컬 공간이다: x·y는 지형 정점 좌표(quad 단위 — UE Landscape Actor 공간과 같다), z는 로컬 높이(cm, Actor scale 전 — `TerrainHeightCodec::ToLocalHeight`). world 변환과 scale은 `TerrainInfo`가 한다(UE `GetHeightAtLocation`이 Actor 공간으로 바꾼 뒤 component를 찾는 것과 같다 — `L/Private/LandscapeCollision.cpp:2714–2733`).
- **만들기** `TerrainHeightQuery::Create(componentSizeQuads, components)`.
  - `TerrainHeightQueryComponent`: `sectionBase`(`IntVec2`), `heights`(`Span<const uint16>` — (CSQ + 1)² 행 우선, 2.1절 부호), `holes`(`Span<const uint8>` — CSQ² 칸 행 우선, 0 아님 = 구멍. 비면 구멍 없음).
  - 입력 오류(`InvalidArgument`): 허용 밖 component 크기, `heights` 길이 다름, `holes` 길이가 0도 CSQ²도 아님, `sectionBase`가 CSQ 배수가 아님·`sectionBase + CSQ`가 int32를 넘침·같은 `sectionBase` 두 번. 할당 실패는 `OutOfMemory`.
  - 만들 때 component마다 높이 범위(최소·최대)와 4×4 칸 블록마다 높이 범위를 구해 둔다(`RayCast` 거르기 — 7.4절).
  - 수명: 배열은 빌린다. 높이가 바뀌면 `RefreshBounds(componentIndex)`로 그 component의 범위를 다시 구한다(O(정점 수)). component가 더해지거나 빠지면 다시 만든다. 범위를 다시 구하지 않고 높이를 올리면 `RayCast`가 그 부분을 놓칠 수 있다(계약).
- **component 찾기.** 점 (x, y)는 칸 키 (floor(x / CSQ), floor(y / CSQ))의 component가 먼저다. 그 칸에 component가 없고 점이 칸의 왼쪽 열·위쪽 행 선 위에 있으면 그 선을 가진 왼쪽·위·왼쪽 위 component가 답한다. UE `GetHeightAtLocation`은 키 component만 보므로 지형 오른쪽·아래 끝 선 위 점이 비지만(`:2719–2721`), Rocks는 그 선을 가진 component로 답한다(값은 같은 정점이다). component 안 칸은 clamp(floor(로컬), 0, CSQ − 1), 분수는 로컬 − 칸(0–1)이다.
- **`Locate(x, y)` → `Optional<TerrainQueryLocation>`.** 위 규칙으로 고른 component 입력 번호, component 안 칸(clamp), 칸 안 분수(`Vec2d`, 0–1)다(TN2c2b가 칠 weight 질의에 쓴다). 지형 밖이면 비움, x·y가 유한하지 않으면 계약 위반(assert)이다.
- **`SampleHeight(vertexX, vertexY)` → `Optional<float>`.** 정수 정점의 로컬 높이(cm)다. 정점을 가진 component 가운데 위 규칙으로 고른 것에서 읽는다(겹친 정점은 맞춰져 있다 — 5.5절). 없으면 비움.
- **`SampleHeightAt(x, y)` → `Optional<double>`.** 칸 삼각형 보간이다. Chaos `GetHeightNormalAt`(`Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/HeightField.cpp:921–970`)과 같다: 칸 네 점 P0 = (x, y)·P1 = (x + 1, y)·P2 = (x, y + 1)·P3 = (x + 1, y + 1)(`Public/Chaos/HeightField.h:501–515`)에서 분수 fx < fy이면 삼각형 P0·P3·P2, 아니면 P0·P1·P3의 무게중심 보간이다(대각선 P0–P3). double로 계산한다. 구멍 칸도 값을 준다(Chaos `GetHeightAt`은 구멍을 보지 않는다). 지형 밖이면 비움. x·y가 유한하지 않으면 계약 위반(assert)이다.
- **`SampleNormalAt(x, y, scale)` → `Optional<Vec3d>`.** 같은 삼각형의 단위 법선이다. 점을 (x · scale.x, y · scale.y, z · scale.z)로 늘린 뒤 fx < fy이면 cross(P3 − P0, P2 − P0), 아니면 cross(P1 − P0, P3 − P0)를 정규화한다(Chaos와 같은 순서). 두 삼각형 모두 z 성분이 scale.x · scale.y라 scale.z와 상관없이 scale.x · scale.y > 0이면 위쪽(+z), < 0이면 아래쪽을 향한다(Chaos와 같다). `scale`은 Actor scale이다. 성분이 0이거나 유한하지 않으면 계약 위반(assert)이다.
- **`RayCast(origin, direction, maxDistance, scale)` → `Optional<TerrainRayHit>`.** 로컬 공간 ray origin + t · direction(t ∈ [0, maxDistance])과 가장 가까운 삼각형의 교차다(Chaos `FHeightfieldRaycastVisitor::VisitRaycast` — `HeightField.cpp:64–108`).
  - 칸마다 삼각형 P0·P1·P3과 P0·P3·P2를 시험한다. 양면이고, 구멍 칸은 건너뛴다(Chaos 재질 번호 255 — 4.2절).
  - 시험은 Chaos처럼 scale을 적용한 공간(점 (x · scale.x, y · scale.y, z · scale.z))에서 단위 방향으로 한다. 그래서 허용 오차의 뜻이 UE와 같다. 결과 t는 로컬 매개변수로 되돌린다(scale 공간 거리 / |scale · direction|).
  - 삼각형 시험은 Chaos `RayTriangleIntersectionAndBary`(`Public/Chaos/Triangle.h:375–418`) 식 그대로다: |분모| < 1e-8이면 평행으로 놓치고, 무게중심 허용 오차 1e-8(UE `UE_SMALL_NUMBER`), double 계산. Core `Raycast(Ray, Triangle)`은 숨은 허용 오차가 없는 닫힌 집합 계약이라 대각선·칸 경계를 지나는 ray가 반올림으로 두 삼각형을 모두 놓칠 수 있다. heightfield는 UE처럼 허용 오차로 이음매를 덮어야 하므로 그것을 쓰지 않는다. component 상자 진입 거리는 Core `Raycast(Ray, Box)`를 쓴다.
  - 결과 `TerrainRayHit`: `distance`(t), `position`(로컬), `normal`(scale을 적용한 단위 법선 — Chaos처럼 ray 쪽을 향하게 뒤집는다), `component`(입력 번호), `quad`(지형 quad 좌표 `IntVec2`).
  - 거르기: component 높이 범위 상자 → 4×4 칸 블록 → 칸 순서로 좁힌다. component는 행 우선(`sectionBase`의 y 먼저, 그다음 x) 순서로 보고, 높이 범위 상자 진입 거리가 지금 찾은 t보다 늦으면 건너뛴다. component 안에서는 블록과 칸을 ray가 지나는 순서(2D DDA — Amanatides–Woo)로 보고, 찾은 t보다 늦게 들어가는 블록·칸에서 그 component를 멈춘다. 상자·블록 높이 범위는 1/128 cm 여유를 둔다(경계에 닿는 ray를 거르지 않게). 같은 t면 먼저 본 삼각형이 이긴다(행 우선 앞 component, component 안은 ray가 먼저 지나는 칸, 칸 안은 P0·P1·P3 먼저).
  - `direction`이 0이거나 유한하지 않은 값·음수 또는 NaN `maxDistance`는 계약 위반(assert)이다. 맞지 않으면 비움.

### 4.5 내비게이션

heightfield를 navmesh에 넣는 규칙은 [내비게이션 11장](../Navigation/11-Heightfields.ko.md)이다(TNR7 — 지형 세션이 구현한다). 이 절은 지형의 몫이다.

- **공급.** `TerrainCollisionComponent::BuildNavigationGeometry`가 단순 형상(없으면 복잡 형상)의 샘플 하나를 낸다. 편집 지형은 충돌이 쓰는 샘플을 그대로 공유한다. 쿠킹한 지형은 형상과 따로 저장한 높이(9.7.4절)로 만든다. navmesh의 tile을 짓는 worker가 tile 안 칸만 삼각형으로 바꾸고 구멍 칸을 뺀다.
- **갱신.** 충돌 데이터가 바뀌면 그 component의 상자 전체가 다시 짓는 영역이다(UE도 component 단위다). 높이가 바뀌지 않은 병합은 알리지 않는다.
- **속성(`TerrainProxy`, 덮어쓰기 가능 공유 속성).** 충돌 component에 넣는 값(`TerrainSharedCollisionSettings`)으로 간다. component의 저장 값이 되므로 쿠킹한 레벨에서도 듣는다(UE `L/Private/LandscapeEdit.cpp:494–497`).
  - `usedForNavigation`(기본 켬): `SetCanEverAffectNavigation`. 끄면 지형이 navmesh에 들지 않는다.
  - `fillCollisionUnderTerrainForNavmesh`(기본 끔): `SetFillCollisionUnderneathForNavigation`. 켜면 지형 아래에 navmesh가 생기지 않는다. 동굴 자리는 `NavModifierVolume::maskFillCollisionUnderneath`로 뺀다.
- **수집 방식.** UE `NavigationGeometryGatheringMode`(Default·Instant·Lazy)는 두지 않는다(TND21).

### 4.6 TN3 세부(개정 78·79)

TN3는 UE `ULandscapeHeightfieldCollisionComponent`(`L/Classes/LandscapeHeightfieldCollisionComponent.h`, `L/Private/LandscapeCollision.cpp`)와 그 데이터를 만드는 편집 경로(`L/Private/LandscapeEdit.cpp` `UpdateCollisionHeightData`·`UpdateCollisionLayerData`)를 들인다. 물리 형상은 물리 PH13(heightfield 원소·칸 구멍·`ReplaceHeightfield`)을 쓴다.

**1. component.** `TerrainCollisionComponent`(Runtime `Terrain`, `PrimitiveComponent` 하위).

- **리플렉션 필드는 `sectionBase`뿐이다.** UE는 크기·layer 테이블·bounds를 UPROPERTY로 두지만 데이터 갱신은 기록하지 않는다(`LandscapeEdit.cpp:1533` 주석 — 충돌 component를 새로 만드는 `RecreateCollisionComponent`만 `Proxy->Modify()`·`RF_Transactional`, `:1717`·`:1722`). Rocks에서는 병합 처리가 열린 Transaction 안(닫기 직전 처리 — 5.7절)에서도 돌기 때문에, 리플렉션 필드에 쓰면 기록되고 리플렉션 밖 데이터는 기록되지 않아 undo 뒤 둘이 어긋난다. 그래서 충돌 값은 모두 리플렉션 밖 데이터 하나에 둔다(개정 79 — 리뷰 M1).
- **데이터** `TerrainCollisionData`(UE 에디터 전용 bulk `CollisionHeightData`·`DominantLayerData`와 UPROPERTY `CollisionSizeQuads`·`CollisionScale`·`SimpleCollisionSizeQuads`·`ComponentLayerInfos`·`CachedLocalBox`·`CookedPhysicalMaterials`에 해당):
  - `collisionSizeQuads`·`collisionScale`(float — UE와 같다)·`simpleCollisionSizeQuads`(0 = 단순 형상을 따로 두지 않음).
  - `cachedLocalBox`: 짝 `TerrainComponent`의 값을 그대로 넣는다(UE `LandscapeEdit.cpp:469`·`:1560`·`:1733`). component bounds는 이 상자를 옮긴 것이다(UE `CalcBounds` `LandscapeCollision.cpp:1602` — 구 반지름은 옮긴 상자의 |extent|, 데이터가 없으면 위치의 점 — 개정 80).
  - `heights`: (`collisionSizeQuads` + 1)², 행 우선, 2.1절 부호.
  - `componentLayerInfos`: 칠 layer info `AssetId` 목록(layer info는 soft 참조 에셋이다 — `TerrainWeightmapAllocation`·`TerrainPaintLayerSource`와 같다, 리뷰 B1).
  - `dominantLayers`: `heights`와 같은 길이이거나 비움(칠 layer 없음). 값은 `componentLayerInfos` 번호이고 255는 우세 layer 없음이다.
  - `simpleHeights`·`simpleDominantLayers`: (`simpleCollisionSizeQuads` + 1)², 단순 형상이 없으면 비움. `simpleDominantLayers`는 `dominantLayers`가 비면 함께 빈다(UE는 한 bulk에 이어 둔다).
  - **풀어 둔 재질**(UE `CookedPhysicalMaterials`·`UsedChaosMaterials`에 해당, 리뷰 B2): `cellMaterials`(복잡 칸 `collisionSizeQuads`², 이어서 단순 칸 — 2의 규칙으로 정한 재질 테이블 번호, 255 = 구멍)와 재질 테이블 `materials`(항목마다 물리 재질 `AssetId` — 빈 id는 엔진 기본 — 와 그 `BodyMaterial` 값). body를 만들 때는 이 값만 읽는다. `BuildBodyGeometry`·`BuildTriangleMaterials`는 등록·재생성 중 불리는 const 경로라 에셋을 읽을 수 없기 때문이다(메시 component도 로드 때 값을 풀어 둔다 — `StaticMeshComponent.cpp:276–303`).
- **데이터 넣기** `SetCollisionData(TerrainCollisionData&&)`:
  - 검사(`InvalidArgument`, 값 그대로): `collisionSizeQuads` 1 이상이고 `collisionScale`이 양수 유한, `simpleCollisionSizeQuads`가 0이거나 `collisionSizeQuads`보다 작음, 배열 길이가 크기와 맞음, 우세 layer 값이 테이블 범위 안이거나 255, `componentLayerInfos` 254개 이하(255는 구멍 재질 번호로 예약되어 있다), `cellMaterials` 값이 `materials` 범위 안이거나 255, `materials` 255칸 이하.
  - 넣은 뒤 물리에 반영한다(3). `ResetCollisionData()`는 비우고 body를 지운다.
- **편집 소스 hook 짝** `WriteNativeEditData`·`ReadNativeEditData`(에디터 데이터 빌드 — `TerrainComponent`와 같은 용도: Undo 스냅샷·Tryout·Duplicate·레벨 저장 행).
  - 형식 `TerrainCollisionDataFormat`은 판 번호 2다. 판 1에는 지형 머티리얼이 정한 물리 머티리얼과 번호, map의 해시(4.7.4절)가 없고, 없음으로 읽는다. 손상은 `CorruptData`, 새 판은 `Unsupported`이고, 어느 경우든 데이터를 비운다. 0 byte는 데이터 없음이다.
  - UE도 이 데이터를 저장하므로 여는 데 다시 만들지 않는다(재질 값이 낡았으면 5의 재질 갱신이 고친다).
  - 게임 빌드는 TN12 쿠킹 데이터가 올 때까지 데이터가 없어 body가 없다.
- **생성 기본**(UE 생성자 `LandscapeCollision.cpp:2496–2503`): profile `BlockAll`, overlap 사건 없음, 그림자 끔, Mobility Static, 내비 관여 켬, occluder 켬, cull distance volume 무시.
- **등록.**
  - 규칙은 `TerrainComponent`와 같다(2.2절 TN2b: 주인 proxy 검사, root 붙이기, 상대 transform 맞춤).
  - 지형 색인에 충돌 칸 테이블 `TerrainInfo::FindCollisionComponent(key)`를 둔다(UE `XYtoCollisionComponentMap`). 같은 칸 두 번과 `componentSizeQuads` 배수가 아닌 `sectionBase`는 색인에 넣지 않고 Error를 남긴다. 다만 칸을 가진 짝이 파괴 대기면(`DestroyComponent` 뒤 정리 전 — Rocks는 다음 Tick에 등록을 해제한다) 새 짝이 그 칸을 넘겨받는다(UE `DestroyComponent`는 그 자리에서 등록을 해제하므로 같은 흐름에서 다시 만든 짝이 들어간다 — 개정 87). 옛 짝의 해제는 칸이 자기 것일 때만 칸을 비운다. 렌더 칸 테이블(2.7절)과 같이 component 등록 자체는 막지 않는다 — 데이터가 있으면 body도 생긴다. 이런 component는 도구가 만들지 않고, 손으로 고친 레벨에서만 나온다(개정 80 — 리뷰).
  - 짝은 같은 칸 키의 `TerrainComponent`다. UE는 서로 참조(`RenderComponentRef`·`CollisionComponentRef`)를 저장하지만, Rocks는 색인으로 찾는다(복제·Tryout에서 참조를 고칠 일이 없다).
- **주인 값.** proxy의 충돌 공유 속성(2.5절) 가운데 component 값인 것을 `TerrainSharedCollisionSettings`로 묶어 렌더 값(TN2b)과 같은 때(등록, proxy 편집·편집 취소·undo·redo 뒤)에 넣는다:
  - `bodyCollision`(`BodyCollisionDefaults` — profile·충돌 켬·object type·응답, UE `Proxy->BodyInstance`에서 읽는 값 — `LandscapeCollision.cpp:320–352`)은 `UseExternalCollision`으로 넣는다.
  - `generateOverlapEvents`는 `SetGenerateOverlapEvents`로 넣고, 값이 바뀌었으면 `UpdateOverlaps`를 부른다. UE는 이 값이 바뀌면 충돌 component를 다시 만들어 등록이 겹침을 다시 구하므로 같은 결과다(Rocks setter는 값만 바꾼다 — 리뷰 m4).
  - 넣을 값이 component의 지금 값과 같으면(실효 profile 이름, Custom이면 충돌 켬·object type·응답) 넣지 않는다. proxy 편집마다 모든 component에 다시 넣어 body 갱신과 없는 profile Warning이 반복되지 않게 한다(개정 80).
  - 넣기는 에디터 데이터 빌드에서만 한다. 게임 빌드는 저장된 component 충돌 값(기반 `PrimitiveComponent` 리플렉션 필드)을 쓴다 — 렌더 값(TN2b)과 같은 규칙이다. UE는 런타임에도 `Proxy->BodyInstance`를 읽는다(`LandscapeCollision.cpp:320–352`). 저장 값이 편집 때 넣은 값이라 결과는 같다(개정 80).
  - 데이터를 만들 때 쓰는 값(`defaultPhysicalMaterial` — `SoftObjectRef<PhysicalMaterial>`, `collisionMipLevel`·`simpleCollisionMipLevel`)은 넣지 않는다. 바뀌면 5의 Collision 예약을 낸다.

**2. body 형상**(`BuildBodyGeometry`·`BuildTriangleMaterials` — UE `OnCreatePhysicsState` `:363–540`, `ResolveMaterials` `:1259–1301`).

- 데이터가 없으면 원소가 없다(body 없음).
- **복잡 원소**:
  - 표본 수 N = `collisionSizeQuads` + 1, `sampleScale` = (`collisionScale`, `collisionScale`, 1/128), 칸 재질은 `cellMaterials` 앞부분.
  - 질의 역할: `complexQuery` 참, `simpleQuery` = (`simpleCollisionSizeQuads` == 0)(UE `:418–450`).
- **단순 원소**(`simpleCollisionSizeQuads` > 0):
  - N = `simpleCollisionSizeQuads` + 1, 표본 간격 = `collisionScale` × `collisionSizeQuads` / `simpleCollisionSizeQuads`(UE `:385`), 칸 재질은 `cellMaterials` 뒷부분.
  - `simpleQuery`만 켠다.
- **`BuildTriangleMaterials`**는 `materials`의 `BodyMaterial` 값을 그대로 낸다. body override 재질(`bodySettings.physMaterialOverride`)이 있어도 칸 재질 테이블은 그대로다. UE는 지형 칸 재질에 override를 쓰지 않는다(`SetMaterials` `:425`·`:447` — 리뷰 m6). 기반 규칙(override면 테이블을 비움)과 다르므로 재정의에서 밝힌다.
- **칸 재질 정하기**(데이터를 만들 때 — 4). 두 원소가 재질 테이블 하나를 나눠 쓴다. 복잡 다음 단순 순서로 칸을 행 우선으로 훑는다. 칸 값은 왼쪽 위 정점의 우세 layer d로 정한다:
  - d가 구멍 layer(`componentLayerInfos[d]` == `EngineTerrainHoleLayerId`)면 `HeightfieldHoleMaterial`(255)이다.
  - 아니면 재질은 그 layer info의 `physicalMaterial`이다. 없거나 d = 255이거나 우세 layer가 비었으면 proxy `defaultPhysicalMaterial`, 그것도 없으면 엔진 기본(빈 id)이다.
  - 칸 번호는 재질 id를 테이블에 처음 나온 순서로 더한 번호다(UE `AddUnique`).
- **거울 scale.** Rocks는 높이와 칸 재질을 모두 그대로 넣고 음수 scale은 물리 형상 scale이 받는다(물리 12.2절 — 거울 scale 시험). UE는 Chaos에 거울 부호를 넘기면서(`:411`·`:465` — 단순 형상 `:443`은 넘기지 않는다) 재질 열만 뒤집는다(`bIsMirrored` `:1245`·`:1266`, 높이는 `:1319`에서 그대로). 옛 처리가 남은 불일치라(물리 12.1절) 따르지 않는다. 거울 지형에서는 칸 재질이 UE와 열 방향으로 다르다(리뷰 m2).
- **UE 에디터 전용 형상**(`EditorHeightfieldGeometry` — 비게임 World의 Visibility 채널 전용, 구멍 없음)은 두지 않는다(TND12·TND14).

**3. 물리 반영**(`SetCollisionData`).

- 등록돼 있고 body가 있으며 원소 구성(원소 수·각 N)이 같고 에디터 데이터 빌드이면, 바뀐 원소만 `PhysicsScene::ReplaceHeightfield`로 바꾼다(물리 PH13c — 정적 body 재생성 없음, 잠든 body를 깨우지 않음). 재질 테이블이 바뀌었으면 `RefreshBodyContactMaterial`(protected — 삼각형 재질 테이블을 다시 넣는다)을 부른다. `ReplaceHeightfield`는 Release에서 `Unsupported`라(`PhysicsScene.h:151–154`) 이 길은 에디터 데이터 빌드 전용이다.
- 그 밖(원소 구성이 다름·body 없음·다른 빌드)은 `Component::RecreateSystemStateNow(SystemStateKind::Physics)`로 물리 상태를 다시 만든다.
- 반영 뒤 `UpdateOverlaps`와 내비 알림(`NotifyNavigationDataChanged`)을 부른다(`UpdateBodyGeometry`와 같은 뒤처리).
- 바꾸기 실패는 Warning(`BodyShapeUpdateFailed` 코드)을 남기고 다시 만들기로 넘어간다. 다시 만들기 실패는 기반이 Warning `SystemStateRecreateFailed`를 남기고 body 없이 둔다. 물리 상태를 만들거나 지우는 중에 다시 들어온 반영(`Busy`)은 지형이 같은 코드로 Warning을 남긴다. 어느 경우든 데이터는 새 값이고 다음 반영이 다시 맞춘다(개정 80 — 리뷰).

**4. 데이터 만들기**(`TerrainTools` `TerrainCollisionBuild` — UE `LandscapeEdit.cpp:1476–1990`).

- **소스.** 새 접점 `TerrainCollisionSource`(에디터 데이터 빌드, `TerrainPaintLayerSource`와 같은 수명·스레드 규칙 — 리뷰 B2·B3):
  - `FindLayer(layerInfo, out)` → `TerrainCollisionLayer`(`minimumCollisionRelevanceWeight`, `physicalMaterial` `AssetId`).
  - `FindBodyMaterial(physicalMaterial, out)` → `BodyMaterial`(에디터는 에셋을 불러 `ReadPhysicalBodyMaterial`, 시험은 테이블).
  - 에디터 구현은 `TerrainEditor`가 칠 layer 소스와 같은 에셋 길로 둔다. 실패는 그 component 충돌을 그대로 두고 Error와 예약 되돌림이다(weight 소스 실패와 같다). 단, 물리 재질 읽기 실패는 그 항목만 기본 재질과 Warning `PhysMaterialUnresolved`다(메시 슬롯과 같다).
  - 구멍 layer(`EngineTerrainHoleLayerId`)는 `FindLayer`로 묻지 않는다. 문턱(170)만 쓰고 재질은 구멍 번호라 layer 값이 쓰이지 않는다(개정 81).
  - `FindBodyMaterial`이 돌려준 값은 `IsValidBodyMaterial`이고 `source`가 물은 id여야 한다. 아니면 읽기 실패(`InvalidArgument`)와 같이 다룬다. 빈 id(엔진 기본)는 묻지 않고 `BodyMaterial{}`이다. 테이블의 id마다 한 번만 묻는다(개정 81).
  - 읽기 실패 항목의 값은 `BodyMaterial{}`(source 빈 id — 물리가 실제로 쓰는 엔진 기본 재질, hit 결과도 기본)이다. 테이블 칸은 재질 id별로 따로 남는다(칸 번호는 그대로 `AddUnique` 순서 — 개정 81).
  - 이 Warning에는 재질 id만 있다. 부르는 쪽(병합 처리)이 component를 알리는 `LogContextScope`를 둔다. 만들 때마다 다시 남긴다(깨진 물리 재질은 고칠 때까지 병합마다 되풀이된다 — 개정 82).
- **mip.** clamp(`collisionMipLevel`, 0, CeilLogTwo(SSQ + 1) − 1)다(UE `:5389–5390`). 단순 mip도 같다. UE는 저장 값 자체를 clamp하지만(`:6735–6741`) Rocks는 저장 값을 두고 쓸 때 clamp한다(결과는 같다, 크기 셋이 바뀌어도 사용자 값이 남는다 — 리뷰 m8). 단순 형상은 단순 mip > 복잡 mip일 때만 둔다.
- **크기**(UE `FCollisionSize` `:1476–1482`): subsection 정점 수 = (SSQ + 1) >> mip, `collisionSizeQuads` = NS × (그 값 − 1), `collisionScale` = CSQ / `collisionSizeQuads`(float).
  - 크기 계산은 `TerrainCollisionBuild::Sizes(texels, collisionMipLevel, simpleCollisionMipLevel)` → `TerrainCollisionSizes`(clamp한 두 mip·`collisionSizeQuads`·`simpleCollisionSizeQuads`·`collisionScale`)로 따로 둔다. 열기 검사(5)가 짝 데이터 크기를 지금 proxy mip과 비교할 때 같은 값을 쓴다(개정 81).
- **높이**(`UpdateCollisionHeightBuffer` `:1757–1829`):
  - 병합 높이·법선으로 heightmap mip 사슬을 만든다(`TerrainRenderData::BuildHeightmapMips` — 렌더 데이터와 같은 사슬). 만들기 입력은 이 사슬 자체다. 병합 bounds 처리가 이미 만드는 사슬을 그대로 넘겨 두 번 만들지 않는다(개정 81).
  - mip의 texel (subX × subVerts + vx, subY × subVerts + vy)를 충돌 정점 (subX × (subVerts − 1) + vx, …)에 R << 8 | G로 넣는다.
  - subsection은 행 우선 순서이고 공유 경계는 뒤 subsection이 덮는다(UE 반복 순서). mip 0은 병합 높이와 같다.
- **우세 layer**(`UpdateCollisionLayerData`·`UpdateDominantLayerBuffer` `:1831–1908`):
  - 후보는 component `weightmapLayerAllocations` 순서의 layer 가운데 layer info가 있는 것이고, 그 순서가 `componentLayerInfos`가 된다.
  - 입력은 `weightmapLayerAllocations` 순서의 (layer info id, 병합 weight 평면) 목록이다. 빈 id는 후보가 아니다(UE `LayerInfo != nullptr`).
  - 후보마다 병합 weight 평면을 texel 배치에 넣고 `TerrainRenderData::GenerateMips(Weightmap)`로 같은 mip을 만들어 읽는다(weightmap channel의 mip과 같다 — channel마다 따로 평균하므로 후보 넷씩 한 사슬의 channel에 넣어 `BuildWeightmapMips`로 만든다, 개정 81).
  - 정점마다 우세 = 255, weight = 0에서 시작해 후보를 차례로 본다:
    - 구멍 layer는 weight > 170(`TerrainHoleWeightThreshold`)이면 무조건 이긴다.
    - 다른 layer는 weight > 지금 우세 weight이고 weight ≥ uint8(`minimumCollisionRelevanceWeight` × 255)(버림)이면 이긴다. 같은 weight면 앞 layer가 남는다.
  - 후보가 없으면 테이블과 우세 layer를 모두 비운다.
- 단순 데이터는 단순 mip으로 같게 만든다. 칸 재질·재질 테이블은 2의 규칙으로 정하고 `FindBodyMaterial`로 값을 푼다.
- 입력 오류(무효 texels·사슬 길이·평면 길이, layer 값 `minimumCollisionRelevanceWeight`가 유한한 [0, 1] 밖, 후보 254개 초과 — 소스에 묻기 전에 확인, 개정 82)는 `InvalidArgument`이고, 만든 데이터가 `TerrainCollisionData::Validate`를 어기면 그 오류다. 범위 밖 mip은 오류가 아니라 clamp다. 실패하면 출력 데이터는 쓰지 않는다(일부만 채워졌을 수 있다 — 호출자는 임시 데이터에 만들고 성공했을 때만 짝에 넣는다, 개정 81).

**5. 갱신 시점**(`TerrainTools`·`TerrainEditor`).

- **만들기.** `TerrainCreate`가 component마다 같은 proxy에 충돌 component 짝을 더한다(spawn prepare 안). 데이터는 첫 병합이 채운다.
- **병합.** `TerrainWorldMerge::Process`(인자에 `TerrainCollisionSource` 추가)는 Heightmap·Weightmap·Collision 예약을 처리한 component마다 충돌 데이터를 다시 만들어 지금 데이터와 다르면(재질 테이블 값 포함 — 리뷰 M2) 짝에 넣는다.
  - 높이를 미룬 component(`deferFieldWrites` — Heightmap 예약을 되돌린 것)는 충돌도 미룬다. 그래서 획 중 경계 값이 바뀌는 component의 충돌은 미룬 처리(놓은 뒤)에 따라온다. UE도 획 중(`Update_Heightmap_Editing`)에는 에디터 형상만 고치고 쓰는 형상은 획 끝(`All_Modes` → `RecreateCollision`)에 다시 만든다.
  - **처리 단계(TN3c1 세부 — 개정 83).** 단계 순서는 높이 → 법선 → bounds → weight → 배치 → **충돌**이다. 충돌을 다시 만드는 component는 Collision 예약을 받았거나, 높이를 병합했거나(bounds까지 실패 없음), weight를 병합했거나, 배치 필드를 쓴 것이다(우세 layer는 배치 순서를 따른다). 그 가운데 실패(heightsFailed·weightsFailed)나 미룸(heightsDeferred·weightsDeferred)이 있는 component, 그리고 Heightmap 예약인데 높이를 병합하지 못했거나 Weightmap 예약인데 weight를 병합하지 못한 component(칠 layer 소스 실패처럼 병합 단계 자체의 실패 — 개정 84 리뷰 반영)는 만들지 않고 Collision 예약을 되돌린다(다음 처리가 만든다). 낡은 높이·weight로 충돌을 만들지 않는다.
  - 입력: heightmap 사슬은 충돌 단계가 component마다 merged 높이·법선으로 scratch에 다시 만든다(개정 84 — bounds 단계 사슬을 component마다 남겨 두면 전체 병합 때 큰 지형에서 수백 MB를 붙잡는다. 저장 실패를 삼킬 자리도 없어진다). 칠 layer는 component `weightmapLayerAllocations` 순서이고, 평면은 `merged.weights`에서 같은 layerInfo를 찾는다. 배치에 있는데 평면이 없으면 배치와 병합 결과가 어긋난 것이라 `InvalidArgument` 실패다(조용히 0으로 두지 않는다). 이때 Error는 둘이다: 어느 layer 평면이 없는지 알리는 것과 단계 실패(`collision`) 공통 Error다. mip·기본 물리 재질은 그 component의 proxy(`TerrainInfo::ComponentProxy`) 값이고, `cachedLocalBox`는 component 필드다(bounds 단계가 쓴 뒤 읽는다 — UE도 component 값을 옮긴다).
  - 만들기는 임시 데이터에 하고 `LogContextScope("TerrainComponent", component 이름)` 안에서 부른다(재질 Warning에 component가 붙는다 — 개정 82). 짝에 데이터가 없거나 `SameAs`가 아니면 `SetCollisionData`로 넣는다. 결과 수는 `TerrainMergeOutcome::collisionComponents`(넣은 component 수)다.
  - 실패(만들기·넣기·소스)는 그 component의 Error 로그(단계 `collision`)·첫 오류·Collision 예약 되돌림이다. 충돌은 `NotifyMergedDataChanged` 대상이 아니다(렌더와 World 질의는 merged를 읽는다). 종류에 Collision이 들어 있으면 `InvalidArgument`로 거부한다(개정 84).
  - 인자 순서는 `Process(world, terrainGuid, paintLayers, collision, access, options)`다.
  - 에디터 소스는 `TerrainEditorCollisionSource`(`TerrainEditor`)다. `FindLayer`는 칠 layer 소스처럼 layer info 패키지를 열어 대표 `TerrainLayerInfo`의 `minimumCollisionRelevanceWeight`와 `physicalMaterial`(hard 참조 — 같이 상주한다)을 읽는다. 물리 재질은 `PhysicalMaterial`로 풀어 그 `Id()`를 돌려준다(null 참조는 빈 id, 다른 클래스·대표 에셋이 아니면 `InvalidArgument`). `FindBodyMaterial`은 패키지를 열어 대표 에셋을 `ReadPhysicalBodyMaterial`로 읽는다(다른 클래스도 `InvalidArgument` — 두 함수가 같은 코드를 쓴다, 개정 84). 실패하면 out을 바꾸지 않는다. 패키지 열기는 칠 layer 소스와 같은 private 도우미를 쓴다. `TerrainEditorMerge`가 생성자에서 빌리고 편집 World 서비스가 칠 layer 소스와 함께 갖는다.
  - 짝이 없으면 Warning을 남기고 건너뛴다. 병합은 데이터 처리라 구조 변경(component 더하기)을 하지 않는다 — 구조 변경은 기록되는 단계여야 한다(리뷰 M3). 짝째 더하기는 만들기와 component 추가 도구(TN7)가, 짝째 지우기는 component 삭제 도구(TN6·TN7)가 한다(리뷰 m9). legacy 레벨(TN3 전에 만든 짝 없는 지형)은 고려하지 않는다.
- **새 예약 종류 `TerrainMergeKind::Collision`(4).** 높이·weight 병합 없이 충돌만 다시 만든다.
  - `TerrainProxy::AfterEdit`·`AfterUndo`(에디터 데이터 빌드)가 `collisionMipLevel`·`simpleCollisionMipLevel`·`defaultPhysicalMaterial` 값이 바뀐 것을 보면 그 proxy의 component 전체에 예약한다(UE `RecreateCollisionComponents` `:6092–6104`, `ChangedPhysMaterial` `:6088–6090`·`:6255`). 진행 중 미리보기 편집은 예약하지 않는다(UE `Interactive` 제외). 바뀜은 proxy가 마지막으로 예약한 값과 비교한다.
  - layer info 변경(`physicalMaterial`·`minimumCollisionRelevanceWeight`)은 이미 그 layer를 쓰는 지형의 weight 전체 병합을 예약하므로(`ReservePaintLayersChanged` — 5.7절 TN2d4c3) 충돌도 다시 만든다. 재질만 바뀌어도 재질 테이블 비교가 잡는다.
  - 물리 재질 에셋 변경: 같은 패키지 변경 알림(셸 `packagesChanged`)에서, 바뀐 패키지가 어느 충돌 component의 `materials`에 있으면 그 지형에 Collision 전체 예약을 한다(`ReservePhysicalMaterialsChanged` — UE는 물리 재질 값이 Chaos 재질 handle로 공유되어 바로 반영된다).
  - **TN3c2 세부(개정 85).**
    - proxy는 마지막으로 예약한 충돌 값(`collisionMipLevel`·`simpleCollisionMipLevel`·`defaultPhysicalMaterial` id)을 리플렉션 밖 편집 전용 값으로 기억한다. 등록(`OnFrameworkComponentsRegistered`) 때 지금 값으로 맞춘다(예약하지 않는다 — 열 때 데이터와 값이 어긋난 것은 TN3c3 열기 검사가 잡는다).
    - `AfterEdit`는 `Interactive`이고 취소가 아닌 편집을 건너뛴다(UE `ChangeType != Interactive` `:6101`). 취소는 값이 되돌아와 기억 값과 같으니 예약하지 않는다. `AfterUndo`는 늘 비교한다.
    - 지금 값이 기억 값과 다르면 그 proxy의 `TerrainComponents` 가운데 지형 색인 칸 테이블에 든 것마다 `RequestMerge(terrainGuid, component, Collision)`를 하고 기억 값을 지금 값으로 바꾼다. 예약이 하나라도 실패하면 나머지 component는 예약하고 Error 로그를 남긴 뒤 리플렉션 밖 실패 마커를 켠다. 일부만 예약됐으면 기억 값만으로는 어긋남을 알 수 없으므로, 마커가 켜진 동안 다음 편집·undo는 값과 상관없이 다시 예약한다(성공하면 기억 값을 맞추고 마커를 끈다). 지형 색인이 없는 World(게임 World)는 아무것도 하지 않는다. 색인에 그 지형이 없거나 칸 테이블 밖 component는 병합을 처리할 곳이 없어 건너뛴다(색인에 지형이 없으면 기억 값만 맞춘다 — 지형에 들 때 TN3c3 열기 검사가 데이터를 맞춘다).
    - 처리기(`TerrainEditorMerge`) 관찰자는 proxy(주인·region — region은 새 분류 `Proxy`)의 편집(진행 중 미리보기 제외)·undo를 보면 예약이 남아 있을 때 새 예약 마커를 켠다(`NoticeRequests`). 값이 그대로인(changed가 아닌) Commit도 쓰기가 있는 proxy면 같다(`NoticeProxyEdit` — 끌기를 놓는 Commit은 마지막 갱신과 같은 값이면 changed가 아니지만, proxy hook은 진행 중 미리보기에서 건너뛴 충돌 값 변경을 그때 예약한다). proxy hook이 관찰자보다 먼저 불려(편집 `AfterEdit`, undo `AfterUndo`) 예약이 이미 들어 있다. 이 마커가 없으면 Transaction 밖 편집과 region undo의 Collision 예약을 Tick·undo 처리 지점이 보지 못한다.
    - `TerrainEditorMerge::ReservePhysicalMaterialsChanged(packages)`: 지형마다 칸(`ComponentsInRowMajorOrder`)의 충돌 짝 데이터가 packages 중 하나를 쓰거나 요청했으면 `RequestFullMerge(guid, Collision)`를 하고 새 예약 마커를 켠다. "쓴다"는 재질 테이블(`materials[].source`, 빈 id 제외)이다. "요청했다"는 칸 proxy의 `defaultPhysicalMaterial`과 데이터 칠 layer info(`componentLayerInfos` — 충돌 소스 `FindLayer`)의 물리 재질이다. 읽지 못해 엔진 기본으로 대체된 재질은 재질 테이블 source가 비어 있어(hit 결과에 없는 에셋을 내지 않는다 — 메시 슬롯과 같다) 이것으로 잡는다(그 에셋을 나중에 만들거나 고친 경우 — UE는 빠진 에셋이 생겨도 충돌을 다시 만들지 않는다, Rocks가 더 한다). packages가 비면 "모름"이라 충돌 데이터가 있는 지형 모두다. layer info 읽기 실패와 예약 실패는 Warning이다. 편집 World 서비스의 `PackagesChanged`가 `ReservePaintLayersChanged` 다음에 부른다(알림 안에서는 예약만).
    - layer info의 물리 재질·최소 weight만 바뀐 경우는 새 코드 없이 `ReservePaintLayersChanged`의 weight 전체 병합이 충돌 단계로 이어진다(시험으로 확인한다).
- **기록하지 않음.** 충돌 데이터는 Transaction이 기록하지 않는다(UE 데이터 갱신도 기록하지 않는다 — 1). undo·redo 뒤 병합 처리(TN2d4)가 다시 만든다. 기록되는 리플렉션 필드는 `sectionBase`뿐이라 어긋남이 없다.
- **열기 검사**(`CheckOpenedTerrains` — TN2e). 짝 없는 component는 짝을 만들고, 짝만 남은 칸은 짝을 없앤다(UE와 같다 — 아래). 데이터가 없거나 크기가 지금 proxy mip과 다른 짝은 Collision 예약을 한다.
  - **TN3c3 세부(개정 86).** 짝 맞추기는 UE `ALandscapeProxy::PostLoad`(`L/Private/Landscape.cpp:4877–4884` — 편집 데이터 빌드에서 render·충돌 component 수가 다르거나 짝 없는 쪽이 있으면 `RecreateCollisionComponents`)와 같은 결과를 Rocks 색인으로 낸다. 크기·재질 값 비교는 Rocks 고유다(Rocks는 충돌 데이터를 저장하므로 저장 뒤 바뀐 값과 어긋날 수 있다 — UE는 열 때 크기·재질을 비교하지 않는다). 지형마다 겹친 정점 맞춤 뒤(맞춤이 묶음 열기에 실패해 건너뛴 지형은 빼고 — 아래) 먼저 proxy(주인과 region)마다 붙은 충돌 component를 보고, 이어서 칸 테이블의 component를 행 우선(`ComponentsInRowMajorOrder`)으로 본다. UE 다시 만들기가 proxy가 가진 충돌 component를 모두 버리고 render component마다 새로 만드는 것과 같은 결과다(개정 87 — 리뷰).
    - 짝 없음(위에서 버린 짝 포함): component의 proxy(`ComponentProxy`)에 `TerrainCollisionComponent`를 미뤄 추가하고(EngineRuntime 17.10절) sectionBase와 상대 자리를 component와 같게 둔 뒤 등록하고, 색인 칸에 그 짝이 들었는지 확인하고(아니면 없애고 실패) Collision 예약을 한다(만들기 짝 TN3c1과 같은 값). 지형마다 Warning 하나다(개수와 첫 칸 키 — "N collision components were missing and are created"). 만들기 실패는 Warning이고 나머지 칸은 계속한다.
    - 버릴 충돌 component: proxy에 붙은 충돌 component 가운데 (1) 충돌 칸 테이블에 없는 것(같은 칸 두 번째 — 4.6절 1, 색인에 넣지 못한 것), (2) 같은 칸 키에 `TerrainComponent`가 없는 것(짝만 있음), (3) 칸의 `TerrainComponent`와 proxy가 다른 것(다른 proxy의 칸에 붙은 짝 — body가 엉뚱한 Actor 자리를 따른다)을 `DestroyComponent`로 없앤다(UE 다시 만들기가 버리는 것과 같다). (3)과 짝을 잃은 칸은 아래 "짝 없음"으로 새 짝을 얻는다(파괴 대기 짝의 칸은 새 짝이 넘겨받는다 — 4.6절 1). 지형마다 Warning 하나다("N collision components without a matching terrain component are removed"). 실패는 Warning이다.
    - 크기: 칸 proxy(`ComponentProxy` — 주인 또는 region)의 `collisionMipLevel`·`simpleCollisionMipLevel`로 `TerrainCollisionBuild::Sizes`를 구해 데이터의 `collisionSizeQuads`·`simpleCollisionSizeQuads`와 비교한다. 데이터가 없거나 다르면 Collision 예약이다(proxy 값을 바꾼 뒤 예약 없이 저장된 레벨 — 색인 밖에서 바꾼 값, 실패 마커가 켜진 채 저장 등).
    - 재질 값: 데이터 재질 테이블에서 source가 있는 항목마다 충돌 소스 `FindBodyMaterial`로 지금 값을 읽어 저장된 값과 다르면 Collision 예약이다(데이터는 재질 값을 사본으로 갖는다 — 닫힌 동안 물리 재질 에셋을 고친 경우). 읽기 실패는 예약이다(다시 만들기가 엔진 기본으로 대체하고 Warning을 남긴다). 엔진 기본(빈 source)과 칠 layer info 값(최소 weight·물리 재질)은 열 때 비교하지 않는다 — 열린 동안의 변경은 `ReservePaintLayersChanged`·`ReservePhysicalMaterialsChanged`가 잡는다(UE 충돌은 물리 재질을 객체 참조로 가져 열 때 비교할 값이 없다).
    - 짝을 만들거나 없앴거나 예약이 하나라도 있으면 그 지형은 맞춘 지형과 같이 다룬다: 만든·없앤 짝의 proxy와 예약한 component를 `MarkPackages`로 두고(충돌 데이터는 레벨 행에 저장된다 — 다음 저장에 새 데이터가 들어간다) 검사 끝의 `ProcessPending`이 처리한다. 예약 실패는 Warning이다(나머지 component는 계속).
    - 겹친 정점 맞춤(위 TN2e)이 묶음 열기에 실패해 그 지형을 건너뛰었으면(Warning "was not checked at level open" 하나) 짝도 보지 않는다. 편집 데이터를 열지 못한 지형은 병합 처리도 실패하므로 예약해도 Error만 늘고, 짝을 만들거나 없애도 고칠 수 없다.
  - **시험(TN3c3).**
    - 처리기 단위(`TerrainEditorCollisionOpenTests.cpp`): 기록 없는 구간에서 `CheckOpenedTerrains`를 부른다. 맞는 지형은 예약·dirty 없음·Warning 0. 데이터를 비운 짝, proxy mip을 hook 없이 바꾼 지형, 소스 재질 값을 바꾼 지형은 다시 만들어 크기·재질 값이 맞는다. 짝을 없앤 component는 Warning 1과 함께 새 짝이 생겨 데이터가 채워지고, 다른 칸 키로 옮긴(짝만 남은) 충돌 component는 Warning 1과 함께 없어진다.
    - 저장·다시 열기(`TerrainEditorWorldServiceTests.cpp` — TN2e 시험 장치): painted 지형과 region을 병합하고 저장 → 닫기 → 다시 열기. 칸마다 충돌 데이터 byte(`TerrainCollisionDataFormat`)가 같고 병합 예약 없음·레벨 깨끗. proxy mip을 hook 없이 바꾸고 저장한 레벨은 다시 열면 열기 검사가 새 크기로 만들고 레벨이 dirty이며, 다시 저장 → 다시 열기는 깨끗하다.
    - Tryout(`TerrainTryoutCopyTests.cpp`): 칸마다 충돌 짝(데이터 있음)을 단 지형을 Tryout World(물리 subsystem 포함)에 복제하면 짝이 색인에 들고 데이터 byte가 같으며, 아래로 쏜 trace가 편집 World와 같은 높이에 맞는다.
- **TND12(개정 78 정정).** Rocks에는 편집 중 형상이 따로 없다. 병합이 충돌을 다시 만들 때 쓰는 형상을 `ReplaceHeightfield`로 바꾼다(미룬 component는 미룬 처리 때). 붓 trace는 편집 높이와 직접 교차하므로(TND14) 형상 갱신을 기다리지 않는다. 획 중 갱신이 느린지는 TN7 도구에서 재고, 느리면 UE `Update_*_Editing_NoCollision`처럼 획 중 미루기 마커를 그때 더한다.
- **들이지 않는 것.** `bBakeMaterialPositionOffsetIntoCollision`(머티리얼 WPO를 충돌에 굽기)과 렌더 물리 머티리얼(`PhysicalMaterialRenderData`)은 이 단계 밖이다. TN15e가 더한다([4.7절](04-MaterialCollision.ko.md)).

**6. 질의**(TN3d — 4.4절 테이블의 둘, UE `ALandscapeProxy::GetHeightAtLocation`·`GetPhysicalMaterialAtLocation` `:2714–2760`, `ULandscapeHeightfieldCollisionComponent::GetHeight`·`GetPhysicalMaterial` `:2528–2600`).

- 소스 enum `TerrainHeightfieldSource`는 None·Simple·Complex다(Editor는 없다 — 2). Simple인데 단순 형상이 따로 없으면 값이 없다(UE와 같다 — 단순 형상 포인터가 null).
- **component 찾기.** world 점을 frame 역변환해 칸 키(floor(x / CSQ), floor(y / CSQ))의 충돌 component를 고른다. 없거나 데이터가 없으면 값이 없다.
- **`GetHeightAtLocation(location, source = Complex) → Optional<double>`.**
  - component 로컬 (x, y)를 원소 격자 좌표(÷ 표본 간격)로 바꾸고 격자 안으로 clamp한다(Chaos `FlatGrid.Clamp`).
  - 그 원소 높이를 칸 삼각형 보간한다. 대각선과 식은 `TerrainHeightQuery::SampleHeightAt`과 같다(4.4절 TN1f). 구멍 칸도 값을 준다.
  - 로컬 높이((h − 32768) / 128)를 component transform으로 world Z로 바꾼다. UE도 형상 scale(`SetScale(… LANDSCAPE_ZSCALE …)` `:388`·`:411`)과 `GetPointsScaled`(Chaos `HeightField.cpp:921–937`)로 같은 world Z를 준다.
  - UE와 다른 점 하나: UE는 격자 좌표에 component 로컬 좌표를 그대로 넣어 mip > 0이면 `collisionScale`만큼 어긋난다(물리 재질 질의도 같다). Rocks는 표본 간격으로 나눈다. 그래서 mip 0 복잡 소스는 TN2c2b `HeightAtLocation`과 같은 값이다(리뷰 m1).
- **`GetPhysicalMaterialAtLocation(location, source) → Optional<AssetId>`.**
  - 같은 칸(clamp)의 재질 번호다. 구멍·테이블 밖이면 값이 없다.
  - 값은 테이블의 물리 재질 에셋 id다. 빈 id는 엔진 기본 재질이다(UE `GEngine->DefaultPhysMaterial`).
- 게임 빌드의 소스(쿠킹 충돌)와 `TerrainWorldSubsystem::SampleHeight`의 게임 소스는 TN12다.
- **TN3d 구현 세부**(개정 88).
  - 계산은 `TerrainWorldSubsystem::CollisionHeightAtLocation`·`CollisionPhysicalMaterialAtLocation`(지형 GUID·world 점·소스)이 하고, `TerrainProxy`의 두 함수는 자기 `terrainGuid`로 그것을 부른다. UE처럼 지형 정보의 충돌 칸 테이블에서 찾으므로 같은 지형의 어느 proxy에서 불러도 같은 값이다. World에 붙지 않은 proxy는 값이 없다.
  - 역변환과 world Z는 지형 frame(`TerrainToWorld`와 같은 값)으로 한다. 충돌 component transform은 frame에 `sectionBase`만큼 옮긴 것이라 UE의 component transform과 같은 결과다. 그래서 frame 함수(`FrameOf`)는 에디터 데이터 빌드 밖으로 옮겨 모든 빌드에 둔다(`TerrainToWorld` 공개 함수는 그대로 에디터 데이터 빌드만).
  - 격자 칸 번호는 clamp한 격자 좌표의 floor를 마지막 칸으로 자른 값이고, 칸 안 비율은 그 칸에서 잰다 (마지막 정점은 마지막 칸의 비율 1). UE는 마지막 정점에서 칸을 자르고 비율을 0으로 두어(Chaos `ClampIndex`·`Frac`) 바로 앞 정점 높이를 주고, 재질은 칸 번호를 자르지 않아 테이블 밖(값 없음)이 된다. Rocks는 칸 키로 component를 고르므로 로컬 x·y가 늘 [0, CSQ)라 이 차이는 나오지 않는다.
  - 시험: Terrain `Terrain_CollisionQuery*` 4(삼각형 보간·body ray 일치, 칸 재질·구멍, 형상 고르기·빗나감·다른 component, 회전·이동 frame), TerrainTools `TerrainTools_WorldMergeCollisionQuery*` 2(mip 0 복잡 = `HeightAtLocation`, mip > 0 복잡·단순 정점 값).

**7. 시험.** 12.1절 충돌 행.
