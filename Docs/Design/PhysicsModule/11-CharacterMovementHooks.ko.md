# 물리 모듈 — 11. 캐릭터 이동 접점(PH12)

[목차](README.ko.md)

설계일 2026-12-15. 캐릭터 이동(CM13 — [엔진 런타임](../EngineRuntime/35-CharacterMovement.ko.md) 35장, 2026-12-07 끝)이 생겨, 그동안 "쓰는 곳이 생길 때" 미룬 이동·질의 접점을 들인다. 근거는 셋이다: 5.1절 끝의 "묶은 이동(UE `FScopedMovementUpdate`)은 CM13 때", 7.1.10절의 `MOVECOMP_IgnoreBases`·sweep hit 배열 재사용 한계, CM13이 물리 기능이 없어 흉내 낸 곳(35.10절 3, 35.13절 2·5).

UE 경로 약어: `PC` = `E/Private/Components/PrimitiveComponent.cpp`, `PCP` = `E/Private/PrimitiveComponentPhysics.cpp`, `BI` = `E/Private/PhysicsEngine/BodyInstance.cpp`, `PIC` = `E/Private/PhysicsEngine/Experimental/PhysInterface_Chaos.cpp`, `SMP` = `E/Private/SkeletalMeshComponentPhysics.cpp`, `CMC` = `E/Private/Components/CharacterMovementComponent.cpp`.

## 11.1 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| PH12a | 컴포넌트 대상 질의(11.2절): `LineTraceComponent`·`SweepComponent`·`OverlapComponent`·충돌까지 거리, `ComputePenetration`의 부분 원소, 캐릭터 이동 밀어내기의 해석 trace를 바꿈 | 11.2.7절 시험 — 2026-12-15 구현(개정 107), 리뷰 반영(개정 108) |
| PH12b | 묶은 이동 갱신(11.3절 — UE `FScopedMovementUpdate`), 캐릭터 이동 범위·`StepUp` 되돌리기, 발사체 범위 설정 | 11.3.8절 시험 |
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
- `Result<bool> ComputePenetration(PhysicsBodyHandle body, ObjectHandle part, …)` — 부분 인자를 더하고 `Result`로 바꾼다(11.2.4절). 오류는 `TraceAgainstBody`와 같고, Line 형상도 InvalidArgument다. 개정 전 bool은 정상적인 "겹치지 않음"과 장부가 어긋난 옛 handle을 구별하지 못했다(PH12a 리뷰).
- `Result<bool> DistanceToBody(PhysicsBodyHandle body, ObjectHandle part, const Vec3d& point, BodyPointDistance& out)` — 새 값 타입 `BodyPointDistance { double squaredDistance; Vec3d closestPoint; }`. 볼록 원소가 없으면 거짓(out 그대로). 오류: 없는 handle·옛 세대·없는 부분(StaleHandle), 비유한 점(InvalidArgument).

컴포넌트 질의는 StaleHandle(컴포넌트가 쥔 body·부분이 장면에 없음 — 엔진 장부 어긋남)이면 Error를 남기고 결과 없음이다. InvalidArgument는 부르는 쪽 입력이라 로그 없이 결과 없음이다.

`part`는 `OverlapBody`와 같다(7.1.22절): null이면 루트 자신, 아니면 weld한 자식 컴포넌트.

### 11.2.2 판정 대상

1. **자기 원소만.** weld가 아니면 자기 body의 루트 부분, weld 자식이면 weld body의 자기 부분이다(UE `IsShapeBoundToBody` — 루트도 weld 자식 형상을 보지 않는다). 컴포넌트에 body가 없으면(물리 장면 없음·등록 전·충돌 없음) 모두 거짓이고 거리는 −1이다.
2. **skeletal(`QueryBodies` 참).** 뼈 body마다 루트 부분으로 하고 합친다(`SMP:2985–3093`). line·sweep은 time이 가장 작은 hit(같으면 먼저 본 body — UE `MinTime > Hit.Time`·`Hit.Time < OutHit.Time`), overlap은 하나라도 겹치면 참이다. 거리는 충돌이 꺼진 body를 건너뛰고 가장 가까운 것(같으면 먼저)이며, 거리 제곱이 `KindaSmallNumber` 이하면 더 보지 않는다(`SMP:2873–2908`). `GetClosestPointOnCollision(bone)`은 그 뼈 body 하나다(`GetBodyHandle(bone)`). per-poly skeletal은 네 질의 모두 결과가 없다: UE는 per-poly면 `InitArticulated`를 하지 않아 `Bodies`가 비고(`SMP:1977`), overlap·거리는 `Bodies`만 돌며(`SMP:2873·3082–3093`), line·sweep은 `UPrimitiveComponent` 구현으로 가지만 그 안의 `GetBodyInstance()`가 skeletal 재정의(`SMP:2184–2212` — `Bodies` 기반)라 null이다. Rocks per-poly 삼각형 body는 컴포넌트 질의 대상이 아니다(`ComputePenetration`과 같다 — 9.9.1절).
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

1. **weld 자식.** UE `GetBodyInstance()`(bGetWelded 기본 참)는 weld 자식에서 weld 부모 `FBodyInstance`를 돌려, `LineTraceComponent`·`SweepComponent`·`OverlapComponent`·`GetSquaredDistanceToCollision`·`ComputePenetration`이 부모의 자기 형상을 본다. `GetClosestPointOnCollision`(bGetWelded 거짓)만 자식 `FBodyInstance`로 `GetSquaredDistanceToBody`를 불러, 형상은 weld 부모에서 가져와도 `IsShapeBoundToBody`(자식 — `GetOriginalBodyInstance`가 weld 부모의 `ShapeToBodiesMap`에서 자식을 찾는다, `PIC:1206–1222`, `BI:474–478·1808–1813`)로 걸러 자식 자기 형상만 본다 — 이 API는 Rocks와 같다. Rocks는 모두 그 컴포넌트 자기 원소다(7.1.22절 `OverlapBody`와 같은 결정 — 컴포넌트 이름으로 묻는 질의가 다른 컴포넌트 형상을 답하지 않게).
2. **거리 계산.** UE는 Chaos `PhiWithNormal`(정확한 부호 거리), Rocks는 GJK 최근접점이다. 밖에서는 허용 오차 안에서 같고, 안에서는 둘 다 0이다.

### 11.2.6 캐릭터 이동 바꿈

- `CharacterMovementComponent::ApplyRepulsionForce`의 자기 capsule 해석 trace(35.13절 2)를 `UpdatedComponent`의 `LineTraceComponent`로 바꾼다(UE `CMC:11857–11867` — 겹친 body 위치에서 내 축 같은 높이 점으로, `bIsPenetrating = bStartPenetrating || PenetrationDepth > StopBodyDistance`, hit가 없으면 안). 35.13절 2를 고친다.
- `ImmersionDepth`의 볼륨 line trace는 영역 형상 선분 진입 그대로 둔다(35.15절 3 — 볼륨 root가 Shape라 같은 값이고, Shape가 아닌 볼륨 root는 없다).

### 11.2.7 시험

장면(`PhysicsComponentQueryTests.cpp` — Physics):

1. line: 상자 body를 맞히는 time·위치·법선·`blockingHit` 거짓·component, 빗나감, 길이 `KindaSmallNumber` 이하 거짓, 시작이 안이면 `startPenetrating`(점 = 시작).
2. 응답 무시: 모든 채널을 Ignore하는 profile의 body도 맞는다. 다른 body가 사이에 있어도 대상만 본다.
3. weld: 루트 trace·거리는 루트 원소만, 자식 부분은 자식 원소만, `ComputePenetration` 부분별, 이 body의 부분이 아닌 컴포넌트는 StaleHandle.
4. 역할: 단순 역할만 있는 원소와 complex 역할만 있는 원소를 `traceComplex`로 고른다.
5. sweep: 구가 상자를 맞히는 time·법선, 크기 0 형상은 line, 길이 0 시작 겹침, 시작 겹침 MTD 법선·깊이, 재질 칸이 비어 있음, 길이 있는 sweep도 겹쳐 시작하면 time 0 시작 겹침(MTD 법선·깊이).
5a. 동률: 같은 자리 원소 둘을 양쪽에서 쏜 line·sweep은 원소 0번(11.2.3절).
5b. 메시 뒷면(Release 밖): 앞면 line은 맞고, 뒤에서 쏜 line·sweep은 단면이면 거짓, 양면이면 맞고 법선이 trace를 마주 본다.
6. 거리: 상자 밖 점의 최근접점·제곱 거리(손계산), 안의 점은 0·점 그대로, 구·캡슐, 볼록 원소가 없는 body(삼각형 메시만)는 거짓, 옛 handle·없는 부분은 StaleHandle, 비유한 점은 InvalidArgument. 장면 MTD 오류 경로는 `PhysicsPenetrationTests.cpp`(옛 handle·없는 부분 StaleHandle, 0 회전·비유한 위치·Line InvalidArgument).

컴포넌트:

7. (`PhysicsPrimitiveQueryTests.cpp` — Physics, 공개 API만이라 Modular에서도 돈다) 상자 컴포넌트의 네 API, body 없는 컴포넌트(물리 장면 없음)는 거짓·−1, weld 자식 컴포넌트는 자기 원소(trace·거리·overlap·`ComputePenetration`·`GetClosestPointOnCollision`).
8. (`SkeletalMeshComponentQueryTests.cpp` — WorldIntegration, 래그돌 고정 장치) skeletal 래그돌: 여러 뼈 body 중 처음 닿는 쪽 hit, 거리는 가까운 body, `GetClosestPointOnCollision(bone)`은 그 뼈 body, overlap은 아무 body. 같은 time이면 body 순서 앞(둘 다 겹쳐 시작한 sweep), 뼈 body 안의 점은 0·점 그대로, NoCollision이면 −1. per-poly(`SkeletalMeshPerPolyPhysicsTests.cpp`)는 여섯 대상 질의 모두 찾지 않는다.
9. 캐릭터 이동: CM13b 밀기 시험(`CharacterMovement_` 접두 — 시뮬레이션하는 상자 밀기)이 그대로 통과한다.

## 11.3 PH12b 묶은 이동 갱신

UE `FScopedMovementUpdate`(`E/Public/Engine/ScopedMovementUpdate.h`, `E/Private/Engine/ScopedMovementUpdate.cpp`, `SC:968–1075·1236–1350`, `PC:3495–3550`): 미루는 범위 안의 이동은 transform 전파·overlap 갱신·막는 hit 발행을 미루고, 가장 바깥 범위가 끝날 때 한 번에 한다. 캐릭터 이동은 `PerformMovement`(`bEnableScopedMovementUpdates` 기본 참 — `CMC:2838–3089`)와 `StepUp`(늘 켬, 실패하면 `RevertMove` — `CMC:7623`)에서 쓴다. 35.10절 3의 중간 겹침 통지 차이가 없어진다.

### 11.3.1 API

World 새 헤더 `World/ScopedMovementUpdate.h`:

- `enum class ScopedUpdateMode : uint8 { Immediate, Deferred }`(UE `EScopedUpdate::ImmediateUpdates`·`DeferredUpdates`). 그룹 갱신(`DeferredGroupUpdates`)은 들이지 않는다 — UE CVar `bEnableGroupedComponentMovement` 기본 꺼짐이고 "Experimental"이다.
- `class ScopedMovementUpdate`(UE 이름, 복사·이동·heap 생성 금지 — 스택에만 둔다):
  - `ScopedMovementUpdate(World& world, ObjectHandle component, ScopedUpdateMode mode = ScopedUpdateMode::Deferred)` — `component`가 null이거나 살아 있는 `SceneComponent`가 아니면 아무것도 하지 않는 범위다(UE null owner — `FScopedCapsuleMovementUpdate(UpdatedComponent, bEnabled)`가 꺼지면 null을 넘기는 것과 같다).
  - `IsDeferringUpdates()`, `RevertMove()`, `HasMoved(bool testTransform = true)`(UE `EHasMovedTransformOption`), `IsTransformDirty()`, `GetTeleport()`, `GetInitialTransform()`, `GetComponent()`.
- `struct MovementOverlap { ObjectHandle component; bool fromSweep; HitResult hit; }` — 미룬 겹침 하나다(UE `FOverlapInfo`). `PrimitiveComponent`의 내부 `PendingOverlap`을 이 공개 타입으로 바꾼다.
- `SceneComponent::IsDeferringMovementUpdates()`·`GetCurrentScopedMovement()`(UE 이름).
- Gameplay `CharacterMovementSettings::enableScopedMovementUpdates`(기본 참 — UE `bEnableScopedMovementUpdates`, 일반 설정·Advanced), World `ProjectileMovementComponent::simulationUseScopedMovement`(기본 거짓 — UE `bSimulationUseScopedMovement`, `PMC:204` 시뮬레이션 반복 전체를 감싼다).

### 11.3.2 범위 쌓기

- 컴포넌트는 지금 범위 하나를 가리키고, 범위는 바깥 범위를 가리킨다(UE `ScopedMovementStack` — 할당 없는 연결로 한다). 미루는 범위만 쌓는다(UE `BeginScopedMovementUpdate`는 미룰 때만).
- 미루는 범위 안에서 Immediate를 만들면 Deferred로 바꾸고 Error를 남긴다(UE `ScopedMovementUpdate.cpp:25–35` — 계약 위반). 로그는 UE처럼 100번 뒤에는 32프레임에 한 번으로 줄이지 않고 범위마다 남긴다(Rocks는 계약 위반을 크게 남긴다).
- 범위는 시작 상대 transform(위치·회전·scale)과 월드 transform을 기억한다. `IsTransformDirty`는 지금 월드 transform이 시작 값과 `SmallNumber`(1e-8) 안에서 같지 않은지다(UE `FTransform::Equals(…, UE_SMALL_NUMBER)` — 회전은 부호 반대도 같다).
- 범위가 끝날 때(소멸자) 컴포넌트를 다시 빌려 끝낸다: 바깥 범위가 있으면 합치고(11.3.4절), 없으면 미룬 일을 한다(11.3.5절). 컴포넌트가 그새 사라졌으면 아무것도 하지 않는다(UE `IsValid(Owner)`).
- 범위 순서가 어긋나면(지금 범위가 이 범위가 아님) Error다(UE `checkSlow(CurrentScopedUpdate == &CompletedScope)`).

### 11.3.3 미루는 동안

Rocks 월드 행렬은 lazy 계산이라(부착 자손까지 dirty 표시) 범위 안에서도 자기·자손 위치 getter는 늘 새 값이다 — UE는 자식 `ComponentToWorld`도 끝까지 옛 값이라 이 점은 Rocks가 더 낫다. 미루는 것은 다음이다.

1. **transform 통지.** `NotifyTransformUpdated`·부모에서 내려오는 `PropagateTransformUpdated`가 자기와 자손의 `OnTransformUpdated`(body 자세·render 변환·내비 통지)를 부르지 않는다(UE `PropagateTransformUpdate`의 `IsDeferringMovementUpdates` 갈래). 그때의 teleport 방식(`MoveComponent` 범위 값 — 7.1.10절)을 범위에 올린다(None < TeleportPhysics < ResetPhysics, 큰 쪽만 남는다 — UE `SetHasTeleported`). 그래서 범위 안에서 body는 옛 자세다 — 자기 body를 보는 질의(`LineTraceComponent` 등)는 옛 자세를 본다(UE와 같다).
2. **overlap 갱신.** `UpdateOverlaps`는 범위에 "움직임"만 표시한다(UE `ForceOverlapUpdate`). `MoveComponent`가 옮겼으면 sweep 대기 겹침을 컴포넌트의 미룬 겹침 목록에 붙인다(UE `AppendOverlapsAfterMove`).
3. **막는 hit 발행.** `MoveComponent`의 막는 hit(발행 조건 7.1.10절)를 미룬 hit 목록에 붙인다(UE `AppendBlockingHitAfterMove`). `outHit`는 그대로 바로 돌려준다.
4. **이동 끝 hook.** `OnMoveCompleted`(skeletal 순간이동 통지 — 9.5절 10)를 부르지 않는다. 움직임 없는 이동(크기 0)은 범위에 아무것도 남기지 않는다(UE는 그때 `UpdateComponentToWorld`가 없다).

미룬 목록은 범위가 아니라 `PrimitiveComponent`가 갖고, 범위는 시작 때의 목록 길이를 기억한다 — 안쪽 범위의 `RevertMove`는 자기 몫만 자른다. 목록 할당이 실패하면 겹침은 끝의 전체 갱신이 다시 찾고(7.1.11절과 같다), hit는 잃으므로 Warning `ScopedBlockingHitDropped`를 남긴다.

UE와 같은 한계: 범위 안 `MoveOptions::skipPhysicsMove`는 끝의 전파에서 잃는다(UE도 끝 전파는 `EUpdateTransformFlags::None`).

### 11.3.4 안쪽 범위 끝

UE `OnInnerScopeComplete`: 안쪽이 움직였으면(`HasMoved(true)`) 바깥에 움직임과 teleport(큰 쪽)를 올린다. 겹침·hit 목록은 컴포넌트 하나에 이어 붙어 있으므로 옮길 것이 없다. 안쪽이 움직이지 않았으면 겹침은 없고 hit만 남는다(UE도 hit는 늘 붙인다).

### 11.3.5 가장 바깥 범위 끝

UE `EndScopedMovementUpdate`(`SC:1264–1340`) 순서다.

1. 월드 transform이 바뀌었으면 그 범위의 teleport 방식으로 자기·자손에 `OnTransformUpdated`를 전한다(UE `PropagateTransformUpdate(true, None, TeleportType)`).
2. 바뀌었거나 움직임이 있었으면(갔다가 제자리로 돌아와도 지나며 겹친 것은 갱신한다) overlap을 갱신한다: Primitive는 미룬 겹침을 시작 후보로 넘기고 끝 자리에서 전체 갱신한다(7.1.11절 — UE의 끝 겹침 넷 상태 `eUseParent`·`eUnknown`·`eForceUpdate`·`eIncludesOverlaps`는 전체 질의를 건너뛰는 최적화다. Rocks는 늘 전체 갱신이라 결과는 같고 상태를 두지 않는다). Primitive가 아니면 자식 overlap·물리 볼륨 갱신이다.
3. 미룬 hit를 차례로 발행한다. 컴포넌트가 파괴 대기가 되면 멈추고, hit마다 지금 응답을 다시 본다 — 두 컴포넌트 응답의 작은 쪽(UE `GetCollisionResponseToComponent` — 내 응답(상대 object type)과 상대 응답(내 object type)의 min)이 Block일 때만 낸다(`SC:1321–1327`).
4. 바뀌었거나 움직임이 있었으면 그 teleport 방식으로 `OnMoveCompleted`를 한 번 부른다.

목록은 발행 전에 지역으로 옮긴다(알림이 같은 컴포넌트를 다시 옮기거나 새 범위를 열 수 있다).

### 11.3.6 RevertMove

UE `RevertMove`: 범위 몫 겹침·hit를 버리고, transform이 바뀌었으면 시작 상대 transform으로 되돌린다(setter — 미루는 중이면 통지가 미뤄지고, Immediate면 전파·overlap 갱신이 바로 된다). 움직임·teleport를 지운다. 되돌리기 setter가 실패하면 Error다(조용히 넘기지 않는다). UE는 월드 transform과 상대 transform을 함께 덮어 쓰지만 Rocks는 상대 값만 되돌린다 — 범위 중 부모가 움직였으면 UE는 둘이 어긋나고 Rocks는 부모 기준 시작 자리다.

### 11.3.7 캐릭터 이동

- `PerformMovement`: `MaybeUpdateBasedMovement`부터 `OnMovementUpdated`까지를 범위로 감싼다(`enableScopedMovementUpdates`면 Deferred, 아니면 null 범위 — UE `FScopedCapsuleMovementUpdate`). `movementUpdated` 발행·`SaveBaseLocation`·`UpdateComponentVelocity`는 범위 밖이다(UE `CMC:3089–3100`).
- `StepUp`: 바닥 아래 검사가 끝난 뒤 늘 켠 범위를 열고, 실패 갈래마다 `RevertMove`다(UE `CMC:7623` 이후). 지금의 sweep 없는 teleport 되돌리기를 대신한다.
- 35.10절 3을 닫는다(35장은 컴포넌트 세션에 알린다).

### 11.3.8 시험

`ScopedMovementTests.cpp`(Physics — 공개 API, Modular에서도 돈다):

1. 미루는 동안 body는 옛 자세(장면 `ReadKinematics`)이고 컴포넌트 위치는 새 값, 끝나면 body가 따라간다. 자식 컴포넌트 위치도 범위 안에서 새 값이다.
2. 지나가며 겹친 표적: 범위 안에서는 시작 알림이 없고, 끝에서 시작·끝 알림이 각각 한 번이다(지나치기만 한 겹침 — 7.1.11절). 끝 자리 겹침은 시작만이다.
3. 막는 hit: 범위 안에서는 hit 이벤트가 없고 끝에서 한 번이다. 범위 안에서 상대 응답을 Overlap으로 바꾸면 끝에서 내지 않는다.
4. `RevertMove`: 시작 자리로 돌아가고 겹침·hit 알림이 없다. 안쪽 범위의 `RevertMove`는 바깥 범위 몫을 남긴다.
5. 안쪽 범위 합치기: 안쪽 끝에서는 아무 알림이 없고 바깥 끝에서 한 번이다. 미루는 범위 안의 Immediate는 Deferred가 되고 Error다.
6. teleport: 범위 안 `TeleportPhysics` 이동이 있으면 끝의 body 이동이 teleport다(속도를 만들지 않는다 — kinematic body 속도로 본다).
7. null·죽은 컴포넌트 범위는 아무것도 하지 않는다. 범위 중 컴포넌트가 파괴되면 끝에서 아무것도 하지 않는다.

캐릭터(`CharacterMovement_` 접두 — Gameplay 시험): 계단 오르기 실패 뒤 자리·알림이 없음(35.10절 3), `enableScopedMovementUpdates` 거짓이면 이동마다 알림, 기존 시험이 그대로 통과.

## 11.4 PH12c(개요)

- **base 무시 이동.** `MoveOptions::ignoreBases`(UE `MOVECOMP_IgnoreBases`). 막는 hit 고르기(`PC:3115–3131`)에서 이동 Actor와 hit Actor 사이에 base 관계가 있으면(어느 쪽이든) 무시한다. World `Actor` 가상 `IsBasedOnActor(other)`(UE `AActor` — attach 관계 `IsAttachedTo`), Gameplay `Pawn`은 이동 base Actor도 본다(UE `APawn::IsBasedOnActor` — Character 이동 base). 35.13절 5의 흉내(직접 base Actor만 이동 무시 목록에 잠시 넣음)를 바꾼다.
- **`ComponentOverlapComponent`**(UE `PC:3826–3890`): 다른 컴포넌트 형상을 주어진 자세에 놓아 이 body와 겹치는지다.
- **sweep hit 배열 재사용**(7.1.10절 한계): `MoveComponent` sweep이 이동마다 hit 배열을 할당하지 않게 컴포넌트 재사용 저장소를 둔다.
