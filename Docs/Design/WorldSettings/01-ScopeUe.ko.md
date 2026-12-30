# WorldSettings — 1. 범위·UE 대조

[목차](README.ko.md)

## 1.1 범위

- **들어간다**: `WorldSettings` Actor 타입(World 모듈), Level마다 하나 규칙과 수리, 주 Level·유효 WorldSettings, 변경 알림, 클래스 설정(프로젝트 파생 클래스), 레벨 패키지 저장·열기·게임 로드·Tryout·쿠킹 규칙, 맵 열기의 Director 선택 순서, Strata World Settings 패널 요청, UE 필드 전부의 자리(3장).
- **필드 동작은 소비자 몫이다**: 필드 하나가 무엇을 바꾸는지(중력이 물리 장면에 어떻게 들어가는지, 리버브가 오디오에 어떻게 들어가는지)는 3장 표의 소비자 문서가 정하고 구현한다. 이 문서의 단계는 타입·규칙·편집기와, 이미 있는 엔진 런타임 소비자(Director — WT3, 중력·KillZ·시간 배율 범위 — WT5)까지다.
- **빠진다**: World Partition·스트리밍 설정(CR22), 네트워크 복제(Networking 단계 — 4.7절), 사전 계산 가시성·BSP·PhysX broadphase 등 Rocks에 없는 UE 기능의 필드(3.3절).

## 1.2 UE 5.8 구조

- **클래스**: `AWorldSettings : AInfo`(`EN/Classes/GameFramework/WorldSettings.h:362–363`). `UCLASS(config=game, notplaceable, hidecategories=(Actor, Advanced, Display, Events, Object, Attachment, Info, Input, Blueprint, Layers, Tags, Replication, LevelInstance), showcategories=(Rendering, WorldPartition, …))`다. root component·Sprite가 없고(`WorldSettings.cpp:84–85` `DoNotCreateDefaultSubobject(TEXT("Sprite"))`) Transform 함수를 숨긴다(`HIDE_ACTOR_TRANSFORM_FUNCTIONS` — 헤더 943행).
- **Level마다 하나**: `ULevel::WorldSettings`(`EN/Classes/Engine/Level.h:814` `UPROPERTY()`)와 `GetWorldSettings`·`SetWorldSettings`(`Level.h:1159–1161`). `SetWorldSettings`는 그것을 `Actors[0]`으로 옮기고 다른 WorldSettings를 `Destroy`한다(`EN/Private/Level.cpp:3597–3630`). `SortActorList`가 WorldSettings를 0번에 둔다(`Level.cpp:1278–1281`). 로드 뒤 멤버가 비면 `Actors[0]`에서 찾는다(`Level.cpp:1479–1481`).
- **World의 설정**: `UWorld::GetWorldSettings`는 `PersistentLevel`의 것이다(`EN/Private/World.cpp:6922–6950`). `bCheckStreamingPersistent`면 `ULevelStreamingPersistent` 하위 Level의 것을 쓴다(같은 곳). 하위 레벨(streaming)의 WorldSettings는 레벨 안에 남지만 쓰이지 않는다.
- **새 World**: `UWorld::InitializeNewWorld`가 `GEngine->WorldSettingsClass`로 spawn하고 이름을 클래스 이름으로 고정한다(네트워크 복제 이름 맞춤 — `World.cpp:2722–2733`).
- **수리**: `UWorld::RepairWorldSettings`(`World.cpp:2225–2297`)는 `PersistentLevel`만 본다(`:2227`). (1) 멤버가 비면 `Actors[0]`이 WorldSettings일 때만 그것을 쓴다, (2) 없거나 클래스가 설정 클래스와 다르면 설정 클래스로 새로 spawn하고 옛 것이 있으면 값을 `CopyPropertiesForUnrelatedObjects`로 옮긴 뒤 바꾼다(로그 없음), (3) 0번 밖의 WorldSettings는 Warning("Extra World Settings … Resave level" — `:2290`) 뒤 `Destroy`한다. 멤버가 비고 0번이 WorldSettings가 아니면 다른 자리의 것은 (2)에서 쓰이지 않고 (3)에서 지워진다(값이 사라진다). 부르는 곳(`RepairSingletonActors` 경유): `UWorld::PostLoad`(`World.cpp:1723`)와 `InitWorld`(`:2529–2532`) — 둘 다 `#if WITH_EDITOR` 안이다. 쿠킹 게임은 수리하지 않는다. 스트리밍 하위 레벨도 수리하지 않는다.
- **클래스 설정**: `UEngine::WorldSettingsClassName`(`EN/Classes/Engine/Engine.h:817–821`, `UnrealEngine.cpp:3708` `LoadEngineClass`). 프로젝트가 파생 클래스로 필드를 더한다.
- **편집기**:
  - 탭 "World Settings"(`ED/LevelEditor/Private/SLevelEditor.cpp:1246–1265` — 이름 칸 숨긴 Details 보기, 열 너비 0.5, `GetWorld()->GetWorldSettings()`), 맵이 바뀌면 대상을 바꾼다(`SLevelEditor.cpp:2148–2153`). 탭 등록·툴팁 `SLevelEditor.cpp:1660–1667`.
  - 명령 `WorldProperties` "World Settings"(`LevelEditorActions.cpp:4662`, 탭 열기 `:2868–2872`) — Settings 툴바 메뉴 "Game Specific Settings" 첫 항목(`LevelEditorToolBar.cpp:1744–1746`).
  - Blueprints 툴바 메뉴의 "World Override" 절에 GameMode 고르기(`LevelEditorToolBar.cpp:1998–1999`, 값 쓰기 `:964–972` — 트랜잭션 "Set Override Game Mode Class").
  - 아웃라이너는 WorldSettings를 보이지 않는다(`EN/Private/ActorEditorUtils.cpp:163`). World 줄을 두 번 누르거나 그 메뉴 "World Settings"로 탭을 연다(`ED/SceneOutliner/Private/WorldTreeItem.cpp:170–179, 255, 267–270`).
  - 선택·삭제·교체 불가(`IsSelectable` 거짓 — 헤더, `CanDeleteSelectedActor`·`CanReplaceSelectedActor` "Can't delete or replace a level's world settings." — `WorldSettings.cpp:68–78, 775–793`), label 편집 불가(`bActorLabelEditable = false` — `:152`).
  - 맵 검사: 유효 WorldSettings가 아니면 "Duplicate level info", 굽지 않은 객체가 있으면 "Maps need lighting rebuilt"(`WorldSettings.cpp:733–773`).
- **편집 후처리**: `PostEditChangeProperty`가 값을 자르고(라이트맵 atlas 크기 2의 거듭제곱 512–4096, Lightmass 값 범위 — `:853–937`), 오디오 기본값·내비게이션 설정이 바뀌면 그 시스템에 다시 건다(`InternalPostPropertyChanged` `:951–1023`). undo·redo도 같은 후처리를 부른다(`PostTransacted` `:939–949`).
- **런타임**: `GetGravityZ`(`:290–299` — `bWorldGravitySet`이 서지 않았으면 부를 때마다 `bGlobalGravitySet ? GlobalGravityZ : UPhysicsSettings::DefaultGravityZ`를 `WorldGravityZ`에 다시 쓴다. `bWorldGravitySet`은 클라이언트 복제 `OnRep_WorldGravityZ`에서만 선다 — `:309–312`), 시간 배율 `GetEffectiveTimeDilation`·`SetTimeDilation`(범위로 자름)·`FixupDeltaSeconds`(헤더 `:860–866`, `.cpp:334–361`), `NotifyBeginPlay`·`NotifyMatchStarted`(`:363–386`), 오디오 기본값을 `PostRegisterAllComponents`에서 건다(`:247–256`).
- **복제**: `bReplicates`·`bAlwaysRelevant`(`:121–124`), 복제 필드 `PauserPlayerState`·`TimeDilation`·`CinematicTimeDilation`·`WorldGravityZ`·`bHighPriorityLoading`·`NaniteSettings`(`:388–402`).

## 1.3 Rocks 현재 상태

- `World`는 `Initialize`에서 persistent Level을 스스로 만든다. 그 Level은 저장하지 않는다. 레벨 패키지는 `AdoptLevel`로 **서브 Level**로 편입한다(엔진 런타임 29장 — "persistent는 아니며"). 편집기 레벨 열기(`LevelAssetsEditor::OpenLevel`), Tryout 복제(`AdoptTryoutLevel`), 런타임 `LevelLoader`가 모두 이 길이다. 그래서 UE "persistent Level의 WorldSettings"를 그대로 옮길 자리가 없다 → 주 Level(2.4절).
- `World::Settings()`는 설정 문맥이다(UE `GetDefault<>` 대응). 레벨에 저장되는 값이 아니다.
- 게임 맵 열기(`GameInstance::OpenWorldNow`)는 Director를 **populate(배치 Actor 편입) 전에** 만든다(엔진 런타임 21.2절 6·7단계). UE는 맵 패키지를 읽은 뒤 `SetGameMode`가 그 WorldSettings의 GameMode override를 읽고, 그다음 `InitializeActorsForPlay`가 배치 Actor를 초기화한다. Rocks에서 맵 WorldSettings의 Director override를 읽으려면 맵 열기를 "본문 준비 → Director → 편입"으로 나눠야 한다(4.4절).
- 기다리는 소비자(다른 문서가 "WorldSettings가 생기면"으로 남긴 것): Director override(엔진 런타임 19장), 중력 override(26·34장 ERD82), KillZ·월드 경계(34장 34.10절 1 — 3.4.4절), 시간 배율 범위(5장 — UE 필드가 WorldSettings에 있다), 기본 리버브·안팎 기본값·기본 사운드 믹스(오디오 3.15·3.43절), 레벨 굽기 설정(Ignis 4.2절).
- Ignis 14.1절이 적은 "World 후처리 기본값(28장 ERD57)"은 WorldSettings 소비자가 아니다. 28장의 "World 설정"은 World 모듈의 `PostProcessSettings` struct를 뜻하고, UE `AWorldSettings`에도 후처리 필드가 없다. 시네마틱 카메라 프리셋(37장)은 이미 프로젝트 설정 `CinematicCameraSettings`(World 모듈)다(UE `UCineCameraSettings`도 프로젝트 설정). Ignis 14.1절을 고친다(6.5절).
