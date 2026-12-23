# Smart Object — 5. 입구와 자리 검증

[목차](README.ko.md)

## 5. SMO5 — 입구

자리에 어디로 다가가고 어디로 나오는지를 정의에 적고, 쓰기 직전에 그 자리가 실제로 비어 있는지 확인한다. 예: 벽에 붙은 벤치의 왼쪽 입구가 상자로 막혔으면 오른쪽을 준다.

UE 5.8 원본: `SOM/Public/Annotations/`, `SOM/Private/Annotations/`, `SOM/Private/SmartObjectSubsystem.cpp`의 `FSmartObjectValidationContext`·`QueryValidatedSlotEntranceLocationsInternal`.

### 5.1 자리의 정의 값

`SmartObjectSlotDefinition::definitionData`에 넣는 엔진 struct 셋이다. 게임이 만든 struct를 더 넣어도 되고, 그 값은 4.8절 함수로 읽는다.

| struct | 필드(기본값) |
|---|---|
| `SmartObjectSlotEntrance` | `offset`·`rotation`(자리 기준), `tags`, `isEntry`(참), `isExit`(참), `traceGroundLocation`(참), `checkTransitionTrajectory`(거짓), `priority`(Normal — 9단계), `trajectoryStartHeight`(80), `trajectorySlotHeight`(40), `transitionCheckRadius`(10) |
| `SmartObjectSlotLink` | `tag`, `linkedSlotId`(같은 정의의 자리 id) |
| `SmartObjectSlotUserCollision` | `useUserCapsuleSize`(참), `capsule` |

실행 사본은 입구·연결·충돌을 자리마다 형식별 목록으로 풀어 둔다. 목록은 적힌 순서이고, 입구 번호는 이 목록의 번호다. 연결은 id 대신 자리 번호다. 연결의 태그가 사전에 없으면 Warning 뒤 빈 태그가 된다.

자리의 월드 위치는 `SmartObjectTemplate::SlotTransform`이 셈한다. 객체의 scale에 음수가 있으면 행렬로 곱한다(UE `FTransform`의 곱과 같다).

### 5.2 검증 filter

`SmartObjectSlotValidationFilter`(`ROCKS_CLASS`)는 들어갈 때와 나올 때의 확인 값을 가진다. 게임이 파생해 기본값을 바꾼다. 요청이 주지 않으면 사용자 Actor의 `SmartObjectUserComponent::validationFilter`, 그것도 없으면 기본 클래스다.

값은 클래스의 생성자가 정한 것이다. UE는 클래스의 기본 객체(CDO)를 읽는다. Rocks에는 살아 있는 기본 객체가 없으므로 요청마다 생성자만 실행한 인스턴스(`ClassDefaultInstance`)를 잠깐 만들어 읽는다. 그래서 Sparks에서 파생한 filter는 native 기반의 값을 그대로 쓴다. 값을 바꾸려면 C++에서 파생한다.

`SmartObjectSlotValidationParams`: `useNavigationFilter`·`navigationFilter`, `searchExtents`((5, 5, 40)), `groundTrace`·`transitionTrace`(`SmartObjectTraceParams`), `useNavigationCapsuleSize`(거짓), `userCapsule`. filter에는 `entry`·`exit` 값 하나씩과 `useEntryParamsForExit`(참 — UE)가 있다.

`SmartObjectTraceParams`: `kind`(Channel·ObjectTypes·Profile — `QueryFilter`로 바뀐다), `traceChannel`(Visibility), `objectTypes`, `profile`, `traceComplex`(거짓). Profile이 World의 테이블에 없으면 Error 뒤 그 trace를 쓰는 확인이 모두 막힌 것으로 끝난다(AiRuntime 12.4절과 같은 규칙). `profile`은 `Name`이 아니라 `String`이다. 생성자는 이름 pool에 닿지 못해 `Name`의 값을 정할 수 없다.

`SmartObjectUserCapsule`: `radius` 35, `height` 180, `stepHeight` 50. 충돌로 바꿀 때 높이는 지름 이상으로 맞추고, 계단 높이만큼 아래를 비운다(UE `GetAsCollider`).

### 5.3 요청과 결과

`SmartObjectEntranceRequest`:

| 필드 | 기본값 |
|---|---|
| `user`(Actor), `validationFilter`, `navAgent`(`Optional<NavAgentProperties>`), `userCapsule`(`Optional`) | 비어 있음 |
| `locationType` | `Entry`(또는 `Exit`) |
| `selection` | `First`(또는 `NearestToSearchLocation`과 `searchLocation`) |
| `projectNavigation`·`traceGround`·`checkTransition`·`checkEntranceOverlap`·`checkSlotOverlap` | 참 |
| `useSlotLocationAsFallback`·`keepUpright` | 거짓 |
| `ignoredActor` | 비어 있음. trace와 겹침에서 뺀다 |

결과 `SmartObjectEntranceResult`: `location`(`NavLocation`), `rotation`, `tags`, `entrance`(`SmartObjectEntranceHandle` = 자리 handle + 입구 번호, 또는 자리 자신), `valid`.

| 함수 | 뜻 |
|---|---|
| `FindEntrance(slot, request)` | 첫 유효한 입구. 없으면 `NotFound` |
| `UpdateEntrance(entrance, request)` | 앞에서 받은 그 입구를 다시 확인한다 |
| `QueryEntrances(world, template, transform, request, out)` | 등록하지 않은 정의의 모든 입구와 유효 여부. 편집기와 배치 도구가 쓴다. 이미 놓은 객체를 검사할 때 `ignoredActor`에 그 Actor를 준다 |

### 5.4 순서

준비에서 실패하면 `NotFound`가 아니라 그 오류다: 겹침 확인에 쓸 캡슐을 알 수 없음, 내비 투영을 요청했는데 navmesh가 없음. UE는 모두 거짓이라 까닭을 알 수 없다.

캡슐(UE와 같다): filter의 `useNavigationCapsuleSize`가 꺼졌으면 filter의 `userCapsule`이다. 켜졌으면 요청의 `userCapsule`, 없으면 사용자 nav agent의 반경·높이와 그 navmesh 설정의 계단 높이다.

1. 후보: `locationType`에 맞는 표지(`isEntry` 또는 `isExit`)가 켜진 입구. UE의 식(`bIsEntry == 요청 || bIsExit == 요청`)은 둘 다 꺼진 입구도 받는다. Rocks는 받지 않는다.
2. 후보가 없고 `useSlotLocationAsFallback`이거나 handle이 자리 자신이면 자리 위치가 후보다.
3. 정렬: 우선순위 높은 것 먼저. 같으면 `First`는 적힌 순서, `NearestToSearchLocation`은 가까운 것 먼저다. 거리도 같으면 적힌 순서다.
4. 사용자 충돌(`SmartObjectSlotUserCollision`)이 자리에서 막히면 모든 후보가 무효다.
5. 후보마다: navmesh 투영(찾은 점이 탐색 상자 안이어야 한다) → 바닥 trace(반지름 1cm 구를 상자 위에서 아래로) → 그 자리의 캡슐 겹침 → 자리까지 가는 길의 캡슐 겹침.
   - 겹침 셋(자리, 입구, 길)은 모두 `transitionTrace` 값을 쓴다. 바닥만 `groundTrace`다.
   - 길은 입구의 `checkTransitionTrajectory`가 켜졌을 때만 본다. 투영과 바닥 보정을 하기 전의 입구 위치에서 시작한다.
   - 자리 위치 후보(2)는 바닥을 trace하고 길은 보지 않는다.
6. 나갈 때는 방향을 180° 돌린다. `keepUpright`면 yaw만 남긴다.

겹침은 막는 것만 본다. object 종류 질의에는 막는 결과가 따로 없어 `OverlapBlocking`이 늘 거짓이므로, 접촉을 버리는 `QueryParams::ignoreTouches`와 `OverlapAny`를 쓴다(UE도 종류 질의에는 any를 쓴다). Smart Object 주인 Actor와 사용자 Actor는 뺀다.

준비의 세부:

- nav agent는 요청의 `navAgent`, 없으면 사용자의 것, 그것도 없으면 `NavAgentProperties`의 기본값이다. 사용자의 것은 Ai 모듈의 `FindActorNavAgent`(`Ai/ActorNavAgent.h`)로 얻는다. EQS와 같은 함수다. 계단 높이는 `NavigationSystem::AgentStepHeight`가 준다.
- `useNavigationCapsuleSize`가 켜졌어도 사용자를 모르면(요청에 `user`·`navAgent`·`userCapsule`이 모두 없으면) filter의 `userCapsule`이다(UE).
- 오류: 사용자가 World의 Actor가 아니면 `StaleHandle`, 찾는 위치가 유한하지 않으면 `InvalidArgument`다. 이 둘은 로그가 없다. 캡슐이나 탐색 범위를 쓸 수 없거나 filter가 아닌 클래스를 주면 `InvalidArgument`, navmesh가 없으면 `NotReady`, 추상 filter는 `Unsupported`, 등록하지 않은 filter는 `NotFound`이고, 모두 Error 로그를 남긴다. 내비 filter에 모르는 영역이 있으면 `ProjectPoint`의 오류가 그대로 올라온다. 캡슐과 trace는 그것을 쓰는 확인을 켰을 때만 본다.

`keepUpright`는 후보를 만들 때 적용한다. 그래서 입구 겹침 확인의 캡슐도 선 모습이다. 자리의 사용자 충돌은 자리의 방향 그대로다(UE).

`UpdateEntrance`는 받은 것 하나만 본다. handle이 자리 자신이면 자리만 본다. UE는 이때 모든 입구를 다시 넣는다. 입구 번호가 범위 밖이면 `InvalidArgument`다. 그 입구가 요청의 `locationType`에 맞지 않으면 후보가 없는 것이라 2번 규칙을 따른다.

`QueryEntrances`는 자리 차례로, 자리 안에서는 확인하는 순서로 준다. 실패한 후보도 넣는다. 그 후보의 위치는 실패한 확인 앞까지 맞춘 것이다. 결과의 `entrance.slot`은 객체가 비고 자리 번호만 있다.

### 5.5 시험

- 후보: 표지 조합 넷 × 요청 둘. 둘 다 꺼진 입구는 나오지 않는다.
- 정렬: 우선순위가 거리보다 먼저다. 같은 우선순위·거리는 적힌 순서다.
- 확인마다 하나씩 막힌 장면: navmesh 밖, 바닥 없음, 입구에 상자, 길 가운데 벽, 자리에 상자. 확인을 끄면 통과한다.
- 주인 Actor와 사용자 Actor의 충돌은 막지 않는다.
- 준비 실패의 오류 종류. 캡슐: `useNavigationCapsuleSize` 둘 × 요청 유무 둘. `ignoredActor`. filter를 고르는 순서 셋.
- 기울어진 객체, 크기 2배 객체의 입구 위치(고정 값과 견준다). 기울어진 객체에서 `keepUpright`의 캡슐(입구는 서고 자리는 기운다).
- `UpdateEntrance`가 다른 입구로 바꾸지 않는다. `QueryEntrances`는 막힌 것도 준다. 할당에 실패하면 결과를 남기지 않는다.
- trace 값의 종류 셋(profile은 막는 것과 지나는 것 하나씩, 없는 이름), 나올 때의 값(`useEntryParamsForExit` 둘), 내비 filter.

시험 filter `TestSlotFilter`는 시험이 준 함수로 생성자의 값을 정한다.
