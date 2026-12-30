# 내비게이션 — 10. 시험용 Actor와 링크 정의 그리기

[목차](README.ko.md)

NV10이다. 레벨에 놓아 경로 찾기를 시험하는 Actor와, 고른 링크를 그리는 표시다. [컴포넌트 도입](../ComponentCatalog/09-StagesDecisions.ko.md)의 CM16c 몫이다.

## 10.1 UE 동작

**시험용 Actor.** `ANavigationTestingActor`(`NS/Private/NavigationTestingActor.cpp`)와 `UNavTestRenderingComponent`(`NS/Private/NavMesh/NavTestRenderingComponent.cpp`)다.

- 두 개를 놓고 하나의 `bSearchStart`를 켜면 그 Actor에서 다른 Actor까지 경로를 찾아 그린다. 짝(`OtherActor`)을 정하지 않으면 레벨의 다른 시험용 Actor와 스스로 짝을 맺고, 두 Actor의 필드를 고친다.
- 옮기거나 필드를 고치면 다시 찾는다. 경로가 무효가 되면 다시 찾는다. 레벨을 연 뒤에는 navmesh 빌드가 끝나기를 기다렸다가 한 번 찾는다.
- `bGatherDetailedInfo`가 켜져 있으면 A*를 한 단계씩 돌려(`DebugPathfinding`) 모든 단계의 node를 저장한다. `ShowStepIndex`로 단계 하나를 골라 열린 집합과 닫힌 집합의 다각형, 부모로 가는 선, 비용을 그린다.
- 그 밖의 질의: 가장 가까운 벽, 반경 안의 자료가 준비되었는지, 다른 Actor까지 자료가 준비되었는지, 다른 Actor까지의 raycast.
- 투영한 자리는 구(반경 20, 되면 초록, 안 되면 빨강), Actor 자리는 흰 상자(반 크기 20), 질의 범위는 파란 상자다.

**링크 정의.** `UNavLinkRenderingComponent`가 주인의 링크 정의를 그린다. 주인을 골랐고 show flag `Navigation`이 켜졌을 때만 보인다. 호의 높이는 길이의 0.4이고 화살촉은 30 cm다. 두 끝에는 `SnapRadius`와 agent의 단차 높이로 만든 반투명 원기둥을 그린다. navmesh에 붙은 링크(9.5절)와 달리 정의한 점을 그대로 보이므로, 붙지 못한 링크를 고칠 때 쓴다.

## 10.2 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND81 | 시험의 주인 | `NavTestActor`에는 설정만 있고 World Subsystem `NavTestSubsystem`이 프레임마다 돌리고 그린다. 그리는 컴포넌트는 없다 | 편집 World의 Actor는 Tick하지 않는다. EQS 시험용 Pawn, Smart Object 시험용 Actor와 같은 구조다 |
| ND82 | 다시 찾는 때 | 입력이 바뀌었거나 navmesh의 빌드 번호나 판이 바뀐 프레임이다. 경로를 관찰하지 않는다 | navmesh가 바뀌어 더 짧은 길이 생겨도 옛 경로는 무효가 되지 않는다. 시험용이라 지금 navmesh의 답을 늘 보여야 한다 |
| ND83 | 짝 | 필드를 고치지 않는다. 짝은 돌릴 때마다 정한다(10.4절) | 스스로 고친 필드는 편집 기록에 없어 되돌리기가 어긋난다 |
| ND84 | 탐색 단계 | 보일 단계 하나만 꺼낸다(`NavMesh::InspectSearch`). 단계의 수를 먼저 세고, 그 단계까지 다시 돌린다 | UE는 모든 단계를 저장한다. node가 2,048개면 단계마다 2,048개씩 쌓여 단계 수의 제곱으로 는다 |
| ND85 | 자료의 준비 | 지었는데 비어 있는 tile은 준비된 것으로 본다(10.3.3절) | UE는 다각형이 없는 tile을 준비되지 않은 것으로 본다. 벽 속의 tile 하나 때문에 늘 붉다. 짓기에 실패해 건너뛴 tile도 같게 본다. 다시 지어도 같은 결과라 기다릴 것이 없고, 실패한 좌표는 Warning으로 남는다 |
| ND86 | 링크 정의 | `NavigationWorldSubsystem`이 선택 표시가 있는 컴포넌트를 훑어 그린다. `navigation.draw`가 켜졌고 편집 World에서 주인을 골랐을 때다 | 링크를 내는 모든 컴포넌트에 바로 된다. 이미 만든 레벨에 컴포넌트를 더하지 않아도 된다. 켜는 조건은 UE와 같다 |
| ND87 | 고른 Actor 확인 | `Navigation`이 `WorldIntegration`에 비공개로 의존한다 | 편집기의 선택 표시가 그 모듈에 있다(`RenderSceneSubsystem`). `WorldIntegration`은 `Navigation`에 의존하지 않으므로 순환이 없다 |
| ND88 | 모서리 띄우기 | `NavMesh::OffsetPathFromCorners`로 넣는다(NV10d) | 시험용 Actor만이 아니라 게임의 경로에도 쓴다 |
| ND89 | 나눠 찾기의 차례 | `ANY_ANGLE`이 아니면 Detour의 나눠 찾기가 `findPath`와 같은 node를 같은 차례로 보게 고친다(10.3.1절) | upstream 1.6.0은 둘이 다르다. 단계 보기가 `FindPath`가 하지 않은 탐색을 보이게 된다. crowd의 경로도 `FindPath`와 같은 통로가 된다. UE는 둘이 처음부터 같다 |

## 10.3 질의(NV10a)

모두 `NavMesh`의 함수다. 게임 스레드의 질의 문맥을 쓴다.

### 10.3.1 탐색 단계

```cpp
struct NavSearchNode {
    NavPolyRef poly;
    // 부모 node의 NavSearchStep::nodes 안 번호다. 시작 node는 −1이다.
    int32 parent;
    Vec3d position;
    double cost;       // 시작부터 이 node까지
    double totalCost;  // cost + heuristic
    uint32 firstVertex, vertexCount;  // NavSearchStep::vertices 안
    bool open;      // 열린 집합이다. 아니면 닫힌 집합이다.
    bool bestPath;  // 가장 좋은 node에서 시작까지의 길 위다.
    bool changed;   // 앞 단계에 없었거나 값이 바뀌었다.
    bool link;      // off-mesh link 다각형이다.
};

struct NavSearchStep {
    explicit NavSearchStep(Allocator& allocator) noexcept;
    uint32 stepCount;  // 탐색 전체의 단계 수다.
    uint32 step;       // 담은 단계다.
    int32 best;        // 가장 좋은 node의 번호다. 없으면 −1이다.
    Array<NavSearchNode> nodes;
    Array<Vec3d> vertices;
};

// step이 음수면 stepCount만 센다. stepCount보다 크면 마지막 단계다.
Result<void> NavMesh::InspectSearch(const NavPathQuery& query, int32 step, NavSearchStep& out) noexcept;
```

- 두 끝의 투영, filter, heuristic 배율, 비용 상한은 `FindPath`와 같다. 탐색은 Detour의 나눠 찾기(`initSlicedFindPath`·`updateSlicedFindPath(1)`)다.
- 단계 0은 시작 node 하나만 열린 상태다. 단계마다 가장 싼 node를 닫고 이웃을 연다. 탐색이 끝난 상태는 단계로 세지 않는다(UE와 같다). 그래서 마지막 단계는 끝 다각형이 열려 있고 아직 꺼내지 않은 때다.
- 한 번 끝까지 돌려 단계를 센다. 담을 단계가 있으면 처음부터 다시 돌려 앞 단계에서 node를 베껴 두고 한 단계 더 간 뒤 견준다. node pool의 번호는 탐색 동안 바뀌지 않으므로 번호로 견준다.
- tile 경계의 다각형은 들어온 쪽마다 node가 따로 있다(upstream `findPath`의 방식). 그래서 같은 다각형이 `nodes`에 둘 이상 나올 수 있다. 끝 다각형의 node가 여럿이면 `best`는 가장 싼 것이다. 탐색도 거기서 끝난다.
- 비용 상한을 넘어 열지 않은 다각형은 담지 않는다. 탐색이 그 node를 만들기는 하지만 비용이 없다.
- 투영하지 못하면 단계가 0개다. 두 끝이 한 다각형이면 역시 0개다.
- 오류: `InvalidArgument`(`FindPath`가 `Invalid`로 보는 입력), `NotReady`(빈 navmesh), `OutOfMemory`. 오류면 `out`은 비어 있다.

Detour에 필요한 고침(`Rocks.patch`):

- `dtNavMeshQuery::getSlicedBestNode()` — 나눠 찾기의 가장 좋은 node다. 밖에서 볼 길이 없다. UE의 `getCurrentBestResult`와 같다.
- 나눠 찾기가 끝 다각형 0을 받는다. `findPath`는 이미 받는다(ND4). 끝점이 navmesh 밖일 때(`requireNavigableEndLocation`이 거짓) 두 길의 답이 같아야 한다. crowd의 경로 요청은 끝 다각형 0을 먼저 거르므로 달라지지 않는다.
- 나눠 찾기가 `findPath`와 같은 차례로 간다(ND89). upstream의 나눠 찾기는 tile 경계에서 들어온 쪽을 가르지 않고, 부모가 같은 이웃을 건너뛴다. 뒤의 것은 `ANY_ANGLE`에만 남긴다. crowd의 경로 요청과 통로 최적화도 이 길을 쓰므로 tile 경계를 지나는 통로가 달라질 수 있다.
- `finalizeSlicedFindPathPartial`이 다각형의 node 가운데 닿은 것 중 가장 싼 것을 고른다. 한 다각형에 node가 여럿이고, 비용 상한으로 열지 않은 node에는 부모가 없다.

### 10.3.2 가장 가까운 벽

```cpp
struct NavWall {
    Vec3d location;
    double distance;
};

// 실패: InvalidArgument(비유한 origin, 음수 반경, 잘못된 filter), NotReady(빈 navmesh),
// NotFound(origin을 투영하지 못함, 반경 안에 벽이 없음).
Result<NavWall> NavMesh::FindNearestWall(const Vec3d& origin, const Optional<double>& maxRadius = {},
                                         const NavQueryFilter* filter = nullptr) noexcept;
```

UE `FindDistanceToWall`이다. 벽은 이웃이 없거나 filter가 지나지 못하는 변이다. `maxRadius`가 없으면 거리를 제한하지 않는다. UE는 벽이 없을 때 0을 돌려주지만 여기서는 `NotFound`다.

### 10.3.3 자료의 준비

```cpp
// start에서 end까지의 선분에서 수평 거리 radius(cm) 안의 tile이 모두 준비되었는지다. 한 점을
// 보려면 같은 점을 두 번 준다.
bool NavigationWorldSubsystem::IsDataReadyAround(const Vec3d& start, const Vec3d& end, double radius,
                                                 const NavAgentProperties& agent = {}) noexcept;
```

UE `HasCompleteDataAroundSegment`와 `HasCompleteDataInRadius`를 하나로 묶었다. tile 좌표 하나가 준비된 조건은 다음 가운데 하나다.

- 붙은 tile이 있다. 다시 짓기를 기다려도 준비된 것이다. 옛 자료로 길을 찾을 수 있다.
- 빌드 경계 안이고, 다시 짓기를 기다리거나 짓는 중이 아니고, 내려간 셀이 아니다. 활성 tile 모드면 활성 tile이기도 해야 한다. 지었더니 비어 있던 tile이다(ND85).

닿는 tile이 하나라도 경계 밖이면 거짓이다. 비유한 위치, 음수 반경, 빈 navmesh도 거짓이다. 거리 상자의 바깥 줄에는 닿는 tile이 반드시 있다. 그래서 상자가 경계의 tile 범위를 넘으면 훑지 않고 거짓이고, 훑는 양은 navmesh의 크기를 넘지 않는다.

## 10.4 시험용 Actor(NV10b)

`NavTestActor`(`Navigation/Testing/NavTestActor.h`)와 `NavTestSubsystem`이다. Root는 위치만 있는 `SceneComponent`다. 레벨에 저장되고, 게임 World에서는 `runInGame`일 때만 돈다.

| 필드 | 기본 | 뜻(UE) |
|---|---|---|
| `agent` | 반경 34, 높이 144 | navmesh를 고르는 크기(`NavAgentProps`) |
| `queryExtent` | (50, 50, 250) | 투영하고 경로의 두 끝을 찾는 반 크기(`QueryingExtent`) |
| `filter` | 기본 filter | 경로, raycast, 벽 찾기(`FilterClass`) |
| `searchStart` | 거짓 | 여기서 짝까지 경로를 찾는다(`bSearchStart`) |
| `otherActor` | 없음 | 짝(`OtherActor`) |
| `costLimitFactor` | 0 | 비용 상한 = 배율 × heuristic 배율 × 직선거리. 0이면 상한이 없다(`CostLimitFactor`) |
| `minimumCostLimit` | 0 | 비용 상한의 아래 끝(`MinimumCostLimit`) |
| `requireNavigableEndLocation` | 참 | 끝점이 navmesh 밖이면 실패다(`bRequireNavigableEndLocation`) |
| `cornerOffset` | 0 | 경로를 모서리에서 띄우는 거리(`OffsetFromCornersDistance` — NV10d) |
| `showDistanceToWall` | 거짓 | 가장 가까운 벽까지 선을 긋는다(`bDrawDistanceToWall`) |
| `showDataReadyInRadius` | 거짓 | `dataReadyRadius` 안의 자료가 준비되었는지(`bDrawIfNavDataIsReadyInRadius`) |
| `queryTarget` | 없음 | 아래 두 질의의 대상 Actor(`QueryTargetActor`) |
| `showDataReadyToTarget` | 거짓 | 대상까지의 자료가 준비되었는지(`bDrawIfNavDataIsReadyToQueryTargetActor`) |
| `showRaycastToTarget` | 거짓 | 대상까지의 raycast(`bDrawRaycastToQueryTargetActor`) |
| `dataReadyRadius` | 0 | 준비를 보는 반경(`RadiusUsedToValidateNavData`) |
| `stepToDraw` | −1 | 그릴 탐색 단계. −1이면 그리지 않는다(`ShowStepIndex`) |
| `showSearchedPolygons` | 참 | 열린 집합과 닫힌 집합의 다각형을 칠한다(`bShowNodePool`) |
| `showBestPath` | 참 | 가장 좋은 node까지의 길을 붉게 그린다(`bShowBestPath`) |
| `showChanges` | 거짓 | 이 단계에 바뀐 node를 도드라지게 그린다(`bShowDiffWithPreviousStep`) |
| `costDisplay` | `Total` | 보일 비용: `Total`, `Heuristic`, `Travelled`(`CostDisplayMode`) |
| `actsAsInvoker` | 거짓 | 둘레의 tile을 짓게 한다(`bActAsNavigationInvoker`) |
| `invokerGenerationRadius`, `invokerRemovalRadius` | 3000, 5000 | invoker의 두 반경(`InvokerComponent`의 필드) |
| `runInGame` | 거짓 | 게임 중에도 돌리고 그린다(`bShouldBeVisibleInGame`) |

**짝.** `searchStart`인 Actor의 짝은 처음 맞는 것이다.

1. `otherActor`가 가리키는 시험용 Actor.
2. 자기를 `otherActor`로 가리키는 시험용 Actor.
3. `otherActor`가 비어 있고 `searchStart`가 꺼진 다른 시험용 Actor.

2와 3은 들어온 차례로 처음 것이다. 둘 다 `searchStart`이고 서로를 가리키면 두 방향의 경로를 모두 그린다. 한 방향 링크를 견줄 때 쓴다.

**돌리기.** `NavTestSubsystem`은 `TickInEditor`가 참이다. 프레임마다 Actor의 필드와 자리, 짝과 대상의 자리를 읽어 앞 프레임과 견준다. navmesh의 `BuildSerial`과 `Version`도 견준다(ND82). 하나라도 다르면 투영, 경로, 단계, 벽, raycast를 다시 한다. 자료의 준비는 켜져 있으면 프레임마다 본다. 기다리는 tile은 navmesh의 판이 바뀌지 않아도 줄어든다.

- navmesh가 아직 없으면 결과를 비우고 기다린다.
- agent로 navmesh를 고르고(`FindAgent`) 그 `NavMesh::FindPath`로 찾는다. 시간은 이 호출만 잰다.
- 게임 World에서 `runInGame`이 꺼져 있으면 아무 질의도 하지 않는다.
- Actor나 대상이 없어지면 그 프레임에 놓는다. 짝이 없어지면 다른 짝을 찾는다.
- invoker는 `RegisterNavigationInvoker`로 이 Actor를 등록한다. 반경이 바뀌면 다시 등록하고, 꺼지거나 Actor가 나가면 푼다. 켜고 끈 Actor에 `NavigationInvokerComponent`도 있으면 등록이 겹친다. 시험용 Actor에는 붙이지 않는다.
- `NavTestSubsystem`은 `NavigationWorldSubsystem` 뒤에 돈다. 같은 프레임에 붙은 tile을 본다.

**그리기.** Subsystem이 World의 디버그 그리기와 글자의 공급자다. 편집기에서 숨긴 Actor는 그리지 않는다. `navigation.draw`와는 상관없다. 놓은 까닭이 보려는 것이라서다(UE도 도형은 show flag를 보지 않는다). navmesh에서 띄우는 높이는 10 cm + agent 반경의 1/10이다.

| 무엇 | 그림 |
|---|---|
| agent | 캡슐(도형 컴포넌트의 기본 색) |
| Actor 자리 | 흰 상자, 반 크기 20 |
| 질의 범위 | 파란 상자 |
| 투영한 자리 | 반경 20의 구와 Actor에서 가는 화살표. 초록. 투영하지 못하면 범위 아래 끝까지 붉은 화살표뿐이다 |
| 경로 | 붉은 화살표(굵기 2, 촉 25). 단계를 그릴 때 `showBestPath`면 그리지 않는다 |
| 가장 가까운 벽 | 주황 선 |
| 반경 안의 준비 | 위아래 1000 cm의 원기둥. 되었으면 초록, 아니면 빨강 |
| 대상까지의 준비 | 두 Actor를 잇는 캡슐. 색은 같다 |
| raycast | 막히면 빨강(막힌 자리에 구, 반경 25), 끝까지 갔고 대상 밑의 다각형에 닿았으면 초록, 높이가 다른 다각형이면 주황 |
| 단계의 다각형 | 열린 것 (255, 128, 0), 닫힌 것 (255, 196, 0) |
| 단계의 node | 부모로 가는 선. 파랑, `showBestPath`의 길은 빨강. 링크는 반 크기 10의 상자. `showChanges`면 바뀌지 않은 것은 흐리게, 바뀐 것은 위로 초록 선 |

글자는 다음과 같다.

- Actor 위: 경로의 결과 한 줄. 예: `Path: cost 1234.50, 57 steps, 83.2 us`. 앞말은 `Path`, `Partial path`, `No path`, `No start on the navmesh`, `No partner`, `No navmesh`다. node가 모자랐으면 `(out of search nodes)`를 붙인다. UE는 이 값을 Details에 읽기 전용으로 둔다.
- 경로의 점: 점의 번호와 들어가는 다각형의 area 이름.
- 단계의 node: 고른 비용(`%.2f`), 링크면 ` [link]`. 닫힌 것은 회색이다. `showBestPath`가 꺼져 있으면 가장 좋은 node만 붉다.

**클래스와 이름.** `ROCKS_CLASS(DisplayName = "Navigation Test", Category = "Navigation")`이다. Subsystem은 Navigation 모듈이 목록에 올린다. Preview World와 비활성 World에는 생기지 않는다.

## 10.5 링크 정의(NV10c)

`NavigationWorldSubsystem::DrawDebug`가 편집 World에서 선택 표시가 있는 컴포넌트를 훑는다(`RenderSceneSubsystem::ForEachEditorSelection`). 에디터는 고른 Actor의 모든 컴포넌트에 표시를 남긴다. 그 가운데 `NavLinkSourceComponent`가 내는 값(`AppendNavigationLinks`)을 컴포넌트의 transform으로 옮겨 그린다. smart link도 같은 부모를 잇는다. 편집기에서 숨긴 Actor의 것은 그리지 않는다(UE와 같다). 떨어짐 투영과 snap은 하지 않는다.

링크 표(`NavLinkTable`)는 쓰지 않는다. 편집 World에서 그 표는 navmesh를 지을 때만 채워진다. 표로 그리면 새로 놓은 링크가 다음에 지을 때까지 보이지 않는다.

- 설정의 agent 가운데 링크가 받는 것이 하나도 없으면 그리지 않는다(UE와 같다). 점이 유한하지 않은 링크도 그리지 않는다. 경고는 navmesh를 지을 때 나온다.
- 호는 9.5절의 `NavLinkArcPoint`를 쓴다. 조각 수는 길이의 1/10에 0.4를 곱한 값과 8 가운데 큰 것이다. 길이 20 m에 80조각이 되므로 64를 넘지 않게 한다. 굵기는 3.5다.
- 화살촉은 지날 수 있는 끝에 30 cm로 그린다. 두 방향이면 양 끝이다.
- 색은 area의 색이다. 모르는 area는 기본 area의 색이다.
- 끝마다 옅은 회색 원기둥((150, 160, 150, 48), 10각)을 그린다. 반경은 `snapRadius`이고, 링크가 받는 agent의 `maxStepHeight`만큼 끝의 위아래로 뻗는다. 높이가 같은 agent는 한 번만 그린다.
- `navigation.draw_links`가 꺼져 있으면 그리지 않는다. `navigation.draw_agent`는 보지 않는다. 정의에는 agent가 없다.

상자 장애물(`NavigationLinkObstacle`)은 그리지 않는다. UE도 이 표시에서는 그리지 않는다.

## 10.6 모서리 띄우기(NV10d)

```cpp
// path의 꺾이는 점을 모서리에서 distance(cm)만큼 띄운다. 실패하면 path는 그대로다.
Result<void> NavMesh::OffsetPathFromCorners(NavPath& path, double distance) const noexcept;
```

UE `FNavMeshPath::OffsetFromCorners`다. 경로는 통로의 문(이웃한 두 다각형이 맞닿은 변) 끝에서 꺾인다. agent의 반경은 navmesh를 지을 때 이미 뺐지만, 정확히 모서리로 걸으면 벽에 스친다.

1. 점마다 그 점이 놓인 문을 찾는다. 문의 두 끝 가운데 하나가 `distance` 안이면 그 끝에서 문을 따라 min(`distance`, 문 길이의 반)만큼 옮긴다. 같은 점이 여러 문의 끝이면 문마다 점이 하나씩 생긴다.
2. 앞의 점에서 곧게 보이는 점까지 건너뛴다. 보이는지는 두 점을 잇는 선이 그 사이의 문을 위에서 보아 차례로 지나는지로 본다. 건너뛰는 선은 문의 두 끝에서 min(`distance`, 문 길이의 반)의 절반 이상 떨어져야 한다. 바로 다음 점으로도 지나지 못하면 막은 문 위에 점을 넣는다. 그 점은 선에 가장 가까운 자리이고, 문의 두 끝에서 min(`distance`, 문 길이의 반)만큼 떨어진다.
3. off-mesh link의 두 끝과 경로의 시작과 끝은 그대로 둔다. area가 달라지는 점은 건너뛰지 않는다.

그래서 고친 경로의 선은 모두 통로의 문을 차례로 지난다. 통로 밖으로 나가지 않는다. 넣는 점마다 다음 문으로 나아가므로 2는 늘 끝난다.

- 점이 100개를 넘으면 하지 않는다.
- 통로와 비용은 그대로다. 비용은 띄우기 전의 값이다(UE와 같다).
- 오류: `InvalidArgument`(비유한이거나 0 이하의 거리), `NotReady`(빈 navmesh), `InvalidArgument`(통로의 다각형이 지금 navmesh에 없음), `OutOfMemory`.

## 10.7 단계와 시험

| 단계 | 내용 |
|---|---|
| NV10a | 탐색 단계, 가장 가까운 벽, 자료의 준비, Detour 고침 둘 |
| NV10b | 시험용 Actor와 Subsystem, 그리기와 글자 |
| NV10c | 링크 정의 그리기 |
| NV10d | 모서리 띄우기 |

**NV10a.**

- 단계: 넓은 바닥에서 단계 0은 시작 node 하나, 단계마다 닫힌 node가 하나씩 늚, 마지막 단계에 끝 다각형이 열려 있음, 큰 번호는 마지막 단계, 음수는 수만. 부모를 따라가면 시작에 닿음. `changed`는 앞 단계를 따로 꺼내 견준 것과 같음. 마지막 단계의 길이 `FindPath`의 통로와 같음. 링크 node. 투영 실패, 한 다각형, 끝점이 navmesh 밖, node 부족, 비용 상한, 할당 실패, 부른 뒤의 `FindPath`가 그대로임.
- Detour 고침: 끝 다각형 0의 나눠 찾기가 `findPath`와 같은 통로를 냄. 상자를 사이에 둔 서른여섯 짝에서 나눠 찾기와 `findPath`의 통로와 비용이 같음.
- 벽: 가운데에서 가까운 변, 반경 밖, filter가 막는 area의 경계, tile 경계는 벽이 아님, 오류마다.
- 준비: 빈 navmesh, 붙은 tile, 다시 짓기를 기다리는 tile, 짓는 중인 새 tile, 비어 있는 tile, 경계 밖, 내려간 셀, 활성이 아닌 tile, 대각선 선분이 지나지 않는 tile은 보지 않음, 아주 큰 반경.

**NV10b.** 짝의 세 규칙과 양방향, 짝을 지움, 옮기면 다시 찾음, 바뀐 것이 없으면 찾지 않음, 장애물이 생겨 돌아감과 없어져 다시 곧게 감, 필드마다 결과가 바뀜, 비용 상한의 셈, 게임 World에서 `runInGame`, 편집기에서 숨김, invoker의 등록·반경·풀기, 글자의 앞말마다, 단계의 그림과 글자, 대상이 없어짐, 고른 agent의 navmesh, 가리키던 Actor가 없어진 짝, Subsystem이 없는 World.

**NV10c.** 고른 Actor만, `navigation.draw`와 `draw_links`, 방향마다 촉의 수, transform, 여러 링크, smart link, agent 마스크와 높이가 같은 agent, 모르는 area, 숨긴 Actor, 게임 World에는 없음.

**NV10d.** ㄱ자 모서리, 문이 거리의 두 배보다 좁음, 링크를 지나는 경로와 링크 옆에서 시작한 경로, 점이 둘뿐인 경로, 바뀐 navmesh의 경로, 할당 실패, 옮긴 점이 모두 통로 안임(무작위 지형 — 이어진 모서리, 한 점에 모인 문, 보이는 점 건너뛰기, area 경계가 이 지형에서 나온다. 따로 단언하지는 않는다).

## 10.8 UE와 다른 점(9.10절에서 이어짐)

82. 짝을 맺어도 필드를 고치지 않는다. 둘 다 시작이면 두 경로를 그린다(ND83).
83. navmesh가 바뀔 때마다 다시 찾는다. 벽과 raycast도 그때 다시 한다. UE는 경로가 무효가 될 때만 경로를 다시 찾고, 벽과 raycast는 옮길 때만 한다(ND82).
84. 탐색 단계를 하나만 저장한다(ND84). 상세 정보를 끄는 `bGatherDetailedInfo`가 없다. 단계의 수를 세는 탐색 한 번은 늘 한다.
85. 거꾸로 찾기(`bBacktracking`)와 계층 경로 찾기(`bUseHierarchicalPathfinding`)가 없다. 질의에 그 기능이 없다(1.1절, 차이 17).
86. 글자의 화면 자리를 옮기는 `TextCanvasOffset`이 없다. 글자가 늘 보인다. UE의 글자는 show flag `Navigation`이 켜졌을 때만 나온다.
87. 지었더니 비어 있는 tile도 준비된 것이다(ND85).
88. Root가 캡슐 컴포넌트가 아니다. agent의 크기는 그림으로만 보인다. 그래서 편집기에서 크기를 고쳐도 다른 컴포넌트의 값이 바뀌지 않는다.
89. 링크 정의를 그리는 컴포넌트가 없다(ND86). 호의 조각 수에 상한이 있다.
90. 모서리 띄우기에서 막은 문 위의 점이 결과에 남는다. UE는 그 점에 다각형 번호를 주지 않아 결과에 넣지 않고, 선이 통로를 벗어날 수 있다. UE는 문의 끝에 닿는 선으로도 점을 건너뛰어 다시 모서리에 스칠 수 있다. 여기서는 떨어지게 한다. 보이는 점 찾기의 상한(200번)은 없다. 할당에 실패하면 경로를 고치지 않고 오류를 낸다.
91. 탐색의 node가 다각형마다 하나가 아니라 들어온 쪽마다 하나다(upstream `findPath`). 단계 보기에도 그대로 나온다.
