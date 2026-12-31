# 13. 인스턴스 정적 메시 입력(NV13)

[내비게이션 상세 설계](README.ko.md)의 13장이다. `InstancedStaticMeshComponent`([엔진 런타임 43장](../EngineRuntime/43-InstancedStaticMesh.ko.md))의 인스턴스를 navmesh에 넣는다. 식생(foliage FL1)의 선행이다. 경로 약어는 README와 같다.

## 13.1 지금 상태와 고칠 것

- `CollectPrimitive`(`NavGeometryExport.cpp`)는 `BuildNavigationGeometry`를 한 번 부르고 컴포넌트 transform 하나로 옮긴다. 충돌이 있는 인스턴스 메시는 인스턴스 자리가 아니라 컴포넌트 원점에 한 번 들어간다. 인스턴스가 0개여도 들어간다.
- 레벨 메시 묶기(`LevelMeshBatching`)가 만든 컴포넌트도 원래 메시의 충돌과 navigation 값을 그대로 받는다. 그래서 묶은 레벨의 navmesh는 지금 이 결함을 안고 있다. 또 충돌을 끈 Actor의 메시는 묶이기 전에는 관여가 아닌데, 묶인 뒤에는 `disableCollision`만 참이라 관여가 된다.
- 인스턴스를 더하거나 지우거나 옮겨도 navigation에 알리지 않는다. 43.7절이 이 일을 내비게이션 몫으로 남겼다.
- 형상을 내보낼지를 충돌과 따로 정하는 값(UE `bHasCustomNavigableGeometry`)이 없다. 식생 타입이 이 값을 쓴다.

UE 근거:

| 몫 | UE |
| --- | --- |
| 형상 한 벌과 인스턴스 변환을 따로 넘김 | `FInstancedStaticMeshComponentHelper::DoCustomNavigableGeometryExport`(`E/Public/InstancedStaticMeshComponentHelper.h:115–145`) |
| tile에 닿는 인스턴스만 고름 | `GetNavigationPerInstanceTransforms`(같은 파일 148–168), `FRecastTileGenerator::AppendGeometry`(`NS/Private/NavMesh/RecastNavMeshGenerator.cpp:2598–2620`) |
| 인스턴스마다 rasterize | `RasterizeGeometry`(같은 파일 3069–3085), `RasterizeTriangles`(3143–3170) |
| 바뀐 인스턴스 둘레만 다시 짓기 | `PartialNavigationUpdates`(`E/Private/InstancedStaticMesh.cpp:5415–5440`). 지우기 전, 더한 뒤, 옮긴 뒤(앞·뒤 transform을 함께)에 부른다 |
| 관여 | `IsNavigationRelevant`(같은 파일 5508–5511): 인스턴스가 하나라도 있고 기반이 관여 |
| 내보내기 값 | `EHasCustomNavigableGeometry`(`E/Classes/AI/Navigation/NavRelevantInterface.h:16–33`), `ExportObject`(`RecastNavMeshGenerator.cpp:1025–1049`) |

## 13.2 입력 형식(NV13a)

**형식.** `NavInstancedSurface`(공개 `Navigation/NavInstancedSurface.h`)는 컴포넌트 하나의 형상 한 벌과 인스턴스들이다. 만든 뒤 바꾸지 않으며 `SharedPtr<const NavInstancedSurface>`로 나눠 쓴다.

| 필드 | 뜻 |
| --- | --- |
| `vertices`, `indices` | 컴포넌트 공간의 삼각형이다. 감김은 `NavGeometry`와 같다 |
| `localBounds` | `vertices`의 상자다 |
| `transforms` | 인스턴스마다 월드 transform이다. body 자리와 같은 식(`InstanceWorldTransform`)이다 |
| `boxes` | 인스턴스마다 월드 상자다. `localBounds`를 옮겨 감싼다 |
| `cells` | 인스턴스를 묶은 칸이다. 칸마다 번호 목록(오름차순)과 상자의 합을 쥔다 |
| `bounds` | `boxes`의 합이다 |
| `fillUnderneath` | 표면 아래를 채울지다(11.3절) |

`NavGeometry::instancedSurfaces`에 `AddInstancedSurface`로 더한다. `HasSurface()`는 이것도 센다. `TriangleCount()`는 heightfield처럼 세지 않는다.

**칸.** 인스턴스가 1,024개 이하면 인스턴스마다 한 칸이다. 넘으면 상자 중심의 수평 범위를 32 × 32로 나눈다. 한 축의 폭이 0이면 그 축은 한 칸이고, 칸 번호는 범위 안으로 자른다. 빈 칸은 두지 않는다. tile 나누기, tile에 닿는지 보기, 다시 지을 영역이 모두 이 칸을 쓴다.

**빼는 인스턴스.** 상자가 비유한이거나 1e30 cm보다 멀면(원점을 뺀 float 좌표가 넘친다) 그 인스턴스만 빼고 컴포넌트마다 한 번 Warning을 남긴다. transform이 유한해도 scale이 아주 크면 상자가 넘칠 수 있으므로 transform이 아니라 상자를 본다.

**World 접점.** `PrimitiveComponent`에 가상 함수 둘을 더한다.

- `bool HasNavigationInstances() const`: 형상을 인스턴스마다 놓는지다. 기본은 거짓이다. `InstancedStaticMeshComponent`는 참이다.
- `Result<void> AppendNavigationInstances(Array<Transform>&) const`: 인스턴스의 월드 transform을 번호 차례로 더한다. 월드 scale 세 성분의 절댓값이 모두 1e-4 이하인 인스턴스는 뺀다. body를 만들지 않는 판정(`IsEmptySlotScale`)과 같다.

형상은 지금처럼 `BuildNavigationGeometry`가 낸다. 원소를 고르는 규칙과 삼각형으로 펴는 길은 4.6절과 같고 transform만 단위 값이다. 샘플이 있는 heightfield 원소도 삼각형으로 편다. 형상이 비었으면(메시를 아직 읽지 못함 등) 인스턴스를 모으지 않는다.

**관여.** `InstancedStaticMeshComponent::IsNavigationRelevant`는 인스턴스가 하나 이상이고 기반이 관여일 때 참이다. `disableCollision`이 참이면 body가 없으므로 관여가 아니다(13.4절 `Always`는 예외).

**tile에 나누기.** 모든 표면의 칸에 차례대로 번호를 매기고(더한 차례, 그 안에서 칸 차례), 칸 상자의 Recast x·z 범위를 삼각형과 같은 `BucketItems`로 tile에 나눈다. 상자는 heightfield처럼 한 cell 넓힌다. tile을 짓는 쪽이 닿은 칸의 인스턴스마다 상자를 다시 보고, 남은 번호를 표면마다 오름차순으로 정렬한다. 인스턴스마다 하는 일은 그 tile에 닿은 칸으로 줄고, tile을 짓는 쪽에서만 한다(scheduler가 있으면 worker). 전체 빌드와 tile 하나 짓기가 같은 함수라 고르는 인스턴스와 차례가 같다. `BuildTile`이 형상 없는 tile을 일찍 끝내는 판정도 인스턴스를 센다.

**rasterize.** 인스턴스마다 `vertices`를 월드로 옮긴 뒤 Recast 좌표로 바꾼다. 원소를 월드로 펴는 길과 같은 식이라 꼭짓점이 같다. scale 곱이 음수면 감김을 뒤집는다. 뒤집을 때는 지금처럼 둘째와 셋째 번호를 바꾼다(첫 꼭짓점이 그대로여야 두 길의 byte가 같다). 차례는 삼각형 전부, 인스턴스, heightfield이고, 채우는 것(11.3절)도 그 안에서 같은 차례다.

**색인.** 요소(`NavIndexedElement`)가 `SharedPtr<const NavInstancedSurface>`를 쥔다. 요소의 월드 상자는 이 값의 `bounds`다. 컴포넌트가 움직이면 인스턴스마다 월드 상자가 바뀌므로 컴포넌트 공간 상자는 두지 않고 표면을 새로 모은다. tile을 모을 때 인스턴스 요소는 World에서 다시 모으지 않고 이 값을 `NavGeometry`에 넣는다. 고정 색인이 꺼진 길(`CollectElementsInBox`)도 같다. 칸 상자가 하나도 tile 상자에 닿지 않으면 넣지 않는다. 그래서 흩어진 인스턴스 사이의 빈 tile은 worker 자리를 쓰지 않는다. 게임 스레드가 tile마다 하는 일은 칸 상자 견주기(1,024개까지)와 포인터 복사뿐이다. 고정 형상(`DynamicModifiersOnly`)은 요소 범위에 `firstInstanced`·`instancedEnd`를 더하고 같은 포인터를 쥔다. 버린 것을 거두는 판정에 인스턴스 표면 수를 따로 센다.

**저장 데이터.** 레벨 navigation 데이터를 만드는 길(5장)과 셀 나누기(8장)도 같은 수집·빌드를 쓰므로 따로 할 일이 없다. 인스턴스 메시가 있는 맵은 데이터를 다시 저장해야 새 결과를 얻는다. 옛 데이터를 조용히 쓰지 않도록 `NavTileBuildVersion`을 2로 올린다. 이 값은 빌드 지문(5.2절 ND17)에 들어가므로 옛 데이터는 붙일 때 버리고 Warning을 남기며, 쿠킹도 같은 지문으로 알린다. 저장소에서 인스턴스 메시가 든 맵은 시험용 `MeshBatchYard` 하나이고 navmesh 경계 volume이 있는 맵은 없으므로(2026-12-31) 다시 저장할 것은 없다.

**디버그 표시.** 모은 형상 그리기(9장)는 상자가 면 거리 안에 드는 인스턴스의 삼각형을 그린다.

## 13.3 바뀜 따라가기(NV13b)

**알림.** `NavigationSystem`에 가상 함수 하나를 더한다.

```cpp
// 인스턴스 일부가 바뀌었다. transforms는 바뀐 인스턴스의 앞·뒤 월드 transform이다.
virtual void OnNavigationInstancesChanged(PrimitiveComponent& primitive,
                                          Span<const Transform> transforms) noexcept;
```

기본 구현은 `OnNavigationElementChanged(primitive, DataChanged)`다. 컴포넌트가 보내는 때는 다음과 같다.

| 인스턴스 바뀜(43.5절) | 보내는 것 |
| --- | --- |
| `Added` | 새 transform |
| `Removed` | 지우기 전 transform |
| `Relocated`(바꿔 지우기로 옮긴 것) | 옮긴 인스턴스의 transform |
| `Relocated`(앞으로 당긴 것) | 없음 |
| `TransformChanged` | 앞 transform과 새 transform |
| `Cleared`, `Reset` | `DataChanged` |
| `AllTransformsChanged` | 없음. 컴포넌트의 `Moved`가 대신한다 |
| `Destroyed` | 없음. 등록 해제가 대신한다 |

- 지우거나 옮기기 전 transform은 바꾸는 함수가 데이터를 고치기 전에 적는다. 적을 자리는 다른 자리와 함께 먼저 잡는다. 못 잡으면 바꾸지 않고 `OutOfMemory`다.
- 바꿔 지우기는 마지막 인스턴스를 빈 번호로 옮긴다. 겹친 span의 area는 세 겹 이상이면 넣는 차례를 탈 수 있으므로, 차례가 바뀐 인스턴스의 tile도 다시 지어 전체 빌드와 같게 한다. 앞으로 당긴 것은 서로의 차례가 그대로다.
- navigation 표지(`NavigationTrackTag`)가 0이거나 바뀐 자리가 1,024곳을 넘으면 transform을 적지 않고 빈 목록을 보낸다. 받는 쪽은 빈 목록을 전체 바뀜으로 본다.
- 한 번의 호출은 알림도 하나다. `AddInstances`와 `RemoveInstances`도 끝에서 한 번 보낸다.
- `canEverAffectNavigation`이 거짓이면(풀 등) 부분 바뀜을 보내지 않는다. 이 값이 바뀔 때 `DataChanged`가 간다.

**대기.** 인스턴스 수에 비례하는 일(transform 모으기, 표면 만들기)은 통지에서 하지 않는다. `AddInstance`를 만 번 부르면 통지도 만 번이다. `Static`, 끝나는 World, 꺼진 색인에서 일찍 나가는 규칙과 주인의 nav 관여 컴포넌트를 따라가는 일(`QueueOwnerRelevant`)은 다른 Primitive와 같다. 그다음은 이렇다.

1. 부분 바뀜이고 색인의 요소가 표면을 쥐었으면, 받은 transform마다 `localBounds`를 옮긴 상자를 dirty 영역으로 쌓는다. 한 대기에서 쌓은 영역이 1,024개를 넘으면 전체 바뀜으로 바꾼다.
2. 그 밖의 바뀜(`Registered`, `DataChanged`, `Moved`, 표면이 없는 요소의 부분 바뀜)은 전체 바뀜이다. 통지에서는 영역을 쌓지 않는다.
3. 컴포넌트를 대기(`instancePending`)에 넣는다. 이미 있으면 통지의 출처를 합치고(`MergeNoticeOrigins`), 전체 바뀜이 부분 바뀜을 이긴다. 전체 바뀜으로 대기 중이면 1을 건너뛴다.

`Unregistered`는 바로 한다. 대기에서 빼고, 옛 표면의 영역을 쌓고, 색인에서 뺀다. 고정을 기다리던 것도 뺀다. 편입 끝에서 고정하므로 편입하는 동안 스스로 사라진 컴포넌트만 해당한다. 이미 고정한 형상은 지금처럼 레벨을 내릴 때까지 남는다.

**처리.** `ProcessPendingInstances`가 대기를 handle 차례로 비운다. 종류를 다시 나누고, 표면을 만들어 색인에 넣는다. 관여가 아니게 됐으면 색인에서 뺀다. 파괴됐거나 등록이 풀린 것은 버린다.

- 부분 바뀜은 영역을 더 쌓지 않는다.
- 전체 바뀜은 옛 표면과 새 표면을 견준다. 삼각형과 채우기 값이 같으면 같은 번호에서 transform이 다른 인스턴스의 앞·뒤 상자와, 한쪽에만 있는 번호의 상자만 쌓는다. 삼각형이나 채우기 값이 다르면 두 표면의 모든 칸 상자를 쌓는다. 앞의 경우도 상자가 1,024개를 넘으면 모든 칸 상자를 쌓는다. 그래서 인스턴스마다 있는 사용자 값만 고친 편집(`Reset`이 온다)은 tile을 다시 짓지 않는다.
- 셀을 내릴 때의 고정 형상 영역(8.7.2절)과 저장에서 뺀 컴포넌트의 영역(`AddExcludedComponent`)도 칸 상자를 쓴다. 큰 영역 Warning(`WarnLargeArea`)은 컴포넌트마다 `bounds`로 한 번 본다.

**처리하는 자리.** 대기를 모르는 코드가 색인을 읽거나 채우면 바뀜을 잃는다. 다음 자리가 모두 먼저 처리한다.

| 자리 | 까닭 |
| --- | --- |
| `TickNavMeshes`(dirty 영역을 tile로 바꾸기 전) | 보통의 길 |
| `OnLevelAdopted`(편입 창을 닫기 전) | `DynamicModifiersOnly`는 저장한 tile을 지은 때의 형상을 고정해야 한다. Actor의 BeginPlay가 인스턴스를 바꾼 뒤에 고정하면 안 된다. 이 함수를 부르지 않는 편입은 다음 Tick이 처리한다 |
| `RequeueLevelDataTiles`(`FillModifierIndex` 앞) | `FillModifierIndex`는 형상을 건너뛰므로 고정을 기다리던 것이 사라진다. link와 nav 관여 컴포넌트도 여기서 먼저 처리한다 |
| 설정 바꾸기(`SwitchNavigation`)와 `FinishUpdates` | 갱신 방식을 `Static`으로 바꾸면 남은 바뀜을 처리할 때가 없다. 새로 켠 agent도 색인과 고정 형상을 읽는다 |
| `ExportLevelData` | 뺄 Actor가 있으면 색인으로 요소를 고른다. 편집기는 Tick 전에도 저장한다 |

- `HasUnfinishedUpdates`는 이 대기를 센다. 앞 맵의 대기를 고치는 `ForgetEarlierMap`도 이 대기의 출처를 고친다.
- 대기를 그냥 비우는 자리는 World를 새로 훑는 `FillIndex`와 `FreezeWorldGeometry`(고정할 것만), 따라가기를 그만두는 `DropFollowedElements`뿐이다.
- 처리하다 할당에 실패한 항목은 대기에 남긴다. 형상으로 지은 World는 전체 다시 짓기를 부르고, 레벨 데이터가 붙은 World는 다음 Tick에 다시 한다. 대기에 넣지 못하면 형상으로 지은 World는 전체 다시 짓기를, 고정할 형상이면 `geometryPending`을 켜서 World 전체를 다시 고정한다. `geometryPending`인 동안 온 셀의 형상은 일반 메시도 컴포넌트 bounds를 `NavDirtyFrozen::Added`로 쌓는다. 먼저 지은 이웃 셀의 tile을 고정한 뒤 다시 짓기 위해서다.
- `OnLevelAdopted`에서 할당에 실패해 고정하지 못한 형상은 다음 Tick의 모양으로 고정한다. 그 사이 BeginPlay가 인스턴스를 옮겼으면 저장한 tile과 다를 수 있다. 이때 Warning이 하나 나간다.
- `ForgetEarlierMap`은 앞 맵 레벨의 고정을 그만둔다. `FreezeWorldGeometry`가 그 레벨을 빼는 것과 같다.
- 고정하지 못한 것이 남아 있으면 그 Tick은 tile을 짓지 않는다. 그 형상이 빠진 tile을 만들지 않기 위해서다. 할당 실패가 아닌 오류는 다시 해도 같으므로 Warning 뒤 버린다.
- 놓을 형상이 없는 요소(메시를 아직 읽지 못함, 인스턴스 0개)는 색인에 두지 않고 영역도 쌓지 않는다. `FillIndex`도 같다.
- 디버그 표시는 Tick 사이에 옛 표면을 그릴 수 있다.

**고정.** `DynamicModifiersOnly`가 편입한 레벨의 형상을 고정하는 일(5.5절)도 이 대기에서 한다. 고정할지는 통지 때 정하고 소속 레벨을 함께 적는다.

**비용.** 인스턴스 하나에 transform 80 byte와 상자 48 byte, 칸 번호 4 byte다. 65,536개면 약 8.6 MB다. 인스턴스 하나를 바꾼 Tick도 그 컴포넌트의 표면을 새로 만든다. 65,536개 컴포넌트에서 표면 만들기와 tile 하나 짓기를 재고(NV13d), 표면 만들기가 1 ms를 넘으면 알림에 번호를 더하고 표면을 묶음으로 나눠 바뀐 묶음만 새로 만든다.

## 13.4 형상 내보내기 값(NV13c)

`PrimitiveComponent::navigationGeometryExport`(리플렉션 필드, Category Navigation, `EditEffect::Navigation`)다. 형식은 World의 `NavigationGeometryExport`다.

| 값 | 뜻 | UE |
| --- | --- | --- |
| `WhenCollidable`(기본) | 질의 충돌이 있고 Pawn이나 Vehicle을 막을 때 낸다 | `No`, `Yes` |
| `Always` | 충돌 설정과 관계없이 낸다 | `EvenIfNotCollidable` |
| `Never` | 형상을 내지 않는다 | `DontExport` |

- `canEverAffectNavigation`이 거짓이면 어느 값이든 내지 않는다.
- `Always`는 컴포넌트의 충돌 설정과 인스턴스 메시의 `disableCollision`만 넘긴다. 원소마다 있는 충돌 설정(4.6절 NV2d)은 그대로 본다. 원소 설정을 보는 것은 Rocks 규칙이고 UE에는 없다.
- `Never`는 `PrimitiveComponent::IsNavigationRelevant`가 거짓이다. 동적 장애물(`ShapeComponent`)은 그대로 area를 낸다.
- UE의 `No`와 `Yes`는 컴포넌트가 만든 내보내기 함수를 부를지를 가른다. Rocks는 늘 `BuildNavigationGeometry`를 부르므로 하나로 합친다. UE에서 `No`인 인스턴스 메시는 원점에 형상 하나를 내는데, 이 동작은 따르지 않는다.
- 바꾸면 `DataChanged`를 알린다. 범위 밖 값은 setter가 `InvalidArgument`로 거부한다.
- 충돌이 꺼진 `Always` 스플라인 메시도 휜 충돌을 쿠킹한다(EngineRuntime 46.6절). 삼각형 상한을 넘은 동적 메시는 충돌이 꺼져 있어도 Warning을 낸다.
- 레벨 메시 묶기는 이 필드가 다른 메시를 함께 묶지 않는다. 묶기 키가 컴포넌트의 모든 필드를 견주므로 따로 할 일이 없다.

식생 컴포넌트는 타입의 값을 이 필드에 옮겨 적는다. NV13이 들어가면 식생이 걸어 둔 `SetCanEverAffectNavigation(false)`를 푼다.

## 13.5 결정

| ID | 결정 | 버린 안 |
| --- | --- | --- |
| ND105 | 형상 한 벌과 인스턴스 transform을 바꾸지 않는 값으로 공유하고 worker가 편다 | 게임 스레드가 인스턴스마다 삼각형으로 펴기: 인스턴스 만 개에 삼각형 백만 개를 tile마다 다시 만든다 |
| ND106 | 표면을 색인 요소가 쥐고, 칸 목록을 함께 만든다 | tile마다 컴포넌트에 묻기(UE): tile 하나를 모을 때마다 게임 스레드가 모든 인스턴스를 훑는다 |
| ND107 | 바뀐 transform은 컴포넌트가 앞·뒤로 보낸다(UE와 같다) | 늘 옛 표면과 새 표면을 견주기: 번호를 당기는 지우기에서 뒤의 모든 인스턴스가 바뀐 것으로 보인다. 전체 바뀜에만 쓴다 |
| ND108 | 인스턴스 수에 비례하는 일은 대기에 모아 한 번 한다. 색인을 읽는 자리는 모두 대기를 먼저 처리한다 | 통지마다 색인 갱신: 인스턴스를 하나씩 더하는 반복이 제곱으로 느려진다. Tick에서만 처리: 설정 바꾸기, 편입, 저장이 바뀜을 잃는다 |
| ND109 | 인스턴스가 많으면 영역을 격자 칸으로 묶는다 | 늘 인스턴스마다(UE): 65,536개에 영역도 65,536개다. 늘 상자 하나: 넓게 흩어진 인스턴스 사이의 tile을 모두 다시 짓는다 |
| ND110 | 내보내기 값은 셋이다 | UE 네 값 그대로: `No`와 `Yes`의 차이가 Rocks에는 없다 |
| ND111 | `disableCollision`인 인스턴스 메시는 관여가 아니다 | UE처럼 관여로 둠: body가 없어 지나갈 수 있는 자리를 돌아간다. 메시 묶기가 충돌 끈 Actor를 이 값으로 옮기므로 묶기 전과 결과가 달라진다 |

## 13.6 UE와 다른 점

96. 인스턴스 표면을 색인이 쥔다. 결과는 같고 메모리를 인스턴스마다 132 byte 더 쓴다.
97. 많은 인스턴스의 영역을 묶고, 바꿔 지우기로 옮긴 인스턴스의 자리도 다시 지으므로 UE보다 tile을 더 지을 수 있다. 전체 바뀜에서 그대로인 인스턴스는 다시 짓지 않으므로 덜 지을 때도 있다. 결과는 같다.
98. `Never`인 Primitive는 관여가 아니다. UE는 관여로 두고 형상만 뺀다. 결과는 같다.
99. 정적 메시의 navigation 전용 충돌(`UNavCollision`)과 메시를 장애물로 내는 값(`bIsDynamicObstacle`, `bForceNavigationObstacle`)은 아직 없다. 인스턴스 메시도 형상으로만 낸다. 넣을 때 인스턴스마다 area를 칠하는 길을 함께 더한다.
100. scale이 0에 가까운 인스턴스를 빼는 판정은 물리 body와 같다(월드 scale, 1e-4). UE 내비는 인스턴스 자신의 scale이 정확히 0일 때만 뺀다.
101. `disableCollision`인 인스턴스 메시는 넣지 않는다(ND111).

알려진 한계: `NavModifierComponent`는 주인의 인스턴스 메시를 컴포넌트 원점의 형상 하나로 본다. UE도 인스턴스를 보지 않는다.

## 13.7 단계와 시험

| 단계 | 내용 | 상태 |
| --- | --- | --- |
| NV13a | `NavInstancedSurface`, 수집·나누기·rasterize·색인·고정 형상·디버그 표시, World 접점, 관여, 빌드 판 올리기 | 구현, 빌드 전 |
| NV13b | 앞·뒤 transform 알림, 대기와 Tick 처리, 영역 만들기 | 구현, 빌드 전 |
| NV13c | `navigationGeometryExport` | 구현, 빌드 전 |
| NV13d | 65,536개에서 표면 만들기·tile 하나 짓기·전체 빌드 시간 재기(`StreamingBench`의 인스턴스 메시 항목) | 측정 코드 구현, 빌드 뒤 잼 |

NV13a 시험(`NavInstancedSurfaceTests.cpp`, `NavInstancedMeshTests.cpp`, `MeshBatchNavigationTests.cpp`). 결함을 되살리는 시험 둘(일반 메시와 같은지, 묶기 앞뒤가 같은지)을 먼저 넣었다:

- 인스턴스로 넣은 형상과 인스턴스마다 삼각형으로 편 형상의 tile byte가 같다: 여러 tile에 걸침, 회전, 거울, 고르지 않은 scale, 상자·구·convex 섞임, 아래 채우기, 1,024개를 넘어 칸으로 묶임, 모든 중심이 한 줄에 놓임, scheduler 있음과 없음.
- tile 하나를 다시 지은 결과가 전체 빌드의 그 tile과 같다.
- World: 떨어진 인스턴스의 tile byte가 같은 자리에 놓은 일반 메시와 같다. 컴포넌트를 옮기고 돌리고 거울로 뒤집어도 인스턴스 자리에 구멍이 나고 컴포넌트 원점에는 나지 않는다. 인스턴스 0개, 0에 가까운 scale, 상자가 넘치는 scale(나머지 인스턴스는 남는다), 메시를 읽기 전, `disableCollision`.
- 흩어진 인스턴스 사이의 tile은 형상 없는 tile로 짓는다(작업을 내지 않는다).
- 묶은 레벨과 묶지 않은 레벨의 tile byte가 같다. 충돌을 끈 Actor도 같다.
- 레벨 navigation 데이터로 저장하고 붙인 navmesh가 바로 지은 것과 같다.
- `DynamicModifiersOnly`: 고정한 인스턴스 형상이 tile을 다시 지을 때 남고, 레벨을 내리면 거둬진다.

NV13b 시험(`NavInstancedMeshChangeTests.cpp`, `InstancedStaticMeshNavigationTests.cpp`):

- 더하기, 지우기(바꿔 지우기와 당기기), 옮기기, 묶음 옮기기, 비우기, `SetInstances`, 컴포넌트 이동, 등록 해제마다 navmesh가 전체 다시 짓기와 byte까지 같다.
- 하나를 바꾸면 그 앞·뒤 자리의 tile만 다시 짓는다(다시 지은 tile 수).
- 한 프레임에 `AddInstance`를 천 번 불러도 표면 만들기는 한 번이다(횟수를 센다).
- 부분 바뀜 1,024개를 넘으면 영역이 1,024개를 넘지 않는다.
- 사용자 값만 고친 편집은 tile을 짓지 않는다. `SetInstances`로 하나만 다른 묶음을 넣으면 그 자리만 짓는다.
- 대기 중에 끼어드는 일: `Static`으로 바꾸는 덮어쓰기, 새로 켠 agent, 레벨 데이터가 붙은 World의 전체 다시 짓기, 뺄 Actor가 있는 저장, 주 맵 바꾸기.
- `DynamicModifiersOnly`에서 편입한 레벨의 인스턴스를 BeginPlay가 옮기거나 지워도, 다시 지은 tile은 저장한 형상을 쓴다.
- 더한 뒤 같은 프레임에 지움, 지운 뒤 비움, 바꾼 뒤 컴포넌트 파괴, 바꾼 뒤 `Rebuild`.
- 0개와 1개를 오가면 관여가 바뀐다.
- 메시를 읽기 전에 더한 인스턴스가 읽은 뒤 한 번에 들어간다.
- 멀리 흩어진 2,000개를 등록하면 빈 가운데 tile을 짓지 않는다.
- 편집 명령과 undo로 인스턴스를 바꿔도 따라간다.
- 편입 레벨, 셀로 나눈 맵, `Static`, `DynamicModifiersOnly`에서 규칙대로 따르거나 따르지 않는다.
- 할당 실패: 자리 잡기에 실패한 바꾸기는 인스턴스를 그대로 두고, 표면 만들기 실패는 대기에 남아 다음에 다시 하고, 고정할 것도 잃지 않는다.

NV13c 시험(`WorldNavigationTests.cpp`, `NavInstancedMeshTests.cpp`, `NavHeightfieldWorldTests.cpp`, `NavGeometryExportTests.cpp`):

- 세 값마다 충돌 있음과 없음, `canEverAffectNavigation` 거짓. 동적 장애물은 `Never`여도 area를 낸다.
- 실행 중 setter, 편집 명령, undo가 navmesh를 고친다.

## 13.8 교차 검증 기록

개정 2에서 독립 설계, 반례 찾기, 사실 확인을 따로 맡겨 고쳤다. 개정 1의 틀린 점은 이렇다.

- 대기를 Tick에서만 처리했다. 설정 바꾸기, 레벨 데이터가 붙은 World의 다시 짓기, 저장, 편입 끝이 대기를 몰라 바뀜이나 고정할 형상을 잃었다.
- 부분 바뀜의 영역 수에 상한이 없었다.
- tile 하나를 지을 때마다 모든 인스턴스를 두 번 훑었다. 표면을 만들 때 칸 목록을 함께 만드는 것으로 바꿨다.
- 상자가 넘친 인스턴스 하나가 컴포넌트 전체를 색인에서 뺐다.
- `disableCollision`의 규칙이 없었다.

알림에 인스턴스 번호를 처음부터 싣자는 제안은 받지 않았다. 번호는 표면을 묶음으로 나눌 때만 쓰고, 나눌지는 NV13d의 측정이 정한다.
