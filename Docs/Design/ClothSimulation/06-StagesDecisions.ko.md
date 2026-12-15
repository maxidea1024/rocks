# 천 시뮬레이션 — 6. 단계·결정·요청·시험

[목차](README.ko.md)

## 6. 단계·결정·요청·시험

### 6.1 단계

착수는 계획 순서를 따른다(README — 계획 15.1·33.2절 M8/M9, P3). 사용자가 앞당기라고 하면 CX1부터 이 순서로 한다. 단계마다 구현 전에 그 단계 세부 절(UE 원본 식·줄 번호·대조 값)을 이 문서에 덧붙이고, 리뷰어 한 명이 설계·구현을 교차 검증한다.

| 단계 | 내용 | 선행 |
|---|---|---|
| CX0 | 이 설계(개정 1) | — |
| CX1 | 데이터 타입(2.2–2.6절)·리플렉션·검증(2.7절), SkeletalMesh `clothing`·`SkinnedRenderSection::clothing`, `ValidateEnumValues` 확인(`velocityScaleSpace` 값 목록) | — |
| CX2 | 쿠킹 계산(`MeshTools/Clothing/` — 기준 본, tether 두 방식, 자기 충돌 정점, 고정 정점 수, LOD 전환 skin 자료, 렌더 매핑), 처리기·너겟·verify | CX1 |
| CX3 | `Cloth` 모듈 solver 핵심: 입자·질량 방식·적분·중력·감쇠, 가장자리·굽힘(spring·요소)·면적·tether·최대 거리·backstop·anim drive·모양 목표·압력, PBD 강성 식, 시간 의존 반복·substep, 법선 | CX2 |
| CX4 | 지역 공간·관성 비율·가상 힘·속도 자르기, teleport 네 모드, 극단 변형 reset, LOD 전환 | CX3 |
| CX5 | 충돌: 천 데이터 physics asset 원소 다섯 종류·충돌 원천·환경(WorldStatic, 32개·padding·thickness), 두께·마찰·CCD, substep 보간 | CX4 |
| CX6a | 공기역학(drag·lift·바깥 면·점 기반), 바람·공기 밀도 | CX5 |
| CX6b | 자기 충돌(반발·엉킴 풀기·구) | CX5 |
| CX7 | SkeletalMeshComponent 연결: 칸·API·tick·worker 작업·합류·되돌림·bounds·CVar·interactor·leader pose·수명 | CX5 |
| CX8 | 렌더 연결 — 렌더 세션 구현(요청 CXR1), 천 쪽은 장면 결과 공급 | CX7, 렌더 RS12d |
| CX9 | 작성·가져오기: UnrealExchange 천 데이터(CXR5), Strata 섹션에서 천 만들기·weight map 칠하기(CXR4) | CX2 |
| CX10 | 패턴 천 에셋·천 컴포넌트(UE `ChaosClothAsset` 플러그인)·Dataflow | CX8, Dataflow 체계 |

### 6.2 결정

| 번호 | 결정 | 근거·버린 대안 |
|---|---|---|
| CXD1 | solver는 Chaos cloth 식을 옮긴 자체 PBD | 3.1절 표. 버린 대안: Jolt SoftBody — 면적·anim drive·지역 공간·공기·자기 충돌이 없고 충돌이 양방향, 시간 진행이 물리 고정 스텝이라 UE 결과와 다르다 |
| CXD2 | 시뮬레이션 공장(factory) 체계 없음 — solver 하나 | UE 공장은 NvCloth·Chaos 둘을 고르려던 것이다. Rocks는 Chaos 식 하나라 고를 것이 없다 |
| CXD3 | 천 데이터는 SkeletalMesh의 값 struct 배열, 섹션 바인딩은 번호 | 메시 밖에서 따로 쓰이지 않는다(UE도 메시 subobject). GUID 대신 번호 — 쿠킹이 굽고 메시 안에서만 찾는다 |
| CXD4 | 쿠킹이 tether·자기 충돌 정점·LOD 전환·렌더 매핑을 계산, 역질량은 실행 때 | UE 캐시 데이터와 같은 범위. 역질량은 UE Chaos도 질량 방식으로 실행 때 계산(`NeedsInverseMasses() false`) |
| CXD5 | tick: PrePhysics 시작 항목 + worker 작업 + PostPhysics(기다림 켬) 또는 PreRender 합류 | Rocks에 끝 단계·병렬 tick이 없다(엔진 런타임 8장). 관찰 순서는 UE와 같다 |
| CXD6 | 동적 substep 간격은 들이지 않고 고정 substep | UE 기본도 동적 간격 0(꺼짐). 쓰는 곳이 생기면 더한다 |
| CXD7 | 충돌은 한 방향, 환경은 WorldStatic 단순 형상 32개까지 | UE와 같다. 삼각형 메시·heightfield 환경 충돌 없음 |
| CXD8 | 바람은 interactor 값만(바람 원천 컴포넌트 생길 때까지) | Rocks에 바람 원천 컴포넌트가 없다. 차이로 기록(6.3절) |
| CXD9 | 렌더 매핑은 LOD bias 0만 | Rocks ray tracing 단계 전이다. 그 단계에서 bias 매핑을 더한다 |
| CXD10 | 결정적 결과(스레드 수 무관) | Rocks 결정성 규칙. UE는 보장하지 않지만 시험이 그 성질에 기댄다 |
| CXD11 | 서버 규칙은 네트워크 단계 | World 서버 판정이 없다(물리 9.8절과 같은 처지) |
| CXD12 | 천 상태는 저장하지 않음 | UE와 같다 |

### 6.3 UE와 다른 점

- 천 데이터가 객체가 아니라 값, 바인딩이 GUID가 아니라 번호(CXD3).
- 공장 체계·NvCloth 없음(CXD2). 옛 칸·사용 중단 칸 없음.
- 바람 원천 없음(CXD8). 패턴 천·캐시·ML·Mutable 없음(1.3절).
- 합류 자리: UE CVar로 끝 tick ↔ end-of-frame 기다림을 고르는 스위치 없음(4.5절).
- 결과가 스레드 수와 무관하게 같다(CXD10).
- XPBD·사면체·얇은 껍질 부피 칸을 켜면 Warning(UE는 조용히 실험 기능을 쓴다).

### 6.4 시험

- **데이터(CX1).** 검증 규칙마다 양성·음성(2.7절 항목 전부), 리플렉션 왕복, 기본값이 UE 표(2.4·2.5·4.1절)와 같음.
- **쿠킹(CX2).** tether 두 방식(손으로 푼 작은 격자 — 고정 행 하나), 자기 충돌 부분 집합(반경 경계), 렌더 매핑(평면 격자 위 정점의 무게중심·거리 손 계산, 여러 영향 가중, 0xFFFF 칸), LOD 전환 자료, 너겟 적중·verify, 원천 비트 하나 바꾸면 키가 바뀜. UE에서 가져온 천(CX9 뒤)은 UE 쿠킹 결과와 대조.
- **solver(CX3–CX6).** 해석해가 있는 장면: 고정 두 점 사이 늘어진 줄(현수선 근사 — 허용 오차), 진자(작은 각 주기), 자유 낙하(중력·감쇠 식), 최대 거리 0 = skin 그대로, backstop 구 밖, tether가 거리 상한을 지킴, 지역 공간 관성 비율 0이면 컴포넌트와 같이 이동·1이면 월드에 남음, teleport 네 모드, 반복 수 식(delta 1/30 → 2회 등), LOD 전환, 충돌 원소 다섯 종류 관통 없음, 환경 32개 경계, 자기 충돌 두 장 겹침 없음. Chaos 식 대조: 같은 입력을 Chaos 원본 식으로 손 계산한 golden 값을 고정한다(옮겨 적은 실수 잡기 — 렌더 RS9a1 방식).
- **결정성.** worker 수 1·여럿, 같은 실행 두 번 — 비트 같음.
- **컴포넌트(CX7).** tick 순서(PrePhysics 시작 → 합류 PostPhysics·PreRender), 기다림 칸 켜고 끄기, `GetCurrentClothingData` Warning 경로, 일시 정지·재개, 충돌 원천 선행, 원천 사라짐, 메시 교체·해제 중 작업 기다림, 보이지 않는 프레임 reset, bounds, CVar 넷, interactor 값 전달, leader pose.
- **측정.** 천 하나(정점 수백·수천) 프레임 비용을 단계별로 잰다(구속·충돌·자기 충돌 구간별 숫자).

### 6.5 요청·다른 문서 개정

| 번호 | 대상 | 내용 |
|---|---|---|
| CXR1 | 렌더 | 5.2절 — `SkinnedMeshCloth` 정점 입력·천 결과 장면 API·이전 위치·섞기 무게(CX8) |
| CXR2 | 엔진 런타임 8장 | cloth 자리를 이 문서 4.2절로 잇는다(이번 개정에서 고침) |
| CXR3 | 엔진 런타임 38장 | cloth 칸 행을 4.1절로 잇는다(이번 개정에서 고침) |
| CXR4 | Strata | skeletal mesh 편집기에 천 만들기·칠하기 도구(CX9) |
| CXR5 | UnrealExchange | 스킨 메시 표에 천 데이터(2.8절) |
| CXR6 | 컴포넌트 도입 | 바람 원천 컴포넌트(UE `WindDirectionalSourceComponent`)가 생기면 천 바람 입력 연결 |
| CXR7 | AnimationRuntime | notify 셋(천 정지·재개·reset) |
| CXR8 | Sparks 바인딩 | 4.4·4.6절 API 노출 |

물리 모듈: 9.9절 표 9번(cloth 충돌 원천)을 이 문서 3.8절로 잇는다(이번 개정). 물리 쪽 일은 physics asset 원소를 뼈별로 읽는 공용 함수(래그돌 생성과 천 collider가 같이 씀)뿐이고 CX5에서 한다. 컴포넌트 도입 9장 표 "천·털·연성체·파괴" 행의 문서 칸을 이 문서로 잇는다(이번 개정).

### 6.6 확인 남은 것

- `EChaosSoftsSimulationSpace` 값 목록(2.4절 — CX1).
- 중력 override 우선순위(3.9절 — CX4), leader pose 풀 때 순서(4.7절 — CX7), 결과 LOD가 그리는 LOD와 다를 때 렌더 동작(5.2절 — CX8).
- PBD 강성 식·구속 적용 순서(3.3·3.4절 — CX3).

### 6.7 개정 기록

- 개정 1(2026-12-15): 첫 설계 — UE 5.8 skeletal mesh clothing·ChaosCloth 조사(에셋·설정 기본값·solver 프레임 순서·tick·teleport·충돌 원천·환경 충돌·렌더 매핑), Jolt 5.7 SoftBody 비교, 단계 CX0–CX10, 결정 CXD1–CXD12, 요청 CXR1–CXR8.
