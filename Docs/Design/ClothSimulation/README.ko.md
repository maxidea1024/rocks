# Rocks 천 시뮬레이션(Cloth) 상세 설계

기준일: 2026-12-27, 개정 91(렌더 값은 천 인스턴스가 있을 때만 — 13.5.4절). 개정 90(시뮬레이션 정점 색 `colors` — 2.3절). 개정 89(로드 사본 천 `ClothingSimulationData`·solver 입력 `ClothingSimulationView` — RMC2205, CXD52). 개정 88(CX7c2b3 ISM 인스턴스 body 환경 충돌 — 13.4.9절). 개정 87(CX9d 세부는 메시 편집기 3장). 개정 86(CX9a·CX9b 리뷰 반영 — 공유 설정 퍼뜨리기를 편집 전 공통값 기준으로, CX9c·CX9d를 물리 세션이 맡음. 개정 85는 CX6a·CX6b1·CX6b3 리뷰 반영 — `FMath::Abs` 정정·시험 보강. 개정 84는 CX9 세부 — 15장: CX9a 편집 메타데이터·CX9b 공유 설정 퍼뜨리기. 개정 83은 CX8b3 범위 — 14.3절 시험 끝 항목. 개정 82는 CX8c 세부 — 14.3절. 개정 81은 CX8b를 물리 세션이 구현 — 렌더러 38.5e절 RS12e. 개정 80은 CX8 세부 — 14장. 개정 79는 CX2c2 영향 다섯 먼 삼각형 건너뛰기 — 8.12절, 개정 78은 CX7e2 쌓기·구현 리뷰 반영, 개정 77은 CX7e interactor 세부, 13.6절. 개정 76은 CX7d 구현 리뷰 반영, 개정 75는 CX7d leader pose·렌더 값 세부, 개정 74는 CX7c2b2 리뷰 반영 — UE 뼈 body별 결과, `overlapPerBody`, 개정 73은 CX7c2b2 skeletal body 세부, 개정 72는 CX7c2b를 weld·skeletal body로 나눔과 weld 세부, 개정 71은 CX7c2a 구현 맞춤, 개정 70은 CX7c2 세부, 개정 69는 CX7c1 구현 맞춤, 개정 68은 CX7c 세부, 개정 67은 CX7b2 worker·합류, 개정 66은 CX7b1b2b `SetClothTeleportMode`·bounds 세부, 개정 65는 CX7b1b2를 인스턴스·HardReset·bounds로 나눔·최대 물리 delta는 물리 장면 접점으로, 개정 64는 CX7b1b를 판정·인스턴스로 나눔, 개정 63은 CX7b1을 기반·컴포넌트로 나눔·로드 사본의 천 몫, 개정 62는 CX5 리뷰 반영, 개정 61은 CX6b2 리뷰 반영, 개정 60은 CX7b 세부. 개정 이력은 6.7절).

이 문서 묶음은 skeletal mesh에 붙는 천 시뮬레이션의 상세 설계다. UE 5.8.4의 skeletal mesh clothing(런타임 `ClothingSystemRuntimeInterface`·`ClothingSystemRuntimeCommon` 모듈과 기본 켜짐 플러그인 `ChaosCloth`)과 같은 기능을 들인다. 사용자 결정(2026-12-15 "cloth 스펙 써"): 스펙은 지금 쓰고, 구현 시작은 계획 순서(전체 구현 계획 15.1·33.2절 — M8/M9, 고급 cloth P3)를 따른다(6.1절).

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 15.1절("M8/M9의 motion matching·cloth/groom profile"), 16.2절("파괴·vehicle·cloth/soft body·rope·buoyancy·physics field는 기본 이동과 joint 안정화 이후 개별 모듈로 추가"), 33.2절 테이블("고급 cloth/groom P3").
- [컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9장 테이블 "천·털·연성체·파괴" 행(문서 "cloth·groom 프로필" — 이 문서가 그 cloth 쪽이다).
- [엔진 런타임](../EngineRuntime/README.ko.md) 8장(Tick 단계 — "cloth 스펙이 같은 자리로 정한다"), 38장(SkinnedMeshComponents — cloth 필드 행 "cloth 체계가 없다. 들일 때 함께").
- [물리 모듈](../PhysicsModule/README.ko.md) 9.9절 테이블 9번(cloth 충돌 소스), 9.5절(physics asset·래그돌), 4장(장면 질의).
- [메시·애니메이션 에셋](../MeshAnimationAssets/README.ko.md) 6.7절(SkeletalMesh 타입·쿠킹), [렌더러](../Renderer/README.ko.md) 38장(RS12 skinned 메시).
- UE 5.8.4 원본(로컬 클론 `C:\github\UnrealEngine`, commit `f45729c0b6f0`). 경로 약어는 1.5절.

| 장 | 내용 |
| --- | --- |
| [1. 범위·목표·이름](01-ScopeNames.ko.md) | 완료 흐름, 들이는 것·미루는 것, UE ↔ Rocks 이름 대응, 용어, 경로 약어 |
| [2. 데이터](02-Data.ko.md) | SkeletalMesh의 천 데이터, 시뮬레이션 메시·weight map·설정(UE 기본값), 섹션 바인딩과 렌더 매핑, 쿠킹·검증, 소스(작성·가져오기) |
| [3. solver](03-Solver.ko.md) | solver 선택(자체 PBD — Jolt SoftBody 비교), 한 프레임 순서, 구속, 시간 의존 반복, 지역 공간·관성, teleport, LOD 전환, 충돌, 공기역학, 자기 충돌 |
| [4. 컴포넌트·tick](04-Component.ko.md) | SkeletalMeshComponent 칸·API, tick 자리·작업·합류, 결과 되돌림, bounds, CVar, interactor, 충돌 소스 API, 서버 |
| [5. 렌더 연결](05-Render.ko.md) | 렌더 정점 입력 `SkinnedMeshCloth`, 시뮬레이션 위치 공급, 섞기 무게, 이전 위치, 렌더 세션 요청 |
| [6. 단계·결정·요청·시험](06-StagesDecisions.ko.md) | 단계 CX0–CX10, 결정 CXD1–CXD14, 요청 CXR1–CXR8, 시험, 다른 문서 개정, 개정 기록 |
| [7. CX1 세부: 데이터 타입·검증](07-CX1Data.ko.md) | CX1a 타입·SkeletalMesh 칸·로드 검증·UE 미사용 칸 판정·시험, CX1b 렌더 바인딩 |
| [8. CX2 세부: 쿠킹 계산](08-CX2Cook.ko.md) | weight map·bone·기준 본·고정 수, tether 두 방식, 자기 충돌 정점, 메시 대 메시 매핑(렌더·LOD 전환), 처리기·너겟·시험 |
| [9. CX3 세부: solver 핵심](09-CX3Solver/README.ko.md) | 단계 CX3a–CX3f, CX3a 모듈·입자·skin·질량·적분·감쇠·반복·substep·법선, 구속 등록 순서, CX3b 강성·spring·면적, CX3c 굽힘 요소, CX3d 부착·최대 거리·backstop·anim drive, CX3e 압력, CX3f solver 공간·출력 공간 결과 |
| [10. CX4 세부: solver 공간 이동·관성·teleport·LOD 전환](10-CX4Inertia/README.ko.md) | 단계 CX4a–CX4d, 문맥 값·reset·teleport·원점 이동·그룹 변환·시뮬레이션 전 변환, 속도·가속도 자르기, 가상 힘, LOD 전환 얹기 |
| [11. CX5 세부: 충돌](11-CX5Collision/README.ko.md) | 단계 CX5a–CX5f, CX5a 충돌 자료 꺼내기·형상 목록 |
| [12. CX6 세부: 공기역학·자기 충돌](12-CX6Forces/README.ko.md) | 단계 CX6a·CX6b1–CX6b3, CX6a frame 바람·천 공기 값·계수 자르기와 map·켜짐·요소 힘·점 기반 바람 외력, CX6b1 자기 충돌 구 켜짐·init 쌍 찾기(점 공간 해시)·적용·차례·할당, CX6b2 collision spring 부분 메시·이웃 끔·삼각형 계층 해시·제약 찾기·적용, CX6b3 엉킴 풀기 위상·가장자리–면 교차·윤곽·채우기 색·spring GIA 갈래·윤곽 최소화 적용 |
| [13. CX7 세부: SkeletalMeshComponent 연결](13-CX7Component/README.ko.md) | 단계 CX7a–CX7e, CX7a 보조 Tick 항목 기반(엔진 런타임 15.6절 ERD148 — 천 시작·합류 항목 자리), CX7b 천 인스턴스·tick·작업(b1 게임 스레드 진행·b2 worker·합류), CX7c 충돌 소스, CX7d leader pose·렌더 값, CX7e interactor(e1 실행 중 설정·e2 interactor) |
| [14. CX8 세부: 렌더 연결](14-CX8Render.ko.md) | 단계 CX8a(천 — CPU 참조 `ApplyClothToRenderVertices`)·CX8b(렌더 — 요청 CXR1)·CX8c(천 — 컴포넌트 장면 공급), CX8a 자료형·UE 정점 셰이더 식·오류·시험 |
| [15. CX9 세부: 작성·편집](15-CX9Authoring.ko.md) | 단계 CX9a–CX9d, CX9a 천 설정 편집 메타데이터(범위·켜짐 조건·범주 — UE 그대로), CX9b 공유 설정 퍼뜨리기(SkeletalMesh 편집 hook) |
