# 물리 모듈 — 7. 단계·시험·결정

[목차](README.ko.md)

## 7.1 단계

모두 M4 물리 단계에서 계획 순서대로 한다(사용자 결정 2026-11-25 — 스펙만 지금). 같은 날 화면 마일스톤 뒤라 PH1부터 착수했다(7.1.1절). 묶음마다 설계 갱신 → 구현 → 리뷰어 1명 → 커밋.

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| PH0 | 이 문서 | JL1·CD1·CD2 | 리뷰어 1명 반영 |
| PH1 | `Physics` 모듈 골격: 수명 객체(할당·로그·assert hook, `VerifyJoltVersionID`, `Factory`·`RegisterTypes`), `TaskJobSystem`, `PhysicsSettings`, `PhysicsWorldSubsystem`·`JoltPhysicsScene`(빈 장면), World 접점(2.2절), PhysicsSimulate 자리 연결(7.4절), Jolt `JPH_OBJECT_LAYER_BITS` 32(6.1절 — JL1 manifest·어댑터 경계 10.2절 갱신) | 7.4절 ER 개정 | 장면 생성·파괴·빈 step, job 풀 포화·종료 중 job(PC06), FP 상태, 할당 잔여 0, Editor·Preview World는 step 없음 |
| PH2 | (하위 단계 PH2a–PH2d — 7.1.2절) 어댑터 변환 함수(어댑터 경계 7절)와 PA 시험(7.1.2절 배정), Box·Sphere·Capsule·Cylinder body, 운동 종류, step, 결과 반영(3.4절 — 스텝별 활성·잠든 body 합), Kinematic 이동·teleport·목표 없는 스텝 정지(3.3절), 재생성 테이블(2.3.1절 — simulate 켤 때 떼기) | PH1, CM3 형상 컴포넌트(CR16 데이터) | 7.1.2절 PH2 배정 PA, 수명 시험, 결정성(같은 binary 상태 hash — PC03), 한 프레임 여러 스텝의 Kinematic 정지·프레임 안에서 잠든 body 반영 |
| PH3 | (하위 단계 PH3a–PH3c — 7.1.6절) 질의(4장)와 필터 사상(6.1–6.3절 — CD3), `HitResult`·`OverlapResult` | PH2 | 4.4–4.5절 규칙 테이블 시험(채널·ObjectTypes·profile, 무시 목록, mobility, 시작 겹침, 정렬·자르기), PC02 |
| PH4 | (하위 단계 PH4a–PH4e — 7.1.10절) `MoveComponent` sweep·침투 해소(5.1–5.2절), overlap(5.3절), hit(5.4절, sweep·시뮬레이션), probe(6.4절) | PH3, CR7(구독형 이벤트 — 없으면 가상 hook만) | UE 순서 시험(발행 순서·대칭 장부·재진입), pullback 수치 |
| PH5 | 힘·속도·질량·잠듦 API(2.6–2.7절), DOF·CCD·body 값 사상(6.5절), 기본 물리 재질·결합 방식(6.6절) | PH2 | PA04·PA05와 API 왕복, 잠듦 이벤트 |
| PH6 | (하위 단계 PH6a–PH6e — 7.1.20절) weld(2.8절), 메시 단순 충돌·complex-as-simple(StaticMesh — D2b 뒤), 쿠킹 형상 너겟(계획 16.4절 cook — PC05) | PH2, StaticMesh 에셋(MA2b), 에셋 쿠킹 | weld 질량·질의 결과 컴포넌트, PC05 |
| PH7 | 물리 재질 에셋(UE `UPhysicalMaterial` — 마찰·반발·밀도·결합 방식·표면 종류, 6.6절), 머티리얼 `physicalMaterial` 해석(MPQ-PhysicalMaterial), body 재질·override, 삼각형별 물리 재질(메시 섹션 머티리얼 — PH6e5에서 옮김), `HitResult::physicalMaterial` | PH6, Material 에셋 | 재질 값 사상·결합 시험, 삼각형 hit 재질 |
| PH8 | (하위 단계 PH8a–PH8e — 8.6절) constraint API(UE `FConstraintInstance` — 한계·soft·drive·끊김·충돌 끔), PhysicsHandle anchor body | PH5, CM14b 요청 | 8.6절 |
| PH9 | (하위 단계 PH9a–PH9e — 9.7절) physics asset 에셋(UE `UPhysicsAsset`), 뼈 body 장면 확장, SkeletalMeshComponent 래그돌 상태(UE `InitArticulated`·`PhysicsBlendWeight`) | PH8, CM7 | 9.7절 |
| PH10 | 접촉 쌍 시작·끝 이벤트(5.4.1절 — Rocks 확장, Sparks Collision hook 요청) — 완료 | PH4 | 5.4.1절 |
| PH11 | (하위 단계 PH11a·PH11b — 10장) 큰 월드: float·double 위치 build 비용·정밀도 측정(PH11a — 완료, double 채택), double 전환(PH11b — 완료) | PH2 | 10.3–10.6절 |
| PH12 | (하위 단계 PH12a–PH12c — 11장) 캐릭터 이동(CM13) 접점: 컴포넌트 대상 질의, 묶은 이동 갱신(UE `FScopedMovementUpdate`), base 무시 이동 | PH4, CM13 | 11장 |
| PH13 | (하위 단계 PH13a–PH13d — 12장) heightfield 형상(지형 CM18 — 지형 요청 TNR8): `HeightfieldData`·원소 종류, Jolt 칸 구멍 수정, 칸 물리 재질·표면 꺼내기, 데이터 바꾸기, 쿠킹. 지형 세션이 구현(사용자 결정 2026-12-17). PH13a·PH13b 완료(12.9절), PH13c 완료(12.10절) | PH6(삼각형 메시·쿠킹 형상), PH7b(삼각형 재질 테이블) | 12.6절 |
| PH14 | (하위 단계 PH14a — 13장) ISM 인스턴스 body(엔진 런타임 43장 CM6a3 요구): 번호 body 계약(hit·overlap `item` = 인스턴스 번호), `SetBodyIndex`·`BodyIndex`, `CreateBodies`, overlap 합치기 비용. 컴포넌트 연결은 컴포넌트 세션 CM6a3. PH14a 완료(13.2절 — 시험 `PhysicsIndexedBodyTests.cpp`) | PH9c(번호 body) | 13.5절 |
| PH15 | (하위 단계 PH15a–PH15h — 14장) 물리 재질 마스크(UE `UPhysicalMaterialMask`): 마스크 에셋, 충돌 삼각형의 UV, 머티리얼의 마스크 칸, 질의 hit 재질, 에디터, 교환 | PH7b, PH6e | 14.10절 시험 |
| PH16 | (하위 단계 PH16a–PH16c) Spawn할 때의 충돌(UE `ESpawnActorCollisionHandlingMethod`). PH16a: `SpawnCollisionMethod`, Actor 필드, `SpawnParams`, Pawn 기본값, 엔진 안에서 늘 만들어야 하는 곳. PH16b: `FindPlayerStart`가 빈 시작 위치를 고름([엔진 런타임](../EngineRuntime/19-GameDirector.ko.md) 19.2절). PH16c: 게임 코드의 prefab Spawn | PH4(질의), 5.6절 | 5.7절 |
| PH17 | (하위 단계 PH17a–PH17c — [15장](15-PhysicsAssetCreation.ko.md)) 스킨 메시에서 Physics Asset 만들기(UE `FPhysicsAssetUtils::CreateFromSkeletalMesh`) | | |
| (후속) | 서버 다중 physics system·region 이관(계획 16.5절 — PC07 나머지, 전용 서버 단계), 플랫폼 결정성(PC04·PC08) | | |

PH1–PH3의 구현 세부(7.1.1–7.1.9절)는 [7.1 단계별 구현 세부(PH1–PH3)](07a-StageDetailsPH1-PH3.ko.md), PH4(7.1.10절 이후)는 [PH4](07b-StageDetailsPH4.ko.md), PH5(7.1.15절 이후)는 [PH5](07c-StageDetailsPH5.ko.md), PH6(7.1.20절 이후)는 [PH6](07d-StageDetailsPH6.ko.md), PH7(7.1.31절)은 [PH7](07e-StageDetailsPH7.ko.md)에 있다. PH13은 [12장](12-Heightfield.ko.md)에 설계와 세부를 함께 둔다. PH8은 설계와 세부를 [8장](08-Constraints.ko.md)에 함께 둔다.

**받은 요청.** 다른 문서가 이 모듈에 보낸 요청이다. TNR8은 사용자 결정(2026-12-17)으로 보낸 지형 세션이 직접 구현한다 — 설계는 [12장](12-Heightfield.ko.md) PH13(개정 116). 아래 행은 요청 원문이다.

| 요청 | 보낸 곳 | 내용 | 쓰는 단계 |
|---|---|---|---|
| TNR8 heightfield 형상 | [지형](../Terrain/10-StagesRequests.ko.md) 10.3절(2026-12-17 기록 — 설계 [지형 4.2절](../Terrain/04-CollisionQueries.ko.md)·TND11) | 1) **형상 원소 종류 heightfield**(`BodyGeometryKind`·`BodyShapeElement`): 정사각 N × N 표본(지형 `collisionSizeQuads + 1`), 높이 `uint16[N²]` 행 우선(가로 = Rocks X, 세로 = Rocks Y), 표본 간격(Rocks X·Y, cm)과 높이 scale·offset(cm — 지형 높이 부호는 (h − 32768) / 128, Actor scale 전), 칸 재질 번호 `uint8[(N − 1)²]`. Static body만 쓴다(UE landscape 충돌 component와 같다). Jolt 사상은 어댑터 J7(전치, `mBitsPerSample` 16, 블록 배수 올림은 가장자리 복제)이다. 2) **칸 구멍**: 칸 재질 번호의 예약 값 255가 그 칸의 두 삼각형을 뺀다(UE Chaos도 255 — `HeightField.cpp:83`). Jolt는 표본 단위 구멍(`cNoCollisionValue`)뿐이라 Rocks patch로 CastRay·CastShape·CollideShape·삼각형 열거(`GetTrianglesStart`·`GetTrianglesNext` — 내비 수집이 쓴다)를 모두 덮는다. 어댑터 문서의 "구멍 있는 heightfield 쿠킹은 진단·거부" 한계를 이것으로 바꾼다. 3) **칸 물리 재질**: 칸 재질 번호 → body 부분의 재질 테이블(삼각형 메시 `materialSlots`·`BodyCreateDesc::triangleMaterials`와 같은 길 — 7.1.32절), hit의 `physicalMaterial`과 맞은 칸. 4) **단순·복잡 질의**: 이미 있는 원소 마커 `simpleQuery`·`complexQuery`(7.1.29절)를 heightfield 원소에도 그대로 쓴다. 단순 충돌 mip이 복잡 mip과 다르면 지형이 원소 둘(복잡은 `complexQuery`만, 단순은 `simpleQuery`만)을 낸다(UE `LandscapeCollision.cpp:418–450`). 5) **부분 갱신**: 편집 획 동안 사각형 높이와 칸 재질만 바꾸기(UE `UpdateHeightfieldRegion` — `LandscapeCollision.cpp:1518`, 편집 형상 `EditHeights` `:1572` / Jolt `SetHeights`·`SetMaterials`, 블록 배수가 아니면 형상 다시 만들기). 갱신 뒤 접촉 cache·잠든 body 처리는 물리 세션이 정한다. 6) **쿠킹**: heightfield 원소의 쿠킹 형상(7.1.30절 `CookedShape` 경로). 쿠킹 byte는 지형이 레벨 패키지 bulk에 둔다(지형 TN12). 시험: PA07(어댑터 9절), 구멍 칸의 질의 넷과 삼각형 열거, 칸 재질 hit, 부분 갱신 뒤 질의 | 지형 TN3(충돌 — 이 요청이 막고 있다), TN12(쿠킹), TN13(내비 삼각형 열거) |

## 7.2 시험 원칙

- 각 단계 시험은 UE 원본 동작을 기대값으로 둔다(행 인용). 수치 적분은 step 크기에서 유도한 허용 오차, 방향·단위 사상은 정확 일치(어댑터 경계 9절).
- 물리 없는 World(접점 null)에서 컴포넌트가 body 없이 돌고 질의가 hit 없음을 돌려주는 경로도 시험한다.
- step 중 접점 호출 거부(debug Fatal)는 프로세스 시험(죽는 시험 — 기존 crash probe 방식)으로 확인한다.

## 7.3 미확인

| 번호 | 미확인 | 지금 거동 | 닫는 방법 |
|---|---|---|---|
| PMU9 | 스텝이 풀 수 있는 강성(ωdt < π — UE 값 0.355 미만)의 soft 각 한계가 팔이 긴 body(구속 점이 질량 중심에서 먼)에서 UE와 같이 거동하는가 | spring은 UE처럼 각 part 유효 관성(질량 중심 관성)으로 정규화되고, Jolt 속도 단계 Gauss-Seidel이 선형 구속과 묶인 채 몇 스텝 안에 수렴하지 못해 bias 속도가 남아 되튈 수 있다. 그보다 단단한 강성(UE 기본 50 포함)은 hard로 풀어 되튀지 않는다(8.4절 — 시험 `Physics_ConstraintSoftDefaultLongArmStops`) | UE 위치 기반 solver의 같은 장면 거동을 확인한다(실행 비교 또는 Chaos 반복 분석 — 사람 확인). PH8e3 뒤에도 그대로 연다: 한계 restitution은 soft 한계에 쓰이지 않아(UE) 이 거동과 무관하다. 다르면 강성 경계 규칙을 고친다 |

남은 다른 미확인은 없다. PMU1·PMU5·PMU6은 개정 1·2, PMU2는 개정 4(Jolt 수정과 시험 — 어댑터 경계 10.6절), PMU3·PMU4는 개정 5(PMD18·PMD19), PMU7은 개정 44(setter는 깨우지 않는다 — 8.3절), PMU8은 개정 45(끊김 → 자세 반영 → 깨움 → hit — 8.5절)에서 닫았다.

## 7.4 다른 문서 개정 요청

| 문서 | 요청 | 맡는 곳 |
|---|---|---|
| 엔진 런타임 8·15절 | Physics 단계 **고정 스텝마다** 사용자 Fixed hook 뒤에 엔진 자리 `PhysicsSimulate`를 하나 더한다. 등록은 `SetEngineStage`와 같은 방식 | runtime 세션(rocks-f5) — 반영됨(a438860b, 2026-11-25) |
| 엔진 런타임 23절 | 즉시 다시 만들기 API `RecreateSystemStateNow(kind)`(2.3.1절 — ERD25의 PreRender 일괄과 별도, 실패 정책은 같음) | runtime 세션 — 반영됨(63cb977e, 2026-11-26) |
| 엔진 런타임 23·24절 | `PrimitiveComponent`의 물리 시스템 상태 판정·생성(2.3절), `OnTransformUpdated` hook에서 body 이동(3.3절), 이동 API의 `TeleportMode` 인자, simulate 켤 때 떼기(2.3.1절), `MoveComponent`·`UpdateOverlaps`(5장), `World::GetPhysicsScene`·`SetPhysicsScene`(2.2절) | World 코드 — PH2 몫은 이 세션이 넣었다(7.1.3·7.1.5절), `MoveComponent`·`UpdateOverlaps`는 PH4 |
| 전체 구현 계획 16.5절·테이블(큰 월드) | 기본안을 Jolt double 위치 build로(PC07 비용 측정 — 물리 모듈 10장): client 원점 이동·physicsOriginEpoch 없음, 테이블의 "지역 원점 차감" 서술 삭제, 서버 다중 physics system 분할은 별도 판단 | 계획 문서 담당 — 요청(2026-12-11, PH11b) |
| 컴포넌트 도입 CR16 | 상태를 "설계 있음(PhysicsModule)"으로, CM3에 `CylinderComponent` 데이터 | 반영함(2026-11-25, PH0) |
| 엔진 런타임 8절 | Physics 단계 `TickContext`(·`TickPhaseFrame`)에 이번 프레임 고정 스텝 수 `fixedStepCount`(PMD34 — 9.4절) | 물리 세션이 PH9c에서 넣음(엔진 런타임 15.4절 문맥 설명 포함), runtime 세션에 알림 |
| MeshAnimationAssets 4.6·4.8·6장 | `SimpleCollision` 위치를 PhysicsAssets로(9.2절), `SkeletalMesh::physicsAsset`(9.3절) | 물리 세션이 PH9a·PH9b에서 고친다 |
| 전체 구현 계획 16절 | 16.1절 `PhysicsWorld` 인터페이스 스케치를 이 문서 2.2절 접점으로 대체, 16.1–16.3절의 command 구조(`Enqueue`, "callback 중 body 추가·삭제는 다음 command batch로", "쓰기는 Physics lane의 command 단계")를 동기 step 결정(3.2절 PMD6)으로 고치고 비동기 step 때로 미룸 | 반영함(2026-11-25, PH0) |

## 7.5 결정

| ID | 결정 | 근거·버린 대안 |
|---|---|---|
| PMD1 | 모듈 `Physics`(World·Collision 위), Jolt는 private | World는 Physics를 몰라야 한다(물리 없는 World 지원) |
| PMD2 | World 모듈에 추상 접점 `PhysicsScene`, World가 포인터를 갖는다 | UE `UWorld::GetPhysicsScene()`과 같은 자리. 버린 대안: WorldIntegration처럼 위 모듈이 컴포넌트를 읽는 방식 — 컴포넌트가 이동 중 sweep·body 생성을 직접 요청해야 해서 맞지 않는다 |
| PMD3 | 장면은 `PhysicsWorldSubsystem`이 만든다, 호스트가 `GameInstanceConfig::worldSubsystems`로 넣는다 | Gameplay가 Physics에 의존하면 Gameplay를 쓰는 모든 도구·시험이 Jolt를 링크한다. 버린 대안: GameInstance가 `GameplayWorldSubsystem`처럼 직접 넣기 |
| PMD4 | body는 시스템 상태(Physics)로 수명, 충돌 바뀜은 즉시 재생성 | UE setter 안 재생성(`EnsurePhysicsStateCreated`) |
| PMD5 | 고정 스텝마다 `PhysicsSimulate`, 결과 반영·이벤트는 프레임에 한 번 | 엔진 런타임 고정 스텝 구조. UE 기본 가변 dt와 다르다(3.5절) |
| PMD6 | 동기 step, 명령 큐 없음, step 밖 즉시 쓰기 | 같은 프레임 질의가 바뀐 값을 본다(UE 동작). 비동기 step은 후속 |
| PMD7 | Kinematic은 즉시 옮기고(질의가 본다) 시작 자세를 기록해 첫 스텝에서 `MoveKinematic`, 목표 없는 스텝은 속도 0 | UE는 GT 위치를 바로 바꾸고 프레임당 step 한 번이다. Jolt `MoveKinematic` 속도가 남는 문제(`Body.h:221`)를 막는다 |
| PMD8 | 질의 함수는 필터 종류를 `QueryFilter` 인자로 합친다 | UE 27개 → 9개. 의미는 같다 |
| PMD9 | `traceComplex` 기본은 거짓(함수 기본 인자도) | UE `DefaultQueryParam`(참)과 struct 기본(거짓)이 다른 함정을 없앤다 |
| PMD10 | 같은 time hit는 body handle 순 | Jolt 결과 순서에 기대지 않는 결정성 |
| PMD11 | overlap은 질의 기반, 시뮬레이션 쌍 필터는 Block만 | UE와 같다 |
| PMD12 | object 층 32 bit = 채널 6 + 운동 묶음 2 + 참여 마커 3 + 응답 묶음 색인 21 | broadphase 층은 object 층으로만 정해진다(`BroadPhaseLayer.h:70`). 개정 1의 16 bit(채널 + 색인)는 Static·Dynamic, 질의 전용을 구분하지 못했다 |
| PMD13 | probe = 접촉마다 `mIsSensor` | Jolt가 접촉 단위 sensor를 지원 |
| PMD14 | `normalImpulse`는 solver 충격량의 법선 방향 벡터 합(Jolt 접촉 캐시를 읽는 추적 가능한 수정), CCD로만 닿은 쌍은 `EstimateCollisionResponse` 추정 | UE hit의 `NormalImpulse`가 solver 충격량이다. Jolt에 공개 API가 없다(버린 대안: 늘 추정 — 충돌 세기가 UE와 달라진다. 운동량 변화로 역산 — 여러 쌍이 겹치면 나눌 수 없다) |
| PMD15 | Dynamic body에 대한 `SetBodyTransform`은 명시 호출만 받고 부착 전파는 무시 | Fixed hook 안의 낡은 transform이 body를 되돌리지 않게(3.2절) |
| PMD16 | step은 Game·Tryout World만, Editor·Preview는 질의 전용 장면 + teleport 이동 | UE 편집 World는 물리 tick을 돌리지 않는다(`BodyInstance.cpp:2796–2802` `bEditorWorld`) |
| PMD17 | 결합 방식은 프로세스 전역 | Jolt 결합 함수는 상태 없는 함수 포인터(`ContactConstraintManager.h:53`), UE도 프로젝트 설정 하나 |
| PMD18 | `maxLinearVelocity` 기본은 사실상 없음(√FLT_MAX cm/s) | UE body 상한이 같다(6.8절). Jolt `mMaxLinearVelocity`(기본 500 m/s — `Physics/Body/BodyCreationSettings.h:111`)는 속도 clamp에만 쓰이고(`Physics/Body/MotionProperties.inl:23–31`, soft body 제외) `BodyInterface`의 속도 설정 함수도 clamp판을 부른다(`Physics/Body/BodyInterface.cpp:595–603`). 버린 대안: Jolt 기본 500 m/s — 빠른 탄환 body가 UE와 달리 느려진다. 큰 속도의 안정성은 CCD(`continuousCollision`)로 다룬다 |
| PMD20 | job은 World가 빌려주는 worker pool(`GcScheduler`), 없으면 제출 thread 실행 | 엔진이 World에 주는 pool이 지금 그것뿐이다. 물리 전용 pool은 계획 16.1절이 금지한다(7.1.1절) |
| PMD21 | Jolt 공유 자원은 장면마다 참조 수로 쥔다(모듈 수명 객체는 쥐지 않는다) | 장면이 없으면 Jolt 전역 상태가 비어 있고, 모듈 로더 없이 World를 만드는 시험·도구도 같은 경로를 쓴다(7.1.1절) |
| PMD22 | `PhysicsScene` 접점은 단계마다 그 동작과 함께 넓힌다(PH1은 `Stats`만) | 구현 없는 순수 가상을 미리 두지 않는다(2.2절 목록이 목표) |
| PMD23 | Jolt body 1 = UE 부모, body 2 = UE 자식, 월드 쪽은 `sFixedToWorld` | Jolt 목표가 "body 1에서 본 body 2"라 UE 목표 방향과 같고, `sFixedToWorld`는 body 1 자리로만 문서화됐다(8.4절) |
| PMD24 | swing은 Jolt `Pyramid` | UE 기본 linear joint solver가 pyramid다. Jolt Cone은 타원 cone(UE 비선형 solver 모양) |
| PMD25 | 장면 constraint API는 UE `FConstraintInstance` 값(cm·도·UE stiffness)을 받고 Chaos 배율·단위는 장면이 바꾼다 | 컴포넌트가 값만 복사한다. 배율(`ChaosConstraintSettings.cpp`)이 한곳에 있다 |
| PMD26 | projection·shock propagation·mass conditioning·parent dominates·plasticity·contact transfer·limit violation·contact distance·violated 통지는 들이지 않는다 | Chaos solver 고유 조정이고 Jolt에 대응이 없다. 필요해지면 단계를 따로 둔다(8.7절) |
| PMD27 | Jolt를 넓힌다: 가속도 방식 motor 한도(PH8c), 마지막 step 월드 공간 선형·각 충격량 합(PH8d — 끊김·힘 읽기), 각 soft limit·반경 선형 한계·한계 restitution(PH8e) — 어댑터 경계 10절 추적 수정 | UE 거동을 우회 없이 맞춘다. 앞의 둘은 작은 수정(유효 질량·축은 part에 이미 있다), 뒤의 셋은 constraint part 확장이라 API 뒤 단계로 둔다 |
| PMD29 | `ReadConstraint` 힘·토크는 힘(kg·cm/s²·kg·cm²/s²)이다. 방향·공간(자식이 받는 쪽, 월드 축)은 UE `GetConstraintForce`와 같다 | UE는 위치 충격량 / dt(= 힘 × dt)를 그대로 `GetConstraintForce`로 내보내 값이 프레임율에 따라 바뀐다(`JointConstraintProxy.cpp:55`). 이름과 단위가 맞지 않는 UE 부작용으로 보고 따르지 않는다(PMD19와 같은 판단). 끊김 문턱 비교는 UE도 힘이라 같다 |
| PMD28 | 가속도 방식 drive 최대 힘은 Jolt motor 한도에 그 축의 hard 유효 질량(spring softness 없음)을 곱하는 마커(`MotorSettings::mMassNormalizedLimits`)로 푼다. `SixDOFConstraint`만 읽는다 | UE `SetMaxForce`가 `ConstraintHardIM`으로 나눈다(`JS:2995–3019`). 장면이 질량을 미리 곱하면 자세·관성에 따라 바뀌는 유효 질량을 스텝마다 다시 넣어야 하고, Jolt는 이미 같은 축 값을 계산한다 |
| PMD19 | DOF 잠금은 `mAllowedDOFs`(월드 축, 속도 성분 제거), CustomPlane만 `SixDOFConstraint` | UE도 월드 축·생성 시점 기준이다(6.5절). 한계 둘: (1) UE는 joint라 잠긴 축으로 teleport하면 생성 시점 값으로 끌려 돌아가지만(joint frame을 갱신하지 않는다) Rocks는 teleport한 값을 유지한다 — UE의 부작용으로 보고 따르지 않는다. (2) UE `SixDOF`의 회전 잠금은 twist·swing 분해 각을 잠그고 Jolt는 월드 축 각속도 성분을 없앤다. 회전 축 하나만 잠그고 나머지 둘로 크게 돌면 결과 자세가 다를 수 있다(두 축 이상 잠금·평면 방식은 같다). 비스듬한 CustomPlane·모두 잠금의 구속도 teleport·형상 변경 때 새 자세로 다시 붙여 (1)과 같게 한다(7.1.16절) |
| PMD30 | `SimpleCollision`을 PhysicsAssets로, constraint 값 타입을 Collision으로 옮긴다(9.2절) | PhysicsAsset이 둘 다 쓰는데 Mesh → PhysicsAssets 의존이 이미 있고 에셋 모듈이 World에 기대면 안 된다. 버린 대안: PhysicsAsset을 Mesh 모듈에 둠(물리 에셋이 렌더 메시 모듈에 묶인다) |
| PMD31 | 뼈 body는 장면 결과 반영이 쓰지 않고, 장면 PhysicsResults 끝 end physics 콜백(끊김·반영·깨움·hit 뒤)에서 컴포넌트가 루트 이동과 pose 섞기를 한다 | UE `TG_EndPhysics` tick과 같은 자리. Rocks Tick 단계에 EndPhysics가 없어 PostPhysics 사용자 Tick보다 먼저 돌 자리가 장면 안뿐이다 |
| PMD32 | hit에 item·boneName·myItem·myBoneName, overlap은 `multiBodyOverlap`일 때만 (컴포넌트, item) 단위 | UE `FHitResult`·`FOverlapResult`·`bMultiBodyOverlap`과 같다. 늘 item 단위면 overlap 이벤트가 body 수만큼 겹친다 |
| PMD33 | 컴포넌트 단위 body 값 API는 가상 `RootPhysicsBody()`로(skeletal은 루트 body), transform 보내기·weld·생성·필터는 자기 handle 그대로, 모든 body로 넓히는 UE 함수는 재정의(9.5절 8) | UE `GetBodyInstance(NAME_None)`와 skeletal 재정의 목록. 통째로 루트 body로 돌리면 컴포넌트 transform이 루트 뼈 body로 간다 |
| PMD34 | Kinematic 목표를 프레임의 고정 스텝 수 N에 나눈다(k번째 스텝 목표 = 시작과 목표 사이 k/N — PMD7의 "첫 스텝 도달, 나머지 정지"를 바꾼다) | 첫 스텝 도달은 kinematic 뼈·anchor가 스텝 수 배 속도로 움직인 뒤 서서 관절이 떨리고, Kinematic → Dynamic 전환 속도가 스텝 수에 달렸다. 나누면 속도 = 이동 ÷ 프레임 시간으로 UE 프레임당 한 step과 같다. 스텝 수는 엔진 런타임 `TickContext::fixedStepCount`(7.4절) |
| PMD35 | ISM 인스턴스 body는 뼈 body와 같은 번호 body다(`bodyIndex` = 인스턴스 번호, 새 종류 표시 없음 — 13.2절) | UE도 `InstanceBodyIndex` 하나로 둘을 나타내고 hit `Item`·overlap `ItemIndex`가 같은 값이다. 장면 규칙(item·결과 반영 건너뜀·overlap 합치기)이 그대로 맞는다 |
| PMD36 | 인스턴스 번호가 바뀌면 장면 `SetBodyIndex`로 고친다(다시 만들지 않음 — 13.2.1절) | UE `RemoveAt`·`RemoveAtSwap`·`Insert`가 `InstanceBodyIndex`만 고친다. 다시 만들면 접촉·잠듦이 끊기고 비싸다 |
| PMD37 | 묶어 만들기 `CreateBodies`, 운동 종류와 상관없음, 실패면 호출 전 상태(13.2.2절) | UE `InitStaticBodies`(비 Movable만). 만든 직후 handle·값·질의 결과 집합이 차례 `CreateBody`와 같으므로 Movable도 묶어 broadphase 넣기를 줄인다(broadphase 트리 모양이 달라 step 뒤 bit 일치는 약속하지 않는다) |
| PMD38 | 인자로 준 Spawn 충돌 규칙은 Actor 필드에 쓰지 않는다(5.7절) | UE는 필드에 써서 남긴다. 한 번의 Spawn에만 쓰는 값이 저장되거나 복제본으로 옮겨 가면 다음에 만들 때 까닭 없이 달라진다 |
| PMD39 | 자리가 없으면 오류는 `NotFound`다(5.7절) | UE는 null만 준다. 새 `ErrorCode`는 모든 모듈을 다시 짓게 하고, "놓을 자리를 찾지 못했다"와 뜻이 맞는다. 까닭은 Warning 로그에 남는다 |
| PMD40 | prefab은 최상위 루트가 하나일 때만 옮기고, 깨운 뒤 켜기 전에 본다(5.7절) | 여럿이면 서로의 배치가 깨진다. 루트 아래 다른 Actor의 body가 있어야 겹침을 안다 |
| PMD41 | `walkPastSmallBones`는 두되 결과를 바꾸지 않는다(15.2절) | UE도 만들 때 읽지 않는다. 설정 창을 UE와 맞춘다 |
| PMD42 | 형상과 크기를 같은 LOD에서 잰다(15.3절) | UE의 삼각형 캐시는 늘 LOD 0을 읽어 크기를 잰 LOD와 어긋난다(분명한 결함) |
| PMD43 | convex를 만들지 못한 본에는 body를 두지 않는다(15.5절) | UE는 형상 없는 body를 남긴다. 그 body는 물리 상태가 없어 자식의 관절도 사라진다 |
| PMD44 | 본의 크기를 기준 자세의 배율을 곱한 cm로 잰다(15.3절) | UE는 본 공간의 수를 cm 설정과 견주어, 뿌리 배율이 100인 뼈대에서 body를 만들지 못한다(분명한 결함). 배율 1에서는 같다 |

## 7.6 개정 이력

- 개정 151(2027-01-03): 스킨 메시에서 Physics Asset을 만드는 설계(15장, PH17, PMD41–PMD44).
- 개정 150(2027-01-01): PH16 구현과 교차 검증 반영. 파괴를 요청한 것은 막지 않음(5.6절), `Static` 루트도 옮김, 맵을 채우는 동안은 인자로 준 값만 봄, 편입의 기본은 자리를 지킴, 알아 둘 것(5.7절).
- 개정 149(2027-01-01): Spawn할 때의 충돌 설계(5.7절, PH16, PMD38–PMD40).
- 개정 148(2026-12-31): 형상을 다시 만들지 못한 unweld는 그 부분을 끔(7.1.22절).
- 개정 147(2026-12-29, Plume PUR18 — [Plume](../Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md) 9.22.4절): `HitResult::friction`·`restitution`(native 칸 — 재질과 같은 자리에서 그 재질의 마찰·반발, 뒤집은 hit는 지움, 7.1.32절 PH7b3 줄)과 장면 질의 실패를 돌려주는 World `TryLineTraceFirst`(4.1절 표 — `LineTraceFirst`는 그 감싸기).
- 개정 142(2026-12-29): 시작한 자리에서 닿은 면의 규칙을 정했다(4.5.3절 — 개정 141 리뷰 반영). 중심이 표면에 놓인 형상은 표면 밖으로 밀고, 닿기만 한 채 시작한 접촉은 법선을 다시 구한다(놓인 상자를 들어 올리는 이동이 막혔다). `All`은 이웃 삼각형이 이미 말한 이음매 접촉을 버린다.
- 개정 143(2026-12-29): 4.5.3절을 고쳤다(개정 142 리뷰 반영). 이음매 접촉은 바로잡은 미는 방향으로 판정한다(지형 아래로 내려간 구가 오르막을 지나갔다). 버린 이웃이 아니라 남은 면과 견주고, 닿기만 한 접촉은 body마다 한 번에 다시 구한다. 5도보다 완만한 오르막을 바닥과 한 면으로 보는 까닭을 적었다.
- 개정 144(2026-12-29): 4.5.3절의 "이어진다"를 고쳤다(개정 143 리뷰 반영). 솟는지를 먼 꼭짓점이 아니라 접촉점에서 안쪽으로 오르는 방향으로 본다(낮고 넓은 턱이 통째로 버려졌다). 바닥의 평면을 넘지 않는 홈은 막지 않는다.
- 개정 145(2026-12-29): 4.5.3절에서 버린 이웃 너머를 이미 지나온 높이로 견준다(개정 144 리뷰 반영). 이웃의 가장 높은 꼭짓점으로 재면 긴 삼각형들이 조금씩 가팔라지는 비탈을 지나갔다.
- 개정 146(2026-12-29): 4.5.3절에 간격이 있는 채 떠나거나 나란히 가는 이동은 hit가 없을 수 있다는 것과, 한 평면 위를 정확히 나란히 갈 때 남는 Jolt cast의 한계를 적었다. 동작은 그대로다.
- 개정 141(2026-12-29): 형상 질의가 Jolt의 활성 모서리 보정을 쓰지 않는다(4.5.2절). 양면 메시와 지형에서 완만한 능선에 내려앉거나 바닥에 살짝 파묻힌 채 위로 떠나는 sweep의 법선이 땅속을 봤다. heightfield의 시작 겹침은 UE처럼 삼각형 법선으로 민다.
- 개정 140(2026-12-29): sweep hit가 가리키는 면을 UE처럼 고른다(4.5.1절). 그 전에는 구·캡슐 sweep이 메시·볼록의 모서리에 닿으면 `impactNormal`이 기울어져, 걸을 수 있는 바닥도 가파른 면으로 보였다.
- 개정 134(2026-12-28): 물리 재질 마스크의 설계(14장, PH15). 머티리얼 하나의 표면을 그림의 색으로 나눠 질의 hit의 물리 재질을 고른다.
- 개정 128(2026-12-26): 절차 메시 충돌([동적 메시](../DynamicMesh/02-Physics.ko.md) DM1) — `BodyShapeElement::runtimeSource`·`RuntimeConvex`(Release에서도 hull을 만든다, 7.1.27절), `ReplaceDeformableVertices`가 다른 원소와 함께 있는 deformable 하나를 받음(9.9.1절).
- 개정 130(2026-12-26): 실행 중에 형상을 바꾸는 컴포넌트의 두 경우를 고쳤다. 재질 override를 기다리는 동안 형상을 바꿔도 이미 있는 body를 지우지 않는다. 물리 상태만 있고 body가 없으면(weld된 부분의 형상이 사라진 뒤) `RefreshBodyGeometry`가 body를 다시 만든다.
- 개정 131(2026-12-26): `PrepareBodyShape`를 더했다. 실행 중 만든 볼록과 deformable 삼각형 메시의 안쪽 형상을 다른 스레드에서 만들어 `BodyShapeElement::prepared`로 넘긴다. 미리 만든 형상은 공유 캐시(7.1.30절)를 거치지 않는다. 자세한 것은 DynamicMesh 2.5절.
- 개정 129(2026-12-26): `QueryParams::returnFaceIndex`를 구현했다(4.5절). 그 전에는 켜도 채우지 않았다. 절차 메시가 맞은 구간을 찾는 데 쓴다([동적 메시](../DynamicMesh/04-ProceduralMeshComponent.ko.md) 4.2절). Jolt 메시가 삼각형마다 원래 번호를 싣고, 번호 때문에 못 찾게 되는 중복 삼각형은 만들기 전에 먼저 뺀다. 쿠킹 형상이 달라져 `PhysicsCookSchema`를 3으로 올렸다(정적 메시 충돌을 다시 쿠킹한다). 시험은 `PhysicsFaceIndexTests`다.
- 개정 124(2026-12-24): 두 삼각형이 나눠 갖는 모서리를 지나는 ray가 표면을 빠져나가던 Jolt의 결함을 고침(12.12절 — `RayTriangle`의 안쪽 판정에 반올림 오차만큼 여유, `PhysicsLibraryPatch`는 그대로).
- 개정 122(2026-12-18): PH14a 구현과 리뷰 반영(13.2절 — `SetBodyIndex`·`BodyIndex`·`CreateBodies`, overlap 합치기 훑기 건너뜀. 묶음은 값 검사가 용량보다 먼저, 되돌리기는 받은 차례의 거꾸로, 깨우기는 desc 차례, 같은 원인 Warning은 문구별이고 deformable은 소스별, 준비·임시 목록은 장면이 재사용, 건너뜀은 번호 유일 전제).
- 개정 121(2026-12-18): PH14 ISM 인스턴스 body 설계와 리뷰 반영(13장 — 엔진 런타임 43장 CM6a3 요구: 번호 body 계약을 인스턴스 번호로 넓힘, `SetBodyIndex`·`BodyIndex`, `CreateBodies` 두 단계·실패면 호출 전 상태, overlap 합치기 훑기 건너뜀, 컴포넌트 연결 규칙(UE 값 틀 `GetBodyInstance()`, `WantsSystemState` 재정의, 부착 weld 거부, 결과 반영 이동 건너뜀, 재구성 hook), 43장 요청(선확보 hook·정정), PMD35–PMD37, 4.5·9.4절 `item` 문구).
- 개정 120(2026-12-18): PH13d 구현(12.11절 — `CookHeightfieldShape`·`BodyShapeElement::CookedHeightfield`, 복원이 256칸 슬롯 재질 테이블을 닮, 만들기를 `CreateHeightfield`로 떼어 body·쿠킹이 같이 씀, 쿠킹 heightfield의 body·표면 꺼내기, 쿠킹 형상은 원소 공간 원점). 지형 TNR8 — PH13 끝.
- 개정 119(2026-12-18): PH13c 구현(12.4절 세부·12.10절 — `PhysicsScene::ReplaceHeightfield`, 형상 다시 만들기는 정점 교체와 같은 `ShapeChange::Deform` 길, 없는 부분은 `StaleHandle`, 쿠킹과 소스를 함께 가진 원소는 쿠킹을 뗌). 지형 TNR8.
- 개정 118(2026-12-17): PH13a·PH13b 구현과 구현 리뷰 반영(12.9절 — `HeightfieldData`·원소 종류·`MakeHeightfield`, Jolt 칸 구멍 수정에 `ProjectOntoSurface`·`GetTrianglesNext` 이어 받기 고침, 메시–heightfield 쌍을 시뮬레이션 filter가 거름, 구멍 번호는 구멍이 있을 때만, center는 Jolt offset, 재질 테이블은 형상마다, `PhysicsLibraryPatch` 2 — 기존 쿠킹 hull·메시는 다시 쿠킹, 칸 재질 hit·마찰·테이블 밖 번호, 표면 꺼내기·내비 선택).
- 개정 117(2026-12-17): PH13 설계 리뷰 반영(12.8절 — 데이터 바꾸기는 형상 다시 만들기 `ReplaceHeightfield`, 양자화 범위 uint16 전체 고정, 재질 테이블 늘 256칸, 양면 태그, Static 전용, 쿠킹 복원 재질, 구멍 수정은 `WalkHeightField` 칸 조건·활성 모서리·`Clone`·직렬화, 표본 채우기는 Jolt 몫).
- 개정 116(2026-12-17): PH13 heightfield 설계(12장 — 지형 요청 TNR8을 사용자 결정으로 지형 세션이 구현: `HeightfieldData`(UE `uint16` (h − 32768)·칸 재질 255 구멍), 원소 종류 `Heightfield`(회전 없음, body scale은 `ScaledShape`, 양면), Jolt 칸 구멍 Rocks 수정(`mHoleMaterialIndex` — 걷기·삼각형 열거·표면·활성 모서리·직렬화, `PhysicsLibraryPatch` 2), 블록 올림 칸은 구멍, 칸 재질은 삼각형 재질 테이블 길, 부분 갱신 `UpdateHeightfield`, 쿠킹 `CookHeightfieldShape`·표면 꺼내기, 단계 PH13a–PH13d).
- 개정 115(2026-12-16): 6.8절 물리 설정에 `maxPhysicsDeltaTime`(1/30, 0.0013–1 — UE `MaxPhysicsDeltaTime`)을 더함(천 시뮬레이션 13.3.2절 CX7b1 hitch 처리).
- 개정 114(2026-12-15): 개정 113 리뷰 반영(11.3.3절 — body 기준 자세는 `PrimitiveComponent::BodyReferencePose` 재정의, skeletal이 뼈 body 생성·`PushBonesToBodies`·`SyncComponentToRootBody`에서 적는다, `SceneComponent` 기준 필드·통지 때 적기 제거, 시험 9 보강).
- 개정 113(2026-12-15): PH12b·PH12c 구현 리뷰 반영(11.3절 — 범위 번호, 기록한 body 기준 자세, 끝 처리 전 미룬 목록 꺼냄, `ScopedOverlapDropped`, 시험 12·13. 11.4절 — 놓는 쪽 UE 차이, `IsConvexGeometryKind`, `UsesBoneBodies`, `ComponentQueryTargetMissing`, 저장소 상한 16).
- 개정 112(2026-12-15): PH12c 구현(11.4절 — base 무시 이동, `IsAttachedTo`·`IsBasedOnActor`, `MovementBaseComponent`, 캐릭터 흉내 제거, `ComponentOverlapComponent`·`OverlapBodyWithBody`, 이동 저장소 빌려 쓰기, 시험 위치).
- 개정 111(2026-12-15): PH12c 설계(11.4절 — `MoveOptions::ignoreBases`와 Actor·SceneComponent `IsAttachedTo`·`IsBasedOnActor`, Pawn `MovementBaseComponent`, 캐릭터 base 따라가기 흉내 제거, `ComponentOverlapComponent`·장면 `OverlapBodyWithBody`, 이동 hit·겹침 저장소 빌려 쓰기, 시험).
- 개정 110(2026-12-15): PH12b 구현(11.3절 — `ScopedMovementUpdate`·`MovementOverlap`·`ScopedMovementRecord`, SceneComponent 범위 기록·Primitive 미룬 겹침·hit, 캐릭터 `PerformMovement`·`StepUp` 범위, 발사체 `simulationUseScopedMovement`, 범위 기록은 파괴 때만 비움(따로 등록을 푸는 공개 경로가 없다), 빌리기는 겹쳐도 되어 hook 안에서도 범위를 연다, body 기준 자세는 자기 범위만 봄, 시험 위치).
- 개정 109(2026-12-15): PH12b 설계 리뷰 반영(11.3절 — `OnMoveCompleted`는 미루지 않음(UE skeletal `MoveComponentImpl`), 범위 기록을 컴포넌트가 깊이별로 갖고 스택 객체는 handle·깊이만(끝난 범위 참조 없음), 등록 해제·파괴 때 비움, 끝 처리는 기록을 먼저 꺼내고 `MoveTeleportScope`로 teleport 전달, 응답 재확인에 null·NoCollision·Actor 없음, `RevertMove` 순서·가장 안쪽만·다른 부모 Warning, skeletal body별 질의 기준은 범위 시작 월드 transform, 비 SceneComponent handle은 Error, 시험 보강).
- 개정 108(2026-12-15): PH12a 리뷰 반영과 PH12b 설계(11.2·11.3절 — 장면 `ComputePenetration`·`DistanceToBody`가 `Result<bool>`(옛 handle·없는 부분은 StaleHandle, 잘못된 값은 InvalidArgument), 컴포넌트 질의는 계약 위반을 Error로 남김, per-poly skeletal은 모든 대상 질의가 찾지 않음, 11.2.5절 1 사실 정정, 시험 보강 — 동률 원소·메시 뒷면·길이 있는 시작 겹침·weld 자식 MTD·최근접점·skeletal 동률·NoCollision·per-poly, 묶은 이동 갱신 `ScopedMovementUpdate` 설계).
- 개정 107(2026-12-15): PH12a 구현(11.2절 — 대상 body 질의 `TraceAgainstBody`·`DistanceToBody`·부분별 `ComputePenetration`, `PrimitiveComponent` 컴포넌트 대상 질의 여섯, 캐릭터 밀어내기가 `LineTraceComponent`를 씀, 시험 위치를 실제 파일로, PH9e2c per-poly 시험의 렌더 상태 전제를 렌더 장면 없음으로 — RS12d2b 뒤).
- 개정 106(2026-12-15): PH12 설계(11장 — 캐릭터 이동(CM13) 접점: 컴포넌트 대상 질의 PH12a(`LineTraceComponent`·`SweepComponent`·`OverlapComponent`·충돌까지 거리, `ComputePenetration` 부분 원소, 캐릭터 밀어내기 해석 trace 바꿈), 묶은 이동 갱신 PH12b, base 무시·`ComponentOverlapComponent`·sweep hit 재사용 PH12c). 5.1절 묶은 이동 문구를 11장으로 잇는다.
- 개정 105(2026-12-11): PH9e9–PH11 묶음 리뷰 반영(리뷰어 1명 — 치명 0, 중요 1, 경미 9). 중요: 접촉 쌍 시작이 body 쌍 충격량이라 루트가 미는 weld body의 떠 있는 자식이 시작·hit를 받았다 → 통지마다 하위 형상 쌍 충격량(Jolt 수정 `GetAppliedManifoldImpulse` — 어댑터 경계 개정 11)으로 시작·hit를 고르고(UE `EventDefaults.cpp:173`), 부분이 둘 이상인 body는 manifold reduction을 끈다(7.1.24절 — Jolt가 법선만 보고 합쳐 하위 형상 ID 하나를 남긴다). 경미: 5.4.1절 다시 만들기는 이어짐으로 문구 정정, 알림 마커를 끄면 잠듦과 상관없이 다음 스텝에 그 쪽 끝·켜면 실제로 민 스텝에 그 쪽 시작, 시험 보강(weld·probe·물리 끔·알림 끄고 켜기·다시 만들기·skeletal 여러 뼈 쌍 하나 — 변이 확인), RadialLimit 견디는 힘 상한 단언과 8.7절 사용 주의, 9.9.8절 UE `GetBodyTransformInternal` 정정(skeletal만 차이), 9.9.9절 CVar 거짓 래그돌과 PH9e9의 기다림, 9.9.10절 시험 파일 이름, `LinearLimitScale` 계약 위반 Error. 반영하지 않음 1: `SetAlwaysCreatePhysicsState`를 `Change()`로 — `Change()`는 렌더 상태 dirty 표시뿐이라 물리 칸에 맞지 않는다(변경 통지·undo와 무관).
- 개정 104(2026-12-11): PH11b 완료(10.6절 — Jolt `JPH_DOUBLE_PRECISION`, 위치 변환 원점 없음·`origin_` 삭제, PA09 상자 탑 10 km·100 km 시험, double에서 드러난 시험 가정 둘 수정, 어댑터 경계 개정 10, 계획 16.5절 개정 요청). PH11 끝.
- 개정 103(2026-12-11): PH11 설계·PH11a 완료(10장 — 큰 월드, 측정 도구 `Tools/JoltPrecision`, float 대비 double step 1.039·ray 1.095·sweep 1.002배, float는 10 km에서 약 1 cm 어긋남, 판정 기준 1.20 이하로 double 위치 build 채택, UE도 Chaos double 위치·물리 원점 이동 없음). 다음 PH11b double 전환.
- 개정 102(2026-12-11): PH10 완료(5.4.1절 — 컴포넌트 쌍 접촉 시작·끝 `componentContactBegan`·`componentContactEnded`, 장면 장부 `JoltPhysicsSceneContactPairs.cpp`, 잠듦은 끝이 아님, 발행은 깨움 이벤트 뒤·hit 앞 — Sparks f3-D6 요청, 외부 관찰자는 Sparks 세션 몫).
- 개정 101(2026-12-11): PH9e13b 완료(9.9.12절 — physics asset body override 물리 재질을 skeletal이 slot 80+i로 요청·대기, 재질 순서 맨 앞, 엔진 런타임 33장 slot 테이블 — PH9e13 끝, 9.9절 테이블의 막히지 않은 항목 끝).
- 개정 100(2026-12-11): PH9e13a 완료(9.9.12절 — 뼈 body 재질 순서 컴포넌트 override → body 재질 → 슬롯 0 물리 재질 → 기본, 슬롯 물리 재질은 모든 skinned 메시가 읽음 `slotBodyMaterials`, 래그돌도 override 머티리얼 대기, 슬롯 변경은 슬롯 0을 따르는 모든 뼈 body 접촉 값 — 9.8절 차이 행 고침, PH9e13b body별 override 남음).
- 개정 99(2026-12-11): PH9e12 완료(9.9.11절 — physics asset constraint `scaleLinearLimits`, skeletal 선형 한계 scale 세 곳이 따름, 9.8절 차이 행 지움).
- 개정 98(2026-12-11): PH9e11 완료(9.9.10절 — PrimitiveComponent `alwaysCreatePhysicsState`, NoCollision에도 body, 충돌 켬 전환은 body 유지, 등록 중 setter는 바로 맞춤 — 9.8절 차이 행).
- 개정 97(2026-12-11): PH9e10 완료(9.9.9절 — CVar `physics.ragdoll.enabled`, 끄면 루트 body만 장면 body, 만들 때만 읽음, 시험 rig 설정 문맥).
- 개정 96(2026-12-11): PH9e9 완료(9.9.8절 — 뼈 고르기는 CM14d 구현, UE 차이 셋 유지, weld 자식은 뼈 body를 고름, 시험 하나)와 9.9.7절 경고 충돌 검사 문장.
- 개정 95(2026-12-11): PH9e8b 리뷰 반영(9.9.7절·7.1.23절 — 깨움 이벤트는 루트 body weld 자식만, 전달 API 경고는 자식 이름, weld 자식 `IsSimulatingPhysics`는 weld body 값, 시험 보강).
- 개정 94(2026-12-11): PH9e8b 완료·PH9e8a 리뷰 반영(9.9.7절 — weld 자식 body API를 weld body와 그 값으로: `WeldBodySettings`·`ApiBody`·`ApiSettings`, 9.8절 차이 행 닫음, 시험 보강) — PH9e8 끝.
- 개정 93(2026-12-11): PH9e8 설계·PH9e8a 완료(9.9.7절 — 뼈 body weld: `WeldTargetWorldTransform`(뼈 body 장면 자세·생성 scale), skeletal 상태 파괴 전 `UnWeldFromThis`, `WeldToBoneBodyUnsupported` 삭제, 9.8절 weld 루트 행을 API 전달 행으로).
- 개정 92(2026-12-11): PH9e7 리뷰 반영(9.9.6절 — 부모 이동 지연은 Tick 안 물리 루프 끝 전만(`World::FramePhysicsPending`), Tick 밖은 UE처럼 바로 갱신, 시험 보강, 9.8절 행 갱신).
- 개정 91(2026-12-11): PH9e7 설계·완료(9.9.6절 — 지연 kinematic 갱신: 장면 표시·합치기, World가 Physics 단계 진입·고정 스텝마다 반영, 뼈 body는 늘 순간이동, 물리 루프 뒤 부모 이동은 바로 갱신, 9.8절 차이 둘).
- 개정 90(2026-12-11): PH9e6b 리뷰 반영(9.9.5절 — 끈 body 거르기는 UE처럼 컴포넌트 sweep만, overlap은 모든 body, body 하나 sweep 경로도 거름, 시험 보강).
- 개정 89(2026-12-11): PH9e6b 완료(9.9.5절 — skeletal `SetAllBodiesBelowPhysicsDisabled`·`IsBodyPhysicsDisabled(bone)`, 켤 때 뼈 자세 순간이동, 컴포넌트 body별 질의가 끈 body를 건너뜀 — PH9e6 끝).
- 개정 88(2026-12-11): PH9e6a 리뷰 반영(9.9.5절 — Static 끄기 무동작(UE `IsRigidBody`), 끌 때 깨움을 충돌하는 층으로 좁힘, 끈 Dynamic awake 읽기 참, 시험 보강).
- 개정 87(2026-12-11): PH9e6a 완료(9.9.5절 — 장면 `SetBodyPhysicsDisabled`·`IsBodyPhysicsDisabled`, Jolt broadphase 빼기·Dynamic 속도 유지·닿는 body와 joint 상대 깨움(Chaos `WakeNodeIslands`)·joint 켜짐 `JointRuns`·깨움 경로 막기, PH9e6b에 컴포넌트 질의의 꺼진 body 거르기 더함).
- 개정 86(2026-12-11): PH9e5 리뷰 반영(9.9.4절 — 시험 보강: 그래픽 부모 누적 순서·complement 거짓·위치 skipCustom·Slerp 모드 twist만·장면 drive 효과, 9.8절 차이 두 행).
- 개정 85(2026-12-11): PH9e6 설계(9.9.5절 — UE 5.8 `SetAllBodiesBelowPhysicsDisabled`·Chaos 입자 끔 확인, PH9e6a 장면 `SetBodyPhysicsDisabled`(Jolt broadphase 빼기·joint 끔·깨움 막기)와 PH9e6b skeletal로 나눔).
- 개정 84(2026-12-11): PH9e5 설계·완료(9.9.4절 — UE 5.8 `UpdateRBJointMotors`·`SetAll*Motors*`·`SetNamedMotors*` 확인, instance 프로필 drive 값과 `PushConstraintDrives`, 목표 quaternion 순서, 루트 멈춤 UE 그대로, drive 값 검증).
- 개정 83(2026-12-11): PH9e4c 리뷰 반영(9.9.3절 — `PhysicsAssetShared` export 타입 키, override 경로는 먼저 찾고 없을 때만 lease 범위, 읽기는 access 무관 전제, 시험 보강). PH9e4 끝.
- 개정 82(2026-12-11): PH9e4c 설계(9.9.3절 — physics asset 로드 사본을 객체 단위로: loader 객체 공유 값 ERD82(약한 참조), `AcquirePhysicsAssetShared`로 메시·override 경로 통일).
- 개정 81(2026-12-11): PH9e4b 리뷰 반영(9.9.3절 — 공용 `ConvexBakeUsesIdentity`, 적중·미적중 진단 차이와 시험 빈칸을 한계로 기록).
- 개정 80(2026-12-11): PH9e4b 설계·완료(9.9.3절 — physics asset 너겟: bucket `physics`, 지역 키는 형식·convex 입력만, 값은 헤더와 hull, 적중 경고·손상 적중·verify 규칙).
- 개정 79(2026-12-11): PH9e4a 리뷰 반영(9.9.3절 — body 수 상한 검사, bulk 실패 로그 중복 제거, 건너뜀 Warning 문구, 로드 시험 셋(형식 불일치 Warning·ref 수 불일치·빈 ref), 7.1.30절 PH6e3c에 정적 메시 재쿠킹 영향).
- 개정 78(2026-12-11): PH9e4a 완료(9.9.3절 — 교차검증 반영: cookKey는 쿠킹 형식 전체 필드(정적 메시도 — 7.1.30절 PH6e3c 보강), 진단 위치 `PhysicsAssetCookSetting`, 장치 없는 프로파일도 굽기, 다른 메시 사이 사본 공유는 PH9e4c).
- 개정 77(2026-12-11): PH9e4 설계(9.9.3절 — UE 5.8 body setup 쿠킹 데이터 확인, `PhysicsAsset::cookedFormat`·`PhysicsAssetBody::cookedConvexes`, 검증 `CookedCollision`, MeshTools `PhysicsAssetCookProcessor`, 공용 설정 꺼내기·쿠킹 bulk 읽기, 단계 PH9e4a·PH9e4b 너겟).
- 개정 76(2026-12-11): 채널 overlap 응답 정정(9.9.2절 — `ComponentOverlapAllByChannel` 질의 응답은 자기 컴포넌트 응답 묶음, UE 5.8 `BodyInstance->GetResponseToChannels()` — 그 전 모든 채널 Block 기본값, 엔진 런타임 35장 물리 볼륨 고르기 문구도 정정).
- 개정 75(2026-12-11): PH9e3 리뷰 반영(9.9.2절 — sweep hit `location`·`traceStart`·`traceEnd`는 질의 궤적 기준, body마다 겹침 버퍼 비움, 루트 body 조건이 같은 이유, 합친 순서, 시험 보강).
- 개정 74(2026-12-10): PH9e3 설계·완료(9.9.2절 — UE 5.8 skeletal 컴포넌트 sweep·overlap·채널 overlap 확인, `QueryBodies` 가상, 모든 질의가 body 실제 형상 자리를 씀, 결과 합치기 규칙, 9.8절 차이 셋).
- 개정 73(2026-12-10): PH9e2c 리뷰 반영(9.9.1절 — 컴포넌트 이동 teleport 값을 그대로 넘김(`ResetPhysics`도 순간이동, UE per-poly 갈래), 동적 body 속도 유지 기록, Warning `PerPolySkinningFailed`·다시 만들 때 다시 알림, 비용 기록, 시험 보강).
- 개정 72(2026-12-10): PH9e2c 완료(9.9.1절 — per-poly CPU skinning 갱신 `UpdatePerPolyToAnim`·`SkinPerPolyVertices`, 컴포넌트 이동은 transform만, 생성 scale, 실패 Warning 규칙, 9.8절 렌더 상태 없음 차이).
- 개정 71(2026-12-10): PH9e2b2 리뷰 반영(9.9.1절 — per-poly body 결과를 컴포넌트에 되돌리지 않음(`CouplesTransformWithBody`), `ComputePenetration`은 루트 body 경로, weld Warning 한 번, 메시 변경 때 소스 없음 다시 알림, 장면 `deformableOrigin`).
- 개정 70(2026-12-10): PH9e2b2 완료(9.9.1절 — per-poly 물리 상태, PrimitiveComponent `AllowsWeldToParent`·`SendsTransformToBody` hook, 슬롯 물리 재질 공용 도우미·`perPolySlotMaterials`, 9.8절 per-poly 차이 셋).
- 개정 69(2026-12-10): PH9e2b1 리뷰 반영(9.9.1절 — 새 deformable 소스를 넣으면 진단, 정점 교체는 자유도 구속·constraint frame을 다시 맞추지 않음, 슬롯 조회표 축소, 시험 보강).
- 개정 68(2026-12-10): PH9e2b1 완료(9.9.1절 — `BodyShapeElement::deformable`·`DeformableTriangleMesh`, 장면 `ReplaceDeformableVertices`, Release 실행 중 만들기·캐시 밖·처음만 진단, `TriangleMeshReport`, 모두 퇴화한 나눈 메시는 빼고 만듦).
- 개정 67(2026-12-10): PH9e2a 리뷰 반영(9.9.1절 — 삼각형 없는 LOD 0은 소스 없음 `NoTriangles`, per-poly 읽기가 렌더 검증을 직접 부름, 꺼내기 data 크기 확인, 시험 보강 — 영향 8칸·섹션 역순·꺼내기 실패·Warning 수)과 PH9e2b1 구현 세부(deformable 원소 진단은 처음만, 다시 만들 때 그 자세의 퇴화 삼각형은 Jolt가 받지 않아 뺌, `ShapeChange::Deform`).
- 개정 66(2026-12-10): PH9e2a 완료(9.9.1절 — 메시 `enablePerPolyCollision`, LOD 0 per-poly 소스 `ExtractSkeletalMeshPerPolySource`·`ReadSkinnedPerPolySource`, 미룸 이유 `TriangleMeshDeferral`을 자기 헤더로 옮기고 `CorruptRenderData` 더함, 0 가중치 칸은 뼈 0으로 담음, PH9d3c 때 놓친 SkeletalMeshComponent 칸 수 시험 정정).
- 개정 65(2026-12-10): 9.9절 미룬 항목 순서(사용자 지시 "순서대로" — 9.8절 목록 순, 막힌 cloth·radial 쌓기·전용 서버는 건너뜀)와 PH9e2 per-poly 충돌 설계(UE 5.8 확인, 메시·컴포넌트 칸, LOD 0 소스, 컴포넌트 body 하나, CPU skinning 갱신, Release 실행 중 삼각형 예외 `deformable`·`ReplaceDeformableVertices`, 리뷰어 1명 교차검증 반영 — 자기 overlap 없음·컴포넌트 단위 API·weld 없음·위상 고정·렌더 상태 무관 갱신).
- 개정 64(2026-12-10): PH9e1 리뷰 반영(9.5절 — 시험 4는 override 읽기만 쥐어 메시가 먼저 온 상태를 보고, 시험 6은 비동기 실패 통지 경로를 정확히 셈).
- 개정 63(2026-12-10): PH9 문서를 절 파일로 나눔(09-Ragdoll/), PH9e를 PH9e1·PH9e2로 나누고 PH9e1 완료(9.5절 — skinned 메시 로더 시험 rig `SkeletalMeshPhysicsLoadTests.cpp`, 메시 로드 통지의 physics asset·사본 나눔·physics 없는 메시, override 먼저·나중·null·로드 실패).
- 개정 62(2026-12-10): PH9d3c 리뷰 반영(9.5절 9 — weld 루트의 kinematic 뼈 body는 UE처럼 자식 시뮬레이션 끔·경고 없음, 끊기 drive 조건은 UE `angularMode`별 마커, `SetAngularLimits`는 장면 먼저·거부면 무변경, `NoConstraintIndex`, 시험 보강).
- 개정 61(2026-12-10): PH9d3c 완료(9.5절 9 — skeletal constraint 찾기·각 읽기·각 한계·끊기·프로필·`constraintBroken`, instance 프로필 값 `constraintValues_`·`GetConstraintInstanceValues`, weld 루트 찾기는 UE처럼 skeletal에서 멈춤 — `StopsWeldRootSearch`·Warning `WeldToBoneBodyUnsupported`, 9.8절 weld 루트·각 한계 행).
- 개정 60(2026-12-10): PH9d3b 리뷰 반영(9.5절 — `GetBodyInstanceSettings`, 읽기 실패 Warning, `SetAllBodiesCollisionObjectType` 두지 않음, 통지 AND 문구, 9.8절 재질 override 질량).
- 개정 59(2026-12-10): PH9d3b 완료(9.5절 — skeletal 일괄 API, 충돌 통지·충돌 값 바뀜·재질 override의 모든 body 경로 `PushBodyCollision`·`OnBodyMaterialRefreshed`, 깨움 이벤트는 UE 5.8처럼 body마다 루트 body 값으로 거름, 9.8절 모든 body 자세 입력).
- 개정 58(2026-12-10): PH9d3a 리뷰 반영(9.5절 8 — 뼈 있는 body는 형상이 없어도 에셋 실행 값, 루트 body 값이 없으면 경고 없음, PH9d3b에 깨움 이벤트 body별 판정, 9.8절 `PendingRadialForces`).
- 개정 57(2026-12-10): PH9d3을 PH9d3a–PH9d3c로 나누고 PH9d3a 완료(9.5절 8 — 컴포넌트 단위 body API의 루트 body 경로 `RootPhysicsBody`·`RootBodySettings`, body별 실행 값, skeletal `GetMass`·radial·중력 재정의, 가상 `GetBodyHandle(bone)` — CM14d 요청).
- 개정 56(2026-12-10): PH9d2 리뷰 반영(9.5절 — 메시 교체 때 `OnPoseStateReset`, 클립 평가 앞 섞기 되돌림, 미루는 중 bounds·소켓 통지는 end physics 마무리, 미룸은 Tick 앞에서 정하고 조건이 바뀌어도 해소, frame은 `World::LastStep`).
- 개정 55(2026-12-10): PH9d2 완료(9.5절 — 시뮬레이션 전환·섞기 무게·end physics 등록, 애니메이션 → body, 루트 이동·섞기·마무리, `physicsTeleported`, `AnimationComponentPose`·`AnimationLocalPose`, 로더 경로 시험은 PH9e로).
- 개정 54(2026-12-10): PH9d1 리뷰 반영(9.1·9.5절 — solver 반복 수·중력 AND·루트 COMNudge, `transformToRoot_` scale 없음, 뼈 없는 body, Static constraint 빈 칸, convex Warning 한 번, 9.8절 선형 한계 scale·body 재질 순서·weld 루트).
- 개정 53(2026-12-09): PH9d1 완료(9.5절 — `physicsAssetOverride`·`ComponentPhysicsAssetSlot`, 메시 사본의 physics asset, SkeletalMeshComponent 래그돌 생성·파괴·찾기, `IsBodySimulating`·`BodyBlendWeight`).
- 개정 52(2026-12-09): PH9c 리뷰 반영(칸 재사용 Kinematic 목표 중복, Fixed hook 목표는 그 스텝에 닿음 — 장면 `SetFixedStepLoop`, pause 중 end physics 없음, RadialForce 컴포넌트 한 번, overlap 단위 Rocks 결정 9.8절, Modular 시험 목록).
- 개정 51(2026-12-09): PH9d를 PH9d1–PH9d3으로 나누고 PH9d1 구현 세부(9.5절 — override slot·로드 사본, 생성·파괴·찾기, 통지는 `componentPhysicsStateChanged`).
- 개정 50(2026-12-09): PH9c 완료(9.4절 — articulated body 번호·뼈 이름과 hit·overlap item, `multiBodyOverlap`, 결과 반영 제외, end physics 콜백, 충돌 끔 쌍 API, Kinematic 목표 프레임 스텝 나눔 PMD34 — 엔진 런타임 `TickContext::fixedStepCount`).
- 개정 49(2026-12-09): PH9 설계(9장) — CM7 뒤 컴포넌트 세션 CM14가 physics asset·래그돌을 기다려 착수(사용자 "순서대로"). 역할: 물리 세션 = 에셋·장면·SkeletalMeshComponent 물리 상태, 컴포넌트 세션 = CM14. 데이터 이동(PMD30), `PhysicsAsset` 에셋·검증·로드 사본, `BodyCreateDesc` 뼈 값·hit·overlap item(PMD32), end physics 콜백(PMD31), 충돌 끔 쌍 API, 래그돌 생성·전환·무게·kinematic 따라가기·루트 이동·pose 섞기·일괄·constraint·순간이동 통지, 루트 body 경유(PMD33), 미룬 것(9.8절). PhysicsAsset 임포트는 언리얼 교환 범위 밖이라 사용자 결정 대기. 리뷰어 1명 반영(치명 3 — 전환 때 무게 0·1, skeletal은 부모에서 떼지 않음, follower에 섞인 pose / 중요 — end physics는 hit 뒤, `AngularRotationOffset` 런타임 미사용, overlap item은 `multiBodyOverlap`일 때만, 섞기의 부모 물리 값·kinematic 뼈·루트 scale, 물리 충돌·전용 서버 조건, 등록 재평가, `transformToRoot` 재는 때, 프로필 scale·None·없음, `BreakConstraint` drive 끄기, `ForEachBodyBelow` None 규칙, 모든 body로 넓히는 API, Static 컴포넌트 constraint, 사본 위치·형상 변환 공용화, 쌍 API 몫, 루트 body 경로 테이블, kinematic 목표 스텝 나눔(PMD34), 섞기 입력 `animationPose_`, articulated 깨움 이벤트, CM14 접점 — local pose·생성 통지·body 번호).
- 개정 48(2026-12-08): PH8e3 완료 — Jolt `SixDOFConstraint::SetLimitsRestitution`(선형·swing·twist·선형 문턱·각 문턱): 활성인 hard 한계 part(축별 선형 — 고정 축 빼고·반경·swing·twist)에 접근 속도 Jv가 문턱을 넘으면 속도 bias e·Jv(목표 −e·Jv), 접근 속도는 `SetupVelocityConstraint` 끝에서 읽고 Setup job이 중력 job을 기다리게 함(`PhysicsSystem.cpp` — 힘 뒤·warm start 전 속도, UE Init 속도), 장면은 UE 값(soft 한계는 0, 문턱 0.01 cm/s·0.01 rad/s)을 넘기고 restitution 근사 Warning·`ConstraintLimitApproximated` 진단을 지움, 시험 10개(`PhysicsConstraintRestitutionTests.cpp`), 리뷰어 1명 반영(warm start 직전에 읽던 접근 속도에 같은 island의 앞선 warm start 충격량이 섞이던 것 — Setup 끝·중력 의존으로 옮김, 힘 뒤 속도·사슬·팔·두 동적 body twist 시험, 회전 restitution 0이면 건너뜀, 눌린 body가 잠들지 않는 차이 기록), PMU9는 restitution과 무관해 그대로 엶(사람 확인), 어댑터 경계 10.11절.
- 개정 47(2026-12-08): PH8e2 완료 — Jolt `SixDOFConstraint` 반경 선형 한계(`SetRadialTranslationLimit` — Limited 선형 축 둘이면 원기둥·셋이면 구, part 하나·축 n = 사영 변위 방향, hard는 당기기만+위치 보정, soft는 λ 양쪽), 선형 soft 규칙을 각 soft와 맞춤(감쇠만 있으면 damper, λ 양쪽, ωdt ≥ π·고정 축은 hard — float 상한도 맡는다), 반경 근사 Warning 지움, 시험 9개(`PhysicsConstraintRadialLimitTests.cpp`, 고정 장치 `PhysicsConstraintSoftScene.h`로 나눔), 리뷰어 1명 반영(원기둥 시험 body 충돌 — 경우마다 장면·등가속 단언, 실행 중 전환·반경 강성 경계·원 궤도·두 동적 body 시험, 고정 축 hard, Setup assert, step 안 재판정·축 다시 잡기·부딪히는 스텝 v·dt·원 궤도 감속 기록), 어댑터 경계 10.10절.
- 개정 46(2026-12-08): PH8e 설계 — PH8e1(각 soft)·PH8e2(반경 선형 한계)·PH8e3(한계 restitution)으로 나눔, Jolt 확장 방식(8.4절). PH8e1 완료 — Jolt `SwingTwistConstraintPart` swing·twist 한계 spring(감쇠만 있으면 damper, step 동안 λ 양쪽 — UE `SolveRotationConstraintSoft`, 위치 단계 보정 뺌, 스텝이 풀 수 없는 강성 ωdt ≥ π는 hard), 장면 가속도 방식 ×100000·×1000, 각 soft 근사 Warning 지움, 시험 7개(`PhysicsConstraintSoftLimitTests.cpp`), 리뷰어 1명 반영(UE 기본 soft가 팔이 긴 body에서 되튀던 것 — 강성 경계 규칙, 반복마다 다시 판정하지 않는 차이·drive 목표 잘림 기록, 시험 이름 상수), PMU9(경계 아래 강성의 팔이 긴 body — UE 대조) 열림, 어댑터 경계 10.9절.
- 개정 45(2026-12-08): PH8d 완료 — 끊김 문턱(`ConstraintBreakSettings`·`SetConstraintBreak`), 끊김 통지(`PhysicsConstraintBrokenFn` — PhysicsResults가 자세 반영 전에), `ReadConstraint` 힘·토크·broken, 끊긴 뒤 setter WrongContext, 시험 8개(`PhysicsConstraintBreakTests.cpp`·`PhysicsConstraintBreakWorldTests.cpp`). 설계 세부 — PMU8 닫음(UE `OnSyncBodies` 순서: 끊김 → 자세 반영 → 깨움 → hit), 힘 부호(자식이 받는 쪽 — Chaos 입자 순서 뒤집음), 문턱 비교 `>`, 힘 읽기는 힘(UE는 힘 × dt — PMD29), 풀 구속은 `Update` 직전에 표시, 잠든 구속은 마지막 값·끊김 안 봄, 끊긴 구속은 끊긴 step 값 유지, Jolt 수정 `GetTotalWorldSpaceImpulse`(어댑터 경계 10.8절).
- 개정 44(2026-12-08): PH8c 완료 — drive(위치·속도·자세, SLERP·TwistAndSwing, 가속도·힘 방식, 실효 Locked 축 끔, SLERP 각속도 스텝마다 자식 축 투영), `SetConstraintDrives`·`CreateAnchorBody`, 시험 12개(`PhysicsConstraintDriveTests.cpp` — 리뷰어 1명 반영: SLERP 각속도 스텝마다 투영·힘 방식 단위·팔 길이 유효 질량 시험, 자식 frame 구분, weld 문장 정정). 설계 세부 — drive 값 형식은 리플렉션 struct(CM14b), PMU7 닫음(setter는 UE처럼 깨우지 않는다), 가속도 방식 최대 힘은 Jolt `MotorSettings::mMassNormalizedLimits`로 hard 유효 질량을 곱한다(PMD28, 어댑터 경계 10.7절), SLERP 각속도 투영 시점, anchor body는 `NoCollision` Kinematic(QueryOnly 층).
- 개정 43(2026-12-08): PH8b 완료 — constraint 생성·파괴·frame·한계·충돌 끔(GroupFilter)·상대 각도 읽기, body 삭제 떨어짐·질량 중심 이동 통지. 리뷰어 1명 반영(생성 깨움을 UE 그대로 — 월드·Static·Kinematic 상대면 깨움, frame scale 1·float 범위 검증, 시험 보강 — 칸 재사용 group·swing 읽기·실행 중 선형 한계·부모 쪽과 질량 덮어쓰기 질량 중심). setter 깨움은 PMU7(PH8c).
- 개정 42(2026-12-08): PH8 constraint 설계(8장 — 컴포넌트 세션 CM14b 요청, UE `FConstraintInstance`·Chaos joint 대응, Jolt `SixDOFConstraint` 사상, 끊김 통지 함수 포인터, PhysicsHandle anchor body, PMD23–PMD27, PMU7·PMU8). 리뷰어 1명 반영(치명 1 — 목표는 constraint 공간이라 축 재배치 없음 / 중요 8 — 위치만 drive는 damping 0, Locked 축 motor·spring 끔, 충돌 끔은 Jolt `GroupFilter`(접촉 cache 앞), 목표 공간 확정, PhysicsHandle Chaos 값 그대로(`solverValues`), 끊김·힘은 Jolt 월드 충격량 합 확장, 질량 중심 이동은 `NotifyShapeChanged`·weld 자식은 재생성 길 / 경미 10).
- 개정 41(2026-12-04): PH6e3c 쿠킹 물리 설정 전달(7.1.30절 — `asset-cook`이 프로젝트 `Config/Engine.json`을 프로세스 설정 문맥 Project 층으로 넣고, 정적 메시 처리기가 그 `PhysicsSettings`로 굽고 margin을 cookKey에 넣는다 — UE `GetGeometryDDCKey`).
- 개정 40(2026-12-04): PH7 끝 — PH7b1a·PH7b1b·PH7b2a·PH7b2b·PH7b3. PH7b2를 런타임(PH7b2a)·쿠킹(PH7b2b)으로 나눴다. hit 재질은 에셋 id(World는 에셋 객체를 쥐지 않는다), 접촉 hit 재질은 UE처럼 상대 쪽이다.
- 개정 39(2026-12-02): PH7a2 완료(19d637085). PH7b를 PH7b1a(Material 모듈 — 머티리얼 스펙의 "hard로 바꾸지 않는다"를 뒤집음, UE와 같고 메시와 함께 상주)·PH7b1b·PH7b2·PH7b3으로 나눔. 삼각형 재질은 Jolt 32개 한도라 압축 번호와 메시 나눔, manifold reduction은 끄지 않는다(UE constraint 재질 하나). 머티리얼 슬롯 변경은 질량을 다시 계산하지 않는다(UE `SetMaterial`).
- 개정 38(2026-12-02): PH7a1 완료(294148803). PH7a2: World 모듈은 에셋을 못 읽으므로 override 재질은 World 해석 접점(`BodyMaterialResolver` — 물리 장면 접점과 같은 규칙)으로 요청하고 WorldIntegration이 `ComponentAssetLoader`로 구현한다. 메시 물리 재질은 hard 참조(UE BodySetup `PhysMaterial`). `BodyMaterial`은 Collision으로 옮기고 컴포넌트 값 setter는 없앤다(UE에 없다).
- 개정 37(2026-12-02): CY2 완료(24f03f9e3), PH7을 PH7a(물리 재질 에셋·body 재질·접촉 결합·override·메시 재질)와 PH7b(머티리얼 물리 재질·삼각형별 재질·hit 재질)로 나눔(7.1.31절 — 07e). UE 5.8 결합은 두 재질 결합 방식의 큰 값이고 override 플래그는 효과가 없다.
- 개정 36(2026-12-02): PH6e5a 완료(58085b0ee), CY2 착수(Cylinder 형상 4.5절 — 실린더 원소·질의 형상, 메시 `CollisionCylinder`).
- 개정 35(2026-12-02): PH6e5를 PH6e5a(`ComplexCollisionMesh` — 쿠킹 Build 의존)로 줄이고, 삼각형별 물리 재질은 물리 재질 에셋이 먼저 있어야 하므로 새 PH7(물리 재질 에셋)로 옮긴다.
- 개정 34(2026-12-02): PH6e3b 완료(5264576c7), PH6e4를 결정으로 닫음(7.1.30절 — 전용 서버·스트리밍 LOD의 complex 충돌은 쿠킹 삼각형이 맡고 소스 범위 읽기는 하지 않는다, UE 쿠킹 빌드도 쿠킹 데이터만 쓴다. 에디터 패키지 삼각형은 에디터 렌더 데이터 단계가 renderData를 채우면 생긴다).
- 개정 33(2026-12-02): PH6e3a 완료(ce0674c02), PH6e3b 구현 세부(7.1.30절 — StaticMesh 쿠킹 패키지에 물리 쿠킹 형상을 싣고 로드가 원소에 붙인다. 물리 byte는 메시 너겟 값에 함께, 쿠킹 물리 설정은 기본값 — 프로젝트 설정 전달은 후속).
- 개정 32(2026-12-02): PH6e2 완료(7bd012be8), PH6e3을 둘로 나눔(7.1.30절 — PH6e3a 물리 쿠킹·복원, PH6e3b StaticMesh 쿠킹·로드). PH6e3a: 쿠킹 형상 형식(`CookedShapeFormat` — Jolt 판·commit·patch·schema·축·단위·margin 설정)이 장면 값과 다르면 거부하고(개발 구성은 소스가 있으면 원인 Warning 뒤 실행 중 만들기), 쿠킹 hull은 scale 1 margin으로 굽는다(Jolt radius는 안쪽 hull 값 — UE 감싸기 margin과의 차이는 한계).
- 개정 31(2026-12-02): PH6e1 완료(596080881), PH6e2 구현 세부(7.1.30절 — StaticMesh 인스턴스 사이 사본 공유: loader 공유 값(엔진 런타임 33.5절 ERD81)으로 같은 에셋 객체의 로드 사본을 한 번 읽고, 컴포넌트는 소스 포인터를 나눠 PH6e1 캐시가 인스턴스 사이에 맞는다. UE BodySetup은 메시 하나).
- 개정 30(2026-12-01): PH6d2 완료(944d9abf2), PH6e를 다섯으로 나눔(7.1.30절 — PH6e1 장면 공유 형상, PH6e2 인스턴스 사이 사본 공유, PH6e3 쿠킹 형상 너겟, PH6e4 미룬 삼각형, PH6e5 `ComplexCollisionMesh`·삼각형별 물리 재질). PH6e1: hull·메시 안쪽 형상을 소스 동일성 키로 장면 안에서 공유하고 마커는 body별 `ScaledShape` 감싸기에 두며, 항목은 쓰는 body가 있는 동안 산다(2.4절 개정 — 단순 형상은 body마다).
- 개정 29(2026-12-01): PH6d1b 완료(a17c49a49), PH6d2 구현 세부(7.1.29절 — `ComputePenetration`은 단순 역할 잎만(UE `OverlapTest` `bTraceComplex` 거짓), 단면 메시는 ray·길이 있는 sweep이 뒷면을 거르고(잎 bit 58 삼각형·59 양면, Jolt는 뒷면을 모으고 수집기가 거름) 양면 뒷면 ray 법선은 ray 쪽, overlap·MTD·길이 0 sweep은 뒷면도 겹침, `BodyShapeElement::doubleSided`·StaticMesh `doubleSidedGeometry`).
- 개정 28(2026-12-01): PH6d1a 완료(eeb336927), PH6d1b 구현 세부(7.1.29절 — 렌더 LOD bulk의 충돌 켠 섹션 삼각형을 v0·v1 교환으로 읽기, `TriangleMeshDeferral` 미룸(Release·스트리밍·stream 없는 LOD·렌더 LOD 없음), complexity별 원소 질의 역할, `ComplexAsSimple`은 원소 운동 규칙 `BodyElementMotionRule` — Dynamic body에서만 단순 형상, 장면이 운동 전환·weld 때 적용)와 리뷰 반영.
- 개정 27(2026-12-01): PH6c4 완료(383ca7b31), PH6d 하위 단계와 PH6d1a 구현 세부(7.1.29절 — `TriangleMeshData`·`BodyShapeElement` 질의 역할(UE SimpleCollision·ComplexCollision 마커), Jolt `MeshShape`+`ScaledShape`, `traceComplex` 잎 필터, complex 전용 잎은 시뮬레이션 안 함, 메시끼리 쌍 버림·동적 body 메시 Warning)와 리뷰 반영.
- 개정 26(2026-12-01): PH6c3 완료(fb254c10a), PH6c4 구현 세부(7.1.28절 — Collision `BodyCollisionDefaults`·StaticMesh `defaultCollision`·`PrimitiveComponent::UseExternalCollision`(UE처럼 자기 값으로 복사, 테이블에 없는 이름은 Rocks 등록 규칙), 교환 세션 rocks-43이 UE 값 채우기 맡음)와 리뷰 반영. 메시 인스턴스 hull 공유는 PH6e로 옮김.
- 개정 25(2026-12-01): PH6c2 완료(b63bc36ce), PH6c3 구현 세부(7.1.27절 — convex 원소: 점 → Jolt hull, 크기 scale은 ScaledShape, Release는 실행 중 hull 거부, 메시 convex 점은 패키지 bulk에서 읽어 컴포넌트 할당기로 깊게 복사)와 리뷰 반영. 메시 인스턴스 hull 공유는 PH6c4로.
- 개정 24(2026-11-29): PH6c1 완료(cd7cbb2a3), PH6c4(메시 기본 충돌 값·`useDefaultCollision`)를 나누고 PH6c2 구현 세부(7.1.26절 — 메시 단순 충돌 원소).
- 개정 23(2026-11-28): PH6b 완료(PH6b3 1b14568c8), PH6c 하위 단계 PH6c1–PH6c3과 PH6c1 구현 세부(7.1.25절 — 메시 로드 시스템은 렌더 세션 동의로 공용 `ComponentAssetLoader`, 엔진 런타임 33장).
- 개정 21(2026-11-28): PH5a 완료(f389040ac — 리뷰 반영: 반발 문턱은 Chaos 가속도 문턱 × dt), PH5b 구현 세부(7.1.16절 — DOF).
- 개정 20(2026-11-27): PH4e 완료(6a83ef764 — PH4 끝), PH5 하위 단계 PH5a–PH5d와 PH5a 구현 세부(7.1.15절, 07c-StageDetailsPH5.ko.md).
- 개정 19(2026-11-27): PH4d 완료(5162526b3 — 리뷰 반영), PH4e 구현 세부(7.1.14절 — 이벤트 필드 여섯, HitResult 리플렉션, 대기 겹침의 sweep 결과, 깨움·잠듦은 PH5).
- 개정 18(2026-11-27): PH4c 완료(1430bbac0 — 리뷰 반영), PH4d 구현 세부(7.1.13절 — 침투 해소는 UE처럼 MovementComponent, ComputePenetration·GetCollisionShape는 PrimitiveComponent).
- 개정 17(2026-11-27): PH4b 완료(b8a28157e), PH4c 구현 세부(7.1.12절) — 5.4절 스텝 합치기 정정(UE key는 쌍과 solver 시간), UE 5.8 hit 문턱 미적용 확인.
- 개정 16(2026-11-27): PH4a 완료(8c0c73b51), PH4b 구현 세부(7.1.11절)·구현·리뷰 반영.
- 개정 15(2026-11-27): PH3c2 완료(eeac7c45 — PH3 끝), 구현 세부를 07a·07b로 나눔, PH4 하위 단계와 PH4a 구현 세부(7.1.10절), 5.1절 pullback 거리 정정.
- 개정 14(2026-11-27): PH3c1 완료(70cc3bcb), PH3c2 구현 세부(7.1.9절).
- 개정 13(2026-11-26): PH3b 완료(eff5569c), PH3c 하위 단계와 PH3c1 구현 세부(7.1.8절).
- 개정 12(2026-11-26): PH3a 완료(79b8779b), PH3b 구현 세부(7.1.7절).
- 개정 11(2026-11-26): PH2d 완료(05226c41 — PH2 끝), PH3 하위 단계와 PH3a 구현 세부(7.1.6절).
- 개정 10(2026-11-26): PH2c 완료(e67a082b), PH2d 구현 세부(7.1.5절 — 운동 종류 전환·필터·형상·scale·Mobility, 리뷰 반영).
- 개정 9(2026-11-26): PH2b 완료(6ba9c214 — 리뷰 반영: 크기 0·shear에서도 body, 옮긴 잠든 body 깨움), PH2c 구현 세부(7.1.4절).
- 개정 8(2026-11-26): PH2a 완료(fcfe9ad4), PH2b 구현 세부(7.1.3절).
- 개정 7(2026-11-26): PH1 완료(PhysicsSimulate 연결·Sandbox 등록), PH2 하위 단계와 PA 시험 배정(7.1.2절).
- 개정 6(2026-11-25): PH1 착수 — 구현 세부(7.1.1절), PMD20–PMD22.
- 개정 5(2026-11-25): PMU3·PMU4를 UE 원본으로 닫았다. `maxLinearVelocity` 기본은 사실상 없음(PMD18), DOF 잠금 기준은 월드 축·생성 시점(PMD19, 한계 둘). 미확인 항목이 없다.
- 개정 4(2026-11-25): PMU2를 닫았다. Jolt 접촉 캐시의 solver 충격량을 읽는 추적 가능한 수정과 시험(어댑터 경계 10.6절)으로 `normalImpulse`를 UE처럼 solver 값으로 바꿨다(6.4절, PMD14).
- 개정 3(2026-11-25): UE용 Jolt 공개 플러그인 UnrealJolt(369ef176)와 대조했다(어댑터 경계 11절). 설계는 바뀌지 않았다: 좌표(행렬식 +1)·채널 응답 필터·`MoveKinematic`·결과 반영에 보간 없음은 그대로 두고, PMU2는 UnrealJolt도 추정값을 써서 닫지 않는다.
- 개정 2(2026-11-25): 리뷰어 1명 대조 반영(치명 2 — object 층 bit가 broadphase 층을 정하지 못함, Kinematic 속도 남음 / 중요 8 — Kinematic 즉시 이동, simulate 컴포넌트 떼기, 프레임 안에서 잠든 body 반영, Fixed hook 낡은 transform, 즉시 재생성 API·실패 정책, Jolt 마찰은 body 값·결합 함수 전역·반발 문턱, startAwake·overlap은 Actor 단위, Editor·Preview step 없음 / 경미 8 — 계획 16.2·16.3절 개정 요청, `mAllowDynamicOrKinematic` 불필요, DOF 전부 잠금·CustomPlane, `updateMassWhenScaleChanges`, 접점에 침투·깨움·속도, 0 스텝 프레임 이벤트, 접촉 합치는 순서·hit 문턱, 인용 3곳, scale 0·traceComplex UE 차이, Gameplay 의존 대신 설정 목록). PMU6을 닫았다(시뮬레이션 컴포넌트는 부착되지 않으므로 순서 문제가 없다).
- 개정 1(2026-11-25): 초안. UE 5.8.4 조사 두 갈래(body 수명·step, 질의·이동·이벤트)를 근거로 썼다. 쓰는 중 UE 원본으로 확인해 PMU1(AllObjects에 이름 없는 채널 포함)·PMU5(기본 물리 재질·결합 방식)와 기본 DOF(Full3D)를 닫았다.
