# 천 시뮬레이션 — 6. 단계·결정·요청·시험

[목차](README.ko.md)

## 6. 단계·결정·요청·시험

### 6.1 단계

착수는 계획 순서를 따른다(README — 계획 15.1·33.2절 M8/M9, P3). 사용자가 앞당기라고 하면 CX1부터 이 순서로 한다. 단계마다 구현 전에 그 단계 세부 절(UE 원본 식·줄 번호·대조 값)을 이 문서에 덧붙이고, 리뷰어 한 명이 설계·구현을 교차 검증한다.

| 단계 | 내용 | 선행 |
|---|---|---|
| CX0 | 이 설계(개정 1·2) | — |
| CX1a | 데이터 타입(2.2–2.5절)·리플렉션·검증(2.7절), SkeletalMesh `clothing`, UE 미사용 칸 판정(7장) | — |
| CX1b | 렌더 바인딩(2.6절): `SkinnedRenderLod::clothSections`·매핑 stream·원본 LOD 바인딩·검증(7.7절) | CX1a |
| CX1c | 스킨 빌드 섹션별 연속 정점(MeshAnimationAssets 6.5절 18 — 묶음 안에서만 용접, 섹션 순서·처음 쓰는 순서 번호, `SkinnedMeshBuildVersion` 2) — 천 매핑 전제(7.7.3절) | CX1b |
| CX2a | 쿠킹 계산 함수(`MeshTools/Clothing/` — weight map·bone·본 번호·기준 본·고정 정점 수, tether 두 방식, 자기 충돌 정점, 메시 대 메시 매핑 — 8.2–8.8절) | CX1a–CX1c |
| CX2b | 처리기 통합(쿠킹 천 값·섹션 바인딩 패킹·쓰기와 되돌리기·너겟 part·키·verify·경고 — 8.9–8.11절). CX2b1(패킹 천 매핑 stream·헤더 버전 2·천 계산 값 codec)과 CX2b2(처리기 흐름)로 나눈다 | CX2a |
| CX2c | 매핑 가까운 삼각형 탐색 가속(결과 불변 — 8.6·8.12절). CX2c2는 영향 다섯 전수 갈래의 먼 삼각형 건너뛰기(측정 뒤 — 8.12절) | CX2b |
| CX3 | `Cloth` 모듈 solver 핵심: 입자·질량 방식·적분·중력·감쇠, 가장자리·굽힘(spring·요소)·면적·tether·최대 거리·backstop·anim drive·압력, PBD 강성 식(legacy `FPBDEvolution` 경로), 시간 의존 반복(자른 delta·substep마다 같은 수)·substep, 출력 공간 결과·법선 뒤집기(mirrored 포함). CX3a–CX3f로 나눈다(9.1절) | CX2 |
| CX4a | frame 문맥 값(teleport 모드·관성 비율·시간 스텝 smoothing·상대 속도 상한), reset·teleport 판정, solver 원점 이동, 기준 공간 선·각 비율과 그룹 변환, 시뮬레이션 전 변환, 상대 속도 자르기(10.2절) | CX3 |
| CX4b | 기준 공간 선·각 속도·가속도 자르기, 전역 상한 CVar, 지난 적용 속도 보관(10.3절) | CX4a |
| CX4c | 가상 힘(원심력) — 모델 넷·각 배율·기준 공간 위치·외력 자리(10.4절) | CX4b |
| CX4d | LOD 전환 얹기(`WrapDeformLOD` — 입자·속도·지난 skin, 실패면 reset), 전환 자료 검사 정정(10.5절) | CX4c |
| CX5 | 충돌: 천 데이터 physics asset 원소 다섯 종류·충돌 소스·환경(WorldStatic, 32개·padding·thickness, game World만, 정렬), 외부 충돌 공간 변환, 두께·마찰·CCD, substep 보간 | CX4 |
| CX6a | 공기역학(drag·lift·바깥 면·점 기반), 바람·공기 밀도 | CX5 |
| CX6b | 자기 충돌(구 CX6b1·반발 CX6b2·엉킴 풀기 CX6b3 — 12.1절) | CX5 |
| CX7 | SkeletalMeshComponent 연결: 칸·API·tick(시작 항목 둘 — CXD14)·worker 작업·합류·되돌림·bounds·CVar·interactor·leader pose·수명, hitch 처리(delta 자르기·자동 teleport·관성 비율 — 물리 설정 `maxPhysicsDeltaTime`), pose 확정 알림과 다시 모으기 마커 | CX5 |
| CX8 | 렌더 연결 — CX8a 천 CPU 참조(14.2절), CX8b 렌더 코드 구현(물리 세션 — 렌더러 38.5e절), CX8c 천 쪽 장면 결과 공급(14.1절) | CX7, 렌더 RS12d |
| CX9 | 작성·가져오기(15장 — CX9a–CX9d): UnrealExchange 천 데이터(CXR5), Strata 섹션에서 천 만들기·weight map 칠하기(CXR4), 공유 설정 편집 때 모든 천에 퍼뜨리기(UE `PropagateSharedConfigs` — 8.9절), `ClothConfig` 편집 메타데이터(UE `ClampMin`·`UIMin`·`EditCondition` — 질량·두께·반경 `Min = 0`, `massMode`별 질량 칸 조건 — CX1a 리뷰) | CX2 |
| CX10 | 패턴 천 에셋·천 컴포넌트(UE `ChaosClothAsset` 플러그인)·Dataflow | CX8, Dataflow 체계 |

### 6.2 결정

| 번호 | 결정 | 근거·버린 대안 |
|---|---|---|
| CXD1 | solver는 Chaos cloth 식을 옮긴 자체 PBD | 3.1절 테이블. 버린 대안: Jolt SoftBody — 면적·anim drive·지역 공간·공기·자기 충돌이 없고, 강성이 XPBD compliance라 UE PBD 0–1 강성과 대응되지 않으며, `PhysicsSystem::Update` 안의 body라 컴포넌트별 worker 작업으로 프레임 delta만큼 진행할 수 없다. 한 방향 충돌은 접촉 listener로 맞출 수 있어 근거에서 뺐다(개정 2) |
| CXD2 | 시뮬레이션 공장(factory) 체계 없음 — solver 하나 | UE 공장은 NvCloth·Chaos 둘을 고르려던 것이다. Rocks는 Chaos 식 하나라 고를 것이 없다 |
| CXD3 | 천 데이터는 SkeletalMesh의 값 struct 배열, 섹션 바인딩은 번호 | 메시 밖에서 따로 쓰이지 않는다(UE도 메시 subobject). GUID 대신 번호 — 쿠킹이 굽고 메시 안에서만 찾는다 |
| CXD4 | 쿠킹이 tether·자기 충돌 정점·LOD 전환·렌더 매핑을 계산, 역질량은 실행 때 | UE 캐시 데이터와 같은 범위. 역질량은 UE Chaos도 질량 방식으로 실행 때 계산(`NeedsInverseMasses() false`) |
| CXD5 | tick: PrePhysics 시작 항목 + worker 작업 + PostPhysics(기다림 켬) 또는 PreRender 합류 | Rocks에 끝 단계·병렬 tick이 없다(엔진 런타임 8장). 관찰 순서는 UE와 같다 |
| CXD6 | 동적 substep 간격은 들이지 않고 고정 substep | UE 기본도 동적 간격 0(꺼짐). 쓰는 곳이 생기면 더한다 |
| CXD7 | 충돌은 한 방향, 환경은 WorldStatic 단순 형상 32개까지 | UE와 같다. 삼각형 메시·heightfield 환경 충돌 없음 |
| CXD8 | 바람은 interactor 값만(바람 소스 컴포넌트 생길 때까지) | Rocks에 바람 소스 컴포넌트가 없다. 차이로 기록(6.3절) |
| CXD9 | 렌더 매핑은 LOD bias 0만 | Rocks ray tracing 단계 전이다. 그 단계에서 bias 매핑을 더한다 |
| CXD10 | 결정적 결과(스레드 수 무관) | Rocks 결정성 규칙. UE는 보장하지 않지만 시험이 그 성질에 기댄다 |
| CXD11 | 서버 규칙은 네트워크 단계 | World 서버 판정이 없다(물리 9.8절과 같은 처지) |
| CXD12 | 천 상태는 저장하지 않음 | UE와 같다 |
| CXD13 | 옮길 원본은 legacy `FPBDEvolution` 경로 | UE skeletal 경로 기본(`p.ChaosCloth.UseLegacyEvolution` 참). 새 `Softs::FEvolution` 경로는 기본이 아니다. 기본이 바뀌면 다시 본다 |
| CXD14 | 물리 섞기 때 천 시작: PrePhysics·PostPhysics 시작 항목 둘, 그 프레임에 판정 | 선행 늦춤(엔진 런타임 15장)은 다음 프레임부터라 섞기 첫 프레임이 어긋난다. 버린 대안: 늦춤 + 한 프레임 차이 문서화 — 결과가 UE와 달라진다 |
| CXD15 | 매핑의 퇴화 sim 삼각형: 영향 하나는 0 칸·Warning, 영향 다섯은 쿠킹 오류 | 영향 하나는 UE와 같다(0 칸·알림). 영향 다섯에서 UE는 매핑 전체를 비우는데 Rocks 형식은 빈 매핑을 담을 수 없다(검증이 길이를 본다). 버린 대안: 빈 매핑 허용 — 렌더가 천 섹션을 조용히 skin으로 그린다 |
| CXD16 | 가까운 삼각형 후보는 UE BVH 후보와 원소만 같게(번호 오름차순) | 영향 하나는 후보가 전역 최근접을 늘 포함해 전수와 같다. 영향 다섯은 UE 후보 규칙(경계 포함 double AABB, 1e-4 + d 상자)을 그대로 재현한다 — 전수와 다를 수 있다. 다른 점은 같은 거리 순서, 영향 다섯의 칸 순서와 다섯째 자리 동률이다. 버린 대안: Chaos BVH 옮기기 — 반환 순서까지 맞추려면 트리 구조 전체가 필요하다 |
| CXD17 | 비싼 천 계산은 너겟 part, 싼 계산은 매번 | tether·자기 충돌·전환·매핑은 원본 메시 크기의 제곱에 가깝다. weight map·bone·본 번호·기준 본·고정 수·`lodMap`·공유 설정은 객체 값이라 적중에서도 원본 bulk 없이 계산된다 |
| CXD18 | geodesic tether는 UE 우선순위 큐 동작(줄어든 거리를 다시 맞추지 않음)까지 옮김 | 정확한 Dijkstra와 길이가 다를 수 있지만 UE 쿠킹 결과와 같아야 한다(UE에서 가져온 천 대조). UE가 고치면 따라간다 |
| CXD19 | spring·면적·굽힘 요소 구속은 늘 색칠 순서로 적용 | UE 개발 빌드와 같고 구속 수와 무관하게 한 순서다. UE shipping·test는 100개 이하면 원래 순서라 작은 천에서 마지막 비트가 다를 수 있다 |
| CXD20 | 면적 강성 weight map 번호는 결합 역질량 제거 뒤 목록으로 | UE shipping도 첫 Update 재생성으로 같은 번호다. UE 생성자의 제거 전 번호(개발 빌드 `check` 멈춤)는 옮기지 않는다 |
| CXD21 | 굽힘 요소 각도의 Atan2는 UE float 다항식(Core `math::Atan2(float)` 공용 함수) | UE `FMath::Atan2(float)`는 CRT가 아니라 float 연산만 쓰는 최소최대 다항식이고 Core `PlatformMath::Atan2`가 같은 식이라 비트가 같다. DeterministicMath(double)로 바꾸면 rest angle·buckled 판정이 마지막 비트에서 갈린다 |
| CXD22 | frame `meshScale`·`maxDistanceScale`을 `Step`이 검사(유한, > 0·≥ 0) | UE는 검사 없이 tether·최대 거리·backstop·충돌 두께에 곱한다. NaN·음수 배율은 구속을 조용히 망가뜨리므로 계약 위반으로 크게 알린다. `maxDistanceScale` 0은 천을 skin에 붙이는 정상 값이라 허용한다. 모든 축이 음수인 컴포넌트 scale(`meshScale` < 0)도 UE와 달리 거부한다 |
| CXD24 | solver 공간 원점·배율은 첫 `AddCloth`가 정한다. CX4a(개정 30)부터 delta > 0 `Step`의 원점 변경을 받아 그 차이만큼 입자를 옮긴다(10.2.2·10.2.5절 — 그 전에는 `Unsupported`). 배율이 바뀌면 영구히 `InvalidArgument` | UE는 진행하는 프레임마다 원점을 컴포넌트 위치로 옮기고 그 차이만큼 입자를 옮긴다(CX4 `ApplyPreSimulationTransforms` — reset `Step`은 새 원점을 옮김 없이 받는다). 옮기기 없이 원점만 바꾸면 천이 조용히 틀린 자리에 놓이므로 CX4 전까지 막는다. 배율은 UE에서도 solver 수명 동안 상수다(진행 중 변경은 assert — `ChaosClothingSimulationSolver.cpp:1698`). 같은 solver의 천은 한 공간을 쓰므로 다른 원점·배율의 `AddCloth`는 `InvalidArgument`다 |
| CXD25 | 결과의 기준 본·leader map 번호가 범위 밖이면 `GetResult`가 `InvalidArgument` | UE는 경고 한 번 뒤 그 호출의 남은 천 결과를 건너뛴다(return)(`ChaosClothingSimulation.cpp:735–741`). 잘못된 본 배열은 호출자 계약 위반이라 크게 알린다 |
| CXD26 | 자기 충돌 구 쌍 목록 늘리기가 실패하면 그 substep은 구 규칙 없이 진행하고 `Step`을 마친 뒤 `OutOfMemory` | 쌍 수는 위치로 정해져 `AddCloth`가 다 잡을 수 없다(최악 N²). substep 중간에 멈추면 x·v·p가 어긋나므로 끝까지 진행하고, 쌍 일부만 적용하지 않고 그 substep 전체를 빼서 결과를 설명할 수 있게 한다. UE `TArray`는 할당 실패에서 멈춘다(12.3.6절) |
| CXD27 | 자기 충돌 구 적용에서 거리 0 쌍은 건너뜀 | UE는 Δp = 0, d = 0이라 0 / 0으로 두 입자가 NaN이 된다. 겹친 두 입자는 방향이 없어 밀 수 없으므로 건너뛴다(12.3.4절) |
| CXD28 | collision spring 이웃 끔 목록에서 삼각형에 없는 정점의 이웃은 비어 있음 | UE `GetNRing`은 그 정점에서 `TMap` `operator[]`가 실패한다(개발 빌드 check, shipping은 잘못된 참조). 삼각형이 없는 정점은 이웃이 없다는 뜻이 분명하므로 그대로 빈 집합으로 둔다(12.4.3절) |
| CXD23 | 압력(CX3e)이 속도장 힘 식 전체와 자료를 옮기고 공기역학 값은 CX6a까지 0 | UE는 압력과 공기역학을 한 속도장(`FVelocityAndPressureField`)·한 식으로 계산한다. 식을 나눠 옮기면 CX6a에서 압력 결과의 bit가 바뀔 수 있으므로 식은 처음부터 그대로 두고, CX6a는 drag·lift·밀도·바람·난류 값만 채운다. 그 전에는 UE 기본(drag·lift·밀도 1.225 켜짐)과 결과가 다르다(단계 차이). CX6a가 채운다(12.2절) |
| CXD29 | 엉킴 풀기 교차 수 버퍼 늘리기가 실패하면 그 substep은 엉킴 풀기 없이(색 0·윤곽 최소화 없음) 진행하고 `Step`을 마친 뒤 `OutOfMemory` | 교차 수는 위치로 정해져(최악 가장자리 × 삼각형) `AddCloth`가 다 잡을 수 없다. UE 미리 잡기(가장자리마다 3)를 넘을 때만 늘린다. CXD26과 같이 substep 중간에 멈추지 않고, 윤곽 일부만 쓰지 않고 그 substep의 엉킴 풀기 전체를 뺀다(12.5.12절) |
| CXD30 | 엉킴 풀기 위상의 비다양체 가장자리(면 셋 이상)는 앞 두 면만 쓰고 LOD마다 처음 한 번 Warning | UE `GetSegmentMesh`는 `CHAOS_ENSURE_MSG` 뒤 셋째 면부터 건너뛴다. 결과는 UE와 같게 두고, 조용히 넘기지 않도록 Warning으로 알린다(12.5.3절) |
| CXD31 | 천 인스턴스 만들기(`AddCloth`·충돌 추출)가 실패하면 인스턴스를 버리고 `RecreateClothingActors`가 오류를 돌려준다(부르는 자리는 Error 로그) | UE에는 실패 경로가 없다. 반쯤 만든 solver(천 일부만)는 결과·bounds·LOD 매핑이 어긋나므로 두지 않는다(13.3.5절) |
| CXD32 | 문맥 본 행렬은 예측 LOD `requiredBones`로 채운다 | UE는 `ActiveBoneIndices`(skin 본과 부모)로 채운다. Rocks 쿠킹 LOD에는 그 목록이 없고 `requiredBones`가 그 상위 집합이다. 천 `usedBoneIndices`는 skin 본이라 값이 같다(13.3.6절) |
| CXD33 | LOD가 천 진행 대상이 아닌 프레임의 천 단위 reset(UE `Cloth->Reset()`)은 다음 진행 frame teleport 모드를 최소 `TeleportAndReset`로 올려 대신한다 | Rocks solver에는 천 단위 reset 마커가 없고, 한 인스턴스의 천은 모두 같은 frame으로 진행한다. UE도 그 프레임에 모든 천을 reset한다(13.3.7절) |
| CXD35 | 로드 사본의 천 몫 읽기에서 physics asset을 풀 수 없거나 충돌 꺼내기가 실패하면 Warning 뒤 천 몫 전체를 비운다(메시는 skin으로 씀) | UE에는 이 실패가 없다(충돌을 actor 만들 때 꺼내고 bulk가 늘 상주). 충돌 일부만 빠진 천은 UE와 다른 결과를 조용히 내므로 천을 쓰지 않는다. 할당 실패는 다른 사본 칸처럼 로드 실패다(13.3.14절) |
| CXD36 | 천 진행의 되돌림은 worker·게임 스레드 바로 진행·제출 실패 모두 합류 자리(시작 전·1번·2번 항목·지우기·`WaitForExistingParallelClothSimulation`)에서 한다. CVar는 게임 스레드 준비에서 읽는다 | UE `UseTaskThread` 0도 되돌림은 완료 작업·끝 tick이다. 결과가 바뀌는 때가 작업 끝나는 때와 무관해 결정적이다. 버린 대안: 바로 진행이면 그 자리에서 되돌림 — 갈래마다 관찰 시점이 달라진다 |
| CXD37 | 진행 중 작업과 게임 스레드가 겹치지 않게 돌지 않는 프레임의 채우기 전에 합류하고, 인스턴스 bounds는 되돌림 때 잰 값을 쓴다 | UE는 두 자리에서 진행 중 solver·문맥을 읽고 쓴다(경합). 버린 대안: UE대로 두기 — 데이터 경합 |
| CXD38 | worker에서 할당·해제하는 천 solver와 작업 body는 WorldIntegration 비공개 프로세스 수명 할당기(스레드 안전)를 쓰고, 제출 실패 Warning은 인스턴스마다 처음 한 번(그 뒤 Debug)이다 | World allocator는 게임 스레드 계약이다. 버린 대안: World allocator에 동시 호출 계약 더하기 — World 전체 계약을 바꾼다. 매 프레임 Warning — 넘친 scheduler에서 로그가 쏟아진다 |
| CXD39 | 충돌 소스 physics asset 인자는 로드 사본이고, 소스 몸(구·캡슐·테이퍼드 캡슐)은 사본 읽기(에셋 범위)에서 꺼내 게임 스레드에서 소스 메시 뼈에 묶는다(Cloth 꺼내기를 몸·묶기로 나눔) | 게임 스레드는 에셋 객체를 읽지 않는다. UE 숫자(float 길이·Rotator 축)는 원소 원본이 있어야 같다. 버린 대안: 항목마다 에셋 로드 요청 — 컴포넌트 로드 흐름이 항목마다 생긴다. 사본 `BodyShapeElement`에서 되살리기 — 회전 축 bit가 UE와 다르다 |
| CXD40 | 소스 알림 구독은 항목마다 둔 약한 칸(`SharedPtr`)에 묶고, 소비는 다음 문맥 채우기에서 칸을 읽어 한다 | 천이 먼저 사라지거나 소스를 빌릴 수 없어 구독을 떼지 못해도 매달린 호출이 없다. 알림 안에서 다른 컴포넌트를 빌리지 않는다(자기 소스면 빌린 자기 자신). 버린 대안: 천 handle을 잡고 알림 안에서 World로 마커 쓰기 — 자기 소스에서 다시 빌림, 생 포인터 — 수명 추적 없음 |
| CXD41 | 자기 자신을 소스로 더할 때는 선행을 걸지 않고, `RemoveClothCollisionSources`는 그 소스 항목을 지웠을 때만 선행을 뗀다 | 0번 → 주 Tick은 기본 선행이라 UE처럼 걸고 떼면 자기 소스를 지울 때 기본 선행까지 사라진다(UE 버그). 사라진 항목만 지운 호출이 사용자 간선을 떼지 않게 한다 |
| CXD42 | 천 인스턴스를 만든 직후 다시 모으기 마커를 건다 | UE `RecreateClothingActors`는 걸지 않아 서 있는 천이 다음 이동·알림까지 환경 충돌을 잃는다. 버린 대안: UE 그대로 — 결과가 다시 만들기 시점에 달린다 |
| CXD43 | 정적 메시 로드 사본에 천 환경 몫(단순 충돌 사본·convex 캐시·삼각형 메시 수)을 에셋 범위에서 만든다 | UE는 body 형상(쿠킹 implicit)을 그때 읽는다. Rocks 게임 스레드는 에셋 객체를 읽지 않고 body 원소에는 단순 충돌 원본 값이 없다 — CXD39와 같은 까닭, 공유 사본이라 메시마다 한 번 |
| CXD44 | 환경 질의에서 같은 weld body(뿌리·weld 자식 결과)가 여러 번 나와도 모으기마다 한 번만 붙인다 | UE는 결과마다 뿌리 actor 형상 전체를 다시 붙인다(`EnvironmentalCollisions.cpp:52–90`). 같은 형상이 겹쳐 들어가 형상 수·solver 비용만 늘고 밀어내기는 같다. 버린 대안: UE 그대로 — 외부 목록이 겹치는 결과 수에 따라 부푼다 |
| CXD46 | leader pose follower의 천 문맥 본 transform은 자기 컴포넌트 공간 pose(leader pose 사본)를 쓴다(leader 본 테이블이 비면 단위 transform) | 사본 규칙(대응 본은 leader 값, 없는 본은 부모 × 참조 local)이 UE `FillBoneTransforms` leader 갈래와 같고, 천 1번 항목 전에 사본이 지금 leader pose로 새로 된다(13.5.2절). 버린 대안: 채울 때 leader를 빌려 다시 계산 — 같은 값을 두 곳에서 만든다 |
| CXD47 | 천마다 실행 중 설정 `ClothRuntimeSettings`(UE 속성 중 interactor가 쓰는 값만)를 두고, 구속·힘의 있음은 데이터 설정, 값은 실행 중 설정에서 읽는다. `Dirty` 마커는 두지 않는다 | UE interactor는 속성 `Enabled`를 바꾸지 않고(backstop만 예외), 바뀐 값은 다음 진행 Update가 읽는다. Rocks는 같은 자리에서 Step마다 읽어 결과가 같다(13.6.1절). 버린 대안: `ClothConfig` 통째 사본 — 질량처럼 바꿔도 효과 없는 칸이 섞인다. UE 속성 모음(이름 테이블) 그대로 — 문자열 열쇠·형 지움이라 값 struct 원칙(CXD3)과 어긋난다 |
| CXD48 | `PhysicsAssetUpdated`는 solver `RebuildCloths`(solver 단위 상태 유지, 새 상태에 만든 뒤 바꿔 끼움)로 한다 | UE `RefreshCloths`는 천만 다시 더하고 solver 칸(delta smoothing·시간·공간)을 건드리지 않는다. 버린 대안: 인스턴스 `HardReset` 재사용 — delta smoothing·시간이 처음으로 돌아가 UE와 다르다 |
| CXD49 | interactor 명령은 칸 값과 칸 마커로 쌓고(같은 칸은 마지막 값), 동기화는 UE 차례(시뮬레이션 → solver 설정 → 통계 → 천 명령 → 천 설정)로 한다. `GetClothingInteractor`의 모르는 이름은 null이다 | UE 명령은 속성 칸 덮어쓰기라 칸마다 마지막 값만 남는 결과가 호출 차례 목록과 같다. 같은 프레임 `ClothConfigUpdated`와 천 명령의 결과도 같다(13.6.7절). 할당이 없어 쌓기가 실패하지 않는다. UE는 아무 일도 안 하는 기본 객체를 돌려준다. Rocks에는 그런 객체가 없고, null이 잘못된 이름을 바로 알린다 |
| CXD45 | physics asset 로드 사본의 body마다 천 환경 몫(`ClothEnvironmentGeometry` — 단순 충돌 사본·convex 캐시)을 에셋 범위에서 만든다 | CXD43과 같은 까닭(게임 스레드는 에셋 객체를 읽지 않고, 사본 body 원소에는 UE 숫자에 필요한 원본 값이 없다). 사본은 같은 physics asset을 쓰는 컴포넌트가 나눈다 |
| CXD34 | 진행(`Step`) 오류: `OutOfMemory`면 Warning 뒤 되돌림, 다른 오류면 Error 뒤 앞 결과 유지 | `OutOfMemory`는 진행한 결과(CXD26·CXD29)이거나 아무것도 안 바꾼 경우라 되돌려도 맞다. 다른 오류는 입력이 잘못된 프레임이라 결과를 쓰지 않는다(13.3.7절) |
| CXD50 | 천 렌더 갱신은 매 packet 싣고 렌더러가 값으로 바뀜을 가린다(14.3절) | UE도 dynamic data마다 천 값을 복사한다. 결과 revision만으로 거르면 leader 바뀜·섞기 무게·끄기를 따로 세야 한다. 렌더러는 이미 값을 비교한다(RS12e1) |
| CXD51 | 렌더 world scale은 지금 컴포넌트 scale(14.3절) | UE `FSkeletalMeshObject::WorldScale`은 메시 객체 만들 때 값이라 render state를 다시 만들기 전까지 옛 scale이다. Rocks는 매 packet 지금 값을 보낸다 |
| CXD52 | 컴포넌트 로드 사본의 천은 `ClothingSimulationData`(실행 칸만, `ObjectRef` 없음)로 담고 solver는 `ClothingSimulationView`를 받는다(13.3.14절·9.2절) | 사본은 NATIVE 멤버가 값으로 닿아 강한 참조 타입을 담을 수 없다(RMC2205 — 값이 null이어도 타입 단위 검사). 에셋 `ClothingData`의 칸을 옮기면 형식·경로가 바뀌고, solver 입력을 사본 형식 하나로 바꾸면 시험의 에셋 값 호출을 모두 바꿔야 한다. view는 둘 다 받는다 |

### 6.3 UE와 다른 점

- 천 데이터가 객체가 아니라 값, 바인딩이 GUID가 아니라 번호(CXD3).
- 공장 체계·NvCloth 없음(CXD2). 옛 칸·사용 중단 칸 없음.
- 바람 소스 없음(CXD8). 패턴 천·캐시·ML·Mutable 없음(1.3절).
- 합류 자리: UE CVar로 끝 tick ↔ end-of-frame 기다림을 고르는 스위치 없음(4.5절).
- 결과가 스레드 수와 무관하게 같다(CXD10).
- interactor: 비유한 인자는 `InvalidArgument`로 쌓지 않는다(UE는 그대로 쌓는다). `GetClothingInteractor`의 모르는 이름은 null이다(CXD49). 받은 포인터는 인스턴스를 지울 때까지만 유효하다(13.6.4절).
- interactor 통계: UE 고정·동적 입자 수는 천을 더한 직후 새 천 객체의 활성 입자 수(LOD를 켜기 전 0)를 읽어 늘 0이다. Rocks는 `HardReset` 때 문맥 LOD의 천 LOD 입자 수를 센다(처음 만들기는 문맥 LOD가 없어 0 — 13.6.7절).
- UE skeletal 경로가 읽지 않는 칸(XPBD·지역 공간 스위치·사면체·얇은 껍질·shape target·volume)을 기본값과 다르게 두면 Warning(UE는 조용히 무시한다 — 결과는 같다).
- 결과 LOD가 그리는 LOD와 다르면 skin으로 그린다(UE는 결과 LOD가 클 때만 버린다 — 5.2절).
- frame `meshScale`이 유한하고 > 0, `maxDistanceScale`이 유한하고 ≥ 0이 아니면 `Step`이 `InvalidArgument`다 — 모든 축이 음수인 컴포넌트 scale 포함(CXD22, 9.6.2).
- 충돌 소스를 더 늦은 단계에서 더한 첫 프레임은 소스의 앞 프레임 pose로 모은다(4.4절 — 늦춤은 다음 프레임부터).
- 충돌 형상의 회전(캡슐 축·상자 회전)은 UE와 같은 식에 Core deterministic sin·cos를 쓴다. UE Windows 빌드는 SVML(`_mm_sincos_pd`)이라 마지막 비트가 다를 수 있다. 상자 회전은 UE 벡터 갈래와 곱 결합 순서도 다르다(11.2.4절).
- 충돌 입자 보간의 float acos·sin은 double deterministic 값을 float로 좁힌다. UE는 CRT `acosf`·`sinf`라 마지막 비트가 다를 수 있다(11.3.7절).
- 엉킴 풀기: 교차 찾기·윤곽 최소화가 단일 스레드 차례(CXD10), 교차 수 버퍼 늘리기 실패는 그 substep 엉킴 풀기를 빼고 `OutOfMemory`(CXD29), 비다양체 가장자리 Warning(CXD30), 디버그 윤곽 자료·legacy 0회 뒤처리 없음(12.5.13절).
- collision spring: 해시 넣기·제약 찾기가 단일 스레드 차례(CXD10), 삼각형 없는 정점의 이웃은 빈 집합(CXD28), 칸·LOD 정수 변환은 x86 SSE 규칙(12.4.9절).
- 자기 충돌 구: 항목 256개 이상도 단일 스레드 차례(CXD10), 거리 0 쌍 건너뜀(CXD27), 쌍 목록 늘리기 실패는 `OutOfMemory`(CXD26), 칸 번호 변환은 모든 플랫폼에서 x86 규칙(12.3.7절).

- 천 렌더 teleport: Rocks는 결과가 teleport·reset 진행이면 그 프레임 천 이전 = 현재다(5.2절·14.3절). UE는 천 이전 버퍼를 teleport로 바꾸지 않는다. 렌더 world scale은 지금 값이다(CXD51).

### 6.4 시험

- **데이터(CX1).** 검증 규칙마다 양성·음성(2.7절 항목 전부), 리플렉션 왕복, 기본값이 UE 테이블(2.4·2.5·4.1절)과 같음.
- **쿠킹(CX2).** 8.8절(계산 함수)·8.11절(처리기). UE에서 가져온 천(CX9 뒤)은 UE 쿠킹 결과와 대조.
- **solver(CX3–CX6).** 해석해가 있는 장면: 고정 두 점 사이 늘어진 줄(현수선 근사 — 허용 오차), 진자(작은 각 주기), 자유 낙하(중력·감쇠 식), 최대 거리 0 = skin 그대로, backstop 구 밖, tether가 거리 상한을 지킴, 지역 공간 관성 비율 0이면 컴포넌트와 같이 이동·1이면 월드에 남음, teleport 네 모드, hitch(delta 0.06 → `Teleport`·관성 0, delta 0.04 → delta 1/30로 자름·관성 비율 (1/30)/0.04), 반복 수 식(delta 1/30 → 2회, substep 넷이어도 substep마다 같은 수), 출력 공간 결과(기준 본 회전·컴포넌트 scale 2에서 렌더 상대 행렬 대조), mirrored 컴포넌트 법선, LOD 전환, 충돌 원소 다섯 종류 관통 없음, 환경 32개 경계, 자기 충돌 두 장 겹침 없음. Chaos 식 대조: 같은 입력을 Chaos 원본 식으로 손 계산한 golden 값을 고정한다(옮겨 적은 실수 잡기 — 렌더 RS9a1 방식).
- **결정성.** worker 수 1·여럿, 같은 실행 두 번 — 비트 같음. 환경 overlap 결과 순서를 섞어 넣어도 같은 결과(정렬 — 3.11절).
- **컴포넌트(CX7).** tick 순서(PrePhysics 시작 → 합류 PostPhysics·PreRender), 기다림 칸 켜고 끄기, `GetCurrentClothingData` Warning 경로, 일시 정지·재개, 충돌 소스 선행, 소스만 움직일 때 충돌 형상이 따라감(pose 확정 알림), 더 늦은 단계 소스의 늦춤, 소스 사라짐, 물리 섞기 첫 프레임에 PostPhysics 시작(CXD14), game World가 아니면 환경 충돌 없음, 4.5절 CVar 전부, 메시 교체·해제 중 작업 기다림, 보이지 않는 프레임 reset, bounds, interactor 값 전달, leader pose.
- **측정.** 천 하나(정점 수백·수천) 프레임 비용을 단계별로 잰다(구속·충돌·자기 충돌 구간별 숫자).

### 6.5 요청·다른 문서 개정

| 번호 | 대상 | 내용 |
|---|---|---|
| CXR1 | 렌더 | 5.2절 — `SkinnedMeshCloth` 정점 입력·천 결과 장면 API·이전 위치·섞기 무게(CX8) |
| CXR2 | 엔진 런타임 8장 | cloth 자리를 이 문서 4.2절로 잇는다(이번 개정에서 고침) |
| CXR3 | 엔진 런타임 38장 | cloth 칸 행을 4.1절로 잇는다(이번 개정에서 고침) |
| CXR4 | Strata | skeletal mesh 편집기에 천 만들기·칠하기 도구(CX9d — 맡을 세션이 없어 물리 세션이 한다, 개정 86). 세부는 [메시 편집기](../MeshEditor/README.ko.md) 3장(개정 87) |
| CXR5 | UnrealExchange | 스킨 메시 테이블에 천 데이터(2.8절 — CX9c, 물리 세션이 한다, 개정 86) |
| CXR6 | 컴포넌트 도입 | 바람 소스 컴포넌트(UE `WindDirectionalSourceComponent`)가 생기면 천 바람 입력 연결 |
| CXR7 | AnimationRuntime | notify 셋(천 정지·재개·reset) |
| CXR8 | Sparks 바인딩 | 4.4·4.6절 API 노출 |
| CXR9 | 엔진 런타임 15장 | Component 보조 Tick 항목(13.2절 — 천 시작·합류 항목 자리). 엔진 런타임 15.6절 ERD148로 반영함(개정 59), World 코드는 CX7a에서 물리 세션이 구현 |

물리 모듈: 9.9절 테이블 9번(cloth 충돌 소스)을 이 문서 3.8절로 잇는다(개정 1). 물리 쪽 일은 하나다(개정 35 — 원소 공용 함수 요청은 철회: UE도 천 collider가 `AggGeom`을 직접 읽어 Cloth 모듈 꺼내기 함수로 충분하다, 11.1절). 물리 설정 `maxPhysicsDeltaTime`(UE `UPhysicsSettings::MaxPhysicsDeltaTime` 1/30 — 3.6절, CX7). 컴포넌트 도입 9장 테이블 "천·털·연성체·파괴" 행의 문서 칸을 이 문서로 잇는다(이번 개정).

### 6.6 확인 남은 것

- 중력 override 우선순위(3.9절 — CX4), leader pose 풀 때 순서(4.7절 — CX7).
- 외부 충돌 공간 형상을 solver 공간에 넣는 변환(1.5·3.8절 — CX5).
- PBD 강성 식·구속 적용 순서(3.3·3.4절 — CX3).

### 6.7 개정 기록

- 개정 1(2026-12-15): 첫 설계 — UE 5.8 skeletal mesh clothing·ChaosCloth 조사(에셋·설정 기본값·solver 프레임 순서·tick·teleport·충돌 소스·환경 충돌·렌더 매핑), Jolt 5.7 SoftBody 비교, 단계 CX0–CX10, 결정 CXD1–CXD12, 요청 CXR1–CXR8.
- 개정 2(2026-12-15): 리뷰 반영 — 공간을 solver(컴포넌트 위치·회전)·출력(기준 본)·외부 충돌(scale 뺀 컴포넌트) 셋으로 나눔, `useLocalSpaceSimulation` 미사용, hitch 처리(delta 자르기·자동 teleport·관성 비율, CVar 셋), UE skeletal 경로가 읽지 않는 칸(모양 목표 구속 삭제·Warning), 외부 충돌 다시 모으기 계기(소스 pose 확정), 렌더 상대 행렬·법선 뒤집기·mirrored·LOD 규칙, 선행 늦춤과 CXD14, CXD1 근거 정정, legacy evolution(CXD13), 반복 수 substep 규칙, 결정적 충돌 순서, 공기 밀도 단위, 환경 충돌 game World 조건, `ClothSimulationSpace` 값.
- 개정 3(2026-12-15): CX1 세부(7장) — 타입·파일, `SkeletalMesh::clothing`, 검증 규칙과 `MeshIssue` 열둘, UE 미사용 칸 판정, 시험, CX1b 렌더 바인딩 방향(2.6절 정정 — 섹션 struct가 아니라 `SkinnedRenderLod` 별도 배열), CX1을 CX1a·CX1b로 나눔, 열거 범위는 리플렉션 로드 규칙.
- 개정 4(2026-12-15): CX1 세부 리뷰 반영 — `TetherEndsMask` 201(202는 틀림), 가져오기 정규화(bone 빈 칸·`lodMap` 길이·정점 상한 65536), 쿠킹 weight map 규칙(빈 map 안 넣음·같은 대상 뒤 것), `lodMap` 천 LOD 중복 금지, tether 같은 입자·음수 거리, `clothing`은 `StructRefArray`, `maxBoneWeights`·`fixedVertexCount`의 UE 뜻과 두 고정 문턱, `sourceIndices[3]` 비율 뜻, CX1b 규칙(바인딩 ↔ `lodMap` 일치·LOD 안 천 유일·영향 {1, 5}·연속 정점 구간), 검사 순서(이름·공유 설정 먼저).
- 개정 5(2026-12-15): CX1b 세부(7.7절) — `SkinnedClothSection`·`SkeletalMeshClothBinding`과 상수, 섹션 번호 공간(빌드 섹션 = 다각형 묶음 번호, UE `OriginalDataSectionIndex`와 같음, 재가져오기는 같은 번호·없으면 Warning), 매핑 64 byte 배치와 읽기·쓰기 함수, 렌더 검증 인자는 `StructRefArray`(개정 4의 `Span` 정정), 규칙 순서와 진단, 원본 바인딩 검증 `ClothSourceBinding`, 시험. CX1a 리뷰 반영: LOD 전환 검사는 모든 LOD 구조 뒤(7.4절), 쿠킹 LOD 수가 상한을 넘으면 렌더 검증에 맡김, CX9에 `ClothConfig` 편집 메타데이터.
- 개정 6(2026-12-15): CX1b 세부 리뷰 반영 — 섹션 정점 연속·전용 전제(7.7.3절)와 새 단계 CX1c(스킨 빌드를 UE처럼 섹션별 용접·연속 배치 — Rocks 빌드는 묶음을 가리지 않고 용접해 규칙 6이 실제 콘텐츠에서 깨짐), UE 인용 정정(`LODUtilities.cpp` 경로·`UnbindClothingAndBackup`, 다시 붙이기 실패도 `ClothBindingDropped`), 규칙 4에 천 LOD 위치 수 = 법선 수, bulk 호출자 목록.
- 개정 13(2026-12-15): CX2b2 리뷰 반영(8.9절) — 쿠킹의 원본 천 검사(이름·공유 설정 `ValidateClothingSet`, 7.7.6 바인딩 `ValidateSkeletalMeshClothBindings` — 로드 검증은 쿠킹 경로에서 불리지 않음), 저장 전 검증에 이름·공유 설정, 매핑 입력 검사(`ValidateClothMappingInput`)로 영향 다섯 퇴화만 `InvalidSetting`, 맞바꾸기 크기 검사, 되돌리기 실패 Error 로그, 검증 detail = 진단 index. 7.4절 검사 순서(메시 단위 먼저). CX2c 리뷰 반영(8.12절) — 늘 보는 삼각형을 두 외적 상위집합으로, 칸 항목 예산(삼각형 × 64)을 넘으면 칸을 굵게, 멈춤 하한에 격자 상자 밖 거리, 평면 축 규칙(가장 긴 축의 1e-3), 2ε·먼 점 여유 설명, 시험 보강.
- 개정 14(2026-12-16): 개정 13 리뷰 반영 — 쿠킹 값 준비 끝에 천 단위 검사(8.9절 1 — 원본 위반을 `InvalidSource`로, 저장 전 검증은 쿠킹 버그 확인), 격자 시험이 고리 동률·굵게 다시 나누기 경로를 실제로 타는지 확인(8.12절).
- 개정 15(2026-12-16): 9장 CX3 세부를 새로 씀 — 단계 CX3a–CX3f, CX3a 뼈대·입자·skin·질량·적분·반복·substep·법선(9.2절), 구속 등록 순서(9.3절). 개정 14 리뷰 반영 — 쿠킹 원본 검사에 원본 `lodMap` 전체(`ValidateClothLodMap` 공개, 8.9절 1).
- 개정 18(2026-12-16): CX3b 세부(9.4절) — 켜짐 조건(굽힘 요소면 굽힘 spring 없음)·weight map 대상, PBD 강성 테이블(16칸·버림 번호·f 식·e = dt×120/반복), 가장자리·건너 가장자리·면적 목록(첫 순서 집합·bary 선택·결합 역질량 제거), 색칠(굽힘 spring은 두 번), 적용 식, 결정 CXD19·CXD20.
- 개정 19(2026-12-16): CX3a·9.4 리뷰 반영 — 벡터 / 스칼라는 성분 나눗셈(Chaos `TVector<float, 3>::operator/`, `/=`만 역수 곱 — skin 속도·v 갱신·spring·면적 Δ), 활성 천만 본 검증, 강성 번호는 UE 첫 Update 재생성과 같은 저장 순서 합(면적은 bary 회전 뒤)·CXD20 근거 정정, 굽힘 spring 두 번째 색칠은 같은 순서라 한 번, 건너 가장자리 p = q 유지, 시험 보강.
- 개정 20(2026-12-16): CX3c 세부(9.5절) — 굽힘 요소 켜짐(굽힘 또는 buckling 강성)·값과 weight map 대상, 요소 목록(건너 가장자리 요소 전체, 네 입자 고정만 버림), 평평함 rest angle, 100개 넘을 때만 색칠, 각도·기울기 식, UE Atan2 다항식(CXD21), buckled 판정(substep 시작 x), 적용 식.
- 개정 21(2026-12-16): 9.5 리뷰 반영 — 굽힘 요소도 늘 색칠(UE 개발 빌드 — CXD19 확장, 문턱은 shipping·test만), buckling 비율 map이 없는 실제 원인, p = q 요소(각도 π), Atan2는 Core `math::Atan2(float)` 공용 함수(같은 UE 다항식 — 시험은 Core)·비트 일치 조건(UE C++ 갈래·denormal·signed zero), 9.4.3 두 번 색칠 같은 순서의 조건, 시험 보강(signed zero·작은 법선 문턱·x 판정·강성 번호·평평함 식·실행 중 변경·LOD 전환·고정 입자 비트).
- 개정 22(2026-12-16): 9장을 절 파일 폴더로 나눔(내용 같음), CX3d 세부(9.6절) — tether(geodesic·euclidean 선택, 입자 테이블 번호, 강성 반복 1, 배율 clamp 0.01–10 × meshScale, init 마지막 한 번), 최대 거리(map 필수, 반지름 = map × meshScale × maxDistanceScale, dead zone 1e-8), backstop(두 map 필수, legacy 중심 차이), anim drive(강성·감쇠 PBD, 상대 변위 감쇠), frame `meshScale`·`maxDistanceScale`(CXD22).
- 개정 23(2026-12-16): 9.6 리뷰 반영 — tether 배율의 `meshScale`은 첫 `Step`과 `tetherScale`이 바뀐 `Step`에서만 반영(UE dirty 규칙, 천 단위 `tetherMeshScale`), `meshScale` 반올림 순서(float GetMax → double 곱 → float), 전 축 음수 scale 거부(CXD22), 최대 거리·backstop map 값을 자르지 않음, float sqrt·float 나눗셈, backstop 경계 엄격 <, 9.5.5·9.6.9 시험 보강(일반 도형 기울기 golden·중심 차분, 대안 판별, p = q signed zero, bucklingRatio 자르기, tether 판별 가능한 |d|² 시험, 보간 입력, 실행 중 변경, 활성 LOD, 실패 되돌림).
- 개정 24(2026-12-16): CX3d 구현 리뷰 반영 — delta 0 `Step`은 tether 배율 `meshScale`의 첫 `Step`으로 세지 않음(UE delta 0 조기 반환), 시험 보강(배율 map 경로·delta 0·보간 입력 solver 시험·backstop meshScale·anim drive 감쇠 실행 중 변경).
- 개정 25(2026-12-16): CX3e 세부(9.7절) — 압력은 그룹 속도장 힘(값 / 100 성분 나눗셈, 켜짐 = 압력 끝값 ≠ 0), 요소 = LOD 삼각형 전체(고정만의 삼각형 포함), map 값 = 세 clamp01 합 / 3, 힘 = UE CalculateForceLowLevel 식 전체(공기역학 값 0 — CXD23), substep 시작 x·v로 적분 전에 계산, 동적 입자 a = g + Σ invM × F(요소 번호 순).
- 개정 26(2026-12-16): 9.7절 리뷰 반영 — 고정 입자 v 시점 정의(substep 끝 (p − x) / dt, CX6a 시험), 진행 시험 정의(중력 0·바깥 감김·음수 압력), 외력 자리(legacy ForceRule이 +0을 더함 — (g + 외력) + Σ), w_t 합은 0에서 시작, SafeNormalize·HasWeightMap 경계, NaN 압력은 UE 그대로, 압력 켜짐과 bEnableAerodynamics 관계(CX6a 참고), LOD 전환 시험.
- 개정 27(2026-12-16): CX3f 세부(9.8절) — solver 공간 축은 월드 축(1.5절·3.5절 정정 — UE `LocalSpaceRotation` 미적용), frame `componentToSolver`를 `componentToWorld`·`solverOrigin`·`solverScale`·`boneTransforms`로 바꾸고 변환은 solver가 만듦(CXD24), Update 자리(delta > 0 또는 LOD가 바뀐 `Step`)에 기준 공간을 잡고 tether 배율 규칙도 같은 자리로(9.6.3절 개정), `GetResult`·`ClothResultInput`·`ClothSimResult`(위치 R⁻¹(s x + L), 법선 반대·mirrored면 다시 반대, `lodMap` 첫 일치), 범위 밖 기준 본은 오류(CXD25).
- 개정 28(2026-12-16): 9.8절 리뷰 반영 — Update 자리가 아닌 `Step`(delta 0 ∧ LOD 그대로)은 검사만 하고 상태를 바꾸지 않음(맞바꾸기·skin 포함, 9.2.5절), tether 배율 dirty 확정은 delta > 0 `Step`에서만(Update(0)은 적용만 — 9.6.3절), 배율 s는 solver 수명 동안 상수(다르면 `InvalidArgument`, CXD24), 배율 문턱 (double)1e-8f, `componentToWorld`·기준 본·결과 입력은 `IsValid()`, 결과 역변환은 `UnrotateVector`(UE와 같은 bit), 활성 LOD ≠ 진행한 LOD면 `GetResult`가 `NotReady`, `LocalSpaceRotation` 쓰임 목록(경계 CX7·바람 CX6a), CX4 reset `Step`의 새 원점, `Update(0)` 천 차례 차이.
- 개정 29(2026-12-16): CX3f 구현 리뷰 반영 — skin은 회전을 다시 정규화하지 않음(UE `FTransform3f::TransformPosition` — Core `Quaternion::RotateVector` 직접, 9.2.3절), delta 0 Update 자리에서 tether 배율을 적용하면 확정을 풂(A → B → A 경우 — 9.8.3절), 정밀도 단서는 음수 scale 행렬 경로만(9.8.4절), Update 자리 밖 `Step`의 통계 0은 UE 차이(9.8.5절).
- 개정 30(2026-12-16): CX4 세부(10장) — 단계를 CX4a–CX4d로 나눔, frame 문맥 값(`teleportMode`·`velocityScale`·`timeStepSmoothing`·`maxRelativeVelocity`·전역 상한 넷), solver smoothing delta·관성 비율·reset·teleport 판정, CXD24 원점 변경 허용(옮김), 그룹 변환·시뮬레이션 전 변환·상대 속도 자르기, 기준 공간 속도·가속도 자르기, 가상 힘(원심력 — float 빼기 뒤 double), LOD 전환 얹기와 전환 자료 검사 정정(flag 무관), 9.2.5절·9.7.4절 정정 자리, 4.5절 CVar 다섯 더함.
- 개정 31(2026-12-16): 10장 리뷰 반영 — θ 접기는 float π(π_f), `GetRotationAxis` 제곱합 (x² + z²) + y²(UE 기본 SSE2)·작은 각 축 (1, 0, 0) 유지, reset·teleport 갈래 공간은 기준 본, Lrot는 상태 `componentRotation`(첫 `AddCloth`·delta > 0 `Step`만 갱신), reset G를 항등으로 특수 처리하지 않음, 상대 속도 비교는 꺼져도 FLT_MAX, dt 0의 UE NaN 설명 정정, α 문턱 (double)1e-4f·길이 차례, `Inverse` 이동은 돌린 뒤 부호, deterministic acos·sin·cos, 시험 보강.
- 개정 32(2026-12-16): CX4a 구현 리뷰 반영 — 기준 본 float 회전은 넓힌 뒤 double 정규화(UE double pose 정밀도 — 9.8.3절, 10.2.4절 4 정정), √는 `math::Sqrt`(10.2.4절·10.3.2절), 시험 보강(성분 나눗셈 dt = float(1/7), smoothing 켠 관성 비율, 정지한 float 본의 표류 없음, 보관 속도 세 공간). reset·teleport 갈래 공간(개정 31)은 월드와 기준 본이 double 반올림만 달라 시험으로 거의 관찰할 수 없다 — 코드만 UE 순서다.
- 개정 33(2026-12-16): CX4b 구현 리뷰 반영 — 결과 API의 지금 pose 본도 double 정규화(9.8.3절), 선속도 음수 `Sign` 시험, 성분 여럿인 각속도 golden(t × (1/√n)과 t / √n, float·double 제곱 비교를 가르는 입력은 찾지 못함 — 코드만 UE 차례). CX4c 구현 — 외력 자리는 입자별 기본 가속도(중력 + float3(원심력) × invM)로 적분과 압력 경로가 같이 쓴다. 기본 모델 FullScale이라 회전하는 기준 공간 시험은 원심력이 걸린다(그룹 회전만 보는 시험은 None).
- 개정 63(2026-12-16): CX7b1을 CX7b1a(기반)·CX7b1b(컴포넌트)로 나눔, 로드 사본의 천 몫(13.3.14절 — Mesh `CopyClothingData`, `SkinnedMeshShared::cloth`·LOD `clothDataIndices`, 충돌은 로드 때 꺼냄), CXD35. CVar 이름을 소문자·밑줄로 고침(CVar 이름 문법 — 소문자 점 경로).
- 개정 91(2026-12-27): 렌더 값(13.5.4절) 정정 — 천 인스턴스가 없으면 결과를 내지 않는다(UE `GetCurrentClothingData_AnyThread`). 천을 지운 뒤 옛 결과가 남던 결함 수정.
- 개정 90(2026-12-24): 시뮬레이션 정점 색 `ClothSimMesh::colors`(EditorOnly)를 구현 — 2.3절 표·7.2절. 쓰는 곳은 [메시 편집기](../MeshEditor/README.ko.md) 15.3절.
- 개정 89(2026-12-18): 로드 사본 천을 `ClothingSimulationData`로(13.3.14절 — CXD52), solver 입력 `ClothingSimulationView`(9.2절). shadow 메타가 드러낸 RMC2205(`SkinnedMeshComponent::loaded_` → `ClothingData::physicsAsset`) 수정.
- 개정 88(2026-12-18): CX7c2b3 세부(13.4.9절 ISM 갈래) — 엔진 런타임 CM6a3 인스턴스 body. 뿌리 부분 갈래에 인스턴스 부분(장면 `BodyIndex`로 번호, `GetInstanceBodyHandle` 대조, 메시 로드 사본 천 몫, 장면 자세 + 인스턴스 월드 scale), UE proxy 갈래와의 B₀ 차이·scale 한계, 시험.
- 개정 87(2026-12-18): CX9d 세부를 [메시 편집기](../MeshEditor/README.ko.md) 3장으로 — 천 편집 함수 층(섹션에서 천 만들기·묶기·풀기·마스크·칠하기 연산), Details 섹션 Clothing 콤보, Clothing 탭, 칠하기 모드. 시뮬레이션 메시 정점 색 `colors`(UE `VertexColors`)를 MX7에서 더하기로 함, 실행 중 천 갱신은 메시 편집기 MXC12가 정함.
- 개정 86(2026-12-18): CX9a·CX9b 리뷰 반영(15.3절 — 편집 전 공통값 기준, 취소 무시, 반복 수 연동, 15.2절 Lo/Hi·`high` 기본값 1), CX9c·CX9d를 물리 세션이 맡음(CXR4·CXR5).
- 개정 85(2026-12-18): CX6a·CX6b1·CX6b3 구현 리뷰 반영(버그·UE 불일치 없음) — `FMath::Abs`는 fabs(부호 bit만 지움 — 12장 머리 정정, 코드 `math::Abs`), 외력 가속도는 동적 입자만(UE force rule), 자기 충돌 구 지름길은 D² = 0(underflow 포함 — 12.3.3절, NaN 퍼뜨림 차이 12.3.7절), 엉킴 풀기 가장자리 질의의 UE와 같은 한계(12.5.13절). 시험 보강: substep 사이 법선·frame → state 전달·바깥 map(12.2.8절), k NaN·D² underflow·접힌 두 층·항목 300개 쌍 수·delta 0·LOD 둘(12.3.9절), LOD offset·maxDelta 입력 검사·음수 m·tether 자리·부분 늘리기 실패(12.5.15절).
- 개정 84(2026-12-18): CX9 세부(15장) — CX9a(천 설정 편집 메타데이터 — UE ClampMin·UIMin·EditCondition·InlineEditConditionToggle·범주 이름·편집 칸 여부 그대로, 물리)·CX9b(공유 설정 퍼뜨리기 — SkeletalMesh::AfterEdit, 물리)·CX9c(UnrealExchange — CXR5)·CX9d(Strata 천 패널 — CXR4)로 나눔.
- 개정 83(2026-12-18): CX8b3 범위 — Sandbox 장면 W는 렌더러 API로 GPU 천과 CPU 참조를 대조하고(렌더러 38.5e절 세부 RS12e3, 렌더러 개정 452), 쿠킹 천 메시의 컴포넌트 경로 전송은 최종 화면 단계로 미룬다(14.3절 시험 끝 항목).
- 개정 82(2026-12-18): CX8c 세부(14.3절) — 렌더 장면이 매 packet 천 갱신(CXD50), `BuildRenderClothUpdate`(LOD·섹션 dataIndex 거르기, `ToMatrix` 열 셋, 지금 world scale — CXD51), `ClothSimulationUpdate::revision`·`teleported`(되돌림마다), 렌더러는 값이 바뀐 천 갱신만 `ShapeFrame`(38.5e절 결정 4 개정).
- 개정 81(2026-12-18): CX8b를 물리 세션이 구현(렌더 세션 동의) — 설계는 렌더러 38.5e절 RS12e(개정 445): compute `ClothDeformCompute`가 천 결과를 `clothVertices`에 쓰고 VS가 skin과 섞음, `RenderMeshDesc::clothSections`·`SceneChangeList::clothUpdates`, 천 섹션은 morph 없음(UE), 단계 CX8b1–CX8b3(14.1절).
- 개정 80(2026-12-17): CX8 세부(14장) — CX8a·CX8b·CX8c로 나눔, CX8a CPU 참조 `ApplyClothToRenderVertices`(`ClothRenderVertex`·`ClothRenderDeformInput` — UE `GpuSkinVertexFactory.ush` 천 갈래: 영향 0 고정이면 skin, 정적 비율 simul, 영향 다섯은 simul을 5로 나눔, 법선·tangent 끝점 z는 저장값, 기저는 `TransformVector` 뒤 정규화 안 함, 섞기 선형), 오류는 계산 전에 모두 검사. CXR1 전달은 렌더가 skinned 다음 정점 입력을 다룰 때. CX8a 리뷰 반영: 기준은 정점 팩토리(skin cache 천 갈래와의 차이 셋은 따르지 않음), skin 기저 입력 전제, 시험 보강(저장된 셋째 무게중심·꼭짓점별 법선·W로 나눔·길이 0 기저·앞 정점이 맞아도 실패면 그대로).
- 개정 79(2026-12-17): CX2c2(8.12절) — 영향 다섯 전수 갈래 측정(Debug 32,768 삼각형·66,049 정점 278 s), heap을 바꿀 수 없는 삼각형(AABB 거리 ≥ root × (1 + 1e-5) + 2ε, 늘 보는 목록 제외)과 64개 묶음 건너뛰기 — 순서·비교·Heapify 그대로라 결과 같음. 구현 리뷰 반영: 상대 sliver(외적 < 1e-8 × 최장 변 × 좌표 크기)는 늘 보는 목록, 소스 좌표 크기의 1e6배보다 먼 점은 거리 하한을 쓰지 않음(CX2c 최근접 포함), 여유 역할 서술 정정.
- 개정 78(2026-12-17): CX7e2 쌓기(13.6.4절·13.6.7절) — 명령을 칸 값·칸 마커로 쌓음(같은 칸은 마지막 값, 할당 없음 — CXD49 고침), 시뮬레이션 명령은 `ClothConfigUpdated` 우선, 값 없는 명령은 `void`, 속성 있음 `MakeClothRuntimeProperties`(Cloth 공개). 입자 수 통계의 UE 차이(UE는 늘 0 — 6.3절). CX7e1 시험 목록에 다시 더하기 원자성·solver 칸·자기 충돌 두께·backstop 재적용 더함. 구현 리뷰 반영: 같은 이름 천 찾기는 마지막 천(UE map 덮기 — 13.6.6절), 동기화의 다시 만들기 실패 때 남은 마커도 비움(13.6.7절 5), 통계 시험은 시간 비례 반복을 꺼 반복 수를 맞춤.
- 개정 77(2026-12-17): CX7e 세부(13.6절) — CX7e1(Cloth 실행 중 설정 `ClothRuntimeSettings`·반복 설정 `ClothSolverIterations`·천 reset·teleport·`RebuildCloths`·LOD별 입자 수)과 CX7e2(`ClothSimulationInteractor`·`ClothInteractor`, 명령 차례·동기화 자리, 중력 override, 통계)로 나눔. 4.6절 이름 없는 찾기 Warning 서술 정정. CXD47–CXD49.
- 개정 76(2026-12-17): CX7d 구현 리뷰 반영(13.5절) — 기준 본 범위 판정은 인스턴스가 `GetResult` 전에(다른 `InvalidArgument`와 섞지 않음), Warning 마커는 `HardReset`이 내림(UE `ResetStats`), Warning은 천 로그 범주, leader 본 테이블이 빈 단위 transform 수는 `BoneCount()`(가상 본 포함), 시험 목록 정정(bounds는 결과와 따로, 진행 대조, 묶임·leader 없음·진행 켬).
- 개정 75(2026-12-17): CX7d 세부(13.5절) — 묶기·풀기(`bindClothToLeader_`, UE는 `restoreSimulationSpace`를 읽지 않음 — 4.7절 정정), leader가 있을 때 문맥 본(CXD46)·되돌림(leader pose·leader 본 테이블, 기준 본 범위 밖은 UE처럼 남은 천 건너뜀·Warning 한 번), 묶인 합류는 leader 먼저, 렌더 값 `GetUpdateClothSimulationData`·`ClothSimulationUpdate`.
- 개정 74(2026-12-17): CX7c2b2 리뷰 반영(13.4.9절) — UE 결과 단위 정정(`FOverlapKey`에 `PhysicsObject`가 들어가 multiBodyOverlap와 상관없이 뼈 body마다 결과), `QueryParams::overlapPerBody`를 천 환경 질의가 켬, 합친 결과 body 규칙을 장면 질의·컴포넌트 합치기로 나눠 적음.
- 개정 73(2026-12-17): CX7c2b2 세부(13.4.9절) — `OverlapResult::body`(UE `PhysicsObject` — 합친 결과는 가장 낮은 handle), 뿌리 정하기를 결과 body 기준으로(item 거르기 없앰), 뼈 부분(physics asset 사본 천 몫·`WeldTargetWorldTransform`), `StaticMeshClothEnvironment` → `ClothEnvironmentGeometry`와 공용 읽기, per-poly는 건너뜀(결과 같음). CXD45.
- 개정 72(2026-12-17): CX7c2b를 CX7c2b1(weld — 13.4.8절)·CX7c2b2(skeletal body·ISM — 개요, 13.4.9절)로 나눔. weld 뿌리 정하기(뿌리 object type·뿌리 자기 body), 부분 모으기(뿌리 → `CollectWeldedParts` 트리 차례, 부분 컴포넌트 transform), Cloth 부분 목록 덧붙이기(형상 수는 부분 합 — 11.7.7절), World `PrimitiveComponent::CollectWeldedParts`. 지형은 할 일 없음. CXD44.
- 개정 71(2026-12-17): CX7c2a 구현 맞춤(13.4.7절) — convex 점은 package가 있으면 구성과 상관없이 읽음(Release 실패는 Warning), 음수·비유한 padding은 질의 안 함, 시험 목록(정적 메시는 로드 사본 시험).
- 개정 70(2026-12-17): CX7c2 세부(13.4.7·13.4.8절) — CX7c2a(설정 CVar·질의·거르기·정적 메시 천 몫·형상 컴포넌트)와 CX7c2b(weld·여러 body·ISM — 개요)로 나눔. CXD43.
- 개정 69(2026-12-17): CX7c1 구현 맞춤(13.4절) — 소스 선행 간선 출처는 Framework, 외부 목록 할당기는 인스턴스 게임 할당기, 조회 `ClothCollisionSourceCount`·`GetClothExternalCollisions`, transform teleport CVar는 teleport 이동·인스턴스가 있을 때만 읽음, 천 없는 메시는 천 CVar를 읽지 않음(13.3.3절 진행 가능 계산 순서), 시험은 `SkeletalMeshClothSimulationTests.cpp`.
- 개정 68(2026-12-17): CX7c 세부(13.4절) — CX7c1(마커·transform teleport·pose 확정 알림·충돌 소스 API·선행·캐시·모으기)과 CX7c2(환경 — 개요)로 나눔. 소스 꺼내기를 몸 꺼내기·묶기로 나눔(11.7.6절), `PhysicsAssetShared::clothCollisionSource`. CXD39–CXD42.
- 개정 67(2026-12-16): CX7b2 세부(13.3.12절) — 준비·진행·마무리 나눔(CVar는 게임 스레드), 대기 상태·합류 자리, 제출 실패 Warning 뒤 바로 진행, 물리 섞기 넘김 마커, 1·2번 등록, `UseEndTickWait` 미도입, 시험. CXD36(되돌림은 합류 자리), CXD37(돌지 않는 프레임 합류·bounds 저장). 리뷰 반영: CXD38(worker 할당기·제출 실패 Warning 한 번), Cancelled 갈래 reset 되살림, 마무리는 `Join` 안, 시험 설명 정정.
- 개정 66(2026-12-16): CX7b1b2b — `SetClothTeleportMode`(UE 공개 칸 쓰기 대응, `HardReset`에 닿는 길 — 13.3.9절), 인스턴스 bounds의 solver 회전·L 기록 자리와 빈 bounds 합치기·bounds 무효 자리(13.3.10절).
- 개정 65(2026-12-16): CX7b1b2를 CX7b1b2a(인스턴스·0번 본문·API·수명)·CX7b1b2b(HardReset·bounds)로 나눔. 최대 물리 delta는 World `PhysicsScene::MaxPhysicsDeltaTime()`으로 읽음(WorldIntegration이 Physics에 의존하지 않게 — 13.3.2절), 인스턴스가 로드 사본을 든다, teleport·관성 식의 자르기 전 delta(13.3.6절), 만든 직후 문맥 LOD 없음이라 결과가 비어 있음(13.3.5절 8 — 시험 정정), 돌지 않는 프레임은 인스턴스 채우기만(13.3.3절), 로그 범주는 WorldIntegration.SkeletalMeshCloth.
- 개정 64(2026-12-16): CX7b1b를 CX7b1b1(판정 — 칸·진행 조건·등록 판정·인스턴스 없는 API)·CX7b1b2(인스턴스)로 나눔. teleport 문턱 미리 계산 값을 두지 않고 판정 때 계산(13.3.1절), setter 범위 검사.
- 개정 62(2026-12-16): CX5 리뷰 반영(11.5·11.7절) — 환경 convex 캐시에 `present`(원소 점 1개 이상 — UE 쿠킹은 점 0개면 `FConvex`를 만들지 않는다)를 두고 형상 수 n_s에서 `present`가 아닌 convex를 빼며, `present`이고 hull이 실패한 캐시는 면·점 없는 convex로 붙인다(UE `AddConvex`는 평면 0개도 넣는다). 상자 회전은 UE `FKBoxElem`의 `FRotator` 저장을 따라 Rotator 왕복을 거친다. 점 0개 convex 원소의 천 collider 동작이 UE와 같다는 11.5절 문구를 고침(UE는 null 역참조 — Rocks는 빈 convex, 의도한 차이). 시험: hull golden(삼각형 순서·이웃), 겹친 두 형상 CCD.
- 개정 61(2026-12-16): CX6b2 리뷰 반영(12.4.4절) — 아주 큰 유한 좌표에서 칸 번호 포화로 원소가 8을 넘는 삼각형은 assert 대신 원소를 빼고 해시 만들기마다 처음 한 번 `LogCloth` Warning(UE `ensureAlways` 뒤 뺌 — 상자·LOD 기록은 그대로), 가장 긴 변 식을 Chaos `TVector::Max` 비교식으로 고침(NaN 동작).
- 개정 60(2026-12-16): CX7b 세부(13.3절) — CX7b1(칸·CVar·물리 설정 `maxPhysicsDeltaTime` 0.0013–1, teleport 판정 Cloth 공개 함수(override cos는 > 0 검사 없음), `ClothSolver::CalculateBounds`, 인스턴스 만들기·지우기·HardReset, 문맥 채우기(본 행렬 `requiredBones` — CXD32, 문맥 하나 — 4.3절 정정), 0번 항목 게임 스레드 진행, 되돌림·`GetCurrentClothingData`, API, bounds, 수명)과 CX7b2(worker·1번·2번 항목)로 나눔, CXD31–CXD34.
- 개정 59(2026-12-16): CX7 세부(13장) — CX7a–CX7e로 나눔(a 보조 Tick 항목 기반, b 천 인스턴스·tick·작업·합류·되돌림·API·bounds·수명, c 충돌 소스·pose 확정 알림·환경 충돌, d leader pose·렌더 넘김 값, e interactor). CX7a: Component 하나에 hook 셋뿐이라 천 시작·합류 항목을 둘 수 없어 World에 보조 Tick 항목(UE 추가 `FTickFunction`)을 정식으로 더함 — 요청 CXR9, 엔진 런타임 15.6절 ERD148. 천이 쓰는 번호 테이블(0 시작 PrePhysics·1 PostPhysics·2 끝 합류 PreRender)은 CX7b에서 확정.
- 개정 58(2026-12-16): CX6b3 구현 — LOD 칸 `ClothSelfIntersections`(SoA — 위상·색·교차·쌍·구간·채우기 버퍼·윤곽 최소화 목록), `BuildLodSelfIntersections`·`AnalyzeSelfIntersections`·`ApplySelfIntersections`·`ClothLineIntersection`(`ClothSolverSelfIntersection.cpp`), 가장자리 넓은 시험은 spring 해시 질의를 같이 씀, UE map은 지움 마커·가장자리 교차 범위로, `InitCollisionSprings`가 `Result<void>`(CXD29), 제약마다 마찰(GIA 뒤집음 0), frame `triangleIntersectionMaxDelta` 유한 검사(12.5.1절 정정 — 비유한이면 `InvalidArgument`). 시험 `ClothSelfIntersectionTests.cpp`(12.5.15절 — golden은 UE 원본에서 바로 옮긴 float32 모사, 진행 시험은 모서리가 뚫린 두 층). CX6b3 끝.
- 개정 57(2026-12-16): CX6b3 세부(12.5절) — 켜짐 `useSelfCollisions` ∧ `useSelfIntersections`(GIA·윤곽 최소화 함께, 뒤처리 0회), frame `triangleIntersectionMaxDelta`(0.01 — CVar는 CX7, 4.5절 행 둘 더함), 위상 테이블(가장자리 첫 등장 차례·(작은, 큰), 가장자리 → 면 둘, 점 → 삼각형), 선분 교차(double 외적 → float), 윤곽 만들기·채우기·색 줄 단위 이식(map 차례 = 남은 교차의 넣은 차례, `GetKeys` 첫 등장), 윤곽 최소화 전역 기울기(단순 닫힘 아닌 쌍), spring GIA 갈래(넓은 시험·뒤집음·마찰 0), init 적용 Δ 식, 할당(교차 용량 3 × 가장자리, 늘리기 실패 CXD29), 비다양체 Warning(CXD30), 9.3절 뒤처리 정정.
- 개정 56(2026-12-16): CX6b2 구현 — LOD 칸 `ClothCollisionSprings`, `BuildLodCollisionSprings`·`InitCollisionSprings`·`ApplyCollisionSprings`·LOD·해시·SSE 정수 변환·최근접 점(`ClothSolverCollisionSpring.cpp`), cvtss2si 규칙을 `ClothSseRoundToInt32`로 모음(12.3절 칸 번호와 같이 씀), 이웃 끔은 너비 우선 CSR, φ 정렬은 결과 번호 IntroSort. 시험 `ClothCollisionSpringTests.cpp`(12.4.11절 — 진행 시험은 두 층 천). CX6b2 끝.
- 개정 55(2026-12-16): CX6b2 세부(12.4절) — 켜짐 `useSelfCollisions`(구 갈래 없음), t = Max(두께, 0)·μ = Clamp(·, 0, 1)·k = 0.5·이웃 끔 거리 5(`AddCloth` 때), 고정 충돌체·층·끈 면·GIA 갈래 없음(legacy), 동적 부분 메시(세 꼭짓점 고정 삼각형 버림)·동적 정점(첫 등장 차례·invM > 0)·이웃 끔(N-ring 5), 삼각형 계층 공간 해시(LOD = Max(L(4t), L(가장 긴 변)), SSE FloorToInt32·CeilToInt32, 원소 x→y→z 앞에 넣기, H = RoundUpPow2(2N), 쓴 LOD 차례), 제약 찾기(질의 3t, 넓은 시험 이웃 끔·상자, 최근접 점 전체 식, φ IntroSort 셋, 보간 애니메이션 위치 거르기 (t + t)², 뒤집음), 적용(h = 2t, 마찰), 단일 스레드 차례(CXD10), Step 할당 없음, 삼각형 없는 정점(CXD28).
- 개정 54(2026-12-16): CX6b1 구현 — LOD 칸 `ClothSelfCollisionSpheres`, `BuildLodSelfCollisionSpheres`·`InitSelfCollisionSpheres`·`ApplySelfCollisionSpheres`·`ClothSelfCollisionCell`·`ClothSelfCollisionHash`(`ClothSolverSelfCollision.cpp`), `AdvanceOneTimeStep`이 `Result<void>`(늘리기 실패 알림 — CXD26). 시험 `ClothSelfCollisionSphereTests.cpp`(12.3.9절 — LOD 시험은 offset 번호로 정정). CX6b1 끝.
- 개정 53(2026-12-16): CX6b를 CX6b1(자기 충돌 구)·CX6b2(collision spring·삼각형 메시 충돌)·CX6b3(엉킴 풀기)로 나눔(12.1절). CX6b1 세부(12.3절) — 켜짐 = `useSelfCollisionSpheres` ∧ ¬`useSelfCollisions`(`AddCloth` 때), R = Max(r, 0)(`AddCloth` 때), k = Clamp(·, 0, 1)(`Step`마다), 집합 = `selfCollisionVertices` + offset, init은 x로 점 공간 해시(칸 = 2R, (t + (t − 0.5f)) 짝수 반올림 >> 1, xor 해시 & (H − 1), 앞에 넣기 사슬, 같은 칸 뒤 원소·앞쪽 이웃 13칸 차례)·결합 역질량 < 1e-7f 버림, 적용 Δ = ((k(d − D))Δp) / (w d) 성분 나눗셈, 충돌 뒤 규칙. 늘 단일 스레드 차례(CXD10), 늘리기 실패 `OutOfMemory`(CXD26), 거리 0 건너뜀(CXD27).
- 개정 52(2026-12-16): CX6a 구현 — frame 바람 칸 셋, 천 `fluidDensity`·천 바람 칸, CX3e 압력 자료를 속도장 자료로 넓힘(`ClothVelocityField` 대상 다섯 map, `MakeClothVelocityFieldValues`·`UpdateVelocityFieldAccelerations`), 점 기반 바람 `ClothPointWind`를 `ClothBaseAcceleration`에 넘김, `ClothWorldScale` 공용. 12.2.5절 정정: 원심력과 바람은 항이 둘이라 차례로 값이 갈리지 않음. 앞 단계 식 대조 시험 셋(자유 낙하·보간 위치·공유 꼭짓점 golden)은 drag·lift (0, 0). 시험 `ClothAerodynamicsTests.cpp`(12.2.8절 — 9.7.6절에서 넘긴 고정 입자 v 시점 포함). CX6a 끝.
- 개정 51(2026-12-16): CX6 세부(12장) — CX6a·CX6b로 나눔. CX6a: frame `windVelocity`(m/s, × 100f)·`windAdaptation`·`pointBasedWindDisablesAerodynamics`(비유한이면 `InvalidArgument`), 천 칸 `fluidDensity`(1.225)·천 바람(0 — interactor는 CX7), qρ = max(ρ, 0) / 1e6f × 0.25f(점 기반 ∧ 끔 마커면 0), 속도장 바람 = 천 바람 × 100f + solver 바람, 계수 [0, 10] 자르기(NaN → 10)·바깥 꺼짐은 안쪽 값과 map, Drag·Lift·OuterDrag·OuterLift map, 켜짐에 공기 쪽 조건, Tr = 1, 점 기반 바람 외력(W_L = float(w_s × 25f), double 정규화·Min(1, |d| × α)·지난 Step 끝 법선, 원심력 뒤). CXD23 자리를 채움.
- 개정 50(2026-12-16): CX5f3 구현 — 공개 `BuildClothEnvironmentConvex`(UE 쿠킹 FConvex 캐시 — physics asset 추출과 굽기·면 만들기를 나눔)·`AppendClothEnvironmentCollision`(형상 수 판정, `GetFinalScaled`·Chaos float 저장, B₀·B 기준 변환, UE `ToMatrixWithScale`·평면 변환·세 평면 교점, 실패하면 늘린 칸을 잘라 그대로), 형 `ClothEnvironmentBody`·`ClothEnvironmentConvex`·`ClothEnvironmentConvexFace`·`ClothEnvironmentSettings`, C⁻¹은 소스와 같은 함수. 시험 `ClothEnvironmentCollisionTests.cpp`. CX5f 끝(질의·모으기는 CX7).
- 개정 49(2026-12-16): CX5f3 환경 설계(11.7.7절 개정) — 입력 `ClothEnvironmentBody`(단순 충돌·convex 캐시·complexity(Default는 Mesh `ResolveCollisionComplexity`)·삼각형 메시 수·컴포넌트 transform), 설정(padding·두께·최대 형상 수), convex 캐시(UE 쿠킹 `FConvex` — CX5a 길), 형상 수 판정(UE `CreateGeometry` 단순·복잡 규칙), 원소 → implicit(`GetFinalScaled`·Chaos float 저장), 기준 변환 B(convex)·B₀(구·상자·캡슐 — UE 컴포넌트 갈래의 중심 scale 두 번을 따르지 않음), UE `ToMatrixWithScale`·`FPlane::TransformBy`·`IntersectPlanes3`. 질의·모으기는 CX7.
- 개정 48(2026-12-16): CX5f2 구현 — 공개 `ExtractClothCollisionSource`(뼈 없는 body 건너뜀, 구 → 캡슐 → 테이퍼드 캡슐)·`ClothCollisionSourceToCloth`(RemoveScaling 정규화, InverseFast 돌린 뒤 부호)·`AppendClothCollisionSource`(소스 뼈 double 정규화, 범위 밖 뼈 항등, 연결 번호는 구 수로), 캐시 형 `ClothCollisionSourceShapes`. 시험 `ClothCollisionSourceTests.cpp`.
- 개정 47(2026-12-16): CX5f1 구현 — `ClothSolverFrame::externalCollisions`, 검사(`ValidExternalCollisions`), 외부 형상 목록(`BuildClothExternalShapes` — 작업 배열에 만든 뒤 맞바꿈), 천마다 `externalParticles`와 `externalRangeReset`(AddCloth 마커), Update 자리 `UpdateExternalCollisions`, 시뮬레이션 전 변환·보간·규칙(입자·CCD)에 외부 범위, Step의 외부 convex 평면 수 `ccdHits` 용량. 시험 `ClothCollisionExternalTests.cpp`.
- 개정 46(2026-12-16): CX5f 외부 충돌 설계(11.7절) — frame `externalCollisions`(외부 충돌 공간, 뼈·root scale 읽지 않음, 유한·단위 회전 검사), solver 공유 외부 형상 목록(배율 1/s, 본 −1, 작업 배열 맞바꾸기), 천마다 외부 충돌 입자와 바뀜 판정(수가 바뀜·`AddCloth` 뒤 — UE `bHasExternalCollisionChanged`), 규칙 차례 asset → 외부, 외부 상자 위치만 컴포넌트 scale을 받는 UE 성질 유지, 충돌 소스 캐시·덧붙이기(뼈 없는 body 건너뜀, 연결 번호는 구 수로 — UE 연결 수 버그 고침), 환경은 CX5f3 구현 전 개정. 단계 CX5f1–CX5f3.
- 개정 45(2026-12-16): CX5e2 구현 — CCD 규칙(`ApplyClothCcdCollisions` — 직전 틀 `lastSubframeTransforms`, 교차 점 법선 거리 + 0.1f, 문턱 없는 마찰)과 반복 안 갈래(`useCcd` 참 천은 CCD 규칙), CCD 작업 배열 `ClothSolverState::ccdHits`(AddCloth가 용량). CX5e 끝.
- 개정 44(2026-12-16): CX5e1 구현 — CCD 교차 식(`ClothCollisionIntersect` — 공통 헤더, 구, φ 행진, 상자, convex, 평면). convex 교차 후보 작업 배열은 호출자가 평면 수 이상 용량으로 넘긴다(단계 안 할당 없음). 시험 문구 정정: 두께 있는 상자 모서리로 들어가는 선분은 놓친다(UE 그대로 — 11.6.11절).
- 개정 43(2026-12-16): CX5e CCD 설계(11.6절) — UE `FPerParticlePBDCCDCollisionConstraint`(직전 틀은 substep 보간 직전 X·R = `lastSubframeTransforms`), `FImplicitObject::FindClosestIntersection` 공통 헤더(시작 두께 띠면 형상 면으로, 끝 띠 평행이면 시작 n·φ — UE 그대로), 구 닫힌 식, 캡슐·테이퍼드 캡슐은 φ 행진 기본 본체(걸음 0.5), 상자·convex는 평면 교차를 거리로 UE introsort 정렬(convex는 제곱 거리·float 두께 평면), 침투 = 교차 점 법선 거리 + 0.1f, 마찰 문턱 없음. 단계 CX5e1(교차 식)·CX5e2(규칙).
- 개정 42(2026-12-16): CX5d3 구현 — 천 convex 자료(`ClothCollisionConvex`·면), 추출(package의 convex 점 읽기·원소 transform 굽기·Chaos 면), 형상 목록(convex 종류, 평면만 배율, 무효 convex는 Warning과 단위 구 — 면 정점 번호 검사는 Rocks 보강), 거리 식(`FConvex::PhiWithNormalInternal`). 측정: 점 1000개 최악도 큰 천 하나 더하기와 같은 크기라 쿠킹 단계는 더하지 않는다(11.5.11절). CX5d 끝.
- 개정 41(2026-12-16): CX5d2 구현 — Chaos 면 만들기(`Build`·`MergeFaces`·`MergeColinearEdges`). 스펙 정정: 면 중심은 합 × (1 / 개수)(UE `TVector::operator/=`), 무효 삼각형·점 0개 결과 Warning 문구, 정렬 축·안쪽 정점 외적의 정밀도(11.5.6–11.5.7절).
- 개정 40(2026-12-16): CX5d1 구현 — 정확한 방향 판정(첫 단계 오차 한계 밖이면 단순 식 부호, 아니면 확장 합 — 11.5.2절), `TSparseSet` 칸 동작, `TExtremePoints3`·`TConvexHull3::Solve`·`GetFaces`·`WalkBorder`. `ClothUeAlgo.h`를 Cloth 공개 헤더로 옮김(내용 변경 없음).
- 개정 39(2026-12-16): CX5d convex 설계(11.5절) — UE 쿠킹의 Chaos convex를 그대로 재현(GeometryCore `TConvexHull3<float>` + `GetFaces`, `FConvexBuilder::Build`·`MergeFaces`·`MergeColinearEdges`), float `Orient3`는 정확한 부호만 쓰므로 Shewchuk 적응 단계 대신 확장 산술 부호, `TSparseSet` 순회 차례(LIFO 빈 칸) 재현, 면 정렬은 UE introsort(`ClothUeAlgo.h`를 Cloth 공개 헤더로 옮김), hull은 천 추출 때 만듦(측정 뒤 쿠킹 검토), 추출은 package를 받아 `LoadConvexGeometry`·`BakeConvexPoints`, 형상 목록은 평면만 배율(점은 배율 없음 — UE 그대로)·무효 convex는 단위 구, 거리 식은 `FConvex::PhiWithNormalInternal`. 단계 CX5d1–CX5d3.
- 개정 38(2026-12-16): CX5c 리뷰 반영 — 상자 안쪽 −축 법선의 다른 두 성분은 −0(UE `-AxisVector`), 상자 밖 0.01 안쪽 점은 어느 면이든 n = +X·φ = 0(UE 그대로인 특이 동작 — 11.4.3절), 시험 보강(−0 bit, −x 면 바로 밖, 테이퍼드 높이 경계, 기울어진 캡슐·테이퍼드의 저장 정밀도 bit, 회전·각속도가 있는 틀 둘의 단위 대조와 마찰 두 갈래·ℓ 0 건너뜀).
- 개정 37(2026-12-16): CX5b 리뷰 반영 — 시뮬레이션 전 변환은 입자 다음에 충돌 입자(UE 차례 — 서로 독립), α의 float 시간 해상도 오차는 오래 돌면 커짐(UE 그대로), UE 인용 줄 번호, CX5e 참고(UE CCD는 PBDEvolution 자체 변환 배열을 읽지만 같은 값), 시험 보강(Slerp 문턱 0.9997·0.9999f를 따로 계산한 bit로, 다시 켜기 reset, delta 0 첫 활성화·LOD 전환, 천 둘 중 없음 천의 망가진 본, NaN 이동 본). CX5c 입자 충돌 규칙(11.4절) — 반복 안 구속 규칙 뒤(CCD 아닐 때), 형상 저장 정밀도(구 중심 double·캡슐 float 끝점과 Chaos float SafeNormalize·테이퍼드 double `GetSafeNormal` 뒤 float·상자 double), 구·캡슐·테이퍼드 캡슐·상자 거리 식(UE `TAABB` 안쪽·모서리 부호 갈래), 두께 = collisionThickness × meshScale, 빠른 위치 기반 마찰(μ > 1e-4f, 접선 길이 ≥ 1e-8f), double 문턱은 (double)1e-8f(UE `UE_SMALL_NUMBER`는 float).
- 개정 36(2026-12-16): CX5a 리뷰 반영 — 캡슐 축 성분 + 0.0(UE 행렬 변환의 +0), 상자 크기 float 좁힘, 상자 회전 결합 순서 차이(6.3절·11.2.4절), 캡슐 끝 표시 배열, 시험 bit golden(축·배율 결합·넓힌 문턱·끝점). CX5b 충돌 입자 상태(11.3절) — 지난·이번·보간 변환(`Transform3f`, `MultiplyDiscardShear`), float `evolutionTime`·`time` 누적 α, UE float Slerp, 없음 LOD 천은 건너뜀(reset이 덮음), 충돌 본 transform `IsValid` 검사, float acos·sin 차이(6.3절).
- 개정 35(2026-12-16): CX4d 리뷰 반영 — 10.5.3절 지난 skin 실패 갈래는 reset이 대신함(문구 정정), 시험 보강(다음 진행의 지난 skin·animVelocities, teleport와 LOD 전환이 같은 Step, 첫 활성화 — 내부 상태는 `ClothSolverTestAccess`), 각속도 자르기 golden을 단위 축 (0.6, 0, 0.8)·maxAV 4.3f로. CX5 세부 11장 시작 — 단계 CX5a–CX5f(11.1절), CX5a 충돌 자료 꺼내기·형상 목록(11.2절), 물리 모듈 원소 공용 함수 요청 철회(6.5절), 회전 sin·cos 차이(6.3절).
- 개정 34(2026-12-16): CX4c 구현 리뷰 반영 — `min(2, f)`는 UE 일반 템플릿 `a < b ? a : b`, 각속도 golden을 축 (0.6, 0, 0.28) 180°로 바꿔 maxAV × (1/√n)과 maxAV / √n을 가름(개정 33의 "찾지 못함" 정정 — float·double 제곱 비교는 경계에서만 갈려 그대로), 가상 각속도 bit golden(dt float(1/60) — float3(D) / dt)·회전 변위 방향·이번 원점 L 시험, 고정 입자 시험은 동적·고정이 섞이고 압력이 켜진 천으로, 배율 0 = None 시험. 원심력의 substep마다 x 다시 읽기와 원점·배율 대칭은 solver 경로 시험이 따로 없다(직접 golden과 구현 구조로만 본다). CX4d 구현 — `WrapClothLod`(입자 x·p·v와 지난 skin을 한 번에 얹음, 실패면 천 reset이 old도 이번 skin으로 덮음), Mesh `ValidateClothTransition`은 모든 항목의 소스 번호를 봄(7장 `ClothTransition` 행 정정, 샘플 자료의 skin만 항목은 소스 번호를 범위 안으로).
- 개정 17(2026-12-16): CX3a 구현 맞춤(9.2절) — 모듈 의존에 DeterministicMath(감쇠 ln·exp를 `Log2`·`Exp2`로), `ClothMath.h`를 Cloth 공개 헤더로 옮김, 조회 `ClothCount`·`ActiveLod`·`Masses`·`InverseMasses`·`LastIterationCount`·`LastSubstepCount`, 음수 `usedBoneIndices`도 `InvalidArgument`.
- 개정 16(2026-12-16): 9장 리뷰 반영 — 같은 번호 삼각형 제거(9.2.2), `AddCloth`가 모든 LOD를 만들고 활성 LOD는 따로(질량·기준값은 만들 때 skin pose), 활성화 첫 진행 reset, 고정 수는 solver 통계(쿠킹 `fixedVertexCount`와 다름), 지역 감쇠는 강체 회전도 줄임(시험 golden), 천 중력 override 허용 조건, delta 0 전처리 건너뜀, 반올림 시험, 결정적 수학·`GetSafeNormal`. 3.4절 기준 길이·고정 문턱·굽힘 요소 조건, 극단 변형 reset은 UE skeletal에서 동작 없음(두지 않음), CVar `gravityMultiplier`·`maxVelocity`.
- 개정 12(2026-12-15): CX2c 세부(8.12절) — 삼각형 격자(넓힌 AABB·칸 목록 번호 오름차순), 최근접의 멈춤 조건과 전수와 같은 까닭, 후보 상자 격자 모으기·정렬, 전수로 남는 곳, 시험.
- 개정 11(2026-12-15): CX2b2 구현 세부 — 쿠킹 천 값은 `physicsAsset`을 복사하지 않음, 맞바꾸는 칸에서 `sharedConfig` 뺌, 렌더 검증의 포인터 목록 오버로드, 다시 빌드도 저장 전 검증(진단 None), 계산 오류의 진단 코드, 키의 바인딩은 쿠킹 LOD마다, `ClothCookVersion` 자리, 진단 코드는 열거 끝, 너겟 정체성 3·처리기 정체성 2.
- 개정 10(2026-12-15): CX2a 리뷰 반영 — tether·매핑 입구에서 유한하지 않은 위치 거부, 영향 하나 경로는 최대 변 길이를 계산하지 않음, 영향 하나 동률이 흔함과 UE 대조 방식, 0 칸이 고정 정점 0이면 skin만, 탐색 가속 단계 CX2c 추가, CX2b를 CX2b1·CX2b2로 나눔.
- 개정 9(2026-12-15): CX2 세부 리뷰 반영 — UE 정렬은 `IntroSort`(8개 이하 선택 정렬, 안정 아님 — geodesic 씨앗·CoplanarityParam 정렬)를 줄 단위로 옮김, 초월 함수는 DeterministicMath, 기준 본 번호 문구(`usedBoneIndices[boneIndices[칸]]`), 매핑 빈 결과 조건(소스 index·대상 위치), 영향 다섯 후보 규칙(경계 포함 double AABB, 전수와 다를 수 있음 — CXD16 정정), 번호 없음 칸 UE 기본값(0, 0, 0, 1), geodesic 큐는 살아 있는 테이블을 읽고 push는 거리가 줄 때만, 공유 설정 맞추기는 쿠킹이 아니라 편집 경로(Warning 하나 삭제 — 경고 셋), ray tracing bias 매핑·`bonesToRemove` 천 본 보존 연기 명시, UE 대조의 낡은 칸, 퇴화 0 칸 화면 결과, 키 길이 접두.
- 개정 8(2026-12-15): CX2 세부(8장) — UE 원본 식(weight map 밀어 넣기·bone 수·본 번호·기준 본·tether 섬·Euclidean·geodesic 큐·묶음·자기 충돌·평균 법선·가까운 삼각형·영향 다섯 heap·Kernel·0 가중 고치기·비율 칸·법선 따라 무게중심), 처리기 흐름·너겟 part 2·헤더 버전 2·키·경고 넷, 시험. CX2를 CX2a·CX2b로 나눔. 2장 정정: `fixedVertexCount` 문턱은 1e-8 미만(0.1 이하는 틀림), bone 정규화는 가중치만 봄, 매핑 정밀도는 UE 자리 그대로, 없는 map의 계산 뜻. 결정 CXD15–CXD18.
- 개정 7(2026-12-15): CX1b 구현 리뷰 반영 — 렌더 검증 실패 Warning에 천 섹션 위치(attribute), 매핑 읽기 함수 사용 예, 시험 셋(빈 섹션은 겹침에서 뺌·천 섹션끼리 겹침·천 없는 메시의 바인딩). CX1c 구현 끝(MeshTools `WeldOptions::sameGroupOnly`·`CompactSectionVertices`, `SkinnedMeshBuildVersion` 2).
