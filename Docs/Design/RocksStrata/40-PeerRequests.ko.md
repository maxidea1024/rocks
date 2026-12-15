## 40. 다른 세션 요청(편집 World subsystem·native 부가 byte)

상태: 개정 2(2026-12-15 — 지형 답: 시작 묶음 요구). 개정 1(2026-12-15 — 지형 TNR14·TNR15 접수, 방향과 단계만. 세부는 단계 착수 때 이 장에 먼저 적는다).

### 40.1 받은 요청

| 번호 | 보낸 쪽 | 내용 | 필요한 때 |
|---|---|---|---|
| TNR14 | 지형([Terrain](../Terrain/README.ko.md) 10.3절, 지형 개정 16) | 편집 World도 모듈 World subsystem catalog의 subsystem을 만든다. 제공하는 쪽이 World 종류(편집만·게임만·둘 다)를 고른다. 지형은 편집 World Tick에 기대지 않는다(37.7절 2 시계 고정 그대로) | 지형 TN6(편집 모드) 전 |
| TNR15 | 지형(같은 절) | 리플렉션 밖 native 데이터(지형 `TerrainComponentEditData` — 높이·weight 평면)를 가진 component가 구조 스냅샷·복제 때 부가 byte를 직접 쓰고 읽는 hook. byte 형식은 제공하는 쪽이 정한다(지형 2.3절 판 1). 그 전까지 지형은 Terrain component·Actor의 삭제·복제를 막고 이유를 보인다 | 지형 TN2f 전 |

### 40.2 확인한 사실

1. 편집 World는 `EditorLevelSession`(EditorBackend `WorldEditing/EditorLevelSession.cpp`)이 `WorldDesc::subsystems` 없이 `WorldKind::Editor`로 만든다. catalog를 모으는 곳은 `GameInstance.cpp` `BuildSubsystemLists`(`GameInstanceConfig::moduleSubsystems`)뿐이다.
2. `WorldSubsystemCatalog`는 World 모듈이 호스트 서비스로 올리고 엔진 모듈이 `SubsystemCatalogOffer`로 자기 형을 올린다. 셸에서는 엔진 묶음(`StartEngineGroup` — Tryout 첫 Play, STD175)이 늦게 시작하므로 편집 World를 열 때 엔진 묶음 모듈의 형이 catalog에 아직 없을 수 있다.
3. `SubsystemType::shouldCreate(owner)`가 이미 있고, 없으면 소유자 기본 판정(`defaultShouldCreate`)이다. World는 `Kind()`를 준다.
4. UE 5.8 `UWorldSubsystem::DoesSupportWorldType` 기본은 Game·Editor·PIE 모두 참이다(`WorldSubsystem.cpp`). 하위 형이 덮어 게임 전용·편집 전용을 고른다.
5. 지형 답(2026-12-15): Terrain 런타임 모듈은 Navigation처럼 엔진 모듈이고 `TerrainWorldSubsystem`(지형 TN2c)을 `SubsystemCatalogOffer`로 올린다. 편집 World에는 레벨을 열 때부터 Terrain Actor가 있고 등록·이웃 찾기·높이 질의가 이 subsystem을 쓰므로, 형이 레벨 열기 전에 catalog에 있어야 한다(Tryout 첫 Play는 늦다). Editor 모듈 `TerrainEditor`(지형 TN2d — merge flush·저장·열기 hook)도 편집 World를 열기 전에 시작해야 한다. 판정은 기본(게임·편집 모두)이다.
6. 구조 삭제 undo(17장 STD17·17.11절 `DestroyComponentsRecorded`)는 리플렉션 직렬화 스냅샷이다. Actor 복제·복사·붙여넣기 명령은 아직 없다(36.1절). Tryout World 복제는 `EncodeLevelForTryout`(레벨 패키지 byte)이다.

### 40.3 결정(권장안)

| 번호 | 결정 |
|---|---|
| STD219 | **편집 World도 catalog로 subsystem을 만든다(UE `DoesSupportWorldType`).** World 종류 판정은 기존 `shouldCreate(owner)`로 한다. 기본(판정 없음)은 UE처럼 게임·편집 모두 만든다. 게임에서만 도는 형(Gameplay·Ai 등)은 World 쪽 공용 판정 함수(`WorldSubsystemGameOnly`·`WorldSubsystemEditorOnly`)를 준다. 기본이 바뀌므로 WS1이 지금 catalog의 모든 형을 하나씩 보고 게임 전용을 표시한다. 편집 World는 Tick하지 않으므로(LP-W9) subsystem도 Tick 없이 등록·상태만 쓴다. |
| STD220 | **native 부가 byte는 형별 hook 표다.** 형이 `write(const Object&, 바이트 쓰기)`·`read(Object&, 바이트 보기)`를 등록하고, 스냅샷·복제가 리플렉션 byte 뒤에 형 이름·길이와 함께 붙인다. 형식과 판 번호는 제공하는 쪽 것이다. 읽기 실패는 `CorruptData`와 Error이고 그 복원은 실패한다(조용히 빈 데이터로 두지 않는다). |

### 40.4 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| WS1 | 편집 World subsystem(STD219): 세부 설계(엔진 묶음 시작 시점 — 40.2절 2·5: 편집 World에 형을 올리는 엔진 모듈과 그 Editor 모듈은 첫 레벨 열기 전에 시작한다. UE처럼 셸 시작 때 엔진 묶음을 시작하는 쪽과 그런 모듈만 앞 묶음으로 옮기는 쪽을 셸 시작 시간 측정으로 고른다, catalog 찾기 자리, 편집 World `WorldDesc::subsystems`), 공용 판정 함수, 기존 형 표시 | EditorBackend 시험(catalog 형이 편집 World에 생김·게임 전용은 생략·생략 이유), Tryout 회귀 |
| NP1 | native 부가 byte hook 표(STD220)와 구조 삭제 undo 스냅샷 | 시험 fixture 형으로 삭제 → undo 왕복이 부가 byte 그대로, 읽기 실패 `CorruptData` |
| NP2 | Tryout World 복제(`EncodeLevelForTryout`)의 부가 byte — 레벨 패키지가 같은 데이터를 bulk로 싣는다면(지형 TNR13) 그 길을 따르고 이 단계는 확인만 | Tryout 복제 왕복 |
| NP3 | Actor 복제·복사·붙여넣기 명령이 생길 때 같은 hook을 부른다 | 그 명령의 시험에 같이 |

순서: ES4b 뒤 WS1 → NP1 → NP2. NP3은 복제 명령 단계와 같이 간다. 지형 쪽이 먼저 필요하면(TN2f·TN6 착수) 그 단계를 앞으로 당긴다.

### 40.5 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-15 | 지형 TNR14·TNR15 접수: 사실, STD219·STD220, WS1·NP1–NP3 |
| 2 | 2026-12-15 | 지형 답: Terrain·TerrainEditor는 첫 레벨 열기 전 시작(40.2절 5), WS1 시작 묶음 선택 |
