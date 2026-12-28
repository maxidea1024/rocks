# 11. heightfield 입력과 지형 아래 채우기(NV11)

[내비게이션 상세 설계](README.ko.md)의 11장이다. 지형 요청 TNR7([지형](../Terrain/04-CollisionQueries.ko.md) 4.5절, 단계 TN13)을 다룬다. 경로 약어는 README와 같고 `L/` = `Engine/Source/Runtime/Landscape/`다.

## 11.1 지금 상태와 고칠 것

물리 PH13([12장](../PhysicsModule/12-Heightfield.ko.md) 12.5절)이 heightfield 원소를 삼각형으로 펴는 길을 이미 열었다. 그래서 지형도 navmesh에 든다. 다만 다음이 모자란다.

- 원소 하나를 늘 통째로 편다. 지형 component는 보통 여러 tile에 걸치므로 tile 하나를 다시 지을 때마다 그 component의 모든 칸을 편다. 색인 상자를 구할 때와 전체 빌드에서도 그렇다. 63 quad component는 삼각형이 7938개이고, 월드 점과 번호로 약 200 KB다.
- 쿠킹한 지형은 물리 형상 byte를 되살려 삼각형을 얻는다.
- 지형 아래 빈 공간에 navmesh가 생기지 않게 하는 채우기(UE `bFillCollisionUnderneathForNavmesh`)가 없다(4.4절 차이 17의 앞부분).

UE 근거:

| 몫 | UE |
| --- | --- |
| tile 범위 안 칸만 펴기 | `ExportChaosHeightFieldSlice`(`NS/Private/NavMesh/RecastNavMeshGenerator.cpp:617–700`) |
| 지형이 높이 사본을 넘김 | `ULandscapeHeightfieldCollisionComponent::PrepareGeometryExportSync`·`GatherGeometrySlice`·`DoCustomNavigableGeometryExport`(`L/Private/LandscapeCollision.cpp:1966–2040`) |
| 아래 채우기 | `UPrimitiveComponent::bFillCollisionUnderneathForNavmesh`(`E/Classes/Components/PrimitiveComponent.h:682–684`), `RC_PROJECT_TO_BOTTOM`(`NM/Private/Recast/RecastRasterization.cpp:487–514`) |
| 채우기 막기 | `ANavModifierVolume::bMaskFillCollisionUnderneathForNavmesh`(`NS/Private/NavModifierVolume.cpp:136–148`), `MarkRasterizationMask`(`RecastNavMeshGenerator.cpp:4717–4885`) |

## 11.2 heightfield 입력(NV11a)

**형식.** `NavHeightfield`(공개 `Navigation/NavHeightfield.h`)는 heightfield 하나다.

| 필드 | 뜻 |
| --- | --- |
| `samples` | `SharedPtr<HeightfieldData>`. 높이와 칸 재질이다. 넘긴 뒤 바꾸지 않는 값이라 worker가 그대로 읽는다 |
| `elementToComponent` | 원소의 center·rotation이다 |
| `toWorld` | component의 월드 transform이다 |
| `localBounds` | 원소 공간 상자다. 높이의 최소·최대는 더할 때 한 번 훑는다 |
| `fillUnderneath` | 아래를 채울지다(11.3절) |

`NavGeometry::heightfields`에 `AddHeightfield`로 더한다. 정점 수, 높이와 칸 재질의 길이, 샘플 간격, transform이 맞지 않거나 꼭짓점이 유한하지 않으면 `InvalidArgument`다. `NavGeometry::HasSurface()`는 삼각형이나 heightfield가 있는지다. 형상 없는 tile을 worker 없이 짓는 판정이 이것을 쓴다.

**수집.** `CollectNavElements`는 `PrimitiveComponent::BuildNavigationGeometry(BodyGeometry&)`(가상)로 원소를 얻는다. 기본은 `BuildBodyGeometry`다. 샘플이 있는 heightfield 원소는 삼각형으로 펴지 않고 `AddHeightfield`한다. 고르기 규칙(질의 충돌, 단순 역할)은 4.6절 NV2d와 같다. 쿠킹 형상만 있는 heightfield는 앞처럼 삼각형으로 편다.

`TerrainCollisionComponent`는 이 함수를 덮어써 단순 형상(없으면 복잡 형상) 하나만 낸다. 쿠킹한 지형은 물리 형상과 따로 저장한 높이([지형](../Terrain/09-CookStreaming.ko.md) 9.7.4절)로 샘플을 만든다. 만든 샘플은 쥐지 않는다. component 하나의 샘플 만들기는 높이 배열 한 번 복사다.

**tile 빌드.** 삼각형과 같은 규칙으로 heightfield를 tile에 나눈다. 월드 상자의 x·z 범위가 tile 범위(가장자리 포함)와 닿는 tile마다 번호를 넣는다. tile을 짓는 worker가 다음을 한다.

1. tile 범위 상자(높이는 빌드 높이 범위)의 꼭짓점 8개를 원소 공간으로 옮겨 정점 범위를 구한다. 아래쪽은 내림 − 1, 위쪽은 올림 + 1이다(UE와 같다). transform을 되돌릴 수 없으면(0 scale) 모든 칸이다.
2. 그 범위의 정점을 Recast 좌표로 옮기고, 구멍이 아닌 칸마다 삼각형 둘을 만든다. 대각선은 (x, y)–(x + 1, y + 1)이고, 거울 transform이면 감김을 뒤집는다. 두 삼각형의 차례는 그대로다.
3. 걸을 수 있는 경사를 표시하고 같은 heightfield에 rasterize한다.

rasterize 차례는 삼각형 전부, heightfield(더한 차례), 채우는 것(11.3절)이다. 전체 빌드와 tile 다시 짓기의 차례가 같으므로 결과도 같다. 정점 계산은 삼각형으로 펴는 길과 같은 식이라 두 길의 tile이 같다(시험).

**색인 상자.** 요소의 월드 상자와 component 공간 상자는 `localBounds`의 꼭짓점 8개로 구한다. 기울어진 지형에서는 모든 정점의 상자보다 클 수 있다.

**고정 형상.** `DynamicModifiersOnly`가 고정한 형상(4.10절)은 요소마다 삼각형 범위와 heightfield 범위를 함께 가진다. 고정한 heightfield는 샘플을 공유하므로 사본이 없다. 버린 것을 거두는 판정은 삼각형 번호 수와 heightfield 수를 따로 센다. 어느 한쪽이 산 것보다 많으면 거둔다.

## 11.3 아래 채우기(NV11b)

**켜기.** `PrimitiveComponent::fillCollisionUnderneathForNavigation`(리플렉션 필드, 기본 거짓, UE `bFillCollisionUnderneathForNavmesh`)이다. 켜면 그 component의 표면 아래에 navmesh가 생기지 않는다. 모든 형상 원소(삼각형, heightfield)에 듣는다. 바꾸면 `DataChanged`를 알린다. 실행 중 setter는 바로 알리고, 편집과 undo는 필드를 직접 쓰므로 `Apply`가 미룬 편집 효과(`EditEffect::Navigation`, [World 편집](../WorldEditing.ko.md) 3.1절 3항)로 알린다. `canEverAffectNavigation`과 `NavModifierVolume`의 `area`, `areaToReplace`, `maskFillCollisionUnderneath`도 같다. 삼각형의 채움 여부는 `NavGeometry::fillUnderneath`(삼각형마다 하나, 짧으면 나머지는 거짓)에 둔다.

**rasterize.** upstream Recast에는 `RC_PROJECT_TO_BOTTOM`이 없다. 공개 함수로 같은 결과를 낸다.

1. 채우는 삼각형과 heightfield를 같은 크기의 빈 임시 heightfield에 rasterize한다.
2. 임시 span마다 바닥(빌드 높이 범위의 맨 아래)부터 그 span 위까지의 span을 본 heightfield에 `rcAddSpan`으로 더한다. area는 임시 span의 것이다. 아래에서 위 차례다.
3. 막힌 칸(아래)은 span을 그대로 더한다.

UE는 삼각형마다 바닥까지 내린 span을 더한다. 겹친 span이 합쳐지는 규칙이 같으므로 남는 것은 가장 높은 표면 하나다. 채우는 것이 없는 tile은 임시 heightfield를 만들지 않는다.

**겹친 span의 area.** span을 합칠 때 두 윗면의 차이가 오르기 높이보다 크면 높은 쪽의 area가 남고, 그 안이면 큰 area가 남는다(UE `mergeSpanData`). upstream Recast는 새 span의 윗면을 먼저 올린 뒤 견주어, 걸을 수 없는 높은 비탈에 낮은 바닥을 나중에 더하면 비탈 위가 걸을 수 있게 된다. heightfield는 늘 삼각형 다음에 넣으므로 바위와 벽이 지형에 박힌 자리마다 생기는 일이다. `Rocks.patch`가 `addSpan`의 차례를 UE와 같게 고친다.

**막기.** `NavModifierVolume::maskFillCollisionUnderneath`(기본 거짓, UE `bMaskFillCollisionUnderneathForNavmesh`)를 켜면 volume 상자의 2D 자리에서 채우지 않는다. 지형을 뚫은 동굴에 쓴다. 상자 안팎의 높이는 가르지 않는다(UE와 같다). 다만 빌드 높이 범위에 닿지 않는 상자는 쓰지 않는다. tile 다시 짓기가 그 상자를 모으지 않으므로 전체 빌드도 같은 규칙이어야 두 결과가 같다. `NavGeometry::fillMasks`가 상자 모양을 가진다. 모양은 `AddBoxModifier`와 같은 규칙(90° 배수면 월드 상자, 아니면 볼록 다각형)이고 agent 반경만큼 넓히지 않는다. 상자는 양 끝 칸을 포함하고, 볼록 다각형은 칸 중심이 안쪽인 칸이다.

area가 Default이고 바꾸기가 없는 volume도 막기는 낸다. UE는 이때 그 자리를 Default로 칠하는 modifier를 함께 낸다. 막기만 하려던 volume이 다른 area를 지우게 되므로 Rocks는 칠하지 않는다.

## 11.4 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND90 | heightfield 입력 | 바꾸지 않는 샘플을 공유하고 worker가 tile 안 칸만 편다 | 게임 스레드가 삼각형을 만들거나 복사하지 않는다. UE `Lazy`는 component가 높이 사본을 잠금과 함께 쥔다 |
| ND91 | 수집 원소 | 가상 `BuildNavigationGeometry` 하나를 World에 더한다 | 쿠킹한 형상만 가진 component가 샘플을 낼 자리다. 물리 body를 만드는 `BuildBodyGeometry`를 바꾸면 쿠킹 형상을 쓰는 뜻이 없어진다 |
| ND92 | 채우기 | 임시 heightfield와 `rcAddSpan` | 반입본에 채우기 기능을 넣지 않는다. 비용은 채우는 tile에만 든다 |
| ND93 | 수집 방식 | UE `ENavDataGatheringMode`(Default·Instant·Lazy)를 두지 않는다 | Rocks는 늘 tile을 지을 때 모은다(UE Lazy). 샘플을 공유하므로 Instant가 줄일 일이 없다 |

## 11.5 UE와 다른 점

92. heightfield tile 조각은 단순 형상이 있으면 그것을 쓴다. UE 조각 경로(`GatherGeometrySlice`)는 늘 복잡 형상의 높이를 쓰고, 통째로 내는 경로만 단순 형상을 쓴다.
93. 채우기는 채우지 않는 형상을 모두 rasterize한 뒤에 한다. UE는 요소 차례다. 겹친 표면의 높이가 오르기 높이 안일 때 어느 area가 남는지가 다를 수 있다.
94. 막기만 하는 volume은 area를 칠하지 않는다(11.3절).
95. `bRasterizeAsFilledConvexVolume`과 `NavMeshResolution`은 아직 없다.

알려진 한계: nav 관여 컴포넌트(`NavRelevantComponent`와 파생)와 link 컴포넌트의 필드는 편집이나 undo로 바꿔도 알리지 않는다. 다른 바뀜이 그 자리를 다시 짓게 할 때 반영된다. UE는 편집 뒤 컴포넌트를 다시 등록한다. 같은 `EditEffect::Navigation`을 달면 된다.

## 11.6 단계와 시험

| 단계 | 내용 | 상태 |
| --- | --- | --- |
| NV11a | `NavHeightfield`, 수집·분배·조각·색인 상자·고정 형상, `BuildNavigationGeometry`, 지형 공급 | 구현(미빌드) |
| NV11b | 아래 채우기, `NavModifierVolume` 막기, 지형 `usedForNavigation`·`fillCollisionUnderTerrainForNavmesh` | 구현(미빌드) |

NV11a 시험:

- 같은 샘플을 삼각형으로 편 형상과 heightfield로 넣은 형상의 tile byte가 같다: 여러 tile에 걸침, 회전, 거울, 고르지 않은 scale, 기울임, 구멍, 비탈과 바닥이 한 칸에서 겹치는 계단, scheduler 있음과 없음.
- tile 하나를 다시 지은 결과가 전체 빌드의 그 tile과 같다.
- 조각이 tile 밖 칸을 만들지 않는다(만든 삼각형 수). 겹친 span의 area가 넣는 차례와 관계없이 높은 쪽의 것이다. 둘은 Recast를 직접 쓰므로 `NavTileRasterTests.cpp`에 따로 두고 Modular 실행기는 뺀다(7.7절과 같다).
- 잘못된 입력(샘플 수, 배열 길이, 비유한 값)의 거부.
- World: 구멍 있는 지형 위 경로, 높이를 고친 뒤 그 자리만 다시 짓기, `DynamicModifiersOnly`의 고정과 거두기. 쿠킹한 지형은 내는 샘플이 편집 지형의 것과 같음을 본다(navmesh 입력은 샘플과 transform뿐이다).

NV11b 시험:

- 바닥 위에 뜬 판: 끄면 두 층, 켜면 위 층만이다. 삼각형과 heightfield 둘 다 본다.
- 막은 자리만 아래 층이 남는다: 90° 배수 회전과 비스듬한 회전, area Default인 volume.
- 컴포넌트와 volume의 값을 편집 명령으로 바꾸고 undo하면 navmesh가 따라간다.
- 지형 속성 둘이 충돌 component에 들어간다. `usedForNavigation`을 편집으로 끄면 navmesh에서 빠지고 undo하면 돌아온다.
