# 레벨 패키지 — 6. World 몫

[목차](README.ko.md)

이 장은 World 세션(rocks-e8)이 채운다. 아래는 에셋 몫(1–5장)이 이 장에 기대는 항목이다.

| 항목 | 에셋 몫이 기대는 것 | 쓰는 곳 |
|---|---|---|
| Actor·Level의 Outer와 이름 | `<타입>_<n>` 이름·Level 아래 Outer(WorldEditing 4장), 본문 NodeTable의 Outer·이름 | 2.3절 |
| 표시 이름 `label` | 본문에 저장되는 영속 필드(정체성 아님) | 2.3절 |
| 저장 집합 함수 | 입력 (registry, Level, 구성 Editor·Cooked), 출력 노드 배열(노드 1 = Level, 결정적 순서 — 다른 프로세스·등록 순서에서도 같음). Transient 목록·프리팹 펼친 노드·파괴 요청된 객체 제외, Cooked면 EditorOnly 클래스 제외와 소유 배열 압축. 편입하지 않은 객체(쿠커 임시 Registry)에서도 돈다 | 2.3·3.2·4.1절 |
| 저장 안전 지점 | 대기 중인 파괴·미룬 편집 효과를 조회·정리하는 공개 API(지금 `FlushDestroys`는 private) | 3.2절 |
| 레벨 저장 검증 함수 | LevelScript LD5·LD6·LD17, Prefab D22 규칙을 (편집기 저장·쿠킹·cooked 로드) 구성별로 부르는 함수. EditorOnly 규칙(EditorOnly 아닌 Component가 EditorOnly 부모에 붙음, EditorOnly root, 소유 배열 밖 EditorOnly 강한 참조)도 여기서. 진단 이름은 AS 4.6절 — 아직 `AssetDiagnosticCode`에 없는 레벨 진단(`DuplicateLevelScript`·`LevelScriptNotInLevel`·`CrossLevelReference`·`PrefabPlacementReferenceOrphaned`)을 이때 등록 | 3.2·3.3·4.1절 |
| 부착 관계 | `attachParent` 저장·편입 재구성(29장) | 2.3절 |
| 편입 계약 | `AdoptLevel(root, levelInstanceGuid)`, 편집 World 편입의 게임 hook 없음(Prefab D18) API 모양, 편입 때 Level에 레벨 패키지 AssetId 기록(4.4절) | 3.2·3.3절 |
| 레벨 Transform | 레벨 인스턴스·스트리밍의 Level 변환(UE `AddToWorld` LevelTransform) — 1차 없음 확인 또는 시점 | 3.3절 |
| 생성 허가 | `BeginExternalCreation`의 모양·발급 조건·남은 허가 처리, 허가가 필요한 내부 경로 목록(Tryout 복제, ST4c 구조 복원, 붙여넣기·`ReissueEntityGuids`, 프리팹 spawn) | 3.5절 |
| `LevelAsset` lease의 자리 | Level NATIVE 칸에 둘지 `LoadedLevel`이 쥘지, `UnloadLevel`이 lease를 놓을 시점(Level 회수 뒤 — 회수 통지) | 3.3절 |
| 편입한 Level의 GC 클러스터 | 시점(엔진 런타임 13.3절), native Actor는 클러스터에 못 들어감(`ObjectRegistryClusters.cpp:792`) | 1.1·3.6절 |
| 복제 도메인 상수 | `World::DuplicatedEntityDomain = "Rocks.World.DuplicatedEntity.v1"` | 4.2절 |
| 프리팹 배치 참조 형식 | `placementNodeReferences`의 참조 주체를 노드 번호가 아닌 `WeakObjectRef`로(쿠킹이 노드를 뺀다) — Prefab과 함께 | 4.1절 |
| Sparks 클래스 Actor | 스크립트 host 등록·임시 Registry session(EI3와 함께) | 3.7절 |
| 편집 dirty | 편집 Transaction → `LevelAsset` 패키지 dirty(Strata ST9a) | 3.2절 |
