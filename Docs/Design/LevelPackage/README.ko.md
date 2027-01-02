# 레벨 패키지

기준일: 2027-01-02 · 개정 36(3.2절 — 다른 에셋에 저장하려고 여는 `OpenLevelDetached`, Hlod 3.6절) · 개정 35(2.4절 — 없는 대상을 Soft 의존으로 남김, AssetSystem 7.1절 33) · 개정 34(3.2절 `OpenLevelInstance`, Prefab PF9c1a) · 개정 33(7.2절 — 행의 앞 byte 사본 `head`, Terrain 16.3절) · 개정 32(7.4절 — 너겟이 적중해도 알리는 쿠킹 경고 `ReportCooked`, 엔진 런타임 46.6절) · 개정 31(7.4절 — 편집 행이 없는 노드를 쿠킹하는 쿠커 `CooksWithoutEditData`, 엔진 런타임 46.6절) · 개정 30(7.4절 — 굽는 레벨의 의존을 읽는 쿠커의 키 입력 `WriteEmbeddedLevelKey`, Terrain 6.8.2절) · 개정 29(7.4·7.5절 — 지형 쿠커는 이웃 행을 읽지 않고, 쿠커가 에디터 에셋을 여는 길을 적음, Terrain 9.7절) · 개정 28(6.3절 저장 알림 `OnLevelSaving` — SmartObject 모음, 06장 개정 14) · 개정 27(3.7절 — Sparks binder를 hook 표에서 `TypeRegistry`로 옮김, binder 인자를 없앰, 키 공급 이름 `ScriptClassCookSource`, cookKey가 한 번 바뀜. ScriptRuntime 54장) · 개정 26(3.3·6.6절 스트리밍 레벨의 조명 payload, Ignis IG13c) · 개정 25(2.2절 스트리밍 레벨의 조명 칸, Ignis IG13b) · 개정 24(3.3절 LP5b — `LevelLoader` 편입은 World Tick 안이면 엔진 단계 `LevelStreaming`에서, 엔진 런타임 ERD169) · 개정 23(2.4절 자기 에셋 대상은 의존 없음 — 저장·쿠킹 같은 `LevelReferenceRules(self)`, 로더 목록 밖 수에서 뺌, PF9b 시험에서 발견) · 개정 22(6.6절 LP-W10 레벨 Transform 확정 — Prefab 16.42.2절 PF9a, 06장 개정 13) · 개정 21(6.6절 `World::IsLevelPendingDestroy`·레벨 listener 정정 — Ignis IG1b, 06장 개정 12) · 개정 20(2.2·3.3·4.2·6.6절 레벨 조명 자료 `lightingData` — Ignis IG1b, 조명 자료 패키지 이름, Level 인스턴스 결과 자리, 로드·저장·복제 규칙) · 개정 19(3.7절 LP8b2 세부 — 실제 Sparks 클래스 끝단 시험) · 개정 18(4.2절 LZ5c2a2 — 복제 사본 본문의 에셋 문구 재발급, 결정적 id) · 개정 17(3.7절 Tryout 편입 Prepare·AdoptPrepared 나눔 — binder는 Prepare) · 개정 16(3.7절 LP8b를 LP8b1(Tryout 복사 binder 인자)·LP8b2(끝단)로 나눔) · 개정 15(WorldSettings WT2 — 새 레벨·저장 검증·편입 나눔) · 개정 14(3.7절 LP8b Tryout 복사 binder 경로 — Sparks와 맞춤) · 개정 13(3.7절 LP8a 세부 — 레벨 쪽 binder·키 공급) · 개정 12(3.7절 Sparks 클래스 — 프로그램 등록·binder·클래스 모듈 cookKey) · 개정 11(7.5절 TNR13c 행 너겟 세부) · 개정 10(7.6절 TNR13b3 로드 세부) · 개정 9(7.4절 TNR13b2 쿠커 세부) · 개정 8(7.6절 TNR13b1 hook 감지·로그 규칙) · 개정 7(7장 TNR13a 리뷰 반영) · 개정 6(7장 TNR13a 구현 끝) · 개정 5(7장 Actor·Component 데이터 — Terrain TNR13) · 상태: **설계 확정**(에셋 몫 1–5장 rocks-73, World 몫 6장 rocks-e8. 결정 LP-D1–LP-D16·LP-W1–LP-W15 권장안, 설계 교차 검증 반영).

Rocks Strata SP-AS2([8.5절](../RocksStrata/08-Prerequisites.ko.md))이고 [WorldEditing](../WorldEditing.ko.md) WE4다. 편집 World의 Level을 에셋 패키지로 저장하고, 편집기·게임이 그 패키지를 World로 다시 읽는 길을 정한다. UE의 맵 에셋(`.umap` — `UWorld`와 `PersistentLevel`)에 해당한다.

| 장 | 내용 | 담당 |
|---|---|---|
| [1. 범위·UE 대조](01-ScopeUe.ko.md) | 범위, 지금 막힌 이유, UE 5.8 구조 | 에셋 |
| [2. 패키지 형식](02-PackageFormat.ko.md) | `LevelAsset` 필드, 본문(graph v2), Soft 값의 Hard·EditorOnly·Soft 분류, 타입 지문, 상한 | 에셋 |
| [3. 저장·열기·로드](03-SaveLoad.ko.md) | 본문 API, 편집 저장·열기, 런타임 로드(`LevelLoader`), bulk 배치, `worldOnlyCreationKey`, native 파생 저장, Sparks 클래스 Actor | 에셋 |
| [4. 쿠킹·복제·참조 규칙](04-CookDuplicateReferences.ko.md) | 쿠킹 다시 인코딩, 복제의 Entity Guid 다시 매기기, World 객체 `SoftObjectRef` 금지, 다른 Level 값의 대상 레벨 테이블 | 에셋 |
| [5. 결정·단계](05-DecisionsStages.ko.md) | 결정 LP-D1–LP-D16, 단계 LP1–LP9(World 단계 LP1w–LP3w·LP7w 포함), 시험, 다른 문서 개정 | 에셋 |
| [6. World 몫](06-World.ko.md) | Outer·이름·label, 본문 노드·Level 소속·Strip, 안전 지점, 저장 검증, 편입 계약·편집 World 모드, 생성 허가·Actor 묶음 편입, lease 자리, GC 클러스터, Entity 다시 매기기, 결정 LP-W1–LP-W15 | World(rocks-e8) |
| [7. Actor·Component 데이터](07-ComponentData.ko.md) | `LevelAsset.componentData` 테이블(TNR13), native 편집 데이터 저장·열기, 쿠커·행 너겟, 런타임 hook, 결정 LP-D17–LP-D25 | 에셋 |

## 용어

| Rocks | UE 5.8 | 뜻 |
|---|---|---|
| 레벨 패키지 | 맵 패키지(`.umap`) | 대표 에셋이 `LevelAsset`인 `.rasset` 패키지 |
| `LevelAsset` | `UWorld`(에셋) | 레벨 패키지의 대표 에셋. 에셋 객체 Registry에 산다 |
| 레벨 본문 | `PersistentLevel`과 그 Actor export | `LevelAsset.body`의 graph v2 byte. Level·Actor·Component를 담는다 |
| `Level` | `ULevel` | World registry의 Level 객체(World 모듈) |
| `LevelLoader` | `UEngine::LoadMap`·`ULevelStreaming`의 로드 몫 | 레벨 패키지를 World로 읽어 편입하는 런타임 단계 |

## 다른 문서와의 관계

- World 쪽 계약(Entity ID, 편입, 필드 편집): [WorldEditing](../WorldEditing.ko.md), [엔진 런타임 29장](../EngineRuntime/29-LevelAdoption.ko.md).
- 패키지 형식·쿠킹: [에셋 시스템](../AssetSystem/README.ko.md) 5·6·10·11·20절.
- 선례: 프리팹 패키지가 원형 본문을 대표 에셋의 값으로 담는다([Prefab](../Prefab/04-StoragePropagationRuntime.ko.md) 3.6절). 레벨 패키지도 같은 방식이다(LP-D1).
- 레벨 저장 검증 규칙(LevelScript LD5·LD6·LD17, Prefab D22)은 각 문서가 정본이고, 이 문서는 그 검증을 부르는 지점만 정한다.
