# 지형 — 4. 충돌·물리 머티리얼·질의·내비

[목차](README.ko.md)

## 4. 충돌·물리 머티리얼·질의·내비

### 4.1 UE 5.8 방식(확인한 사실)

1. **충돌 component.** 렌더 component마다 `ULandscapeHeightfieldCollisionComponent` 하나(`Within=LandscapeProxy` — `L/Classes/LandscapeHeightfieldCollisionComponent.h:40`). 렌더 component와 서로 가리킨다(`RenderComponentRef` — `:97`, `CollisionComponentRef` — `LandscapeComponent.h:525`).
2. **해상도와 단순·복잡 구분.** 복잡 충돌은 heightmap mip `CollisionMipLevel`, 단순 충돌은 `SimpleCollisionMipLevel`이다. `CollisionSizeQuads` = 그 mip의 subsection quad 수 × subsection 수, `CollisionScale` = `ComponentSizeQuads / CollisionSizeQuads`(`L/Private/LandscapeEdit.cpp:1730–1732`). 단순 충돌 배율 = `CollisionScale × CollisionSizeQuads / SimpleCollisionSizeQuads`(`L/Private/LandscapeCollision.cpp:385`). 단순·복잡은 채널이 아니라 **shape filter 표지**로 나뉜다: 단순 형상을 따로 만들지 않으면 heightfield 하나가 SimpleCollision·ComplexCollision 표지를 모두 갖고, 따로 만들면 복잡 형상은 Complex만, 단순 형상은 Simple만 갖는다(`LandscapeCollision.cpp:418–450`). 질의가 trace-complex인지, 시뮬레이션인지가 어느 형상을 볼지 정한다. Pawn·Visibility는 렌더 충돌 보기 대응일 뿐이다(`LandscapeRender.cpp:1607–1608`). 높이 표본은 그 mip의 높이다(`UpdateCollisionHeightData` — `LandscapeEdit.cpp:1515`).
3. **칸 표지**(`ECollisionQuadFlags` — `…CollisionComponent.h:188–193`): 하위 6 bit = 물리 머티리얼 번호(`ComponentLayerInfos` 색인, 최대 63), 64 = 대각선 뒤집힘(옛 값), 128 = 충돌 없음(구멍).
4. **우세 layer와 구멍**(`UpdateDominantLayerBuffer` — `LandscapeEdit.cpp:1831–1900`): 충돌 정점마다 weight가 가장 큰 칠 layer. `MinimumCollisionRelevanceWeight` × 255 미만 weight는 후보에서 뺀다(`:1881`, `:1891`). **구멍 layer는 weight 경쟁에 끼지 않는다**: 그 정점의 구멍 weight가 170(255 × 2/3)을 넘으면 다른 layer와 상관없이 구멍이 이긴다(`:1883–1889`). 칸의 물리 머티리얼·구멍은 **그 칸 왼쪽 위 정점**의 우세 layer로 정하고(마지막 행·열 정점은 칸을 갖지 않는다), 구멍이면 Chaos 재질 번호 255를 쓴다(`LandscapeCollision.cpp:1266–1279`). 그 밖은 그 layer의 `PhysMaterial`, 없으면 `DefaultPhysMaterial`이다.
5. **질의 원천**(`EHeightfieldSource` — `:32–38`): None·Simple·Complex·Editor. Editor는 편집 중 최신 높이를 쓰는 에디터 전용 형상이다(`EditorHeightfieldGeometry` — `:117`).
6. **높이 질의**(`ALandscapeProxy::GetHeightAtLocation` — `LandscapeCollision.cpp:2714–2733`): Actor 공간 좌표로 component를 찾고 그 충돌 형상에서 높이를 읽어 world Z로 돌린다. 물리 머티리얼 질의 `GetPhysicalMaterialAtLocation`(`:2735`). 형상 없으면 값 없음.
7. **쿠킹.** 충돌 형상을 쿠킹해(`CookedCollisionData` — `:167`) 런타임에 그대로 만든다. `bStripPhysicsWhenCookedClient/Server`면 그 쪽 쿠킹에서 뺀다.
8. **내비.** 충돌 component가 heightfield 표본을 navmesh 수집에 낸다(`CachedHeightFieldSamples` — `:186`). `bFillCollisionUnderLandscapeForNavmesh`는 지형 아래를 채운다(`LandscapeProxy.h:937`). 수집 시점은 `NavigationGeometryGatheringMode`(Default·Instant·Lazy — `:941`, 읽는 곳 `LandscapeCollision.cpp:2005`)다.

### 4.2 Rocks 구조

- **`TerrainCollisionComponent`**(`PrimitiveComponent` 하위, World 모듈 물리 접점 사용): 2.5절 충돌 설정, `collisionSizeQuads`·`collisionScale`·`simpleCollisionSizeQuads`, 칸 표지 `uint8[collisionSizeQuads²]`(UE 3의 뜻 그대로 — 하위 6 bit 물리 머티리얼 번호, 128 구멍. 64는 UE에서도 옛 값이라 쓰지 않는다), 물리 머티리얼 표(`Array<SoftObjectRef<PhysicalMaterial>>`), 높이 `uint16[(collisionSizeQuads + 1)²]`, 단순 충돌 같은 쌍, `heightfieldGuid`, `cachedLocalBox`. 큰 배열은 리플렉션 필드가 아니라 쿠킹 bulk(TNR13)이고, 에디터에서는 병합 결과에서 만든다.
- **물리 형상**: 물리 모듈의 heightfield 형상(PA07 — [물리 단계](../PhysicsModule/07a-StageDetailsPH1-PH3.ko.md) 표). 지형은 형상 데이터(높이 16 bit 정사각 격자, 칸 물리 머티리얼 번호, 칸 구멍)만 넘기고 Jolt를 모른다. Jolt 사상은 물리 어댑터 J7(`PhysicsJoltAdapter.ko.md` heightfield 항목)을 따른다: `mBitsPerSample` 16, 양자화 범위 uint16 전체 고정, 블록 배수 올림 표본은 Jolt가 충돌 없음으로 채운다(물리 모듈 [12장](../PhysicsModule/12-Heightfield.ko.md) PH13 — 개정 75).
- **단순·복잡 구분.** Rocks body 형상 원소의 질의 표지 `simpleQuery`·`complexQuery`(`BodyShapeElement.h:50·78–79`)로 사상한다: 단순 mip이 복잡 mip과 같으면 형상 하나에 두 표지를 모두, 다르면 복잡 형상은 `complexQuery`만, 단순 형상은 `simpleQuery`만 세운다(UE 2와 같다). 원소 표지로 질의마다 거르는 것은 물리에 이미 있다(물리 모듈 7.1.29절 — Jolt 원소 user data bit, 개정 74 확인). TNR8은 heightfield 원소가 같은 표지를 받게만 하면 된다.
- **칸 구멍(TND11).** UE는 칸 단위, Jolt는 표본 단위 구멍이다(어댑터 문서 "구멍(한계)"). 권장안은 Jolt를 Rocks patch로 고쳐 **칸 물리 머티리얼 번호의 예약 값(255)이 그 칸 두 삼각형을 뺀다**는 규칙을 더하는 것이다(UE Chaos도 재질 번호 255를 구멍으로 쓴다 — 어댑터 문서 `HeightField.cpp:83` 인용). 칸 표지 128(구멍)은 형상을 만들 때 재질 번호 255로 바뀐다. patch는 CastRay·CastShape·CollideShape와 삼각형 열거(내비 수집 — 4.5절)를 모두 덮어야 한다. 대안(구멍 칸 주변을 mesh 조각으로 대신)은 형상이 둘로 갈라져 질의·접촉 일관성이 나빠 버린다. 물리 세션 요청 TNR8.
- **우세 layer.** UE 4 규칙 그대로다: 구멍 layer는 경쟁 밖에서 weight > 170이면 무조건 이기고, 칸 값은 왼쪽 위 정점의 우세 layer다.
- **충돌 갱신.** 에디터 병합(5.4절)이 끝난 영역의 충돌 높이·칸 표지를 다시 계산하고 형상을 바꾼다. 편집 획 동안에는 UE `Editor` 원천처럼 최신 높이 형상 하나만 갱신하고 쿠킹 형상(단순·복잡)은 획이 끝난 뒤 다시 만든다(TND12).
- **쿠킹.** `TerrainTools`가 충돌 형상을 물리 모듈 쿠킹 함수로 쿠킹해 레벨 패키지 쿠킹 bulk(TNR13)에 둔다. 서버·클라이언트 strip 표지는 쿠킹 프로필 종류(빌드 타깃 문서의 서버·클라이언트 프로필)로 판단한다.

### 4.3 물리 머티리얼

- 첫 판은 UE 4의 우세 layer 방식이다. `TerrainLayerInfo::physicalMaterial`, 없으면 `defaultPhysicalMaterial`.
- `Terrain.PhysicalMaterialOutput` 노드(GPU 물리 머티리얼 렌더 — UE `LandscapePhysicalMaterial.cpp`)는 TN15다. 그때 칸 물리 머티리얼 번호의 원천이 "머티리얼 출력"으로 바뀐다(UE `PhysicalMaterialRenderData`).
- 표면 종류 응답(발소리·효과)은 물리 질의 결과의 물리 머티리얼로 다른 시스템과 같은 길을 쓴다.

### 4.4 높이·표면 질의 API

`Terrain` 모듈 공개 함수(게임 스레드, 렌더·충돌 형상 없이도 되는 것과 형상을 쓰는 것을 나눈다):

| 함수 | 원천 | 결과 |
| --- | --- | --- |
| `TerrainProxy::GetHeightAtLocation(worldPos, source = Complex) → Optional<double>` | 충돌 형상(UE 6과 같다) | world Z. component·형상 없으면 비움 |
| `TerrainProxy::GetPhysicalMaterialAtLocation(worldPos, source)` | 칸 표지 | 물리 머티리얼 또는 null |
| `TerrainWorldSubsystem::SampleHeight(terrainGuid, vertex)` | 병합 높이 배열(에디터 — TN2c2b) 또는 쿠킹 충돌 높이(게임 — TN3) | 정수 격자 높이(cm, 로컬) |
| `TerrainWorldSubsystem::SampleHeightAt(terrainGuid, x, y)`·`SampleNormalAt` | 같음, 칸 삼각형 보간(대각선 (x, y)–(x + 1, y + 1) — 물리 U3) | 로컬 높이·world 법선 |
| `TerrainWorldSubsystem::HeightAtLocation(terrainGuid, worldLocation)` | 같음 | 표면 점의 world Z |
| `TerrainWorldSubsystem::RayCast(terrainGuid, worldOrigin, worldDirection, maxDistance)` | `SampleHeight`와 같은 원천(7.4절 — TND14) | 맞은 위치·법선(world)·component |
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

- `TerrainCollisionComponent`가 navmesh 수집 원소로 heightfield를 낸다. Navigation 수집은 지금 물리 원소(`BuildBodyGeometry`)를 삼각형으로 바꾼다([내비게이션](../Navigation/02-Generation.ko.md) 2.4절). heightfield 원소는 tile 범위 안 칸만 삼각형으로 바꾸고 구멍 칸을 뺀다(UE `FNavHeightfieldSamples`가 같은 몫). Navigation 세션 요청 TNR7.
- `fillCollisionUnderTerrainForNavmesh`는 지형 아래 빈 공간을 채운다(UE와 같다 — navmesh가 지형 밑 동굴을 만들지 않게).
- `navigationGeometryGatheringMode`(Default·Instant·Lazy)는 UE와 같은 뜻으로 Navigation 수집 시점에 넘긴다(TNR7).
- 편집으로 높이가 바뀌면 그 영역을 dirty 영역으로 알린다(Navigation NV4 `NavigationSystem` 접점).
- `usedForNavigation`이 꺼지면 내지 않는다.
