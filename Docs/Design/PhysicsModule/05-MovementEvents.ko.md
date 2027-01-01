# 물리 모듈 — 5. sweep 이동과 이벤트

[목차](README.ko.md)

이 장의 코드는 World 모듈(`PrimitiveComponent`·`SceneComponent`)에 들어간다. 물리는 4장 질의만 제공한다. UE에서도 이동·overlap 장부는 컴포넌트 쪽 코드다(`E/Private/Components/PrimitiveComponent.cpp`).

## 5.1 `MoveComponent`

`PrimitiveComponent::MoveComponent(delta, newRotation, sweep, HitResult* outHit, MoveFlags, TeleportMode)` — UE `MoveComponentImpl`(`PrimitiveComponent.cpp:3250`)과 같은 순서다.

1. **최소 이동.** sweep이고 이동 제곱 거리가 (4·`KindaSmallNumber`)² 이하이며 회전이 같으면 아무것도 하지 않는다(`:3283–3296`).
2. **sweep 없음.** transform을 바로 바꾸고 overlap을 갱신한다(`:3311–3317`).
3. **sweep.** `ComponentTraceAll`을 시작 회전으로 고정해 부른다(`:3354`).
   - 채널 = 자기 object type, 응답 = 자기 실효 응답 묶음(`WorldCollision.cpp:476`, `PrimitiveComponent.cpp:3202`).
   - 무시: `moveIgnoreActors`·`moveIgnoreComponents`, 자기 Actor(`WorldCollision.cpp:535–557`).
   - 자기 `generateOverlapEvents`가 거짓이면 겹침을 무시한다(`ignoreTouches` — `:3351`).
   - 형상: 컴포넌트의 단순(convex) 형상 각각(complex 제외).
4. **pullback.** 모든 hit의 `time`에서 clamp(0.1, 0.1/D, 1/D) + 0.001을 뺀다(D = 이동 거리 cm — `:3095–3099`·`:3361`). D가 10 cm를 넘으면 거리로 1 cm + 0.001·D다(개정 15 정정 — 전에는 "약 0.1 cm"라 적었다). 이름 있는 상수(`PullbackTime` 0.1, `PullbackTimeSlack` 0.001)로 둔다.
5. **막는 hit 고르기.** 시작 겹침 중 `impactNormal · delta`가 가장 작은 것, 없으면 첫 시작 겹침 아닌 막음(`:3380–3395`). 빠져나가는 방향(내적 > `InitialOverlapTolerance` 0)의 시작 겹침은 무시한다(`MoveFlags::NeverIgnoreBlockingOverlaps`면 무시하지 않음 — `:3135–3162`).
6. **도착.** 시작 + time·delta. 이동이 너무 작으면 시작점에 머문다(`:3434–3456`).
7. **겹침 수집.** 상대도 `generateOverlapEvents`이고 막는 hit의 time 이전인 겹침을 중복 없이 대기 목록에 둔다(`:3399–3420`).
8. **반영.** transform 적용(부착 전파·body 이동 — 3.3절) → `UpdateOverlaps(대기 목록)`(5.3절) → 막는 hit가 있으면 hit 발행(5.4절, `DispatchBlockingHit` — `:3588–3603`).

- `MoveOptions`(UE `EMoveComponentFlags` — bool 칸의 값 struct, 7.1.10절): `skipPhysicsMove`(3.4절 결과 반영), `neverIgnoreBlockingOverlaps`, `disableBlockingOverlapDispatch`(시작 겹침 hit 발행 안 함 — `:3539`), `teleport`. UE의 다른 표지는 쓰는 곳이 생길 때 더한다.
- 묶은 이동(UE `FScopedMovementUpdate` — 여러 이동의 overlap 갱신을 끝에 한 번)은 PH12b다([11.3절](11-CharacterMovementHooks.ko.md)). base 무시(`MOVECOMP_IgnoreBases`)는 PH12c다(11.4절).

## 5.2 침투 해소

이동 컴포넌트(D4·CM12)가 쓰는 도우미다(UE `UMovementComponent::SafeMoveUpdatedComponent`·`ResolvePenetration` — `E/Private/Components/MovementComponent.cpp:558–699`).

- `PrimitiveComponent::ComputePenetration(MtdResult&, shape, position, rotation)`: 이 컴포넌트와 주어진 형상의 최소 이동 방향·거리(UE `PrimitiveComponent.h:3177`). Jolt `CollideShape`의 `mPenetrationAxis`·`mPenetrationDepth`(J11)로 구한다.
- `SafeMove`(`MovementComponent::SafeMoveUpdatedComponent` — 7.1.13절): sweep 이동이 시작 겹침이면 `ResolvePenetration` 뒤 원래 이동을 다시 시도한다. 조정량 = `normal × ((depth 또는 0.125) + PenetrationPullbackDistance 0.125 cm)`. 0.1 cm 부풀린 겹침 시험이 비면 teleport, 막히면 sweep, 그다음 MTD 합산, 그다음 이동량을 더한 시도 순이다(UE와 같은 순서·같은 상수 — 이름 있는 상수).
- D4의 이동 컴포넌트는 지금 sweep 없이 동작한다(엔진 런타임 26장). CM12 때 이 도우미로 바꾼다.

## 5.3 overlap

UE `UpdateOverlapsImpl`(`PrimitiveComponent.cpp:4464–4653`)과 같다. overlap은 **질의 기반**이다(시뮬레이션 접촉이 아니다 — 시뮬레이션 body도 결과 반영 이동 때 같은 경로로 갱신된다, 3.4절).

- 장부: 컴포넌트마다 `overlappingComponents`(대칭으로 양쪽에 기록 — `:4126–4127`). NATIVE(영속 아님).
- 시작 조건: 양쪽 `generateOverlapEvents` && 양쪽 응답의 최소가 Overlap(`:224–231`). 이미 있으면 건너뛴다(`:4112`).
- 갱신(`UpdateOverlaps(대기 목록, 끝 transform)`):
  1. 소유 Actor가 BeginPlay 전이면 하지 않는다(Actor 단위 — `:4471–4475`).
  2. 대기 목록의 시작을 먼저 발행한다(`:4490–4497`).
  3. 끝 위치에서 `ComponentOverlapAll(ignoreBlocks)`로 새 목록을 얻는다. transform이 같으면 직전 결과를 다시 쓴다(`:4507–4553`).
  4. 옛 목록 − 새 목록은 끝, 새 목록 − 옛 목록은 시작(끝 먼저 — `:4559–4626`).
  5. 루트면 같은 Actor 자식은 빼고, 자식 컴포넌트는 재귀로 갱신한다(`:4486`·`:4643–4653`).
  6. 자기 `generateOverlapEvents`가 꺼져 있으면 기존 겹침을 전부 끝낸다(`:4632–4639`).
- 다시 계산하는 때: 이동(5.1절), BeginPlay(UE `UpdateInitialOverlaps` — `E/Private/Actor.cpp:4851–4887`), 충돌 설정 변경(`PrimitiveComponentPhysics.cpp:1434–1446`), Actor 충돌 켜고 끄기(`Actor.cpp:5322–5338`), 파괴(전부 끝 — `PrimitiveComponent.cpp:2026–2044`).
- 발행 순서(`:4135–4166`): 자기 `OnComponentBeginOverlap` → 상대 `OnComponentBeginOverlap`(sweep이면 뒤집은 hit) → 새 Actor 쌍이면 양쪽 `NotifyActorBeginOverlap` → 양쪽 `OnActorBeginOverlap`. 끝은 대칭 제거 뒤 컴포넌트 → 마지막 겹침이었으면 Actor(`:4174–4231`).
- 발행 중 재진입(이벤트 안에서 이동·파괴)은 UE처럼 허용하되, 장부 순회는 복사본으로 하고 파괴된 상대는 약한 참조로 건너뛴다.

## 5.4 hit

| 출처 | 동작 | UE |
|---|---|---|
| sweep 이동의 막는 hit | 자기 Actor(`selfMoved` 참)와 상대 Actor(뒤집은 hit)에 발행. 순서: `NotifyHit` → `OnActorHit` → `OnComponentHit`, `normalImpulse` 0 | `PrimitiveComponent.cpp:3588–3603`, `Actor.cpp:3525–3556` |
| 시뮬레이션 접촉 | `notifyRigidBodyCollision`이 참인 body의 접촉 쌍마다 `ContactNotice` 하나(첫 접촉점 + 접촉점들 + 누적 충격량). step 안에서는 값만 복사하고 PhysicsResults에서 스텝 순서대로 발행. 상대도 켰으면 상대 쪽 항목이 따로 생긴다 | `PhysScene_Chaos.cpp:1043–1130`·`1195–1218`, `Actor.cpp:5690–5736` |

- 시뮬레이션 hit의 `HitResult`는 첫 접촉으로 만들고 `normalImpulse`는 누적 충격량(N·s → kg·cm/s)이다. Jolt에서 solver 충격량을 읽는 방법은 6.4절.
- 한 스텝 안의 같은 쌍 접촉은 하나로 합친다(첫 접촉점, 충격량 합). 스텝이 다르면 따로 발행한다(UE key가 쌍과 solver 시간 — 7.1.12절).
- 발행은 Actor·컴포넌트 이벤트(구독형 통지 — 컴포넌트 도입 CR7)가 있어야 한다. CR7 전에는 가상 hook(`Actor::NotifyHit`·`NotifyActorBeginOverlap` 등)만 부른다(7.1절 단계 선행).

### 5.4.1 접촉 쌍 시작·끝(PH10 — Rocks 확장)

2026-12-11 Sparks 세션 요청(ScriptRuntime 15장 19.9절 f3-D6): 언어 `on CollisionEnter`·`on CollisionExit`는 접촉 쌍마다 시작 한 번, 끝 한 번이다. UE에는 없다(UE hit는 접촉이 이어지면 스텝마다 나고 끝 통지가 없다). 이름은 Rocks가 정한다.

- 단위: 컴포넌트 쌍이다(같은 컴포넌트의 부분끼리 — skeletal 뼈 body 사이 — 는 뺀다). 받는 쪽은 그 접촉 부분이 `notifyRigidBodyCollision`을 켠 컴포넌트다(hit와 같은 문 — 알림 표지가 없는 쌍은 장면이 모으지도 않는다). 양쪽이 켰으면 양쪽이 각각 받는다.
- 시작: 스텝의 접촉 통지에서 장부에 없는 쌍이고, 그 통지의 하위 형상 쌍(Jolt manifold — UE 형상 쌍 constraint) solver 충격량(CCD로만 닿았으면 그 통지의 추정값 — 6.4절)이 0이 아니거나 probe 접촉(겹침 깊이 0 이상)일 때다(UE `EventDefaults.cpp:173` — 충격량 0인 형상 쌍은 이벤트가 없다). body 쌍 충격량으로 보지 않는다: weld body에서 루트가 바닥을 밀어도 떠 있는(speculative) weld 자식 컴포넌트는 시작이 없다. 부분이 둘 이상인 body는 manifold reduction을 끈다(7.1.24절 — 합친 manifold는 하위 형상 ID 하나만 남아 다른 컴포넌트의 접촉이 한 부분으로 보고된다). `HitResult`·`normalImpulse`는 그 스텝의 쌍 첫 접촉으로 hit와 같은 규칙으로 만든다(속도 변화 문턱 — 7.1.12절 — 은 보지 않는다).
- 이어짐: 장부에 있는 쌍은 Jolt가 접촉(speculative 접촉 포함)을 알리는 동안 이어진다. 시작보다 느슨해 닿았다 떨어졌다 하는 떨림이 없다. body가 바뀌어도(물리 상태 다시 만들기·weld 변경) 다음 스텝 통지에 같은 컴포넌트 쌍이 있으면 끝·시작 없이 이어진다(쌍은 컴포넌트 단위다).
- 잠듦: Jolt는 body가 잠들면 그 접촉에 `OnContactRemoved`를 부르고 더는 알리지 않는다(`ContactListener.h:103-104`). 그래서 Jolt 제거 통지를 쓰지 않는다. 통지가 없는 스텝에 쌍의 마지막 접촉 body 둘이 모두 활성이 아니면(잠듦·Static·멈춘 Kinematic) 이어진 것으로 둔다(활성 body는 닿아 있으면 반드시 알린다).
- 끝: 통지가 없는 스텝에 다음 하나면 끝이다.
  1. 마지막 접촉 body 하나라도 활성이다(떨어졌다).
  2. body가 없어졌다(컴포넌트 파괴, 또는 물리 상태를 다시 만들었는데 새 body가 그 스텝에 알리지 않았다 — 뒤에 실제로 밀면 새 시작이다).
  3. 부분이 없거나 다른 컴포넌트다(weld 변경).
  4. 부분 충돌 켬이 접촉에 끼지 않는다(NoCollision·QueryOnly) 또는 body 물리가 꺼졌다(9.9.5절).
  - 그 스텝 접촉 통지를 용량 때문에 놓쳤으면 끝 판정을 하지 않는다(놓침 Warning은 이미 남는다).
  - 끝은 시작을 받은 쪽에 보낸다(쪽마다 시작·끝이 짝을 이룬다).
- 알림 표지 바꾸기: 시작을 받은 쪽의 마지막 접촉 부분이 알림을 끄면 다음 스텝에 그 쪽에만 끝을 보낸다. 통지 유무·잠듦과 상관없다(깨어 있으면 바로, 잠들었으면 깰 때까지 미뤄지던 차이를 없앤다). 접촉 중 알림을 켠 쪽은 그 쪽 부분의 실제로 민 접촉(위 시작 조건)이 있는 스텝에 시작을 받는다. 상대 쪽은 영향이 없다.
- 발행: 스텝마다 끝 → 시작(각각 쌍 키 순)으로 쌓고, 프레임의 PhysicsResults에서 깨움·잠듦 이벤트 뒤·hit 앞에 스텝 순서대로 낸다.
  - `PrimitiveComponent::componentContactBegan(self, otherActor, otherComponent, hit)`·`componentContactEnded(self, otherActor, otherComponent)`(구독형 이벤트, 리플렉션 — Actor·컴포넌트 인자는 `WeakObjectRef`).
  - 받는 컴포넌트·Actor가 사라졌거나 파괴 대기면 그 쪽만 내지 않는다(상대 쪽은 낸다).
  - 장면이 없어지면(World 끝) 남은 쌍의 끝은 내지 않는다.
  - 외부 물리 관찰자(Sparks f3d — `World::SetExternalPhysicsObserver`)는 Sparks 세션이 이 발행 자리에 붙인다.
- 장면 장부: 쌍 키(컴포넌트 handle 둘, 작은 쪽 먼저) 순 배열이다. 칸은 마지막 접촉 body·부분, 각 쪽 받음 표지, Actor다. 스텝마다 그 스텝 통지에서 만든 쌍(키 순 정렬, 같은 키는 첫 통지)과 병합한다(통지 n·장부 m — O(n log n + m)).
- 시험(`PhysicsContactPairTests.cpp` — Physics):
  - 떨어진 상자가 바닥에 닿으면 첫 기록이 시작이다(바닥 컴포넌트·hit 법선 위). 기본 반발(0.3)로 튀어 떨어지면 끝·시작이 번갈아 나고(실제 분리), 잠들 때 마지막은 시작이다. 잠든 뒤 여러 스텝 머물러도 더 나지 않는다(잠듦은 끝이 아니다). 들어 올리면(teleport) 끝 한 번이다.
  - 바닥을 파괴하면 상자에 끝이다(파괴는 프레임 끝에 처리되므로 body가 없어진 다음 스텝). 잠든 채 바닥 충돌을 QueryOnly로 바꾸면 끝이다.
  - 알림을 끈 쪽은 받지 않고, 양쪽이 켜면 양쪽이 받는다.
  - weld(리뷰 반영): 바닥에 놓인 루트 상자(알림 끔) 옆 weld 자식(알림 켬)이 1 cm 떠 있으면 루트가 바닥을 밀어도 자식은 시작·hit가 없다. 자식을 바닥 높이로 내리면 자식이 시작·hit를 받는다(hit는 body 쌍의 받는 쪽마다 하나라 루트도 알림을 켜면 정렬상 앞인 루트 통지로 난다 — UE도 proxy 쌍마다 첫 형상 쌍).
  - probe: ProbeOnly 바닥을 지나 떨어지는 상자는 겹치면 시작, 빠져나가면 끝이다.
  - body 물리 끔(9.9.5절): 잠든 상자 body의 물리를 끄면 끝이다.
  - 알림 끄기·켜기: 접촉 중 받는 쪽 알림을 끄면 깨어 있든 잠들었든 다음 스텝에 끝 한 번이다. 잠든 채 다시 켜면 시작이 없고, 깨우면 시작이다.
  - 다시 만들기: 바닥에 놓인 상자의 물리 상태를 다시 만들면 끝·시작 없이 이어진다.
  - skeletal(WorldIntegration `SkeletalMeshContactPairTests.cpp`): 뼈 body 여럿이 같은 바닥에 닿아도 쌍 하나다(시작·끝이 번갈아 가고 열린 쌍 하나, 같은 컴포넌트 상대 없음).

## 5.5 게임 코드 접점

| 이벤트 | 컴포넌트 | Actor |
|---|---|---|
| overlap 시작·끝 | `OnComponentBeginOverlap`·`OnComponentEndOverlap`(CR7) | `NotifyActorBeginOverlap`·`NotifyActorEndOverlap`(가상), `OnActorBeginOverlap`·`OnActorEndOverlap`(CR7) |
| hit | `OnComponentHit`(CR7) | `NotifyHit`(가상), `OnActorHit`(CR7) |
| 접촉 쌍 시작·끝(Rocks — 5.4.1절) | `componentContactBegan`·`componentContactEnded` | — |
| 깨움·잠듦 | `OnComponentWake`·`OnComponentSleep`(CR7) | — |
| 물리 상태 바뀜 | `OnComponentPhysicsStateChanged`(CR7 — UE `PrimitiveComponent.cpp:971`) | — |

Sparks 바인딩(언어 엔진 통합)은 이 이벤트를 그대로 노출한다(LC 단계 — 별도 문서).

## 5.6 순간 이동(`TeleportTo`)

Actor를 정한 자리로 바로 옮긴다. 그 자리가 막혔으면 가까운 빈자리를 찾아 놓고, 없으면 옮기지 않는다. UE `AActor::TeleportTo`(`E/Private/Actor.cpp:764`)와 `UWorld::FindTeleportSpot`·`EncroachingBlockingGeometry`(`E/Private/LevelActor.cpp:1123`·`1443`)다. 능력의 이동 task([능력 체계](../Abilities/07-TasksTargeting.ko.md) 7.2절)가 처음 쓴다.

```cpp
const auto moved = actor.TeleportTo(destination, facing);
if (moved && !moved.Value()) { /* 놓을 자리가 없다. Actor는 그대로다 */ }
```

| Rocks | 하는 일 |
|---|---|
| `Actor::TeleportTo(location, rotation) → Result<bool>` | 자리를 찾아 놓는다. 거짓이면 놓을 곳이 없어 그대로다. 이미 그 자리면 참이다 |
| `FindTeleportSpot(world, actor, location, rotation) → Result<Optional<Vec3d>>` | 옮기지 않고 놓을 자리만 찾는다. AI가 갈 수 있는지 묻는 데 쓴다 |
| `EncroachesBlockingGeometry(world, actor, location, rotation, adjustment) → Result<bool>` | 그 자리에서 막는 것과 겹치는지 본다. `adjustment`를 주면 빠져나갈 방향과 거리도 센다 |

**겹침을 보는 컴포넌트.** 이동 컴포넌트가 있으면 그것이 옮기는 컴포넌트 하나만 본다. 없으면 루트와 그 아래의 모든 컴포넌트를 본다. 질의 충돌이 꺼진 것은 뺀다. 채널과 응답, 이동 무시 목록은 이동 sweep과 같다(5.1절).

- 구·상자·캡슐은 자기 형상을 `EncroachEpsilon`(0.15 cm)만큼 줄여 본다. 벽에 딱 붙은 자리를 막힌 것으로 보지 않게 한다. 다른 컴포넌트는 자기 body로 보고, 빠져나갈 방향은 세지 못한다.
- 빠져나갈 방향은 겹친 body마다 최소 이동(MTD)을 더한 것이다. 하나라도 셀 수 없으면 방향이 없는 것이다. 일부만으로 밀면 벽 반대쪽으로 나갈 수 있다. 컴포넌트가 여럿이면 앞의 방향과 나란한 몫을 빼고 더한다.
- 함께 옮겨지는 Actor(루트 아래에 붙은 것)는 보지 않는다. UE는 `ChildActorComponent`의 Actor만 뺀다.
- 파괴를 요청한 Actor와 컴포넌트는 보지 않는다. Rocks는 프레임 끝에 정리하므로 그때까지 body가 남는다. UE는 바로 등록을 푼다. 없앤 자리에 같은 프레임에 새로 놓을 수 있어야 한다.

**자리 찾기.** 그 자리가 비었으면 그대로다. 막혔으면 방향의 Z만, XY만, 둘 다를 차례로 해 본다. 아직 시작하지 않은 Actor(`Playing` 전)는 XY의 부호와 축을 바꾼 여덟 가지를 모두 해 본다. 게임 중에는 첫 것만 본다. 벽 반대쪽으로 넘어가지 않게 하려는 것이다. 모두 막혔으면 자리가 없다.

**옮기기.** 루트를 `TeleportMode::TeleportPhysics`로 옮긴다. 속도는 그대로이고 겹침은 끝 위치에서 갱신한다. 루트가 없으면 거짓이다. 자리를 찾았는데 루트가 `Movable`이 아니면 `InvalidArgument`다. 루트가 Primitive가 아니어도 그 아래의 컴포넌트로 자리를 찾는다. UE는 찾지 않고 그대로 옮긴다. 이동 컴포넌트에는 따로 알리지 않는다. 캐릭터는 다음 이동 때 밖에서 옮겨진 것을 알아채고 바닥을 다시 찾는다([엔진 런타임](../EngineRuntime/35-CharacterMovement.ko.md) 35장).

UE와 다른 점:

- UE의 `bIsATest`는 이름과 달리 Actor를 실제로 옮긴다. Rocks는 옮기지 않는 `FindTeleportSpot`을 따로 둔다. 검사 없이 옮기는 `bNoCheck`는 `SetWorldLocationAndRotation`이다.
- UE는 루트의 bounds 중심이 Actor 위치와 다르면 그 차이를 더한 자리에서 겹침을 본다. 형상을 두 번 옮긴 셈이라 엉뚱한 자리를 본다. Rocks는 옮겨질 자리에서 본다.
- UE는 자기 body로 보는 컴포넌트에서 겹치기만 해도(막지 않아도) 막힌 것으로 본다. Rocks는 막는 것만 본다.

Actor를 만들 때 자리를 고르는 규칙은 [5.7절](#57-spawn할-때의-충돌)이고 같은 함수를 쓴다.

## 5.7 Spawn할 때의 충돌

Actor를 막힌 자리에 만들 때 어떻게 할지를 정한다. UE `ESpawnActorCollisionHandlingMethod`(`E/Classes/Engine/EngineTypes.h:4411`)와 `AActor::PostActorConstruction`(`E/Private/Actor.cpp:4430`)이다.

```cpp
SpawnParams params = SpawnParams::At(muzzle);
params.spawnCollision = SpawnCollisionMethod::AdjustOrFail;
auto crate = world.SpawnActor<Crate>(params);
if (!crate && crate.Error() == ErrorCode::NotFound) { /* 놓을 자리가 없다 */ }
```

| `SpawnCollisionMethod` | 막혔을 때 | UE |
|---|---|---|
| `Default` | 더 낮은 순위의 값을 따른다. 끝까지 `Default`면 `AlwaysSpawn`이다 | `Undefined` |
| `AlwaysSpawn` | 검사하지 않고 그 자리에 만든다 | `AlwaysSpawn` |
| `AdjustOrSpawn` | `FindTeleportSpot`이 찾은 자리로 옮긴다. 없으면 그 자리에 만든다 | `AdjustIfPossibleButAlwaysSpawn` |
| `AdjustOrFail` | `FindTeleportSpot`이 찾은 자리로 옮긴다. 없으면 만들지 않는다 | `AdjustIfPossibleButDontSpawnIfColliding` |
| `FailIfBlocked` | 만들지 않는다 | `DontSpawnIfColliding` |

**값을 정하는 순서.** `SpawnParams::spawnCollision`이 `Default`가 아니면 그것이다. 아니면 Actor의 `spawnCollision` 필드다. 필드는 클래스 생성자가 기본값을 정하고, 지연 Spawn이면 `FinishSpawning` 전에 바꿀 수 있다. `Actor`의 기본값은 `AlwaysSpawn`, `Pawn`의 기본값은 `AdjustOrFail`이다(UE `E/Private/Pawn.cpp:93`). 인자로 준 값은 이번 Spawn에만 쓰고 필드를 바꾸지 않는다. UE는 인자의 값을 필드에 써서 남긴다.

**때.** `FinishSpawning`에서 모든 Component `OnAwake` 뒤, `OnFrameworkPostAwake` 앞이다(UE `InitializeComponents`와 `PostInitializeComponents` 사이). Component가 모두 등록되어 body가 있고, 자동 Possess처럼 자리를 읽는 일은 아직 하지 않았다.

**옮기기.** `TeleportTo`와 같다. 속도를 만들지 않고 아직 시작하지 않은 Actor이므로 옆 방향 여덟 가지를 모두 본다. 아직 초기화하는 중이라 루트가 `Static`이어도 옮긴다(UE와 같다). 옮기는 동안 이벤트를 받은 코드가 이 Actor를 없앴으면 Spawn은 실패한다.

**실패.** `OnAwake`가 실패한 것과 같은 길로 정리한다. `OnAwake`는 성공했으므로 `OnDestroy`를 받는다. `SpawnActor`와 `FinishSpawning`은 `NotFound`를 돌려주고 Warning 로그(`SpawnBlocked`)에 타입과 자리를 적는다. hook이 `NotFound`로 실패해도 같은 오류이므로 둘을 가르려면 로그를 본다. 검사 자체가 실패하면(할당 실패) 그 오류로 실패한다.

**경우별 적용.** 규칙은 게임 코드가 새 Actor를 놓을 때만 쓴다. 이미 자리가 정해진 것을 되살릴 때는 쓰지 않는다.

| 만드는 길 | 적용 | 까닭 |
|---|---|---|
| `SpawnActor`, `SpawnActorDeferred` + `FinishSpawning`(게임 World, `BeginPlay` 앞뒤 모두) | 예 | UE도 `bActorsInitialized` 뒤의 모든 Spawn에 쓴다 |
| Sparks의 Actor Spawn | 예(클래스의 값) | 위와 같은 함수다 |
| 게임 코드의 prefab Spawn(`SpawnPrefab`) | 예(아래 규칙) | UE에서 블루프린트 Actor를 만드는 일에 해당한다 |
| 맵을 채우는 함수(`MapDesc::populate`) 안의 Spawn | 인자로 준 값만 | 놓는 차례에 따라 결과가 달라지지 않게 클래스의 값은 보지 않는다. UE에서는 `bActorsInitialized` 앞이다 |
| 편집 World의 Spawn | 아니요 | UE 편집 World는 Actor를 초기화하지 않아 이 단계에 오지 않는다. 끌어 놓기의 자리는 편집기가 정한다 |
| 레벨 읽기와 스트리밍, 레벨에 놓인 prefab 펼치기 | 아니요 | UE `RouteActorInitialize`에는 이 단계가 없다. 디자이너가 놓은 자리를 지킨다 |
| `World::AdoptActors`로 직접 편입 | 구간(`ActorAdoptGroup::spawnCollision`)이 정한 대로, 기본 `AlwaysSpawn` | 부르는 쪽이 새로 놓는 것인지 되살리는 것인지 안다 |
| 복제로 받은 Actor와 prefab의 부분(`PrefabPartialSpawn`) | 아니요(`AlwaysSpawn`) | 자리는 서버가 정했다(UE `E/Private/PackageMapClient.cpp:762`) |
| 저장한 Actor와 prefab을 되살리기(WorldSave) | 아니요(`AlwaysSpawn`) | 저장할 때 있던 자리다. 만들지 않으면 저장 내용을 잃는다 |
| 편집 중 클래스가 바뀌어 다시 만들기(재생성) | 아니요 | 전에 있던 자리다 |
| Controller, PlayerState, GameState 같은 프레임워크 Actor | 기본 `AlwaysSpawn` | 충돌이 없다. Pawn이 만드는 AI Controller는 인자로 `AlwaysSpawn`을 준다(UE `E/Private/Pawn.cpp:395`) |

**prefab.** `SpawnPrefabParams::spawnCollision`이 같은 뜻이고, `Default`면 최상위 루트 Actor의 필드를 따른다. `SpawnPrefabArchetype`도 같다.

- 묶음의 모든 Actor가 깨어난 뒤, 켜기(`OnEnable`) 전에 한 번 본다. 루트 아래에 붙은 다른 Actor의 body도 있어야 하기 때문이다. 그래서 `OnFrameworkPostAwake`는 이미 불렸다. 클래스 Spawn과 다른 점이다.
- 최상위 루트가 하나일 때만 쓴다. 인스턴스 override를 적용해 더하거나 뺀 뒤의 수다. 여럿이면 `Default`는 `AlwaysSpawn`이다. 하나만 밀면 서로의 배치가 깨진다. 다른 값을 직접 주면 `InvalidArgument`다.
- `attachParent`를 주면 쓰지 않는다. 붙는 자리가 곧 놓일 자리다(UE `ChildActorComponent`도 `AlwaysSpawn`을 준다). 다른 값을 직접 주면 `InvalidArgument`다.
- 추적하는 인스턴스도 된다. 옮겨도 앵커는 그대로이고, 만든 뒤 게임이 루트를 옮긴 것과 같다.
- 실패하면 그 인스턴스 전체를 파괴하고 `NotFound`를 돌려준다. `SpawnPrefabBatch`는 그 줄의 `actors`만 비우고 나머지를 만든다.

**알아 둘 것.**

- `OnAwake`는 옮기기 전의 자리를 본다. 자리를 기억하는 일은 `OnFrameworkPostAwake`나 `BeginPlay`에서 한다.
- hook 안에서 만든 Actor에게는 바깥 Actor의 body도 막는 것이다. 몸 안에서 총알을 만들면 `AlwaysSpawn`을 주거나 이동 무시 목록에 넣는다.
- body가 있는 것만 막는다. 아직 읽지 않은 스트리밍 셀, 메시를 다 읽지 못한 컴포넌트는 막지 않는다.
- `FailIfBlocked`도 Actor를 만든 뒤에 본다. UE는 만들기 전에 클래스 기본 객체로 한 번 더 본다. Rocks에는 그 객체가 없다. 결과는 같고 `OnAwake`와 `OnDestroy`가 불리는 것만 다르다.
- 막혀도 실패하지 않는 UE `bNoFail`은 `AlwaysSpawn`이나 `AdjustOrSpawn`을 주는 것으로 대신한다.
- UE는 `ALight`, `ABrush`, `ATriggerBase`, `ANavigationObjectBase`에도 `AdjustOrFail`에 해당하는 값을 준다. Rocks에서는 Pawn만이다. 나머지는 막는 충돌이 없거나 디자이너가 놓는 것이라 `AlwaysSpawn`으로 둔다. UE `ADefaultPawn`과 `ASpectatorPawn`에 대응하는 Pawn을 더할 때는 UE처럼 `AlwaysSpawn`을 준다.

**저장과 쿠킹.** `Actor`에 리플렉션 필드 `spawnCollision`이 하나 는다.

- 이미 저장한 레벨과 prefab은 고치지 않아도 된다. 없는 필드는 클래스 기본값으로 읽는다. 클래스 기본값의 지문이 바뀌므로 열 때 `ClassDefaultsChanged` 경고가 나오고, 다시 저장하면 없어진다([클래스 메타데이터](../RuntimeClassMetadata.ko.md)).
- **쿠킹한 레벨과 prefab은 다시 쿠킹해야 한다.** 모든 Actor 클래스의 쿠킹 지문이 바뀌어 옛 쿠킹본은 `UnsupportedVersion`으로 열리지 않는다. 지문이 cookKey에 들어 있으므로 쿠킹을 다시 돌리면 해당하는 것만 새로 만든다([레벨 패키지](../LevelPackage/04-CookDuplicateReferences.ko.md) 4장). 메시, 텍스처, 셰이더는 그대로다.

시험: 값마다 빈자리·옮길 수 있는 자리·옮길 수 없는 자리, 인자와 필드의 순서, 지연 Spawn에서 필드 바꾸기, 검사가 `OnFrameworkPostAwake` 앞인지, 실패한 뒤 Actor·body가 남지 않음, 파괴를 요청한 것이 막지 않음, 위의 "경우별 적용" 줄마다 하나(`PhysicsSpawn_*`, `PrefabSpawnCollision_*`, `NetSpawnCollision_*`, `WorldSave_BlockedActorsReturnToTheirPlace`).
