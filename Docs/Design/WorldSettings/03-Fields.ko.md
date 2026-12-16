# WorldSettings — 3. 필드

[목차](README.ko.md)

## 3.1 규칙

1. **자리를 지금 정하고, 필드는 소비자가 생길 때 더한다.** 3.2절 앞 여섯 표(Director·World부터 AI·내비게이션까지)의 이름·형·기본값·범주는 확정이다. 마지막 표(네트워크·스트리밍·편집기)는 Rocks에 이름이 아직 없는 시스템의 필드라 이름·형을 그 단계가 정한다(UE 이름은 대응 칸에만 둔다). 필드는 소비자 단계(표 "단계" 칸)가 그 동작과 함께 더한다. 읽는 쪽 없는 필드를 미리 두지 않는다(쓸모없는 값이 저장·편집되지 않게). WT1이 더하는 필드는 없다 — 첫 필드는 WT3·WT5·IG3가 더한다.
2. **이름**: UE 이름에서 `b` 접두를 떼고 lowerCamel로 쓴다. UE 고유 용어는 Rocks 이름으로 바꾼다(GameMode → Director, Nanite → Polyte, Lightmass → LightBake). 범주 표시 이름은 Rocks 이름이고 UE 범주는 대응 칸에 둔다.
3. **형**: World가 모르는 모듈 타입은 2.1절대로 낮춘다. 소비자가 읽을 때 형을 검사하고, 맞지 않으면 Error 로그 뒤 그 필드를 "설정 없음"으로 본다(필드마다 소비자 문서가 무엇이 "설정 없음"인지 정한다 — 조용히 다른 값으로 대신하지 않는다).
4. **config 기본값**: UE가 `config` 필드의 기본값을 `BaseGame.ini [/Script/Engine.WorldSettings]`에서 읽는 것(`EC/BaseGame.ini:194–203`)은 Rocks에서 클래스 기본값(생성자)이다. 프로젝트가 기본을 바꾸려면 파생 클래스(2.6절)를 쓴다(WTD5).
5. **EditorOnly**: UE `WITH_EDITORONLY_DATA` 필드는 `ROCKS_PROPERTY(EditorOnly)`이고 `#if ROCKS_WITH_EDITOR_DATA` 바로 안에 둔다. 쿠킹이 뺀다.
6. **Transient**: UE `transient` 필드(현재 값·실행 상태)는 WorldSettings에 두지 않고 그 상태를 가진 시스템에 둔다(아래 3.2절 "상태" 행). WorldSettings는 저장되는 설정만 갖는다(WTD6).

## 3.2 표

열: Rocks 필드(범주) · UE(헤더 행) · 형 · 기본 · 소비자 · 단계 · 스크립트(R 읽기·RW 읽기쓰기·— 없음).

**Director·World**

| Rocks 필드 | UE | 형 | 기본 | 소비자 | 단계 | 스크립트 |
| --- | --- | --- | --- | --- | --- | --- |
| `directorOverride`(Director, 표시 "Director Override") | `DefaultGameMode` 634 | `ClassRef<Actor>`(기반 거름 `GameDirector` — 아래) | null | 맵 열기 Director 선택(엔진 런타임 19장 — 4.4절) | WT3 | R |
| `enableWorldBoundsChecks`(World, 고급) | `bEnableWorldBoundsChecks` 406 | bool | 참 | KillZ·월드 경계(34.9절) | WT5 | R |
| `killZ`(World, `EnableIf = "enableWorldBoundsChecks"`) | `KillZ` 599 | double(cm) | −1,048,575(UE `-UE_OLD_HALF_WORLD_MAX1` — `EN/Public/EngineDefines.h:37–39`) | 같음 | WT5 | R |
| `killZDamageType`(World, 고급) | `KillZDamageType` 603 | `ClassRef<Object>`(기반 거름: 피해 형) | 피해 시스템의 환경 피해 형 | 피해 시스템(Rocks에 아직 없음) | 피해 시스템 단계 | R |
| `overrideWorldGravity`(Physics, 표시 "Override World Gravity") | `bGlobalGravitySet` 450 | bool | 거짓 | World 중력(34장 ERD82)·물리 장면 | WT5 | R |
| `globalGravityZ`(Physics, `EnableIf = "overrideWorldGravity"`) | `GlobalGravityZ` 615 | double(cm/s²) | 0(UE 생성자가 정하지 않음 → 0) | 같음 | WT5 | R |
| `defaultPhysicsVolumeClass`(Physics, 고급) | `DefaultPhysicsVolumeClass` 619 | `ClassRef<Actor>` | 기본 물리 볼륨 형 | 물리 볼륨(CM13) | CM13 | R |
| `physicsCollisionHandlerClass`(Physics, 고급) | `PhysicsCollisionHandlerClass` 626 | `ClassRef<Object>` | null | 물리 충돌 처리기(물리 모듈) | 물리 모듈이 정함 | R |
| `defaultColorScale`(World, 고급) | `DefaultColorScale` 649 | `Vector3`(double) | (1, 1, 1) | 카메라 색 배율(`PlayerCameraManager.cpp:724` — 37장 CameraDirector) | 37장 후속 | R |

- `directorOverride`의 기반 거름(WT3): World는 Gameplay를 모르므로 형은 `ClassRef<Actor>`이고, 편집기 메타데이터의 기반 클래스 지정(MetaCompiler가 같은 모듈 의존 안에서 TypeId로 푼다 — 편집기 메타데이터 2.6절)으로는 `GameDirector`를 적을 수 없다. 그래서 값 검사는 소비자(Gameplay 맵 열기 — 파생 아님 Error 뒤 열기 실패 `InvalidArgument`)가 하고, 고르는 화면의 후보 거름은 World Override 메뉴(5장 — Strata가 `GameDirector` 파생 목록을 만든다)와 World Settings 패널의 이 행(WT4 — 요청 WTR1)이 맡는다. 아래쪽 모듈 타입 이름을 늦게 푸는 편집기 메타데이터 키가 필요해지면 그 단계에서 편집기 메타데이터에 더한다.

**시간(Tick)**

| Rocks 필드 | UE | 형 | 기본 | 소비자 | 단계 | 스크립트 |
| --- | --- | --- | --- | --- | --- | --- |
| `minGlobalTimeDilation`·`maxGlobalTimeDilation`(Tick, 고급) | 755·759 | double, ClampMin 0 | 0.0001·20(`BaseGame.ini:200–201`) | 게임 시계 배율 setter가 자르는 범위(엔진 런타임 5장) | WT5 | R |
| `minCinematicTimeDilation`·`maxCinematicTimeDilation`(Tick, 고급) | 763·767 | double, ClampMin 0 | 0.0001·20(`:202–203`) | 시네마틱 배율(Sequencer 단계) | Sequencer 단계 | R |
| `minUndilatedFrameTime`·`maxUndilatedFrameTime`(Tick, 고급) | 771·775 | double(초), ClampMin 0 | 0.0005·0.4(`:198–199`) | 프레임 delta 자르기(UE `FixupDeltaSeconds` — 5장) | WT5 | R |
| 상태: 배율·시네마틱 배율·데모 배율·배율 허용 | `TimeDilation` 742 등 transient | — | — | WorldSettings에 두지 않는다. 게임 시계(`GameClock` scale)가 갖는다(WTD6) | — | — |

**Light Bake(UE Lightmass)**

| Rocks 필드 | UE | 형 | 기본 | 소비자 | 단계 | 스크립트 |
| --- | --- | --- | --- | --- | --- | --- |
| `lightBakeSettings`(Light Bake, EditorOnly) | `LightmassSettings` 672 | `LightBakeWorldSettings` struct | Ignis 4.2절 표 | Ignis | IG3 | RW(에디터) |
| `forceNoPrecomputedLighting`(Light Bake, 고급) | 466 | bool | 거짓 | Ignis(굽기 거부·결과 지움)·렌더러(미구움 경고 끔) | IG3 | R |
| `forceVolumeLightmapsOnly`(Light Bake, 고급) | `bForceVolumetricLightmapsOnly` 472 | bool | 거짓 | Ignis(라이트맵 없이 볼륨만) | IG3 | R |
| `volumeLightmapLoadingRange`(Light Bake Volume Lighting) | `VolumetricLightmapLoadingRange` 677 | double(cm) | 6400 | World Partition 스트리밍(CR22) | CR22 | RW |

UE `PackedLightAndShadowMapTextureSize`(645 — 최상위, 비EditorOnly)는 Ignis가 `lightBakeSettings.packedLightAndShadowMapTextureSize`로 묶었다(Ignis 4.2절 — 쓰는 곳이 굽기뿐이다).

**렌더링·Polyte**

| Rocks 필드 | UE | 형 | 기본 | 소비자 | 단계 | 스크립트 |
| --- | --- | --- | --- | --- | --- | --- |
| `defaultMaxDistanceFieldOcclusionDistance`(Rendering) | 653 | double(cm), UI 500–5000 | 600 | 렌더러 거리장 AO | 렌더 거리장 단계 | — |
| `globalDistanceFieldViewDistance`(Rendering) | 657 | double(cm), UI 10000–100000 | 20000 | 렌더러 전역 거리장 | 같음 | — |
| `dynamicIndirectShadowsSelfShadowingIntensity`(Rendering) | 664 | double, UI 0–1 | 0.8 | 렌더러 capsule 간접 그림자 | 렌더 capsule 그림자 단계 | — |
| `polyteSettings.allowMaskedMaterials`(Polyte) | `NaniteSettings.bAllowMaskedMaterials` 683 | bool | 참 | Polyte | Polyte 단계 | R |

**오디오**

| Rocks 필드 | UE | 형 | 기본 | 소비자 | 단계 | 스크립트 |
| --- | --- | --- | --- | --- | --- | --- |
| `defaultReverb`(Audio) | `DefaultReverbSettings` 694 | 오디오 문서가 정하는 struct(적용 여부·`ReverbPreset` 참조·volume·전환 시간 — UE `FReverbSettings` `Sound/ReverbSettings.h:48–96`) | 적용 참·프리셋 없음·0.5·2초(UE 생성자) | 오디오 World 기본 리버브(3.15절) | AU 단계(오디오 문서) | R |
| `defaultAmbientZone`(Audio) | `DefaultAmbientZoneSettings` 698 | `ZoneInteriorSettings`(오디오 3.15절) | UE 기본 | 같음 | 같음 | R |
| `defaultBaseSoundMix`(Audio) | `DefaultBaseSoundMix` 702 | `SoftObjectRef<Asset>`(거름: 오디오 믹스 에셋 형) | null | 오디오 기본 믹스(3.43절) | 같음 | R |

**AI·내비게이션**

| Rocks 필드 | UE | 형 | 기본 | 소비자 | 단계 |
| --- | --- | --- | --- | --- | --- |
| `enableAiSystem`(AI, 고급) | `bEnableAISystem` 419 | bool | 참 | AiRuntime(AI 시스템 생성 여부) | AiRuntime 후속 |
| `aiSystemClass`(AI, 고급, `EnableIf`) | `AISystemClass` 533 | `ClassRef<Object>` | AiRuntime 기본 형 | 같음 | 같음 |
| `navigationSystemConfig`(World, 고급) | `NavigationSystemConfig` 544 | 내비게이션 문서가 정하는 instanced 설정 | 내비게이션 기본 | Navigation(이 World에 내비게이션을 만들지·설정) | 내비게이션 후속 |
| `navigationSystemConfigOverride`(World, 고급) | `NavigationSystemConfigOverride` 548 | `navigationSystemConfig`와 같은 형 | null | 같음(있으면 `navigationSystemConfig` 대신 — UE `GetNavigationSystemConfig` 886) | 내비게이션 후속 |
| 그 단계가 정함(UE `bUseAutomaticUGCNavigation`) | 424 | bool | 거짓 | UE scene graph UGC 내비게이션 — Rocks에 대응 기능이 생길 때 그 기능이 이름을 정한다 | — |

**네트워크·스트리밍·편집기**

| UE 필드(헤더 행) | Rocks 이름·형 | 소비자·단계 |
| --- | --- | --- |
| `GameNetworkManagerClass` 638 | 그 단계가 정함(`ClassRef<Actor>`) | Networking(네트워크 관리자) |
| `bReuseAddressAndPort` 530 | 그 단계가 정함(bool) | Networking |
| `bUseClientSideLevelStreamingVolumes` 438 | 그 단계가 정함(bool) | 스트리밍(CR22) |
| `WorldPartition` 551·`DynamicLoadingRangeScaling`·`bHideEnableStreamingWarning`·`DefaultWorldPartitionSettings`·`BaseNavmeshDataLayers`·`NavigationDataChunkGridSize`·`NavigationDataBuilderLoadingCellSize`·`DefaultPlacementGridSize` | 그 단계가 정함 | 스트리밍·World Partition 대응(CR22) |
| `LevelInstancePivotOffset` 537 | 그 단계가 정함(`Vector3`) | 레벨 인스턴스 단계 |
| `InstancedFoliageGridSize` 557·`bShowInstancedFoliageGrid` | 그 단계가 정함 | foliage 대응 단계 |
| `LandscapeSplineMeshesGridSize` | 그 단계가 정함 | 지형(Terrain) 스트리밍 분할 때 |
| HLOD 묶음(`HLODSetupAsset`·`OverrideBaseMaterial`·`HierarchicalLODSetup`·`HLODBakingTransform`·`bGenerateSingleClusterForLevel`) 704–725 | 그 단계가 정함 | HLOD 대응 단계 |
| 책갈피(`MaxNumberOfBookmarks` 10·`DefaultBookmarkClass`·`LastBookmarkClass` 976·책갈피 배열·`DefaultBookmark`) 962–981 | 그 단계가 정함(편집기) | Strata 뷰포트 책갈피(5.6절 요청). `LastBookmarkClass`는 편집기 마지막 선택 기억이다 |
| `AssetUserData`·`AssetUserDataEditorOnly` 792 등 | 그 단계가 정함(instanced 목록) | 에셋 사용자 데이터 기능이 생길 때 |
| 상태: `PauserPlayerState`·`WorldGravityZ`(현재)·`bWorldGravitySet` 446·`bHighPriorityLoading`·`bHighPriorityLoadingLocal` 480·`ReplicationViewers` | transient·복제 — 두지 않는다 | pause 주체는 Gameplay pause, 현재 중력은 World(`World::GravityZ` — 계산 값, 복제 표지 `bWorldGravitySet`은 Networking), 우선 로딩 표지(서버 복제 값·클라이언트 로컬 값)는 스트리밍, 시청자는 Networking이 갖는다(WTD6) |

## 3.3 넣지 않는 UE 필드

| UE 필드 | 까닭 |
| --- | --- |
| `bPrecomputeVisibility`·`bPlaceCellsOnlyAlongCameraTracks`·`VisibilityCellSize`·`VisibilityAggressiveness`(380–394) | Rocks 계획에 사전 계산 가시성이 없다. 계획이 그 기능을 들이면 그 문서가 이 표에 자리를 더한다 |
| `bMinimizeBSPSections`(458) | Rocks에 BSP가 없다 |
| `BroadphaseSettings`·`bOverrideDefaultBroadphaseSettings`(778) | PhysX MBP 설정이다. Jolt broadphase는 다른 구조이고 물리 문서가 프로젝트 설정으로 다룬다 |
| `bEnableWorldComposition`·`bEnableWorldOriginRebasing`(431·442) | UE 5에서 World Partition이 대신하는 옛 경로다(world origin rebasing은 World Composition 전용 — `EditCondition`). Rocks 스트리밍은 CR22가 정한다 |
| `WorldToMeters`(595) | Rocks 단위는 cm 고정이다(UE 좌표·단위 같음 — 엔진 런타임 37장 25항). XR 추적 배율이 필요해지면 XR 문서가 자리를 정한다 |
| `bEnableNavigationSystem`(deprecated)·`BookMarks[10]`(deprecated)·`bEnableHierarchicalLODSystem_DEPRECATED`·`bEnableLargeWorlds_DEPRECATED` | UE가 폐기한 필드다 |
| `bIncludeGridSizeInNameFor…`(옛 World 호환 표지) | UE 옛 데이터 호환용이다. Rocks에 옛 데이터가 없다 |
