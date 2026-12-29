# 물리 모듈 — 4. 장면 질의

[목차](README.ko.md)

UE `UWorld`의 trace·sweep·overlap(`E/Classes/Engine/World.h:2128–2499`, 구현 `E/Private/Collision/WorldCollision.cpp`)과 같은 의미를 Rocks 이름으로 둔다. 게임플레이 형상 질의는 Jolt scene query다(계획 개정 1.13 — 비충돌 2D 해시는 쓰지 않는다).

## 4.1 함수

World 모듈의 자유 함수(`World/Physics/WorldCollision.h`)다. 장면이 없으면 hit 없음(false·빈 결과)을 돌려준다.

| Rocks | UE(같은 의미) | 결과 |
|---|---|---|
| `LineTraceTest(world, start, end, filter, params)` | `LineTraceTestBy{Channel,ObjectType,Profile}` | bool: 막는 hit가 있는지 |
| `LineTraceFirst(world, start, end, filter, params, HitResult&)` | `LineTraceSingleBy…` | 첫 막는 hit |
| `TryLineTraceFirst(world, start, end, filter, params, HitResult&)` | 없음(Rocks — Plume PUR18) | `Result<bool>`: `LineTraceFirst`와 같은 값이고, 장면 질의 실패(`OutOfMemory`)만 오류로 돌려준다(hit는 빈 hit). `LineTraceFirst`는 이 함수의 오류를 hit 없음으로 바꾼 감싸기다 |
| `LineTraceAll(world, start, end, filter, params, Array<HitResult>&)` | `LineTraceMultiBy…` | 겹침 hit들 + 첫 막는 hit(4.5절) |
| `ShapeTraceTest/First/All(world, start, end, rotation, shape, filter, params, …)` | `SweepTestBy…`·`SweepSingleBy…`·`SweepMultiBy…` | 같다 |
| `OverlapBlocking(world, position, rotation, shape, filter, params)` | `OverlapBlockingTestBy{Channel,Profile}` | bool: 막는 겹침이 있는지 |
| `OverlapAny(…)` | `OverlapAnyTestBy…` | bool: 겹침이든 막음이든 하나라도 |
| `OverlapAll(…, Array<OverlapResult>&)` | `OverlapMultiBy…` | 전부 |
| `ComponentTraceAll(world, component, start, end, rotation, params, …)` | `ComponentSweepMulti` | 컴포넌트 자기 형상으로 sweep(5.1절이 쓴다) |
| `ComponentOverlapAll(world, component, position, rotation, params, …)` | `ComponentOverlapMulti` | 컴포넌트 자기 형상으로 overlap(5.3절이 쓴다) |

- **필터 종류를 인자로 합쳤다**(PMD8). UE는 `ByChannel`·`ByObjectType`·`ByProfile` 세 벌(27개 함수)이다. Rocks는 `QueryFilter` 하나가 세 종류를 담는다(4.2절). 동작은 UE 세 벌과 같다.
- 형상 크기가 거의 0이면 shape trace는 line trace로 바꾼다(UE `WorldCollision.cpp:151–155`).
- 비동기 질의(UE `AsyncLineTrace…` — 결과를 다음 프레임에)는 들이지 않는다. 필요해지면 PhysicsResults 다음 자리에서 일괄 처리하는 방식으로 더한다.

## 4.2 필터와 인자

```cpp
// QueryFilter (World 모듈)
struct QueryFilter {
    enum class Kind : uint8 { Channel, ObjectTypes, Profile };
    Kind kind = Kind::Channel;
    CollisionChannel channel = CollisionChannel::Visibility;   // Channel
    CollisionResponses responses{CollisionResponse::Block};     // Channel — UE FCollisionResponseParams 기본 Block
    uint64 objectTypes = 0;                                     // ObjectTypes — 채널 번호 bit(64칸, UE ObjectTypesToQuery64)
    StringView profile;                                         // Profile — 표에서 채널·응답을 꺼낸다
};
```

- `ObjectTypes` 도우미: `AllObjects`·`AllStaticObjects`·`AllDynamicObjects`(UE `CollisionQueryParams.h:458–463`·`528–545`). UE `FCollisionQueryFlag`는 AllObjects를 모든 bit로 시작해(`:359–362`) trace 채널(Visibility·Camera·trace 사용자 채널)만 뺀다(`E/Private/Collision/CollisionProfile.cpp` `RemoveFromAllObjectsQueryFlag`). 그래서 이름 없는 사용자 채널도 AllObjects에 든다. 정적 묶음은 WorldStatic과 `staticObject` 사용자 채널(profile 표 `IsStaticObjectChannel`), AllDynamic = AllObjects − 정적 묶음이다.
- 빈 `ObjectTypes`(0)는 UE처럼 채널 0(WorldStatic)·모두 Block의 Channel 질의다(UE `FCollisionObjectQueryParams::IsValid` 거짓 → `DefaultCollisionChannel` — `E/Private/PhysicsEngine/PhysicsInterfaceUtils.cpp:17`, `E/Private/Collision/WorldCollision.cpp:55`).
- `Profile`: 표에서 그 profile의 object type을 채널로, 응답 묶음을 응답으로 써서 `Channel` 질의를 한다(UE `WorldCollision.cpp:286–293`). 표에 없으면 경고 후 `WorldStatic` + 기본 응답(UE `World.cpp:2052–2063`).

`QueryParams`(UE `FCollisionQueryParams` — `CollisionQueryParams.h:42–126`, 기본값 `:210–228`):

| 필드 | 기본값 | 뜻 |
|---|---|---|
| `traceTag`·`ownerTag` | 빈 | 디버그 표시·통계용 이름 |
| `traceComplex` | 거짓 | 참이면 complex(삼각형) 형상과 판정 |
| `findInitialOverlaps` | 참 | shape trace 시작점 겹침을 hit로 돌려준다 |
| `returnFaceIndex` | 거짓 | 삼각형 형상 hit의 삼각형 번호를 채운다 |
| `returnPhysicalMaterial` | 거짓 | hit의 물리 재질·표면 종류(7.1.32절 PH7b3 — 삼각형이면 슬롯 재질) |
| `ignoreBlocks`·`ignoreTouches` | 거짓 | 막음·겹침 hit를 버린다 |
| `overlapPerBody` | 거짓 | Rocks 선택. 참이면 overlap이 articulated body를 컴포넌트마다 합치지 않고 body마다 낸다(UE `FOverlapKey` 단위 — 9.8절, ClothSimulation 13.4.9절). `item`은 그대로 multiBodyOverlap일 때만 body 번호다 |
| `mobility` | Any | Static·Dynamic 하나만 질의(UE `MobilityType`) |
| `ignoreComponents`·`ignoreActors` | 빈 | 무시할 컴포넌트·Actor(약한 참조 → body handle 집합으로 바꿔 Jolt BodyFilter) |

- UE의 기본 인자 `DefaultQueryParam`은 `bTraceComplex = true`로 만들어진다(`WorldCollision.cpp:50`). struct 기본값(거짓)과 다르다. Rocks는 함수 기본 인자도 struct 기본값(거짓)을 쓴다(PMD9 — 같은 이름의 두 기본값이 다른 것은 함정이다). 차이는 대응표에 적는다.
- `traceIntoSubComponents`·`replaceHitWithSubComponents`·`ignoreMask`(UE)는 sub-component(instanced·skeletal) 단계에서 더한다.

## 4.3 질의 형상

`CollisionShape`(Collision 모듈, UE `FCollisionShape` — `PC/Public/CollisionShape.h:10–110`):

| 종류 | 값(cm) | 비고 |
|---|---|---|
| `Line` | — | 기본 |
| `Box` | 반폭 x·y·z | |
| `Sphere` | 반경 | |
| `Capsule` | 반경, 반높이(**반구 포함**) | UE와 같은 의미. extent로 만들면 반경 = max(x, y), 반높이 = z |
| `Cylinder` | 반경, 반높이 | Rocks 추가(CY2 — convex radius 0) |

## 4.4 필터 판정

UE와 같은 규칙이다(`CH/Private/Chaos/CollisionFilterData.cpp:434–513`, `E/Private/PhysicsEngine/CollisionQueryFilterCallback.cpp:146–223`).

1. 무시 목록(`ignoreComponents`·`ignoreActors`)·mobility·질의 가능 여부(실효 충돌 켬에 query가 있는지 — CollisionData 2.2절)를 먼저 본다.
2. **Channel 질의**: 질의 쪽 판정 = body의 응답 묶음에서 질의 채널의 응답, body 쪽 판정 = 질의 응답 묶음에서 body object type의 응답. 결과 = 둘 중 작은 것(Ignore < Overlap < Block).
3. **ObjectTypes 질의**: body object type bit가 질의 집합에 있으면 Block, 아니면 Ignore. `All` 질의는 모든 결과를 겹침으로 모은 뒤 Block으로 보고한다(UE `CollisionConversions.cpp:363–365` — ObjectTypes hit의 `blockingHit`은 참).
4. `ignoreTouches`·`ignoreBlocks`를 적용한다. overlap 질의는 Block도 겹침으로 모은다(최종 `blockingHit`으로 구분).
5. shape trace의 시작점 겹침(막음)은 계속 진행하는 겹침으로 두었다가 막는 시작 겹침으로 보고한다. `findInitialOverlaps`가 거짓이면 버린다(UE `QF:203–223`).

- Jolt 구현은 6.2–6.3절(층 bit와 쌍 필터, 질의용 `ObjectLayerFilter`·`BodyFilter`·`ShapeFilter`).

## 4.5 결과

`HitResult`(UE `FHitResult` — `E/Classes/Engine/HitResult.h`):

| 필드 | 뜻 |
|---|---|
| `time` | 0–1 비율(시작 → 끝). sweep 이동은 pullback 때문에 조금 작다(5.1절) |
| `distance` | 시작점에서 `location`까지 거리(cm). 시작 겹침이면 0 |
| `location` | 형상 중심이 닿은 위치 = 시작 + time·(끝 − 시작) |
| `impactPoint` | 실제 접촉점. 시작 겹침이면 shape trace는 MTD 접촉점(UE `ConvertOverlappedShapeToImpactHit`), line trace는 시작점 |
| `normal` | 쓸고 간 형상 쪽 법선(line은 `impactNormal`과 같다) |
| `impactNormal` | 맞은 표면 법선(바깥 방향, 어댑터 경계 5절). 구·캡슐 sweep은 고른 면의 법선이다(4.5.1절) |
| `traceStart`·`traceEnd` | 시작·시도한 끝 |
| `penetrationDepth` | 시작 겹침의 MTD 깊이(cm). `normal` 방향으로 잰 값이다. 다만 heightfield는 `normal`이 표면 법선이라 그 방향으로 잰 깊이와 다를 수 있다(4.5.2절). MTD를 못 구하면 법선 +Z·깊이 0(UE `CollisionConversions.cpp:617–628`) |
| `blockingHit`·`startPenetrating` | 막음 여부·시작 겹침 여부. `IsValidBlockingHit` = 막음 && !시작 겹침 |
| `faceIndex` | 맞은 삼각형의 번호(`returnFaceIndex`일 때만). 삼각형 메시는 원소의 삼각형 번호이고, 형상을 만들며 퇴화·중복 삼각형이 빠지거나 메시가 나뉘어도 바뀌지 않는다(Jolt 삼각형마다 원래 번호를 싣는다 — 삼각형마다 4 byte, UE face remap 테이블과 같은 몫). heightfield는 칸 번호 × 2 + 칸 안 삼각형이다(UE와 같다). 다른 형상은 −1 |
| `body`·`triangleWeights` | 맞은 body와 맞은 점의 삼각형 안 자리다. 자리는 `returnFaceIndex`이고 메시에 UV가 있을 때만 채운다. `FindCollisionUv`가 읽는다([14.11절](14-MaterialMasks.ko.md)) |
| `component`·`actor` | 맞은 컴포넌트·Actor(약한 참조). weld 자식은 원래 자식 컴포넌트 |
| `item`·`myItem` | 번호 body(뼈 body 9.4절·인스턴스 body 13.2절)면 그 `bodyIndex`(UE `Item` — physics asset body 번호·인스턴스 번호), 아니면 −1 |
| `boneName`·`myBoneName` | 뼈 body의 뼈 이름(인스턴스 body·컴포넌트 body는 None) |
| `physicalMaterial` | 맞은 표면의 물리 재질(7.1.32절 PH7b3) |

`OverlapResult`: `component`·`actor`·`item`·`blockingHit`(UE `OverlapResult.h`), `body`(결과를 만든 장면 body — UE `PhysicsObject`. weld 부분이면 뿌리 body, 합친 결과는 처음 나온 body — 장면 질의 하나 안에서는 가장 낮은 handle, `ComponentOverlapAll` body별 합치기는 질의 body 차례로 처음 나온 것 — 2026-12-17 천 환경 충돌 CX7c2b2, ClothSimulation 13.4.9절).

- **정렬**(`All`): `time` 오름차순, 같은 `time`이면 겹침이 막음보다 앞. 막는 hit가 있으면 가장 가까운 것 하나만 끝에 둔다(그 뒤 겹침은 버린다 — UE `World.h:2199–2201`, `CollisionConversions.cpp:526–527`·`929–939`). shape trace는 시작 겹침을 먼저 넣는다(UE `World.h:2313`).
- 같은 time의 순서가 Jolt 결과 순서에 기대지 않도록, 같은 time·같은 막음 여부 안에서는 body handle 순으로 정렬한다(UE에 없는 결정성 규칙 — PMD10).

### 4.5.1 sweep이 고르는 면

형상이 모서리나 꼭짓점에 닿으면 접촉점에 여러 면이 모인다. 어느 면을 맞은 면으로 볼지는 UE `ConvertTraceResults`(`CollisionConversions.cpp:492–545`)와 `FindGeomOpposingNormal`(`:115–140`)을 따른다. 시작 겹침이 아닌 sweep hit에만 적용하고, 시작 겹침의 법선은 4.5.2절과 4.5.3절이 정한다(7.1.8절).

| 맞은 원소 | 후보 | 고른 면이 정하는 값 |
|---|---|---|
| 삼각형 메시·heightfield | 접촉점에서 1 cm 안에 있는 같은 원소의 삼각형 | `faceIndex`·`triangleWeights`·물리 재질(슬롯·마스크). 구·캡슐 질의는 `impactNormal`도 |
| 볼록 | 접촉점에서 평면까지 거리가 1 cm(큰 hull은 가장 긴 변의 1만분의 1) 안인 면 | 구·캡슐 질의의 `impactNormal` |
| 상자 | `normal` 성분이 있는 면 | 구·캡슐 질의의 `impactNormal` |
| 구·캡슐·원기둥 | 없음 | `impactNormal`은 `normal` 그대로 |

- 후보 가운데 바깥 법선이 sweep 방향에 가장 맞서는(내적이 가장 작은) 면을 고른다. 그래서 캐릭터 캡슐이 계단 모서리에 위에서 닿으면 윗면이 맞은 면이다.
- 상자·볼록·원기둥 질의의 `impactNormal`은 `normal` 그대로다. 삼각형을 고르는 것은 모든 질의 형상이 같다.
- 볼록에서 후보 면이 없으면 `normal` 그대로다(UE도 원래 법선을 돌려준다).
- line trace는 맞은 면이 하나라 바뀌지 않는다.

UE와 다른 점:

- 맞서는 정도가 같으면(내적 차이 1e-4 이내 — 한 평면을 이루는 삼각형들) 접촉점에 가까운 삼각형을 고르고, 맞은 삼각형을 가장 먼저 본다. UE는 BVH 순서에서 먼저 나온 것이라 접촉점이 밖에 있는 이웃 삼각형을 줄 수 있다. 그러면 접촉점의 UV가 틀린다.
- 뒷면도 맞는 원소(양면 메시·heightfield)를 뒤에서 맞히면 sweep을 마주 보게 뒤집은 법선으로 견주고 그 법선을 준다(line trace와 같다 — 7.1.29절 PH6d2). 앞면이 sweep에 맞서는 후보가 하나도 없을 때만 뒤집는다. 하나라도 있으면 그 가운데서만 고르므로 UE와 같다. 함께 견주면 능선에 비스듬히 내려앉는 sweep이 반대편 비탈의 땅속 법선을 고른다. UE는 뒤집지 않아, 뒤에서 닿으면 가장 덜 맞서는 면을 고르고 법선이 sweep과 같은 쪽을 본다.
- `triangleWeights`와 마스크의 자리는 고른 삼각형 위에서 접촉점에 가장 가까운 점이다. 접촉점이 고른 삼각형을 1 cm까지 벗어날 수 있어서다. UE는 삼각형 밖으로 외삽한다.
- 볼록의 1 cm는 배율을 적용한 뒤의 거리다. UE는 배율의 최댓값을 곱하므로 크게 늘린 hull에서 접촉점에서 먼 면까지 후보가 된다(원본 주석도 어림이라고 적었다).

구현은 `JoltSweepFace`다. 삼각형 후보는 접촉점에 놓은 반경 1 cm 구를 맞은 body와 충돌시켜 모은다. 장면 질의와 컴포넌트 대상 질의(11.2.3절)가 `MakeShapeHit`를 함께 쓰므로 같은 규칙이다. 구·캡슐 질의가 아니고 `returnFaceIndex`·`returnPhysicalMaterial`도 꺼져 있으면 찾지 않는다.

### 4.5.2 메시·heightfield의 접촉 법선

형상 질의의 `normal`은 두 형상의 접촉 법선 그대로다. UE는 삼각형마다 GJK가 준 법선을 쓴다(`TriangleMeshImplicitObject.cpp:1476–1512`, `HeightField.cpp:342–366`).

Jolt 기본 설정(`EActiveEdgeMode::CollideOnlyWithActive`)은 꺾인 각이 5도보다 작은 모서리, 오목한 모서리(각도와 상관없다), 평평한 면에서 접촉 법선을 삼각형 법선으로 바꾼다. 이때 sweep 방향으로 뒷면인 삼각형이면 법선을 뒤집는다(`CastConvexVsTriangles.cpp`, `CastSphereVsTriangles.cpp`). 뒷면도 맞는 양면 메시와 heightfield에서 두 가지가 틀렸다. Jolt만 쓰는 작은 프로그램으로 재현했다.

- 4도 꺾인 능선에 비스듬히 내려앉은 구의 `normal`이 땅속을 봤다(삼각형 차례에 따라 204번 가운데 16번 또는 188번).
- 바닥에 살짝 파묻힌 형상이 위로 떠날 때 법선이 아래를 봤다. 1 mm까지는 시작 겹침이 아니라 `time` 0의 막는 hit가 되어 떠나는 이동이 막히고, 그보다 깊으면 깊이 0인 겹침이 되었다(7.1.8절의 뒤집힌 축 규칙).

그래서 형상 질의는 모두 `CollideWithAll`로 한다. 설정은 `JoltQuerySettings.h` 한곳에 있고 장면 질의·컴포넌트 대상 질의·`ComputePenetration`이 함께 쓴다. 시뮬레이션 접촉의 활성 모서리(`PhysicsSettings::mCheckActiveEdges`)는 바꾸지 않는다.

heightfield의 시작 겹침은 `normal`과 `impactNormal`이 맞은 삼각형의 앞면 법선이고, 깊이는 MTD 그대로다(UE `HeightField.cpp:368–390`). 중심이 표면 아래로 내려간 형상을 땅속으로 밀지 않는다. 메시는 UE처럼 MTD 방향 그대로다.

### 4.5.3 시작한 자리에서 닿은 면

`time` 0의 hit는 Jolt 결과를 그대로 쓰면 틀리는 경우가 셋 있다. 모두 Jolt만 쓰는 작은 프로그램으로 확인했다.

**중심이 삼각형 평면 위.** 구·상자·캡슐·원기둥은 중심에 대해 점대칭이라, 중심이 평면 위(0.01 cm 안)에 있으면 어느 쪽으로 밀어도 깊이가 같다. Jolt는 구에는 접촉과 상관없는 고정된 축을, 다른 형상에는 두 방향 가운데 아무 쪽이나 준다. 이때는 삼각형의 앞면 쪽으로 민다. pivot이 바닥 높이에 있는 물체를 땅속으로 밀지 않는다. `ComputePenetration`도 같다.

**닿기만 한 접촉.** 면이 서로 맞닿은 채(간격 0–0.01 cm) 시작한 sweep은 Jolt가 접촉 법선 대신 sweep을 마주 보는 방향을 준다. 그대로 쓰면 바닥에 놓인 상자를 들어 올리는 이동도 막힌다. 볼록·메시·heightfield가 모두 같다. 깊이가 0.02 cm보다 얕고 축이 sweep 방향과 나란하면, 1 mm 여유를 둔 제자리 충돌(`mMaxSeparationDistance`)로 그 하위 형상의 축과 깊이를 다시 구한다. 충돌은 body마다 한 번이다. 촘촘한 메시에 놓인 상자는 닿은 삼각형이 수천 개라, hit마다 충돌시키면 그 제곱이 든다.

간격이 0보다 크고 떠나거나 나란히 가는 이동이면 hit가 없을 수도 있다. 경계 상자가 닿지 않으면 접촉을 세지 않기 때문이다. 있으면 법선은 위와 같다. 남은 한계도 하나 있다. 상자의 면과 메시가 정확히 한 평면이고 이동도 정확히 그 평면을 따라가면, Jolt의 형상 cast(GJK)가 아직 닿지 않은 앞쪽 삼각형에 옆을 보는 hit를 내기도 한다. 이때는 시작한 자리의 접촉이 언제나 먼저 나온다. 이동이 1e-5 m라도 비스듬하면 생기지 않아 따로 거르지 않는다.

**이웃 삼각형이 이미 말한 모서리 접촉(`All`).** 삼각형마다 따로 판정하므로, 바닥에 파묻힌 상자가 이음매를 조금 넘으면 넘어간 삼각형은 옆으로 미는 짧은 길을 답한다. `MoveComponent`는 이동에 가장 맞서는 시작 겹침을 고르므로(5.1절) 평평한 바닥에서 벽 같은 법선이 나온다. 파묻힌 채 비스듬히 떠날 때는 앞에 있는 이음매가 이동을 막는다. 다음을 모두 만족하는 hit를 버린다.

1. 삼각형의 변이나 꼭짓점으로 닿았다(법선이 자기 면 법선과 나란하지 않다).
2. 접촉점을 지나는 같은 원소의 다른 삼각형에 먼저 닿았다. 먼저는 `time`이 이른 것, 같으면 깊은 것이다.
3. 그 삼각형이 접촉점에서 이어진다. 꺾인 각이 5도보다 작거나, 2번 삼각형의 평면에서 이미 지나온 높이까지만 솟거나(바닥 높이까지만 올라오는 홈), 접촉점에서 형상 쪽으로 솟지 않는 내리막이다. 솟는지는 접촉점에서 삼각형 안쪽으로 가는 가장 가파른 방향으로 본다. 먼 꼭짓점의 기울기만 보면 낮고 넓은 턱을 놓친다. 2번 삼각형이 변으로 닿았으면 형상이 어느 쪽에 있는지 알 수 없어 꺾인 각만 본다. 형상 쪽은 앞의 두 규칙과 4.5.2절로 바로잡은 방향으로 정한다. Jolt의 축을 그대로 쓰면 지형 아래로 내려간 구에서 오르막이 내리막으로 보인다.

벽과 5도 이상인 오르막은 3번에 걸려 남는다. 2번의 삼각형도 버린 hit이면, 그것을 대신해 남은 삼각형과 견준다. 이웃끼리만 견주면 4도씩 꺾이며 솟는 비탈이 통째로 버려진다. 지나온 높이는 버린 이웃들을 이어 오며 닿은 접촉점 가운데 가장 높은 것이다(처음은 0). 완만한 언덕의 꼭대기를 지났으면 그 너머 내리막을 가르는 대각선은 더 깊이 겹치게 하지 않으므로 버린다. 이웃 삼각형의 꼭대기로 재면 안 된다. 꼭대기가 형상에서 먼 옆에 있을 수 있어, 긴 삼각형들이 조금씩 가팔라지는 비탈을 놓친다. 같은 부분의 시작 겹침은 깊은 것이 앞에 온다.

파묻힌 바닥에서 5도보다 완만하게 솟는 면은 바닥과 한 면으로 보고 버린다. 남기면 완만하게 굽은 바닥에서 걸음마다 옆을 보는 법선에 막힌다. 지나간 만큼 깊어진 겹침은 다음 이동의 시작 겹침이 되고, 그 법선은 비탈의 것이다. 한 번의 긴 이동에는 한계가 있다. 4도 비탈을 600 cm 지나면 42 cm 깊어져, 그보다 낮은 형상은 겹침도 없이 땅속에 남는다. UE도 같다.

UE와 다른 점: UE는 메시 하나에서 가장 깊은 시작 겹침 하나만 준다(`TriangleMeshImplicitObject.cpp` `VisitSweep`의 `ScaledTime < OutTime`). 그래서 이음매 문제가 없지만, 바닥에 파묻힌 채 바닥을 떠나며 벽 쪽으로 가면 그 이동은 같은 메시의 벽을 지나간다. Rocks는 벽의 hit를 남긴다.

구현은 `JoltStartPush`(면과 축)와 `JoltPhysicsSceneStartContacts.cpp`(hit 목록)다. 수집기는 버려질 수 있는 삼각형 hit(시작한 자리, 모서리 접촉)로는 sweep을 자르지 않는다. 자르면 그 뒤의 벽을 잃는다.

## 4.6 단위·좌표

- 입력·결과는 Rocks 월드 좌표(double cm)다. 어댑터가 지역 원점·cm → m·축 사상을 적용하고(어댑터 경계 2·3·6절), `distance`는 비율 × Rocks 길이로 계산한다(어댑터 경계 5절 — m에서 다시 계산하지 않는다).
- Jolt ray의 방향 벡터 길이가 최대 거리다(J13). shape cast는 `RShapeCast::sFromWorldTransform`(시작 transform, 이동 벡터)이다.
- 시작점이 볼록 형상 안인 line trace는 `mTreatConvexAsSolid` 참으로 fraction 0 hit → `startPenetrating`(어댑터 경계 5절).

## 4.7 UE와 다른 점

| 항목 | UE | Rocks | 이유 |
|---|---|---|---|
| 함수 수 | 필터 종류마다 따로(27개) | `QueryFilter` 인자(9개) | PMD8 — 의미는 같다 |
| `traceComplex` 기본 | 함수 기본 인자 참, struct 기본 거짓 | 둘 다 거짓 | PMD9 |
| 같은 time hit 순서 | 정렬 기준 밖(결과 순서에 따름) | body handle 순 | PMD10 — 결정성 |

## 4.8 나중

- 비동기 질의, 질의 통계·디버그 그리기(`traceTag` — 디버그 그리기 CR23 뒤), sub-component 질의(instanced 메시·skeletal), physical material 반환.
