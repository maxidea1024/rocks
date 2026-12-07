# 엔진 런타임 — 36. 물리 보조 컴포넌트(CM14)

[목차](README.ko.md)

## 36. 물리 보조 컴포넌트(CM14)

설계일 2026-12-08. [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 묶음 CM14(CM3·CR16)다. 물리 body에 힘을 주거나 묶는 보조 컴포넌트 여섯 개 가운데, 지금 물리 장면 API(힘·충격량·trace·overlap — [PhysicsModule](../PhysicsModule/README.ko.md) 4·6장)로 만들 수 있는 셋을 먼저 들인다.

UE 기준은 5.8.4다. 경로 약어: `PT` = `Engine/Source/Runtime/Engine/Private/PhysicsEngine/PhysicsThruster.cpp`, `PS` = `…/PhysicsSpring.cpp`, `RF` = `…/RadialForceComponent.cpp`, `MC` = `…/Private/Components/MovementComponent.cpp`, `CMC` = `…/Private/Components/CharacterMovementComponent.cpp`, `CEI` = `Engine/Source/Runtime/PhysicsCore/Private/ChaosEngineInterface.cpp`.

### 36.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| CM14a | `PhysicsThrusterComponent`·`PhysicsSpringComponent`·`RadialForceComponent`(World), 이동 컴포넌트의 `AddRadialForce`·`AddRadialImpulse`(기반 빈 virtual, `CharacterMovementComponent` 재정의 — 34.10절 5항) | 없음(기존 힘·trace·overlap API) |
| CM14b | `PhysicsConstraintComponent`·`PhysicsHandleComponent` | 물리 장면 constraint API(36.7절 — 물리 세션 요청) |
| (뒤) | `PhysicalAnimationComponent` | CM7 skeletal ragdoll·CR19 |

세 컴포넌트는 `World/Physics/`(UE `PhysicsEngine` 폴더에 대응)에 둔다. UE의 `APhysicsThruster`·`ARadialForceActor`(컴포넌트 하나를 root로 둔 편의 Actor)는 들이지 않는다(36.6절).

### 36.2 PhysicsThrusterComponent

UE `UPhysicsThrusterComponent`(`PT:15–55`). 부착 부모 Primitive에 자기 −X 방향 추력을 준다.
- 데이터: `thrustStrength`(힘 크기 kg·cm/s², 기본 100 — `PT:20`). 비유한은 setter가 거부한다.
- Tick: `PrePhysics`(`PT:19`). 켜져 있고(`IsEnabled` — CD8, UE `IsActive`) 부착 부모가 `PrimitiveComponent`면 `force = thrustStrength × (월드 회전 · (−1, 0, 0))`을 자기 월드 위치에서 `AddForceAtLocation`으로 준다(`PT:42–55`, `TransformVectorNoScale`이라 scale은 보지 않는다). 부모가 없거나 Primitive가 아니면 아무것도 하지 않는다.
- 힘은 고정 스텝 밖 호출이라 그 프레임의 모든 고정 스텝에 작용한다(PrimitiveComponent 힘 규칙 — UE `bAllowSubstepping`).

### 36.3 PhysicsSpringComponent

UE `UPhysicsSpringComponent`(`PS`). 자기 +X로 구를 쓸어 닿은 거리만큼 부착 부모 Primitive를 되미는 ray 스프링이다(UE 주석 "work in progress, simple vehicle forces").
- 데이터(편집): `springStiffness` 25, `springDamping` 3, `springLengthAtRest` 100 cm(최소 0.01), `springRadius` 10 cm(최소 0.01), `springChannel` WorldDynamic, `ignoreSelf` 참(`PS` 생성자). 비유한·최소 미만은 setter가 거부한다.
- 상태(Transient): `springCompression`(cm, 쉬면 0), 현재 끝점.
- 조회: `GetSpringDirection()`(월드 회전 · +X), `GetSpringRestingPoint()`(시작 + 방향 × 쉬는 길이), `GetSpringCurrentEndPoint()`(압축 0이면 쉬는 점, 아니면 현재 끝점), `GetNormalizedCompressionScalar()`(압축 / 쉬는 길이, [0, 1]로 자름).
- Tick: `PostPhysics`(`PS` 생성자). 켜져 있고 부착 부모가 Primitive면
  1. 시작 = 자기 월드 위치, 바라는 끝 = 쉬는 점. `ShapeTraceFirst(시작, 끝, 단위 회전, 구 springRadius, ByChannel(springChannel), ignoreSelf면 소유 Actor 제외, complex 판정)`으로 쓴다(UE `SweepSingleByChannel`·`FCollisionQueryParams` bTraceComplex 참 — 시작·끝 거리가 거의 0이면 쓸지 않는다).
  2. 현재 끝점 = lerp(시작, 끝, hit.time)(hit가 없으면 time 1).
  3. hit가 컴포넌트에 닿았으면: 새 압축 = |끝점 − 쉬는 점|, 압축 속도 = (새 압축 − 옛 압축) / dt, 힘 = 방향 × (−stiffness × 새 압축 − damping × 압축 속도). 부모에 `AddForceAtLocation(힘 × 부모 질량, 시작)`을 주고(질량은 닿았을 때만 읽는다 — UE와 같다) 압축을 새 값으로 둔다(`PS` TickComponent·ComputeNewSpringCompressionAndForce — 질량을 곱하므로 stiffness는 질량당 값이다).
  4. 자식 컴포넌트를 모두 현재 끝점으로 옮긴다(`UpdateAttachedPosition` — `SetWorldLocation`, 회전은 그대로). overlap 알림이 자식 목록을 바꿀 수 있어 복사본으로 돈다.
- PostPhysics에서 준 힘은 다음 프레임의 고정 스텝에 작용한다(UE `TG_PostPhysics` 힘과 같다).

### 36.4 RadialForceComponent

UE `URadialForceComponent`(`RF:19–200`). 반경 안 body와 그 이동 컴포넌트를 바깥으로 민다.
- 데이터(편집): `radius` 200 cm, `falloff` Constant(`RadialFalloff`), `impulseStrength` 1000, `impulseVelocityChange` 거짓, `ignoreOwningActor` 거짓, `forceStrength` 10, `objectTypesToAffect`(채널 배열 — 기본 Pawn·PhysicsBody·Vehicle·Destructible, `RF:28–33`). 비유한·음수 반경은 setter가 거부한다. `AddCollisionChannelToAffect`(이미 있으면 그대로 — UE `AddUnique`)·`RemoveCollisionChannelToAffect`.
- Tick: `PrePhysics`. 켜져 있으면 지속 힘: 자기 월드 위치 구(radius) `OverlapAll(ByObjectTypes(채널 bit 합))`(ignoreOwningActor면 소유 Actor 제외)의 컴포넌트마다(컴포넌트별 하나 — UE `AddUnique`) `PrimitiveComponent::AddRadialForce(원점, radius, forceStrength, falloff)`를 주고, 그 컴포넌트를 갱신 대상으로 둔 소유 Actor의 첫 이동 컴포넌트에 `AddRadialForce`를 준다(`RF:37–90` — Primitive가 `ignoreRadialForce`가 아닐 때만, 36.8절 3항). virtual 호출은 Actor 컴포넌트 목록을 빌리지 않은 채 한다.
- `FireImpulse()`: 같은 overlap으로 `AddRadialImpulse(원점, radius, impulseStrength, falloff, impulseVelocityChange)`, 이동 컴포넌트는 그 Primitive가 `ignoreRadialImpulse`가 아닐 때만(`RF:113–170`). 켜짐과 무관하게 부르면 한다(UE와 같다).
- 방사 계산(거리·감쇠·질량 중심 기준·Kinematic 무시)은 `PrimitiveComponent`·물리 장면이 이미 한다(UE `CEI:885–1016` — 충격량은 거리 < radius, 힘은 거리 ≤ radius).

### 36.5 이동 컴포넌트의 방사 힘

- `MovementComponent::AddRadialForce(origin, radius, strength, falloff)`·`AddRadialImpulse(…, velocityChange)`: 기반은 빈 virtual이다(`MC:813–821`).
- `CharacterMovementComponent` 재정의(`CMC:11926–11968`): 갱신 대상 위치 − origin의 거리가 radius보다 크면 무시, 방향은 안전 정규화(0이면 0 벡터), Linear 감쇠는 radius > 0일 때 × (1 − 거리 / radius), 그다음 `AddForce`·`AddImpulse(…, velocityChange)`(35.5절 — 질량으로 나누는 기존 경로).

### 36.6 결정

| ID | 결정 | 근거 |
|---|---|---|
| ERD94 | 활성은 `enabled`다 | CD8. UE `bAutoActivate` 참과 같은 기본(컴포넌트는 켜진 채 시작) |
| ERD95 | 편의 Actor(`APhysicsThruster`·`ARadialForceActor`) 없음 | 컴포넌트 하나를 root로 둔 Actor는 Prefab·클래스 기본값으로 만든다. 편집기 sprite·화살표는 Strata 몫 |
| ERD96 | `DestructibleDamage`·`IDestructibleInterface` 없음 | Chaos 파괴 미도입(CD14) |
| ERD97 | 대상 채널은 `CollisionChannel` 배열로 저장하고 질의할 때마다 bit 합을 만든다(캐시 없음) | UE `ObjectTypesToAffect`(object type 배열)와 같은 데이터 모양. UE는 `FCollisionObjectQueryParams`를 캐시하고 `PostLoad`·`BeginPlay`·채널 추가·제거 때 다시 만들지만, 채널 몇 개의 bit 합은 질의 비용에 비해 작아 캐시와 그 갱신 시점을 두지 않는다. 기본 배열을 할당하지 못하면 Error 로그를 남기고 빈 배열(대상 없음)이다 |

### 36.7 CM14b 요청 — 물리 장면 constraint API

`PhysicsConstraintComponent`(UE `FConstraintInstance` — 선형·각 한계, soft limit, drive, 끊김 임계, projection)와 `PhysicsHandleComponent`(잡은 body를 kinematic 목표에 constraint로 끄는 것)는 `PhysicsScene`에 constraint 생성·파괴·한계·drive·끊김 통지가 있어야 한다. 물리 세션에 그 API(Jolt `SixDOFConstraint` 기반)를 요청하고, API가 들어오면 CM14b를 이 장에 이어 쓴다.

### 36.8 UE와 다른 점

1. Spring: 닿은 것이 없는 프레임은 압축을 0으로 되돌린다. UE는 마지막 압축을 남겨, 떨어진 뒤에도 `GetNormalizedCompressionScalar`가 옛 값이고 다시 닿는 첫 프레임의 damping 항이 옛 압축과 차이를 잰다.
2. Spring: dt가 0이면 damping 항을 0으로 둔다(UE는 0으로 나눠 비유한 힘이 된다).
3. RadialForce 지속 힘도 이동 컴포넌트에 넘길 때 Primitive의 `ignoreRadialForce`를 본다. UE는 충격량만 `bIgnoreRadialImpulse`를 보고 힘은 보지 않아, 방사 힘을 무시하게 둔 Character도 이동 컴포넌트로는 밀린다.
4. Thruster·Spring의 부착 socket(UE `AddForceAtLocation`의 bone 이름)은 쓰지 않는다. Rocks Primitive는 body가 하나다(skeletal body별 힘은 CM7).
5. `thrustStrength`·`springChannel`도 편집 속성(`Edit`)이다. UE는 둘을 `BlueprintReadWrite`로만 두고 `APhysicsThruster`가 값을 정하지만, Rocks는 편의 Actor가 없어(ERD95) Prefab·클래스 기본값에서 고칠 수 있어야 한다.
6. RadialForce 대상 목록이 비면 질의하지 않는다(대상 없음). Rocks `QueryFilter::ByObjectTypes(0)`은 UE처럼 WorldStatic 질의가 되므로 그대로 넘기지 않는다.
7. `AddCollisionChannelToAffect`는 trace 채널(Visibility·Camera·trace로 쓰는 프로젝트 채널)도 받는다. UE는 `ConvertToObjectType`이 실패하면 무시하지만, body의 object type은 object 채널뿐이라 trace 채널 bit는 아무 body와도 맞지 않아 결과가 같다. `RemoveCollisionChannelToAffect`는 UE `TArray::Remove`처럼 같은 값을 모두 지운다.
8. `SetRadius`는 음수를 거부한다(UE `Radius`에는 ClampMin이 없다 — 음수 반경 overlap은 무의미하다).

### 36.9 시험

`Physics/Tests/PhysicsHelperComponentTests.cpp`(물리 장면이 있는 World — `PhysicsBodyFixture.h` 바탕)와 `Gameplay/Tests/CharacterMovementTests.cpp`(Character 몫):
- Thruster: 시뮬레이션 상자에 붙인 thruster → 한 스텝 뒤 자기 −X 방향 속도 thrust / 질량 × dt, yaw 90° thruster는 −Y, 꺼지면(enabled 거짓) 힘 없음, 부모가 Primitive가 아니면(상자 → SceneComponent → thruster) 힘 없음, 비유한 setter 거부.
- Spring: 바닥 위 상자에 아래(+X를 −Z로 돌린) 스프링 → 압축은 구 반지름만큼 덜 내려간 거리·끝점 높이는 반지름·위 방향 힘으로 낙하가 줄어든다, 바닥이 없으면 압축 0·끝점은 쉬는 점, 자식 컴포넌트가 끝점으로 옮겨진다, `GetNormalizedCompressionScalar` = 압축 / 쉬는 길이, ignoreSelf를 끄면 자기 상자 안 시작 겹침으로 압축이 쉬는 길이 전부(정규화 1), 기본값·setter 비유한·최소값 거부.
- RadialForce: UE 기본값, `FireImpulse` Linear 감쇠 크기(반경 안 PhysicsBody 상자), 반경 밖·대상 채널이 아닌 상자는 그대로, 채널을 빼면 대상 아님, 채널 추가(중복 없음)·제거, ignoreOwningActor, 켜지면 지속 힘(Linear 크기 / 질량 × dt)·꺼지면 없음, setter 거부, Character 갱신 대상은 이동 컴포넌트 속도로 밀린다(`ignoreRadialImpulse`면 밀리지 않는다).
- CharacterMovement `AddRadialForce`·`AddRadialImpulse`: 반경 밖 무시, Linear 감쇠, 원점이 위치와 같으면 0, velocityChange 거짓은 질량으로 나눔. RadialForceComponent `FireImpulse`(Linear)가 Character를 밀고 `ignoreRadialImpulse`면 밀지 않음, 켜진 컴포넌트의 지속 힘이 이동 컴포넌트로 가고 `ignoreRadialForce`면 가지 않음(36.8절 3항 — Tick 순서에 기대지 않게 두 프레임 사이 증가분을 잰다).
- RadialForce `FireImpulse` velocityChange 거짓 대상은 감쇠 크기 / 질량.
