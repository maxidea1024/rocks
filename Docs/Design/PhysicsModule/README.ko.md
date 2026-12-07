# Rocks 물리 모듈(Physics) 상세 설계

기준일: 2026-12-08, 개정 42(PH8a). 개정 42: PH8 constraint 설계(8장 — CM14b 요청, Jolt `SixDOFConstraint`, PMD23–PMD27, PMU7·PMU8). 개정 41: PH6e3c 쿠킹 물리 설정 전달(7.1.30절 — 쿠킹이 프로젝트 `PhysicsSettings` margin으로 굽고 cookKey에 넣는다). 개정 40: PH7b1a(753156d04)·PH7b1b(1d94ce61d)·PH7b2a(ef9d9d4f9)·PH7b2b(2d0c7953b) 완료와 PH7b3 hit 재질·표면 이름 표(7.1.32절) — PH7 끝. 개정 39: PH7a2 완료(19d637085), PH7b 설계(7.1.32절 — PH7b1a Material 물리 재질 hard 참조·PH7b1b 슬롯 0·override 머티리얼, PH7b2 삼각형 재질(Jolt 32개 한도 — 압축 번호·나눔, manifold reduction 유지), PH7b3 hit 재질·Collision 표면 이름 표), 교차 검증 반영. 개정 38: PH7a1 완료(294148803), PH7a2 배치(7.1.31절 — `BodyMaterial`을 Collision으로, World 해석 접점 `BodyMaterialResolver`와 WorldIntegration `BodyMaterialResolverSubsystem`, 메시 물리 재질 hard 참조, 값 setter 대신 override·우선순위 해석). 개정 37: CY2 완료(24f03f9e3), PH7 물리 재질 하위 단계·PH7a 구현 세부(7.1.31절 — 07e 새 파일: `PhysicalMaterial` 에셋, `BodyMaterial`, 접촉 listener 재질 결합, override·메시 재질 해석). 개정 36: PH6e5a 완료(58085b0ee), CY2 실린더 원소·질의 형상(Cylinder 형상 4.5절 — 캡슐 규칙 scale, body convex radius 기본값 자름, Dynamic 경고, 메시 실린더 원소). 개정 35: PH6e5a 구현 세부(7.1.30절 — `ComplexCollisionMesh`를 쿠킹 Build 의존으로, 대상 메시 충돌 LOD 삼각형을 굽는다), 삼각형별 물리 재질은 물리 재질 에셋 단계 PH7로. 개정 34: PH6e3b 완료(5264576c7), PH6e4 정리(7.1.30절 — 서버·스트리밍 LOD는 쿠킹 삼각형으로 풀림, 스트리밍 범위 읽기 원천은 하지 않음, 에디터 패키지 렌더 데이터는 에디터 단계 몫). 개정 33: PH6e3a 완료(ce0674c02), PH6e3b 구현 세부(7.1.30절 — StaticMesh `cookedCollision` 쿠킹 패키지 속성, 쿠킹 처리기·너겟, 로드 경로 쿠킹 원소, Release의 hull·메시·서버 삼각형). 개정 32: PH6e2 완료(7bd012be8), PH6e3을 PH6e3a·PH6e3b로 나누고 PH6e3a 구현 세부(7.1.30절 — 쿠킹 형상 형식 식별 PC05, Jolt 이진 직렬화 쿠킹·복원, 불일치 거부와 개발 구성 대체, scale 1 margin). 개정 31: PH6e1 완료(596080881), PH6e2 구현 세부(7.1.30절 — 같은 에셋 객체를 읽은 컴포넌트가 로드 사본 하나를 나눔, 원천 깊은 복사 없앰, 엔진 런타임 33.5절 공유 값). 개정 30: PH6d2 완료(944d9abf2), PH6e를 PH6e1–PH6e5로 나누고 PH6e1 구현 세부(7.1.30절 — hull·메시 장면 공유, body별 감싸기 표지, 공유 형상 캐시 수명). 개정 29: PH6d1b 완료(a17c49a49), PH6d2 구현 세부(7.1.29절 — MTD 단순 역할 거르기, 삼각형 뒷면 모드·양면 메시). 개정 28: PH6d1a 완료(eeb336927), PH6d1b 구현 세부(7.1.29절 — 충돌 LOD 삼각형 읽기, complexity 분기, `ComplexAsSimple` 원소 운동 규칙). 개정 27: PH6c4 완료(383ca7b31), PH6d를 PH6d1a·PH6d1b·PH6d2로 나누고 PH6d1a 구현 세부(7.1.29절 — 삼각형 메시 원소·질의 역할·PA06·PA09·PA11). 개정 26: PH6c3 완료(fb254c10a), PH6c4 구현 세부(7.1.28절 — 메시 기본 충돌 값 `BodyCollisionDefaults`·`useDefaultCollision`, 인스턴스 hull 공유는 PH6e로). 개정 25: PH6c2 완료(b63bc36ce), PH6c3 구현 세부(7.1.27절 — convex 원소, Jolt hull + ScaledShape, 패키지 bulk 점). 개정 24: PH6c1 완료, PH6c4(메시 기본 충돌 값)를 나누고 PH6c2 구현 세부(7.1.26절 — 메시 단순 충돌). 개정 23: PH6b 완료(PH6b1–PH6b3 — 7.1.22–7.1.24절), PH6c를 PH6c1–PH6c3으로 나누고 PH6c1 구현 세부(7.1.25절 — 공용 컴포넌트 에셋 로드, 엔진 런타임 33장). 개정 22: PH5 완료(PH5b–PH5d — 7.1.16–7.1.19절), PH6 하위 단계와 PH6a 구현 세부(7.1.20–7.1.21절 — 07d로 새 파일). 개정 21: PH5a 완료, PH5b 구현 세부(7.1.16절). 개정 20: PH4e 완료(PH4 끝), PH5 하위 단계와 PH5a 구현 세부(7.1.15절 — 07c로 새 파일), 6.6절 결합 함수 범위 정정. 개정 19: PH4d 완료, PH4e 구현 세부(7.1.14절). 개정 18: PH4c 완료, PH4d 구현 세부(7.1.13절). 개정 17: PH4b 완료, PH4c 구현 세부(7.1.12절), 5.4절 스텝 합치기 정정. 개정 16: PH4a 완료, PH4b 구현 세부(7.1.11절)·구현·리뷰 반영. 개정 15: PH3 완료, PH4 하위 단계·PH4a 구현 세부(7.1.10절), 5.1절 pullback 정정. 개정 14: PH3c1 완료, PH3c2 구현 세부(7.1.9절). 개정 13: PH3b 완료, PH3c 하위 단계·PH3c1 구현 세부(7.1.8절). 개정 12: PH3a 완료, PH3b 구현 세부(7.1.7절). 개정 11: PH2 완료, PH3 하위 단계·PH3a 구현 세부(7.1.6절). 개정 10: PH2c 완료, PH2d 구현 세부(7.1.5절). 개정 9: PH2b 완료, PH2c 구현 세부(7.1.4절). 개정 8: PH2a 완료, PH2b 구현 세부(7.1.3절). 개정 7: PH1 완료, PH2 하위 단계·PA 배정(7.1.2절). 개정 6: PH1 착수와 구현 세부(7.1.1절, PMD20–PMD22). 개정 5: PMU3·PMU4 닫음 — 선속도 상한 없음(PMD18), DOF 잠금은 월드 축·생성 시점 기준(PMD19). 개정 4: PMU2 닫음 — `normalImpulse`는 solver 충격량(6.4절, 어댑터 경계 10.6절). 개정 3: UnrealJolt 대조 근거를 3.3·6.4절에 이었다(본문은 어댑터 경계 11절 — 설계 변경 없음). 개정 2: 리뷰어 1명의 대조(치명 2, 중요 8, 경미 8) 반영 — object 층 32 bit와 운동·참여 bit(6.1절), Kinematic 정지·즉시 이동(3.3절), 시뮬레이션 컴포넌트 떼기(2.3.1절), 결과 반영 대상(3.4절), Jolt 마찰은 body 값(6.6절) 등. 7.6절.

이 문서 묶음은 M4 물리 단계(전체 구현 계획 16절, 컴포넌트 도입 CR16)에서 만들 `Physics` 모듈의 상세 설계다. 컴포넌트와 물리 장면 사이의 통합 구조는 UE 5.8.4를 따르고(사용자 지시 "애매하면 UE 방식"), solver는 Jolt다(Chaos 고유 기능은 재현하지 않는다). 사용자 결정(2026-11-25): 스펙은 계획 순서와 무관하게 지금 쓰고, 구현은 M4 순서대로 한다.

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 16절(통합 구조·소유권·질의·Jolt 빌드·큰 월드).
- [물리 어댑터 경계](../PhysicsJoltAdapter.ko.md)(좌표·단위 변환, Jolt 검증 결과, 라이브러리 반입 JL1).
- [충돌 데이터](../CollisionData.ko.md)(채널·응답·profile 표·`BodySettings`, CD1 구현·CD2 연결 — CD3이 이 문서 6장).
- [Cylinder 형상](../CylinderShape.ko.md) 4절(CY2), [컴포넌트 도입](../ComponentCatalog/README.ko.md) 3.10절·CM3·CM12–CM14, [엔진 런타임](../EngineRuntime/README.ko.md) 8·15·16·23·24장.
- UE 5.8.4 원본(로컬 클론). 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`, `PC/` = `Engine/Source/Runtime/PhysicsCore/`, `CH/` = `Engine/Source/Runtime/Experimental/Chaos/`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·이름](01-ScopeModules.ko.md) | 범위, 모듈 배치와 의존, UE ↔ Rocks 이름 대응 |
| [2. 장면과 body](02-SceneBodies.ko.md) | 물리 장면 소유, World 쪽 접점, body 수명·재생성, 운동 종류, 힘·속도 API, 잠듦, weld |
| [3. step과 결과 반영](03-Stepping.ko.md) | 고정 스텝 통합, 쓰기 규칙, 결과 반영, teleport 종류, UE와 다른 점 |
| [4. 장면 질의](04-Queries.ko.md) | trace·sweep·overlap API, 질의 인자, 결과, 필터 판정, 정렬 |
| [5. sweep 이동과 이벤트](05-MovementEvents.ko.md) | `MoveComponent` sweep, 침투 해소, overlap 이벤트, hit 이벤트 |
| [6. Jolt 사상(CD3)](06-JoltMapping.ko.md) | 층·필터 bit, 질의 전용·탐침, body 값 사상, job·할당, 설정 |
| [7. 단계·시험·결정](07-StagesDecisions.ko.md) | PH 단계, 시험, 결정 표, 미확인, 다른 문서 개정 요청, 개정 이력 |
| [7.1 단계별 구현 세부(PH1–PH3)](07a-StageDetailsPH1-PH3.ko.md) | PH1–PH3 하위 단계의 구현 세부·리뷰 반영(7.1.1–7.1.9절) |
| [7.1 단계별 구현 세부(PH4)](07b-StageDetailsPH4.ko.md) | PH4 하위 단계의 구현 세부(7.1.10–7.1.14절) |
| [7.1 단계별 구현 세부(PH5)](07c-StageDetailsPH5.ko.md) | PH5 하위 단계의 구현 세부(7.1.15–7.1.19절) |
| [7.1 단계별 구현 세부(PH6)](07d-StageDetailsPH6.ko.md) | PH6 하위 단계의 구현 세부(7.1.20절 이후) |
| [7.1 단계별 구현 세부(PH7)](07e-StageDetailsPH7.ko.md) | PH7 물리 재질(7.1.31절) |
| [8. constraint(PH8)](08-Constraints.ko.md) | 두 body 구속 API·Jolt 사상·끊김 통지·PhysicsHandle anchor·단계 PH8a–PH8e |
