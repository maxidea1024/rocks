# WorldSettings — 6. 결정·단계

[목차](README.ko.md)

## 6.1 결정

| ID | 결정 | 버린 안 |
| --- | --- | --- |
| WTD1 | **주 Level**(`LevelAdoptOptions::main`)과 편입 전 **예약**(`ReserveMainLevel`)으로 UE persistent Level의 WorldSettings 자리를 만든다. 유효 = 예약 → 주 → persistent(2.4절) | 맵을 persistent Level로 편입: World가 persistent Level을 시작 때 만들고 GameDirector·실행 중 Actor가 그곳에 사는 기존 구조(엔진 런타임 29장)를 뒤집는다. 처음 편입한 Level을 주로 봄: 레벨 인스턴스·편입 순서에 따라 설정이 바뀐다 |
| WTD2 | 이름은 `WorldSettings`(UE 탭 이름 "World Settings"와 같고 World·Settings 모두 Rocks 일반 용어). World 접근자는 `WorldSettingsActor`. 문서는 "World 설정"이라고 줄이지 않는다 | `LevelSettings`: 탭 이름(UE 배치 그대로 — Strata 20장)과 어긋나고 효과는 World 전체다. 접근자 `Settings`: 설정 문맥과 겹친다 |
| WTD3 | Level에 저장 필드를 더하지 않고 편입 때 `actors`에서 찾는다. 편집 World는 0번에 둔다 | UE처럼 `Level::worldSettings` 저장 필드: 같은 사실이 두 값이 되어 어긋날 수 있다(UE도 `Actors[0]`으로 다시 맞춘다) |
| WTD4 | 맵 열기를 prepare(Commit·예약) → Director → populate(편입)로 나눈다(4.4절) | Director 뒤 populate 유지: 맵 Director override를 읽을 수 없다. 본문을 따로 훑어 값만 미리 읽기: 같은 값을 두 길로 읽는다. `LevelAsset`에 override 사본: 값이 둘이 된다 |
| WTD5 | UE `config` 필드 기본값은 클래스 기본값이다. 프로젝트별 기본은 파생 클래스로 바꾼다 | 프로젝트 설정 층에서 WorldSettings 기본을 덮기: 레벨에 저장된 값과 설정 기본의 차이 저장 규칙이 하나 더 생긴다. UE `config` 덮기는 CDO 값을 바꾸는 것이라 Rocks 클래스 기본값 레코드와 같은 일이고, 파생 클래스가 그 일을 한다 |
| WTD6 | transient 실행 상태(시간 배율·현재 중력·pause 주체·복제 시청자)는 WorldSettings에 두지 않고 그 상태의 시스템이 갖는다 | UE처럼 WorldSettings에 둠: Rocks는 게임 시계·World가 이미 그 상태를 갖는다(엔진 런타임 5장). 두 곳이 되면 어긋난다 |
| WTD7 | 잘못된 클래스·에셋 값(형 불일치, 클래스 설정 해석 실패)은 실패와 Error다. 오류 코드는 기존 규칙(ERD134·`SpawnDirector`)대로 `InvalidArgument`다. 다음 순위·기본 클래스로 조용히 대신하지 않는다 | UE의 `TSubclassOf` 형 보장은 Rocks `ClassRef<Actor>`(낮춘 형)에 없으므로 쓰는 쪽 검사가 필요하다. 조용한 대체는 금지 규칙이다 |
| WTD8 | 수리는 편집 World가 레벨을 열 때만, 편입 **전** 본문에서 한다(없음 → 만듦, 여럿 → 첫 것만, 0번 아님 → 옮김, 클래스 다름 → FieldId로 값 옮겨 교체). 게임·Tryout은 수리하지 않고 쿠킹·복제 검사가 위반을 실패로 막는다(UE 쿠킹 게임과 같다). 값을 잃는 교체면 읽기 전용으로 연다 | 모든 World에서 편입 중 수리: UE는 편집기에서만 수리하고, 쿠킹 본문 검사(`CorruptData`)와 부딪치며, 편입 중 spawn은 `AdoptLevel` 원자 계약을 깬다. 수리 없이 실패: UE에서 옮긴 데이터·설정 클래스를 바꾼 프로젝트가 레벨을 못 연다 |
| WTD9 | 필드는 소비자 단계가 동작과 함께 더한다. 자리(이름·형·기본·범주)는 3장이 확정한다 | 모든 UE 필드를 지금 더함: 읽는 쪽 없는 값이 저장·편집된다 |
| WTD10 | 단계 코드는 WT다. Ignis 14.1절의 "WS"를 WT로 바꾼다 | WS: Strata 40장 단계 WS1(편집 World subsystem)과 겹친다 |
| WTD11 | 맵 열기의 편입 전 본문은 move-only `PreparedLevel`이 소유하고, 쿠킹 맵은 `LevelLoader::PrepareLevelNow`로 동기 준비한다(4.4절) | 맨 Level handle만 넘김: root·stage·lease·옵션의 소유가 없어 편입·실패 정리를 할 수 없다. 비동기 로더로 맵 열기: `OpenWorldNow`가 동기 계약이다(UE `LoadMap`도 동기) |
| WTD12 | Director 순위는 UE대로 여는 쪽 지정(`MapDesc::directorType`·URL) → 맵 `directorOverride` → 접두 별칭 → 프로젝트 기본 → `GameDirector`, override hook은 raw 기본으로 떨어지면 부르지 않는다(4.4절) | 맵 값이 여는 쪽 지정보다 앞: UE와 반대다(엔진 런타임 19.1절의 옛 서술도 고친다) |
| WTD13 | AI 스위치는 Subsystem을 만들지 않는 것이 아니라 새로 거는 길을 막는다. 플레이 중에는 고정한다. `aiSystemClass`는 두지 않는다(3.3·3.5절) | Subsystem 생성 판정(`shouldCreate`)에서 막기: 맵을 읽기 전이라 값을 모른다. 프레임마다 따르기: 플레이 도중 절반만 켜진 AI가 생긴다 |

## 6.2 UE와 다른 점

| 항목 | UE | Rocks | 까닭 |
| --- | --- | --- | --- |
| World 설정이 되는 Level | persistent Level | 주 Level(예약 포함), 없으면 persistent Level | WTD1 |
| Level의 WorldSettings 기록 | `ULevel::WorldSettings` 저장 + `Actors[0]` 보조 | 편입 때 찾음, 0번 순서만 저장 | WTD3 |
| 수리 대상 | 편집기 빌드의 persistent Level만(`#if WITH_EDITOR`, `:2227`) | 편집 World가 여는 모든 레벨 본문(주·하위·인스턴스), 편입 전 | 저장되는 모든 레벨이 4.2절 검사를 통과해야 한다 |
| 수리 로그 | Extra 경우만 Warning, 없음·클래스 다름은 로그 없음 | 넷 모두 Warning(0번 옮김만 없음) | 다시 저장할 이유를 알린다 |
| 0번에 없는 WorldSettings | 멤버가 비면 새 기본값으로 만들고 옛 것을 지운다(값 사라짐) | 첫 것을 0번으로 옮겨 보존 | 값을 잃지 않는다 |
| 쿠킹 게임의 위반 | 수리 없음(`check` 실패) | `CookedLoad` 검사 `CorruptData` | 정해진 실패 |
| 클래스 교체 값 옮기기 | 속성 이름으로(`CopyPropertiesForUnrelatedObjects`) | FieldId로, 버린 필드 수를 알림 | 안정 ID가 있다. 잃는 값을 알린다 |
| config 기본값 | `BaseGame.ini`·프로젝트 ini | 클래스 기본값, 파생 클래스 | WTD5 |
| transient 상태 | WorldSettings 필드 | 게임 시계·World·각 시스템 | WTD6 |
| GameMode override 형 | `TSubclassOf<AGameModeBase>` | `ClassRef<Actor>` + 기반 거름 + 열 때 검사(실패 `InvalidArgument`) | World가 Gameplay를 모른다(의존 방향), WTD7 |
| 중력 기준 | `GetGravityZ`가 override 또는 `UPhysicsSettings::DefaultGravityZ`, 프레임마다 장면에 넘김 | `World::GravityZ` = override 또는 프로젝트 물리 설정 `DefaultGravityZ`, 물리 장면이 그 값을 받는다(바뀔 때·접점 꽂을 때) | 같은 값, 넘기는 때만 다르다(WT5b·WTR3) |
| WorldSettings 값이 들어오는 때 | 권한 쪽은 부를 때마다 WorldSettings를 읽는다(`bWorldGravitySet`은 복제 클라이언트만) | World가 맡아 두고 유효 바뀜·접점 바뀜·프레임 시작(편집 flush 뒤)·명시 호출에 다시 읽는다 | 필드가 공개 멤버라 쓰기를 알림으로 받을 수 없다. 한 규칙으로 모든 쓰기 길을 같은 때에 반영한다(3.4.2절) |
| WorldSettings 없는 World의 중력 | `UWorld::GetGravityZ`가 0(`World.cpp:6998–7002`) | 프로젝트 기본(Initialize 뒤엔 늘 유효 설정이 있다) | Initialize 전 값을 0으로 두면 이동 컴포넌트가 잘못 뜬다 |
| root 없는 Actor의 KillZ | 원점을 위치로 보고 판정 | 판정하지 않음(참) | 위치 없는 Actor(Controller·관리자)가 KillZ > 0 맵에서 죽지 않게 |
| `minUndilatedFrameTime` 상한 | 없음 | 게임 시계 상한 60초(넘는 WorldSettings 값은 60 + Warning, 시계 setter는 거부) | 최소 프레임 시간 × 배율이 게임 시간을 넘치게 하지 않는다 |
| 배율 setter의 스크립트 경로 | `UGameplayStatics::SetGlobalTimeDilation`(블루프린트 정적 함수) | Sparks 내장 `Time.SetDilation`(WTR6 — World는 반사 클래스가 아니다) | 같은 자리(정적 함수 묶음)다 |
| pause 중 `tickWhenPaused` delta | 배율을 곱하고 자른 `DeltaSeconds` | unscaled delta(자르지도 곱하지도 않음 — 엔진 런타임 5.1절) | pause 중 Tick은 실제 시간을 따른다(엔진 런타임 결정) |
| 디버그 단일 스텝 delta | 보통 Tick이라 `FixupDeltaSeconds`를 거침 | 요청한 delta 그대로 | 디버거가 정한 길이를 지킨다 |
| `SetTimeDilation`이 보는 범위 | 부를 때 `Min/MaxGlobalTimeDilation`을 읽음 | World가 맡은 값(다시 읽은 뒤부터) | 3.4.2절 한 규칙(같은 프레임 반영은 `RefreshWorldSettingsValues`) |
| `SetTimeDilation(NaN)` | `FMath::Clamp`가 최댓값 | `InvalidArgument`, 시계 그대로 | 잘못된 값을 조용히 바꾸지 않는다 |
| Actor 충돌 표지와 body | body를 만들 때 owner 표지를 봄 — 꺼진 채 등록된 컴포넌트는 body가 없고, 표지를 켜도 필터만 갱신해 body가 생기지 않는다 | body 구조(만들기·weld)는 컴포넌트 자기 값으로 정하고 Actor 표지는 필터만 바꾼다 | 꺼진 동안 결과는 같고, 켰을 때 충돌이 돌아온다. UE는 꺼진 채 등록하면 weld도 하지 않는다(3.4.1절) |
| 비정상 WorldSettings 값 | `PostLoad`가 음수 시간 값을 0으로 자르고 그 밖은 그대로 쓴다 | 음수 시간 값은 0(같다), 비유한 값은 그 필드 기본 + Warning | 코드가 쓴 NaN이 시계·판정을 망가뜨리지 않게(3.4.2절) |
| `CheckStillInWorld` 재정의 | Actor·발사체·경로 이동 모두 virtual | 발사체·경로 이동은 virtual, Actor는 아니다(`ScriptCallable` 반사 함수) — 판정 결과는 `FellOutOfWorld`·`OutsideWorldBounds` 재정의로 바꾼다 | 스크립트 호출 함수 하나로 두고, 파생이 바꿀 자리는 hook이다 |
| KillZ 볼륨 | `AKillZVolume`이 들어온 Actor에 `FellOutOfWorld` | 없음(볼륨 종류를 더하는 단계 몫) | WT5c는 WorldSettings 값의 판정만 |
| 물리 body KillZ 판정 | 장면 동기화 뒤 body마다, `SyncComponentToRBPhysics`에서 컴포넌트마다 | 결과 루프 뒤 Actor마다 한 번 | 첫 판정이 파괴를 요청하면 다음 판정은 거짓이라 결과가 같다(3.4.4절) |
| 중력 바뀜과 잠든 body | Chaos solver 가속도만 바뀜 | 같음(Jolt `SetGravity`) | 같다 |
| 맵 열기 순서 | 읽기 → SetGameMode → 초기화 | prepare → 예약 → Director → 편입 | 같은 효과를 Rocks 편입 구조로 낸다(WTD4) |
| 복제 | WorldSettings Actor가 상태 필드를 복제 | 상태를 가진 시스템이 복제, Actor 짝은 Networking 문서 | WTD6 |
| 넣지 않는 필드 | — | 3.3절 | Rocks에 없는 기능 |

## 6.3 단계

| 단계 | 내용 | 선행 | 시험 |
| --- | --- | --- | --- |
| WT1 | World: `WorldSettings` 클래스(필드 없음 — WTD9), Actor 성질(2.2절), Level 레코드 handle·편집 0번·내부 0번 spawn, persistent Level·편집 `CreateLevel` WorldSettings, `AdoptLevel` 편입 규칙(2.3절), 주 Level·예약·유효 접근자·주 Level 파괴 요청, 파괴 경로 표·재생성 handle 갱신(2.5절), `RepairLevelWorldSettings`, WorldSettings listener(`AddWorldSettingsListener`), `WithWorldSettings`, `WorldClassesSettings`·`WorldDesc::worldSettingsType`·`WorldCreateDesc::worldSettingsType`·Engine 해석(시작 단계 `WorldClasses`·`Engine::WorldSettingsClass`), LevelEditor 아웃라이너 숨김·레벨 선택 명령 제외(5.3절 — 편집 Level 0번에 생기므로 함께) | — | 아래 6.4절 WT1 |
| WT2 | LevelAssets: `NewLevelAsset`(설정 클래스·Registry 인자)·새 레벨의 WorldSettings, `ValidateLevelForSave` 규칙(저장·쿠커·`CookedLoad`·Tryout 복제 — 4.2절), `LevelBodyAdoptChecks::repairWorldSettings`와 편집 열기 dirty·읽기 전용(4.3절), `OpenLevel`·Tryout 편입의 `main`, `PreparedLevel`·`PrepareLevelBody`·`AdoptPreparedLevel`(`AdoptLevelBody`를 둘로), `LevelLoader::PrepareLevelNow`·`LevelLoadOptions::main` | WT1 | 6.4절 WT2 |
| WT3 | Gameplay: `MapDesc::prepare`·populate의 `PreparedLevel` 인자, `OpenWorldNow` 순서·실패 정리(4.4절), 필드 `directorOverride`와 Director 우선순위(override hook 조건 포함 — WTD12). EditorBackend Tryout을 prepare·populate로 나눔(요청 WTR2 — Strata 합의 뒤) | WT2 | 6.4절 WT3 |
| WT4 | Strata: World Settings 패널·여는 길(아웃라이너 World 줄 새로 만들기 포함)·선택 API 거부·삭제·교체 거부·Inspector 객체 후보 제외·World Override 메뉴(5장, 요청 WTR1 — Strata 세션) | WT1·WT2, World Override 메뉴만 WT3(`directorOverride` 필드) | Strata self-test·화면 확인 |
| WT5a | World·Gameplay: Actor 필드 `hidden`·`actorEnableCollision`·`initialLifeSpan`과 `SetActorHiddenInGame`·`SetActorEnableCollision`·`DisableComponentsSimulatePhysics`, 실효 가시성·충돌, Component `OnActorEnableCollisionChanged`, Pawn `TurnOff`(3.4.1절) | WT1 | 3.4.6절 WT5a |
| WT5b | World: `WorldSettingsValues`와 다시 읽는 때, 중력(`World::GravityZ` = 유효 WorldSettings `overrideWorldGravity` ? `globalGravityZ` : 프로젝트 물리 설정 `DefaultGravityZ` — 물리 장면 값을 읽지 않는다), 물리 장면 접점 `DefaultGravityZ`·`SetGravityZ`와 Jolt 구현(WTR3·ERD82 개정, 3.4.2·3.4.3절) | WT1 | 3.4.6절 WT5b |
| WT5c | World·Gameplay: `Actor::CheckStillInWorld`·`FellOutOfWorld`·`OutsideWorldBounds`, 발사체·경로 이동 컴포넌트 판정, 캐릭터·Floating 호출처, Pawn·PlayerController 재정의, 물리 body 판정(WTR3, 3.4.4절) | WT5a·WT5b | 3.4.6절 WT5c |
| WT5d | Core·World: `GameClock::SetGameFrameTimeRange`, `World::SetTimeDilation`(3.4.5절) | WT5b | 3.4.6절 WT5d |
| WT6 | World·Ai: 필드 `enableAiSystem`, `WorldSettingsValues::enableAiSystem`, `IsAiSystemEnabled`·`FindActiveAiSubsystem`(3.5절) | WT5b | 3.5절 |
| WT7 | World·Navigation: 필드 `navigation`(`WorldNavigationSettings`), 맵별 agent·끄기·정적 전용·클라이언트([Navigation 12장](../Navigation/12-MapConfig.ko.md) NV12a) | WT6 | Navigation 12.9절 |

- Ignis IG3(`BakeScene` 추출이 `lightBakeSettings`를 읽음)의 선행은 WT1·WT2다. 필드 `lightBakeSettings`·`forceNoPrecomputedLighting`·`forceVolumeLightmapsOnly`는 IG3가 더한다. WT4(패널)는 IG3 시험의 선행이 아니다(시험은 경로 쓰기로 값을 넣는다).
- 오디오·렌더러·Polyte·AI·내비게이션·Networking·스트리밍 필드는 3장 표의 그 단계가 더한다.

## 6.4 시험

- **WT1**(World 시험 `WorldSettings_` 접두):
  - persistent Level에 하나 생김, 형은 `worldSettingsType`, 맵 없는 World의 유효 것.
  - 주 편입 → 유효 바뀜 + 이벤트 한 번, 둘째 주 편입 `AlreadyExists`, 주 Level 파괴 → persistent 것으로 돌아옴 + 이벤트.
  - 예약: 유효가 예약 Level의 것, 편입 시 풀림(이벤트 없음), 해제·편입 실패 시 되돌아옴, 예약 중 다른 주 편입 `AlreadyExists`, WorldSettings가 하나가 아닌 Level 예약 `InvalidArgument`.
  - 편입 규칙: 둘 이상 `InvalidArgument`(아무것도 바꾸지 않음), 없는 비주 Level 편입은 null, 없는 주 편입 `InvalidArgument`, 게임 World persistent 것이 `spawnedActors`에 있어도 handle이 맞음.
  - `RepairLevelWorldSettings` 넷(없음·여럿·0번 아님·클래스 다름 — FieldId로 옮긴 값·Guid·label 이어받음·버린 필드 수 Warning)과 결과 구조, 게임 World `InvalidArgument`, 지운 것이 레코드·`FinishSpawning`을 받지 않음, 주 편입에서 WorldSettings가 먼저 `FinishSpawning`(Awake 안에서 유효 것이 맵의 것임을 단언).
  - 파괴 경로: `DestroyActor`·`DestroyActor(hold)`·`DestroyActorFor` 거부 `InvalidArgument`, `DestroyLevel`은 함께 정리, 주 Level `DestroyLevel` 요청 즉시 유효 되돌아옴 + 이벤트·회수 전 새 주 편입 성공, 전체 정리 순서(게임 World `EndPlay` — 배치 Actor의 정리 hook은 맵의 것, 맵 WorldSettings의 정리 hook은 persistent 것을 봄, 정리 중 이벤트 없음, 끝나면 null).
  - 알림: listener 안에서 유효 것을 또 바꾸면 바깥 알림 뒤 한 번 더(이벤트 둘), listener 안의 `Shutdown`·listener 더하기 `Busy`.
  - 재생성: Sparks 파생 WorldSettings 재컴파일(`EndActorsForRegeneration` → `SpawnActorForRegeneration`) 뒤 Level 레코드 handle이 새 것·이벤트 한 번·자리 0번 유지, 새 것 생성 실패 시 다음 순위 + 이벤트.
  - 편집 `CreateLevel`은 0번에 하나, 게임 `CreateLevel`은 없음.
  - 하위 레벨 편입은 유효를 바꾸지 않음.
  - EditorTests: 아웃라이너 행·Actor 수, Select All·Invert 결과에 WorldSettings가 없음(`OutlinerModel_`·`LevelSelection_`).
  - 클래스 설정: 이름 해석, 파생 아님·추상 `InvalidArgument`, 없는 이름 `NotFound`(Engine 시작 실패).
- **WT2**(레벨 패키지 시험 `LevelPackage_WorldSettings` 접두):
  - 새 레벨에 하나·0번, 저장·다시 열기 왕복이 같은 byte.
  - 저장·쿠커 검사 위반(없음·둘·0번 아님) `InvalidArgument`, `CookedLoad` 위반 `CorruptData`(편입 안 함), Tryout 복제 위반 `InvalidArgument`.
  - 편집 열기 수리 → Warning·dirty(0번 옮김만이면 dirty만), 값 잃는 교체 → 읽기 전용, 수리 실패 → 열기 실패·객체 회수.
  - `NewLevelAsset`에 Sparks 파생 설정 클래스 → 그 클래스로 인코딩·다시 열기. Sparks 클래스가 레벨 본문에 들어가는 길(레벨 패키지 LP8b — Sparks EI6f3b)이 아직 없으므로 그때 더한다. 그 전에는 native 파생 클래스(`ArenaWorldSettings`)로 같은 왕복을 본다.
  - 쿠킹 본문에서 EditorOnly 필드가 빠짐(IG3 필드가 생기기 전에는 시험 전용 파생 클래스의 EditorOnly 필드로).
  - `PrepareLevelBody`: Commit 뒤 편입 전 handle, 허가를 놓음(prepare 뒤 `Shutdown`이 Busy 아님), `PreparedLevel` 소멸 → 객체 회수·lease 놓음, `AdoptPreparedLevel`이 주 Level로 편입·배치 펼치기·참조 되살리기(`AdoptLevelBody` 결과와 같음).
  - `PrepareLevelNow`: 쿠킹 맵을 한 호출로 준비(componentData 적용 포함), 실패 단계별 오류.
- **WT3**(Gameplay 시험): `GameplayFlow_FourteenStepScenario`의 사건 순서에 prepare를 더함(5단계 뒤·6단계 전), 맵 `directorOverride`가 Director 형을 정함, 우선순위 표(`MapDesc::directorType`이 맵 override를 덮음, override null → 프로젝트 기본, 모두 비면 `GameDirector`이고 `OverrideDirectorType`을 부르지 않음), 파생 아님 `InvalidArgument`로 열기 실패, Director 실패 뒤 정리 순서(예약 해제 → `PreparedLevel` 소멸 → World 정리, Busy 없음), prepare 없는 MapDesc의 Warning(override가 있을 때만), Director `InitGame`에서 유효 것이 맵의 것. Tryout: 편집 레벨의 override로 Tryout Director가 정해짐(EditorTests).
- **WT5**(단계별 세부는 3.4.6절): 중력 override 켬·끔과 `World::GravityZ`·`MovementComponent::GravityZ`·물리 장면 중력(override 없음 = 프로젝트 `DefaultGravityZ`), 유효 바뀜·필드 바뀜 뒤 값, KillZ 아래로 떨어진 Actor의 `FellOutOfWorld`(경계 검사 끔이면 없음), 배율 setter 자르기, delta 자르기(최소·최대 × 배율 — UE `FixupDeltaSeconds`).

## 6.5 다른 문서 개정·요청

| 문서 | 개정·요청 | ID | 때 |
| --- | --- | --- | --- |
| 구현 계획 14.10절 LT04 행·필수 owner gate 행 | 조명 scenario는 선택만(혼합 없음 — Ignis IGD23) | — | 이 개정 |
| Ignis 14.1·14.3·14.5절, README, 15장 | 단계 코드 WS → WT, 소비자 목록 정정(28장·37장 빼기 — 1.3절), `lightBakeSettings` 형 이름 `LightBakeWorldSettings` | — | 이 개정 |
| 엔진 런타임 18.5·19·21.2·29장 | `MapDesc::prepare`·`PreparedLevel`, 19.1절 UE 우선순위 서술 정정(URL이 WorldSettings를 덮고 접두 별칭은 비었을 때만, raw 기본이면 override hook 없음)과 19.3절 순위에 `directorOverride` 칸(WTD12), 6단계 전 prepare, `LevelAdoptOptions::main`·예약·편입 규칙 | — | WT1·WT3 착수 때 |
| 엔진 런타임 5·26·34장 | 시간 배율 범위·delta 자르기, KillZ, ERD82 개정(`World::GravityZ` 기준이 물리 장면 값 → 프로젝트 물리 설정 `DefaultGravityZ`·WorldSettings override, 물리 장면이 받는 쪽 — 순환 없음) | — | WT5 착수 때 |
| 레벨 패키지 3·6장 | 새 레벨의 WorldSettings(`NewLevelAsset` 인자), `ValidateLevelForSave` 규칙, 편집 수리 자리, `AdoptLevelBody`를 `PrepareLevelBody`·`AdoptPreparedLevel`로 나눔, `PrepareLevelNow`·`LevelLoadOptions::main` | — | WT2 착수 때 |
| Rocks Strata 40장 | World Settings 패널·여는 길·아웃라이너(맨 위 World 줄 새로 만들기 — 24장에 없음)·선택·삭제·World Override(5장 — WT3 뒤), 새 레벨 명령의 WorldSettings | WTR1 | WT4 |
| Rocks Strata 35장(Tryout) | `TryoutSession` populate를 prepare·populate로 나눔(4.4절 7) | WTR2 | WT3 |
| 물리 모듈 | 물리 장면 중력 = `World::GravityZ`(유효 WorldSettings override 또는 프로젝트 `DefaultGravityZ` — 물리 장면은 이 값을 받기만 한다. 바뀌면 다음 step부터 — UE는 프레임마다 World 중력을 장면에 넘긴다) | WTR3 | WT5 |
| ScriptRuntime 26.6절(Sparks 내장 시간 함수) | `Time.SetDilation(value: float): float`(`World::SetTimeDilation` — 적용한 배율, NaN은 fault `NonFinite`)·읽기 전용 속성 `Time.Dilation: float`(게임 시계 배율 — 요청한 함수 꼴 대신 다른 `Time` 읽기와 같은 속성) — UE `UGameplayStatics::Set/GetGlobalTimeDilation` | WTR6 | **끝**(Sparks 3152c8dd5, ScriptRuntime 개정 400) |
| Networking | WorldSettings Actor 복제·짝 맞추기, 상태 필드 복제 자리(4.7절) | WTR4 | Networking 단계 |
| 오디오 3.15·3.43절 | 필드 `defaultReverb`·`defaultAmbientZone`·`defaultBaseSoundMix`의 자리·형(3.2절), 유효 바뀜·필드 알림으로 다시 걸기 | WTR5 | AU 해당 단계 |
| 렌더러·Polyte·AiRuntime·내비게이션 | 3.2절 필드 자리 알림(요청 아님 — 그 기능 단계가 더한다) | — | 알림만 |

## 6.6 리뷰 반영(개정 2)

| # | 지적 | 반영 |
| --- | --- | --- |
| 1 | Director 순위가 UE와 다르고 `MapDesc::directorType`·서버 기본이 빠짐 | 4.4절 4·WTD12, 19장 정정 요청(6.5절) |
| 2 | UE 수리는 편집기 빌드·persistent Level만, Warning은 Extra만 | 1.2절 정정, 6.2절 차이 행 넷, WTD8 |
| 3 | 쿠킹 검사(`CookedLoad` `CorruptData`)와 런타임 수리가 부딪침 | 게임·Tryout 수리 없음(2.5절), 4.2·4.3절 |
| 4 | 게임 spawn은 `spawnedActors`, 편입 중 spawn이 원자 계약을 깸 | 2.3절 handle 규칙·편입 규칙·내부 0번 spawn, 수리를 편입 전 본문으로(2.5절) |
| 5 | prepare/populate의 소유·정리·쿠킹 맵 동기 경로 없음 | `PreparedLevel`·`PrepareLevelBody`·`AdoptPreparedLevel`·`PrepareLevelNow`, 정리 순서(4.4절 1·7), WTD11 |
| 6 | 오류 코드가 ERD134와 다름 | 모두 `InvalidArgument`(2.6·4.4절, WTD7) |
| 7 | Rendering 범주 숨김 서술 | 2.2절 UE 목록대로 |
| 8 | 파괴 경로가 `DestroyActor` 하나뿐, 재생성 없음 | 2.5절 경로 표, WT1 시험 |
| 9 | WT4 선행·아웃라이너 World 줄 | 6.3절, 5.2절, WTR1 |
| 10 | `CreateLevel`·`NewLevelAsset`·주 Level 파괴 시점·Shutdown 중 보장 | 2.3·2.4·2.6·4.1절 |
| 11 | 중력 값 출처 순환 | WT5·WTR3·ERD82 개정 요청, 6.2절 |
| 12 | 구현 계획 LT04 행의 혼합 | 구현 계획 14.10절 두 행 정정 |
| 13 | UE 행 번호·`GetGravityZ` 서술 | 1.2·5.5절 |
| 14 | 빠진 UE 필드 넷 | 3.2절 표 |
| 15 | UE 고유 이름을 확정 이름으로 둠 | 3.1절 1, 3.2절 마지막 표를 "그 단계가 정함" |
| 16 | `WithWorldSettings` 시그니처 | 2.8절 |

## 6.7 개정 기록

- 개정 1(2026-12-16): 초안. 1–6장.
- 개정 2(2026-12-16): 리뷰 반영(6.6절). 수리를 편집 World 편입 전으로, `PreparedLevel`, Director 순위 UE대로, 파괴 경로 표, 중력 기준, 필드 이름 규칙.
- 개정 3(2026-12-16): WT1 구현에 맞춤. 알림은 listener 함수(`AddWorldSettingsListener` — 재생성 listener와 같은 꼴), 전체 정리는 WorldSettings를 마지막에 파괴(정리 뒤 유효 null), 파괴 경로 표에 API 밖 파괴 행, 재생성은 자리를 채울 때 Level 레코드 handle을 바꾸고 묶음 끝에 이벤트 한 번(새 Actor는 늘 0번, 파생 아님 `InvalidArgument`), `droppedFields`는 옮기지 못한 기본값 아닌 값의 수, `WithWorldSettings`는 비const, Engine 시작 단계 `WorldClasses`와 절·값 없음의 기본 클래스, `ClassReferenceTextFailureReason`(ObjectRuntime 공용 문구). WT1 리뷰 반영: 전체 정리는 세 단계(다른 Actor → 다른 Level의 WorldSettings → persistent 것, 단계마다 정리 hook까지), listener는 hook 범위·중첩 바뀜은 바깥 알림 뒤 다시, 수리는 끼우기를 먼저(할당 실패면 본문 그대로), 편입은 그래프 정리 뒤 WorldSettings 생성 마침, 생성 되돌리기·Tick 우회 파괴 복구도 WorldSettings를 정리.
- 개정 4(2026-12-16): 아웃라이너 숨김·레벨 선택 명령 제외를 WT4에서 WT1로 옮김(5.3절 — WT1이 편집 Level 0번에 WorldSettings를 두므로 그대로 두면 아웃라이너·Select All에 드러난다). WT4에는 선택 API 거부·삭제·교체 알림·Inspector 객체 후보가 남는다.
- 개정 5(2026-12-16): WT2 착수 — `NewLevelAsset`의 `worldSettingsType` 인자 자리, World 정적 함수 `World::AddNewLevelWorldSettings`·`IsWorldSettingsClass`·`WorldSettingsType()`, 편집기 설정 두 칸(`EditorAssetSessionConfig`·`EditorLevelSessionConfig::worldSettingsType` — 셸 해석은 WT4), 저장 검증 진단 셋(`MissingWorldSettings`·`DuplicateWorldSettings`·`WorldSettingsNotFirst` — 레벨 패키지 6.4절), `PreparedLevel`은 stage를 쥐지 않음, prepare의 허가는 수리 뒤·콜백 전에 놓음(4.4절 1).
- 개정 6(2026-12-16): WT2 구현·리뷰 반영(`PreparedLevel` 소멸·이동 대입이 자기 주 예약을 풂 — `World::ReservedMainLevel`, `AdoptPreparedLevel`에서 allocator 인자 뺌, 쿠킹 로드의 모르는 설정 클래스는 `CorruptData`, Sparks 파생 설정 클래스 시험은 LP8b 뒤). WT3 착수: populate 새 인자 `PreparedLevel*`와 편입 책임(빠뜨리면 `InvalidArgument` — 4.4절 2), `directorOverride` 기반 거름은 소비자 검사 + 고르는 화면(3.2절 표 아래), 엔진 런타임 18.5·19.1·19.3·21.2·29장 개정. Tryout은 Strata 40.20절 합의(TRP1a `PrepareTryoutLevel`·`AdoptPreparedTryoutLevel` — Strata, TRP1b TryoutSession의 prepare·populate — WT3 커밋).
- 개정 7(2026-12-17): WT3 구현. `OpenWorld`는 `prepare`·`populate`를 새 World의 접근 scope 안에서 부른다(흔히 GameInstance를 빌린 Engine Registry scope 안에서 불려 본문 해석이 `WrongContext`가 되던 것 — 엔진 런타임 18.5절). prepare가 돌려준 것은 검사 전에 맡아 거부해도 World 정리 전에 놓는다. prepare만 있고 populate가 없으면 요청 때(이전 World를 건드리기 전) 거부한다. 리뷰 반영: 편입 확인은 prepared가 빈 것에 더해 그 Level이 주 Level인지 보고(옮기기만 한 populate 거부), prepare 없는 주 편입 Warning은 Director를 만들었고 여는 쪽 지정이 없을 때만 낸다. Tryout은 본문이 주 Level일 때만 prepare를 단다(4.4절 8). 시험: Gameplay `GameMapPrepare_` 6개·`GameplayFlow_FourteenStepScenario`의 5a 사건, EditorTests `TryoutSession_MainLevelOverrideDecidesDirector`.
- 개정 8(2026-12-17): WT5 착수 — 소비자 계약 3.4절(World 값 맡기·프레임마다 다시 읽기, 중력 `PhysicsScene::DefaultGravityZ`·`SetGravityZ`, `Actor::CheckStillInWorld`·`FellOutOfWorld`·`OutsideWorldBounds`와 호출처, `World::SetTimeDilation`·`GameClock::SetGameFrameTimeRange`), 엔진 런타임 5·26·34장 개정.
- 개정 9(2026-12-17): WT5 스펙 리뷰 반영 — WT5a–d로 나눔. Actor 단위 충돌·숨김 표지(`hidden`·`actorEnableCollision`)와 `initialLifeSpan`을 기반으로 먼저 둠(컴포넌트마다 끄던 임시안 대신), UE 중력 설명 정정(권한 쪽은 매번 읽음), 다시 읽는 때를 유효 바뀜·접점 바뀜·프레임 시작(flush 뒤·Advance 전·접근 scope 안)·명시 호출로 못 박음, 발사체·경로 이동은 UE처럼 자기 판정(대상 경계·`StopSimulating`·hit 처리 자리), 물리 body 판정은 결과 루프 밖에서 중복 없이, Pawn `OutsideWorldBounds`·`TurnOff`·PlayerController 빈 `FellOutOfWorld`, 프레임 범위 세부(0 delta·+∞·min > max·accumulator), UE와 다른 점 다섯 줄, 시험 목록 확장. 재검토 반영: Actor 충돌 표지는 body를 다시 만들지 않고 필터만 바꿈(body 구조는 자기 값 `ResolveOwnCollision`, overlap은 root에서 한 번), 편집 효과 `ActorCollision` bit와 flush의 Actor 분기, Actor 장부 사본 bit, Initialize 실제 순서, `pendingLifeSpan` 대체와 통계, ragdoll·`SyncComponentToRBPhysics` 호출처, CVar `world.bounds.disableChecks`(UE `WorldBounds.DisableChecks`), 음수 시간 값 0, UE와 다른 점 세 줄 더.
- 개정 10(2026-12-17): WT5a 구현·리뷰 반영. overlap 갱신은 맨 위 SceneComponent(부모가 없거나 다른 Actor)마다 한 번(root 없는 Actor도 갱신), body 구조 판단의 자기 값을 skeletal `WantsSystemState`·`WeldToImplementation`·`ApplyWeldOnChildren`까지, World에 들기 전 `SetLifeSpan`은 필드만 씀(생성자 클래스 기본값), 통지 실패 때도 쓰인 값의 타이머를 맞춤, 시험 이름을 실제 시험에 맞춤.
- 개정 11(2026-12-17): WT5b 구현·리뷰 반영 — 접근자 이름 `World::SettingsValues()`(형 `WorldSettingsValues`를 가리지 않게), 시계 범위 넣기는 WT5d부터(WT5b는 값만 맡음), 다시 읽는 때 5항(전체 정리 끝 — EndPlay·Shutdown·초기화 실패 뒤 기본값, listener에 알리지 않음), 시간 값은 비유한 판정 먼저·음수 판정 다음(`maxUndilatedFrameTime` −∞는 0), 정리·초기화 실패 순서 정정, 시험 항목(Tick 안 쓰기 N+1, override 설정 클래스의 실제 Initialize 순서, 발사체 낙하).
- 개정 12(2026-12-17): WT5c 착수 정정 — CVar 이름 `world.bounds.disable_checks`(CVar 이름은 소문자 점 경로 규칙 — `disableChecks`는 정의 검사에 걸린다), 물리 body 판정 자리는 PhysicsResults 단계 끝 하나(ragdoll도 end physics 콜백에서 결과를 받는다 — `SkeletalPhysicsFinalize` 단계는 쓰는 곳이 없다), 공개 이름 `World::AreWorldBoundsChecksEnabled`·`HalfWorldMax`·`IsOutsideWorldBounds`, 설정 문맥을 받은 `World::Initialize`가 경계 CVar를 멱등 등록(직접 만든 문맥의 미등록 CVar Fatal 방지). 구현 리뷰 반영: 발사체·경로 이동 `CheckStillInWorld`는 virtual(UE와 같다), 6.2절에 Actor 판정 비virtual·KillZ 볼륨 없음을 적음, 시험 위치(Actor 판정도 Physics `KillZ_`).
- 개정 13(2026-12-17): WT5d 착수 정정 — `World::SetTimeDilation`은 `ScriptCallable`이 아니다(World는 반사 클래스가 아니다. 스크립트 경로는 Sparks 내장 `Time.SetDilation`·`Time.Dilation` 요청 — WTR6, UE 블루프린트도 `UGameplayStatics` 정적 함수), `GameClock::SetGameFrameTimeRange`의 min 상한 60초(`TimeStepPolicy::MaxFrameDeltaSeconds` — 게임 delta가 넘치지 않게), WorldSettings `minUndilatedFrameTime` 60 초과는 60 + Warning. 구현 리뷰 반영: min > max 자르기는 UE 5.8 `FMath::Clamp`(`Max(Min(x, max), min)` — 늘 min, 개정 9의 "min보다 작을 때 min, 아니면 max"는 UE4 식이라 정정), `GameClock::ClampGameFrameSeconds` 공개(렌더 view delta도 자른 값 — UE `DeltaTimeSeconds`), 6.2절에 pause 중 delta·단일 스텝·배율 범위 읽는 때 세 줄.
- 개정 14(2026-12-18): WTR6 끝 — Sparks `Time.SetDilation(value: float): float`·읽기 전용 속성 `Time.Dilation: float`(요청한 `Time.Dilation()` 함수 대신 다른 `Time` 읽기와 같은 속성 꼴), NaN 인자는 fault `NonFinite`(시계 그대로), 권한 검사 없음(UE와 같다 — WTR4), ScriptRuntime 26.6절(개정 400) 참조로 3.4.5절·6.5절 표 정정.
- 개정 15(2026-12-31): WT6 — AI 스위치 `enableAiSystem`(3.5절, WTD13). `aiSystemClass`는 넣지 않는 필드로 옮김(3.3절).
- 개정 16(2026-12-31): WT7 설계 — `navigationSystemConfig`를 값 구조체 `navigation`으로 정하고, 덮어쓰기는 필드로 두지 않음(Navigation 12장).
- 개정 17(2026-12-31): WT7 구현 — 필드 `navigation`(Navigation 12장 NV12a, 미빌드).
