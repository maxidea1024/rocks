# 물리 모듈 — 11. 캐릭터 이동 접점(PH12)

[목차](README.ko.md)

설계일 2026-12-15. 캐릭터 이동(CM13 — [엔진 런타임](../EngineRuntime/35-CharacterMovement.ko.md) 35장, 2026-12-07 끝)이 생겨, 그동안 "쓰는 곳이 생길 때" 미룬 이동·질의 접점을 들인다. 근거는 셋이다: 5.1절 끝의 "묶은 이동(UE `FScopedMovementUpdate`)은 CM13 때", 7.1.10절의 `MOVECOMP_IgnoreBases`·sweep hit 배열 재사용 한계, CM13이 물리 기능이 없어 흉내 낸 곳(35.10절 3, 35.13절 2·5).

UE 경로 약어: `PC` = `E/Private/Components/PrimitiveComponent.cpp`, `PCP` = `E/Private/PrimitiveComponentPhysics.cpp`, `BI` = `E/Private/PhysicsEngine/BodyInstance.cpp`, `PIC` = `E/Private/PhysicsEngine/Experimental/PhysInterface_Chaos.cpp`, `SMP` = `E/Private/SkeletalMeshComponentPhysics.cpp`, `CMC` = `E/Private/Components/CharacterMovementComponent.cpp`.

## 11.1 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| PH12a | 컴포넌트 대상 질의(11.2절): `LineTraceComponent`·`SweepComponent`·`OverlapComponent`·충돌까지 거리, `ComputePenetration`의 부분 원소, 캐릭터 이동 밀어내기의 해석 trace를 바꿈 | 11.2.7절 시험 — 2026-12-15 구현(개정 107), 리뷰 반영(개정 108) |
| PH12b | 묶은 이동 갱신(11.3절 — UE `FScopedMovementUpdate`), 캐릭터 이동 범위·`StepUp` 되돌리기, 발사체 범위 설정 | 11.3.8절 시험 — 2026-12-15 구현(개정 110), 리뷰 반영(개정 113·114) |
| PH12c | base 무시 이동(UE `MOVECOMP_IgnoreBases`·`IsBasedOnActor`), `ComponentOverlapComponent`, sweep hit 배열 재사용(11.4절) | 11.4.4절 시험 — 2026-12-15 구현(개정 112), 리뷰 반영(개정 113) |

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

컴포넌트 질의는 StaleHandle(컴포넌트가 쥔 body·부분이 장면에 없음 — 엔진 장부 어긋남)이면 Error `ComponentQueryTargetMissing`를 남기고 결과 없음이다. InvalidArgument는 부르는 쪽 입력이라 로그 없이 결과 없음이다.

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
- 위치·법선·시작 겹침은 장면 질의 규칙 그대로다: line 시작 겹침은 점 = 시작·법선 = −trace 방향(7.1.7절), sweep 시작 겹침은 MTD(7.1.8절), 구·캡슐이 상자·볼록·메시·heightfield를 맞히면 맞서는 면 법선(4.5.1절). 단면 삼각형 메시 뒷면은 line·길이 있는 sweep에서 버리고, 양면 메시 뒷면 ray hit는 법선을 ray 쪽으로 뒤집는다(7.1.29절 PH6d2).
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
  - `ScopedMovementUpdate(World& world, ObjectHandle component, ScopedUpdateMode mode = ScopedUpdateMode::Deferred)`. `component`가 null이거나 옛 세대(없는 객체)면 아무것도 하지 않는 범위다(UE null owner·`IsValid` 거짓 — `FScopedCapsuleMovementUpdate(UpdatedComponent, bEnabled)`가 꺼지면 null을 넘기는 것과 같다). 살아 있는 객체가 `SceneComponent`가 아니면 계약 위반이라 Error를 남기고 아무것도 하지 않는 범위다.
  - `IsDeferringUpdates()`, `RevertMove()`, `HasMoved(bool testTransform = true)`(UE `EHasMovedTransformOption`), `IsTransformDirty()`, `GetTeleport()`, `GetInitialTransform()`, `GetComponent()`.
  - 메서드·소멸자는 컴포넌트를 World에서 다시 빌린다. 빌리기는 겹쳐도 되므로 같은 컴포넌트를 빌린 콜백·알림 hook 안에서도 부를 수 있다. 없는 객체(옛 세대) 말고 다른 이유로 빌리지 못하면 Error다.
- `struct MovementOverlap { ObjectHandle component; bool fromSweep; HitResult hit; }` — 미룬 겹침 하나다(UE `FOverlapInfo`). `PrimitiveComponent`의 내부 `PendingOverlap`을 이 공개 타입으로 바꾼다.
- `SceneComponent::IsDeferringMovementUpdates()`·`GetCurrentScopedMovementDepth()`(UE `GetCurrentScopedMovement`는 스택 범위 포인터를 돌려주지만 Rocks 컴포넌트는 스택 주소를 갖지 않는다 — 11.3.2절).
- Gameplay `CharacterMovementSettings::enableScopedMovementUpdates`(기본 참 — UE `bEnableScopedMovementUpdates`, 일반 설정·Advanced), World `ProjectileMovementComponent::simulationUseScopedMovement`(기본 거짓 — UE `bSimulationUseScopedMovement`, `PMC:204` 시뮬레이션 반복 전체를 감싼다).

### 11.3.2 범위 쌓기

- **범위 기록은 컴포넌트가 갖는다.** `SceneComponent`는 깊이 순 범위 기록 배열(시작 월드 transform, 움직임 표시, teleport, 미룬 목록 시작 길이, 범위 번호)을 갖고, 스택의 `ScopedMovementUpdate`는 handle·깊이·범위 번호와 `RevertMove`·`GetInitialTransform`용 시작 상대·월드 transform·부착 부모만 갖는다. 컴포넌트가 스택 객체 주소를 갖지 않으므로 범위가 어떻게 끝나든(컴포넌트 파괴·다시 빌리기 실패) 끝난 스택 객체를 따라가는 일이 없다(UE는 `ScopedMovementStack` 포인터 배열을 `OnComponentDestroyed`에서 `Reset`해 막는다 — `SC:1482`). 기록 배열은 컴포넌트 allocator로 할당하고, 할당이 실패하면 Error를 남기고 그 범위는 미루지 않는 범위다(계약을 조용히 바꾸지 않는다).
- 미루는 범위만 쌓는다(UE `BeginScopedMovementUpdate`는 미룰 때만).
- **범위 번호.** 컴포넌트는 범위를 열 때마다 1씩 늘리는 번호(`uint64`, 0은 쓰지 않는다)를 기록에 넣고, 스택 범위가 그 번호를 기억한다. 범위의 메서드(`RevertMove`·`HasMoved`·`GetTeleport`)와 끝은 자기 깊이 기록의 번호가 같을 때만 그 기록을 쓴다. 깊이만으로는 파괴가 기록을 비운 뒤 같은 컴포넌트에 같은 깊이로 새 범위가 열린 경우(파괴 정리 `DetachForDestroy`가 기록을 비운 뒤 부르는 `OnDetachingFromParent` hook이 범위를 연다)를 가려내지 못해, 옛 범위가 새 범위 기록을 끝내거나 되돌리게 된다(PH12b 리뷰). 번호가 다르면 파괴가 비운 것과 같이 다룬다 — 끝·`RevertMove`는 아무것도 하지 않고, `HasMoved`의 기록 몫은 거짓, `GetTeleport`는 None이다(UE는 파괴 때 스택을 `Reset`하고 범위 포인터가 스택에 없으면 아무것도 하지 않는다).
- 미루는 범위 안에서 Immediate를 만들면 Deferred로 바꾸고 Error를 남긴다(UE `ScopedMovementUpdate.cpp:25–35` — 계약 위반). 로그는 UE처럼 100번 뒤에는 32프레임에 한 번으로 줄이지 않고 범위마다 남긴다(Rocks는 계약 위반을 크게 남긴다).
- `IsTransformDirty`는 지금 월드 transform이 시작 값과 `SmallNumber`(1e-8) 안에서 같지 않은지다(UE `FTransform::Equals(…, UE_SMALL_NUMBER)` — 회전은 부호 반대도 같다).
- 컴포넌트가 파괴될 때(`DetachForDestroy`) 기록 배열과 미룬 목록을 비운다(UE `OnComponentDestroyed` `Reset`). Rocks에는 파괴 말고 따로 등록을 푸는 공개 경로가 없다.
- 범위가 끝날 때(소멸자) 컴포넌트를 다시 빌린다.
  - 없으면(옛 세대) 아무것도 하지 않는다(UE `IsValid(Owner)`).
  - 기록 수가 이 범위 깊이보다 작거나 그 깊이 기록의 번호가 다르면 파괴가 비운 것이라 조용히 돌아간다(UE `EndScopedMovementUpdate`의 빈 스택 "Special case when shutting down" — `SC:1257`).
  - 파괴 대기 상태면 이 깊이 이상 기록과 그 몫의 미룬 목록을 잘라 끝 처리 없이 돌아간다.
  - 기록 수가 깊이보다 크면 안쪽 범위가 끝나지 못한 것(순서 어긋남 — UE `checkSlow(CurrentScopedUpdate == &CompletedScope)`)이라 Error를 남기고 안쪽 기록을 이 범위에 합친 뒤 계속한다.
  - 다시 빌리기가 없음 말고 다른 이유(Busy 등)로 실패하면 Error다. 기록은 남지만 바깥 범위 끝이나 다음 범위 시작이 깊이 불일치로 잡아 정리한다(포인터가 없어 미정의 동작은 없다).
- 기록을 꺼낸 뒤(UE `SC:1264` — 끝 처리 중 갱신이 다시 미뤄지지 않고, 알림이 같은 컴포넌트에 새 가장 바깥 범위를 열 수 있다) 바깥 범위가 있으면 합치고(11.3.4절), 없으면 미룬 일을 한다(11.3.5절).

### 11.3.3 미루는 동안

Rocks 월드 행렬은 lazy 계산이라(부착 자손까지 dirty 표시) 범위 안에서도 자기·자손 위치 getter는 늘 새 값이다 — UE는 자식 `ComponentToWorld`도 끝까지 옛 값이라 이 점은 Rocks가 더 낫다. bounds도 lazy라 미룰 것이 없다. 미루는 것은 다음이다.

1. **transform 통지.** `NotifyTransformUpdated`·부모에서 내려오는 `PropagateTransformUpdated`가 자기와 자손의 `OnTransformUpdated`(body 자세·render 변환·내비 통지·오디오·빛 hook을 모두 덮는다)를 부르지 않는다(UE `PropagateTransformUpdate`의 `IsDeferringMovementUpdates` 갈래). 그때의 teleport 방식(`MoveComponent` 범위 값 — 7.1.10절)을 범위에 올린다(None < TeleportPhysics < ResetPhysics, 큰 쪽만 남는다 — UE `SetHasTeleported`). 그래서 범위 안에서 body는 옛 자세다 — 자기 body를 보는 질의(`LineTraceComponent` 등)는 옛 자세를 본다(UE와 같다).
2. **overlap 갱신.** `UpdateOverlaps`(자식 overlap·물리 볼륨 포함 — `SceneComponent.cpp` `UpdateOverlaps` 끝)는 범위에 "움직임"만 표시한다(UE `ForceOverlapUpdate`). `UpdateBodyCollision`·`UpdateBodyGeometry`의 overlap 갱신도 같다. 직접 부르는 `UpdatePhysicsVolume`은 UE처럼 바로 한다. `MoveComponent`가 옮겼으면 sweep 대기 겹침을 컴포넌트의 미룬 겹침 목록에 붙인다(UE `AppendOverlapsAfterMove`).
3. **막는 hit 발행.** `MoveComponent`의 막는 hit(발행 조건 7.1.10절)를 미룬 hit 목록에 붙인다(UE `AppendBlockingHitAfterMove`). `outHit`는 그대로 바로 돌려준다.

미루지 않는 것: `OnMoveCompleted`(skeletal 순간이동 통지 — 9.5절 10)는 지금처럼 `MoveComponent` 끝에서 이동마다 바로 부른다(UE `USkeletalMeshComponent::MoveComponentImpl`이 `Super` 성공 뒤 바로 `OnSkelMeshPhysicsTeleported.Broadcast` — `SkeletalMeshComponent.cpp:5350–5357`, 범위와 무관하다).

skeletal body별 컴포넌트 질의(`PoseBodyForQuery` — 9.9.2절)는 body 자세를 컴포넌트 자세 기준 상대로 바꾼다. 범위 안에서는 body가 옛 자세이므로 기준도 body에 마지막으로 전한 컴포넌트 월드 위치·회전을 쓴다 — 지금 컴포넌트 자세를 쓰면 범위 안 이동량만큼 어긋난다(UE는 형상을 Start에 그대로 둬 이 문제가 없다 — `WorldCollision.cpp:505–560`). 기준(`PrimitiveComponent::BodyReferencePose` — body별 질의를 하는 컴포넌트가 재정의, 기본은 지금 월드 자세)은 컴포넌트와 body를 마지막으로 맞춘 때의 컴포넌트 월드 위치·회전이다. skeletal은 셋에서 적는다: 뼈 body를 만들 때(`CreateArticulated`), 뼈 자세를 body에 넘길 때(`PushBonesToBodies` — 바로 갱신·미룬 반영 모두, body를 하나라도 옮겼을 때만), 컴포넌트가 루트 body를 따라 옮겨졌을 때(`SyncComponentToRootBody`). 그래서 범위 안에서 body를 다시 만들었거나(새 body는 지금 자세다) 범위가 부착 조상에만 열려 있어도(통지가 미뤄져 넘기지 않았다) 기준이 body와 맞고, 통지가 body에 넘기지 않는 경우 — `MoveOptions::skipPhysicsMove`, 물리 단계까지 미룬 kinematic 갱신(`deferKinematicBoneUpdate`·PhysicsOnly — 9.9.6절), `KinematicBonesUpdateToPhysics::SkipAllBones` — 에도 기준은 body가 받은 마지막 자세 그대로다(개정 110의 "가장 바깥 범위 시작 값·자기 범위만" 규칙과 개정 113의 "통지 때 적기"는 이 경우들에 어긋났다 — PH12b 리뷰·개정 113 리뷰). 시뮬레이션 body는 넘기지 않으므로 그 상대 자세는 마지막 맞춤 기준의 물리 결과다(UE는 지금 컴포넌트 자세 기준이다). 기준은 skeletal만 갖는다(모든 SceneComponent가 값을 갖지 않는다).

미룬 목록은 범위가 아니라 `PrimitiveComponent`가 갖고, 범위 기록은 시작 때의 목록 길이를 기억한다 — 안쪽 범위의 `RevertMove`는 자기 몫만 자른다(LIFO라 정확하다). 목록 할당이 실패하면 겹침은 끝의 전체 갱신이 다시 찾지만 지나치기만 한 겹침의 시작·끝은 잃으므로 Warning `ScopedOverlapDropped`를(7.1.11절과 같은 한계), hit는 잃으므로 Warning `ScopedBlockingHitDropped`를 남긴다.

UE와 같은 한계: 범위 안 `MoveOptions::skipPhysicsMove`는 끝의 전파에서 잃는다(UE도 끝 전파는 `EUpdateTransformFlags::None`).

### 11.3.4 안쪽 범위 끝

UE `OnInnerScopeComplete`: 안쪽이 움직였으면(`HasMoved(true)`) 바깥에 움직임과 teleport(큰 쪽)를 올린다. 겹침·hit 목록은 컴포넌트 하나에 이어 붙어 있으므로 옮길 것이 없다. 안쪽이 움직이지 않았으면 겹침은 없고 hit만 남는다(UE도 hit는 늘 붙인다).

### 11.3.5 가장 바깥 범위 끝

UE `EndScopedMovementUpdate`(`SC:1264–1340`) 순서다. 기록은 이미 꺼냈다(11.3.2절). Primitive는 전파 전에 미룬 겹침·hit 목록을 지역으로 꺼낸다 — 1의 전파가 부르는 자손 `OnTransformUpdated` hook이 같은 컴포넌트에 새 범위를 열면 그 범위의 목록 시작 길이가 이 범위 몫을 포함해, 그 범위가 끝날 때 이 범위 hit를 내거나(같은 hit 두 번) 그 범위가 움직이지 않으면 이 범위 겹침을 잃는다(PH12b 리뷰 — UE는 범위마다 목록이 따로라 이 문제가 없다).

1. 월드 transform이 바뀌었으면 그 범위의 teleport 방식으로 자기·자손에 `OnTransformUpdated`를 전한다(UE `PropagateTransformUpdate(true, None, TeleportType)`). teleport는 `MoveTeleportScope(범위 teleport)`로 넘기고(body 이동 방식을 받는 곳은 `t_moveTeleport`뿐이다 — `PrimitiveComponent::OnTransformUpdated`·skeletal `UpdateKinematicBonesToAnim(CurrentMoveTeleport())`), `applyingPhysicsResult_`는 거짓이다. `MoveTeleportScope`는 World 내부 헤더로 옮긴다.
2. 바뀌었거나 움직임이 있었으면(갔다가 제자리로 돌아와도 지나며 겹친 것은 갱신한다) overlap을 갱신한다: Primitive는 미룬 겹침을 시작 후보로 넘기고 끝 자리에서 전체 갱신한다(7.1.11절 — UE의 끝 겹침 넷 상태 `eUseParent`·`eUnknown`·`eForceUpdate`·`eIncludesOverlaps`는 전체 질의를 건너뛰는 최적화다. Rocks는 늘 전체 갱신이라 결과는 같고 상태를 두지 않는다). Primitive가 아니면 자식 overlap·물리 볼륨 갱신이다.
3. 미룬 hit를 차례로 발행한다(목록은 1 전에 지역으로 꺼냈다 — 알림이 같은 컴포넌트를 다시 옮기거나 새 범위를 열 수 있다). 컴포넌트가 파괴 대기가 되면 멈춘다(UE `IsValid(this)` — `SC:1312`). 소유 Actor가 없으면 내지 않는다(`SC:1314`). hit마다 지금 응답을 다시 본다 — 상대 컴포넌트가 없거나(옛 handle·Primitive 아님), 어느 쪽이든 충돌이 NoCollision이면 Ignore이고, 아니면 두 응답의 작은 쪽(내 응답(상대 object type)과 상대 응답(내 object type)의 min)이다. Block일 때만 낸다(UE `GetCollisionResponseToComponent` `SC:3070–3092`, `SC:1321–1327`).

### 11.3.6 RevertMove

UE `RevertMove`: 범위 몫 겹침·hit를 버리고, transform이 바뀌었으면 시작 상대 transform으로 되돌린다. 순서는 "setter → 움직임·teleport 지움 → 목록 자르기"다 — Rocks는 setter로 되돌리므로 미루는 중이면 setter의 overlap 갱신이 범위에 움직임을 다시 표시하고, 그 뒤에 지워야 한다(UE는 필드를 직접 써 이 문제가 없다). Immediate 범위면 setter가 전파·overlap 갱신을 바로 한다. 되돌리기 setter가 실패하면 Error다(조용히 넘기지 않는다).

- 가장 안쪽 범위만 `RevertMove`할 수 있다. 안쪽 범위가 살아 있는 동안 바깥 범위가 부르면 Error이고 아무것도 하지 않는다 — 목록을 컴포넌트가 갖는 설계에서 바깥이 자르면 안쪽 몫까지 사라진다(UE는 범위마다 목록이 따로다).
- UE는 월드 transform과 상대 transform을 함께 덮어 쓰지만 Rocks는 상대 값만 되돌린다 — 범위 중 부모가 움직였으면 UE는 둘이 어긋나고(다음 갱신 뒤에야 맞는다) Rocks는 부모 기준 시작 자리다(UE의 최종 상태와 같다).
- 범위 중 다른 부모로 다시 붙였으면 새 부모 × 옛 상대 transform이 되어 시작 월드 자리가 아니다(UE도 같은 한계). 시작 부착 부모와 다르면 Warning `ScopedRevertReparented`를 남기고 상대 값을 되돌린다.

### 11.3.7 캐릭터 이동

- `PerformMovement`: `MaybeUpdateBasedMovement`부터 `OnMovementUpdated`까지를 범위로 감싼다(`enableScopedMovementUpdates`면 Deferred, 아니면 null 범위 — UE `FScopedCapsuleMovementUpdate`). `movementUpdated` 발행·`SaveBaseLocation`·`UpdateComponentVelocity`는 범위 밖이다(UE `CMC:3089–3100`). `ApplyRepulsionForce`도 범위 밖이라(UE `CMC:1804–1805`) PH12a `LineTraceComponent`는 갱신된 body를 본다.
- `StepUp`: 바닥 아래 검사가 끝난 뒤 늘 켠 범위를 열고, 실패 갈래마다 `RevertMove`다(UE `CMC:7623` 이후). 지금의 sweep 없는 teleport 되돌리기를 대신한다.
- UE의 다른 범위 사용처(`MoveSmooth` `CMC:6910·6921`, `SimulateMovement`·`SimulateRootMotion` `:2225·2110`, PostPhysics 기반 이동 `:1833`, 투사체 `bUseScopedInterpolatedMove` `PMC:149`)는 Rocks에 그 함수가 생길 때 같은 범위로 감싼다.
- 35.10절 3을 닫는다(35장은 컴포넌트 세션에 알린다).

### 11.3.8 시험

`Physics/Tests/ScopedMovementTests.cpp`(`ScopedMovement_` 접두 — 공개 API, Modular에서도 돈다)가 1–8을 맡고, 8의 내비 통지는 `World/Tests/WorldNavigationTests.cpp`(`WorldNavigation_ScopedMovementNotifiesOnce`), 6의 skeletal 통지와 9는 `WorldIntegration/Tests/SkeletalMeshComponentQueryTests.cpp`(`SkeletalQuery_ScopedMovementSweepsFromBodyPose`), 11은 `Physics/Tests/PhysicsMovementCollisionTests.cpp`(`MovementCollision_ProjectileScopedSimulation` — 한 Tick에 여러 번 튀는 발사체의 hit 알림이 끝 자리에서 차례로)다. 2의 물리 볼륨 들어감·나감은 overlap 갱신(`UpdateOverlaps` 끝의 볼륨 갱신)과 같은 경로라 따로 시험하지 않는다.

1. 미루는 동안 body는 옛 자세(장면 `ReadKinematics`)이고 컴포넌트 위치는 새 값, 끝나면 body가 따라간다. 부착 자식 컴포넌트 위치도 범위 안에서 새 값이고, 자식 Primitive body는 범위 안에서 옛 자세·끝에 따라간다.
2. 지나가며 겹친 표적: 범위 안에서는 시작 알림이 없고, 끝에서 시작·끝 알림이 각각 한 번이다(지나치기만 한 겹침 — 7.1.11절). 끝 자리 겹침은 시작만이다. 부착 자식 Primitive의 겹침도 끝에서 갱신된다. 물리 볼륨 들어감·나감 통지는 끝에서만이다.
3. 막는 hit: 범위 안에서는 hit 이벤트가 없고 끝에서 한 번이다. 범위 안에서 상대 응답을 Overlap으로 바꾸거나 상대를 NoCollision으로 바꾸면 끝에서 내지 않는다. 앞선 hit 알림이 컴포넌트를 파괴하면 남은 hit를 내지 않는다. 발행 중 알림이 같은 컴포넌트에 새 범위를 열고 옮겨도 목록이 섞이지 않는다.
4. `RevertMove`: 시작 자리로 돌아가고 겹침·hit 알림이 없다. 안쪽 범위의 `RevertMove`는 바깥 범위 몫을 남긴다. 안쪽이 살아 있을 때 바깥 범위 `RevertMove`는 Error·무동작이다. 다른 부모로 다시 붙인 뒤면 Warning `ScopedRevertReparented`다. 중첩 없는 Immediate 범위의 `RevertMove`는 전파·overlap 갱신이 바로 된다.
5. 안쪽 범위 합치기: 안쪽 끝에서는 아무 알림이 없고 바깥 끝에서 한 번이다. 미루는 범위 안의 Immediate는 Deferred가 되고 Error다.
6. teleport: 범위 안 `TeleportPhysics` 이동이 있으면 끝의 body 이동이 teleport다(속도를 만들지 않는다 — kinematic body 속도로 본다). ResetPhysics와 TeleportPhysics가 섞이면 큰 쪽이다. skeletal 순간이동 통지(`physicsTeleported`)는 범위 안에서도 이동마다 바로 나온다.
7. null·옛 handle 범위는 아무것도 하지 않고, SceneComponent가 아닌 객체 handle은 Error다. 범위 중 컴포넌트가 파괴되면 끝에서 아무것도 하지 않고 진단도 없으며, 그 뒤 다른 컴포넌트에 새 범위를 열면 정상이다. 파괴가 기록을 비운 뒤 같은 컴포넌트에 같은 깊이로 새 범위가 열리면(정리 중 `OnDetachingFromParent` hook — 범위 안에서 프레임 정리가 돌 때) 옛 범위의 `HasMoved`·`GetTeleport`·`RevertMove`·끝은 새 범위 기록을 건드리지 않는다(범위 번호 — 11.3.2절).
8. 회전만 바꾼 이동은 전파·겹침 갱신, 갔다가 제자리로 온 이동은 전파 없이 겹침 갱신만이다. Primitive가 아닌 SceneComponent 범위는 끝에서 자식 겹침을 갱신한다. 내비 Moved 통지는 끝에서 한 번이다.
9. skeletal body별 컴포넌트 sweep은 범위 안에서도 body 실제 자리로 쓸린다(기록한 기준 자세 — 11.3.3절). 범위가 부착 부모에만 열려 움직여도, 범위 안에서 body를 다시 만들어도 같다. 범위 밖에서 `skipPhysicsMove`로 옮겨 body가 따라가지 않았을 때도 body는 컴포넌트와 마지막으로 맞춘 상대 자세로 쓸린다(따라가지 않은 이동량만큼 어긋나지 않는다).
10. 미룬 hit 목록 할당 실패는 Warning `ScopedBlockingHitDropped`다(시험 allocator로 실패를 주입할 수 있을 때 — 지금 World 시험 고정 장치는 컴포넌트 allocator에 실패를 넣을 수 없어 시험하지 않는다).
11. `ProjectileMovementComponent::simulationUseScopedMovement`: 참이면 시뮬레이션 반복의 알림이 끝에서 한 번이다.
12. 끝 전파 중 재진입: 자식 컴포넌트의 `OnTransformUpdated` hook이 끝 전파 중에 부모(범위 컴포넌트)에 움직이지 않는 범위를 열었다 닫아도, 지나가며 겹친 표적의 시작·끝 알림과 막는 hit 알림은 각각 한 번이다(11.3.5절).
13. 미룬 겹침 목록 할당 실패는 Warning `ScopedOverlapDropped`다(10과 같은 이유로 시험하지 않는다).

캐릭터(`Gameplay/Tests/CharacterMovementScopedTests.cpp`, `CharacterMovement_` 접두 — 고정 장치는 `CharacterMovementTestSupport.h`로 나눔): 오를 수 없는 벽에서 계단 오르기가 매번 실패해도 들린 capsule만 닿는 겹침 상자 알림이 없고 벽 hit는 프레임마다 걷기 이동의 하나뿐(35.10절 3 — `StepUp` 몫만 사라지고 바깥 `PerformMovement` 몫은 남음), 벽에 비스듬히 미끄러질 때 `enableScopedMovementUpdates` 참이면 hit 알림 때 capsule이 끝 자리이고 거짓이면 걷기 이동 자리, 기존 시험이 그대로 통과.

### 11.3.9 이동의 알림 쥐기

`MovementEventHold`(World, `<World/MovementEventHold.h>`)는 사는 동안 World 전체의 이동이 막는 hit과 overlap을 알리지 않게 한다. 네트워크 예측의 재실행(GameNetworking 9.23절)이 쓴다. UE에는 없다. UE는 재생하는 이동에서도 알린다.

- 묶은 이동 갱신과 달리 transform의 전파와 body는 미루지 않는다. 여럿이 함께 움직일 때 서로의 지금 자리에 부딪쳐야 하기 때문이다. 안에서 `ScopedMovementUpdate`를 열어도 된다. 그 끝의 hit과 overlap도 쥔다.
- 쥐는 동안 overlap을 갱신하려던 컴포넌트를 적어 두고, 끝나면 하나씩 `UpdateOverlaps`를 부른다. 모두 제자리에 온 뒤이므로 함께 옮겨진 둘의 겹침이 끝났다가 다시 시작하지 않는다. 물리 볼륨도 이때 고른다.
- `Release`는 쥐기만 그친다. 그 뒤의 이동은 보통대로 알린다. 적어 둔 것은 소멸자가 견준다.
- 겹쳐 만들면 안쪽 것은 아무것도 하지 않는다. 적을 메모리가 없으면 그 컴포넌트의 겹침은 다음에 움직일 때 견주어지고, 경고를 남긴다.

## 11.4 PH12c base 무시·컴포넌트 끼리 overlap·이동 저장소 재사용

설계일 2026-12-15(PH12b 구현 81042ad3d 뒤). UE 추가 경로 약어: `A` = `E/Private/Actor.cpp`, `P` = `E/Private/Pawn.cpp`.

### 11.4.1 base 무시 이동

UE `MOVECOMP_IgnoreBases`(`PC:3115–3131` `ShouldIgnoreHitResult`): 막는 hit 가운데 이동 컴포넌트의 소유 Actor와 hit Actor 사이에 base 관계가 있으면(어느 쪽이든) 무시한다. 겹침(막지 않는 hit)은 거르지 않는다 — UE 주석 "overlap components go through because their overlap is still needed". 쓰는 곳은 캐릭터의 base 따라가기 이동 하나다(`CMC:2552` — `UpdateBasedMovement` 전체를 `TGuardValue`로 감싼다).

- World `MoveOptions::ignoreBases`(기본 거짓). `PrimitiveComponent::MoveComponent`의 막는 hit 고르기(7.1.10절 — 지금 `ShouldIgnoreHit`)에서 `ignoreBases`이고 소유 Actor와 `hit.actor`가 모두 있으면 `owner.IsBasedOnActor(hitActor) || hitActor.IsBasedOnActor(owner)`인 막는 hit를 건너뛴다. 시작 겹침 무시 규칙보다 먼저 본다(UE 순서). 두 Actor를 빌리지 못하면(옛 handle) 관계 없음이다.
- World `Actor` 가상 `bool IsBasedOnActor(ObjectHandle other) const noexcept`(UE `A:2198` — 기본은 `IsAttachedTo(other)`), `bool IsAttachedTo(ObjectHandle other) const noexcept`(UE `A:2193` — 자기 root와 상대 root가 모두 있으면 자기 root의 부모 사슬에 상대 root가 있는지. 자기 자신은 거짓).
- World `SceneComponent::IsAttachedTo(ObjectHandle other) const noexcept`(UE `USceneComponent::IsAttachedTo` — 부모 사슬을 올라가며 같은지). 사슬은 World에서 조상을 빌려 올라간다. 빌리지 못하면 거짓이다(사슬이 끊긴 것 — 장부 어긋남이라 Error를 남긴다).
- Gameplay `Pawn` 가상 `ObjectHandle MovementBaseComponent() const noexcept`(UE `GetMovementBaseInterfaceData` — 기본 null)와 `IsBasedOnActor` 재정의(UE `P:1258` — 이동 base 컴포넌트의 소유 Actor가 상대면 참, 아니면 `Actor::IsBasedOnActor`). `Character`는 `MovementBaseComponent`를 캐릭터 이동의 `MovementBase()`로 재정의한다(UE `ACharacter`의 `BasedMovement`).
- 캐릭터 `UpdateBasedMovement`의 base 따라가기 sweep은 `MoveUpdatedComponentWith(…, MoveOptions{ignoreBases = true})`로 바꾸고, 35.13절 5의 흉내(직접 base Actor를 이동 무시 목록에 잠시 넣기 — base의 겹침까지 거르고, 캐릭터에 붙은 Actor·캐릭터를 base로 둔 Pawn은 무시하지 못함)를 지운다. 35.13절 5는 컴포넌트 세션에 알린다.
- UE `MOVECOMP_CheckBlockingRootActorInIgnoreList`(`PC:3222` — `bBasedMovementIgnorePhysicsBase`일 때만)는 35.13절 3에서 `bBasedMovementIgnorePhysicsBase`를 들이지 않아 두지 않는다.

### 11.4.2 `ComponentOverlapComponent`

UE `ComponentOverlapComponent(PrimComp, Pos, Rot, Params)`(`PC:3826–3890`, skeletal `SMP:3058–3080`, `BI:4291–4324` `OverlapTestForBodiesImpl`): 다른 컴포넌트(`PrimComp`)의 형상을 주어진 자세에 놓아 이 컴포넌트 충돌과 겹치는지다. 다른 컴포넌트의 지금 자세는 무시한다.

- World `PrimitiveComponent::ComponentOverlapComponent(ObjectHandle other, const Vec3d& location, const Quatd& rotation)`(UE 이름, 가상 아님 — skeletal 차이는 `QueryBodies`로 가른다. UE `Params`는 TraceTag만 쓰여 받지 않는다). const가 아닌 것은 UE와 같다(상태는 바꾸지 않는다).
- 놓는 쪽(`other`): 그 컴포넌트의 부분(11.2.2절 1 — weld 자식이면 weld body의 자기 부분)의 볼록 원소만 쓴다(UE `IsConvex` 아니면 건너뜀 — `IsConvexGeometryKind` 양성 목록이라 삼각형 메시와 뒤에 들어올 heightfield가 빠진다). 원소는 부분 컴포넌트 공간 transform 그대로 (location, rotation)에 놓는다(weld 자식은 자기 부분이 자기 컴포넌트 자세에 놓인다고 보고 weld 상대 transform을 되돌린다). 그 컴포넌트가 skeletal 종류(`UsesBoneBodies` — per-poly여서 뼈 body가 없어도)거나 여러 body(`QueryBodies` 참)면 Warning `ComponentOverlapUnsupported`와 거짓이다(UE `ComponentOverlapMulti … Does not support skeletalmesh` Warning — 종류만 본다, `PC:3829–3833`). body가 없으면 거짓이다.
- UE와 다른 점(놓는 쪽 범위): UE `OverlapTestForBodiesImpl`(`BI:4291–4320`)은 놓는 body의 physics actor 형상 전부를 `FTransform(Rot, Pos)`(actor 자세)에 놓는다 — weld 루트를 놓으면 weld 자식 형상도 함께 놓이고, weld 자식을 놓으면 자식 actor가 이미 풀려(`BI:2018`) `IsValidBodyInstance` ensure 뒤 Pos를 무시하는 physics object 경로(`PC:3860–3889`)로 간다. Rocks는 두 경우 모두 그 컴포넌트 자기 부분만 자기 컴포넌트 자세로 놓는다(11.2.5절 1·7.1.22절과 같은 결정 — 컴포넌트 이름으로 묻는 질의가 다른 컴포넌트 형상을 쓰지 않게).
- 받는 쪽(this): 자기 부분(11.2.2절 1), `QueryBodies`면 뼈 body마다의 루트 부분이고 하나라도 겹치면 참이다(UE skeletal `OverlapTestForBodies(…, Bodies)`). 받는 쪽 원소는 단순 역할만 본다(UE `Overlap_Geom` bTraceComplex 거짓 — `OverlapComponent`와 같다, 11.2.2절 3). 응답·채널·무시 목록은 보지 않는다.
- 장면(World `PhysicsScene`): `Result<bool> OverlapBodyWithBody(PhysicsBodyHandle placed, ObjectHandle placedPart, const Vec3d& location, const Quatd& rotation, PhysicsBodyHandle target, ObjectHandle targetPart)`. 오류: 없는 handle·옛 세대·없는 부분(StaleHandle), 비유한 값·0 회전(InvalidArgument). 같은 body·부분끼리도 잰다(UE도 막지 않는다).
- 컴포넌트 쪽 오류 처리는 11.2.1절과 같다: StaleHandle이면 Error와 거짓, InvalidArgument면 로그 없이 거짓. `other`가 null·Primitive가 아님·옛 handle이면 거짓이다(로그 없음 — UE null 대상은 `PrimComp->` 역참조로 죽는다. Rocks는 호출 입력이라 거짓).
- UE 이동의 끝 겹침 재사용(`PrimitiveComponent.h:3491` `bEnableFastOverlapCheck`)은 쓰지 않는다(7.1.11절 — 늘 전체 갱신). `ComponentOverlapComponentWithResult`(하위 겹침 목록)는 쓰는 곳이 생길 때 더한다.

### 11.4.3 이동 저장소 재사용

7.1.10절 한계: `MoveComponent` sweep이 이동마다 hit 배열과 지나친 겹침 배열을 할당한다. UE는 `TInlineAllocator` 스택 배열(hit 4·겹침 3)로 대부분 할당이 없다. Rocks `InlineArray`는 넘치면 실패라 같은 일을 못 하므로, 컴포넌트가 이동 저장소 둘(hit·겹침)을 갖고 이동이 빌려 쓴다.

- 빌리기: 이동이 시작할 때 컴포넌트 저장소를 지역으로 옮겨 오고(컴포넌트 쪽은 빈 배열), 끝나면 비운 뒤 컴포넌트 쪽이 비어 있으면 되돌린다. 이동 중 알림(지나친 겹침 시작 — `UpdateOverlapsWith`)이 같은 컴포넌트를 다시 옮기면 안쪽 이동은 빈 저장소를 받아 따로 할당하므로 바깥 목록과 섞이지 않는다. 되돌릴 때 컴포넌트 쪽이 이미 차 있으면(안쪽 이동이 먼저 돌려놓음) 용량이 큰 쪽을 남긴다.
- 상한: 되돌리는 배열 용량이 `MoveScratchRetainLimit`(hit·겹침 각 16)을 넘으면 놓는다(드문 큰 이동이 메모리를 계속 쥐지 않게 — `HitResult`가 약 250 byte라 16이면 저장소 둘이 컴포넌트마다 약 8 KB다. 64는 약 30 KB였다 — PH12c 리뷰).
- 할당 실패 규칙은 그대로다(7.1.10·7.1.11절 — hit 수집 실패는 이동 오류, 겹침 후보 실패는 끝 갱신이 다시 찾음).
- 컴포넌트 파괴(`OnDestroy` — 겹침을 끝낸 뒤)는 저장소를 놓는다. 진행 중 이동이 끝에 되돌린 몫은 객체와 함께 풀린다.
- 구현: `PrimitiveComponent`의 `moveHits_`·`moveOverlaps_`(실행 상태)와 `PrimitiveComponent.cpp` 익명 `MoveScratchLease`(만들 때 옮겨 오고 소멸 때 되돌림 — 이동의 모든 반환 경로). hit 저장소는 sweep 질의 블록 안에서만 빌린다(알림 전에 돌려준다).

### 11.4.4 시험

`Physics/Tests/PhysicsMoveIgnoreBasesTests.cpp`(`PhysicsMove_` 접두 — 공개 API):

1. `ignoreBases`: 이동 컴포넌트 소유 Actor가 hit Actor에 붙었으면(root 부착 — 조상 사슬 둘째 단계 포함) 그 막는 hit를 지나가고, 반대(hit Actor가 이동 Actor에 붙음)도 지나간다. 관계 없는 Actor는 막는다. `ignoreBases` 거짓이면 붙은 Actor도 막는다(`IgnoreBasesSkipsBaseRelatedBlocks`). base Actor의 겹침(Overlap 응답)은 그대로 시작·끝 알림이 한 번씩 난다(`IgnoreBasesKeepsBaseOverlaps`).
2. `IsAttachedTo`·`IsBasedOnActor`: 조상 둘째 단계, 반대 방향·자기 자신·root 없음·상대 root 없음·null은 거짓, SceneComponent 사슬(`IsAttachedToWalksRootChain`).
3. `ComponentOverlapComponent`: 다른 컴포넌트를 다른 자리에 놓아 겹침·안 겹침(지금 자세 무시), 받는 쪽·놓는 쪽 바꿈, 놓는 쪽 회전(긴 막대), null·Primitive 아님·비유한 자리·0 회전 거짓(`ComponentOverlapComponentPlacesOther`), weld 자식을 놓는 쪽·받는 쪽으로(자기 원소만 — `ComponentOverlapComponentWeldParts`). per-poly skeletal을 놓는 쪽으로 두면 Warning과 거짓(`SkeletalMeshPerPolyPhysicsTests.cpp`).
4. 이동 저장소: 지나친 겹침 시작 알림이 같은 컴포넌트를 다시 sweep 이동해도 두 이동의 겹침 알림이 각각 한 번씩이고, 같은 trigger를 되풀이해 지나가면 지날 때마다 한 번씩이다(`ScratchReuseKeepsMovesApart`).

장면 `OverlapBodyWithBody`는 `Physics/Tests/PhysicsComponentQueryTests.cpp`의 `PhysicsComponentQuery_OverlapBodyWithBody`다: 닿음·틈, 받는 쪽 complex 전용 원소 무시, 같은 body, weld 부분(놓는 쪽은 부분 컴포넌트 공간 그대로 — 다른 부분이 따라오지 않음, 받는 쪽은 그 부분 원소만), 놓는 쪽 삼각형 메시 원소 건너뜀(실행 중 메시 형상을 만드는 구성만), 오류(옛 handle 양쪽·없는 부분 양쪽 StaleHandle, 비유한 값·0 회전 InvalidArgument).

skeletal(뼈 body마다 받는 쪽·놓는 쪽 Warning `ComponentOverlapUnsupported`)은 `WorldIntegration/Tests/SkeletalMeshComponentQueryTests.cpp`의 `SkeletalQuery_ComponentOverlapComponentPerBody`다.

캐릭터 base 따라가기는 `Gameplay/Tests/CharacterMovementBaseTests.cpp`의 `CharacterMovement_BaseFollowIgnoresAttachedActor`다: capsule에 붙인 상자가 바닥 이동 방향으로 틈 0.5 cm 앞에 있어도 바닥을 그대로 따라간다(35.13절 5 흉내는 여기서 막혔다). Pawn `IsBasedOnActor`(이동 base Actor면 참)·붙은 Actor의 `IsBasedOnActor(캐릭터)`·Character `MovementBaseComponent`도 본다. base의 겹침 알림 유지는 위 1의 Physics 시험이 본다(캐릭터는 base와 함께 움직여 지나치는 겹침을 만들기 어렵다). 기존 `CharacterMovement_FollowsMovingPlatform`·`JumpFromPlatformImpartsVelocity`가 그대로 통과해야 한다.

AttachChainBroken Error(사슬 중간 조상을 빌리지 못함)는 World 장부가 어긋나야 나서 공개 API로 만들 수 없어 시험하지 않는다.
