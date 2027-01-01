# WorldStreaming

기준일: 2027-01-01 · 개정 28 · 상태: **WS1–WS7 구현**, WS8 설계 중, WS9 코드 작성(빌드 전)

큰 월드를 공간 셀로 나눠, 셀을 플레이어 둘레에서만 읽고 편입하는 기능이다. UE World Partition의 런타임 스트리밍(셀·스트리밍 소스·data layer·항상 로드 Actor·쿠킹 때 셀 나누기)에 해당한다. 컴포넌트 카탈로그 CR22(World Partition)와 Sparks 연동 SE-W7(스트리밍 셀·data layer·셀 사이 SoftEntityId)이 이 문서다. Prefab PF9d(레벨 인스턴스를 바깥 셀에 굽기 — UE Partitioned)가 이것을 기다린다.

| 장 | 내용 |
| --- | --- |
| [1. 범위·UE 대조](01-ScopeUe.ko.md) | 범위, UE 5.8 구조(소스로 확인한 사실), Rocks 현재 상태와 빈 곳, 이 기능을 기다리는 문서 |
| [2. 데이터](02-DataModel.ko.md) | 스트리밍 설정(WorldSettings), 격자, Actor 칸, WorldLayer 에셋, 저장 때 Actor 기술자 표, StreamingSource 데이터 모양 |
| [3. 쿠킹](03-Cook.ko.md) | 묶음(cluster)·어긋남 규칙, 느슨한 계층 격자 배치, 층 조합별 셀, 항상 로드, 셀 표·셀 본문·셀 의존, 레벨 인스턴스 굽기(PF9d) |
| [4. 런타임](04-Runtime.ko.md) | WorldStreaming Subsystem, 셀 상태, 프레임마다 판정(LevelStreaming 자리), 정렬·예산, 층 상태, 완료 질의·막고 기다리기, 서버, 종료 |
| [5. 결정·단계](05-DecisionsStages.ko.md) | 결정 WSD1–, UE와 다른 점, 단계 WS1–WS9, 시험, 다른 문서 개정·요청, 개정 기록 |

## 용어

| Rocks | UE 5.8 | 뜻 |
| --- | --- | --- |
| 월드 스트리밍(`WorldStreaming`) | World Partition(런타임 스트리밍) | 이 기능. 모듈 이름이고 World Subsystem은 `WorldStreamingSubsystem` |
| 스트리밍 레벨 | World Partition을 켠 맵 | `WorldSettings::streaming.enabled`가 참인 주 Level(2.1절) |
| 격자(`StreamingGrid`) | runtime partition(`URuntimePartitionLHGrid`) | 이름 있는 느슨한 계층 격자 하나(2.2절) |
| 셀(`StreamingCell`) | runtime cell(`UWorldPartitionRuntimeCell`) | 함께 읽고 편입하는 Actor 묶음 하나(3장) |
| 묶음 | actor set·reference cluster(`FActorSet`) | 같은 셀에 있어야 하는 Actor 집합(3.2절) |
| 월드 층(`WorldLayer`) | data layer(`UDataLayerAsset`·`UDataLayerInstance`) | 실행 중 켜고 끄는 Actor 무리(2.4절) |
| 층 상태(`WorldLayerState`) | `EDataLayerRuntimeState` | Unloaded·Loaded·Activated |
| 스트리밍 소스(`StreamingSource`) | `FWorldPartitionStreamingSource` | 둘레 셀을 원하는 위치 하나(2.6절) |
| 소스 제공자(`IStreamingSourceProvider`) | `IWorldPartitionStreamingSourceProvider` | 소스를 내는 객체(PlayerController·`StreamingSourceComponent`) |
| 항상 로드 Actor | non-spatially loaded·always loaded actor | 공간 로드하지 않고 층도 없는 Actor — 주 Level 본문에 남는다(3.5절) |
| Actor 기술자 표 | `FWorldPartitionActorDesc` 모음 | 저장 때 적는 Actor별 bounds·격자·층·참조(2.5절) |
| 셀 표 | runtime hash의 셀 목록(cook 결과) | 쿠킹 주 Level 패키지에 담는 셀 목록(3.6절) |

UE 이름은 위 표와 1장 대조에만 쓴다. 코드와 다른 장은 Rocks 이름을 쓴다(rocks-own-terms).

## 경로 약어

- `EN/` = UE `Engine/Source/Runtime/Engine/`, `WP/` = `EN/Private/WorldPartition/`, `WPH/` = `EN/Public/WorldPartition/`, `EC/` = UE `Engine/Config/`. 확인한 클론: `D:\github\UnrealEngine`(UE 5.8.4). 소스 읽기로 얻은 사실이고 실행 확인은 아니다.

## 다른 문서와의 관계

- 레벨 패키지·로드·편입: [레벨 패키지](../LevelPackage/README.ko.md) 2·3·7장(LP-D12 시간 분할, LP-D24 레벨 사이 조회), [엔진 런타임 29장](../EngineRuntime/29-LevelAdoption.ko.md), 15.4절 ERD169(`EngineStage::LevelStreaming`).
- 맵 설정: [WorldSettings](../WorldSettings/README.ko.md) 3장(필드 표의 World Partition 행이 이 문서를 가리킨다).
- 레벨 인스턴스: [Prefab](../Prefab/README.ko.md) 16.42절(PF9 — PF9d가 이 문서 3.8절을 쓴다).
- 소비자: [지형](../Terrain/README.ko.md) 9장 TN12b(region 공간 로드), [내비게이션](../Navigation/README.ko.md) 5장 ND22(World 단위 tile 목록), [물리](../PhysicsModule/README.ko.md) 10장(region 격자), [컴포넌트 카탈로그](../ComponentCatalog/README.ko.md) CM11(`StreamingSourceComponent`)·CR36·CM19(HLOD), [엔진 런타임 31장](../EngineRuntime/README.ko.md)(Tags 보이는 Level 거르기), [Sparks 연동](../SparksEngineIntegration.ko.md) EI4e.
- 전체 계획: [엔진 구현 계획](../EngineImplementationPlan.ko.md) 10.2절(이 문서가 10.2절의 구체안이다 — 다른 점은 5장 WSD 표).
