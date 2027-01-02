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
| `enableWorldBoundsChecks`(World, 고급) | `bEnableWorldBoundsChecks` 406 | bool | 참 | KillZ·월드 경계(3.4.4절) | WT5 | R |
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
| `defaultReverb`(Audio) | `DefaultReverbSettings` 694 | `WorldReverbSettings`(적용 여부·`ReverbPreset` 소프트 참조·volume·전환 시간 — UE `FReverbSettings` `Sound/ReverbSettings.h:48–96`) | 적용 참·프리셋 없음·0.5·2초(UE 생성자) | AudioWorldSubsystem(AudioSystem 3.63.11절) | AU11e | — |
| `defaultAmbientZone`(Audio) | `DefaultAmbientZoneSettings` 698 | `ZoneInteriorSettings` | UE 기본 | 같음 | 같음 | — |
| `defaultBaseSoundMix`(Audio) | `DefaultBaseSoundMix` 702 | `SoftObjectRef<Object>`(`MixSnapshot` 에셋) | null | 같음 | 같음 | — |

**AI·내비게이션**

| Rocks 필드 | UE | 형 | 기본 | 소비자 | 단계 |
| --- | --- | --- | --- | --- | --- |
| `enableAiSystem`(AI, 고급) | `bEnableAISystem` 419 | bool | 참 | Ai 모듈(3.5절) | WT6 |
| `navigation`(Navigation, 고급) | `NavigationSystemConfig` 544 | `WorldNavigationSettings`([Navigation 12장](../Navigation/12-MapConfig.ko.md)) | navigation 켬, 모든 agent | Navigation | WT7 |
| 필드로 두지 않음 | `NavigationSystemConfigOverride` 548 | — | — | 플레이 중 덮은 값은 저장하지 않으므로 `NavigationWorldSubsystem`이 갖는다(WTD6, Navigation 12.7절) | NV12b |
| 그 단계가 정함(UE `bUseAutomaticUGCNavigation`) | 424 | bool | 거짓 | UE scene graph UGC 내비게이션 — Rocks에 대응 기능이 생길 때 그 기능이 이름을 정한다 | — |

**네트워크·스트리밍·편집기**

| UE 필드(헤더 행) | Rocks 이름·형 | 소비자·단계 |
| --- | --- | --- |
| `GameNetworkManagerClass` 638 | 그 단계가 정함(`ClassRef<Actor>`) | Networking(네트워크 관리자) |
| `bReuseAddressAndPort` 530 | 그 단계가 정함(bool) | Networking |
| `bUseClientSideLevelStreamingVolumes` 438 | 그 단계가 정함(bool) | 스트리밍(CR22) |
| `WorldPartition` 551·`DynamicLoadingRangeScaling`·`bHideEnableStreamingWarning`·`DefaultWorldPartitionSettings`·`BaseNavmeshDataLayers`·`NavigationDataChunkGridSize`·`NavigationDataBuilderLoadingCellSize`·`DefaultPlacementGridSize` | `WorldPartition`은 `WorldStreamingSettings streaming`([WorldStreaming](../WorldStreaming/02-DataModel.ko.md) 2.1절), 나머지는 그 단계가 정함 | 스트리밍·World Partition 대응(CR22) |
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
| `AISystemClass`(533) | UE는 `UAISystem`을 파생한 클래스로 AI 시스템을 통째로 바꾼다. Rocks의 AI 시스템은 역할마다 나뉜 World Subsystem(`AiSystem`·`EnvQueryManager`·`AiPerceptionSystem`)이고, 무엇을 넣을지는 호스트의 `worldSubsystems` 목록이 정한다. 갈아 끼울 클래스가 없으므로 필드를 두지 않는다(WTD13) |
| `bPrecomputeVisibility`·`bPlaceCellsOnlyAlongCameraTracks`·`VisibilityCellSize`·`VisibilityAggressiveness`(380–394) | Rocks 계획에 사전 계산 가시성이 없다. 계획이 그 기능을 들이면 그 문서가 이 표에 자리를 더한다 |
| `bMinimizeBSPSections`(458) | Rocks에 BSP가 없다 |
| `BroadphaseSettings`·`bOverrideDefaultBroadphaseSettings`(778) | PhysX MBP 설정이다. Jolt broadphase는 다른 구조이고 물리 문서가 프로젝트 설정으로 다룬다 |
| `bEnableWorldComposition`·`bEnableWorldOriginRebasing`(431·442) | UE 5에서 World Partition이 대신하는 옛 경로다(world origin rebasing은 World Composition 전용 — `EditCondition`). Rocks 스트리밍은 CR22가 정한다 |
| `WorldToMeters`(595) | Rocks 단위는 cm 고정이다(UE 좌표·단위 같음 — 엔진 런타임 37장 25항). XR 추적 배율이 필요해지면 XR 문서가 자리를 정한다 |
| `bEnableNavigationSystem`(deprecated)·`BookMarks[10]`(deprecated)·`bEnableHierarchicalLODSystem_DEPRECATED`·`bEnableLargeWorlds_DEPRECATED` | UE가 폐기한 필드다 |
| `bIncludeGridSizeInNameFor…`(옛 World 호환 표지) | UE 옛 데이터 호환용이다. Rocks에 옛 데이터가 없다 |

## 3.4 WT5 소비자 계약(Actor 표지·중력·KillZ·시간)

UE 기준(5.8 로컬 클론, `E` = `Engine/Source/Runtime/Engine`):
- Actor 표지:
  - `AActor::SetActorHiddenInGame`·`SetActorEnableCollision`(`E/Private/Actor.cpp:5313–5340`), `UpdateComponentVisibility`(`:6352`), `DisableComponentsSimulatePhysics`(`:4117`), `InitialLifeSpan`·`SetLifeSpan`(`:4813·6577`).
  - `USceneComponent::ShouldRender`(`E/Private/Components/SceneComponent.cpp:3485–3519`).
  - `UPrimitiveComponent::OnActorEnableCollisionChanged`(`E/Private/PrimitiveComponentPhysics.cpp:1428–1432`), `FBodyInstance::GetCollisionEnabled_CheckOwner`(`E/Private/PhysicsEngine/BodyInstance.cpp:927`).
- 중력: `AWorldSettings::GetGravityZ`(`E/Private/WorldSettings.cpp:290–300`), 장면 전달 `PhysLevel.cpp:212`(`SetUpForFrame`).
- 시간: `FixupDeltaSeconds`·`SetTimeDilation`(`WorldSettings.cpp:334–349`), 음수 자르기 `PostLoad`(`:179–207`), `UWorld::Tick`의 배율·자르기(`E/Private/LevelTick.cpp:1592–1601`).
- KillZ·경계:
  - `AActor::CheckStillInWorld`(`E/Private/Actor.cpp:2300–2350`), `FellOutOfWorld`(`:3373–3383`).
  - `AreWorldBoundsChecksEnabled`·CVar `WorldBounds.DisableChecks`(`WorldSettings.cpp:55–59·728`).
  - `APawn::OutsideWorldBounds`·`TurnOff`·`DetachFromControllerPendingDestroy`(`E/Private/Pawn.cpp:1058·408·1112`), `APlayerController::FellOutOfWorld`(빈 재정의).
- KillZ 호출처:
  - 발사체: `E/Private/Components/ProjectileMovementComponent.cpp:177·554·636–680`(자기 `CheckStillInWorld`).
  - 경로 이동: `E/Private/Components/InterpToMovementComponent.cpp:58·307·366–413`(자기 `CheckStillInWorld`).
  - 캐릭터: `E/Private/Components/CharacterMovementComponent.cpp:1709–1714`.
  - 부유 Pawn: `E/Private/FloatingPawnMovement.cpp:52·87–103`.
  - 물리 body: `PhysScene_Chaos.cpp:2695–2710`(body 동기화 뒤), `PrimitiveComponentPhysics.cpp:933–939`(`SyncComponentToRBPhysics`).

WT5는 넷으로 나눈다(6.3절). 앞 단계가 뒤 단계의 기반이다.

| 단계 | 내용 | 절 |
| --- | --- | --- |
| WT5a | Actor 단위 충돌·숨김 표지, `initialLifeSpan`, `DisableComponentsSimulatePhysics`, Pawn `TurnOff` | 3.4.1 |
| WT5b | World가 맡는 WorldSettings 값, 중력(물리 장면 접점 — WTR3) | 3.4.2·3.4.3 |
| WT5c | KillZ·월드 경계(Actor·컴포넌트 판정, 호출처, Pawn·PlayerController 재정의, 물리 body — WTR3, CVar) | 3.4.4 |
| WT5d | 시간(배율 setter·프레임 delta 자르기) | 3.4.5 |

### 3.4.1 Actor 단위 충돌·숨김 표지(WT5a)

KillZ 처리(`FellOutOfWorld`·`OutsideWorldBounds`·Pawn `TurnOff`)는 Actor 전체의 충돌과 게임 표시를 끈다. UE는 이를 Actor 칸 둘로 한다. Rocks에는 그 칸이 없어 컴포넌트마다 값을 바꾸면 저장 값이 달라지고 되돌릴 수 없다. 그래서 그 칸을 먼저 정식으로 둔다.

**Actor 필드**(영속, `ids add --field`로 등록):

| 필드 | UE | 형·기본 | 편집·스크립트 |
| --- | --- | --- | --- |
| `hidden`(Rendering, 표시 "Actor Hidden In Game") | `bHidden` | bool, 거짓 | Edit, ScriptReadOnly(UE EditAnywhere·BlueprintReadOnly) |
| `actorEnableCollision` | `bActorEnableCollision` | bool, 참 | 편집 칸 없음(UE `UPROPERTY()`), ScriptReadOnly |
| `initialLifeSpan`(Actor, 표시 "Initial Life Span") | `InitialLifeSpan` | double(초), 0 | Edit, ScriptReadOnly |

`hidden`·`actorEnableCollision`은 `ReadOnly, Notify, Apply`다. 경로 쓰기(편집 칸, undo·redo, prefab override 적용, 스냅샷 되돌림)는 Apply가 Actor 편집 효과를 미루고 `FlushDeferredEditEffects`가 한다. `actorEnableCollision`은 편집 칸이 없어도 undo·prefab override가 경로로 쓴다.

**편집 효과**(`EditEffect`, `WorldTypes.h`):
- 새 bit `ActorCollision = 1 << 5`(uint8 여유 있음)를 더한다. `hidden`은 기존 `Visibility` bit를 Actor에 켠다.
- flush의 Actor 분기를 더한다(지금은 Actor의 `Visibility` bit가 `With<SceneComponent>`에서 걸러져 아무 일도 하지 않는다):
  - `Visibility` → Actor의 모든 SceneComponent에 가시성 효과(Render 상태 dirty·`OnVisibilityChanged` — 컴포넌트마다 한 번).
  - `ActorCollision` → 모든 컴포넌트에 `OnActorEnableCollisionChanged()`, 그다음 overlap 갱신 한 번. UE는 root `UpdateOverlaps()`이다. Rocks Actor는 root를 자동으로 정하지 않으므로, 시작 처리의 초기 겹침과 같이 이 Actor 안에서 맨 위인 SceneComponent(부모가 없거나 다른 Actor 것)마다 한다.
- 실행 중 API는 기존 규칙대로 setter 전에 `HoldEditEffect`, setter 뒤 `TakeEditEffect`(값이 쓰이지 않았으면 `ReleaseEditEffect`), 그다음 효과를 바로 한다.

**Actor 장부 사본**:
- `TryResolveCollision`은 질의·overlap 후보마다 불리는 자주 쓰는 길이다. 그래서 매번 Actor를 빌리지 않는다.
- World의 Actor 장부(`ActorRecord`)에 `hidden`·`actorEnableCollision` 사본 bit를 둔다.
- 사본을 맞추는 때: spawn·로드(레코드를 만들 때 필드 값), setter, 경로 쓰기 flush, 재생성(regeneration).
- 컴포넌트는 소유 Actor 레코드를 찾아 읽는다(`GetActorState`와 같은 비용).

**API**(`Actor`, setter는 `ScriptCallable`):
- `SetActorHiddenInGame(bool hidden)`·`IsHidden()`:
  - 값이 같으면 아무것도 하지 않는다.
  - 다르면 쓰고 가시성 효과를 낸다(UE `UpdateComponentVisibility` → `OnActorVisibilityChanged`).
  - UE는 ChildActor 컴포넌트의 자식 Actor로도 내려간다. Rocks도 부모의 숨김이 자식에 이른다([EngineRuntime 47.5절](../EngineRuntime/47-ChildActor.ko.md)).
- `SetActorEnableCollision(bool enable)`·`GetActorEnableCollision()`:
  - 값이 같으면 아무것도 하지 않는다.
  - 다르면 쓰고 충돌 효과를 낸다(위 flush와 같은 일 — UE `SetActorEnableCollision`).
- 새 Component virtual `OnActorEnableCollisionChanged() noexcept`(기반은 빈 것, UE `UActorComponent`와 같다).
  - `PrimitiveComponent` 재정의: 등록 중이면 body 필터만 갱신한다. weld 부분이면 `ReweldToRoot`, 아니면 `PushBodyCollision`이다. 그다음 `NotifyNavigationDataChanged`.
  - body를 만들거나 지우지 않고 overlap도 갱신하지 않는다(UE `BodyInstance.UpdatePhysicsFilterData` + `OnComponentCollisionSettingsChanged(false)`). overlap은 Actor가 한 번 한다.
- `DisableComponentsSimulatePhysics()`: 모든 PrimitiveComponent에 `SetSimulatePhysics(false)`(UE와 같다).
- `SetLifeSpan(seconds)`:
  - 받은 유한 값을 `initialLifeSpan`에 그대로 쓴다(UE `SetLifeSpan`이 `InitialLifeSpan`에 쓴다 — 0 이하도 쓴다). 비유한 값은 지금처럼 `InvalidArgument`이고 아무것도 바꾸지 않는다.
  - World에 들기 전(생성자 — 클래스 기본값, UE `InitialLifeSpan = 3.f`)에는 필드만 쓴다.
  - setter 통지가 실패해도(Busy) 값이 쓰였으면 장부 사본과 타이머를 맞추고 오류를 돌려준다(`SetActorHiddenInGame`과 같은 규칙).
  - 타이머는 지금 규칙 그대로다. 시작 뒤면 > 0일 때 걸고 0 이하면 푼다. 시작 전이면 걸지 않는다.
  - 모든 World에서 같다. 편집 World에서 부르면 영속 필드가 transaction 없이 바뀐다. 실행 중 API의 공통 규칙이다(편집기 되돌리기는 경로 쓰기로 한다).
- 시작은 `initialLifeSpan` > 0이면 `SetLifeSpan(initialLifeSpan)`을 건다(UE `BeginPlay`).
  - 지금의 대기 칸 `ActorRecord::pendingLifeSpan`은 없앤다. 시작 쪽(`WorldStarts.cpp`)은 필드를 읽는다.
  - 통계 `WorldStats::pendingLifeSpans`는 "시작 전이고 `initialLifeSpan` > 0인 Actor + 타이머가 걸린 Actor" 수다. 지금 뜻과 같다.

**실효 값**:
- `SceneComponent::IsVisible()` = visible이고, 게임 World(Game·Tryout)면 `hiddenInGame`도 소유 Actor `hidden`도 아님(UE `ShouldRender` — `IsVisible() && !Owner->IsHidden()`). 편집 World는 둘 다 보지 않는다(UE는 편집기에서 `bHiddenEd`를 본다 — Rocks 편집기 숨김은 Strata 몫).
- `PrimitiveComponent::TryResolveCollision()`은 실효 값이다. 소유 Actor의 `actorEnableCollision`이 거짓이면 `collisionEnabled = NoCollision`이다(UE `GetCollisionEnabled`·`GetCollisionEnabled_CheckOwner`). 질의·body 필터(`PushBodyCollision`·`CreateOwnBody`)·overlap·이동 sweep이 모두 이 값을 쓴다.
- 자기 값: 새 `PrimitiveComponent::ResolveOwnCollision()`(UE `BodyInstance.GetCollisionEnabled(false)`)은 Actor 표지를 섞지 않은 컴포넌트 값이다. 다음이 이 값을 쓴다:
  - 편집 경로 `EditCustomCollision`·편집기 표시.
  - body 구조 판단: `WantsSystemState(Physics)`(skeletal 재정의 포함), weld 조건(`WeldToImplementation`), 루트 시뮬레이션 켬의 자식 weld(`ApplyWeldOnChildren`).
  - weld 부분의 필터(`WeldInto`)는 실효 값이다.
- body 구조를 자기 값으로 정하는 까닭:
  - Actor 표지를 바꿀 때 body가 지워졌다 다시 생기지 않는다. 속도·sleep·constraint가 남고, 시뮬레이션 중인 body는 충돌 없이 계속 움직인다(UE와 같다).
  - UE는 body를 만들 때 owner 표지를 보므로, 표지가 꺼진 채 등록된 컴포넌트는 body가 없고 나중에 켜도 생기지 않는다. Rocks는 body를 만들고 필터로 뺀다(6.2절). 꺼진 동안 결과는 같다.
- Jolt 장면은 기존 body의 `collisionEnabled`를 층 교체로 이미 받는다(`SetBodyCollision`). 그래서 필터만 바꾸는 길에 새 접점이 없다.

**Pawn `TurnOff()`**(UE `APawn::TurnOff`):
1. `SetActorEnableCollision(false)`.
2. 이동 컴포넌트가 있으면 `StopMovementImmediately()`와 Tick 끔.
3. `DisableComponentsSimulatePhysics()`.

UE의 `SetReplicates(true)`는 네트워크 단계다.

### 3.4.2 World의 WorldSettings 값(WT5b)

World는 유효 WorldSettings의 WT5 값(`WorldSettingsValues`)을 맡아 둔다.
- 값: `gravityZ`(계산 값)·`enableWorldBoundsChecks`·`killZ`·배율 범위 둘·delta 범위 둘.
- 접근: `World::SettingsValues() const`(값 형은 `WorldSettingsValues` — 접근자를 형과 같은 이름으로 두면 World 안에서 형 이름이 가려져 접근자 이름을 달리한다).
- 소비자는 이 값을 읽고, 매번 WorldSettings Actor를 빌리지 않는다(KillZ 판정은 이동 컴포넌트마다 프레임마다 돈다).

다시 읽는 때:
1. 유효 WorldSettings가 바뀔 때:
   - persistent 설정 spawn(Initialize), 주 예약·해제, 주 편입, 주 Level 내림, 설정 교체 수리가 모두 해당한다.
   - World는 WorldSettings listener(WT1)에 알리기 **전에** 다시 읽는다. listener는 새 값을 본다.
2. 물리 장면 접점을 꽂거나 뺄 때(`SetPhysicsScene`): 중력 기본값의 출처가 바뀐다(3.4.3절).
3. 프레임마다 World Tick에서 `FlushDeferredEditEffects` 뒤, `clock_.Advance` 전. `BeginPlay`에서도 두 번 읽는다: Subsystem `OnWorldBeginPlay` 앞과 Playing이 되기 바로 앞. 맵을 연 뒤 Director·Login이 쓴 값이 플레이의 처음 값이 된다.
4. `World::RefreshWorldSettingsValues()`를 명시로 부를 때(도구·시험, 같은 프레임 안에 반영해야 할 때).
5. 전체 정리(EndPlay·Shutdown·초기화 실패 되돌림의 모든 Actor 정리) 끝: 설정까지 모두 정리돼 기본값이 된다. 전체 정리는 listener에 알리지 않는다(2.7절).

어느 때든 다시 읽은 뒤 바로:
- 시계 범위를 넣는다(`SetGameFrameTimeRange` — 3.4.5절, WT5d부터. WT5b는 범위 값을 맡아 두기만 한다).
- 중력이 바뀌었으면 장면에 넘긴다(3.4.3절).

필드 쓰기를 알림으로 받지 않는 까닭:
- WorldSettings 필드는 C++ 공개 멤버다(UE도 공개 UPROPERTY). 게임 코드의 직접 쓰기는 알림이 없다.
- WT5 필드는 Apply가 없어 경로 쓰기도 바로 값에 들어가고, 알림 칸을 달아도 경로 쓰기만 잡힌다.
- 프레임 읽기 하나로 모든 쓰기 길을 같은 때에 반영한다. 읽기는 `WithWorldSettings`로 하며, 이 함수가 World 접근 scope를 스스로 연다.

들어오는 때:
- 프레임 N의 Tick 중(게임 코드)에 쓴 값은 N+1 Tick 시작에서 들어온다. Tick 밖(편집·도구·경로 쓰기)에서 쓴 값은 다음 Tick 시작에서 들어온다.
- 3.4.4절 KillZ 판정·3.4.5절 시계는 그 프레임 동안 맡은 값을 쓴다.

UE와의 차이(6.2절):
- UE 권한 쪽 `GetGravityZ`는 부를 때마다 `GlobalGravityZ`를 다시 읽는다. `bWorldGravitySet`은 복제 클라이언트(`OnRep_WorldGravityZ`)에서만 서고 `RewindForReplay`에서 지워진다.
- UE KillZ 판정·`FixupDeltaSeconds`는 부를 때 WorldSettings를 읽는다.
- 그래서 UE는 같은 프레임 안 쓰기가 바로 들어온다. Rocks는 다음 Tick부터다(같은 프레임 반영이 필요하면 4항).

유효 WorldSettings가 없으면 3.2절 표의 기본값이다. 이런 때는 Initialize 안의 설정 spawn 전과 전체 정리(EndPlay·Shutdown·초기화 실패 되돌림) 뒤뿐이다. 중력은 3.4.3절의 프로젝트 기본이다.

비정상 값 처리(Warning은 `WorldSettings {Field} value {Value} is invalid; using {Used}`, 같은 필드가 같은 비정상 값으로 이어지는 동안 한 번):
- 비유한 값은 그 필드만 3.2절 표 기본으로 쓴다:
  - `killZ`는 늘 본다.
  - `globalGravityZ`는 `overrideWorldGravity`가 켜졌을 때만 본다(꺼져 있으면 읽지 않는다).
  - 배율 범위 둘·`minUndilatedFrameTime`도 비유한 값이면 기본이다.
  - `maxUndilatedFrameTime`은 NaN만 해당한다(+∞는 정상 — "자르지 않음").
- 음수 시간 값(배율 범위 둘·delta 범위 둘)은 0으로 쓴다(UE `PostLoad`가 0으로 자른다).
- `minUndilatedFrameTime`이 게임 시계 상한 `TimeStepPolicy::MaxFrameDeltaSeconds`(60초)보다 크면 60으로 쓴다(UE에는 상한이 없다 — 6.2절. 이보다 큰 최소 프레임 시간은 배율과 곱해 게임 시간을 넘치게 할 수 있다).
- 순서: 비유한 판정이 먼저, 그다음 음수 판정, 그다음 상한 판정이다. 그래서 `maxUndilatedFrameTime`의 −∞는 음수라 0이다.
- 편집기는 `ClampMin = 0`으로 막는다. 이 규칙은 코드의 쓰기를 위한 것이다(스크립트는 ScriptReadOnly).

### 3.4.3 중력(WT5b, ERD82 개정)

`World::GravityZ()`는 맡아 둔 값이다:
- `overrideWorldGravity`면 `globalGravityZ`.
- 아니면 프로젝트 기본:
  - 물리 장면이 있으면 `PhysicsScene::DefaultGravityZ()`. 프로젝트 물리 설정 `defaultGravityZ`이고, 장면을 만들 때 정해져 적용 중인 값과 따로다.
  - 물리 장면이 없으면 `DefaultGravityZ`(−980).

World는 물리 장면이 적용 중인 값을 읽지 않으므로 순환이 없다.

장면에 넘기기:
- 다시 읽은 값이 맡던 값과 다르면 World가 `PhysicsScene::SetGravityZ(value)`를 부른다.
- 접점을 꽂을 때는 값이 같아도 한 번 부른다(장면이 다른 World에서 왔을 수 있다).
- 실제 순서:
  1. `SetPhysicsScene`은 Created 상태를 거부한다.
  2. Initialize는 persistent 설정을 spawn한 뒤(다시 읽기 — 장면 없음, −980 또는 override) Subsystem을 초기화한다.
  3. 물리 World Subsystem이 접점을 꽂는다(다시 읽기 — `DefaultGravityZ` 또는 override, `SetGravityZ` 한 번).
  4. 정리(TearingDown)는 설정 Actor를 먼저 지운다(3.4.2절 5항 — 기본값, 중력은 장면 `DefaultGravityZ`). 그 뒤 접점을 빼면 다시 읽어 −980이 된다.
  5. 초기화 실패 되돌림은 모든 Actor를 정리하고(5항 다시 읽기) 접점을 직접 지운 뒤 값을 기본으로 되돌린다(Shutdown 뒤와 같다).
- 장면은 다음 step부터 그 값을 쓴다.
- 잠든 body를 깨우지 않는다(UE Chaos는 solver 중력 가속도만 바꾸고, Jolt `PhysicsSystem::SetGravity`도 같다). 깨워야 하는 게임은 body를 직접 깨운다.
- UE는 프레임마다 World 중력을 장면에 넘긴다(`SetUpForFrame`). 값은 같고 넘기는 때만 다르다(6.2절).

`PhysicsScene` 인터페이스(World 모듈)에 다음을 더한다(요청 WTR3):
- `virtual double DefaultGravityZ() const noexcept = 0`.
- `virtual void SetGravityZ(double gravityZ) noexcept = 0`.
- `GravityZ()`는 적용 값이다(마지막 `SetGravityZ`, 처음에는 `DefaultGravityZ`).

Jolt 장면 구현도 WT5b 커밋이 함께 한다. 작은 접점이라 이 단계에서 넣는다(물리 세션 확인 — 겹치는 작업 없음).

`MovementComponent::GravityZ`·`PhysicsVolume::GravityZ`·천의 문맥 중력은 지금처럼 `World::GravityZ`다.

### 3.4.4 KillZ·월드 경계(WT5c)

`HalfWorldMax`는 UE `HALF_WORLD_MAX` = `UE_LARGE_HALF_WORLD_MAX`, 곧 4,398,046,511,104 cm다(`EN/Public/EngineDefines.h:41–57`). "경계 밖"은 경계 상자(`SceneComponent::Bounds`)가 어느 축에서든 ±`HalfWorldMax`를 넘는 것이다. 상수와 판정 함수 `IsOutsideWorldBounds(bounds)`는 `World/WorldSettingsValues.h`에 둔다.

**경계 검사 켬**(UE `AreWorldBoundsChecksEnabled`) = `World::AreWorldBoundsChecksEnabled() const` = World 값 `enableWorldBoundsChecks` && !CVar `world.bounds.disable_checks`:
- CVar는 bool, 기본 거짓, 도움말 "Ignores all world bounds checks when true (UE WorldBounds.DisableChecks)."다. 이름은 CVar 이름 규칙(소문자 점 경로 — CVarSystem 4절)을 따른다.
- 공개 함수 `RegisterWorldBoundsSettings(context)`(`World/WorldBoundsSettings.h`)가 콘솔 영역 `world`와 함께 등록한다. World 모듈 설정 등록(`RegisterSettings`)이 부르고, 설정 문맥을 받은 `World::Initialize`도 CVar 범위를 만든 뒤 그 문맥에 부른다(같은 핸들 재등록은 멱등 — 호스트 없이 직접 만든 문맥(시험·도구)도 판정이 미등록 CVar 읽기 Fatal에 걸리지 않는다. GameInstance가 `input.*`를 다시 등록하는 것과 같은 방식). 영역이 이미 있으면 성공이다.
- World의 CVar 범위로 읽는다(`CVarScope`). 설정 문맥 없는 World는 기본값이다.
- 아래 "경계 검사가 꺼짐"은 모두 이 값이다.

**`Actor::CheckStillInWorld() → bool`**(UE `AActor::CheckStillInWorld`, `ScriptCallable`)은 다음 순서로 본다:
1. 파괴 대기거나 World 밖이면 거짓.
2. 경계 검사가 꺼졌으면 참.
3. root 컴포넌트가 없으면 참(위치가 없다 — UE는 원점을 위치로 본다, 6.2절).
4. root 위치 Z < `killZ`면 `FellOutOfWorld()`를 부르고 거짓.
5. root 경계가 밖이면:
   1. Warning 한 줄(`{Actor} is outside the world bounds`).
   2. `OutsideWorldBounds()`.
   3. `SetActorEnableCollision(false)`·`DisableComponentsSimulatePhysics()`. UE와 같이 파괴 요청 뒤에도 부른다. 파괴는 안전 지점까지 미뤄지므로 안전하다.
   4. 거짓.
6. 그 밖은 참.

UE는 root가 등록됐을 때만 경계를 본다. Rocks 컴포넌트는 World 장부에 있으면 늘 등록 상태라 조건이 없다.

**`virtual void FellOutOfWorld() noexcept`**(UE `FellOutOfWorld(const UDamageType&)`):
- 기본: `DisableComponentsSimulatePhysics()` → `SetActorHiddenInGame(true)` → `SetActorEnableCollision(false)` → `DestroyActor`(UE와 같은 순서).
- 피해 형 인자(`killZDamageType`)는 피해 시스템 단계가 더한다(3.2절 표).
- `PlayerController` 재정의는 빈 것이다(UE와 같다 — Controller는 위치로 죽지 않는다).

**`virtual void OutsideWorldBounds() noexcept`**: 기본은 `DestroyActor`다(UE와 같다).

**`Pawn::OutsideWorldBounds` 재정의**(UE `APawn::OutsideWorldBounds`):
- 다시 들어오면 아무것도 하지 않는다(처리 중 표지 — UE `bProcessingOutsideWorldBounds`, 영속하지 않음).
- Controller가 `PlayerController`가 아니면(없음 포함) `DestroyActor`.
- 아니면:
  1. Controller에서 뗀다(UE `DetachFromControllerPendingDestroy`). Controller가 이 Pawn을 조종 중이면 `PawnPendingDestroy`를 부른다. Rocks `PawnPendingDestroy`가 `UnPossess`(Controller·Pawn 양쪽 연결 해제)까지 하므로, UE가 그 뒤에 조건 없이 부르는 `UnPossess`·`SetController(nullptr)`와 결과가 같다.
  2. `TurnOff()`.
  3. `SetActorHiddenInGame(true)`.
  4. `SetLifeSpan(Clamp(initialLifeSpan, 0.1, 1))`.

**권한:** UE는 권한 없는 Actor(복제 프록시)를 검사하지 않는다(캐릭터 호출처는 권한 조건, 컴포넌트 판정은 조건 없음). Rocks는 네트워크 단계 전이라 모든 World가 권한이고, 이 판정은 네트워크 단계가 더한다.

**컴포넌트 판정**(UE와 같이 이동 컴포넌트가 자기 판정을 가진다):

`virtual ProjectileMovementComponent::CheckStillInWorld()`·`virtual PathMoverComponent::CheckStillInWorld()`(UE와 같이 파생이 바꿀 수 있다):
1. 대상(`UpdatedComponent`)이 없거나 World 밖이면 거짓.
2. 경계 검사가 꺼졌으면 참.
3. 대상의 소유 Actor가 없거나 파괴 대기면 거짓.
4. PathMover만: `checkIfStillInWorld`가 거짓이면 참(UE `IT:386` — 이 자리다).
5. **소유 Actor** 위치(root) Z < `killZ`면 소유 Actor `FellOutOfWorld()`, 거짓. root가 없으면 이 항목을 건너뛴다.
6. **대상** 경계가 밖이면 Warning(`{Actor} is outside the world bounds`) → 소유 Actor `OutsideWorldBounds()` → `SetActorEnableCollision(false)` → 자기 `StopSimulating(빈 hit)`(발사체 `OnProjectileStop`, 경로 이동 정지 알림) → 거짓.
7. 참.

**호출처**(UE와 같은 자리, 거짓이면 그 일을 끝낸다):
- 발사체:
  - Tick 시작(대상·소유 확인 뒤, UE `PMC:177`).
  - `HandleBlockingHit` 시작(거짓이면 `Abort` — UE `:554`).
- 경로 이동:
  - Tick 시작(UE `IT:58`).
  - 벽 충돌 처리 시작(거짓이면 그 Tick 이동을 끝낸다 — UE `HandleHitWall` `:307`이 참을 돌려 멈춤).
- `CharacterMovementComponent`(Gameplay):
  - `PawnMovementComponent` 기반 Tick 뒤, 물리 시뮬레이션 중 건너뛰기 **전에** 소유 Pawn의 `Actor::CheckStillInWorld`를 부른다(UE `:1709–1714`).
  - UE는 비행 치트가 아니거나 시뮬레이션 중일 때다. Rocks에 치트가 없어 늘 부른다.
- `FloatingPawnMovement`(Spectator도 같은 Tick 몸통):
  - 지역 Controller 분기 안, 입력을 속도에 적용한 뒤·이동 전에 `LimitWorldBounds()`(UE `FPM:52`).
  - 경계 검사가 켜져 있고 대상 위치 Z < `killZ`면 속도 Z = min(최대 속도, killZ − Z + 2)이고 참, 아니면 거짓.
- 물리 body(요청 WTR3):
  - 자리: Physics의 PhysicsResults 엔진 단계(`PhysicsWorldSubsystem::ApplyResults`) 끝이다. 시뮬레이션 body 결과 반영과 end physics 콜백 뒤다. skeletal ragdoll은 end physics 콜백(`SkeletalMeshComponent::OnEndPhysics` — 루트 body 따라가기, UE `SyncComponentToRBPhysics` 자리)에서 결과를 받으므로 같은 단계다. 엔진 단계 `SkeletalPhysicsFinalize`는 쓰는 곳이 없다.
  - 결과를 컴포넌트에 쓰는 루프가 끝난 뒤(컴포넌트를 빌린 루프 밖) 부른다.
  - 모으는 Actor: 그 프레임에 결과를 받은 body의 컴포넌트 소유 Actor, end physics 콜백을 받은 컴포넌트 중 물리 시뮬레이션 중인 것의 소유 Actor. handle 순으로 정렬해 중복을 없앤다(호출 순서도 handle 순이다).
  - 파괴 대기 Actor는 건너뛰고 나머지에 `Actor::CheckStillInWorld`를 부른다.
  - UE는 장면 동기화 뒤(`PhysScene_Chaos.cpp:2708`)와 컴포넌트 동기화(`SyncComponentToRBPhysics`)에서 body·컴포넌트마다 부른다. Rocks는 Actor마다 한 번이다(6.2절). 파괴는 안전 지점까지 미뤄지므로, 첫 판정이 파괴를 요청하면 같은 Actor의 다음 판정은 1항에서 거짓이 되어 결과가 같다.

### 3.4.5 시간(WT5d)

**`World::SetTimeDilation(double dilation) → Result<double>`**(UE `AWorldSettings::SetTimeDilation`):
1. NaN이면 `InvalidArgument`이고 시계는 그대로다(UE `FMath::Clamp(NaN)`은 최댓값 — 6.2절).
2. 유효 `[minGlobalTimeDilation, maxGlobalTimeDilation]`로 UE 5.8 `FMath::Clamp` 규칙으로 자른다(`Max(Min(x, max), min)` — `UnrealMathUtility.h:592–595`). min > max면 늘 min이다.
   - 범위는 World가 맡은 값이다(UE는 부를 때 읽는다 — 6.2절). 이번 프레임에 쓴 범위는 다시 읽은 뒤부터 쓴다.
3. 그 값을 `GameClock::MaxTimeScale`(1000) 이하로 자른다.
4. `Clock().SetTimeScale`로 적용하고 실제 배율을 돌려준다.

게임 코드는 이 함수를 쓴다. `Clock().SetTimeScale`은 그대로 낮은 층이다(엔진·시험 — 배율 0 멈춤 포함). 유효 WorldSettings가 바뀌어도 지금 배율을 다시 자르지 않는다(UE와 같다).

스크립트 경로: World는 반사 클래스가 아니라 `ScriptCallable`을 달 수 없다. UE 블루프린트 경로도 정적 함수 `UGameplayStatics::SetGlobalTimeDilation`(→ `SetTimeDilation`)이다. Rocks의 대응은 Sparks 내장 시간 함수(ScriptRuntime 26.6절 `Time.*`)다(WTR6 — 구현됨, ScriptRuntime 개정 400): `Time.SetDilation(value: float): float`은 이 함수를 부르고 적용한 배율을 돌려준다(잘리면 이 함수의 Warning, NaN 인자는 fault `NonFinite`이고 시계는 그대로, 버리려면 `_ = Time.SetDilation(0.5);`). 읽기는 다른 `Time` 읽기와 같은 꼴의 읽기 전용 속성 `Time.Dilation: float`(`World::Clock().TimeScale()`)이다. 바뀐 배율은 다음 프레임 `Time.Delta`부터 보인다. 권한 검사는 없다(UE도 같다 — 복제·클라이언트 호출은 WTR4).

**프레임 delta 자르기**(UE `FixupDeltaSeconds`): `GameClock::SetGameFrameTimeRange(minSeconds, maxSeconds) → Result<void>`를 더한다.
- 인자:
  - `minSeconds`는 유한하고 [0, `TimeStepPolicy::MaxFrameDeltaSeconds`(60)], `maxSeconds`는 NaN이 아니고 0 이상이다(+∞ 허용). 어기면 `InvalidArgument`이고 범위는 그대로다. min 상한 때문에 게임 delta는 늘 60 × `MaxTimeScale` 이하다(자른 값은 min, unscaled delta(≤ 60), 그보다 작은 max 중 하나다).
  - min > max도 받는다. 자르기는 UE 5.8 `FMath::Clamp` 규칙(`Max(Min(d, max), min)` — min > max면 늘 min)이고 `GameClock::ClampGameFrameSeconds`가 공개한다(렌더 view delta도 쓴다 — UE `DeltaTimeSeconds`는 자른 값).
  - 기본 범위는 [0, +∞), 곧 자르지 않음이다(World 밖 시계). `SetGameFrameTimeRange(0, +∞)`가 기본으로 되돌린다.
- 게임 delta:
  - Clamp(unscaled delta, min, max) × scale이다(pause면 0).
  - UE는 배율을 곱한 delta를 배율을 곱한 범위로 자른다. scale > 0이면 Clamp(d·s, m·s, M·s) = s·Clamp(d, m, M)이고, scale 0이면 둘 다 0이라 값이 같다.
  - unscaled delta는 `TimeStepPolicy::maxFrameDeltaSeconds`로 자른 실제 delta다. 둘이 겹치면 게임 delta 상한은 작은 쪽 × scale이다.
- 0 delta: `Advance(0)`도 min으로 올라간다(UE와 같다 — `World::Tick(0)`은 min × scale만큼 게임 시간을 진행한다). 시간을 멈추려면 pause나 배율 0을 쓴다.
- 고정 스텝 accumulator는 자른 게임 delta를 받는다(지금처럼 가변 Update와 같은 값).
- 자르지 않는 것:
  - unscaled delta·실제 시간(UE `RealDeltaSeconds`).
  - 디버그 단일 스텝 delta(요청 값).
- `StepPlan`에 칸을 더하지 않는다. `clampedSeconds`는 지금처럼 실제 − unscaled(호스트 상한)다. 범위 자르기 양은 `deltaSeconds`와 `unscaledDeltaSeconds × timeScale`의 차이로 보인다.
- World는 3.4.2절의 다시 읽기마다 유효 `min/maxUndilatedFrameTime`으로 이 범위를 정한다.

### 3.4.6 WT5 시험

6.4절 WT5 항목에 더해 단계마다 다음을 본다.

**WT5a**(World 시험 `SceneFoundation_ActorHiddenInGame…`·`SceneFoundation_InitialLifeSpan…`·`WorldReflection_ActorFlag…`·`WorldReflection_LevelGraphRoundTrips…`·`LevelAdoption_RoundTrip…`, Physics 시험 `ActorCollisionFlag_`·`PhysicsOverlapEvent_ActorCollisionFlag…`, WorldIntegration 시험 `SkeletalPhysics_ActorCollisionFlag…`, Gameplay 시험 `PawnMovement_TurnOff…`):
- `SetActorHiddenInGame`:
  - 게임 World에서 모든 SceneComponent `IsVisible` 거짓, 컴포넌트마다 Render 상태 dirty 한 번, 되돌리면 참.
  - 편집 World에서는 `IsVisible`이 그대로.
  - 같은 값이면 효과 없음.
- `SetActorEnableCollision(false)`:
  - `TryResolveCollision`이 NoCollision, `ResolveOwnCollision`은 원래 값, 질의(line trace)가 맞히지 않음.
  - overlap 끝 이벤트, overlap 갱신은 맨 위 SceneComponent마다 한 번.
  - 시뮬레이션 중인 body: body handle이 그대로, 속도 유지, 바닥을 통과.
  - weld 부분·여러 컴포넌트 Actor에서 모두 필터 갱신. 꺼진 채 spawn해도 autoWeld 자식이 루트 body에 합쳐짐. skeletal 뼈 body가 끈 동안 충돌 설정을 바꿔도 남음.
  - 되돌리면 원래 값과 overlap 시작, 바닥에 다시 막힘.
  - 꺼진 채 spawn한 Actor도 body가 있고, 켜면 충돌.
- 편집 경로 쓰기(`hidden`·`actorEnableCollision`)·undo가 flush 때 같은 효과. Actor 장부 사본이 spawn·로드·setter·flush 뒤 필드와 같음.
- 저장·불러오기 왕복(세 필드).
- `initialLifeSpan`:
  - 시작 때 LifeSpan, `SetLifeSpan`이 필드를 씀(0 이하 포함, World 밖 포함), 비유한 값 거부.
  - 시작 전 `SetLifeSpan` 값이 시작 때 걸림, `pendingLifeSpans` 통계.
- `DisableComponentsSimulatePhysics`, Pawn `TurnOff`(충돌·이동 Tick·시뮬레이션 끔, 이동 정지).

**WT5b**(`WorldSettingsValues_`):
- 다시 읽는 때마다(주 편입·예약·해제·주 Level 내림) 새 값, listener가 새 값을 봄.
- 필드 쓰기는 다음 Tick에 들어오고 같은 Tick의 판정은 옛 값(Tick N 안의 쓰기는 N+1), `RefreshWorldSettingsValues`는 바로(시계 범위 넣기는 WT5d 시험).
- EndPlay·Shutdown 뒤와 초기화 실패 뒤는 기본값(override 설정 클래스로 확인), EndPlay는 listener에 알리지 않음.
- 비정상 값:
  - 비유한 값 각각 Warning 한 번과 기본 사용.
  - 음수 시간 값은 0.
  - `globalGravityZ` NaN은 override가 꺼져 있으면 Warning 없음.
  - `maxUndilatedFrameTime` +∞는 정상, NaN은 기본, −∞는 0.
- 중력:
  - override 켬·끔, 물리 장면 없음(−980)·있음(`DefaultGravityZ`).
  - Initialize 순서(설정 spawn 뒤 접점 꽂기, 같은 값도 `SetGravityZ` 한 번), 정리 때 떼면 −980.
  - 실제 Initialize 순서: override 설정 클래스 World에서 물리 Subsystem이 꽂은 Jolt 장면이 Initialize 직후 override 중력.
  - `SetGravityZ`가 값이 바뀔 때만 감.
  - `MovementComponent::GravityZ`와 발사체 낙하.
  - Jolt 장면: 다음 step부터 새 중력, 잠든 body는 그대로.

**WT5c**(Physics `KillZ_` — World 공개 API만 쓰는 Actor·이동 컴포넌트·물리 body 판정, Gameplay `KillZPawn_`, WorldIntegration `SkeletalPhysics_KillZ…`):
- Actor 판정:
  - KillZ 아래 → `FellOutOfWorld`(시뮬레이션·충돌 끔, 숨김, 파괴).
  - 경계 검사 끔(필드·CVar `world.bounds.disable_checks` 각각)이면 참, root 없음 참, 파괴 대기 거짓.
  - 경계 밖 → Warning·`OutsideWorldBounds`·충돌·시뮬레이션 끔.
- 컴포넌트 판정:
  - 발사체·경로 이동 각각 Tick 시작과 막는 hit에서.
  - 경계 밖이면 `StopSimulating` 알림 한 번.
  - 경로 이동 `checkIfStillInWorld` 끔이면 판정 없음.
- 호출처:
  - 캐릭터(시뮬레이션 중에도 판정).
  - Floating·Spectator `LimitWorldBounds`(속도 Z 보정, 경계 검사 끔이면 없음).
  - 물리 body·ragdoll(여러 body Actor가 한 번만 파괴, 파괴 대기 건너뜀).
- Pawn·PlayerController:
  - Controller 없는 Pawn과 AI Pawn은 파괴.
  - PlayerController Pawn은 떼기·`TurnOff`·숨김·LifeSpan(`initialLifeSpan` 0 → 0.1, 5 → 1).
  - 다시 들어오기 표지.
  - `PlayerController::FellOutOfWorld`는 파괴하지 않음.

**WT5d**(`WorldTime_`, Core `GameClock_`):
- `SetTimeDilation`: 범위 자르기, min > max(늘 min), 1000 위 자르기, NaN 거부, 유효 설정이 바뀌고 Tick이 돌아도 지금 배율 유지.
- `SetGameFrameTimeRange`:
  - 인자 검사(음수·NaN 거부, min 60 초과 거부, max +∞ 허용, min > max 받음 — 늘 min).
  - 배율 0이면 `Advance(0)`도 게임 delta 0·고정 스텝 0.
  - 자르기 × scale, pause 0, 고정 스텝 수가 자른 delta를 따름.
  - `Advance(0)`이 min × scale.
  - 단일 스텝·unscaled delta를 자르지 않음.
  - `maxFrameDeltaSeconds`가 `maxUndilatedFrameTime`보다 작을 때 작은 쪽.
- World Tick이 유효 범위를 씀(기본 0.0005·0.4), 다시 읽기·전체 정리(EndPlay·Shutdown) 때 범위를 넣음, `minUndilatedFrameTime` 60 초과는 60 + Warning.

## 3.5 AI 스위치(WT6)

`enableAiSystem`이 거짓인 맵에서는 AI가 시작되지 않는다. AI가 없는 맵(메뉴, 전시용 맵)에서 끈다.

UE 기준(5.8 — `A` = `Engine/Source/Runtime/AIModule/Private`):
- World는 초기화 때 `IsAISystemEnabled`가 참이면 `UAISystem`을 만든다(`E/Private/World.cpp:2066–2096·2491`). 편집기에서 필드를 바꾸면 `CreateAISystem`을 다시 부른다(`E/Private/WorldSettings.cpp:879–887`). 켜면 바로 생기고, 꺼도 이미 만든 것은 없애지 않는다.
- `UAISystem`이 없으면 behavior tree를 올리지 않고(`A/BehaviorTree/BehaviorTreeComponent.cpp:2718`), blackboard 초기화가 실패하고(`BlackboardComponent.cpp:120`), perception 등록과 환경 질의도 하지 않는다. `AAIController`의 이동과 StateTree는 `UAISystem`을 쓰지 않는다.

Rocks 규칙:
- 값은 World가 맡는다(`WorldSettingsValues::enableAiSystem` — 3.4.2절의 다시 읽는 때). 다만 **게임·Tryout World는 플레이 중에 고정한다**. Playing이 되기 바로 앞에 읽은 값이고, 그 뒤에는 유효 WorldSettings가 다른 객체로 바뀔 때(주 Level 편입·내림, 재생성)만 새로 읽는다. 플레이 도중 필드를 써도 절반만 켜진 AI가 생기지 않는다. 편집 World는 다시 읽을 때마다 따른다(EQS 시험용 Pawn).
- Subsystem은 스위치와 관계없이 만든다. World Subsystem은 맵을 읽기 전에 만들어지므로(4.4절) 그때는 맵의 값을 모른다.
- **새로 거는 길만 막는다.** 검사는 Subsystem의 진입 함수(`EnvQueryManager::PrepareQueryInstance`, `AiPerceptionSystem`의 listener·원천 등록과 소음·새 Pawn 통지)에 둔다. Subsystem을 직접 부르는 코드도 같은 답을 받는다. 다른 모듈의 코드는 `FindActiveAiSubsystem<T>(world)`(꺼진 World에서 null)를 쓴다. 해제·중단·조회와 이미 건 listener를 고치는 길은 막지 않는다. 플레이 중에 맵이 바뀌어 꺼져도 앞서 건 것을 고치고 풀 수 있다.
- 꺼진 동안 깨어난 component는 나중에 켜져도 스스로 다시 시작하지 않는다. 게임 코드가 `ConfigureSense`·`StartTree` 등을 부르면 그때 건다(perception은 감각을 모두 함께 건다). 맵을 옮기면 World를 새로 만들므로 보통은 이 일이 없다. 편집 World의 EQS 시험용 Pawn은 켜고 끄는 것을 바로 따른다.

| 일 | 꺼진 World에서 |
| --- | --- |
| `BehaviorTreeComponent` 트리 시작·하위 트리 | `NotReady`, Info 한 줄 |
| `BlackboardComponent::InitializeBlackboard` | `NotReady`, Info 한 줄. 이미 가진 값은 그대로다. 기본 에셋이 늦게 와도 같다 |
| perception component | listener로 등록하지 않는다(Warning 없음). 감각 조회는 된다 |
| 자극 원천 component | 자동 등록을 건너뛴다. 직접 부른 등록은 `NotReady`. 새 Pawn의 자동 등록도 없다 |
| 소음·피해·접촉 등 감각 사건 | 버린다 |
| 환경 질의 실행 | 무효 id나 null. Info를 World마다 한 번 남긴다(UE는 부를 때마다 Warning — StateTree처럼 스위치를 보지 않는 쪽이 되풀이해 낼 수 있다) |
| 게임플레이 디버거의 EQS·perception 항목 | `none` |

시험: `AiSystemSwitch_GatesNewWork`(켬·끔에서 같은 순서와 로그), `AiSystemSwitch_MapTurnsAiOffWhilePlaying`(플레이 중 끈 맵 편입 뒤 거부와 해제), `WorldSettingsValues_AiSwitchLatchesWhilePlaying`(플레이 중 고정, 맵 편입·내림, 편집 World).
