# 물리 모듈 — 11. 캐릭터 이동 접점(PH12)

[목차](README.ko.md)

설계일 2026-12-15. 캐릭터 이동(CM13 — [엔진 런타임](../EngineRuntime/35-CharacterMovement.ko.md) 35장, 2026-12-07 끝)이 생겨, 그동안 "쓰는 곳이 생길 때" 미룬 이동·질의 접점을 들인다. 근거는 셋이다: 5.1절 끝의 "묶은 이동(UE `FScopedMovementUpdate`)은 CM13 때", 7.1.10절의 `MOVECOMP_IgnoreBases`·sweep hit 배열 재사용 한계, CM13이 물리 기능이 없어 흉내 낸 곳(35.10절 3, 35.13절 2·5).

UE 경로 약어: `PC` = `E/Private/Components/PrimitiveComponent.cpp`, `PCP` = `E/Private/PrimitiveComponentPhysics.cpp`, `BI` = `E/Private/PhysicsEngine/BodyInstance.cpp`, `PIC` = `E/Private/PhysicsEngine/Experimental/PhysInterface_Chaos.cpp`, `SMP` = `E/Private/SkeletalMeshComponentPhysics.cpp`, `CMC` = `E/Private/Components/CharacterMovementComponent.cpp`.

## 11.1 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| PH12a | 컴포넌트 대상 질의(11.2절): `LineTraceComponent`·`SweepComponent`·`OverlapComponent`·충돌까지 거리, `ComputePenetration`의 부분 원소, 캐릭터 이동 밀어내기의 해석 trace를 바꿈 | 11.2.7절 시험 — 2026-12-15 구현(개정 107) |
| PH12b | 묶은 이동 갱신(11.3절 — UE `FScopedMovementUpdate`), 캐릭터 이동 범위·`StepUp` 되돌리기 | 상세는 착수 때(11.3절) |
| PH12c | base 무시 이동(UE `MOVECOMP_IgnoreBases`·`IsBasedOnActor`), `ComponentOverlapComponent`, sweep hit 배열 재사용(11.4절) | 상세는 착수 때(11.4절) |

## 11.2 PH12a 컴포넌트 대상 질의

UE `UPrimitiveComponent`의 "이 컴포넌트 하나에만 하는" 질의다(`PC:3721–3790·3937–3946`, `PCP:1272–1295`, `BI:4266–4356`, `PIC:905–1264`, skeletal은 `SMP:2873–3093`). 장면 질의(4장)와 달리 다른 body를 보지 않고 응답·채널로 거르지 않는다.

### 11.2.1 API

World `PrimitiveComponent`(UE 이름, 모두 const — 상태를 바꾸지 않는다):

- `bool LineTraceComponent(HitResult& out, const Vec3d& start, const Vec3d& end, const QueryParams& params = {})` — start → end 선이 이 컴포넌트 충돌에 처음 닿는 hit다. `params`는 `traceComplex`·`returnPhysicalMaterial`만 쓴다(UE `FCollisionQueryParams`의 같은 두 칸).
- `bool SweepComponent(HitResult& out, const Vec3d& start, const Vec3d& end, const Quatd& shapeRotation, const CollisionShape& shape, bool traceComplex = false)` — shape를 쓸고 가 처음 닿는 hit다.
- `bool OverlapComponent(const Vec3d& position, const Quatd& rotation, const CollisionShape& shape)` — shape가 이 컴포넌트 충돌과 겹치는지다.
- `bool GetSquaredDistanceToCollision(const Vec3d& point, double& outSquaredDistance, Vec3d& outClosestPoint)`, `double GetDistanceToCollision(const Vec3d& point, Vec3d& outClosestPoint)`(재지 못하면 −1), `double GetClosestPointOnCollision(const Vec3d& point, Vec3d& outPointOnBody, Name bone = {})`(재지 못하면 −1 — skeletal은 그 뼈 body, None이면 루트 body).

장면(World `PhysicsScene` 추상 접점):

- `Result<bool> TraceAgainstBody(PhysicsBodyHandle body, ObjectHandle part, const Vec3d& start, const Vec3d& end, const Quatd& rotation, const CollisionShape& shape, const QueryParams& params, HitResult& out)` — shape가 `Line`이면 line trace다. 오류: 없는 handle·옛 세대·없는 부분(StaleHandle), 비유한 값, shape trace의 0 회전(InvalidArgument — line은 회전을 보지 않는다).
- `bool ComputePenetration(PhysicsBodyHandle body, ObjectHandle part, …)` — 부분 인자를 더한다(11.2.4절).
- `bool DistanceToBody(PhysicsBodyHandle body, ObjectHandle part, const Vec3d& point, BodyPointDistance& out)` — 새 값 타입 `BodyPointDistance { double squaredDistance; Vec3d closestPoint; }`. 재지 못하면 거짓(out 그대로).

`part`는 `OverlapBody`와 같다(7.1.22절): null이면 루트 자신, 아니면 weld한 자식 컴포넌트.

### 11.2.2 판정 대상

1. **자기 원소만.** weld가 아니면 자기 body의 루트 부분, weld 자식이면 weld body의 자기 부분이다(UE `IsShapeBoundToBody` — 루트도 weld 자식 형상을 보지 않는다). 컴포넌트에 body가 없으면(물리 장면 없음·등록 전·충돌 없음) 모두 거짓이고 거리는 −1이다.
2. **skeletal(`QueryBodies` 참).** 뼈 body마다 루트 부분으로 하고 합친다(`SMP:2985–3093`). line·sweep은 time이 가장 작은 hit(같으면 먼저 본 body — UE `MinTime > Hit.Time`·`Hit.Time < OutHit.Time`), overlap은 하나라도 겹치면 참이다. 거리는 충돌이 꺼진 body를 건너뛰고 가장 가까운 것(같으면 먼저)이며, 거리 제곱이 `KindaSmallNumber` 이하면 더 보지 않는다(`SMP:2873–2908`). `GetClosestPointOnCollision(bone)`은 그 뼈 body 하나다(`GetBodyHandle(bone)`). per-poly skeletal은 컴포넌트 body 하나로 한다(UE `bEnablePerPolyCollision`이면 `UPrimitiveComponent` 구현).
3. **원소 역할.** line·sweep은 `traceComplex`면 complex 역할, 아니면 단순 역할 원소다(UE `PIC:953–957·1056–1060`의 형상 필터 표지). overlap은 단순 역할이다(UE `OverlapTest` bTraceComplex 거짓 — `ComputePenetration`과 같다, 7.1.29절 PH6d2). 거리는 역할을 보지 않고 볼록 원소만 본다(UE `IsConvex` — 삼각형 메시는 건너뛴다).
4. **거르지 않는 것.** 응답·채널·object type·무시 목록·mobility·원소 충돌 켬은 보지 않는다(UE `FQueryTraceFilterBuilder::BuildOverlapAll`, `FillInlineShapeArray`가 대상 body의 형상을 모두 준다).

### 11.2.3 line·sweep 결과

- `out`은 늘 trace 시작·끝만 채운 빈 hit로 시작한다.
- line은 길이가 `KindaSmallNumber` 이하면 거짓이다(`PIC:917–919`). sweep은 `shape.IsNearlyZero()`면 line이다(`PIC:1009–1011`). sweep 길이 0은 시작 겹침만 찾는다(7.1.8절과 같다).
- 원소마다 가장 가까운 hit를 보고 그중 가장 가까운 하나다. fraction이 같으면 원소 순서가 먼저인 것이다(UE `Distance < BestHit.Distance` — 형상 순서상 먼저).
- `blockingHit`는 거짓이다(UE `BuildOverlapAll` → `CalcQueryHitType` Touch — CollisionConversions.cpp:362–365).
- 위치·법선·시작 겹침은 장면 질의 규칙 그대로다: line 시작 겹침은 점 = 시작·법선 = −trace 방향(7.1.7절), sweep 시작 겹침은 MTD(7.1.8절), 구·캡슐이 상자를 맞히면 맞서는 면 법선(7.1.8절). 단면 삼각형 메시 뒷면은 line·길이 있는 sweep에서 버리고, 양면 메시 뒷면 ray hit는 법선을 ray 쪽으로 뒤집는다(7.1.29절 PH6d2).
- `component`·`actor`·`item`·`boneName`·`elementIndex`는 맞은 부분 값이다. `physicalMaterial`·`surfaceType`은 line trace의 `returnPhysicalMaterial`일 때만 채운다(UE `SweepComponent`는 재질을 채우지 않는다 — `PIC:1102` bReturnPhysMat 거짓).

### 11.2.4 overlap·거리

- `OverlapComponent`는 장면 `ComputePenetration`(부분 인자)의 참·거짓이다(UE `OverlapTest` — MTD 없이 같은 판정).
- `ComputePenetration`도 부분 원소만 본다. 개정 전에는 weld 루트가 자식 원소까지 봤고 weld 자식은 자기 body가 없어 늘 거짓이었다. 이제 weld 자식은 weld body의 자기 부분으로 한다(`PrimitiveComponent::ComputePenetration`이 (body, 부분)을 넘긴다).
- 거리: 부분의 볼록 원소마다 점에서 가장 가까운 점을 Jolt GJK로 찾는다(원소 convex radius까지 포함한 형상, 허용 오차 `DistanceToBodyTolerance` 0.01 cm). 점이 원소 안이면(거리 0) 제곱 거리 0·최근접점 = 점이고 더 보지 않는다(UE `Phi <= 0`). 아니면 가장 작은 거리의 원소다(같으면 먼저). 볼록 원소가 하나도 없으면 거짓이다(UE `bFoundValidBody`).

### 11.2.5 UE와 다른 점

1. **weld 자식.** UE `GetBodyInstance()`(bGetWelded 기본 참)는 weld 자식에서 weld 부모 `FBodyInstance`를 돌려, `LineTraceComponent`·`SweepComponent`·`OverlapComponent`·`GetSquaredDistanceToCollision`·`ComputePenetration`이 부모의 자기 형상을 본다. `GetClosestPointOnCollision`(bGetWelded 거짓)은 자식 `FBodyInstance`의 원래 body 지도가 없어 weld body의 모든 형상을 본다. Rocks는 모두 그 컴포넌트 자기 원소다(7.1.22절 `OverlapBody`와 같은 결정 — 컴포넌트 이름으로 묻는 질의가 다른 컴포넌트 형상을 답하지 않게).
2. **거리 계산.** UE는 Chaos `PhiWithNormal`(정확한 부호 거리), Rocks는 GJK 최근접점이다. 밖에서는 허용 오차 안에서 같고, 안에서는 둘 다 0이다.

### 11.2.6 캐릭터 이동 바꿈

- `CharacterMovementComponent::ApplyRepulsionForce`의 자기 capsule 해석 trace(35.13절 2)를 `UpdatedComponent`의 `LineTraceComponent`로 바꾼다(UE `CMC:11857–11867` — 겹친 body 위치에서 내 축 같은 높이 점으로, `bIsPenetrating = bStartPenetrating || PenetrationDepth > StopBodyDistance`, hit가 없으면 안). 35.13절 2를 고친다.
- `ImmersionDepth`의 볼륨 line trace는 영역 형상 선분 진입 그대로 둔다(35.15절 3 — 볼륨 root가 Shape라 같은 값이고, Shape가 아닌 볼륨 root는 없다).

### 11.2.7 시험

장면(`PhysicsComponentQueryTests.cpp` — Physics):

1. line: 상자 body를 맞히는 time·위치·법선·`blockingHit` 거짓·component, 빗나감, 길이 `KindaSmallNumber` 이하 거짓, 시작이 안이면 `startPenetrating`(점 = 시작).
2. 응답 무시: 모든 채널을 Ignore하는 profile의 body도 맞는다. 다른 body가 사이에 있어도 대상만 본다.
3. weld: 루트 trace·거리는 루트 원소만, 자식 부분은 자식 원소만, `ComputePenetration` 부분별.
4. 역할: 단순 역할만 있는 원소와 complex 역할만 있는 원소를 `traceComplex`로 고른다.
5. sweep: 구가 상자를 맞히는 time·법선, 크기 0 형상은 line, 길이 0 시작 겹침, 시작 겹침 MTD 법선·깊이, 재질 칸이 비어 있음.
6. 거리: 상자 밖 점의 최근접점·제곱 거리(손계산), 안의 점은 0·점 그대로, 구·캡슐, 볼록 원소가 없는 body(삼각형 메시만)는 거짓, 없는 handle 거짓.

컴포넌트:

7. (`PhysicsPrimitiveQueryTests.cpp` — Physics, 공개 API만이라 Modular에서도 돈다) 상자 컴포넌트의 네 API, body 없는 컴포넌트(물리 장면 없음)는 거짓·−1, weld 자식 컴포넌트는 자기 원소.
8. (`SkeletalMeshComponentQueryTests.cpp` — WorldIntegration, 래그돌 고정 장치) skeletal 래그돌: 여러 뼈 body 중 처음 닿는 쪽 hit, 거리는 가까운 body, `GetClosestPointOnCollision(bone)`은 그 뼈 body, overlap은 아무 body.
9. 캐릭터 이동: CM13b 밀기 시험(`CharacterMovement_` 접두 — 시뮬레이션하는 상자 밀기)이 그대로 통과한다.

## 11.3 PH12b 묶은 이동 갱신(개요)

UE `FScopedMovementUpdate`(`E/Private/Engine/ScopedMovementUpdate.cpp`, `E/Private/Components/SceneComponent.cpp:968–1300`, `PC:3499·3543`): 미루는 범위 안의 이동은 transform 전파(`PropagateTransformUpdate` — bounds·자식 transform·body 자세·렌더 갱신)·overlap 갱신·막는 hit 발행을 미루고, 가장 바깥 범위가 끝날 때 한 번에 한다. 안쪽 범위는 끝날 때 바깥 범위에 합쳐진다(`OnInnerScopeComplete`). `RevertMove`는 시작 transform으로 되돌리고 모은 overlap·hit를 버린다. overlap 상태는 넷이다(부모 그대로·모름·강제 갱신·끝 위치 겹침 포함). 캐릭터 이동은 `PerformMovement` 전체(`bEnableScopedMovementUpdates` 기본 참)와 `StepUp`(실패하면 되돌림)에서 쓴다 — 35.10절 3의 중간 겹침 통지 차이가 없어진다.

착수 때 적을 것: Rocks `SceneComponent` 전파 경로와 미룰 갈래, 범위 안 sweep의 기준 자세(컴포넌트 transform — body는 아직 옛 자세), overlap 끝 상태 넷의 변환(`ConvertSweptOverlapsToCurrentOverlaps`·`ConvertRotationOverlapsToCurrentOverlaps`), 미룬 hit 발행 때 응답 다시 확인, 그룹 이동(UE `DeferredGroupUpdates` — CVar 기본 꺼짐이라 들이지 않음).

## 11.4 PH12c(개요)

- **base 무시 이동.** `MoveOptions::ignoreBases`(UE `MOVECOMP_IgnoreBases`). 막는 hit 고르기(`PC:3115–3131`)에서 이동 Actor와 hit Actor 사이에 base 관계가 있으면(어느 쪽이든) 무시한다. World `Actor` 가상 `IsBasedOnActor(other)`(UE `AActor` — attach 관계 `IsAttachedTo`), Gameplay `Pawn`은 이동 base Actor도 본다(UE `APawn::IsBasedOnActor` — Character 이동 base). 35.13절 5의 흉내(직접 base Actor만 이동 무시 목록에 잠시 넣음)를 바꾼다.
- **`ComponentOverlapComponent`**(UE `PC:3826–3890`): 다른 컴포넌트 형상을 주어진 자세에 놓아 이 body와 겹치는지다.
- **sweep hit 배열 재사용**(7.1.10절 한계): `MoveComponent` sweep이 이동마다 hit 배열을 할당하지 않게 컴포넌트 재사용 저장소를 둔다.
