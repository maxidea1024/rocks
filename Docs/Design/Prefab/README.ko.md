# prefab(원형 기반 재사용 객체 묶음) 설계

기준일: 2026-12-10, 개정 48(15.18절 PF6c1 구현 반영 — World staged 다시 매기기 본체 공유, override 진단 헤더 분리, `FinishPrefabArchetype`·`EncodePrefabNodes`·층 묶음 plan, 공급 Name pool). 개정 47(15.17절 PF6c 상세 교차검증 반영 — staged 다시 매기기로 15.6절 순서 복원, 추가 Object 선언 subobject 노드, crossReferences 쓰기 분류, 주소 모호성, GetPrefabArchetypeById). 개정 46(15.16절 PF6c 상세 — 층 묶음 plan, Commit 뒤 후위 다시 매기기, 입력 Name pool, frame 겹침 검사, 명시 노드 인코딩, PF6c1–3). 개정 45(15.15절 PF6b 구현 리뷰 반영 — 메모 어긋남 조용히 버림, 공급별 메모 대조, 성공 시 실패 로그 기록 지움). 개정 44(15.14절 PF6b 구현·리뷰 반영 — 키 메모 구성·의존 판정 자료·contentRevision 대조, 공급 실패 분류). 개정 43(15.13절 PF6b 상세 — 공급 `with`·두 단계 걷기·키 메모). 개정 42(15.12절 PF6a 구현 반영 — 헤더 구조, NestedInstance 쓰임 제한, 모양 검증 진단, 해시 API). 개정 41(15장 PF6 설계 교차검증 반영 — 펼치기 세 단계, Required 자리 행 거부, 걷기 메모, 키 메모). 개정 40(15장 PF6 중첩·variant 구현 명세 — 중첩은 배치 기록, 해석은 임시 Registry에서 펼쳐 다시 인코딩, 주소 Entity 접기). 개정 39(14.9절 PF5g2 리뷰 반영 — 복사도 편집 세션 입력을 거침, 실패한 복사의 진단 되돌림). 개정 38(14.9절 PF5g2 구현 반영 — 편집기 복사, Tryout 복제 전 sync, 편집 World hook 시험). 개정 37(14.9절 PF5g1 리뷰 반영 — 원형 못 읽는 까닭별 진단, apply 부분 변경 계약). 개정 36(14.9절 PF5g1 구현 반영 — 실제 시험 이름, 컨테이너 안 InstancedStruct 훑기, 끝 시험 장면). 개정 35(14.9절 PF5g 설계 교차검증 반영 — 값 복원 쓰기, (타입, 종류) 확장, 배치 Guid 도메인, 시험 보강). 개정 34(14.9절 PF5g 설계 — 레벨 복제 배치 다시 매기기 hook, 편집기 복사, Tryout 복제 전 sync, 편집 World 시험). 개정 33(14.8절 PF5f2 리뷰 반영 — LevelLoader 실패 로그). 개정 32(14.8절 PF5f2 세부 — 편집기 열기 고아 수, PrefabEditor 끝 시험). 개정 31(14.8절 PF5f1 리뷰 반영 — 객체 밖 필드 복원 쓰기, 복원 쓰기 검사로 저장 판정, 같은 Level에서만 풂). 개정 30(14.8절 PF5f1 World·LevelAssets 구현 반영 — `attachParent` 자리는 행이 아님). 개정 29(14.8절 PF5f1 구현 반영 — weak 전용 로드 복원 쓰기 `PathRestoreWeakReference`). 개정 28(14.8절 PF5f 설계 교차검증 반영). 개정 27(14.8절 PF5f 펼친 노드 참조 행 설계 — 대상 `SoftEntityId`, 3.6절 D22 문장·3.11절 고아 규칙 고침). 개정 26(14.7절 PF5e3 리뷰 반영). 개정 25(14.7절 PF5e3 세부). 개정 24(14.7절 PF5e2 리뷰 반영). 개정 23(14.7절 PF5e2 세부). 개정 22(14.7절 PF5e1 리뷰 반영). 개정 21(14.7절 PF5e1 구현 반영). 개정 20(14.7절 PF5e 설계 교차검증 반영). 개정 19(14.7절 PF5e 레벨 배치 기록 설계). 개정 18(14.6절 PF5d3 리뷰 반영 — 앵커 없이 뗀 root). 개정 17(14.6절 PF5d3 P4-D10 해제 세부). 개정 16(14.6절 PF5d2 리뷰 반영 — SetComponentAnchors). 개정 15(14.6절 PF5d2 배치 이동·PF5d1 리뷰 반영). 개정 14(14.6절 PF5d 앵커). 개정 13(14.5절 PF5c 추적 인스턴스 장부). 개정 12(14.4절 PF5b 생성 출처 InstanceAdded·Runtime). 개정 11(14.3절 PF4 시험 빈틈 끝 — 지운 노드를 가리키는 원형 값의 수집 판정). 개정 10(PF5 레벨 배치 구현 명세 — 14절: 단계 나누기·PF5a 생성 출처 보존). 개정 9(PF4 override 구현 명세 — 13절: `PrefabOverrideSet`·staged 부분 Record 적용·수집·되돌리기). 개정 8(PF3 구현 명세 — 12절: World 묶음 편입 `AdoptActors`·`spawnedActors`, `PrefabWorld`·`SpawnPrefab`·파생 Entity ID·구움 Transform, 편집 열기). 개정 7(PF2 구현 명세 — 11절: 공용 본문 모듈 `WorldBody`, `skippedFlags`, `PrefabAsset`·NodeGuid·revision·해석된 원형 캐시, native 파생 노드는 저장). 개정 6(2026-11-28, PF0 — 교차검증 2차 반영: subobject 생성 규칙을 ObjectRuntime으로, prefab을 World 위 별도 모듈로, ERD37 root 이전을 PF1로, PF1 결정 — 3.2·3.3·3.5·3.6·3.8·3.11·5절, 다른 문서 반영 — 7절, UE 미확인 사실 확정 — 2.9·8절, 9절). 개정 5(2026-11-20, 결정 D22 추가 — 레벨 저장 참조가 펼친 노드를 가리킬 때, [레벨 스크립트](../LevelScript.ko.md) LD17 — 3.6·3.11·4절, LevelScript 비범위 — 1.3절, 9절). 개정 4(2026-11-19)는 결정 D1–D21 확정(4절)과 편집 위치 규칙 반영(9절)이다. 개정 1은 사용자 지시("설계문서만 작성해놔")로 쓴 첫 초안이고, 개정 2는 교차검증 1차(치명 1·중요 14·사소 13·추가 2) 결과를 반영했다(9절). 2026-11-28 사용자 결정으로 PF0–PF1을 착수한다(선행 B9·A1–A6은 끝났다 — 5.1절).

근거: [엔진 구현 계획](../EngineImplementationPlan.ko.md)(이하 EIP) 5.3절(클래스 기본값·서브오브젝트·공통 instancing)·20.3절(프리팹·중첩·변형·인스턴스 오버라이드)·20.5절(프리팹 식별자), [런타임 클래스 메타데이터](../RuntimeClassMetadata.ko.md)(이하 RCM) '클래스 기본값 결정', [리플렉션 B9](../ReflectionExtensions.ko.md)(이하 RX), [리플렉션·빌드 보강](../ReflectionFoundations.ko.md)(이하 RF), [객체·그래프 보강](../ObjectFoundations.ko.md)(이하 OF), [에셋 시스템](../AssetSystem/README.ko.md)(이하 AS), [엔진 런타임](../EngineRuntime/README.ko.md)(이하 ER), [GC 대규모 처리](../GarbageCollectionScale.ko.md)(이하 GCS — 13절 Level 클러스터, GC-S7 병합), [Sparks 언어](../SparksLanguage/README.ko.md)(이하 SL), 현재 코드(`Core/Source/Runtime/ObjectRuntime`·`ObjectSerialization`, `Engine/Source/Runtime/World`). UE 대조는 UE 5.8(5.8.4, `Engine/Build/Build.version` 5.8.4) 원본을 파일:행으로 확인했다(2절). 레거시·deprecated 코드는 대조에서 뺐다(2.0절).

원칙(RF·OF와 같다): 실패 원자성(spawn은 전부 공개 또는 전부 rollback, 공개 뒤 실패는 정상 파괴 경로), 결정성(같은 원형·override·spawn 인자 → 같은 객체 그래프와 같은 파생 ID), 모든 길이·개수·깊이에 이름 붙은 한도, 하위호환 없음. 구조는 UE 5.8을 따르고 이름은 Rocks식 서술형으로 짓는다. UE 이름은 6절 대응표에만 둔다(업계 공용어 prefab·archetype·variant는 그대로 쓴다). 좌표·단위·Transform은 UE 5.8과 같다(3.10절). 객체 규모는 엔진이 감당한다 — 1M+ 객체를 기준으로 하며 "객체 수를 줄이라"는 처방을 1차 해법으로 두지 않는다(3.9절).

약어:

- UE: `CUO/` = Engine/Source/Runtime/CoreUObject/, `ENG/` = Engine/Source/Runtime/Engine/, `ED/` = Engine/Source/Editor/, `CORE/` = Engine/Source/Runtime/Core/.
- Rocks: `OR` = Core/Source/Runtime/ObjectRuntime/Public/Object, `WD` = Engine/Source/Runtime/World/Public/World.

## 장 목차

- [목적·범위·비범위](01-Scope.ko.md) — 1절
- [UE 5.8 조사](02-UeResearch.ko.md) — 2절
- [원형·인스턴스 생성·ID·override](03-ArchetypeSpawnOverride.ko.md) — 3.1–3.5절
- [저장·전파·중첩·실행 비용·Transform·오류·스레드](04-StoragePropagationRuntime.ko.md) — 3.6–3.13절
- [결정·선행 조건·단계·시험](05-DecisionsStages.ko.md) — 4–5절
- [UE 대응표·다른 문서와 맞출 점·미확인·개정 기록](06-MappingAlignmentRevisions.ko.md) — 6–9절
- [PF1 클래스 원형 구현 명세](07-Pf1ClassSubobjects.ko.md) — 10절
- [PF2 원형 데이터 형식 구현 명세](08-Pf2ArchetypeData.ko.md) — 11절
- [PF3 실행 중 생성 구현 명세](09-Pf3Spawn.ko.md) — 12절
- [PF4 override 구현 명세](10-Pf4Override.ko.md) — 13절
- [PF5 레벨 배치 구현 명세](11-Pf5Placement.ko.md) — 14절
- [PF6 중첩·variant 구현 명세](12-Pf6NestingVariant.ko.md) — 15절
