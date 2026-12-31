# Rocks 내비게이션(Navigation) 상세 설계

기준일: 2026-12-31, 개정 117(NV12b1 구현 — 레벨 데이터 장부, agent 하나씩 끄고 켜기, 꺼진 agent의 데이터만 있는 레벨 알림 늦추기, 미빌드), 개정 116(12.7절 — 플레이 중 덮어쓰기 NV12b 설계, 교차 검증 반영), 개정 115(NV12a 구현 — 맵별 agent·끄기·정적 전용·클라이언트 기본값, 이름 pool이 다를 때 agent 이름을 못 찾던 결함 고침, 미빌드), 개정 114(12장 — 맵별 설정 NV12 설계), 개정 113(9.6절 — 입력 형상 표시가 heightfield 입력도 그린다, 미빌드), 개정 112(NV11 리뷰 반영 — 편집과 undo의 통지, 겹친 span의 area를 UE와 같게(Recast patch), 거울 heightfield의 삼각형 차례, Recast를 직접 쓰는 시험 분리, 미빌드), 개정 111(NV11a·NV11b 구현 — 11장, 막는 상자의 높이 범위 규칙, 미빌드), 개정 110(11장 heightfield 입력과 지형 아래 채우기 설계 — NV11, ND90–ND93), 개정 109(NV10 구현과 리뷰 반영 — 나눠 찾기를 `findPath`와 같게 고침, ND89), 개정 108(10장 시험용 Actor와 링크 정의 그리기 설계 — NV10, ND81–ND88), 개정 107(9.5절 게임플레이 디버거의 Navmesh 항목과 그 CVar 둘), 개정 106(3.7.6절 `AgentStepHeight` 질의 — Smart Object 입구 찾기), 개정 105(NV8c 글자와 그 시험, 리뷰 반영 — 9.7·9.9절, 차이 75–81), 개정 104(NV8b 리뷰 반영 — 9.10절 73·74), 개정 103(NV8b 상세 — 9.6절, ND79·ND80), 개정 102(9장 디버그 표시 설계 — NV8, ND73–ND78), 개정 101(NV9e 상세와 구현 — 8.6.1·8.6.2절), 개정 100(NV9 붙이기 비용 측정과 NV9e 단계 추가 — 8.2절 ND71·ND72, 8.6절), 개정 99(NV9d 상세 — 8.8절), 개정 98(NV9c 구현 반영 — 8.7절), 개정 97(NV9b 구현 반영 — 8.4·8.6절), 개정 96(NV9 설계 리뷰 반영 — 8.6·8.7절), 개정 95(8장 월드 스트리밍 셀의 navigation 데이터 설계 — NV9, ND61–ND70), 개정 94(5.5절 옮긴 레벨(레벨 Transform)의 저장 tile은 붙이지 않고 Warning 뒤 데이터 없는 레벨로 — Prefab 16.42.2절 T6), 개정 93(7.3절 crowd agent 접점을 반사 interface `INavCrowdAgent`로 — `CrowdFollowingComponent`가 직접 상속, 개정 92(7.3절 `NavCrowd::IsRebuildPending` — CM16b2 리뷰, 개정 91 CM16b string pulling 생략 질의, 개정 90 CM16a2b 세부 — 수집 Warning 종류 둘·spline 통지 자리, 개정 89 CM16a2a 구현 리뷰 반영 — 전체 빌드 뒤 구독·원소 실패 격리·차이 28, 개정 88 개정 87 설계 리뷰 반영, 개정 87 2.7절 비Primitive nav 요소 — CM16a2, ND56–ND60, 개정 86 3.7절 리뷰 반영 — HasNavMesh ND55, 펼치지 않은 node 위치, 3.7.6절, 개정 85 3.7절 구현 반영 — 3.7.5절, 개정 84 3.7절 설계 리뷰 반영 — 열리기 전 node 위치 UE 규칙, 거절 거리는 cost 칸, 개정 83 AI8b EQS 질의 보조 — 3.7절, 개정 82 AI6a 리뷰 반영 — 6.11.6절, 개정 81 AI6a 구현 반영 — 6.11.5절, 개정 80 개정 79 교차검증 반영 — 관찰이 닫힌 link 봄·붙이기 길 전부·모르는 area 닫음, 개정 79 AI6a smart link Navigation 몫 — 6.11절, 개정 78 NV7b2b2b 리뷰 반영 — link·Resume·Dynamic 시험 판별력, 개정 77 CR39 요청 World 접점 둘, 개정 76 NV7b2b2b 시험 설계, 개정 75 NV7b2b2a 리뷰 반영, 개정 74 NV7b2b2 나눔, 개정 73 NV7b2b 나눔·b1 세부, 개정 72 NV7b2 세부, 개정 71 NV7b1 세부, 개정 70 NV7a4 세부, 개정 69 NV7a3b 구현 세부, 개정 68 NV7a3 세부 교차검증 반영, 개정 67 NV7a3 세부, 개정 66 NV7a2 리뷰 반영, 개정 65 NV7a2 세부, 개정 64 NV7a1 세부, 개정 63 NV7 상세 교차검증 반영, 개정 62 NV7 상세, 개정 61 NV6d 리뷰 반영, 개정 60 NV6d 세부, 개정 59 NV6c 리뷰 반영, 개정 58 NV6c 세부, 개정 57 NV6b 리뷰 반영, 개정 56 NV6b 경로 관찰 구현, 개정 55 NV6a2 리뷰 반영, 개정 54 NV6a2 설계 보강, 개정 53 NV6a1 리뷰 반영, 개정 52 NV6a1 off-mesh link 빌드, 개정 51 NV6 상세 교차검증 반영, 개정 50 NV6 상세, 개정 49 NV5d 재확인 반영, 개정 48 NV5d 리뷰 반영, 개정 47 NV5d ModifiersOnly 레벨 데이터 구현, 개정 46 NV5d 상세 교차검증 반영, 개정 45 NV5d 상세, 개정 44 NV5c 미상주 tile 결과 구현, 개정 43 NV5c 상세, 개정 42 NV5b2 쿠킹 지문 Warning·설정 등록, 개정 41 NV5b1 저장·쿠킹·로드, 개정 40 NV5a2 리뷰 반영·`ExportLevelData`, 개정 39 NV5a2 World 접점·붙이기 — 개정 이력은 4.11절).

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.5절 선행 CR30(내비게이션)의 상세 설계다. CR30은 AI·내비 컴포넌트 묶음 CM16의 첫 선행이다(나머지 선행은 AI 컨트롤러 CR39, AI 런타임 CR31). 구조와 기본값은 UE 5.8.4 `NavigationSystem` 모듈(`UNavigationSystemV1`·`ARecastNavMesh`)을 따르고, navmesh 생성·질의는 Recast·Detour를 쓴다([전체 구현 계획](../EngineImplementationPlan.ko.md) 19절).

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 19절(Recast cook·Detour query, agent profile별 tile, versioned view, query context 대여, 결과 상태 NeedsStreaming·Partial·Blocked·Complete).
- [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.4–8.6절(CM16 범위와 선행).
- [물리 모듈](../PhysicsModule/README.ko.md)(충돌 형상 원소 — 수집 입력), [엔진 런타임](../EngineRuntime/README.ko.md) 8·15장(World Tick 단계·subsystem).
- UE 5.8.4 원본(로컬 클론). 경로 약어: `NS/` = `Engine/Source/Runtime/NavigationSystem/`, `NM/` = `Engine/Source/Runtime/Navmesh/`(UE가 고친 Recast·Detour), `E/` = `Engine/Source/Runtime/Engine/`, `CFG` = `Engine/Config/BaseEngine.ini`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·좌표](01-ScopeModules.ko.md) | 범위, 모듈 배치와 의존, Recast 반입, 좌표·단위·원점, 이름 대응 |
| [2. 생성](02-Generation.ko.md) | agent·생성 설정(UE 기본값), Recast 설정 사상, tile 빌드, 수집 입력, 동적 갱신, 비Primitive nav 요소(2.7절) |
| [3. 질의](03-Queries.ko.md) | 경로·투영·raycast·임의 점, 결과 상태, query context, area·filter, EQS 질의 보조(batch 투영·여러 높이 투영·경로 거리 검색) |
| [4. 단계·결정](04-StagesDecisions.ko.md) | 단계 NV1–NV11, NV1–NV3 구현 세부, 시험, 결정 ND1–, UE와 다른 점, 개정 이력 |
| [5. 레벨 navigation 데이터](05-LevelNavigationData.ko.md) | NV5 — 레벨 패키지 tile 저장·붙이기·떼기, 지문, 재배치, 미상주 tile, 결정 ND14–ND23 |
| [6. link·경로 관찰·비동기 질의](06-LinksAsyncQueries.ko.md) | NV6 — off-mesh link, 경로 무효화 통지, 비동기 경로 찾기, `RandomPointInNavigableRadius`, smart link(6.11절), 결정 ND24–ND33·ND46–ND50 |
| [7. crowd·sliced 경로 질의](07-Crowd.ko.md) | NV7 — DetourCrowd 반입, UE 기능 patch, `NavCrowd`·`INavCrowdAgent`, `NavCrowdManager`, 결정 ND34–ND45 |
| [8. 월드 스트리밍 셀](08-StreamingCells.ko.md) | NV9 — 저장한 tile을 스트리밍 셀에 나눠 싣기, 셀과 함께 붙이기·떼기, 데이터 형식 판 2, 결정 ND61–ND72 |
| [9. 디버그 표시](09-DebugDrawing.ko.md) | NV8 — World 디버그 그리기의 공급자 접점, navmesh에서 면·변·링크 꺼내기, CVar, 결정 ND73–ND80 |
| [10. 시험용 Actor와 링크 정의 그리기](10-TestActorLinkDrawing.ko.md) | NV10 — 탐색 단계 보기, 가장 가까운 벽, 자료의 준비, `NavTestActor`, 고른 링크 그리기, 모서리 띄우기, 결정 ND81–ND89 |
| [11. heightfield 입력](11-Heightfields.ko.md) | NV11 — heightfield를 tile마다 조각으로 펴기, 표면 아래 채우기와 막기, 결정 ND90–ND93 |
| [12. 맵별 설정](12-MapConfig.ko.md) | NV12 — `WorldSettings::navigation`: 맵이 쓸 agent 고르기, navigation 끄기, 정적 전용, 클라이언트 기본값, 쿠킹 검사, 결정 ND94–ND99 |
