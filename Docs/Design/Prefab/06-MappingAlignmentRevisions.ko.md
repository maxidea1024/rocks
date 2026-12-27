# prefab 설계 — UE 대응표·다른 문서와 맞출 점·미확인·개정 기록

[목차](README.ko.md)

## 6. UE 대응표

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| CDO(`RF_ClassDefaultObject`) | 클래스 기본값 레코드(ClassDefaults) | 객체 아님(RCM) |
| archetype(`GetArchetype`) | 해석된 원형 `PrefabArchetype`의 노드 실효 Record | 데이터(3.1절) |
| `FStaticConstructObjectParameters::Template` | spawn의 원형 Record 적용(3.3절 5항) | |
| `FObjectInstancingGraph` | graph v2 노드 번호 재연결 + 그래프 사이 참조 표 + `PrefabInstanceMap` | |
| `StaticDuplicateObject`·`FDuplicateDataWriter` | graph v2 전부 저장 + 제외 정책(RX 9.1절) | spawn 복원이 같은 제외 정책을 쓴다 |
| `CreateDefaultSubobject`(생성자, 이름) | 선언형 subobject 표(`ROCKS_PROPERTY(Subobject)`, SubobjectGuid = 소유 필드 FieldId), ObjectRuntime instancing이 생성 | 생성자는 객체를 만들지 않는다 |
| `SetDefaultSubobjectClass` | 파생 클래스의 subobject 타입 교체(base 타입의 파생만) — `ROCKS_CLASS(SubobjectClass(필드 = "형"))`, PF1f(16.40절) | |
| `DoNotCreateDefaultSubobject` | (1차 없음 — `enabled` 덮기) | |
| `USimpleConstructionScript`·`USCS_Node` | subobject 표(C++ 지정자·Sparks `let`) + prefab 노드 표 | Blueprint는 도입하지 않음(EIP 20.4절) |
| `USCS_Node::VariableGuid` | SubobjectGuid·NodeGuid | |
| `UInheritableComponentHandler`·`FComponentKey` | 파생 클래스 subobject 기본값 덮기(SubobjectGuid 키), prefab variant | |
| `EComponentCreationMethod` | 객체 생성 출처(ClassSubobject·PrefabNode·InstanceAdded·Runtime) | |
| `FindFirstFreeName` | (D14 (b)일 때) 노드 이름 기반 빈 이름 찾기 | 1차는 Actor 이름 없음 |
| `FBlueprintCookedComponentInstancingData` | cooked 평탄화 원형(3.6절, D8) | |
| BP 클래스 실행 중 spawn | `SpawnPrefab`(Prefab 모듈, 추적하지 않음) | |
| `SerializeTaggedProperties`의 archetype 대비 차이 | 원형 대비 차이(A5 writer, 기준 = 원형 사슬) | |
| TMap key 단위 차이("Removed") | Map·Set key 단위 override | |
| `FOverriddenPropertySet`·`EOverriddenPropertyOperation` | `PrefabOverrideSet`(값·key 추가·제거·노드 추가·삭제) | Rocks는 런타임에도 쓴다 |
| `FOverridableManager` | 명시 override 집합(RCM 62행) | |
| `FPropertyNode::PropagatePropertyChange` | 제자리 갱신 전파(3.7절) | |
| `FBlueprintCompileReinstancer` 차이 재적용 | 재생성 전파(3.7절) | |
| `ALevelInstance`·`ILevelInstanceInterface` | prefab 배치: `PrefabPlacement` + 추적 인스턴스 장부·앵커(D3). 레벨 인스턴스(LevelStreaming 동작): `LevelInstanceActor`(PF9b, 16.42.3절) | prefab은 Actor가 아니라 기록 |
| `ULevelStreamingLevelInstance` | `LevelLoader::RequestLevel`(`levelInstanceGuid`·`levelTransform`)로 읽은 별도 Level(PF9b) | 스트리밍 객체 없이 로더 요청 |
| `ULevelInstanceSubsystem` | `LevelInstanceSubsystem`(PF9b — 로드·내리기·고리 검사·조회) | World subsystem |
| `FLevelUtils::ApplyLevelTransform`·`ULevel::ApplyWorldOffset`(레벨 Transform) | `LevelAdoptOptions::levelTransform`·`ApplyLevelTransformTo`·`World::GetLevelTransform`(PF9a T1·T1a·T2), 저장 역변환 `LevelTransformSaveSwap`(T5) | 성분 규칙은 UE `_Direct` 경로와 같다 |
| `FWorldDelegates::PostApplyLevelTransform` | 레벨 listener `Adopted` + `GetLevelTransform`(T7) | 미리 계산한 레벨 공간 자료의 소유자가 옮기거나 거부 |
| `ELevelInstanceRuntimeBehavior::Partitioned` | (PF9d — 쿡 때 레벨에 굽기, D9 (b), CR22 대기) | 1차는 로드 때 spawn(D9 (a)) |
| `ELevelInstanceRuntimeBehavior::LevelStreaming` | (후속 PF9) | |
| `FLevelInstanceID`·`FActorContainerID` | `PrefabInstanceGuid` + 중첩 경로 | |
| `FActorInstanceGuid`(Combine) | 파생 Entity ID(`DeriveGuid`) | |
| `ULevelInstancePropertyOverrideAsset` | `PrefabPlacement.overrides` | Rocks는 런타임 데이터 |
| `ULevelInstanceSubsystem::CheckForLoop`·`FLevelInstanceActorDesc::ValidateCircularReference` | `PrefabCycle` 검사(3.8절) | 저장·로드·쿡 모두 |
| `APackedLevelActor`·`FPackedLevelActorBuilder` | `LevelMeshBatchActor`·`SaveLevelMeshBatch`(PF9c, [16.43절](35-Pf9cMeshBatch.ko.md)) | 결과는 Blueprint가 아니라 prefab |
| `FISMComponentDescriptor`·`FISMComponentBatcher` | 컴포넌트 전체 값 record 비교(16.43.3절) | UE는 고른 필드만 비교 |
| `ULevel::CreateCluster`·`ULevelActorContainer` | Level 클러스터(GCS 13.3절) | Rocks는 spawn Commit에서도 가입 |
| Unity PropertyModification | 값 override 항목 | 경로는 문자열이 아니라 필드 ID Guid |
| Unity Added/Removed Components·GameObjects | 노드 추가·삭제 | |
| Unity Prefab Variant | variant(`base`) | |

## 7. 다른 문서와 맞출 점

PF0(2026-11-28)에서 아래 행을 각 문서에 반영했다. 행 번호는 반영 당시다. "PF 단계"는 문서에 자리만 적고 해당 단계 구현 때 본문을 고칠 곳이다.

| 문서·위치 | 이 문서 | 반영 |
|---|---|---|
| RCM 43·73·274행 | default subobject는 선언형 표를 ObjectRuntime instancing이 만든다(3.2절, PF1) | 반영 — "prefab과 함께"를 PF1로 |
| RCM 58행(만드는 법 C++) | 선언 subobject 사이 참조는 레코드에서 null, 표가 정한 대상을 instancing이 써 넣는다 | 반영 — 레코드 밖 규칙, 같음 판정은 노드별 기준 제공자 |
| RCM 59행(생성자 결정성 계약) | 생성자는 하위 객체를 만들지 않는다, `InitSubobjectDefaults`도 같은 계약 | 반영 |
| RCM 68행(참조 기본값) | 표가 정한 자기 subobject 참조는 World 객체 참조가 아님 | 반영 |
| RCM 72행(기준의 일반화) | 첫 몫은 PF1 노드별 기준, 원형 기준·`PlanRevert` 인자는 PF4 | 반영 |
| RCM A5c 명세(Summary `ClassDefaults`) | prefab 패키지는 본문 타입·subobject 기본값 레코드 지문 행을 더하고 저장 hook이 내준다 | 반영(PF2에서 구현) |
| OF 5.1절 | graph v2 형식 3: NodeTable 노드 종류 칸 "선언 subobject", A1 Exports 같은 칸, 노드별 기준 | 반영 — 5.1절 머리에 예정 개정(PF1에서 본문 개정) |
| OF 5.6절 | `MaxPrefabNodes` = 4096, 인스턴스·cooked는 부분 그래프 여러 개 | 레벨 패키지 단계에서 함께 재검토(변경 없음) |
| `OR/PropertyPath.h:375` | 통째 쓰기는 지금 `Unsupported(AggregateValue)` → PF4는 경로 통째 쓰기 대신 staged 부분 Record 적용 `ApplyPartialRecord`(10장 13.2절 P4-D3) | PF4 |
| RX 9.1절 | decode 정책 `skippedFlags`(PF2) | 반영 |
| RX 9.2절·20절 | Transient·Within 템플릿 예외는 생기지 않는다 | 반영 — 열린 문제 닫음 |
| RX 20절(key·원소 단위 차이) | prefab에서 Map·Set은 key 단위, 정적 배열은 통째(D5) | 반영 — prefab 몫 닫음, A5 몫은 남음 |
| RX 19절 소비자 표 | prefab 행(정규화·`ApplyPathWire`·`skippedFlags`) | 반영 |
| ER 4.2절(04-ObjectSystem 22행) | 부착 계층은 `attachParent`로 영속 | 반영(낡은 문구 정정) |
| ER 4.6절(Level·Actor 행) | Component Outer = Actor·선언 subobject·SpawnActor 한 트랜잭션(PF1), `spawnedActors`(PF3), `PrefabPlacement`·`placementNodeReferences`(PF5), Actor Entity Guid(PF7), 생성 출처 slot 표지 | 반영 — "prefab이 더할 것" 항목(PF 단계마다 본문 개정) |
| ER 7.3절 | 영속 상태 = 상대 Transform + `attachParent`, 앵커 부모 행렬(D10) | 반영(낡은 문구 정정, 앵커는 PF5) |
| ER 17.8·24.2.5절, ERD37 | 엔진 Actor root를 선언 subobject `Root`로 이전(PF1) | 반영 |
| ER 7.2·7.3절 | 편집 World는 게임 hook 없음(D18) | PF5 |
| ER 4.6절(ReadOnly) | override 적용은 staged 쓰기, 편집기 기록·제자리 전파는 CU5 | 모순 없음 — PF7 선행으로 기록 |
| `WD/Actor.h:26-46` | 예시의 `OnAwake` 생성은 Runtime 출처 | PF1에서 예시 갱신 |
| EIP 5.3절(525행) | 원형 본문은 보존, spawn이 복제 제외 정책, EditorOnly는 쿡에서 제외 | 반영 |
| EIP 20.3절(1820-1835행) | `SpawnPrefab(World&, AssetLease, SpawnPrefabParams)` 하나, SoftEntityId 시점(D12), ElementGuid 없음(D4), 순환 검사 넓힘, 파생 ID | 반영 — 20.3절 끝 정합 문단 |
| EIP 20.5절(1855행) | 주소 마지막 칸 = PropertyPath(필드 ID + key), 노드 ID 파생 | 반영 |
| EIP 2175행(바인딩) | 완전한 `PrefabNodeAddress` | 이미 일치 |
| SL 15절 | ElementGuid 없음(D4) | 이미 반영(SL 15-SaveAndData 37행) |
| AS 6.3절 | prefab 패키지는 일반 에셋 패키지, 본문 Soft·기준·중첩을 Hard로 | 반영 |
| AS 11절 | AssetManager Discard 완료 통지(지금 `OnReady`만) | 반영 — 자리(PF2에서 구현) |
| GCS 13.3절 | World 클러스터는 Level, spawn Commit 전 가입 | 이미 일치(GC-S7 병합) |
| CoreObjectInputDetailedPlan 606·735행 | SubobjectGuid = PF1 | 반영 |
| `StableIdManifest.cs`(MetaCompiler) | C++ 이름 키에 `subobject` kind | PF1 |

## 8. 확인하지 못한 UE 사실

2026-11-28에 1–3을 UE 5.8 원본으로 확정해 2절에 옮겼다(1 → 2.7절 `Enable` 진입점 없음, 2 → 2.5절 쿡 때 적용 경로, 3 → 2.9절 `bCanBeInCluster` 기본값 false).

1. Unity 내부 동작 — 소스가 없어 공개 직렬화 필드 이름만 근거로 썼다.

## 9. 개정 기록

- 개정 1(2026-11-17): 첫 초안.
- 개정 2(2026-11-17): 교차검증 1차 반영.
  - 치명 C1: 선언형 subobject(3.2절, D13), RCM 개정을 D1 (a) 선행으로.
  - 중요 I1: Outer·이름 규칙(3.3절 4항, D14). I2: `spawnedActors`(D15). I3: key 추출(D16). I4: `ApplyPathWire`. I5: 그래프 사이 참조(D17). I6: cooked 부분 그래프(D8). I7: 캐시는 lease 없음, 장부(D21). I8: 두 revision. I9: 앵커(D10). I10: 생성 출처·편집 World hook(D18). I11: 부분 Record 마이그레이션(D19). I12: 해석 입력 복사. I13: UE Partitioned 대응 정정(2.5절, D9). I14: SoftEntityId 차이(7절).
  - 사소 S1–S13: 2.2·2.4·2.5·2.9절 정정, DuplicateTransient 보존(D20), D10 사용성 비용, 점진 한도·override 추가 중첩의 순환 검사, 정본 하나, `DeriveGuid` 형식, Unpack 선행·Make variant 이동 의미, `transformSpace` 삭제.
  - 추가: 부착 부모 있는 spawn 합성, 장부 지연 생성.
  - UE 이름 짓기 근거는 리뷰가 든 `MakeUniqueObjectName`이 아니라 `FindFirstFreeName`(ActorConstruction.cpp:1126)으로 확인해 적었다.
- 개정 3(2026-11-17): 사용자 결정 — D1–D21 모두 추천안으로 확정(4절 머리).
- 개정 4(2026-11-19): [UI 툴킷](../UiToolkit/README.ko.md) 7.3절 (a) 편집 위치(`EditScope`) 규칙 반영 — 3.7절 Apply to source와 3.13절 Make variant는 `"Instance"` 필드 override를 옮기지 않는다, 3.11절에 편집 위치 위반 원인과 `PrefabEditScopeViolation`을 더했다. 편집 문맥은 저장 위치로 정한다(`PrefabAsset` = 원형, `PrefabPlacement` = 배치 인스턴스).
- 개정 5(2026-11-20): [레벨 스크립트](../LevelScript/README.ko.md) 확정에 맞춰 D22(레벨에 저장하는 참조가 펼친 노드를 가리킬 때 — LD17)를 더하고 3.6절에 배치 노드 참조 표, 3.11절에 `PrefabPlacementReferenceOrphaned`와 `PrefabUnsaveableNode`의 LevelScript 원인, 1.3절에 LevelScript 비범위(prefab·Level Instance 불가, Level Instance 도입 때 재검토), 7절 Level 행을 고쳤다.
- 개정 40(2026-12-10): PF6 구현 명세(15절 — 12-Pf6NestingVariant). 3.1·3.4·3.6·3.8·3.10절과 달라진 점은 15.10절(중첩 = 배치 기록, 주소 접기, 본문 행, 합성 앵커, 추가 중첩은 원형 저장물만, 분할은 PF8).
- 개정 42(2026-12-10): PF6a 구현 반영(15.12절 — 헤더 구조, NestedInstance 추가 노드는 값·key·Object 부모 대상이 아님, `ValidatePrefabComposition` 진단, `HashPrefabOverrideSet`·`PrefabCompositionView` 해시 API).
- 개정 50(2026-12-10): PF6c2 상세(15.20절 — PF6c2a 펼치기 뼈대·PF6c2b 추가 중첩 층·참조 행, `PrefabArchetypeLayer` asset = 펼친 prefab·path = 진단 노드 층 경로, `OverrideApply::IssueNodes`·`AddedSubobjects`, Finish 같은 경로 행 해시 검사, 임시 Registry 문맥 `PrefabExpandContextHigh`).
- 개정 51(2026-12-10): PF6c2a 구현 반영(15.20절 — 집합 없는 spawn root Entity와 spawn 지우기 대응을 원형 `NodeEntity`로, 시험 목록).
- 개정 60(2026-12-10): PF6d1 리뷰 반영(15.27절 — 복제 걷기 일 수 상한·Warning 한 번, 기준·중첩 가지 조회 오류 건너뜀, 걷기 한도·추가 노드 겹침 시험, 명시 override 남은 범위).
- 개정 61(2026-12-10): PF6d2 구현 반영(15.27절 — World `ComponentAnchorFrame`·`rootFrames`·앵커 지우기 한 곳, 중첩 경로 frame 추적 spawn·구움, 편집 열기 경로 transform 거부 유지, 뗀 중첩 Actor 시험을 PF6d3으로).
- 개정 62(2026-12-11): PF6d2 리뷰 반영(15.27절 — frame 판 `SetComponentAnchor`의 실패 검사를 frame 변경 전에, shear 아래 성분 값 정책 주석, frame 되돌리기·slot 재사용·묶음 spawn root frame 시험).
- 개정 63(2026-12-11): PF6d3 상세·구현(15.27절 — 명시 override 열쇠 `PrefabNodeRef`(주소 Entity), 진단 `PrefabOverrideIssue::path`, 중첩 왕복·사본별 명시·뗀 중첩 root·주소 검사 시험, subsystem 중첩 배치 시험은 PF8로).
- 개정 64(2026-12-11): PF6d3 리뷰 반영(15.27절 — 고아 진단 `PrefabIssueNoPath`, 경로 frame 공용 함수 `MakePrefabPathAnchorFrame`·편집기 떼기 절차, 수집 frame 불일치 Warning, EditScope 주소 계약, 레벨 인스턴스 도메인 합성 시험).
- 개정 65(2026-12-11): PF6e 상세(15.29절 — 새 장 파일 13-Pf6eEditor: 저장 입력 `PrefabSaveInput`(추적 인스턴스 id), 중첩 대상 표·참조 행 판정, 가상 뿌리 걷기, shear 검사, Hard 의존, revision v2, variant 편집 원형 Entity frame, 열기 `OpenPrefabAssetForEditing`·행 채우기 공용, 추가 중첩 층 인스턴스(PF6e3 개요)).
- 개정 66(2026-12-11): PF6e 상세 교차검증 반영(15.29절 — 머리 걷기 `CheckPrefabResolveChain`, Required 표 대상은 hook `Reject`, 중첩 대상 표는 수집 주소 번호 대응에서, variant 편집은 평범한 추적 spawn, 열기 강한 행 staged 쓰기, shear는 편입 구움 공용 함수, 다시 열기는 Settle 뒤, 시험 보강).
- 개정 67(2026-12-11): PF6e1a 구현(15.29.7절 — `PrefabSaveInput`·중첩 수집 저장, `CheckPrefabResolveChain`(뿌리 머리 값), `ValidatePrefabComposition` view 판, 구성 대상 Hard 의존, revision v2·복제 hook v2, 편집 놓기 가드, 시험 일곱).
- 개정 69(2026-12-11): PF6e1b 구현(15.29.9절 — `PrefabNestedTargets`·`crossReferences` 행, hook 거부 까닭과 사후 판정 순서, 다시 열 때의 Entity 집합, 추가 Actor root까지 보는 shear 검사, 복제 hook `TrustSoftEntities`, 시험 넷).
- 개정 68(2026-12-11): PF6e1a 리뷰 반영(15.29.8절 — 뿌리를 지나는 순환만 InvalidArgument, 중첩별 수집 진단 로그, 무로그 실패 둘에 로그, 칸 쓰기 실패 시 bulk 떼기, 놓기 가드·다시 저장·깊이 경계·입력 모양 시험).
- 개정 70(2026-12-11): PF6e2 상세(15.29.10절 — 행 쓰기 공용 부품 `RowWriter`, `PrefabPlaceReferences`, weak 행은 편입 전, `OpenPrefabAssetForEditing` 순서·실패 정리, variant 열기·저장, 세션 `SaveInput`, PF6e2a·b).
- 개정 71(2026-12-11): PF6e1b 리뷰 반영(15.29.11절 — 본문 root가 중첩 노드면 `PrefabUnsaveableNode`, 추가 Actor 선언 subobject를 표에, Map·Set 거부 갈래 문서, `BakeAnchoredRelative` 주석, Entity 다시 매기기 계약, 시험 셋).
- 개정 72(2026-12-11): PF6e2a 구현(15.29.12절 — `RowWriter::Prepare(rows)`·행마다 referrer, `SpawnChunk` references·`CheckPlaceRows`·`PlaceRowIssues`, weak는 `ObjectAccessScope` 안 편입 전, `FindPrefabNode` 추가 Actor 선언 subobject, `PrefabEditOpenAccess`·`Nested()`, 열기 실패 정리, 시험 다섯).
- 개정 73(2026-12-11): PF6e2a 리뷰 반영·PF6e2b 구현(15.29.13절 — 열기 첫머리 편집 World·Editor 구성 검사, `FindPrefabNode`가 살아 있지 않은 추가 노드를 건너뜀·`EffectiveToolName`, 놓기 행 실패·열기 중간 실패·비편집 World 시험, variant 열기(`PrefabVariantEditGuid`·`clearUnmatchedEntities`)·저장(`CaptureVariant`)·세션 `Variant()`·`Base()`·`SaveInput`, variant 시험 다섯).
- 개정 74(2026-12-11): PF6e2b 리뷰 반영(15.29.14절 — `clearUnmatchedEntities`가 추가 Actor·기준 중첩을 가리키는 값을 지우지 않는 시험, 지운 기준 노드 진단 단언·다시 저장, 빈 variant 왕복, 옮긴 variant 인스턴스 Warning, 열기 빈 overrides 판정 `IsEmptyPrefabOverrideSet`).
- 개정 75(2026-12-11): PF6e3 상세(15.29.15절 — 추가 중첩은 편집기가 만든 층 원형 `MakePrefabLayeredArchetype`(뼈대 가상 variant 펼침, 기준 (Asset, 키)로 다시 붙임)을 평범한 추적 spawn, `BuildOverridePlan` 원형 안 층, 수집 `spawned`, 추적 항목 소비자 표, PF6e3a·b).
- 개정 76(2026-12-11): PF6e3 상세 교차검증 반영(15.29.16절 — 펼치기 순서 정정, `SpawnPrefabPlacement` 층 원형(Editor 추적), 레벨 저장 NestedInstance 거부, 인스턴스 원형은 `record->archetype`·캐시 Insert·lease 거부, 진단 귀속, PF6e3b 전제, 세션 밖 인스턴스 Warning, 시험 보강).
- 개정 77(2026-12-11): PF6e3a 구현(15.29.17절 — 층 원형 공용 부품은 런타임 `MakePlacementLayeredArchetype`, 목록 대조 `MatchPrefabLayeredNested`, 층 깊이 먼저 검사, lease 거부는 캐시 Insert 거부로 구조상 보장, `PlacePrefabArchetype` 층 원형 거부, 시험 이름).
- 개정 78(2026-12-11): PF6e3b 상세(15.29.18절 — 세션 인스턴스 다시 spawn `RespawnPrefabEditInstance`(층 원형 미리 만들기·실패 되돌리기), `AddPrefabAddedNested`·`RemovePrefabAddedNested`(빼기는 다음 원형으로 수집), 본문 행 다시 잇기). 15.29.15절부터 [14-Pf6e3AddedNested](14-Pf6e3AddedNested.ko.md)로 나눔.
- 개정 79(2026-12-11): PF6e3a 리뷰 반영(15.29.19절 — World `LevelPlacementSyncPurpose`·`SyncLevelPlacements(level, purpose)`로 Tryout 복제 전 sync는 추가 중첩을 받음, variant 열기 층 실패를 variant 귀속, 층 원형 주소 표 길이, 상주 lease + 추가 중첩 `Unsupported`, 14.7절 API 표기).
- 개정 80(2026-12-11): PF6e3b 교차검증 반영(15.29.20절 — 필수 둘: 되돌린 뒤 행 다시 잇기, 저장 부품 대신 Admit hook 전용 행 훑기 / 권장 일곱: 층 재료(`LayeredBase`·`PrefabLayeredNested::archetype`)로 정확한 대응·기준 갈아타지 않음, 수집 `removed`로 파괴 없는 빼기, 행 모으기는 파괴 전, 세션 추가 Actor Entity Warning·`Forget`, variant `clearUnmatchedEntities`·`SpawnPrefabArchetype` 직접, Settle 실패 lost 처리, 상태 불변 범위·`current` / 사소 다섯).
- 개정 81(2026-12-11): PF6e3b 구현(15.29.21절 — 입력 `set`, S 잡기를 행 훑기보다 먼저, 행 훑기 `writeNodeTable`, weak 행 `PathRestoreWeakReference`, 오류 대응, 시험 장면 공유 헤더, 시험 11개).
- 개정 82(2026-12-11): PF6e3b 리뷰 반영(15.29.22절 — 훑을 본문은 Level에서 모음, 진단은 끝에 한 번, 세션이 G 층에 더한 객체 진단, state 파괴 전 검사, 번호 없는 인스턴스 대상 Warning, 수집 `removed` 겹침 계약).
- 개정 83(2026-12-11): PF7 상세(16장 — [15-Pf7Propagation](15-Pf7Propagation.ko.md): UE 5.8 Level Instance 커밋 = 모든 World 강제 다시 로드 대조, 재생성 기본·제자리 최적화, 고아 보존(`unapplied`·수집 옮기기·`RevertPrefabCarriedEntry`), `RebasePrefabInstance`·`RebasePrefabEditInstance`·`RebasePrefabWorldInstances`, Apply·Make variant·Unpack 방향, 클래스 migrate 칸 PF7g0, 복제 NodeGuid PF7f).
- 개정 84(2026-12-11): PF7 상세 교차검증 반영(16.9절 — 필수 다섯: 옮긴 항목 번호 다시 매기기, 편집 범위 검사 뒤 합침, 버전 충돌 옮긴 항목 버림, spawn 실패 배치 보존 PF7a0, 층 키 비교 / 권장 일곱 / 사소 다섯).
- 개정 85(2026-12-11): PF7a0 구현(16.10절 — spawn 실패 배치 보관·저장 sync가 원래 byte 그대로 냄·다시 시도 `RetryFailedPrefabPlacements`, 편집기 열기는 배치 실패만으로 읽기 전용 아님(고아와 함께면 읽기 전용), World 배치 hook 계약 보강).
- 개정 86(2026-12-11): PF7a0 리뷰 반영(16.11절 — 보관이 늘 upper bound에 넣어 같은·빈 Guid 원소가 합쳐지지 않음, 보관 실패는 hook 오류로, sync 묶인 hook 통째 실패면 World가 Save sync를 `DependencyFailed`로 거부·열기 읽기 전용(`GetUnkeptLevelPlacements`), 다시 시도 중 보관 변경 Fatal·파괴 대기 Level Destroyed, 빈 원소 결정, 다시 시도 한계·버리기 계획 기록).
- 개정 87(2026-12-11): PF7a1 구현 전 확인(16.12절 — 참조 wire는 U32라 스키마 걷기 부품 `RewriteUnitReferences`·`RewriteRecordReferences`를 Core에 신설, 옮긴 원형 주소의 단위 타입은 `typeVersions` 행에서 `path[0]` 필드로 찾음, 모르는 멤버·다시 쓰기 실패면 옮긴 항목을 Error·검토 진단과 함께 버림, PF7a1a·PF7a1b).
- 개정 88(2026-12-11): PF7a1a 구현(16.13절 — Core 참조 번호 다시 쓰기 `RewriteRecordReferences`·`RewriteUnitReferences`와 시험 다섯, `PrefabOverrideEntryRef`·추적 항목 `unapplied`를 적용 부품이 거부 코드로 채움, fixture `WeakNestHolder`·지문 골든 두 줄, 16.6절 표의 삭제 고아 정정).
- 개정 89(2026-12-11): PF7a1a 리뷰 반영(16.14절 — 노드를 만든 추가 항목의 Record 실패는 `unapplied`에 넣지 않고 실패 멤버는 잃음(결정), 다시 쓰기는 걷기 성공 뒤 한 번에 써 오류면 버퍼 그대로, `versionMismatches`를 수집 버림 조건에, Map 키 wire 대조·InstancedStruct 클래스 머리 `CorruptData`, key 항목 값은 참조 없음 확인, Core·Prefab 시험 보강).
- 개정 92(2026-12-11): PF7a1b 구현(16.16절 — 수집 옮기기 부품 `PrefabOverrideCarry`, `PrefabCollectInput::carried`, `CapturePrefabPlacement` 연결, `PrefabWorld::ForgetUnappliedEntry`·`RevertPrefabCarriedEntry`, 시험 17개, 번호 표 시험의 NodeGuid 고정).
- 개정 93(2026-12-11): PF7a1b 리뷰 반영(16.17절 — Core `ScanWireNumbers`로 스키마로 풀 수 없는 옮긴 항목(사라진 필드·형식 불일치·등록 해제 타입·옛 버전)을 wire로 판정해 바뀔 번호가 없으면 byte 그대로 옮김, 규칙 1 넓힘 제거로 되돌린 값이 되살아나지 않음, payload 참조 대상 옛 원형 주소 보존, 버린 추가 노드 항목 조용히 뺌, `PrefabOverrideBodyEntry` 주석, 후보 여럿 충돌·쓰이지 않는 주소·버전 판정 한계는 결정으로 기록, 시험 여섯).
- 개정 94(2026-12-11): PF7a2 구현 전 확인(16.18절 — PF7a2a(공용 다시 spawn 부품·`ResolvePrefabPlacement`·`RebasePrefabInstance`·층 빼기 옮기기)와 PF7a2b(세션·World 일괄·레벨 인스턴스 되돌리기) 나누기, 모듈 경계로 해석 길을 Prefab 공개 함수로, 층 원형 전에 키만 비교, `PrefabCollectCarried::removedLayers`, 시험 배치).
- 개정 95(2026-12-11): PF7a2a 구현(16.19절 — Prefab `ResolvePrefabPlacement`, PrefabEditor Private `PrefabInstanceRespawn`(PF6e3b 다시 spawn 몸통을 준비·행 훑기·다시 spawn 셋으로), 공개 `PrefabRebase.h` `RebasePrefabInstance`, `PrefabCollectCarried::removedLayers`로 층 빼기 고아 옮기기, 시험 열하나, `PrefabRebase_BeforeState`는 `OverriddenKept`에 합침).
- 개정 96(2026-12-11): PF7a2b 구현 전 확인(16.20절 — `RebasePrefabEditInstance`는 capture 입력과 결과 칸, `RebasePrefabWorldInstances`는 배치 서비스를 첫 인자로, 세션 갱신 콜백은 `PrefabNestedEdit.cpp`, `RespawnPrefabInstance`가 추적 항목을 다시 찾음, Level 순서 열쇠(에셋·레벨 인스턴스 Guid·이름), 일괄 절차·`PrefabRebaseStats`, `RespawnPrefabPlacementInstance`, 시험 아홉).
- 개정 97(2026-12-11): PF7a2b 구현(16.21절 — 공용 준비·Level 묶음 부품, `RebasePrefabEditInstance`·`RebasePrefabWorldInstances`·`RespawnPrefabPlacementInstance`, Level 순서 열쇠 이름은 `Level::Name()`, 여러 인스턴스 훑기 전제 검사·결과 칸 비우기(PF7a2a 리뷰 R2·S3), 시험 아홉).
- 개정 98(2026-12-11): PF7a2a·PF7a2b 리뷰 반영(16.22절 — fill addedRoots 사본, `PrefabLevelPlacements::KeepPlacement`로 잃은 레벨 인스턴스 보관, 객체를 나누는 두 대상만 `InvalidArgument`, 묶음 조립 실패는 묶음 전체 오류, 무효 Nested 자리 건너뜀, 되돌리기 진단, 층 G 자신 버림, `CurrentKey` 한 번 로그·lease 앞당김, 문구, 시험 아홉).
- 개정 99(2026-12-11): PF7a2 재리뷰 반영(16.23절 — 보관 기록도 저장 sync가 추가 중첩 거부, 대상 중복 열쇠에 generation, 준비 단계 lease 검사, `KeepPlacement` 주석, 시험 보강·새 시험 하나).
- 개정 100(2026-12-11): PF7b 상세(16.24절, 새 장 16-Pf7bInPlace — 원형 대 원형 단위 차이 − 집합 단위, UE `PropagatePropertyChange` 비교와 같은 규칙, 같은 구조 판정 C1 노드 표·C2 경로 표·C3 쓰기 계획, 되돌리기 `Reverter` 나눠 씀, `RebindInstanceArchetype`, 판정 자리는 준비 뒤·묶음 전, undo는 다시 spawn, `respawnOnly` 옵션, 결과 `inPlace`·계수).
- 개정 101(2026-12-11): PF7b 상세 교차검증 반영(16.25절 — 앵커 없이 뗀 root 등 수집이 못 담는 상태는 C4로 다시 spawn, 같음 = 다음 수집 집합 + 단위 값, S 덮기 규칙, key 컨테이너 순서 무시, 중간 실패 통지·계수, `overrides` 입력 기록 규칙, `Reverter`는 B로, 시험 열 추가).
- 개정 102(2026-12-11): PF7b 구현(16.26절 — 다시 spawn 까닭은 Debug 로그, 되돌리기 부품 `PrefabRevertPlanner`로 나눔, 계획 오류는 실패·쓰기 실패만 다시 spawn, fill 추가 Actor는 제자리에서 그대로, `FindPrefabNode` 생존 판정을 `InspectLifecycle`로 고침, 시험 서른넷·빈틈 둘).
- 개정 103(2026-12-11): PF7b 리뷰 반영(16.27절 — 검토 항목은 덮지 않음, 공유 handle 검사를 모든 Level에서 제자리 판정 앞으로, 쓰기 실패는 쓴 단위를 A로 되돌린 뒤 다시 spawn, 에셋·구성 검사를 쓰기 전에, `FindPrefabNode` Destroyed 주석, 세션 행 풀기가 Destroyed를 지운 노드로 봄, 시험 여덟).
- 개정 104(2026-12-11): PF7c 상세(16.28절, 새 장 17-Pf7cApply — 살아 있는 세션 노드 쓰기 대신 적용 전용 편집 세션을 합친 입력으로 열어 `SavePrefab`, 항목 분류 다섯·고르기 닫힘, 층 나누기·주소 옮기기·교차 고침, `MergePrefabOverrideSets`, spawn 추가 노드 흡수(NodeGuid·Outer·타입), 마무리·명시 열쇠, 안쪽 목표 PF7c3, 진단 셋).
- 개정 105(2026-12-11): PF7c 교차검증 반영(16.29절 — 필수 F1–F6: 참조 닫힘·`External`·통째 값·key 접기·클래스 기준 흡수·펼치기 흡수·열린 세션 거부, 권장 R1–R6: 병합에 원형 입력·주소 칸, 추적 항목 직접 수집·plan 입력·옮긴 항목 표, 건너뛴 상태 진단, 교차 참조 행 길, 안쪽 목표 전파 한 번, Cooked 흡수 Warning·중첩 층 쿡 오류).
- 개정 106(2026-12-11): PF7c0 구현 전 확인(16.29.5절 — 추가 record 전부 Record, 옮긴 항목 결과 번호 `carriedOut`, 참조 자리 경로 걷기 `VisitUnitReferenceSlots`, 중첩 층 추가 노드 A 주소, 놓기 overrides 길).
- 개정 107(2026-12-11): PF7c1 흡수 규칙 구현(16.29.6절 — 계획의 흡수 후보, 적용이 타입·Outer 대조, Core `ConstructionContext::GetOuter`, 흡수 후보는 주소 겹침 거부·지우기 대응에서 빠짐, 진단 코드 `PrefabAddedNodeAbsorbed`·`PrefabAddedNodeAddressChanged`·`PrefabApplySkipped`, 주소 겹침 시험 둘을 흡수·고아로 바꿈, 수집 `carriedOut`, 시험 여덟).
- 개정 108(2026-12-11): PF7c1 병합 구현 전 확인(16.29.7절 — 같은 스키마 수집은 key 필드를 늘 key 항목으로 내므로 F3 접기 대신 섞임 실패, `MergePrefabOverrideSets` 시그니처, R 주소 표, 삭제·덮기·참조 번호·typeVersions 규칙).
- 개정 109(2026-12-11): PF7c1 흡수 규칙 리뷰 반영(16.29.8절 — 고아 뒤 다시 모으기가 같은 주소 추가 노드를 `PrefabDuplicateNodeGuid`로 버림, 주 층 빈 경로 후보만 지우기 대응에서 빠짐, 중첩 경로 흡수는 `PrefabAddedNodeAddressChanged`, 흡수한 노드 Required, 흡수 예외·PF7c2 넘김, 시험 둘).
- 개정 110(2026-12-11): PF7c1 병합 구현(16.29.9절 — PrefabEditor `MergePrefabOverrideSets`, `layer`는 O의 추가 중첩 층을 붙인 층 원형이라 G 층 노드도 layer 노드, 타입 없는 고아 칸은 `ScanWireNumbers`로 판정, O 번호 표가 항등이면 다시 쓰지 않음, 덮기 경계(같은 경로 섞임은 실패·진접두는 버림), `PrefabOverrideOrder.h` 공용 정렬, 시험 열).
- 개정 119(2026-12-11): PF7c3a 구현(16.29.13절 PF7c3a 구현 메모 — Runtime `PrefabArchetype::VariantBase()`, 목표 표·닿는 목표·목표 기준 plan `PrefabApplyTargets.cpp`, `TranslatePrefabApplySelection`, `SubtractPrefabOverrideSet`(병합기 빼기 모드), 열기 `PrefabApplyLayer::replaced`·`base`·`baseHash`, `variant` 칸 유지·`archetypes` 선택(null이면 목표 표는 P 하나), 시험 열여덟).
- 개정 120(2026-12-12): PF7c3b 구현(16.29.13절 PF7c3b 구현 메모 — `ApplyPrefabInstance` 미리 빼기(`PrefabApplyIntermediate`)·안쪽부터 여러 저장·결과 `saves`(`PrefabApplySave`)·첫 실패에서 멈춤·전파 한 번·표지는 모두 written일 때 P plan 열쇠로, O' = O는 항목 수로 판정, 닫기 실패도 멈춤, 시험 열아홉).
- 개정 121(2026-12-12): PF7d 구현 전 확인(16.30절 — Make variant는 새 V에 하는 Apply, S를 V 층 하나로 분류해 가장 큰 닫힌 집합을 옮김 `ClosePrefabVariantSelection`, V는 호출자가 만든 빈 prefab, 열기 `PrefabEditOpenInput::variantBase`와 Apply 저장 부품 공용 `PrefabApplyFinish`, I는 전파 부품 retarget으로 V에 다시 spawn(흡수 규칙으로 추가 노드 Entity 같음·추가 중첩 흡수), 낡은 I 거부, 레벨·세션 중첩 대상·세션 variant 편집 인스턴스 거부, 옮긴 항목 명시 표지 정리, undo state가 다른 prefab을 받음, 시험 열여덟).
- 개정 122(2026-12-12): PF7d 구현(16.30.7절 — `MakePrefabVariant`, 새 variant 열기는 구성 검사 대신 빈 prefab 판정, 열기 구성 검사 실패 Error 로그, 흡수 접두 탐색, retarget 다시 spawn, Apply 시험 장면 공용 헤더, 시험 스물아홉·Prefab 533개 통과).
- 개정 123(2026-12-12): PF7e0 구현 전 확인(16.31절 — Core `ObjectRegistry::SetOrigin`, Default·PrefabNode·InstanceAdded 사이만, 생존 객체만, 변경 표지·알림 없음, 시험 여섯).
- 개정 124(2026-12-12): PF7e0 구현(16.31.5절 — 교차검증 반영: 오류 코드 정정, 16.31.4절 PF7e 계약, 호출자 책임, 패키지 정책 Registry 시험, 시험 일곱).
- 개정 125(2026-12-12): PF7e Unpack 상세(16.32절 — 완전 풀기, 정체성 유지, 앵커 굽기, 같은 handle undo, PF7e1·PF7e2 나누기).
- 개정 126(2026-12-12): PF7e 리뷰 반영·PF7e1 구현(16.32.8절 — World 앵커 굽기 기본 연산, lease 사본, 되돌리기 확인 보강·전파, 한 층 풀기 PF7e3).
- 개정 127(2026-12-12): PF7e1 구현 리뷰 반영(통지만 실패한 굽기는 성공, 되돌림 순서, 늘 lease 사본, 노드 밖 거부)과 PF7e2 상세(16.32.6절 — 주소 별칭 표, 세션 중첩 풀기).
- 개정 128(2026-12-12): PF7e2a 구현(16.32.9절 — 주소 별칭 형식·해석·펼치기·해시·spawn 겹침·정규화·명시 표지 옮기기).
- 개정 129(2026-12-12): PF7e2b 구현(16.32.10절 — 세션 중첩 풀기·되돌리기, 저장·열기 별칭, 합성 주소 별칭 사슬).
- 개정 130(2026-12-12): PF7e3 상세(16.33절 — 한 층 풀기, 배치 파생 틀, 중첩 배치 틀과 원형 주소 열쇠·Entity 가름, 원자 SplitInstance, 접두 별칭, 교차검증 반영).
- 개정 118(2026-12-11): PF7c3 구현 전 확인(16.29.13절 PF7c3 구현 전 확인 — Apply 한 번에 목표 하나, 목표 표(걸음 다섯)·항목마다 닿는 가장 안쪽 목표, 입력 `target`으로 목표 기준 plan(접두 벗김·SoftEntityId T frame·다시 분류·`origins`), `TranslatePrefabApplySelection`, 사이 층 `SubtractPrefabOverrideSet`·층 `erase`, 안쪽부터 저장·첫 실패에서 멈춤·전파 한 번·결과 `saves`, Entity 대응표 불필요, Runtime `PrefabArchetype::VariantBase()` / 20-Pf7c3Inner로 나눔).
- 개정 117(2026-12-11): PF7c2c2 결정·구현(16.29.12절 — 근거: 최상위 추가 노드만 Actor이고 본문 층으로 감, Actor 흡수 후보는 주 층 빈 경로라 Entity 그대로, SoftEntityId는 Actor Entity + 이름 subPath. 그래서 16.28.7절의 같은 World SoftEntityId 고치기 부품은 이 단계에 만들지 않고 Actor가 안쪽 경로로 가는 경우는 PF7c3이 맡음. Runtime은 `PrefabAddedNodeAddressChanged`를 Actor 흡수에만 냄. R6 쿡 오류도 Actor Entity가 바뀌는 흡수에만. 형제 이름 겹침은 주의로 적음. 리뷰 사소 4).
- 개정 116(2026-12-11): PF7c2c1 Apply 마무리 구현(16.29.12절 — `PrefabApply.h`의 `ApplyPrefabInstance`: 입력 검사(편집 World·sync·세션·표지 객체·전파 대상), 열린 편집기 `Unsupported`, 다시 모은 plan 해시 대조와 그 plan 사용, 적용 World 열기·저장·닫기, 칸 쓰기 뒤 디스크 실패도 `written`이면 전파, 명시 표지 `RemoveUnder`·`RemoveKey`·`Forget`. 추가 중첩 흡수 — 전파가 다음 기준 원형에 같은 prefab·transform의 중첩 배치 [G]가 있는 층을 흡수해 다음 기록을 G 없이 다시 Capture(`absorbedNested`), 바꾸기 전 상태는 G를 담은 S, 잃은 인스턴스 보관은 다음 기록, 경로 행 `prefab`과 그 계약 검사·모양 비교. 리뷰 반영 중요 1·사소 5. PF7c2c2(중첩 층으로 간 추가 노드 SoftEntityId)는 따로).
- 개정 115(2026-12-11): PF7c2b 열기 apply 입력 구현(16.29.12절 — `PrefabEditOpenInput::apply`, 입력 검사에 층 목록 모양(본문 층 0번·머리 오름차순·새 배치 prefab)과 본문 집합 없는 교차 고침 거부를 더함, `PrefabApplyLayer`에 새 중첩 배치 `prefab`·`transform` 사본(열기는 plan 없이 층만 받는다), 중첩 병합·새 배치 공급(`ResolvePrefabPlacement` — baseRevision)·본문 원형 해석·본문 칸 검사·행 목록을 spawn 전에 끝냄, 지운 노드 Outer 자손 행은 거르지 않고 놓기가 null referrer로 건너뜀, 시험 열셋 — 리뷰 반영으로 거르기 음성 사례·층 원형 저장 중첩·계약 분기 전부·variant 병합 실패·revision 경고 없음을 더함).
- 개정 114(2026-12-11): PF7c2a 놓기 override 구현(16.29.12절 — `PlacePrefabArchetype`이 `PrefabPlaceOptions` 하나를 받음, 실효 루트 0개만 `CorruptData`, 놓기 다시 매기기는 지운 노드·만들지 않은 추가 노드 Entity만 지우는 항등 대응, 행 referrer 상한 = 원형 노드 + 추가 노드, null referrer 행은 resolve 전에 건너뜀, 빈 본문은 `ResolvePrefabArchetype`이 노드 0 원형으로 받고 spawn은 Stage 없이 `OverrideApply::ApplyStaged`로 추가 노드만 만듦 — graph는 노드 0개를 담지 못한다, 리뷰 반영 — 빈 본문에 본문 표가 있으면 거부·PlaceBody `added` 들어올 때 비움·행 진단 시험 셋, 시험 여덟은 SaveScene·OpenWorld 도구가 있는 PrefabEditor에 둠).
- 개정 113(2026-12-11): PF7c2 구현 전 확인(16.29.12절 — PF7c2a·b·c 나누기, 놓기 override 묶음 `PrefabPlaceOptions`·지운 노드 SoftEntityId 비우기·빈 본문 놓기·실효 노드 referrer 행, 열기 `PrefabEditOpenInput::apply`·병합을 spawn 전에·variant 층 원형에 S_V 추가 중첩 포함·새 중첩 배치·교차 고침 행·본문 집합이 덮는 저장 행 거르기, 교차검증 치명 1·중요 2·사소 9 반영 / 19-Pf7c2Apply로 나눔).
- 개정 112(2026-12-11): PF7c1 층 나누기·주소 옮기기(16.29.11절 — PrefabEditor `SplitPrefabApplyLayers`·`PrefabApplyLayers`, 층마다 원형 칸 S 순서 뒤 고른 추가 항목, 다른 층 참조는 0과 교차 고침 `PrefabApplyCrossFix`, 계약 위반은 `InvalidArgument`·번호 다시 쓰기 불안전은 `NeedsReview`, 고르기 닫힘이 층 머리 추가 중첩 항목을 끔, 병합에서 번호 다시 쓰기 부품을 `PrefabOverrideRenumber`로 뺌, 층 원형 칸은 고른 항목이 쓰는 칸만(고아 칸은 병합 계약을 깸), 시험 여섯).
- 개정 111(2026-12-11): PF7c1 분류·고르기 닫힘(16.29.10절 — PrefabEditor `PlanPrefabApply`·`ClosePrefabApplySelection`, 수집 선택 출력 `topRoots`, Core 참조 자리 걷기 `VisitRecordReferenceSlots`·`VisitUnitReferenceSlots`(경로·weak·addressable), Prefab 공개 행 자리 판정 `IsPrefabCrossReferenceSlot`(저장과 공용), 층 표지·항목 → 추가 항목 링크, `skippedStates`는 수집 코드 그대로, 시험 열셋 / 18-Pf7c1Plan으로 나눔).
- 개정 91(2026-12-11): PF7a1b 구현 전 확인(16.15절 — 입력 `PrefabCollectCarried`, 옛 번호 → 새 번호 규칙, 사용자가 지운 대상 Warning 버림, 규칙 4를 사슬 접두 겹침으로 넓힘, 추가 노드 버림 뒤 다시 매기기, 타입 후보·단위 스키마, 진단 모양, 층 빼기는 PF7a2로, `PrefabRebase_UnappliedLayeredAndBatch`를 층·일괄 둘로 나눔).
- 개정 90(2026-12-11): PF7a1a 재리뷰 반영(16.14절 — 옮긴 항목 버림 조건을 버전이 다른 Record 안에서 실제로 바꾼 참조 수 `changedInMismatched`로 좁힘(정수만 담은 검토 항목은 번호 표가 항등이 아니어도 옮김), PF7a1b 시험 `PrefabRebase_ReviewEntryRenumbered`·`PrefabRebase_UnappliedLayeredAndBatch`).
- 개정 59(2026-12-10): PF6d 상세 교차검증 반영(15.27절 — World 앵커 frame(행렬)로 추적 spawn shear 실패 없앰, `removedActors_`·수집 주소 경로·겹침 검사를 PF6d1로, 복제 걷기 집합 접두·한도, 명시 override 주소 열쇠·진단 경로를 PF6d3로, 시험 보강).
- 개정 58(2026-12-10): PF6c3 리뷰 반영(15.26절 — 기억한 실패를 돌려줄 때 로그 없음·진단 asset = 뿌리, 게임 공급 펼치기 시험), PF6d 상세(15.27절 — PF6d1 주소·Entity 유도 자리, PF6d2 앵커·구움 World root frame, PF6d3 수집 경로).
- 개정 57(2026-12-10): PF6c3 조회 길(15.26절 — `GetPrefabArchetypeById`·`HasPrefabComposition`, 편집기 배치 공급·게임 lease 조회 전환, 펼치기 실패 뿌리 키 기억, 안쪽 원형 캐시, 시험 다섯·시험 장면 헤더 분리), 15.25절 재확인 뒤 남긴 범위.
- 개정 56(2026-12-10): PF6c2b2 리뷰 반영(15.25절 — Cooked EditorOnly 행 건너뜀, PropertyPathFailure 분류, 게시 실패, 계약·시험 보강).
- 개정 55(2026-12-10): PF6c2b2 상세(15.24절 — 행 분류·쓰기 시점·진단 종류 CrossReference).
- 개정 54(2026-12-10): PF6c2b1 리뷰 반영(15.23절 — 시험 보강만).
- 개정 53(2026-12-10): PF6c2b1 상세(15.22절 — PF6c2b를 c2b1 추가 중첩 층·c2b2 참조 행으로 나눔, G 다시 매기기 `deriveExpanded`, 층 수 단언).
- 개정 52(2026-12-10): PF6c2a 리뷰 반영(15.21절 — 노드 한도에 선언 subobject, DeclaredSubobject 항목 Guid, 입력 모양 계약, PF6d 전 경로 transform 원형 spawn 거부).

- 개정 49(2026-12-10): PF6c1 리뷰 반영(15.19절 — `FinishPrefabArchetype` 뒤 경로 빔·0 인스턴스·같은 경로 행 거부, `EncodePrefabNodes`의 `nodeEntities` 대조, 층 묶음 plan의 층 없는 NestedInstance 계약, spawn·레벨 배치에도 추가 노드 NodeGuid 겹침 거부, PF6c2 진단 층 번호 규칙).

- 개정 48(2026-12-10): PF6c1 구현 반영(15.18절 — `RemapStagedEntities`·`clearUnmatched`, `Prefab/PrefabOverrideIssue.h`, 원형 주소 모델·`FinishPrefabArchetype`, `EncodePrefabNodes`(`EncodePrefabBody`는 공통 본체만 공유), 층 묶음 `BuildOverridePlan`·`ApplyStaged`·`AddedNodePlan::layer`, 공급·입력 Name pool).
- 개정 47(2026-12-10): PF6c 상세 교차검증 반영(15.17절 — World `RemapStagedEntities`로 다시 매기기를 Commit 전 15.6절 순서로, frame 겹침은 N 다시 매기기·SoftEntityId 담을 수 있는 항목만, 주소 모호성·NodeEntity 유일 위반은 `PrefabDuplicateNodeGuid`, 추가 Object 선언 subobject 노드, weak 행은 Commit 뒤, 조회는 공급 borrow 밖 `GetPrefabArchetypeById`).
- 개정 46(2026-12-10): PF6c 상세(15.16절 — 집합 나누기 대신 층 묶음 plan, 적용은 Commit 전·다시 매기기는 Commit 뒤 묶음 후위, 임시 Registry는 입력 Name pool, frame 겹침 검사, `EncodePrefabNodes`·`clearUnmatched`, 조회 길 `GetPrefabArchetype(sources)`, 단계 PF6c1–3).
- 개정 45(2026-12-10): PF6b 구현 리뷰 반영(15.15절 — 메모 어긋남은 모두 조용히 버림·지역 사본, 공급별 메모 대조 `memoRevisionsMayChange`(게임 거짓), 성공은 뿌리 실패 로그 기록을 지움, visit 실패 asset 채움, 시험 둘 더함).
- 개정 44(2026-12-10): PF6b 구현·리뷰 반영(15.14절 — 키 메모는 구성·의존별 판정 자료·contentRevision을 담고 쓸 때 대조, 2단계 contentRevision 대조와 한 번 다시 걷기, 공급 실패 분류, 로그 기록 (뿌리, 코드, related), PF6a 남은 권장 셋, 시험 일곱).
- 개정 43(2026-12-10): PF6b 상세(15.13절 — 공급은 빌린 동안 visit, 머리 걷기 → 입력 모으기 두 단계, 키 메모·로그 기록은 캐시, 조회 길 변경은 PF6c).
- 개정 7(2026-12-07): PF2 구현 명세(11절 — 08-Pf2ArchetypeData). 3.6·3.9·3.11절과 달라진 점은 11.9절(native 파생 저장, 본문 값 칸, ContentHash, PF2에 없는 칸).
- 개정 6(2026-11-28): PF0 — 교차검증 2차 반영(치명 2·중요 8·사소 9).
  - 치명 C1: subobject 생성 규칙을 ObjectRuntime `ConstructionContext`로, prefab을 World 위 `Prefab` 모듈로, World는 staged 묶음 등록 키만(3.2·3.3절). C2: ERD37 엔진 Actor root 이전을 PF1 범위로(3.2절).
  - 중요 I1: PF1 결정 — `Subobject`·`Root`·`AttachParent` 지정자, Actor 소유 Component만, `SubobjectSchema` 표, SubobjectGuid = 소유 필드 FieldId(`subobject` kind), 표가 정하는 subobject 참조와 같음 판정, graph v2 형식 3, 노드별 차이 기준, 생성 출처 slot 표지, `InitSubobjectDefaults`. I2: SpawnActor 한 트랜잭션·Component Outer를 PF1로, `spawnedActors`의 Level 소속·`levelPosition`을 PF3로. I3: decode 정책은 거부 — `skippedFlags`(PF2). I4: `resolvedRevision`에 구성, PF8 시험 정정, `cookedGraphs`. I5: Summary `ClassDefaults`와 저장 hook. I6: `ApplyPathWire` 기반·`OverrideSet` 재사용·`PlanRevert` 일반화. I7: Event 필드 단위. I8: 한도 7개 추가·상수별 진단·`PrefabReferenceToRemovedNode`.
  - 사소: 행 번호 갱신, 클러스터 가입 시점, owner·instigator, 절대 성분, U32 참조 비트, README 착수 문구·GCS 인용.
  - 5.1절 상태 갱신, 7절 다른 문서 반영, 8절 UE 사실 1–3 확정(2.5·2.7·2.9절).
