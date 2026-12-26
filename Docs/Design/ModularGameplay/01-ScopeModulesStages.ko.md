# 모듈식 게임플레이 — 1. 범위·모듈·단계·결정

[목차](README.ko.md)

## 1. 범위와 구조

### 1.1 하는 것

- 게임플레이 프레임워크 Actor에 붙이는 컴포넌트 기반 다섯(`GameFrameworkComponent`와 파생 넷).
- "이 Actor 클래스에 이 컴포넌트를 붙여라"라는 요청을 모아 두고, Actor가 생기고 사라질 때와 요청이 생기고 사라질 때 맞춰 주는 `ActorExtensionSubsystem`.
- 한 Actor에 붙은 여러 기능이 서로를 기다리며 순서대로 초기화하는 초기화 상태.
- 켜고 끄는 게임 기능(Game Feature)의 수명과, 켤 때 하는 일(action).

### 1.2 하지 않는 것

| 항목 | 까닭 |
|---|---|
| 내려받기·설치 묶음·삭제 상태(UE install bundle 프로토콜) | 패치 배포 기반이 없다. 설치된 플러그인만 다룬다. 상태는 뒤에 앞쪽으로 더할 수 있다 |
| native 모듈 내리기 | 계획 24.2절이 금한다. 기능을 꺼도 코드는 남고 등록만 되돌린다 |
| cheat manager 확장(`AddCheats`) | Rocks에는 cheat manager가 없다. 콘솔 명령은 모듈이 등록한다 |
| Data Registry 원본 추가 | Data Registry 대응 기능이 없다 |
| 월드 파티션 콘텐츠 추가(`AddWPContent`·`AddWorldPartitionContent`) | 외부 data layer가 필요하다. 월드 스트리밍이 그 층을 만들면 action으로 더한다 |
| 쿠킹 chunk 재정의(`AddChunkOverride`), 에디터 배치 factory(`AddActorFactory`), 오디오 action | 앞은 배포 기반, 가운데는 Strata, 뒤는 오디오가 쓸 때 각자 action을 더한다. 확장점은 5.5절이 준다 |
| 컴포넌트 복제 | 네트워킹 단계 몫이다. 서버와 클라이언트가 각자 기능을 켜고 항목이 어느 쪽에 붙을지 고른다(5.6절) |

### 1.3 모듈

| 모듈(`Engine/Source/Runtime/`) | 하는 일 | 의존 |
|---|---|---|
| `Gameplay`(있음) | 프레임워크 컴포넌트 다섯(2장) | 그대로 |
| `ModularGameplay` | `ActorExtensionSubsystem`, 초기화 상태, 참여 interface, 스크립트 함수(3·4장) | Gameplay, World, Tags, ScriptRuntime |
| `GameFeatures` | 기능 데이터, 상태 기계, action(5장) | ModularGameplay, Gameplay, AssetRuntime, EngineAssets, InputActions, Projects, Config |
| `GameFeaturesCook`(`Engine/Source/Developer/`) | 기능 데이터의 쿠킹 처리기(6.3절) | GameFeatures, AssetCooker |

프레임워크 컴포넌트를 `Gameplay`에 두는 까닭은 MGD2다. `ModularGameplay`는 Game Feature를 모른다. 기능 없이 게임 코드가 요청을 직접 넣어도 된다.

### 1.4 이름 대응

| UE | Rocks |
|---|---|
| `UGameFrameworkComponentManager` | `ActorExtensionSubsystem` |
| `FComponentRequestHandle` | `ComponentRequestHandle`·`ExtensionHandlerHandle` |
| `EGameFrameworkAddComponentFlags` | `ComponentRequestFlags` |
| `AddReceiver`·`RemoveReceiver` | 같은 이름 |
| `FExtensionHandlerDelegate`·`SendExtensionEvent` | `ExtensionHandler`·`SendExtensionEvent` |
| `NAME_ReceiverAdded` 등 다섯 | 태그 `ActorExtension.ReceiverAdded` 등 다섯(3.6절) |
| `IGameFrameworkInitStateInterface` | `IInitStateParticipant` |
| `RegisterAndCallForActorInitState`·`RegisterAndCallForClassInitState` | `WatchActorInitState`·`WatchClassInitState` |
| `UGameFrameworkComponent`·`UPawnComponent`·`UControllerComponent`·`UPlayerStateComponent`·`UGameStateComponent` | 같은 이름(접두사 없음) |
| `UGameFeaturesSubsystem` | `GameFeatureSubsystem` |
| `UGameFeatureData`·`UGameFeatureAction` | `GameFeatureData`·`GameFeatureAction` |
| `UGameFeaturesProjectPolicies` | `GameFeaturePolicy` |
| `IGameFeatureStateChangeObserver` | `GameFeatureSubsystem`의 event(5.7절) |
| `FGameFeatureDeactivatingContext::PauseDeactivationUntilComplete` | `GameFeatureDeactivation::Hold` |

### 1.5 단계

| 단계 | 내용 | 장 | 선행 |
|---|---|---|---|
| MG0 | 이 설계 | 전체 | — |
| MG1 | 프레임워크 컴포넌트 다섯(CM24) | 2 | — |
| MG2 | `ModularGameplay` 모듈, 수신 Actor, 컴포넌트 요청, 확장 event | 3 | — |
| MG3 | 초기화 상태와 참여 interface | 4.1–4.6 | MG2 |
| MG4 | 스크립트 함수와 event | 4.7 | MG2, MG3 |
| MG5 | 플러그인 콘텐츠 마운트(에셋 4.8절 — a 목록·색인, b 편집·참조 규칙·쿠킹, c 에디터·문구) | 5.2 | — |
| MG6 | `GameFeatures` 모듈: 기능 데이터, 상태 기계, 의존, 컴포넌트 action(MG6a–d) | 5.1–5.7, 6 | MG2, MG5 |
| MG7 | 설정 층, 입력 컨텍스트 action, 스크립트 action | 5.8, 7장 | MG6 |

MG5를 앞에 두는 까닭은 기능의 데이터 에셋과 콘텐츠가 플러그인 폴더에 있어야 하기 때문이다. `/Game` 아래에 임시로 두지 않는다.

### 1.6 결정

| ID | 결정 | 까닭 |
|---|---|---|
| MGD1 | 요청·event 처리기·상태 순서는 GameInstance 수명이고, 수신 Actor와 만든 컴포넌트와 Actor 기능은 World 수명이다. 둘 다 `ActorExtensionSubsystem`(GameInstanceSubsystem) 하나가 갖는다 | UE와 같다. 요청은 맵을 바꿔도 남아야 한다. GameInstance의 게임 World는 한 번에 하나라 둘로 나눌 이득이 없다 |
| MGD2 | 프레임워크 컴포넌트는 `Gameplay` 모듈에 두고, PlayerController와 GameState가 hook을 직접 부른다 | UE는 플러그인이라 엔진이 못 부르고, 게임마다 PlayerController를 파생해 `ReceivedPlayer`·`PlayerTick`·`HandleMatchHasStarted`를 넘겨야 한다. 같은 결과를 파생 없이 얻는다 |
| MGD3 | 수신은 Actor가 `AddReceiver`로 밝힌다. 모든 Actor를 자동으로 받지 않는다 | UE와 같다. 컴포넌트가 언제 붙는지를 Actor가 정하고, 관심 없는 Actor는 비용이 없다 |
| MGD4 | 밝히지 않은 Actor는 나중에 온 요청도 받지 않는다 | UE는 살아 있는 모든 Actor에 붙이고 에디터에서만 경고한다. 출시 빌드의 동작이 경고 대상 상태에 기대게 두지 않는다 |
| MGD5 | 만든 컴포넌트마다 만든 요청을 기록하고, 요청이 사라지면 그 요청이 만든 것만 지운다 | UE는 컴포넌트 클래스와 수신 클래스로 다시 찾는다. 수신 클래스가 겹치는 두 요청(Pawn과 Character)에서 하나를 놓으면 다른 요청의 컴포넌트까지 지워진다 |
| MGD6 | 같은 (수신 클래스, 컴포넌트 클래스)를 다른 flag로 다시 요청하면 오류다 | UE는 먼저 온 flag를 조용히 쓴다. 조용한 대체를 두지 않는다 |
| MGD7 | 확장 event와 초기화 상태는 태그다. Actor 기능 이름은 `Name`이다 | 상태는 UE도 태그다. event도 태그로 두면 오타를 등록 검사가 잡는다. 기능 이름은 UE처럼 자유 이름이라 사전에 적지 않는다 |
| MGD8 | 기능 단위는 플러그인이고, 기능 데이터는 플러그인 콘텐츠의 PrimaryAsset 하나다 | UE와 같다. 의존은 플러그인 기술자의 `plugins`를 그대로 쓴다 |
| MGD9 | 기능을 끄면 그것에 기대는 켜진 기능을 먼저 끈다 | 계획 24.2절이 정했다. UE는 선언한 의존만 함께 끄고, 기대는 쪽이 남을 수 있다 |
| MGD10 | 기능은 엔진 전체 상태다(EngineSubsystem) | UE와 같다. 기능을 켠 뒤 시작한 GameInstance도 받는다. World마다 따로 켜는 기능은 두지 않는다 |
| MGD11 | 바깥 상태는 넷(Installed·Registered·Loaded·Active)이고, 오류는 상태가 아니라 결과로 알린다 | UE의 40여 상태는 내려받기·마운트·오류 때문이다. 실패하면 마지막으로 성공한 상태에 머물고 이유를 남긴다 |
| MGD12 | 실행 중 플러그인 목록의 정본은 기술자 파일이다 | UE와 같다. 실행 파일 manifest는 모듈이 있는 플러그인만 싣고 Monolithic에는 없다. 목록을 따로 만들면 기술자와 어긋날 수 있다 |
| MGD13 | 첫 GameInstance는 시작 때 켜는 기능이 모두 켜진 뒤 시작한다 | UE는 순서를 보장하지 않아 첫 맵의 Actor가 컴포넌트를 늦게 받는다. 게임마다 기다리는 코드를 짜지 않게 한다 |
| MGD14 | action의 들어가는 hook은 모두 실패할 수 있고, 실패하면 그 단계를 되돌린다 | UE는 실패를 알 길이 없어 반쯤 켜진 기능이 남는다 |

### 1.7 개정 이력

- 개정 21(2026-12-25): `OnActorsRegenerated`를 프레임마다 오는 `OnWorldFrame`으로 바꿨다(7.2절). 능력을 주는 action은 다시 읽은 뒤뿐 아니라 받는 컴포넌트가 바쁠 때도 다음 프레임에 이어서 할 일이 있다.
- 개정 20(2026-12-25): 능력을 주는 action(모듈 `AbilityFeatures`)에 필요한 것을 더했다. 7.2절 — Actor가 새 객체가 된 뒤의 `OnActorsRegenerated`. 6.2절 — `Validate`가 Registry를 받는다.
- 개정 19(2026-12-25): `GameFrameworkComponent`의 `HasAuthority`를 없앴다. 네트워킹이 `Component::HasAuthority`를 객체 단위로 더했고(엔진 런타임 44.9절), UE의 것도 소유 Actor의 권한이다.
- 개정 18(2026-12-24): 에셋 타입 모듈 목록에 빠져 있던 `GameFeatures`를 더했다(6.3절).
- 개정 17(2026-12-24): MG7 리뷰 반영. 7.4절 — 스크립트의 주인을 World Subsystem으로, `on Enable`·`on Disable` 대신 재정의 함수 `ReceiveActivation`·`ReceiveDeactivation`. 7.2절 — hook 안에서 World나 플레이어가 사라질 때.
- 개정 16(2026-12-24): MG7 구현. 7.2절 — `OnWorldAdded` 실패의 되돌리기, 직접 없앤 World, AI의 Controller. 7.3절 — 등록 방식의 판정, 나간 플레이어. 7.4절 — action 이름을 `GameFeatureActionAddScripts`로, 두 번 적은 클래스는 쪽이 달라도 오류, 다시 읽힌 클래스.
- 개정 15(2026-12-24): MG7 세부 설계(7장). 설정 파일의 층·때·실패, World와 플레이어 hook, 입력 컨텍스트의 겹침 규칙, World마다 사는 스크립트 객체. 5.8절의 로그아웃 hook과 `OnActivating` 스크립트를 이것으로 바꿨다.
- 개정 14(2026-12-24): MG6d 구현. 6.7절 — 나가는 순서, 끄는 중에 온 게임, 게임이 끝나는 동안의 `GetSubsystem`, Tryout. 6.8절 — 항목의 데이터 검사. 6.9절 — 스크립트 객체의 수명과 Warning, 연결과 전체 흐름의 시험.
- 개정 13(2026-12-24): MG6c 구현. 6.4절 — 실패와 낮추기의 규칙(기대는 기능의 목표를 실패한 기능이 머문 상태로 낮춤), 되돌리는 끄기도 붙잡힘, 시작 상태로 가는 `EnterInitialStates`와 그 부르는 때, 타깃 종류마다의 bundle, 조회 `Count`·`At`. 6.6절 — 정책의 거절은 바로 `Unsupported`, `game.features`의 겹친 항목은 오류, `game.setfeature`는 치트.
- 개정 12(2026-12-24): MG6b 구현. 6.2절 — action의 데이터 검사 `Validate`, 쿠킹에서 빠지는 클래스의 action, 태그를 모으는 객체의 범위. 6.3절 — 쿠킹 처리기 `GameFeaturesCook`, 데이터 에셋이 없을 때의 규칙(전체 쿠킹만), `Content` 폴더가 없는 기능.
- 개정 11(2026-12-24): MG6a 구현. 6.1절 — 정확한 프로젝트 폴더, 타깃 규칙으로만 켠 플러그인의 빌드 검사, 셸의 목록 하나, Sparks 사전의 소스 폴더.
- 개정 10(2026-12-24): MG6 세부 설계(6장). 목록의 정본, 첫 GameInstance의 순서, 실행 객체 `GameFeatureActionRun`, 하위 객체의 bundle, 쿠킹의 저절로 뿌리, CVar와 콘솔 명령 이름. 5장을 여기에 맞췄다.
- 개정 9(2026-12-24): MG5 구현. 세부는 에셋 4.8절에 있다. 5.1절의 기술자 예를 실제 형식으로 고쳤다.
- 개정 8(2026-12-24): MG4 리뷰 반영. 3장 — event 처리기를 `Actor` 자신에 달 수 있다(요청은 그대로 막는다). 4.7절 — `WaitForInitState`와 `InitStateWait`, `InitStateChanged`의 `implementer`, World 전체 event의 비용, UE Blueprint에 없는 함수의 구분, 묶지 못한 객체를 주지 않는 규칙.
- 개정 7(2026-12-24): MG5 설계. 에셋 4.8절을 더하고 5.2절을 그것에 맞춘다. 참조 방향을 UE 기본값과 대조해 고쳤다(기능이 아닌 프로젝트 플러그인도 `/Game`을 참조할 수 있다).
- 개정 6(2026-12-24): MG4 구현, MG3 리뷰 반영. 4장 — 스크립트 객체 `ActorExtensionSystem` 하나(함수와 event), 기능마다의 알림 상한과 이어진 깊이, 지웠다 만든 기능의 순번, 인자를 먼저 보고 넘어가는 일 하기, 사라지기로 한 참여자, `CheckOthers`의 다시 돌기, UE와 다른 점.
- 개정 5(2026-12-24): MG3 구현. 4장 — interface 함수가 관리자를 받음, `CheckInitStateParticipants`, 감시가 등록 전 변화를 듣지 않는 규칙, 구현 객체 검사, 기록을 버리는 시점, 재생성, 미리보기 World, 할당 실패, 진단.
- 개정 4(2026-12-24): MG2 리뷰 반영. 3장 — 게임이 아닌 World(`IsAttachedTo`), 스크립트 진입 안에서 껐다 켜기(`World::IsDestroyRequested`), 재생성의 남은 일을 다음 프레임에 마치기, 도는 중 처리기의 짝 규칙, 시작하지 않은 World의 끝 알림, 클래스별 수신 목록, 로그·진단의 상한, UE와 다른 점(3.7.1절).
- 개정 3(2026-12-24): MG2 구현. 3장 — event의 C++ 값은 `TagId`, 재생성한 Actor가 기록을 이어받는 규칙, 깊이 상한에서 모두 멈추기, 사라진 Actor의 정리 시점, 콘솔 명령 `game.dumpextensions`. 2장 — MG1 리뷰 반영(첫 카메라 갱신 전의 시점, 로그인 중 내보내기, 알림 뒤 준비 재확인, 재생성한 GameState).
- 개정 2(2026-12-24): MG1 구현. 2장 — 알림을 받는 조건(꺼진 컴포넌트), 부르는 자리(`GameInstance` 로그인, 접속한 사람 포함), 시점 규칙, `GetGameInstance`를 두지 않는 까닭, 시험 목록.
- 개정 1(2026-12-23): 첫 설계.
