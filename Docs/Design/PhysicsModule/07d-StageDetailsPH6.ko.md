# 물리 모듈 — 7.1 단계별 구현 세부(PH6)

[목차](README.ko.md) · [7. 단계·시험·결정](07-StagesDecisions.ko.md) · [PH5](07c-StageDetailsPH5.ko.md)

7장 단계 표(7.1절)의 PH6 하위 단계 구현 세부다. 절 번호는 7장 그대로다.

### 7.1.20 PH6 하위 단계(2026-11-28)

PH6은 열로 나눈다(크기 — "순서대로", PH6b는 셋, PH6c는 넷 — 2026-11-29). 각 하위 단계는 설계 갱신 → 구현 → 리뷰어 1명 → 커밋이다. 메시 로드 시스템(엔진 런타임 30.6절 — `StaticMeshComponent`가 메시 lease를 얻는 곳)이 아직 없으므로 메시에 기대지 않는 PH6a·PH6b를 먼저 한다.

| 하위 단계 | 내용 | 선행 |
|---|---|---|
| PH6a | 여러 형상 body(7.1.21절): World 형상 값을 원소 목록으로, 원소 종류 구·상자·캡슐·테이퍼드 캡슐, 원소 transform·`collisionEnabled`·`contributeToMass`, 원소별 UE scale 굽기, Jolt compound, 원소 충돌 켬 필터(질의·시뮬레이션·probe), `HitResult::elementIndex`, 컴포넌트 sweep 원소별(UE `ComponentSweepMulti`), `IsZeroExtent` 가상, 관성 주값, PA13 | PH5 |
| PH6b1 | weld 장면 쪽(7.1.22절): `WeldBody`·`UnweldBody`, body 부분(part) 표, 부분 원소를 루트 공간으로 굽기, 잎 user data의 부분 번호, 질의 hit·접촉 hit의 원래 컴포넌트, 부분별 무시 목록, 컴포넌트 sweep 제외 Actor(모든 부분), 부분별 overlap(UE `IsShapeBoundToBody`), 질량 다시 계산 | PH6a |
| PH6b2 | weld 컴포넌트 쪽(2.8절): `autoWeld` 상태 생성, 부착 규칙 `weldSimulatedBodies`, 떼기·상태 파괴의 unweld, 루트 시뮬레이션 전환의 `ApplyWeldOnChildren`, 직접 이동·형상 변경의 다시 weld, Kinematic 루트 규칙, 힘·속도·질량·잠듦·body 값 API를 루트로(UE `GetBodyInstance()` 기본 weld), 깨움 이벤트 전하기(7.1.19절) | PH6b1 |
| PH6b3 | weld 부분별 object type·응답·접촉 알림(UE `UpdatePhysicsFilterData`가 원래 body 값으로 형상마다 필터를 만든다) | PH6b2 |
| PH6c1 | 공용 컴포넌트 에셋 로드(7.1.25절 — 엔진 런타임 33장 `ComponentAssetLoader`, 렌더 세션 동의 2026-11-28): StaticMeshComponent 메시 요청·로드 사본 `StaticMeshLoadInfo`·시작 준비 대기 | PH6b3 |
| PH6c2 | `StaticMeshComponent` 단순 충돌(7.1.26절): 로드 사본의 충돌 몫(`SimpleCollision` 구·상자·캡슐·테이퍼드 캡슐 → 원소, UE 생성 순서), `complexity` 사본, 사본이 들어오면 body 생성·다시 만들기 | PH6c1 |
| PH6c3 | convex 원소(7.1.27절 — 점 → Jolt hull, 실행 중 만들기는 Debug·Development만 — 계획 16.4절, 패키지 bulk 복사 — 엔진 런타임 33.5절) | PH6c2 |
| PH6c4 | 메시 기본 충돌 값과 `useDefaultCollision`(7.1.28절 — UE `UseExternalCollisionProfile` — 메시 BodySetup `DefaultInstance`의 profile·충돌 켬·object type·응답): StaticMesh 형식 필드(Mesh 세션과 협의), UnrealExchange 읽기, 컴포넌트 실효 충돌 값 | PH6c3, Mesh 형식 |
| PH6d | (7.1.29절 — PH6d1a·PH6d1b·PH6d2로 나눔) complex-as-simple·`traceComplex` 삼각형 메시(Jolt `MeshShape` — 정적·Kinematic만, 어댑터 경계 4절), MTD의 complex 하위 형상 거르기(7.1.14절 한계), 뒷면 모드(7.1.7절 한계), PA06·PA09(메시)·PA11 | PH6c |
| PH6e | 쿠킹 형상 너겟(계획 16.4절 cook — PC05: Jolt 판·schema·축 사상·단위 변환 판 불일치 거부), 장면 형상 공유(에셋 lease와 같은 수명 — 2.4절), 공유 형상 캐시 수명(7.1.1절 PH6 재검토) | PH6c·PH6d, 에셋 쿠킹 |

### 7.1.21 PH6a 구현 세부(2026-11-28)

UE는 모든 body가 `FKAggregateGeom` 원소들의 형상 묶음이다(shape 컴포넌트도 원소 하나짜리 BodySetup). Rocks도 컴포넌트 형상 값을 원소 목록으로 바꾸고, Physics가 원소마다 Jolt 형상을 만들어 묶는다.

**World 값(`World/Physics/BodyGeometry.h` 개정).**
- `BodyShapeElement`(UE `FKShapeElem` 대응, scale 전 cm·컴포넌트 공간): `kind`(`BodyGeometryKind` — Box·Sphere·Capsule·TaperedCapsule), `center`, `rotation`(`Quatd`), `halfExtent`(Box), `radius`(Sphere·Capsule, TaperedCapsule은 +Z 끝 — UE `Radius0`), `radius1`(TaperedCapsule −Z 끝 — UE `Radius1`), `halfHeight`(Capsule은 반구 포함 반높이 — UE `CapsuleHalfHeight` = `Length`/2 + `Radius`, TaperedCapsule은 (`Length` + `Radius0` + `Radius1`)/2 — UE `GetScaledHalfLength`의 scale 1 값), `collisionEnabled`(기본 QueryAndPhysics), `contributeToMass`(기본 참).
- `BodyGeometry`는 원소 배열(할당기 생성)이다. 원소 순서가 원소 번호(`elementIndex`)다. 메시(PH6c)는 UE 생성 순서(`E/Private/PhysicsEngine/Experimental/ChaosInterfaceUtils.cpp:137–293` — 구·상자·캡슐·테이퍼드 캡슐·convex)로 채운다.
- `PrimitiveComponent::BuildBodyGeometry(BodyGeometry&)`는 `Result<void>`를 돌려준다: 실패는 할당 오류(body를 만들지 않고 호출자가 진단), 성공에 원소 0개는 형상 없음(body 없음 — 지금과 같다). Box·Sphere·Capsule 컴포넌트는 중심 0·회전 없는 원소 하나를 더한다(UE shape 컴포넌트 BodySetup).
- `PrimitiveComponent::IsZeroExtent()` 가상(UE `UPrimitiveComponent::IsZeroExtent` — 기본 거짓, Box `BoxExtent.IsZero()`, Sphere 반경 0, Capsule 반경·반높이 0). 컴포넌트 sweep의 line trace 전환(UE `ComponentSweepMultiByChannel` — `E/Private/Collision/WorldCollision.cpp:500–504`)이 형상 값 대신 이것을 쓴다.

**원소 scale 굽기(UE `GetFinalScaled` — `E/Private/PhysicsEngine/BodySetup.cpp:2006–2290`).** 컴포넌트 월드 scale S(0인 축은 KindaSmallNumber — 지금 규칙)에 대해:
- 중심 = `center` × S(성분 곱, 부호 유지 — 거울 인스턴스는 중심이 뒤집힌다). 회전은 S에 음수 성분이 없으면 `rotation` 그대로다(UE quaternion 곱 경로). 음수 성분이 있으면 UE `FTransform::Multiply`의 행렬 경로(`ConstructTransformFromMatrixWithDesiredScale` — `Core/Public/Math/TransformNonVectorized.h:1277–1304`)처럼 축 i = σᵢ·normalize(S ⊙ R·eᵢ)(σ = scale 부호)를 행으로 둔 행렬의 회전이다(|S|가 고르면 정확한 거울 Σ·R·Σ).
- 구: 반경 × min |S|(최소 KindaSmallNumber). 상자: 반폭 × |S| 원소 축별(UE `X *= Scale3DAbs.X` — 원소가 회전해 있어도 원소 축에 곱한다, UE와 같은 근사)·최소 KindaSmallNumber, margin은 지금 상자 규칙. 캡슐: 지금 규칙(반높이 × |Sz| 최소 0.1, 반경 × max(|Sx|, |Sy|)를 [0.1, 반높이], 원통 반길이 최소 0.05).
- 테이퍼드 캡슐(UE `FKTaperedCapsuleElem::GetScaledRadii`·`GetScaledCylinderLength` — `:2249–2290`): 반높이 h = `halfHeight` × |Sz|(최소 0.1), r0·r1 = 반경 × max(|Sx|, |Sy|)를 [0.1, h]로, 선분 길이 L = max(0.1, 2h − (r0 + r1)). Jolt `TaperedCapsuleShapeSettings`(반높이 L/2, top = r0, bottom = r1 — 축 A로 +Z → +Y, 어댑터 경계 4절 J20)를 쓴다: |r0 − r1| ≥ L이면(한 구가 다른 구 안) 큰 구 하나를 그 끝 중심에, r0 = r1이면 캡슐이다(Jolt `Create`와 같은 판정). Jolt 테이퍼드 캡슐 형상 원점은 선분 중점이다(두 끝 중심 `mTopCenter`·`mBottomCenter`는 질량 중심 공간 값이고 `GetCenterOfMass`가 그만큼 옮긴다 — `TaperedCapsuleShape.cpp:123–124`) — 원점 보정이 없다. 반경을 반높이로 자르면 선분 길이가 줄어 두 끝 반높이가 다를 수 있다(UE 식 그대로 — UE는 평균 반경이라 드러나지 않는다). **UE와 다른 점:** UE 5.8은 두 반경 평균의 일반 캡슐로 바꾼다(`ChaosInterfaceUtils.cpp:197–221`). 어댑터 경계 4절 결정대로 모양 그대로 쓴다. Sz < 0이면 r0·r1을 바꾼다(거울 회전의 +Z는 σz·S∘R·ẑ라 원래 +Z 끝이 −Z로 간다 — UE는 평균이라 드러나지 않는 차이, Rocks는 기하 그대로).
- PA13(테이퍼드 캡슐 — 어댑터 경계 9절)을 이 경로로 다시 돌린다: 두 끝 지지점(+Z 방향 끝점 = 중심 + (L/2 + r0)·축)·거울 scale.

**Jolt 형상.**
- 원소 하나이고 중심 0·회전 없음 → 그 형상 그대로(지금 경로와 같은 Jolt 형상). 원소 하나에 이동·회전 → `RotatedTranslatedShape`. 둘 이상 → `StaticCompoundShape`(Jolt `StaticCompoundShapeSettings::Create`와 같은 선택 — `StaticCompoundShape.cpp:28–60`). 자식 위치는 A·(cm → m), 회전은 (A·v, w)(어댑터 경계 4절 compound 규칙).
- 원소 형상(잎)마다 user data = 표지 bit | 원소 충돌 켬 | 원소 번호다(질의·시뮬레이션 필터와 hit 원소 번호가 읽는다). compound·감싸기 형상은 user data 0(표지 없음 — 필터 통과)이다. hull·삼각형 메시는 PH6e1부터 body끼리 공유하므로 표지를 공유 형상이 아니라 body마다 만드는 감싸기에 둔다(7.1.30절).
- 질량: 잎 밀도 = 재질 밀도, `contributeToMass` 거짓이면 0(Jolt compound 질량·질량 중심은 자식 질량 가중 — 어댑터 경계 4절 J21). 원시 질량이 0이면(모든 원소가 빠짐) UE 대체값(지름 50 cm 구·1 g/cm³: 질량 523 kg, 관성 대각 5.24e5 kg·cm², 질량 중심 0 — `CH/Private/Chaos/MassProperties.cpp:474–483`)에 7.1.15절 2–5를 그대로 적용한다. 질량 중심 이동 감싸기(`OffsetCenterOfMassShape`)는 compound 바깥이다.
- 비유한 원소 값·원소 수 > `BodyGeometryMaxElements`(65535 — 메시 `CollisionMaxElements`와 같은 값)는 body를 만들지 않는다(`InvalidArgument`). Jolt 형상 생성 실패(compound 깊이·테이퍼드 캡슐 결과 오류)도 그 오류로 같다. scale 변경의 다시 만들기가 실패하면 이전 형상을 두고 Warning `BodyShapeRebuildFailed`다.
- 질량에 넣는 원소가 없으면 질량 중심을 body 원점에 둔다(원소 하나·compound 아닌 형상은 Jolt가 그 원소의 질량 중심을 두므로 `OffsetCenterOfMassShape`로 되돌린다).
- 원소의 충돌 켬이 서로 다른 body는 Jolt manifold reduction을 끈다: 합친 manifold는 첫 하위 형상 ID 하나만 남겨(`Body.h:88–91`) 이음매에 걸친 접촉의 원소별 probe 판정이 섞인다. 형상 교체 때 다시 맞춘다.

**원소 충돌 켬(UE `NewShapeHelper` — `ChaosInterfaceUtils.cpp:103–133`).** 원소의 실효 값 = `CollisionEnabledIntersection(body 실효 충돌 켬, 원소 값)`이다. 시뮬레이션 = 실효에 Physics 또는 Probe, 질의 = Query, probe = Probe(UE `bEnableSim |= bEnableProbe`). body 값은 object 층 참여 bit에서 다시 만든다(body 충돌 변경이 형상을 다시 만들지 않게).
- 질의: 장면 질의(trace·sweep·overlap)에 Jolt `ShapeFilter`를 건다 — 대상 잎(`shape2`)의 실효 질의가 꺼져 있으면 거른다(UE 질의는 `QueryEnabled` 형상만). 질의 쪽 형상(`shape1`)은 보지 않는다.
- 시뮬레이션: Jolt `PhysicsSystem::SetSimShapeFilter`(`SimShapeFilter.h`) — 두 잎 중 하나라도 실효 시뮬레이션이 꺼져 있으면 접촉을 만들지 않는다. probe: 접촉 콜백이 두 잎의 실효 probe를 보고 body probe와 같이 다룬다(밀지 않음·실제 겹침만 — 6.4절).
- body 전체 값(층)은 지금처럼 broadphase에서 거른다. 원소 필터는 그 뒤 잎 단계다.

**질의 결과 원소 번호.** `HitResult::elementIndex`(UE `ElementIndex` — `CollisionConversions.cpp:148–150`, 기본 0 — UE `FHitResult::Init`의 0 채움)는 hit 잎의 원소 번호다(Jolt `Shape::GetSubShapeUserData`). UE는 uint8(255 미만 check)이고 Rocks는 `int32`다(원소 상한 65535 — `CollisionMaxElements`). hit 이벤트(접촉 — 5.4절)는 UE처럼 채우지 않는다(0).

**컴포넌트 질의(UE `ComponentSweepMultiByChannel` — `WorldCollision.cpp:485–570`, `FBodyInstance::OverlapMulti` — `BodyInstance.cpp:4381–4462`).**
- `TraceBody`(컴포넌트 sweep)는 원소마다 그 잎 형상을 (body 회전 · 원소 위치·회전)으로 따로 쓸고 결과를 이어 붙인 뒤 시간순으로 정렬한다(UE: 형상마다 `GeomSweepMulti`, `OutHits.Append`, `Sort(FCompareFHitResultTime)`). 같은 시간은 원소 순서(안정 정렬 — 결정성, UE `Sort`는 불안정)다. 반환은 어느 원소라도 막는 hit이 있으면 참이다. UE처럼 원소 질의 켬을 보지 않는다(UE는 자기 형상을 모두 쓴다 — convex 아닌 형상만 뺀다, PH6d). 같은 컴포넌트 hit이 원소마다 따로 남을 수 있다(UE `todo: should these be made unique?` — 같다).
- impactNormal 규칙(7.1.8절)의 질의 형상 종류는 쓸는 원소의 종류다(테이퍼드 캡슐은 Capsule — UE Chaos가 캡슐로 만들기 때문).
- `OverlapBody`(컴포넌트 overlap)는 body 형상 전체로 한 번 질의한다(지금 경로 — Jolt가 하위 형상마다 판정하고 수집기가 컴포넌트마다 합친다). UE는 형상마다 결과를 이어 붙여 같은 컴포넌트가 여러 번 나오고, 소비자(`UpdateOverlaps`의 `AddUniqueOverlapFast` 등)가 합친다 — Rocks는 합친 결과를 낸다(차이 — 공개 overlap 결과의 중복만 다르다).
- MTD(`ComputePenetration`)는 지금처럼 body 형상 전체이고 원소 질의 켬을 보지 않는다(UE `Overlap_Geom`은 대상 body의 단순 형상을 모두 쓴다 — `PC/Private/PhysInterface_Chaos.cpp:1137–1146`). complex 거르기는 PH6d다.

**관성 주값.** `GetInertiaTensor`(7.1.18절)는 UE `GetLocalInertiaTensor`(Chaos `I()` — 주축 공간)와 같게: 관성(Rocks 축, kg·cm²)의 비대각² 합 / (대각합/3)² < `SMALL_NUMBER`(1e-8)면 대각 그대로, 아니면 Chaos `TransformToLocalSpace`(`CH/Private/Chaos/MassProperties.cpp:17–48`)의 고유값 식(삼각함수 닫힌 꼴)으로 (m00, m11, m22)다 — UE 식 순서 그대로 m00 최대·m11 최소·m22 가운데(각이 [0, π/3]). 대각합/3 ≤ `SMALL_NUMBER`면 대각 그대로다. 판정은 UE와 같은 kg·cm² 값으로 한다.

**질량 변경.** 칸은 원소 묶음(감싸기 전)과 원소 잎 형상을 쥔다. 질량 setter(7.1.18절)는 원소 묶음에 질량 중심 감싸기만 다시 씌우므로 형상을 다시 만들지 않는다(실패 경로가 없어 Warning `BodyMassUpdateFailed`를 뺐다). scale·형상 값 변경은 원소 값·잎 형상·묶음을 모두 새로 만든 뒤 한 번에 바꾼다(실패하면 이전 것을 둔다).

**한계·나중.**
- 원소 종류 Cylinder(CY2)·Convex(PH6c)는 이 단계에 없다(`BodyGeometryKind`에 없음 — 들어오면 원소를 만들지 않고 `InvalidArgument`). (CY2에서 바뀜 — 원기둥 질의·원소를 만든다, Cylinder 형상 4.5절.)
- 원소 `restOffset`은 받지 않는다(어댑터 경계 4절 — Jolt 대응 없음).
- 형상 공유는 PH6e다(지금은 body마다 만든다).

**시험.**
- `Physics/Tests/PhysicsCompoundSceneTests.cpp`(Monolithic — 장면 직접): 원소 둘(상자 + 구, 위치·회전) 질량·질량 중심 손계산(Jolt 균일 밀도 → 7.1.15절), `contributeToMass` 거짓 원소 제외, 모두 제외 대체값, 비균일 scale 원소별 굽기(회전한 상자 원소 축, 캡슐·구 규칙), 거울 scale 중심, 원소 충돌 켬(질의 전용 원소는 시뮬레이션 접촉 없음·질의 hit 있음, 물리 전용 원소는 질의 hit 없음·접촉 있음, probe 원소는 밀지 않음), `elementIndex`, 관성 주값(대각선 위 두 구 — UE 고유값 식과 순서), 원소 충돌 켬이 섞인 body의 manifold reduction 끔·형상 교체 때 다시 맞춤, probe 원소의 접촉 통지, `SetBodyGeometry` compound 다시 만들기, 회전한 원소의 거울 scale(UE 거울 회전), 원소 하나짜리 대체 질량 중심.
- PA13(원소 경로 — `PhysicsCompoundSceneTests`): 끝점(ray로 +Z·−Z 끝까지 거리), 선분 중점 = 원소 중심, 반경을 반높이로 자른 한 구 포함, 같은 반경 캡슐, 거울 scale 반경 교환.
- 컴포넌트 경로(`Physics/Tests/PhysicsCompoundTests.cpp`): 원소 둘을 주는 시험 native 컴포넌트로 body 생성·컴포넌트 sweep 원소별(두 원소가 다른 시간에 닿음 — 시간순·원소 순서), `IsZeroExtent`(Box·Sphere·Capsule 값과, 크기 0 컴포넌트 sweep이 line trace라 같은 Actor 형제를 맞힘), scale 변경의 compound 다시 만들기.

### 7.1.22 PH6b1 구현 세부(2026-11-28)

UE는 weld한 자식 body의 형상을 루트 입자에 더하고(`FBodyInstance::Weld` — `E/Private/PhysicsEngine/BodyInstance.cpp:1940–2033`), 형상마다 원래 body를 `ShapeToBodiesMap`(`FWeldInfo` — 자식 body·상대 transform)으로 기억한다. Rocks 장면은 body 칸에 부분(part) 표를 둔다.

**장면 API(`PhysicsScene`).**
- `BodyWeldDesc`(World): `component`·`actor`(자식), `geometry`(자식 원소 — 자식 컴포넌트 공간, scale 전), `relative`(자식 월드 transform의 루트 월드 기준 상대 — scale 포함, UE `TheirTM.GetRelativeTransform(MyTM)`), `collisionEnabled`(자식 실효 충돌 켬), `settings`(자식 body 값 — 질량 칸, nullptr이면 기본값).
- `WeldBody(root, desc)`: 루트 body에 부분을 더하고 형상을 다시 만든다(UE `Weld` → `PostShapeChange` → `UpdateMassProperties` — 질량은 아래 "질량"대로 다시 계산). 같은 컴포넌트가 이미 부분이면 relative·형상을 바꾼다(UE `SetWeldedBodyTransform` = `UnWeld` + `Weld`). 깨움: UE `Weld`는 깨우지 않는다 — 형상 교체만이다(Rocks도 `SetShape`를 깨우지 않게 부른다). 오류: 없는 handle(StaleHandle), 원소 없음·비유한 값·원소 수 합 > `BodyGeometryMaxElements`·부분 수 > `BodyWeldMaxParts`(InvalidArgument), 할당 실패. 실패하면 이전 형상·부분을 둔다.
- `UnweldBody(root, component)`: 그 부분을 빼고 형상을 다시 만든다(UE `UnWeld` → `PostShapeChange`). 없는 부분·handle은 무시한다.
  - 형상을 다시 만들지 못하면(할당 실패) Warning `BodyShapeRebuildFailed`를 남기고 그 부분을 끈다. 원소는 형상에 남지만 충돌, 접촉 알림, 질량, 질의에서 빠진다. 뗀 컴포넌트가 곧 자기 body를 만들므로 그대로 두면 같은 자리에서 두 번 부딪친다. 컴포넌트 sweep이 빼는 Actor에도 끈 부분은 들지 않는다. 끄는 일은 할당하지 않는다.
  - 끈 부분은 같은 컴포넌트를 다시 weld하거나 unweld할 때, 또는 body를 지울 때 없어진다.
- 루트 body를 지우면 부분도 함께 사라진다(UE는 루트 `OnDestroyPhysicsState`가 먼저 `UnWeldChildren` — 컴포넌트 쪽 PH6b2).

**부분 굽기(UE `AddShapesToRigidActor_AssumesLocked(this, Scale3D, …, RelativeTM)` — `GetFinalScaled(Scale3D, RelativeTM)`).** 루트 scale S, 부분 relative R(위치 t, 회전 q, scale s)에 대해 부분 원소는:
- 크기: S ⊙ s(원소 크기 규칙의 scale — UE `SetupNonUniformHelper(Scale3D * RelativeTM.GetScale3D())`).
- 중심: (R.TransformPosition(center)) ⊙ S(UE `RelativeTM.TransformPosition(Center) * Scale3D`).
- 회전: 거울(7.1.21절 `ScaledElementRotation`)을 둘로 나눠 적용한다 — relative scale s의 거울은 원소 축에, 루트 scale S의 거울은 relative 회전 뒤(루트 축)에: Mirror(q · Mirror(r, s), S)(UE `FKBoxElem`: `GetTransform() * RelativeTM * ScaleTransform(Scale3D)` — `BodySetup.cpp:2048–2064`). UE 캡슐·테이퍼드 캡슐은 `RelativeTM.GetRotation() * Mirror(r, Scale3D)`로 다르게 셈한다(`:2144–2165`·`:2249–2270`) — Rocks는 모든 원소에 상자 규칙(기하적으로 맞는 거울)을 쓴다(UE와 다른 점, 거울 루트 scale과 relative 회전이 함께 있을 때만 드러난다). 테이퍼드 캡슐 두 반경은 (S ⊙ s).z < 0이면 바꾼다.
- 원소 번호는 부분 순서(루트 0, weld 순서)로 이어 붙인 번호다(UE `ShapeIndex` — 루트 입자의 형상 배열 번호).
- 부분 원소의 충돌 켬은 `CollisionEnabledIntersection(자식 실효 충돌 켬, 원소 값)`로 굽는다(UE가 원래 body 값으로 필터를 만드는 것의 켬 몫 — 부분별 object type·응답은 PH6b3). 필터 때 루트 body 값(층)과 한 번 더 교집합한다(루트 body의 참여가 모든 부분을 가른다 — 한계).

**질량(UE `UpdateMassProperties` — `BodyInstance.cpp:3422–3480`).** 부분이 둘 이상이면 원래 body(부분)마다 그 잎만으로 7.1.15절 질량 규칙(재질 밀도·`RaiseMassToPower`·`massScale`·덮어쓰기·관성 배율·질량 중심 이동)을 따로 적용한다. 질량 중심 이동은 부분의 `MassModifierTransform`(relative 회전 · (relative scale ⊙ 루트 scale))으로 루트 공간에 옮긴다(UE `MassModifierTransform.TransformVector(COMNudge)`). 그다음 Chaos `CombineWorldSpace`(`CH/Private/Chaos/MassProperties.cpp:281–331`)처럼 질량을 더하고, 질량 가중 질량 중심에 평행축 정리로 관성을 합친다. 질량에 넣는 원소가 없는 부분은 빠진다(UE는 그 형상을 먼저 걸러 batch가 없다). 부분이 모두 빠지거나 루트만이면 7.1.21절(원시 질량 = 원소 묶음 값, 0이면 UE 대체값)이다. body 형상의 질량 중심은 합친 질량 중심으로 옮긴다(`OffsetCenterOfMassShape` — inner 질량 중심과의 차, 0이면 감싸지 않는다). 루트 질량 setter(7.1.18절)도 같은 계산이다.

**잎 user data.** 표지 bit | 부분 번호(bit 40–55) | 충돌 켬(bit 32–39) | 원소 번호(bit 0–31)다. 부분 수 상한 `BodyWeldMaxParts` = 65535(16 bit).

**질의.**
- hit의 `component`·`actor`는 잎 부분의 컴포넌트·Actor다(UE `ShapeToOriginalBodyInstance` — `CollisionConversions.cpp:161`). 질의 수집 기록에 부분 번호를 둔다: overlap 합치기(같은 컴포넌트 하나)는 (칸, 부분)마다, 같은 거리 순서는 (칸, 부분) 순이다.
- 무시 목록(`ignoreComponents`·`ignoreActors`)과 컴포넌트 질의의 제외는 부분마다 본다(UE 형상 filter data의 owner id가 원래 body 것 — `ShapeFilter`가 `mBodyID2`의 칸·잎 부분으로 판정). 부분이 하나뿐인 body는 지금처럼 body 필터에서 거른다.
- 컴포넌트 sweep(`TraceBody`)은 루트의 모든 부분 원소를 쓸고, 모든 부분의 Actor를 뺀다(UE "All actors pointed to by shapes should be ignored (This deals with welded Actors)" — `WorldCollision.cpp:531–543`).
- 컴포넌트 overlap(`OverlapBody`)은 인자 `part`(null = 루트 자신)의 원소만 쓴다(UE `IsShapeBoundToBody` — `BodyInstance.cpp:4440`). 원소마다 질의하고 (칸, 부분)마다 합친다(막음 OR). 자세는 그 부분 컴포넌트 기준이다: 원소 자리는 루트 공간 자리에 부분 원점(relative 이동 ⊙ 루트 scale)·relative 회전의 역을 적용한 것으로 따로 기억한다(같은 형상 — UE `RootSpaceToWeldedSpace`, `BodyInstance.cpp:4358–4376`).
- MTD(`ComputePenetration`)는 대상 body의 모든 원소다(7.1.21절 그대로).

**접촉 hit.** body 쌍마다 하나다(UE `GetPendingCollisionForContactPair` — `PhysScene_Chaos.cpp:1065`, 충격량은 쌍의 합). 컴포넌트·Actor는 묶음의 첫 접촉 원소(정렬 — 부분 쌍 순)의 부분 것이다(UE `GetBodyInstanceFromProxyAndShape` — `:1110–1114`). 알림 표지는 body 값이다(부분별 표지는 PH6b3). 컴포넌트 sweep은 자기 body를 통째로 뺀다(Actor 없는 부분도).

**결과 반영·깨움.** 루트 body만 결과 목록에 있다(weld 자식은 부착으로 따라간다). 깨움 이벤트 전하기는 컴포넌트 쪽(PH6b2 — UE `DispatchWakeEvents`가 weld 자식에 재귀).

**시험(`PhysicsWeldSceneTests.cpp` — Monolithic).** 루트(구) + weld 자식(위 상자, relative 위치·회전·scale) 형상·질량(부분마다 UE 규칙 뒤 합 — UnrealMass(구) + UnrealMass(상자))·질량 중심(수정한 질량 가중)·자식 질량 중심 이동, 셋 이상 부분의 가운데 unweld·다시 weld 뒤 범위·원소 번호, weld 루트의 `SetBodyGeometry`·scale 변경이 부분을 지킴, relative 회전 굽기와 부분 overlap, 부분별 무시 목록(shape sweep·overlap), 잠든 body weld는 깨우지 않음, 접촉 hit는 body 쌍마다 하나, 루트 scale과 relative scale의 곱(원소 크기)·중심 굽기, hit 컴포넌트·원소 번호(루트 원소 다음), 부분별 무시 목록(자식 무시 → 루트 hit만), overlap 부분별(루트 질의는 자식 원소를 안 씀)·(칸, 부분) 합치기, 컴포넌트 sweep의 부분 Actor 제외, 접촉 hit 컴포넌트, `UnweldBody` 뒤 원래 형상·질량, 같은 자식 다시 weld(relative 변경), 실패 원자성(비유한 relative).

### 7.1.23 PH6b2 구현 세부(2026-11-28)

컴포넌트 쪽 weld다(UE `UPrimitiveComponent::WeldToImplementation`·`UnWeldFromParent`·`UnWeldChildren` — `E/Private/PrimitiveComponentPhysics.cpp:1040–1252`, `FBodyInstance::ApplyWeldOnChildren` — `BodyInstance.cpp:2641–2665`). PH6b1 장면 API를 부른다.

**상태.** `PrimitiveComponent`에 `weldRoot_`(내 원소를 가진 루트 컴포넌트 — null이면 weld 아님)와 `weldBody_`(그 루트 body handle)를 둔다. weld된 컴포넌트는 물리 시스템 상태가 있고(`HasSystemState(Physics)`) 자기 body가 없다(`BodyHandle()` null — UE `IsValidBodyInstance` 거짓, `WeldParent` 있음). 조회 `IsWelded()`·`WeldRoot()`, 물리 body `PhysicsBody()`(weld면 루트 body — UE `GetBodyInstance()` 기본 `bGetWelded`). `SetAutoWeld`·`GetAutoWeld`(UE `bAutoWeld` — 다음 물리 상태 생성부터), `WeldTo(parent, socket, weldToKinematicParent)`(UE `WeldTo` — 붙어 있지 않으면 KeepWorld로 붙인다), `UnWeldFromParent()`·`UnWeldChildren()`.

**루트 찾기(UE `GetRootWelded` — `:960–998`).** 부모부터 위로 primitive 컴포넌트를 따라가며, 자기 body가 없거나 weld된 것은 지나치고 처음 만난 자기 body 있는 것이 루트다. 부모가 primitive가 아니면 멈춘다(루트 없음).

**`WeldToImplementation(parent, weldSimulatedChild, weldToKinematicParent)`(UE `:1040–1120`).** 부모가 지금 부모가 아니면 거짓. 자기가 시뮬레이션하고 `weldSimulatedChild`가 거짓이면 거짓. 실효 충돌 켬이 QueryOnly·NoCollision이면 거짓. 먼저 `UnWeldFromParent()`. 루트가 없거나 body가 없으면 거짓. 이미 그 루트에 weld면 참. 루트가 Dynamic이 아니고 `weldToKinematicParent`가 거짓이면 `SetSimulatePhysics(false)` 후 거짓(UE — 자기 body로 계속). 그 밖은 `WeldBody(루트 body, {자기, 소유 Actor, 형상, relative = 자기 body 월드 transform의 루트 body 월드 기준 상대, 실효 충돌 켬, bodySettings})`다. 성공하면 내 body에 weld돼 있던 자손을 새 루트로 옮기고(UE `Weld` — 상대의 `ShapeToBodiesMap`을 다시 weld, `BodyInstance.cpp:1990–2006`) 내 body를 지운 뒤 참이다. 실패하면(형상 없음·`WeldBody` 오류) Warning `WeldFailed`와 — weld가 아니고 body가 없으면 — 자기 body를 만들고 거짓이다(body 없이 두지 않는다). relative는 UE `GetRelativeTransform`의 scale 나눗셈이다 — **UE와 다른 점:** 음수 scale의 UE 행렬 경로(`GetRelativeTransformUsingMatrixWithScale`)는 따르지 않고, 0 scale 축은 UE처럼 0이 아니라 ±KindaSmallNumber로 나눈다.

**자동 weld(UE `InitBody` — `BodyInstance.cpp:1525–1541`).** 물리 상태를 만들 때(`CreateSystemState(Physics)`) `autoWeld`·게임 World(Game·Tryout)·body 운동 종류가 Static이 아님(UE `IsStaticPhysics` — Movable만)·실효 충돌 켬이 QueryOnly가 아님·부모가 primitive면 `WeldToImplementation(부모, false, false)`를 먼저 해 보고, 참이면 자기 body를 만들지 않는다. 등록 순서상 부모 body가 아직 없으면 weld하지 않는다(UE와 같다 — 루트가 뒤에 시뮬레이션으로 바뀌면 `ApplyWeldOnChildren`이 붙인다).

**부착·떼기(UE `AttachToComponent` — `SceneComponent.cpp:2625–2633`, `DetachFromComponent` — `:2683–2686`).** `AttachmentRules`에 `weldSimulatedBodies`(기본 거짓 — UE C++ 규칙 상수와 같다)를 둔다. `SceneComponent`에 hook 둘을 더한다: `OnDetachingFromParent()`(부모에서 떼기 직전 — `Detach`, 다른 부모·socket에 붙이기의 링크 검증 뒤, 파괴 떼기 `DetachForDestroy`의 자기와 고아가 될 자식; 같은 부모·socket에 다시 붙이면 부르지 않는다 — UE "already attached"), `OnAttachedToParent(rules)`(붙인 뒤 transform 통지 다음). Primitive는 앞에서 떼는 부분 트리 안의 weld 가운데 루트가 그 밖인 것을 모두 푼다(자기가 weld가 아니어도 — body 없는 이 컴포넌트를 거친 자손), 뒤에서 `weldSimulatedBodies`이고 물리 상태가 있으면 `WeldToImplementation(부모, true, false)`를 한다. weld된 컴포넌트를 다시 합칠 때 루트가 더는 조상이 아니면 푼다.

**`UnWeldFromParent()`(UE `:1134–1238`).** weld가 아니면 끝. 루트 body에서 내 부분을 뺀다(`UnweldBody`). 내 물리 상태가 있고 파괴 대기·World 정리 중이 아니면 자기 body를 만든다(UE `InitBody` — UE는 자기가 무효·`GExitPurge`면 바로 끝낸다). 내 부분 트리 가운데 같은 루트에 weld된 것(UE `GetWeldedBodies` — body 없는 중간 컴포넌트를 거친 자손도)도 그 루트에서 빼고 자기 body를 만든다 — **UE와 다른 점:** UE는 이때 그 자손 body를 다시 만들지 않아(내가 시뮬레이션하지 않으면) body 없는 컴포넌트가 남는다. 그다음 내가 Dynamic이면 `ApplyWeldOnChildren()`이다.

**`UnWeldChildren()`·상태 파괴(UE `OnDestroyPhysicsState` — `PrimitiveComponent.cpp:1144–1161`).** `UnWeldChildren()`은 UE처럼 직접 자식마다 `UnWeldFromParent()`다. 물리 상태를 지울 때는 `UnWeldFromParent()`(자기 body는 만들지 않는다) 뒤 내 body에 weld된 자손을 부분 트리 전체에서 푼다(자기 body를 다시 만든다 — UE는 직접 자식만이라 body 없는 중간을 거친 자손이 남는다, Rocks는 stale handle을 남기지 않는다), 그다음 자기 body를 지운다.

**`ApplyWeldOnChildren()`(UE `BodyInstance.cpp:2641–2665`).** 자기 body가 있고 Dynamic일 때, 대상을 먼저 모은 뒤(weld됐거나 `autoWeld`인 자식만 내려간다 — UE `GetWeldedBodies(…, true)`) 실효 충돌에 Physics가 있는 자손을 이 body에 weld한다(UE `Weld` — 자손의 시뮬레이션 표지를 보지 않는다, 합치지 못하면 자기 body). `SetSimulatePhysics(true)`가 꺼짐 → 켬일 때 운동 종류를 바꾼 뒤(UE `SetInstanceSimulatePhysics` — `:2681–2685`), 충돌 켬 변경으로 물리 상태를 다시 만든 뒤(UE `SetCollisionEnabled` — `PrimitiveComponentPhysics.cpp:1386–1391`) 부른다.

**변경 따라가기.** weld된 컴포넌트의 transform이 직접 바뀌면(부모에서 전해진 변경이 아니면 — UE `OnUpdateTransform`의 `PropagateFromParent` — `PrimitiveComponent.cpp:1061–1076`) 같은 루트에 다시 weld한다(UE `SetWeldedBodyTransform` = `UnWeld` + `Weld`). `SceneComponent`가 전파 중 표지 `IsTransformUpdateFromParent()`를 준다. 형상 값 변경(`UpdateBodyGeometry`)도 다시 weld한다. 충돌 켬 변경: NoCollision 경계를 넘으면 물리 상태를 다시 만든다(파괴 → 생성 — unweld 뒤 자동 weld 판정, 루트는 그 뒤 `ApplyWeldOnChildren`). 넘지 않으면 weld된 컴포넌트는 새 켬으로 다시 weld한다(부분 충돌 켬 — UE `UpdatePhysicsFilterData`가 `WeldParent`로 간다). 채널·응답 변경은 PH6b3이다.

**API를 루트로(UE `GetBodyInstance()` 기본 weld).** weld된 컴포넌트의 힘·충격량·토크·방사 힘(자기 `ignoreRadial*` 표지를 먼저 본다)·속도 get/set·`WakeRigidBody`·`PutRigidBodyToSleep`·`RigidBodyIsAwake`·질량·질량 중심·관성·각속도 상한·body 값 setter와 getter(중력·감쇠·CCD·gyroscopic·질량 배율·덮어쓰기·질량 중심 이동)는 루트 컴포넌트의 같은 메서드를 부른다(UE는 루트 body 값을 바꾼다). 전달 중 루트 메서드는 weld body와 그 값을 쓴다(뼈 body weld면 그 뼈 body — 9.9.7절 PH9e8b). `IsSimulatingPhysics`도 weld body 값이다. 자기 값을 쓰는 것: `SetConstraintMode`(UE `GetBodyInstance(NAME_None, false)`), 깨움 이벤트 표지(UE `ShouldDispatchWakeEvents`는 자기 body 값), 충돌 setter, `SetSimulatePhysics`, `SetNotifyRigidBodyCollision`. 물리 호출 경고(시뮬레이션·물리 충돌 없음)는 루트 body 값으로 판정하고 부른 컴포넌트 slot·Mobility로 남긴다(UE `WarnInvalidPhysicsOperations_Internal` — 전달하는 setter·`GetMass`도 자식에서 경고하고 루트 쪽은 경고하지 않는다, 9.9.7절).

**질의.** weld된 컴포넌트의 컴포넌트 sweep은 hit 없음이다(UE `GetPhysicsObjectById`가 null — 형상이 없다, `PrimitiveComponentPhysics.cpp:1598–1611`). 컴포넌트 overlap은 루트 body의 내 부분 원소다(`OverlapBody(루트 body, 자기)` — UE `OverlapMulti`의 weld 경로). MTD도 hit 없음이다(body 없음).

**깨움 이벤트(UE `DispatchWakeEvents` — `PrimitiveComponent.cpp:3609–3637`).** 루트 컴포넌트가 깨움·잠듦을 발행한 뒤 직접 자식 가운데 `weldRoot_`가 자기이고 weld body가 자기 루트 body(`RootPhysicsBody`)인 것에 같은 이벤트를 재귀로 전한다(UE 자식 WeldParent == `GetBodyInstance(None)` — skeletal 다른 뼈 body에 weld된 자식은 받지 않는다, 9.9.7절)(각자의 `generateWakeEvents`로 거른다). 손자는 그 부모가 루트가 아니면 전해지지 않는다(UE와 같다).

**진단.** `WeldFailed`(Warning — WeldBody 실패, 자기 body를 다시 만든다).

**weld 부분 나열(2026-12-17 — 천 환경 충돌 CX7c2b1, ClothSimulation 13.4.8절).** `CollectWeldedParts(body, parts)`는 이 컴포넌트의 부착 하위 트리(깊이 우선·자식 차례, body 없는 중간 컴포넌트를 거친 자손 포함)에서 `weldRoot_`가 자기이고 `weldBody_`가 `body`인 컴포넌트를 `parts` 끝에 더한다(자기는 넣지 않는다 — UE `ShapeToBodiesMap`의 자식 body들). 읽기만 한다. 오류는 할당 실패뿐이다. UE 형상 차례(weld한 차례)와 달리 트리 차례다.

**시험(`Physics/Tests/PhysicsWeldTests.cpp` — 컴포넌트 경로).** `WeldTo`·같은 부모 다시 붙이기, weld 자식을 가진 컴포넌트를 다른 루트에 weld(자손 이동), body 없는 가운데 컴포넌트(루트 상태 다시 만들기·가운데 떼기), 풀기 연쇄, 충돌 켬 왕복·부분 충돌 켬, weld 자식 시뮬레이션 켬·형상 변경·sweep hit 없음, Kinematic 루트에 `weldSimulatedBodies`(자식 시뮬레이션 꺼짐), 게임 World 밖 autoWeld 없음, 그리고 시뮬레이션하는 루트 + `autoWeld` 자식: 자식 body 없음·`IsWelded`·질의 hit 컴포넌트가 자식, 루트가 Kinematic이면 weld 안 함, QueryOnly 자식은 weld 안 함, `weldSimulatedBodies` 부착으로 weld, 떼기·자식 파괴·루트 상태 파괴로 unweld(자식 body 다시 생김), 루트 시뮬레이션 켬으로 `ApplyWeldOnChildren`, 직접 이동하면 다시 weld(새 자리 hit), 부모 이동은 다시 weld하지 않음, API 전달(자식 `AddImpulse`가 루트 속도를 바꿈, 자식 `SetEnableGravity`가 루트 값을 바꿈, `GetMass`는 루트 질량), weld 자식 overlap, 깨움 이벤트 전달.

### 7.1.24 PH6b3 구현 세부(2026-11-28)

UE는 weld body의 형상마다 원래 body 값으로 filter data를 만든다(`FBodyInstance::UpdatePhysicsFilterData` — weld body면 `WeldParent`로 가고, 루트가 형상마다 `GetOriginalBodyInstance`의 object type·응답·알림 표지로 다시 만든다, `BodyInstance.cpp:1003–1100`). Rocks는 body object 층이 하나라 부분별 층을 칸에 두고 잎 단계 필터가 판정한다.

**부분 층.** 부분마다 object 층을 둔다(`ObjectLayerFor(부분 실효 충돌, 루트 운동 종류, 부분 응답 묶음)` — 7.1.6절과 같은 식). 루트 부분은 body 칸의 응답 묶음을 쓰고, weld 부분은 응답 묶음 표에서 따로 얻고(`Acquire`) 부분이 빠질 때 놓는다(`Release`). 부분 알림 표지는 그 body 값의 `notifyRigidBodyCollision`이다.

**compound 층.** 부분이 둘 이상이면 body object 층을 compound 층으로 둔다: 참여 bit 셋 모두(Physics·Query·Probe — 충돌 켬 값에서는 나오지 않는 조합, 6.1절 bit 배치는 그대로), 운동 묶음은 루트 것, 채널·응답 묶음 0. 판정은 이렇다.
- 쌍 필터(`ObjectLayerPairFilter`): 한쪽이 compound면 둘 다 Static이 아닐 때 통과(잎 단계로 미룸).
- 질의 층 필터(`QueryLayerFilter`): compound면 통과(잎 단계로 미룸).
- broadphase: 운동 묶음 그대로(Simulates 참).
- body 단위 probe 판정(`IsProbeBody`)은 compound를 probe로 보지 않는다.
부분이 하나로 돌아가면(unweld) 루트 층으로 되돌린다. 루트 충돌·부분 구성이 바뀌면 부분 층과 body 층을 다시 만든다(Kinematic↔Dynamic은 운동 묶음이 같아 층이 그대로, Static 전환은 body를 다시 만든다). 시뮬레이션하는 부분이 없으면 compound 층의 운동 묶음은 QueryOnly다(broadphase·쌍 필터가 바로 거른다). 층이 바뀌면 그 body의 Jolt 접촉 cache를 버린다(`InvalidateContactCache` — cache가 맞으면 Jolt가 narrowphase와 `SimShapeFilter`를 건너뛰어 옛 접촉이 이어진다, `PhysicsSystem.cpp:1098–1099`). manifold reduction은 잎의 실효 충돌 켬(부분 값 ∩ 원소 값 — 루트 포함)이 섞이면 끈다(7.1.21절 규칙을 부분까지). 부분이 둘 이상이면(weld) 늘 끈다(2026-12-11 PH10 리뷰 반영 — Jolt는 법선이 같은 manifold를 거리와 상관없이 합치고 하위 형상 ID 하나만 남겨, 떠 있는 weld 자식의 접촉과 루트의 충격량이 한 부분으로 보고된다. UE는 형상 쌍마다 constraint·이벤트다).

**잎 단계 판정.** 잎 user data의 부분 번호로 부분 층을 찾는다(body user data → 칸 → `parts[part].layer`. step 중 worker가 읽는다 — 칸 쓰기는 step 밖이다).
- 질의: 잎마다 부분 층으로 `ClassifyQueryHit`(채널·응답·막음 판정)를 다시 한다 — 원소 필터가 거르고(keep 거짓), 수집기의 막음·자르기 판정도 부분 층으로 한다.
- 시뮬레이션: 두 잎의 실효 시뮬레이션(부분 층 참여 ∩ 원소 값)과, 한쪽이라도 compound body면 두 부분 층의 응답 쌍(서로 Block — 6.2절)을 본다.
- probe: 잎의 실효 probe를 부분 층으로 정한다.

**접촉 알림.** body 칸의 알림 표지는 부분 가운데 하나라도 알리면 참이다(listener가 모을지 정한다). hit는 body 쌍의 받는 쪽마다 하나이고, 그 쪽 부분이 알림 표지를 켜고 그 통지의 하위 형상 쌍 충격량이 0이 아니거나 probe인 첫 통지(정렬 순)로 컴포넌트·점·법선·probe를 정한다(UE 형상 filter data의 알림 bit — 원래 body 값. 충격량은 UE `EventDefaults.cpp:173`이 형상 쌍 constraint마다 0을 버리는 것과 같다 — 2026-12-11 PH10 리뷰 반영). 그런 통지가 없으면 그 쪽 hit는 없다. probe 통지면 충격량 0이고 문턱으로 거르지 않는다.

**World.** `BodyWeldDesc`에 `objectType`·`responses`(`collisionEnabled`와 함께 자식 실효 충돌)와 `settings`(알림 표지). weld된 컴포넌트의 응답·object type·알림 표지 변경은 다시 weld한다(UE `UpdatePhysicsFilterData`가 `WeldParent`로 간다).

**시험(`PhysicsWeldSceneTests.cpp`·`PhysicsWeldTests.cpp`).** 응답 묶음 참조 수 균형(weld·같은 부분 다시 weld·unweld·삭제 전후 `Stats().responseSets`), 둘 다 닿고 자식만 알림 → 자식 hit, 루트 응답 변경의 접촉 cache 무효화(놓인 compound가 바닥을 지남), shape sweep·overlap의 부분 object type, 자식 object type이 루트와 다를 때 질의 ObjectTypes 필터가 부분마다 갈림(자식 채널만 → 자식 hit, 루트 채널만 → 루트 hit), 채널 질의 응답(자식이 그 채널을 Ignore → 자식 원소를 지나 루트 hit), 시뮬레이션 쌍(자식이 바닥 채널을 Ignore → 자식은 바닥을 지나고 루트는 막힘), 부분 알림 표지(자식만 알림 → 자식 접촉 hit만), unweld 뒤 루트 층 복귀, weld 컴포넌트 응답 setter의 다시 weld.

### 7.1.25 PH6c1 구현 세부(2026-11-28)

메시 로드 시스템은 렌더 세션(2026-11-28 답 — 엔진 런타임 30장의 공용 기능, 렌더는 RS0b에서 같은 시스템에 붙는다)이 이 단계에서 공용 형태로 만들라고 했다. 설계는 [엔진 런타임 33장](../EngineRuntime/33-ComponentAssetLoad.ko.md)이다. 이 단계의 범위:
- EngineAssets: `ComponentAssetLoader`(33.2절 표 전부), 공유 inbox, `ComponentAssetLoaderStats`.
- WorldIntegration: 공개 의존에 EngineAssets. `StaticMeshLoadInfo`·`ReadStaticMeshLoadInfo`, `ApplyLoadedMeshInfo(requested, info)`(옛 `(requested, mesh)` 대체 — 하위 호환 없음), 등록 요청·`SetStaticMesh` 교체·해제 놓기, `IsReadyToStart`, 사본 넣기·지우기의 렌더 상태 갱신과 물리 상태 다시 만들기(33.4절 — 없던 상태도 원하면 만든다). 대기 표지는 loader 항목에서 읽는다(`IsPending`). 물리가 사본의 충돌을 쓰는 것은 PH6c2다.
- Sandbox: 게임 World Subsystem 목록에 `ComponentAssetLoader`를 더한다(호스트가 넣지 않으면 메시가 로드되지 않는다 — Warning 한 번).
- 시험: 엔진 런타임 33.7절 1–8(`MeshLoad_`), 30장 시험의 `ApplyLoadedMeshInfo` 호출을 사본 판으로.

UE와 다른 점: UE는 메시가 하드 참조라 로드 대기가 없다. Rocks는 대기 동안 Actor 시작을 미뤄 같은 시점을 맞추고(ERD78), 로드 실패는 Warning 뒤 메시 없는 컴포넌트로 시작한다(UE의 null 메시와 같다).

### 7.1.26 PH6c2 구현 세부(2026-11-29)

**로드 사본의 충돌 몫.** `StaticMeshLoadInfo`(엔진 런타임 33.5절)가 할당기 생성이 되고 필드 셋을 더한다.
- `collisionElements`: `BodyShapeElement` 배열(scale 전 cm, 메시 공간). UE `CreateGeometry`(`E/Private/PhysicsEngine/Experimental/ChaosInterfaceUtils.cpp:137–229`) 순서대로 구 → 상자 → 캡슐 → 테이퍼드 캡슐이다. 원소 번호(`elementIndex`)가 이 순서다.
- `complexity`: 메시 `CollisionComplexity` 그대로.
- `deferredConvexes`·`deferredCylinders`: 아직 원소로 만들지 않는 형상 수(convex — PH6c3, 실린더 — CY2). (CY2에서 바뀜 — 원기둥 질의·원소를 만든다, Cylinder 형상 4.5절.)

변환(UE `FK…Elem` → 7.1.21절 원소):
- 구: `center`·`radius`.
- 상자: `center`, `rotation`(Rotator 도 → 쿼터니언), `halfExtent = size / 2`.
- 캡슐: `center`, `rotation`, `radius`, `halfHeight = length / 2 + radius`(반구 포함 — UE `FKSphylElem`).
- 테이퍼드 캡슐: `center`, `rotation`, `radius = radius0`, `radius1`, `halfHeight = (length + radius0 + radius1) / 2`.
- 공통: `collisionEnabled`·`contributeToMass`를 옮긴다. `restOffset`은 옮기지 않는다(Chaos 단순 형상 생성이 읽지 않는다 — 한계 없음). 이름은 디버그용이라 옮기지 않는다.

**complexity.** UE는 `bMakeSimpleGeometry = complexity != ComplexAsSimple || 삼각형 메시 없음`이다(`:91`). 삼각형 메시는 PH6d이므로 지금은 네 값 모두 단순 원소를 만든다. `Default`의 프로젝트 기본값(UE `DefaultShapeComplexity`)과 ComplexAsSimple의 단순 원소 빼기는 PH6d가 한다. 사본에는 값을 그대로 둔다.

**컴포넌트.** `StaticMeshComponent::BuildBodyGeometry`가 사본이 있으면 `collisionElements`를 차례로 더한다. 사본이 없으면 원소가 없고 body가 없다(UE의 메시 없는 컴포넌트). 사본이 들어오면 PH6c1의 `RecreateSystemStateNow(Physics)`가 body를 처음 만들거나 다시 만든다. 사본을 지우면 body가 없어진다. `IsZeroExtent`는 재정의하지 않는다(UE와 같다 — 거짓). 미룬 형상이 있으면 사본을 넣은 뒤 컴포넌트마다 Warning이다(종류별 수 — 조용히 빠지지 않는다). 사본은 통지의 임시 값(loader 할당기)이고 `ApplyLoadedMeshInfo(requested, const info&)`가 컴포넌트 할당기 배열로 복사한다(버퍼를 넘겨받지 않는다 — 할당 실패면 사본을 지우고 오류).

**`useDefaultCollision`.** UE는 이 표지가 켜지면 메시 BodySetup `DefaultInstance`의 충돌 값을 쓴다(`StaticMeshComponent.cpp:2175–2189`). Rocks StaticMesh에는 그 값이 아직 없다. 그래서 PH6c4로 미룬다. 그때까지는 컴포넌트 자기 값을 쓴다. UE 새 메시의 기본 profile은 "BlockAll"(`StaticMesh.cpp:9541`)이고 StaticMeshActor가 같은 값을 넣으므로 기본 경우의 결과는 같다.

**시험(`WorldIntegration/Tests/StaticMeshLoadTests.cpp`의 `MeshCollision_` — 로드 시험 장치를 물리 장면과 함께 쓴다. 시험 묶음 의존에 Physics).**
- 사본 변환: 형상 넷과 실린더가 섞인 메시에서 원소 순서·값(반높이·반폭·손 계산 쿼터니언·충돌 켬·질량 포함)·미룬 수·complexity, 다시 읽기의 비움. (CY2에서 바뀜 — 원기둥 질의·원소를 만든다, Cylinder 형상 4.5절.)
- `BuildBodyGeometry`: 사본 없으면 원소 0, 있으면 사본 원소 그대로.
- 물리 장면 World에서 로드: 대기 동안 body 없음 → 통지 뒤 body 생김·line trace hit(상자 윗면) → 다른 메시로 바꾸면 통지 전 body 없음·뒤 새 형상 → 지원 원소 없는 메시면 body 없음 → 메시를 비우면 body 없음.
- 미룬 형상 Warning 수.

### 7.1.27 PH6c3 구현 세부(2026-11-29)

**World.** `BodyGeometryKind::Convex`와 `ConvexHullPoints`(`World/Physics/ConvexHullPoints.h` — 원소 공간 cm 점 배열)를 더한다. `BodyShapeElement::convex`는 `SharedPtr<ConvexHullPoints>`다. 만든 뒤 바꾸지 않는다. 물리 장면이 body 다시 만들기(weld·scale 변경)에 원소 사본을 들고 있으므로 점 버퍼는 공유 소유여야 한다. convex 원소의 `center`·`rotation`은 점에 먼저 적용한다(메시 경로는 0·단위 — 아래).

**Physics(UE `CreateGeometry` convex — `ChaosInterfaceUtils.cpp:249–296`).**
- 점: 원소 변환(`center + rotation·p`)을 적용해 hull을 만들고, 크기 scale(루트 ⊙ relative, 부호 유지, |축| < KindaSmallNumber면 KindaSmallNumber — UE NetScale)은 Jolt `ScaledShape`로 씌운다(UE `TImplicitObjectScaled` — 거울·비균일 scale을 hull이 받는다). 0 축 scale도 납작한 형상을 만든다(점에 곱하면 평면이 되어 hull이 실패하므로 씌운다). scale이 (1, 1, 1)이면 hull 그대로다. 밀도·원소 표지는 안 hull에 둔다(Jolt decorated 형상은 sub-shape user data를 안 형상에서 읽는다).
- 자리: compound 자식 위치는 부분 원점(relative 이동 ⊙ 루트 scale), 회전은 부분 회전이다(UE `ConvexTransform` = (RelativeTM 회전, Scale·RelativeTM 이동, 1)). 루트면 원점·단위다.
- 형상: Jolt `ConvexHullShapeSettings(점, convex radius)`. UE margin은 `min(scale한 점 bounds 크기의 최솟값 · collisionMarginFraction, collisionMarginMax)`다(상자와 같은 설정 — 7.1.15절). Jolt는 scale 전 radius에 최소 |scale|을 곱하므로 radius = margin / 최소 |scale|이다. Jolt가 hull에 맞게 줄인다(반폭 상한).
- 거부: 점 4개 미만·비유한 점·회전 정규화 실패·hull 생성 실패는 `InvalidArgument`이고(한 평면 점은 Jolt가 납작한 hull을 만든다 — 거부하지 않는다), Release 구성은 `Unsupported`다(아래 실행 중 hull 금지). 게임 코드가 실행 중에 만든 점은 쿠킹할 기회가 없으므로 원소에 `runtimeSource`를 켜면(`BodyShapeElement::RuntimeConvex`) Release에서도 만든다([동적 메시](../DynamicMesh/02-Physics.ko.md) 2.2절). 쿠킹 형상이 있거나 convex가 아닌 원소에 켜면 거부다. 거부마다 `LogPhysics` Warning(`Convex collision element with {Points} points was rejected: {Reason}`)을 남긴다. 원인이 body 생성 실패 경로에서 사라지지 않게 한다.
- 질량은 Jolt hull 질량·관성(밀도 규칙은 다른 원소와 같다 — `contributeToMass` 거짓이면 밀도 0). 질의 normal 규칙은 다면체라 상자와 같다(`QueryKindOf`).
- 점 유한성은 hull을 만들 때 본다(거부 Warning). convex는 원소 회전·scale 회전 계산을 하지 않는다(점이 이미 담는다).
- hull은 body를 만들 때마다(크기 변경·인스턴스마다) 새로 만든다. 메시 인스턴스 사이 hull 공유(UE BodySetup 공유 convex)는 쿠킹 형상 너겟과 함께 PH6e에서 한다(7.1.28절).

**WorldIntegration.**
- `ReadStaticMeshLoadInfo(mesh, package, info)`: convex마다 `LoadConvexGeometry(convex, package, …)`로 패키지 bulk를 읽는다(엔진 런타임 33.5절 — 통지 안 복사, 게임 lane IO 대기 없음 — 패키지는 이미 상주). 점은 UE 쿠킹처럼 원소 `transform`(이동·회전·scale)을 곱해 메시 공간으로 굽는다(UE `GetCookInfoConvex` — `BodySetup.cpp:285–296`). 원소는 상자·캡슐 뒤, 테이퍼드 캡슐 뒤에 놓는다(UE 순서 구·상자·캡슐·테이퍼드 캡슐·convex). `transform`이 유효하지 않으면 UE처럼 단위 transform과 Warning이다. bulk 손상은 그 오류로 로드 실패다(Warning, 사본 없음 — 33.4절).
- bulk를 못 읽으면 `LoadConvexGeometry`의 진단(issue·관련 번호)을 Warning으로 남긴다(로드 실패 Warning은 통지가 따로 남긴다).
- 통지는 에셋 범위 안에서 메시의 outermost Package를 찾아 넘긴다.
- `ApplyLoadedMeshInfo`는 원소와 convex 점을 컴포넌트 할당기로 깊게 복사한다. 물리 장면이 원소 사본을 World 끝까지 쥐므로 loader 할당기 버퍼를 넘겨받지 않는다(33.4절 계약). (PH6e2에서 바뀜 — 원천이 컴포넌트 할당기 것이면 포인터를 나눈다, 7.1.30절.)
- **Release 구성(UE Shipping)은 실행 중 hull을 만들지 않는다**(계획 16.4절 — 쿠킹 형상 너겟 PH6e 전까지 convex는 미룬 형상 Warning). Debug·Development는 만든다.

**시험.**
- Physics: convex body(정육면체 점 8개)의 line trace·질량(밀도 × 부피), 음수 scale 거울, 비균일 scale, 0 축 scale(납작한 body), weld 부분의 convex 자리(0이 아닌 center·루트 비균일 scale·relative 회전 — 이중 적용을 가린다), 점 3개·비유한 점 거부와 거부 Warning 수, 한 평면 점의 납작한 body. Release는 body 없음.
- WorldIntegration: 사본 변환(점 수·transform 굽기·테이퍼드 캡슐 뒤 순서), convex가 있는데 package 없음 거부, 로드 뒤 convex body trace hit, bulk 손상 로드 실패(Warning 둘).

### 7.1.28 PH6c4 구현 세부(2026-12-01)

UE 근거: `UStaticMeshComponent::UpdateCollisionFromStaticMesh`(`StaticMeshComponent.cpp:2175–2190` — `OnRegister`·메시 컴파일 끝에서 부른다), `FBodyInstance::UseExternalCollisionProfile`·`GetCollisionProfileName`·`LoadProfileData`(`BodyInstance.cpp:718–727, 835–841, 4512–4531`), `InvalidateCollisionProfileName`(`:555–568` — 사용자 지정 setter가 외부 참조를 지운다), 새 메시 기본 profile "BlockAll"(`StaticMesh.cpp:9541`).

**Collision.** `BodyCollisionDefaults`(`Collision/BodyCollisionDefaults.h` — UE BodySetup `DefaultInstance` 가운데 외부 profile이 쓰는 넷): `profileName`(String, 기본 "BlockAll"), `collisionEnabled`(QueryAndPhysics), `objectType`(WorldStatic), `customResponses`(`Array<ChannelResponse>` — BodySettings와 같은 차이 칸). `ResolveCollision(table, defaults)` 오버로드는 이름이 표에 있으면 그 profile, 아니면 세 값이다(BodySettings 판과 같은 규칙 — 표에 없는 이름의 UE 처리는 World `UseExternalCollision`이 한다). 기존 BodySettings 판과 같은 내부 함수를 쓴다.

**Mesh.** `StaticMesh::defaultCollision`(`BodyCollisionDefaults`, 쿠킹 데이터 — UE BodySetup은 쿠킹에 남는다). 새 필드는 stable ID 등록(`ids add --field`)과 TestContent 재쿠킹이 필요하다(Mesh 세션 협의). UnrealExchange는 UE `BodySetup.DefaultInstance`의 `CollisionProfileName`·`CollisionEnabled`·`ObjectType`·`CollisionResponses`를 읽어 채운다(교환 세션 몫 — 없으면 기본값). 값 이름은 UE에서 접두만 뗀 Rocks enum 이름이다(`ECC_WorldStatic` → `WorldStatic`, `ECC_GameTraceChannel1` → `GameTraceChannel1`, `ECR_Block` → `Block`, `CollisionEnabled`는 UE 덤프 이름 그대로). 응답 배열(UE `FResponseChannel` {Channel FName, Response})은 채널 이름을 문자열 그대로 `customResponses`에 옮긴다. 사용자 채널은 프로젝트 Collision 설정이 붙인 표시 이름으로 해석된다(`CollisionProfileTable::FindChannel` — enum 이름도 받는다). 해석 때 표에 없는 이름은 건너뛰므로 교환은 이름을 거르지 않는다. 빈 profile 이름은 Rocks에서 만든 에셋의 기본값 "BlockAll"이다. UE `FBodyInstance` 기본 이름은 "Custom"이므로 교환은 덤프의 이름을 늘 적는다(BodySetup이 없으면 기본값 "BlockAll" — UBodySetup 생성자).

**World.** `PrimitiveComponent::UseExternalCollision(defaults)`(공개 — UE `UseExternalCollisionProfile` → `LoadProfileData`). UE는 외부 값을 인스턴스 필드에 복사하므로 Rocks도 자기 값으로 들인다(참조를 쥐지 않는다): 이름이 표의 profile이면 이름(redirect 뒤)과 profile 값(bodySettings 사용자 지정 칸 — UE `ReadConfig`), "Custom"이면 이름 "Custom"과 세 값, 표에 없는 이름이면 그 이름과 자기 값이다(Warning `CollisionProfileMissing`). UE는 `InvalidateCollisionProfileName`으로 이름을 "Custom"으로 바꾸지만 Rocks는 등록 때의 없는 profile 규칙(이름을 두고 알린다 — CollisionData 5절)을 따른다. 그래야 설정 문맥이 없는 World(빈 표)에서도 이름이 바뀌어 저장되지 않는다. 바뀐 값은 `UpdateBodyCollision`으로 body에 반영한다. 할당 실패면 값 유지. 들인 값은 자기 값이라 사용자 지정 setter·`GetBodySettings`·profile 이름 setter가 따로 처리할 것이 없다.

`PrimitiveComponent::SetBodySettings(settings)`는 body 값을 통째로 넣는다(UE `FBodyInstance::CopyBodyInstancePropertiesFrom`. 식생 타입이 가진 body 값을 표시 컴포넌트로 옮길 때 쓴다). 값은 복사하고, 편집과 같이 범위를 맞춘 뒤 profile(또는 메시 기본 충돌)의 값을 다시 옮긴다. 그래서 충돌 profile을 바꾸려면 이름을 먼저 정한다. 등록된 컴포넌트는 body를 새로 만든다. 값이 같으면 아무것도 하지 않는다. 유한하지 않은 값은 `InvalidArgument`이고, 할당에 실패하면 값이 그대로다.

**WorldIntegration.** `StaticMeshLoadInfo::defaultCollision` 사본(컴포넌트 할당기로 복사, `BodyCollisionDefaults::Reset`으로 비운다). `ApplyLoadedMeshInfo`가 `useDefaultCollision_`이면 `UseExternalCollision`을 부른다(UE `UpdateCollisionFromStaticMesh` — UE는 `OnRegister`·메시 컴파일 끝, Rocks는 메시가 비동기로 들어오므로 사본 넣기가 그 자리다. 다시 등록하면 다시 요청·넣기라 UE처럼 다시 들인다). 실패하면 Warning이다. 표지 setter만으로는 바로 적용하지 않는다(다음 사본 넣기 때 — UE도 등록 때만). 사용자 지정 setter는 표지를 그대로 두고(UE와 같다) profile 이름 setter가 표지를 끈다. `SupportsDefaultCollision`(컴포넌트 BodySetup = 메시 BodySetup)은 Rocks에서 늘 참이다(컴포넌트 BodySetup 대체가 없다).

**메시 인스턴스 hull 공유는 PH6e로 옮긴다**(쿠킹 형상 너겟이 메시 쪽 공유 형상을 들고 온다 — 실행 중 hull은 Debug·Development 편의라 인스턴스마다 만든다).

**시험.**
- Collision: 오버로드 — 빈 이름("BlockAll"), 표의 이름, 없는 이름(세 값·profileMissing), "Custom". 복사는 target 할당기.
- World: `UseExternalCollision` — 표의 profile(이름·값 복사), "Custom"(세 값), 없는 이름(그 이름·자기 값·Warning 하나), 빈 이름.
- WorldIntegration: 켠 컴포넌트가 메시 값을 들이고 body object type이 바뀐다(질의 필터로 가름), 끈 컴포넌트는 자기 값, 사용자 지정 setter는 들인 값에서 출발(표지 유지), 표에 없는 메시 이름은 자기 값, 로드 뒤 켠 표지는 다음 사본 때, profile 이름 setter가 표지를 끈다.

### 7.1.29 PH6d 구현 세부(2026-12-01)

UE 근거: 형상 질의 표지(`FBodyInstance::BuildBodyFilterData` — `BodyInstance.cpp:4846–4877`: 단순 형상은 SimpleCollision, `SimpleAsComplex`면 ComplexCollision도, 삼각형 메시는 ComplexCollision, `ComplexAsSimple`이면 SimpleCollision도), 질의 쪽(`PhysicsInterfaceUtils.cpp:16` — `bTraceComplex`면 ComplexCollision 표지 형상만), 형상 만들기(`ChaosInterfaceUtils.cpp` — `bMakeSimpleGeometry = complexity != ComplexAsSimple || 삼각형 없음`, 삼각형은 `SimpleAsComplex`가 아니면 만들고 시뮬레이션은 `ComplexAsSimple`일 때만), 렌더 메시 삼각형 순서 교환(`StaticMesh.cpp:9343` `bFlipNormals`), Shape 컴포넌트 BodySetup은 `CTF_UseSimpleAsComplex`. 프로젝트 기본(`DefaultShapeComplexity`)은 UE 기본값 `SimpleAndComplex`로 둔다(설정은 필요할 때 Physics 설정에 더한다).

**하위 단계.**

| 단계 | 내용 |
|---|---|
| PH6d1a | World 삼각형 메시 원소·원소 질의 역할, Physics Jolt `MeshShape`·질의 역할 필터·컴포넌트 형상 질의에서 complex 전용 원소 빼기, PA06·PA09(메시)·PA11 |
| PH6d1b | StaticMesh 삼각형 읽기(`lodForCollision` 렌더 LOD bulk, 충돌 켠 섹션, v0·v1 교환)와 `complexity` 분기(동적 body의 `ComplexAsSimple`은 진단 뒤 `SimpleAndComplex`) |
| PH6d2 | MTD의 complex 하위 형상 거르기(7.1.14절 한계), 삼각형 뒷면 모드(7.1.7절 한계) |

**PH6d1a World.**
- `BodyGeometryKind::TriangleMesh`와 `TriangleMeshData`(`World/Physics/TriangleMeshData.h` — 원소 공간 cm 정점 배열, 삼각형 index 배열(3의 배수), 기하 앞면 순서 `Cross(b − a, c − a)` — 어댑터 경계 4절). convex처럼 만든 뒤 바꾸지 않고 `SharedPtr`로 나눠 쥔다. `BodyShapeElement::TriangleMesh(points)`.
- `BodyShapeElement`에 질의 역할 `simpleQuery`·`complexQuery`(기본 둘 다 참 — Shape 컴포넌트의 `SimpleAsComplex`, 지금 동작 그대로). 메시 컴포넌트가 complexity로 정한다(PH6d1b).

**PH6d1a Physics.**
- 형상: 점에 원소 변환을 적용하고 크기 scale은 convex처럼 `ScaledShape`로 씌운다(Jolt 메시는 음수 scale을 inside-out으로 다룬다 — PA11). `MeshShapeSettings`(정점·삼각형 그대로 — 축 사상 A는 행렬식 +1이라 앞면 순서를 보존한다). Release 구성은 실행 중 메시 형상을 만들지 않는다(convex와 같은 `Unsupported` 거부·Warning — 쿠킹 형상 PH6e). 정점 3개 미만·index 수가 3의 배수가 아님·범위 밖 index·비유한 정점·Jolt 실패는 `InvalidArgument` 거부와 Warning이다.
- 질량: 삼각형 메시는 부피가 없어 밀도를 두지 않는다(Jolt `MeshShape` 질량 0 — 정적·Kinematic만 시뮬레이션에 쓰므로 body 질량은 다른 원소·대체값 규칙 그대로).
- 잎 user data에 질의 역할 bit(56 단순, 57 complex)를 더한다. 질의 필터(`ElementQueryFilter`)는 `traceComplex`면 complex bit, 아니면 단순 bit가 있는 잎만 통과시킨다(UE 형상 표지 판정). 잎이 아닌 형상은 지금처럼 통과다.
- 컴포넌트 자기 형상 질의(sweep·overlap·MTD의 질의 형상)는 단순 역할이 없는 원소와 삼각형 메시 원소를 뺀다(UE 컴포넌트 질의는 단순 형상 — Jolt는 메시를 질의 형상으로 쓸 수 없다).
- 질의 normal 규칙(`QueryKindOf`)은 삼각형 메시를 상자 규칙(다면체 면 법선)으로 둔다.
- 자리: convex처럼 점이 원소 변환을 이미 담으므로 compound 자식 자리는 부분 원점·부분 회전이다(원소 회전·중심을 다시 적용하지 않는다).
- 시뮬레이션: 단순 역할이 없는 잎(complex 전용 메시)은 시뮬레이션 접촉을 만들지 않는다(UE trimesh는 `ComplexAsSimple`일 때만 시뮬레이션). 메시끼리 쌍은 버린다(Jolt `CollisionDispatch` 미지원 — UE Chaos도 trimesh끼리 없다). 동적 body가 단순 역할 메시를 가지면 만들 때·Dynamic 전환 때 Warning이다.
- Jolt가 퇴화·중복 삼각형을 버리면(`MeshShapeSettings::Sanitize`) 버린 수를 Warning으로 남긴다.

**PH6d1a 시험.** PA06(삼각형 A(100,0,0)·B(100,10,0)·C(100,0,10), (0,2,2)에서 +X ray — 앞면 hit, 거리 100, normal (−1,0,0)), PA11(scale (1,−1,1), (0,−2,2)에서 +X — 앞면 hit, normal (−1,0,0)), PA09(지역 원점에서 10⁹ cm 떨어진 곳의 PA06), 질의 역할(단순 전용 원소는 `traceComplex` 질의에 안 맞고 complex 전용 원소는 단순 질의에 안 맞는다), Kinematic 삼각형 메시 body, 잘못된 삼각형 거부(Warning). 장면 시험은 뒷면 무시 ray로 앞면을 가리고 뒤에서 쏜 ray가 맞지 않음을 본다(PA06·PA11). 원소 center·rotation(거울 scale 포함)을 한 번만 굽는지, 메시가 질량·질량 중심에 들지 않는지(메시만이면 UE 대체 질량), 컴포넌트 sweep이 메시를 쓰지 않는지.

**PH6d1b 메시 삼각형 읽기(WorldIntegration `ReadStaticMeshLoadInfo`).**
- 읽을지: complexity(`Default`는 프로젝트 기본 `SimpleAndComplex`)가 `SimpleAsComplex`이고 단순 형상(구·상자·캡슐·테이퍼드 캡슐·convex — 미룬 convex 포함, UE `SimpleShapeCount`)이 있으면 읽지 않는다(UE `bMakeComplexGeometry`).
- 어디서: `lodForCollision`을 [0, LOD 수 − 1]로 자른 렌더 LOD의 bulk(UE `GetPhysicsTriMeshData`). 충돌 켠 섹션(`enableCollision`)의 삼각형만, 정점은 LOD의 Float3 위치 전부(쓰지 않는 정점은 Jolt가 버린다). 삼각형마다 v0·v1을 바꿔 기하 앞면 순서로 둔다(UE `bFlipNormals` — `StaticMesh.cpp:9343`, PA06). 충돌 켠 삼각형이 없으면 삼각형이 없다.
- 검사: 먼저 `ValidateStaticMeshRenderData`(렌더 데이터 전체 — 충돌 LOD가 아닌 LOD의 손상도 로드 실패다, 렌더 연결이 같은 검사로 거부한다), bulk를 읽은 뒤 `ValidateStaticMeshIndices`. 손상은 그 오류와 Warning(손상 LOD·항목과 읽던 충돌 LOD) — convex bulk처럼 로드 실패. package가 없으면 `InvalidArgument`.
- 미룸(사본에 이유 `TriangleMeshDeferral`를 남기고 넣은 컴포넌트마다 Warning — 7.1.26절 미룬 형상과 같다): Release 구성(실행 중 메시 형상 없음 — 쿠킹 형상 PH6e), 스트리밍 LOD bulk(`Package::BulkBytes`가 `Unsupported` — 메모리에 없다, 범위 읽기·쿠킹 형상은 PH6e), stream 없는 LOD(장치 없는 프로파일 쿠킹 — 전용 서버의 complex 충돌은 쿠킹 형상 PH6e), 렌더 LOD 없음(에디터 패키지 — 원본에서 쿠킹하는 것은 PH6e). 미루면 `SimpleAndComplex`·`ComplexAsSimple` 메시는 `traceComplex` 질의에 맞는 형상이 없다(Warning이 알린다).
- 사본: `StaticMeshLoadInfo::triangles`(`SharedPtr<TriangleMeshData>`, 메시 공간 cm)와 `deferredTriangles`. 컴포넌트 사본은 convex처럼 컴포넌트 할당기로 깊게 복사한다(인스턴스 사이 공유는 PH6e — PH6e2에서 포인터 공유로 바뀜, 7.1.30절).
- 아직 없는 UE 기능(PH6e와 함께): 다른 메시를 complex 충돌로 쓰기(`ComplexCollisionMesh` — 에디터 전용 값으로 보존), 삼각형별 물리 재질(면 `MaterialIndices`).

**PH6d1b complexity 분기(`StaticMeshComponent::BuildBodyGeometry`).** 쓰임 c(`Default`는 `SimpleAndComplex`)로 원소 질의 역할을 정한다(UE `BuildBodyFilterData` — `BodyInstance.cpp:4871–4877`).
- 단순 원소: `simpleQuery` 참, `complexQuery`는 c가 `SimpleAsComplex`일 때만(UE `SimpleShapeFilterData`).
- 삼각형 메시 원소(삼각형이 있을 때): `complexQuery` 참, `simpleQuery`는 c가 `ComplexAsSimple`일 때만(UE `ComplexShapeFilterData`) — 단순 역할이 없으면 질의 전용(PH6d1a 시뮬레이션 규칙).
- `ComplexAsSimple`이고 삼각형이 있으면 UE는 단순 형상을 만들지 않는다(`bMakeSimpleGeometry`). Jolt `MeshShape`는 동적 body에서 시뮬레이션하지 않으므로(어댑터 경계 4절) 원소 운동 규칙 `BodyElementMotionRule`을 둔다: 단순 원소는 `DynamicOnly`(Dynamic body에서만 질의·시뮬레이션·질량에 든다), 메시는 `NoSimpleWhenDynamic`(Dynamic body에서는 단순 역할이 없다). 그래서 정적·Kinematic body는 UE와 같고, Dynamic body는 단순 형상이 시뮬레이션한다(UE는 Chaos 동적 trimesh로 시뮬레이션하고 PIE 경고 `SimComplexAsSimple` — `BodyInstance.cpp:2702`).

**PH6d1b Physics 운동 규칙.**
- 형상 빌더(`MakeBodyShape`)가 body 운동으로 실효 역할(`EffectiveElementRoles` — 질의 bit·잎 단순 역할·질량 밀도)을 정한다. weld 부분도 루트 body 운동을 따른다(같은 body).
- `SetBodyMotion`이 Dynamic과 그 밖 사이를 바꾸면 규칙 원소가 있는 body는 형상을 다시 만든다(`ShapeChange::Motion` — 깨우지 않고(깨움은 전환의 wake가 정한다) 질량을 늘 다시 계산한다, `updateMassWhenScaleChanges`와 무관). Dynamic으로 갈 때는 운동 종류를 바꾸기 전에 바꾼다. 실패하면 이전 형상을 두고 Warning `BodyShapeRebuildFailed`.
- 규칙 원소가 있는 body가 Dynamic으로 만들어지거나 바뀌거나 weld·크기 변경되면 Warning이다(UE PIE 경고에 대응): 단순 형상이 메시 대신 시뮬레이션한다, 또는 단순 형상이 없어 시뮬레이션 충돌이 없다.

**PH6d1b 시험.** 렌더 LOD(섹션 둘 — 하나는 충돌 끔, 16비트·32비트 index)에서 읽은 정점·index(v0·v1 교환·끈 섹션 제외·`lodForCollision` 끝 너머·음수 자름), complexity 넷(`Default`·값 `SimpleAndComplex` 같음)의 역할(단순·complex trace가 맞는 원소 — 상자 + PA06 메시), `SimpleAsComplex`에 단순 형상이 없으면 메시를 읽음, 손상 index(로드 실패·Warning), stream 없는 LOD 미룸(Warning — 스트리밍 LOD 미룸은 시험 rig에 sidecar 출력이 없어 범위 읽기를 하는 PH6e에서 시험), `ComplexAsSimple`의 시뮬레이션 켬·끔(역할 바뀜·물리 Warning 하나)과 처음부터 Dynamic(단순 형상 있음·없음 Warning). 장면: 운동 규칙 원소의 질의·질량(크기 변경 질량 끔이어도 다시 계산)·깨우지 않음, weld 자식이 루트 운동을 따름.

**PH6d2 MTD 역할 거르기.** `ComputePenetration`(UE `ComputePenetration` → `FBodyInstance::OverlapTest(…, bTraceComplex = false)` → `Overlap_GeomInternal` — `PhysInterface_Chaos.cpp:1114–1176`)은 대상 body의 단순 역할 잎만 본다(실효 역할 — 운동 규칙 적용 뒤). Jolt `TransformedShape::CollideShape`에 잎 표지의 단순 bit를 보는 `ShapeFilter`를 준다. complex 전용 메시는 MTD에 들지 않고, `ComplexAsSimple` 메시(Kinematic·정적)는 든다(Jolt 볼록 대 메시 충돌).

**PH6d2 삼각형 뒷면 모드.** UE는 메시 BodySetup의 `bDoubleSidedGeometry`가 거짓이면 trimesh에 `CullsBackFaceRaycast`를 켠다(`ChaosInterfaceUtils.cpp` `SetCullsBackFaceRaycast(!bDoubleSided)`): ray와 길이 있는 sweep은 뒷면(방향 · 앞면 법선 > 0) 삼각형을 건너뛴다(`TriangleMeshImplicitObject.cpp:169·221`, sweep은 길이 0이면 거르지 않음 — `:1771`). overlap·MTD는 거르지 않는다. 양면 메시의 뒷면 ray hit 법선은 ray를 마주 보게 뒤집는다(`Triangle.h` `OutN *= Sign(Den)`).
- World: `BodyShapeElement::doubleSided`(삼각형 메시만 뜻이 있다, 기본 거짓 — UE 기본). StaticMesh `doubleSidedGeometry`를 로드 사본(`StaticMeshLoadInfo::doubleSidedGeometry`)으로 옮겨 메시 원소에 둔다.
- 잎 user data bit 58 삼각형 메시, bit 59 양면(단면 거르기 = 삼각형이고 양면 아님, 양면 뒷면 ray hit는 법선 뒤집기 — 둘 다 필요하다).
- Jolt 설정은 질의마다라 삼각형 뒷면은 늘 모으고(`mBackFaceModeTriangles`·`mBackFaceMode` = `CollideWithBackFaces`) 수집기가 거른다: ray는 수집기 문맥(`TransformedShape`)에서 잎 표지와 월드 앞면 법선을 읽어 뒷면이면 `cullsBackFaces` 잎을 버리고, 양면 잎은 hit 법선을 뒤집는다. sweep은 Jolt `ShapeCastResult::mIsBackFaceHit`가 참인 `cullsBackFaces` 잎을 버린다. 길이 0 sweep·overlap·MTD는 모두 모은다.
- 시뮬레이션 접촉의 메시 뒷면은 Jolt 기본 그대로다(UE `p.Chaos.Collision.ConvexTriMeshBackFaceCull`에 대응하는 설정은 필요할 때).
- 한계: UE sweep은 앞면 법선과 거의 나란한(|N̂·D| < 1e-4) 삼각형도 시작 겹침이 아니면 건너뛰지만(`TriangleMeshImplicitObject.cpp:1427–1491`) Jolt는 N·D > 0만 뒷면으로 본다. 구·캡슐 sweep이 메시에 맞을 때의 `impactNormal`은 개정 140에서 삼각형 면 법선으로 고쳤다(4.5.1절).

**PH6d2 시험.** MTD(메시 앞쪽 — 뒷면 모드와 섞이지 않게): complex 전용 메시와 겹친 구는 MTD 없음, 단순 역할 메시와 겹친 구는 MTD 있음. 뒷면(단면·양면 × 거울 scale): 단면 메시는 뒤에서 쏜 ray(First·All)·sweep이 맞지 않고 그 뒤 다른 형상에 맞는다(가려지지 않음), 양면 메시는 뒤에서 맞고 ray 법선이 ray를 마주 본다(All도), 뒷면에 겹쳐 시작한 sweep은 단면이면 지나가고 양면이면 시작 겹침, 길이 0 sweep·overlap·MTD는 단면 메시 뒤쪽에서도 겹친다. StaticMesh `doubleSidedGeometry`가 원소로 옮겨진다.

### 7.1.30 PH6e 구현 세부(2026-12-01)

**하위 단계.** PH6e도 크기로 나눈다(앞 단계와 같은 이유 — "순서대로").

| 단계 | 내용 |
|---|---|
| PH6e1 | 장면 공유 형상(hull·삼각형 메시 — 원천 동일성 키, body별 감싸기 표지), 공유 형상 캐시 수명 |
| PH6e2 | StaticMesh 인스턴스 사이 충돌 사본 공유(UE BodySetup 공유 — 같은 에셋 객체를 읽은 컴포넌트가 원천 하나를 나눈다, 엔진 런타임 33장) |
| PH6e3 | 쿠킹 형상 너겟(계획 16.4절 cook — PC05: Jolt 판·commit·cook parameter·adapter schema·축 사상·단위 변환 판 불일치 거부), Release의 hull·메시. 둘로 나눈다: PH6e3a 물리 쿠킹·복원(형식 식별, 쿠킹 API, 원소의 쿠킹 형상, 불일치 거부), PH6e3b StaticMesh 쿠킹·로드(쿠킹 패키지 속성, 쿠킹 처리기·너겟, 로드 경로, Release 연결) |
| PH6e4 | 미룬 삼각형: 스트리밍 LOD(범위 읽기), stream 없는 LOD(전용 서버), 렌더 LOD 없는 에디터 패키지 |
| PH6e5 | 다른 메시를 complex 충돌로 쓰기(`ComplexCollisionMesh` — PH6e5a). 삼각형별 물리 재질은 물리 재질 에셋이 있어야 하므로 물리 재질 에셋 단계(PH7)로 옮긴다(2026-12-02) |

UE 근거: `ChaosInterface::CreateGeometry`(`ChaosInterfaceUtils.cpp:264–326`)는 단순 형상(구·상자·캡슐)을 body마다 새로 만들고, convex(`GetChaosConvexMesh`)·삼각형 메시(`TriMeshGeometries`)는 BodySetup이 쥔 공유 implicit을 scale 1이면 `TImplicitObjectInstanced`, 아니면 `TImplicitObjectScaled`로 감싸 body마다 쓴다(margin은 감싸기에 — "inner convex는 공유한다").

**PH6e1 공유 형상.**

- 공유 대상: hull과 삼각형 메시의 안쪽 Jolt 형상(만들기 비용이 큰 것 — UE와 같다). 구·상자·캡슐·테이퍼드 캡슐은 body마다 만든다(2.4절 개정 — 크기가 값에 들어 있어 공유 이득이 없고 표지를 잎에 둔다).
- 키: 원천 객체 동일성(원소의 `SharedPtr<ConvexHullPoints>`·`SharedPtr<TriangleMeshData>` 주소 — 캐시 항목이 그 `SharedPtr`를 쥐어 주소가 재사용되지 않는다), 원소 center·rotation(bit 값 — 점에 굽는다), hull은 Jolt convex radius(bit 값 — scale에 따른 UE margin을 scale 전 공간으로 나눈 값, 7.1.27절)와 밀도(질량에 넣는지 — Jolt 밀도가 안쪽 hull에 있다). 메시는 scale이 키에 없다(scale은 감싸기). 원천 값은 physics에 넘긴 뒤 바꾸지 않는다(계약 — 같은 주소면 같은 내용).
- 감싸기: 공유 안쪽 형상은 늘 body마다 `ScaledShape`로 감싼다(scale 1도 — UE `TImplicitObjectInstanced`). 원소 표지(원소 번호·부분·충돌 켬·질의 역할·삼각형·양면 — 7.1.21·7.1.29절)는 감싸기 user data에만 두고 공유 안쪽은 0이다. Jolt는 감싸기와 compound 자식 수준에서 형상 필터를 부르므로(`ScaledShape.cpp:124–150`, `CollisionDispatch.h:38·58`) 필터는 감싸기 표지를 본다(안쪽 0은 통과). hit의 하위 형상 표지는 Jolt `GetSubShapeUserData`(잎 값)가 아니라 Rocks `ElementUserDataAt`이 루트에서 compound(`GetSubShapeIndexFromID`)·감싸기(`GetInnerShape`)를 따라 내려가며 처음 만나는 표지 bit가 있는 user data다. 시뮬레이션 필터의 weld 부분 층 쌍 판정(7.1.24절)은 두 쪽 표지가 한 호출에 필요한데, Jolt dispatch는 상대가 표지 없는 단계(compound·감싸기)일 때 감싸기를 먼저 벗기므로(`RegisterTypes.cpp:107–131` — `ScaledShape` 등록이 나중이라 `(Scaled, *)` 칸을 덮는다) 표지 없는 잎은 body 루트에서 하위 형상 경로로 감싸기 표지를 찾는다(compound·감싸기 단계는 다음 단계로 미룬다).
- 캐시: 장면마다 하나(`SharedShapeCache` — 게임 스레드 전용, 장면과 같다). 항목은 원천 `SharedPtr`와 안쪽 형상 `RefConst`다. body 형상을 만들 때 찾고 없으면 만들어 넣는다(만들기 실패는 넣지 않는다).
- 수명(7.1.1절 PH6 재검토 결정): 항목은 쓰는 body가 있는 동안 산다. body 파괴·형상 교체(크기·운동 규칙·weld·형상 값)·만들기 실패 뒤 그 body가 쓰던 키마다 안쪽 형상의 참조가 캐시 하나뿐이면 지운다(전체 순회 없음 — body 원소 수만큼). 장면을 해제하면 남은 항목도 놓는다(계획 16.4절 순서: 장면 해제 → 공유 형상 해제 → 프로세스 공유 자원 해제). 장면 사이(Tryout 둘)는 공유하지 않는다(쿠킹 형상 PH6e3도 장면마다 복원).
- 같은 원천을 쓰는 body끼리 형상 교체가 서로 영향을 주지 않는다(안쪽은 불변 — 밀도는 키).

**PH6e1 시험.** 같은 메시 원천 body 둘은 항목 하나, 다른 scale의 메시는 같은 항목, 한 body의 같은 원천 원소 둘도 항목 하나, 다른 scale의 hull은 radius가 같으면 하나·다르면 둘, 질량 넣음·안 넣음 hull은 항목 둘, body 하나 파괴 뒤 남음·모두 파괴 뒤 0, 크기 변경·운동 규칙 전환(`NoSimpleWhenDynamic`) 뒤 메시 항목 재사용(수 그대로), 형상 값 교체는 옛 항목을 지움, 만들기 실패(형상 거부·Jolt body 수 초과) 뒤 0, 형상 값 교체 실패는 옛 항목만 남음. 질의 역할·양면 표지가 같은 원천에서도 body별. weld 부분 응답 Ignore가 hull 바닥(단독·여러 원소 body)에서도 지켜짐. 질의: 원천을 나눈 body 둘이 원소 번호가 달라도(단독 메시 0, 상자 뒤 메시 1) hit 원소 번호·컴포넌트가 각자 값, 질의 역할·양면 표지도 body별. 질량: 공유 hull body의 질량이 같은 크기 상자 body와 같고, 질량 안 넣는 hull body는 UE 대체 질량이다.

**PH6e2 인스턴스 사이 사본 공유(2026-12-02).** PH6e1 캐시는 원천 주소가 같아야 맞는데, 컴포넌트마다 메시를 따로 읽고 convex 점·삼각형을 컴포넌트 할당기로 깊게 복사해 같은 메시를 쓰는 컴포넌트끼리도 원천이 달랐다(장면 공유가 한 body 안에서만 맞음).

- UE 근거: 컴포넌트의 BodySetup은 메시의 것 하나다(`UStaticMeshComponent::GetBodySetup` — `StaticMeshComponent.cpp:1314–1328`, `GetStaticMesh()->GetBodySetup()`). 같은 메시 인스턴스는 BodySetup의 convex·삼각형 implicit을 나누고(위 UE 근거) 컴포넌트 값(scale·질의 역할·충돌 값)만 body별이다.
- Rocks: 같은 에셋 객체를 읽은 통지들이 로드 사본 하나를 나눈다(엔진 런타임 33.5절 공유 값, ERD81). 처음 통지가 `StaticMeshLoadInfo`를 읽어 loader 공유 값으로 넣고, 뒤 통지는 그것을 찾아 읽기를 건너뛴다. 컴포넌트는 사본을 넣을 때 원소 배열·기본 충돌 값만 자기 할당기로 복사하고 원천(`SharedPtr<ConvexHullPoints>`·`SharedPtr<TriangleMeshData>`)은 컴포넌트 할당기 것이면 포인터를 그대로 나눈다(원천은 만든 뒤 바꾸지 않는 계약, 7.1.30절 키). 다른 할당기 것(호출자 지역 할당기로 만든 사본 — 시험·도구)이면 지금처럼 깊게 복사한다(원천 수명이 그 할당기에 묶이지 않게). 그래서 같은 메시 컴포넌트들의 body가 PH6e1 캐시 항목 하나를 쓴다.
- 원천 할당기: 공유 사본은 loader 할당기(World Subsystem 할당기 = World 할당기)다. World 할당기는 World보다 오래 살므로 loader가 먼저 사라져도 컴포넌트·물리 장면이 쥔 원천은 유효하다(PH6c2의 깊은 복사 이유가 사라진다).
- 키·수명: (대표 에셋 객체 handle, 값 타입). 에셋을 다시 로드하면 객체 handle이 바뀌어 새 값이다. 값은 그 객체 lease를 쥔 loader 항목이 하나라도 있는 동안 산다(UE BodySetup이 메시와 함께 사는 것과 같은 자리 — 마지막 항목이 놓이면 값을 놓는다. 컴포넌트가 이미 가져간 원천은 컴포넌트가 쥔 동안 산다).
- 실패 통지(로드 실패·읽기 실패)는 공유하지 않는다(통지마다 그 오류 — 읽기 실패 값을 넣지 않는다). 공유 값 넣기가 실패하면(할당 실패) Warning을 남기고 읽은 사본으로 계속한다(그 통지만 공유 못 함).
- 미룬 형상 Warning(convex·실린더·삼각형)·로드 실패 Warning은 지금처럼 넣은 컴포넌트마다 남는다. 읽기 중 Warning(convex bulk 손상·convex transform 무효로 단위 transform)은 읽기 한 번에 하나다(공유되면 메시 객체마다 한 번). (CY2에서 바뀜 — 원기둥 질의·원소를 만든다, Cylinder 형상 4.5절.)
- 공유 사본에는 메시 객체마다 정해지는 바꾸지 않는 값만 둔다. 렌더 몫(RS0b)이 컴포넌트별 lease 복제본·바뀌는 상태를 더할 때는 공유 사본이 아니라 컴포넌트가 넣을 때 만든다(엔진 런타임 33.5절 — 렌더 세션에 알림).

**PH6e2 시험.** loader 공유 값 규칙(`SlotProbe` 통지): 같은 에셋 두 slot은 값 하나(뒤 통지가 찾음), 다른 타입 키는 못 찾음, 같은 키 두 번 넣기 `AlreadyExists`, 한 slot을 놓아도 값이 남고 모두 놓으면 0, 교체(같은 slot 다른 에셋 요청)는 옛 객체 holder를 놓음(마지막이면 값도), 실패 통지는 넣기 `InvalidArgument`, 자기 slot을 놓은 통지 안의 넣기는 `NotFound`, ReleaseAll도 놓음. 메시: 같은 메시 컴포넌트 둘(convex 메시·삼각형 메시 각각)은 공유 값 하나, 원천 포인터가 같고 물리 장면 공유 형상 항목이 메시마다 하나, 공유 실패 Warning 없음(Warning 수가 컴포넌트별 미룸 Warning뿐 — Release에서도 공유 증거), 하나를 파괴해도 남고 모두 파괴하면 공유 값·공유 형상 0, 그 뒤 같은 메시를 다시 넣으면 새로 읽음(공유 값 하나·body). convex 손상 메시 둘은 공유 값 0·컴포넌트마다 손상·로드 실패 Warning. Release 구성은 convex·삼각형을 읽지 않으므로 공유 형상 0(공유 값은 그대로 메시마다 하나).

**PH6e3a 물리 쿠킹·복원(2026-12-02).** 쿠킹 형상은 hull·삼각형 메시의 안쪽 Jolt 형상을 쿠킹 때 Jolt 이진 직렬화(`Shape::SaveBinaryState` — 어댑터 경계 10.1절)로 굽고, 실행 중에는 그 byte를 복원해 만들기(hull 계산·BVH 구축)를 건너뛴다. UE는 BodySetup의 쿠킹 데이터(`CookedFormatData` — 물리 형식 이름별)를 쓰고 없을 때만 실행 중 쿠킹한다(에디터).

- 형식 식별 `CookedShapeFormat`(Collision 모듈 — 중립 값 struct, 쿠킹 패키지 속성이 된다 PH6e3b): `libraryVersion`(Jolt `JPH_VERSION_ID` — 판과 기능 bit: double 위치·결정성·객체 스트림 등 직렬화에 영향을 주는 build 정의), `libraryCommit`(원본 commit 앞 64 bit — `cf16769bb0ede9c4`), `libraryPatch`(Rocks 수정 판 — `Rocks.patch` 중 형상 직렬화·형상 생성에 닿는 수정을 바꾸면 올린다. 접촉 충격량 읽기·constraint motor 한도(PH8c) 같은 solver 수정은 쿠킹 형상과 무관해 올리지 않는다), `schema`(어댑터 쿠킹 schema — 직렬화 대상·hull·메시 Jolt 설정 값·byte 배치가 바뀌면 올린다), `axisMapping`(축 사상 판 — 축 A), `unitConversion`(단위 변환 판 — cm → m), cook parameter(`collisionMarginFraction`·`collisionMarginMax` — hull convex radius를 정하는 물리 설정, bit 비교). 실행 파일의 값은 `CurrentCookedShapeFormat(margin 설정)`이다.
- 쿠킹 API(`Physics/PhysicsShapeCook.h` — 쿠커·도구 전용, Jolt 프로세스 자원 참조를 그 호출 동안 쥔다): `CookConvexShape(점, 설정, out)`은 원소 transform을 구운 메시 공간 점(7.1.27절)으로 hull을 만들고 convex radius는 **scale 1의 UE margin**(실행 중 hull과 같은 식 — 점 bounds 최소 크기 × 비율, 상한)이다. `CookTriangleMeshShape(정점, index, 설정, out)`은 기하 앞면 순서 삼각형(7.1.29절)의 `MeshShape`다(형식의 margin 칸은 설정 값이지만 메시 비교는 margin을 보지 않는다 — radius가 없다). 검사·거부 규칙은 실행 중 만들기와 같다(같은 함수를 쓴다). 결과는 `CookedShape`(World — 형식 + byte + byte 콘텐츠 해시(ContentHasher), 만든 뒤 바꾸지 않는다)다. 같은 입력은 같은 byte다(결정적 — PH6e3b 너겟의 전제). 쿠킹 API는 Release에서도 동작한다(쿠커 도구 함수 — 실행 중 body 경로는 부르지 않는다, 계획 16.4절 "runtime cooking은 editor·개발 build" 규칙은 body 경로가 지킨다).
- margin 결정(Jolt 한계): UE는 margin을 공유 convex가 아닌 감싸기(`TImplicitObjectInstanced`·`Scaled`)에 둔다(`ChaosInterfaceUtils.cpp:270–282` 주석). Jolt convex radius는 안쪽 hull 값이고 hull마다 줄여지므로(`ConvexHullShape.cpp:293–368`) 쿠킹 hull은 scale 1 margin으로 굽는다. Jolt `ScaledShape`가 radius에 최소 |scale|을 곱하므로(쿠킹 radius × min|s|) UE margin(min(크기ᵢ·|sᵢ|)·비율, 상한)과는 균일 scale이고 상한에 걸리지 않을 때만 같다. 비균일 scale(예: 크기 (10, 100, 100)·scale (10, 1, 1) — UE 100·비율, Jolt 10·비율)이나 상한에 걸리는 크기에서는 크거나 작을 수 있다(margin은 모서리 둥글림 크기 — 바깥 면은 같다, 한계로 둔다). 실행 중 hull(에디터 패키지)은 지금처럼 scale마다 radius다.
- 원소: `BodyShapeElement::cooked`(`SharedPtr<CookedShape>` — Convex·TriangleMesh)다. 점·삼각형 원천과 함께 있을 수도(개발 구성 — 불일치 때 대체 원천), 쿠킹 형상만 있을 수도 있다(Release 로드 경로 PH6e3b). 쿠킹 원소는 center 0·rotation 단위(w = ±1)여야 한다(메시 경로 — 점은 이미 메시 공간, 아니면 `InvalidArgument` 거부·Warning). hull·메시가 아닌 원소에 쿠킹 형상이 있으면 `InvalidArgument` 거부·Warning이다(조용히 무시하지 않는다).
- body 형상 만들기: 쿠킹 형상이 있으면 형식을 장면 값(`CurrentCookedShapeFormat(장면 margin 설정)`)과 비교한다. 같으면 복원한다(Jolt `Shape::sRestoreFromBinaryState` — 모든 구성). 복원 전에 byte 해시를 확인한다: Jolt 복원은 배열 길이 칸으로 먼저 할당하고(`StreamIn::Read`) 내부 index를 검사하지 않아, 손상 byte를 해석하면 거대 할당 Fatal이나 질의 중 범위 밖 읽기가 된다. 해시 불일치·복원 실패(byte 부족·남는 byte·Jolt 오류)·종류가 원소와 다름(hull 원소에 메시 byte)은 `CorruptData` 거부·Warning이다(쿠킹 내용 오류 — 대체하지 않는다). 해시는 우발 손상을 막는 것이고 위조는 막지 않는다(쿠킹 콘텐츠는 실행 파일과 같은 신뢰). 형식이 다르면(삼각형 메시는 margin 칸 제외) 다른 첫 필드 이름을 담은 Warning을 남기고(쿠킹 형상마다 장면에서 한 번 — 낡은 메시 인스턴스 N개가 N번 남기지 않는다, 장면 캐시가 약한 참조로 기억), 개발 구성에 점·삼각형 원천이 있으면 실행 중 만들기로 대체하고(원인 로그 — 조용한 대체 아님), Release이거나 원천이 없으면 `Unsupported` 거부다(PC05 불일치 거부).
- 밀도: 복원한 hull에 원소의 질량 기여로 밀도를 다시 넣는다(Jolt 밀도는 안쪽 hull 값 — 쿠킹 byte의 밀도는 쓰지 않는다).
- 공유 캐시 키(7.1.30절): 원천은 `CookedShape` 주소, 원소 종류(모든 키 — 같은 쿠킹 형상을 hull·메시 원소가 함께 써도 다른 항목, 종류 검사를 건너뛰지 않는다), convex radius 0(쿠킹 radius는 byte에 고정 — scale이 달라도 같은 항목), hull은 질량 기여. 캐시 항목이 `CookedShape`를 쥔다(주소 재사용 방지).

**PH6e3a 시험.** 쿠킹: 상자 점 hull·삼각형 메시 쿠킹 성공과 형식이 장면 기본 값과 같음, 같은 입력 두 번은 byte·해시가 같음, 점 부족·범위 밖 index는 실행 중과 같은 `InvalidArgument`, 쿠킹 뒤 Jolt 잔여 할당 0. 같음: 쿠킹 hull body(scale 1)의 질량·관성·ray hit가 실행 중 hull body와 bit로 같고(개발 구성), 쿠킹 삼각형 메시 body의 ray hit·뒷면 규칙(단면·양면)이 맞다. 쿠킹 형상만 있는 원소는 모든 구성에서 body를 만든다(Release의 hull·메시). 불일치: hull·메시 각각 필드마다(판·commit·patch·schema·축·단위, hull은 margin 비율·상한도) 원천 있는 원소는 개발 구성에서 대체 body·Release에서 거부, 원천 없는 원소는 모든 구성에서 거부, 불일치 Warning은 쿠킹 형상마다 한 번(필드 이름). 장면 margin 설정이 쿠킹 값과 다르면 hull은 불일치, 삼각형 메시는 그대로 복원. 손상: 해시가 맞지 않는 byte(길이 칸을 바꾼 byte 포함)·잘린 byte·남는 byte·빈 byte·hull 원소의 메시 byte·메시 원소의 hull byte는 `CorruptData` 거부와 거부 Warning. center나 rotation이 있는 쿠킹 원소, 상자 원소의 쿠킹 형상은 `InvalidArgument` 거부. 공유: 같은 쿠킹 형상 body 둘·다른 scale은 항목 하나, 질량 기여 다르면 둘, 쿠킹 메시도 하나, 같은 쿠킹 형상의 hull·메시 원소는 다른 항목, 대체 body는 원천 키 항목, 모두 파괴하면 0. 질량: 쿠킹 hull 질량 기여 끔은 UE 대체 질량. 장면 시험은 장면을 없앤 뒤 Jolt 잔여 할당 0.

**PH6e3b StaticMesh 쿠킹 형상(2026-12-02).** PH6e3a 쿠킹 형상을 StaticMesh 쿠킹 패키지에 싣고 로드 경로가 원소에 붙인다. UE는 BodySetup의 물리 형식별 쿠킹 데이터(`CookedFormatData`)를 쿠킹 패키지에 두고 런타임은 그것만 쓴다(에디터는 없으면 쿠킹).

- 쿠킹 패키지 속성: `StaticMesh::cookedCollision`(`StaticMeshCookedCollision` — Mesh): `format`(`CookedShapeFormat` — 없으면 `libraryVersion` 0), `convexes`(`Array<BulkDataRef>` — `simpleCollision.convexes`와 같은 순서·같은 수, 쿠킹하지 못한 convex는 빈 ref), `triangles`(`BulkDataRef` — 충돌 LOD의 complex 삼각형, 없으면 빈 ref). bulk 배치는 패키지 안(스트리밍 아님 — 형상은 로드 때 바로 쓴다)이고 bulk의 콘텐츠 해시가 `CookedShape::hash`다(같은 ContentHasher 값). 에디터 패키지는 비어 있다(쿠킹 처리기가 채우고 에디터 객체는 되돌린다).
- 공용 원천 함수(Mesh `StaticMeshCollisionSource.h` — 실행 중 로드와 쿠킹이 같은 함수를 쓴다): complex 삼각형 사용 판정(`StaticMeshUsesComplexTriangles` — SimpleAsComplex에 단순 형상이 있으면 쓰지 않는다, UE `GetCookInfo`의 `CTF_UseSimpleAsComplex`·`bMakeComplexGeometry`, 프로젝트 기본 complexity도 여기), convex 점 굽기(`BakeConvexPoints` — 원소 transform 적용, 무효 transform은 단위·호출자 Warning, UE `GetCookInfoConvex`), 충돌 LOD 번호(`StaticMeshCollisionLod` — [0, LOD 수 − 1]로 자름), 충돌 섹션 삼각형 수, 충돌 삼각형 꺼내기(`ExtractStaticMeshCollisionTriangles` — 검증한 LOD byte에서 위치·index, 렌더 → 기하 앞면 순서 교환 — 어댑터 경계 4절의 한 곳). convex bulk는 `LoadConvexGeometry`의 `PackageBulkSource` 판으로도 읽는다(쿠킹 문맥은 bulk 원본을 준다 — `MeshSource::Load`와 같은 방식).
- 쿠킹(MeshTools `StaticMeshCookProcessor` — MeshTools가 Physics에 의존): LOD 빌드 뒤 convex마다 점을 읽어 구워 `CookConvexShape`, 충돌 LOD 빌드 결과(장치 없는 프로파일에서 stream을 비우기 전)로 `CookTriangleMeshShape`. 물리 설정은 PH6e3b에서는 `PhysicsSettings` 기본값이었고, PH6e3c(아래)에서 프로젝트 설정을 받는다. convex·삼각형 쿠킹 거부(`InvalidArgument` — 실행 중과 같은 거부)는 처리기 경고(`InvalidSource`, setting = convex 번호, 삼각형은 `StaticMeshCookedTriangleWarningSetting`)와 빈 ref이고 쿠킹은 계속한다(UE 쿠킹도 형상 하나의 실패로 메시를 버리지 않는다). 그 밖의 오류(할당 실패 등)는 쿠킹 실패다(일시 오류를 너겟에 굳히지 않는다). 무효 convex transform은 단위 transform으로 굽고 `InvalidSetting` 경고(setting = convex 번호)다. 경고는 적중에서도 같다(transform·빈 형상으로 다시 판정). complex 삼각형을 쓰지 않는 메시(위 판정)는 삼각형을 굽지 않는다. 장치 없는 프로파일(전용 서버)도 삼각형을 쿠킹한다(LOD stream은 비워도 물리 형상은 남는다 — PH6e4의 서버 경우를 쿠킹 패키지에서 푼다).
- 너겟: 물리 byte는 메시 SCC 값의 LOD 값 뒤 부분이다(convex마다 하나, 삼각형 하나 — 장치 없는 프로파일도). 머리 판 2가 convex 수·삼각형 유무를 담는다. 지역 키에 물리 형식(`CurrentCookedShapeFormat(기본 설정)` 필드 전부), convex마다 vertices·indices bulk 정체성(rawBytes·해시)과 transform bit 값, `lodForCollision`, complex 삼각형 사용 판정을 더한다(섹션 충돌 켬은 이미 섹션 키에 있다)(Jolt 판이 바뀌면 메시 너겟도 바뀐다 — 드물고 단순한 쪽). 처리기·너겟 정체성 버전을 올린다. verify는 물리 byte도 대조한다.
- 로드(`ReadStaticMeshLoadInfo`): 형식 없이(`libraryVersion` 0) ref가 남은 `cookedCollision`과, 형식이 있는데 convex 수가 `simpleCollision.convexes`와 다른 것은 `CorruptData`와 Warning이다(조용히 무시하지 않는다). convex마다 쿠킹 ref가 있으면 bulk를 읽어 `CookedShape`(형식·byte 사본·해시 = ref 해시)를 원소에 붙인다. 개발 구성은 점도 읽어 함께 둔다(불일치 대체 원천), Release는 쿠킹 형상만이다(`CookedConvex`). 쿠킹 ref가 없는 convex는 지금 규칙(개발 구성 점, Release 미룸 Warning). 삼각형: complex 삼각형을 쓰는 메시(위 판정이 쿠킹보다 먼저)에 쿠킹 ref가 있으면 쿠킹 형상으로 원소를 만든다(스트리밍 LOD·stream 없는 LOD·Release에서도 — 미룸 아님, 두 LOD 경우는 같은 분기다). 개발 구성은 LOD 삼각형을 읽을 수 있으면 원천으로 함께 둔다(못 읽는 미룸 이유는 원천 없음으로 끝 — Warning 없음). 쿠킹 ref가 없으면 지금 미룸 규칙이다.
- 넣기(`ApplyLoadedMeshInfo`·`CopyCollisionElements`): 쿠킹 형상도 convex 점과 같은 할당기 규칙이다(컴포넌트 할당기 것이면 포인터를 나누고, 아니면 깊게 복사 — byte·형식·해시).

**PH6e3b 시험.** 쿠킹(MeshTools): convex 둘·충돌 섹션 있는 메시를 쿠킹하면 `cookedCollision` 형식이 기본 설정 값, convex ref [있음, 빔](한 점에 모인 convex는 거부 경고 하나), 삼각형 ref가 있고 byte·해시가 같은 원천을 Physics 쿠킹 API에 준 결과와 같다, 장치 없는 프로파일도 삼각형 ref가 있다, 너겟 적중이 같은 패키지·같은 경고를 주고 verify가 통과한다, 머리 판 1 값과 물리 부분 크기가 다른 값은 미적중이다, convex transform·convex bulk·`lodForCollision`·complex 삼각형 사용이 지역 키를 바꾼다, SimpleAsComplex에 단순 형상이 있으면 삼각형 ref가 비고 삼각형 경고가 없다, 무효 convex transform은 `InvalidSetting` 경고(적중도)와 단위 transform으로 구운 byte, 에디터 객체 `cookedCollision`은 되돌려진다. 머리: 물리 꼬리 왕복, 판 1·convex 수 상한 초과 거부. 로드(WorldIntegration): 쿠킹 hull 메시(convex 원소에 쿠킹 형상, 개발 구성은 원천 점도)와 stream 없는 LOD의 쿠킹 삼각형 메시는 모든 구성에서 body와 원천 자리 hit, Release 미룸 Warning 없음, 형식이 다른 쿠킹 hull·삼각형은 개발 구성 대체·Release 거부(물리 Warning 수), 쿠킹 convex 수가 다르면 로드 실패, SimpleAsComplex에 단순 형상이 있으면 쿠킹 삼각형이 있어도 메시 원소가 없다, 같은 메시 컴포넌트 둘은 쿠킹 hull·쿠킹 삼각형을 각각 하나씩 나눈다(장면 공유 항목), 다른 할당기의 로드 사본은 쿠킹 형상을 깊게 복사한다. 스트리밍 LOD는 이 rig에 sidecar가 없어 stream 없는 LOD로 같은 분기를 본다. Release 구성 실행은 이 단계에서 하지 않았다(Release 기대값은 코드에 있다).

**PH6e4 미룬 삼각형 정리(2026-12-02 — 결정, 코드 변경 없음).** PH6e3b 뒤 미룸 넷의 남은 몫을 정한다.

- stream 없는 LOD(전용 서버)·스트리밍 LOD: 쿠킹 패키지는 쿠킹 삼각형(패키지 안 bulk)을 싣으므로 두 경우 모두 미룸 없이 complex 충돌이 생긴다(PH6e3b — 장치 없는 프로파일도 삼각형을 쿠킹한다). 남는 것은 쿠킹 삼각형이 없는 패키지(PH6e3b 전 쿠킹 — 다시 쿠킹한다)와 개발 구성의 형식 불일치 대체 원천뿐이다. UE 쿠킹 빌드도 BodySetup 쿠킹 데이터만 쓰고 형식이 바뀌면 다시 쿠킹한다(실행 중 쿠킹은 에디터 몫). 그래서 스트리밍 LOD 범위 읽기로 원천 삼각형을 만드는 일은 하지 않는다(게임 스레드 로드 통지 안의 IO가 되고, 쿠킹 형상이 같은 결과를 준다). 미룸 Warning(`StreamedLod`·`NoRenderStreams`)은 그대로 남는다 — 그 메시를 다시 쿠킹하라는 뜻이다.
- 렌더 LOD 없음(에디터 패키지): 원본 LOD에서 렌더 데이터를 빌드하는 것은 에디터(Strata)의 렌더 데이터 단계다(UE 에디터가 로드 때 render data를 DDC로 빌드하는 자리 — 렌더 세션 몫). 물리 로드는 `renderData.lods`를 읽으므로 그 단계가 채우면 바로 삼각형이 생기고, 쿠킹 형상이 없으면 개발 구성 실행 중 만들기로 body를 만든다. 그 전까지 `NoRenderLods` 미룸 Warning이다(물리에서 할 일 없음 — 원본 LOD 빌드를 Runtime 모듈에 두지 않는다, MeshTools는 Developer).
- Release 구성(`RuntimeCooking`): 쿠킹 삼각형이 없는 패키지만 남는다(다시 쿠킹).

**PH6e5a `ComplexCollisionMesh`(2026-12-02).** 다른 메시의 삼각형을 이 메시의 complex 충돌로 쓴다(UE `UStaticMesh::ComplexCollisionMesh` — EditorOnly).

- UE 근거: `GetPhysicsTriMeshDataCheckComplex`(`StaticMesh.cpp:9264–9270`)는 `WITH_EDITORONLY_DATA`에서 `ComplexCollisionMesh`가 있고 자기 자신이 아니면 그 메시의 삼각형을 쓴다(한 단계 — 그 메시의 `ComplexCollisionMesh`는 따라가지 않는다). 삼각형은 그 메시 자신의 `LODForCollision`과 섹션 충돌 켬으로 고른다. 쿠킹 데이터(BodySetup)는 이 메시 것이고, 단순 형상·complexity(`CTF_UseSimpleAsComplex`)도 이 메시 값이다.
- Build 의존: StaticMesh 타입 hook(MeshTools `MeshTypeHooks`)이 `complexCollisionMesh`의 패키지를 Build 의존으로 선언한다(같은 패키지·자기 참조는 아님 — 텍스처 합성 참조와 같은 방식, complex 삼각형을 쓰지 않는 메시도 아님 — 쿠킹이 대상을 읽지 않는다). 바깥 끝 Package id를 구하는 도우미는 텍스처 쿠킹의 사본을 AssetRuntime `OutermostPackageId`로 옮겨 함께 쓴다(공용 유틸 한 곳).
- 쿠킹(`StaticMeshCookProcessor`): complex 삼각형을 쓰는 메시이고 `complexCollisionMesh`가 이 메시가 아닌 StaticMesh이면(UE `!= this` — 패키지와 무관) 그 메시(EditorOnly 닫힘으로 이미 열렸다)의 LOD 입력을 같은 규칙으로 고르고, 그 메시의 충돌 LOD(그 `lodForCollision`을 쿠킹 LOD 번호로 옮겨 자름) 하나를 그 패키지 bulk 원본(같은 패키지 — 대표 메시의 하위 객체, 패키지당 대표 에셋 하나 — 면 이 패키지 원본, 다른 패키지면 `CookContext::dependencies` — 없으면 Open, 주 메시 읽기 Borrow 밖에서 연다)으로 읽어 빌드·패킹한 뒤 충돌 삼각형을 꺼내 쿠킹한다(그 메시의 섹션 정보·빌드 설정·장치 무관 — 물리용이라 색 형식은 이 처리기 값). 이 메시의 complex 삼각형 사용 판정(위 PH6e3b)은 그대로 이 메시 값이다. 지역 키에 그 메시의 정체성(asset id)과 충돌 LOD 입력(원본 정체성·유효 빌드 설정·섹션 키·`lodForCollision`)을 더한다. 의존을 열 수 없거나(`dependencies` 없음 포함) 대상이 StaticMesh가 아니거나 패키지 밖 객체면 `MissingDependency`, 대상 원본 LOD 수 상한 초과는 `InvalidSetting`, 대상 LOD 입력이 없으면 `InvalidSource`, 대상 원본 로드·빌드 실패는 그 진단 코드다 — 대상 쪽 실패는 진단 `related`가 대상 패키지 id다(참조를 조용히 무시하지 않는다). 참조가 비었거나 자기 자신이면 지금처럼 이 메시 LOD다. 대상 LOD 빌드도 처리기 빌드 수에 센다. 높이 그림으로 미는 메시면 민 대체 메시의 삼각형이고 그 입력도 키에 든다(Polyte 9.8.4절).
- 실행 중: 필드가 EditorOnly라 쿠킹 패키지에는 없다(쿠킹 삼각형에 들어 있다). 에디터 패키지 실행 중 경로는 렌더 LOD가 없어 삼각형을 미룬다(PH6e4 — 에디터 렌더 데이터 단계가 생기면 그때 대상 메시를 쓴다).

**PH6e5a 시험.** hook: 다른 패키지 메시를 가리키면 Build 의존 하나, 비었거나 자기 자신·같은 패키지의 다른 메시·complex 삼각형을 쓰지 않는 메시면 없음. 쿠킹: 대상 메시(빌드 scale이 달라 삼각형이 다르다)를 가리키면 쿠킹 삼각형 byte가 대상 삼각형의 Physics 쿠킹 결과와 같다(이 메시 LOD가 아니다), 대상의 `lodForCollision`을 따른다, 대상 빌드 설정·`lodForCollision`이 지역 키를 바꾼다, 적중은 대상을 다시 빌드하지 않고 verify가 통과한다, `dependencies`가 없으면 `MissingDependency`(related = 대상 패키지), complex 삼각형을 쓰지 않는 메시는 의존 없이 성공·삼각형 없음, 같은 패키지의 다른 메시는 의존 없이 그 메시 삼각형, 자기 참조는 이 메시 LOD.

**PH6e3c 쿠킹 물리 설정 전달(2026-12-04).** PH6e3b의 후속(쿠킹이 `PhysicsSettings` 기본값을 써서 프로젝트가 margin을 바꾸면 실행 중 hull 불일치 — 개발 구성 대체·Release 거부)을 닫는다.

- UE 근거(5.8): 쿠킹은 편집기 프로세스의 `UPhysicsSettings::Get()->SolverOptions`(`CollisionMarginFraction`·`CollisionMarginMax`)로 convex를 굽고(`ChaosInterfaceUtils.cpp:77–83`), 두 값을 BodySetup DDC 키에 넣는다(`BodySetup.cpp:1560–1570` `GetGeometryDDCKey`). 플랫폼 층 값은 보지 않는다(편집기 설정 하나).
- 설정 출처: 런타임 장면(`PhysicsWorldSubsystem`)은 프로세스 설정 문맥의 `PhysicsSettings`(엔진 `Engine/Config/Engine.json5` + 프로젝트 `<Project>/Config/Engine.json5`의 `Physics` 섹션)를 쓴다. 쿠킹도 같은 두 층을 쓴다. RocksCommandlet은 프로젝트 없는 봉인 모드로 부팅하므로(ConfigSystem 5.4절) `asset-cook`이 프로젝트 층을 더한다: `AssetCommandContext::settings`(프로세스 설정 문맥 — `CommandletHost`가 부팅에 성공했을 때 건다, null이면 더하지 않는다)가 있고 `--engine`이 아니면, 처리기 등록 전에 `<Project>/Config/Engine.json5`으로 Project 층(태그 `Engine.json5`, branch `Engine`)을 바꾸고(`ReplaceLayerText` — 같은 문맥으로 다시 쿠킹해도 입력이 쌓이지 않는다) Sync한다. 파일이 없으면 그 층을 비운다(`Unset` — 엔진 값, 앞서 쿠킹한 프로젝트 값이 남지 않게). 크기 상한은 실행 중 로더처럼 없다. 읽기 실패·입력 거부(모르는 섹션·키·검증 hook)·Sync가 남긴 Error 진단(적용하지 못한 조각)·넘쳐 저장되지 않은 진단은 명령 실패다(첫 Error 진단을 출력 — 조용히 엔진 값으로 굽지 않는다). Warning 진단은 경고 줄로 남기고 계속한다. 플랫폼 층은 UE처럼 보지 않는다(한계: 프로젝트가 플랫폼 층에서 margin을 바꾸면 그 플랫폼 실행이 불일치로 처리한다 — 개발 구성 대체·Release 거부, 원인 로그).
- 처리기: `StaticMeshCookProcessor::SetPhysicsSettings(const PhysicsSettings&)`(`PhysicsSettings::Validate` 거부는 `InvalidArgument`, 값은 바뀌지 않는다)가 쿠킹 설정을 둔다(기본은 코드 기본값 — 시험·설정 없는 호스트). convex·삼각형 쿠킹, 쿠킹 형식, 지역 너겟 키가 이 값을 쓴다. `WriteSettingsKey`가 margin 두 값(쿠킹이 읽는 값만 — UE DDC 키와 같다)을 패키지 cookKey에 넣어 프로젝트가 margin을 바꾸면 메시 패키지가 다시 쿠킹된다. (개정 78 보강 — 9.9.3절: 쿠킹 형식의 모든 필드(판·commit·patch·schema·축·단위)도 넣어 물리 라이브러리 형식이 바뀌면 증분 쿠킹도 다시 굽는다. physics asset 처리기와 공용 `cook_physics::WriteCookedShapeFormatKey`. 그래서 이 변경 뒤 첫 증분 쿠킹은 모든 정적 메시 패키지를 한 번 다시 굽는다. 패키지 형식은 그대로라 옛 쿠킹 패키지도 읽히고, TestContent를 손으로 다시 쿠킹할 필요는 없다.)
- 제품 등록(Developer 모듈 `ProductCookProcessors`의 `settings` → MeshTools `ConfigureStaticMeshCookPhysics`): 등록 때 설정 문맥의 `PhysicsSettings`를 `SetPhysicsSettings`로 넘긴다. 문맥이 null(호스트 설정 부팅 실패 — `InvalidArgument`)이거나 `PhysicsSettings`가 등록되지 않았으면(Physics 모듈이 호스트 모듈 집합에서 빠짐 — `NotFound`) 등록 실패이고 Error 로그다(기본값으로 굽지 않는다). 시험 호스트(문맥 없는 `AssetCommandContext`)는 처리기 기본값이다.
- 한계: (1) 프로젝트 `Engine.json5`에 RocksCommandlet 모듈 집합에 없는 모듈(프로젝트 게임 모듈 등)의 Engine branch 섹션이 있으면 `UnknownSection`으로 쿠킹이 실패한다(게임 실행은 그 모듈이 등록해 통과 — 지금 Engine branch 섹션은 Collision·Physics·TracePresets뿐이고 모두 RocksCommandlet에 있다. 게임 모듈 설정이 생기면 쿠커가 프로젝트 모듈을 싣는 단계에서 푼다). (2) margin은 정적 메시 처리기 cookKey에만 든다. 매니페스트 병합 조건(profile·쿠킹 규칙·엔진 콘텐츠 설정 digest)에는 없어서, margin을 바꾼 뒤 부분 쿠킹(경로 지정)하면 경로 밖 메시는 옛 margin으로 같은 매니페스트에 남는다(실행 중 불일치 — 개발 구성 대체·Release 거부, 원인 로그). 처리기 설정 키 공통 한계라 margin을 바꾸면 전체 쿠킹한다.

**PH6e3c 시험.** 처리기(MeshTools): 기본 설정과 margin을 바꾼 설정의 `WriteSettingsKey`가 다르고(margin 두 칸 각각) margin 아닌 값만 바꾼 설정은 같다, margin을 바꾼 설정으로 쿠킹한 `cookedCollision` 형식·hull byte가 그 margin이고 지역 너겟 키가 기본과 다르다(두 칸 각각), 무효 설정 거부(값 유지), `ConfigureStaticMeshCookPhysics`(null 문맥 `InvalidArgument`, Physics 미등록 문맥 `NotFound`, 호스트 문맥 Project 층 값 전달). 명령(AssetCommandlets): 설정 문맥을 건 `asset-cook`이 처리기 등록 때 이미 프로젝트 `Engine.json5` 값을 본다(시험 섹션 TracePresets — 등록 콜백이 기록), 다시 쿠킹하면 바꿈·파일이 없어지면 층이 빔, 파일 없으면 엔진 값, 거부되는 파일은 명령 실패(파일 이름)이고 처리기를 등록하지 않음, `--engine`은 넣지 않는다.
