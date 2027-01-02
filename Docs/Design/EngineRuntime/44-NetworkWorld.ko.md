# 엔진 런타임 — 44. 네트워크 World 연결(NW)

[목차](README.ko.md)

## 44. 네트워크 World 연결(NW)

설계일 2026-12-22. 상태: **NW4 몫 구현 중**(44.12절), 나머지는 설계만. [게임 네트워킹](../GameNetworking/README.ko.md) 11.5절이 엔진 런타임에 요청한 것(5·15·18·19–21·35장)을 한곳에 모은다. 네트워크 모듈이 붙을 자리와 순서만 정하고, 프로토콜·복제·예측은 게임 네트워킹이 정본이다. 각 항목은 표의 NW 단계에서 구현하며 그때까지 앞 장들의 내용이 지금 동작이다.

| 절 | 내용 | 구현 단계 |
|---|---|---|
| 44.1 | 고정 누적 속도 | NW11 |
| 44.2 | 네트워크 엔진 단계 여섯 | NW4(수신·송신), NW11(나머지) |
| 44.3 | 고정 스텝마다 물리 결과 반영 | NW13 전 |
| 44.4 | `NetHost` 소유와 World 연결, 한 Engine에 GameInstance 여럿 | NW4(소유·연결), NW17(여럿) |
| 44.5 | 접속·로그인·끊김 | NW4·NW6, 재접속 NW16 |
| 44.6 | 클라이언트 World의 시작 | NW6 |
| 44.7 | 월드 전환 이어받기 | NW16 |
| 44.8 | 캐릭터 이동의 고정 스텝 경로 | NW12 |
| 44.9 | 객체 단위 권한(`HasAuthority`) | NW6 |
| 44.12 | NW4c1에서 만드는 것과 세부 | NW4 |
| 44.13 | Actor 관찰자 여럿, Actor와 Component의 복제 필드 | NW6 |
| 44.14 | 서버에서 받은 Actor의 수명, 시작에 실패한 Component | NW6 |
| 44.15 | 위치의 복제: 움직인 Actor의 목록, 처음 위치, 서버만 옮기는 루트 | NW6 |

### 44.1 고정 누적 속도(5장)

클라이언트는 서버 tick을 따라가려고 고정 스텝이 쌓이는 속도를 조금 바꾼다. 스텝 길이는 그대로다.

- `GameClock::SetFixedAccumulationScale(double) → Result<void>`, `FixedAccumulationScale()`. 기본 1, 범위 [0.9, 1.1]이고 범위 밖·NaN은 `InvalidArgument`다. `World::Clock()`으로 부른다.
- `Advance`는 고정 accumulator에 `게임 delta × 누적 배율`을 더한다. 가변 delta, 게임 시간, unscaled 시간은 바뀌지 않는다. 보간 비율과 `droppedSeconds`는 배율을 곱한 누적에서 구한다. 단일 스텝에는 적용하지 않는다.
- **멈춤.** `SetFixedAccumulationHeld(bool)`, 기본 거짓. 켜면 가변 Tick은 돌고 고정 accumulator만 쌓이지 않는다. 클라이언트가 `PlayerStart`를 받아 tick을 놓기 전까지 쓴다(게임 네트워킹 9.1절). 서버가 세션을 멈춘 동안은 게임 시간도 멈춰야 하므로 이것이 아니라 `SetNetPaused`를 쓴다. 게임 pause·디버그 pause와 나란한 셋째 상태다.
- 요청은 `TimeStepPolicy`의 필드였다. 정책은 세션에 들어갈 때 한 번 정하는 설정이고 배율은 클라이언트 시계가 자주 바꾸는 상태라, 시간 배율(`SetTimeScale`)처럼 정책 밖에 둔다. `SetPolicy`는 배율을 건드리지 않는다.
- 세션의 스텝 길이(`1 / net.tick.rate`)와 `maxSubsteps`는 지금 있는 `SetPolicy`로 정한다. `OpenWorld`는 새 World를 늘 `GameInstanceConfig::timeStep`으로 만들므로, 월드를 바꿀 때마다 44.4절의 붙이기 hook에서 다시 정한다.

### 44.2 네트워크 엔진 단계(15.4절)

`EngineStage`에 네트워크 자리 일곱과, 네트워크 없이도 도는 예측 스텝의 자리 둘(`StepSimulate`·`StepView`)을 더한다. 등록은 다른 자리와 같다(자리마다 하나, `World::SetEngineStage`). 등록 주체는 `NetHost`이고 네트워크 세션이 없는 World에는 등록하지 않는다. `StepSimulate`·`StepView`·`NetStepEnd`는 `NetStepSubsystem`(Gameplay)이 모든 World에 등록한다(게임 네트워킹 9.21·9.24절). 단독 실행도 스텝의 끝에 상태를 필드로 옮겨야 하기 때문이다. 표의 `ScriptStarted`는 네트워크 자리가 아니다. 스크립트를 묶은 World에 `ScriptWorldSubsystem`이 등록한다(ERD276).

| 자리 | 언제 | 문맥 phase | pause 중 |
|---|---|---|---|
| `NetReceive` | 시계 진행 뒤, `ScriptInput` 앞 | PrePhysics | 돈다 |
| `NetReconcile` | `NetReceive` 바로 뒤 | PrePhysics | 돈다(판단은 콜백) |
| `NetInterpolate` | `NetReconcile` 바로 뒤 | PrePhysics | 돈다(판단은 콜백) |
| `ScriptStarted` | 시작 처리 바로 뒤, `NetStarted` 앞 | PrePhysics | 돈다 |
| `NetStarted` | `ScriptStarted` 바로 뒤, `CrowdUpdate`와 PrePhysics Tick 항목 앞 | PrePhysics | 돈다 |
| `NetStepBegin` | 고정 스텝마다 맨 앞, `ScriptFixedResume` 앞 | Physics(그 스텝 문맥) | 고정 스텝이 없어 돌지 않는다 |
| `StepSimulate` | 고정 스텝마다 `ScriptFixedResume` 뒤, 사용자 Fixed hook 앞 | Physics(그 스텝 문맥) | 돌지 않는다 |
| `NetStepEnd` | 고정 스텝마다 맨 뒤 | Physics(그 스텝 문맥) | 돌지 않는다 |
| `StepView` | Physics 단계 끝, `PhysicsResults` 뒤·`SkeletalPhysicsFinalize` 앞(프레임에 한 번) | Physics | 돈다(판단은 콜백) |
| `NetSend` | `LevelStreaming` 뒤, GC 조각 앞 | PreRender | 돈다 |

- 앞의 세 자리는 시작 처리보다 앞이다. 그래서 `NetReceive`가 복제로 만든 Actor는 같은 프레임 시작 처리에서 `OnStart`를 받고, 첫 가변 Tick은 보간된 관찰 객체를 본다.
- 고정 스텝 하나의 순서: `NetStepBegin` → `ScriptFixedResume` → `StepSimulate` → 사용자 Fixed hook → 미룬 kinematic 반영 → `PhysicsSimulate` → (44.3절을 켠 World만) `PhysicsResults` → `NetStepEnd`.
- `NetSend`가 `LevelStreaming` 뒤라 그 프레임에 편입한 레벨의 복제 객체도 같은 프레임에 등록하고 보낼 수 있다. `NetSend` 콜백은 게임 객체를 만들거나 파괴하지 않는다. 이 구간에 worker가 게임 객체를 읽는다(게임 네트워킹 2.4절).
- `NetStarted`는 받은 Actor의 RPC를 그 Actor의 `OnStart` 뒤, 첫 Tick 앞에 돌리는 자리다(게임 네트워킹 8.15절). 곧 시작할 것인지는 `World::WaitsToStart`가 답한다. 외부 언어의 시작 함수가 멈춰 있는 것(시작 보류)도 기다리는 것으로 답한다. 꺼진 채 첫 시작 처리를 지난 것은 언제 시작할지 모르므로 기다리지 않는다. 콜백이 Spawn한 Actor는 다음 프레임의 시작 처리에서 시작한다.
- `ScriptStarted`는 스크립트가 시작 전 객체에 부른 RPC를 그 객체의 시작 함수 뒤, 첫 Tick 앞에 돌리는 자리다([ScriptRuntime 58장](../ScriptRuntime/58-Rpc.ko.md) rp-D5). 받은 RPC(`NetStarted`)보다 먼저 돈다.
- `World::WaitsForStartHook`은 `WaitsToStart`와 같되, 시작 함수를 부르기 시작했으면 거짓이다. 멈춰 있는 시작 함수를 깨울 RPC를 막지 않으려는 것이다. World는 `OnStart`를 부르기 바로 앞에 표시한다. 외부 언어의 시작 함수가 있는 객체는 그 통로가 실제로 부르기 바로 앞에 `World::BeginExternalStart`로 알린다. pause에 붙잡혀 아직 부르지 않은 것은 계속 참이다. Component의 답은 소유 Actor가 아니라 자신의 것이다.
- 이 자리들은 모두 World가 Initialized(BeginPlay 전)인 프레임에도 돈다. 클라이언트 World는 복제로 GameState를 받아야 시작하기 때문이다(44.6절).
- `NetStepBegin`·`NetStepEnd`와 스텝마다의 `PhysicsResults`도 문맥에 스텝 번호와 스텝 수를 채운다. 지금 `World::RunEngineStage`는 `PhysicsSimulate`·`ScriptFixedResume`에만 채운다.
- 실패 집계, 진단 시간, 스크립트 변경 지연 창은 15.4절 규칙을 그대로 따른다. 열거 값은 `LevelStreaming` 뒤, `Count` 앞에 더한다.

### 44.3 고정 스텝마다 물리 결과 반영

되감기 이력은 스텝마다의 자세를 기록하므로, 한 프레임에 스텝이 여럿 도는 권한 World에서는 물리 결과도 스텝마다 컴포넌트에 닿아야 한다.

- `World::SetPhysicsResultsPerFixedStep(bool)`, 기본 거짓. `NetHost`가 권한 World에서만 켠다.
- **물리 모듈의 선행 수정.** 지금 `PhysicsWorldSubsystem::ApplyResults` 하나가 스텝 결과와 프레임 끝 정리를 함께 한다. 그대로 스텝마다 부르면 두 가지가 깨진다. `scene.EndFrame()`이 프레임 힘을 지워 가변 Tick에서 준 힘이 첫 스텝에만 듣고, `stepsThisFrame_`이 0으로 돌아가 Kinematic 목표가 프레임 끝에 닿지 못한다(PMD34). 그래서 둘로 나눈 뒤에 켠다.

| 부분 | 하는 일 | 켠 World | 끈 World |
|---|---|---|---|
| 스텝 결과 | constraint 끊김 통지, 자세 반영, 깨움·잠듦, 접촉 시작·끝, hit 발행, KillZ·월드 경계 판정 | 고정 스텝마다 `PhysicsSimulate` 뒤 | Physics 단계 끝에 한 번 |
| 프레임 끝 | 프레임 힘 비우기, 스텝 수 되돌리기, `OnEndPhysics` 콜백 | Physics 단계 끝에 한 번 | 같음 |

- 켠 World도 Physics 단계 끝에서 스텝 결과를 한 번 더 확인한다. 스텝이 0번인 프레임에도 step 밖에서 생긴 깨움·잠듦 이벤트가 남아 있을 수 있어서다. 남은 것이 없으면 아무 일도 하지 않는다.
- 켠 World에서 hit·깨움 hook이 준 힘은 고정 스텝 루프 안에서 준 힘이다. Fixed hook에서 준 힘과 같게 다음 스텝 하나에만 듣는다. 끈 World에서는 지금처럼 다음 프레임의 힘이다. 이 차이를 켜는 API의 주석에 적는다.
- `SkeletalPhysicsFinalize`는 그대로 프레임에 한 번이다. 뼈에 붙은 판정 도형을 스텝마다 맞추는 일은 되감기 단계(NW13)에서 정한다.

### 44.4 NetHost 소유와 GameInstance 여럿(18장)

**소유와 World 연결.** Gameplay는 `NetHost` 타입을 모른다. `NetGame`의 `NetInstanceSubsystem`(GameInstance Subsystem)이 `NetHost`를 소유한다. 그래서 `NetHost`는 GameInstance마다 하나이고 월드 전환을 넘어 산다. `GameInstanceSubsystem`에 hook 넷을 더한다.

| hook | 언제 | `NetInstanceSubsystem`이 하는 일 |
|---|---|---|
| `OnWorldOpening(GameInstance&, World&, const MapDesc&) → Result<void>` | `OpenWorld`가 World를 만들고 권한을 정한 뒤, `prepare` 앞 | 세션 World면 시간 정책을 정하고 엔진 단계 여섯을 등록한다. 실패하면 `OpenWorld`가 `NetworkAttach` 단계 실패로 끝난다 |
| `OnWorldEnding(GameInstance&, World&)`(NW6d2) | GameInstance가 World를 끝내기 바로 앞(World 전환, GameInstance 종료). Logout과 `EndPlay`보다 먼저라 Actor와 Player가 모두 살아 있다. `BeginPlay`가 World를 시작한 뒤 실패해 버릴 때도 온다. 게임 코드가 World를 직접 끝내거나 파괴하면 오지 않는다. 이 동안 `CurrentWorld()`는 아직 그 World다 | 객체마다 파괴를 보내지 않게 복제를 한 번에 끊는다(게임 네트워킹 6.22절). `OnWorldClosing`이 같은 정리를 되풀이해도 된다 |
| `OnWorldClosing(GameInstance&, World&)` | 21.3절 정리와 `EndPlay` 뒤, World 파괴 앞. 열기에 실패해 정리할 때와 게임 코드가 World를 직접 파괴할 때도 부른다 | 등록을 풀고 World 참조를 놓는다 |
| `OnInstanceTick(GameInstance&)` | `OnEngineTick`에서, 미룬 `OpenWorld` 처리 앞 | 붙은 World가 없으면 수신·세션 처리·송신을 직접 한다 |

넷째 hook `OnPlayerJoined(GameInstance&, World&, ObjectHandle playerController)`은 네트워크가 아니라 게임 기능([Modular Gameplay](../ModularGameplay/07-OtherActions.ko.md) 7.2절)이 쓴다. 로컬이든 접속한 사람이든 Player·PlayerController·PlayerState가 이어지고 컴포넌트가 `OnReceivedPlayer`를 받은 바로 뒤, `PostLogin`이 Pawn을 만들기 전에 초기화 순서로 부른다. 접속한 쪽(클라이언트)에서는 받은 PlayerController를 이은 뒤 World마다 한 번 부른다. 그때 Pawn이 이미 있을 수 있다. 나갈 때의 짝은 없다.

- `OnInstanceTick`이 필요한 까닭: 엔진 단계는 World에 있는데, 클라이언트는 세션 World를 열기 전에 접속 승인을 받아야 한다. 메뉴 World가 떠 있어도 그 World에는 `NetHost`가 붙지 않는다. `OpenWorld`가 실패해 World가 없을 때도 이 길로 접속을 닫는다.
- 동기 `prepare`가 오래 걸리는 동안의 keep-alive는 송신 lane이 한다(게임 네트워킹 3.9절).

**매치 배정**(게임 네트워킹 13.6절). `GameInstance::OnMatchAssigned(const MatchMapInfo&) → Result<void>`를 더한다. 서버 GameInstance가 배정을 받았을 때 World가 열리기 전에 부른다. 기본 구현은 `OpenWorld(info.map)`이다. 실패하면 `NetGame`이 배정을 거절한다.

- 요청의 인자는 `const MatchAssignment&`인데 그 타입은 네트워크 모듈에 있고 `Gameplay`는 네트워크 모듈에 의존하지 않는다. `PlayerJoinInfo`와 같게 Gameplay에 값 타입 `MatchMapInfo`(열 맵 `MapDesc`, 매치 ID 문자열)를 두고 `NetGame`이 채운다. 배정의 나머지는 게임이 `NetInstanceSubsystem`에서 읽는다.
- 호출은 `OnInstanceTick` 안, 곧 World Tick 밖이다. 그래서 `OpenWorld`가 바로 실행된다.
- 결과 보고(`ReportResult`)와 보충(`OpenBackfill`·`CloseBackfill`)은 게임이 부르는 API라 `NetInstanceSubsystem`에 둔다. GameInstance에 전달 함수를 만들지 않는다.

**인스턴스 여럿.** 개발용 프로세스 안 서버(Tryout과 시험에서 서버와 클라이언트를 한 프로세스에), Tryout 다중 클라이언트, `NetBot`의 `full` 방식에 쓴다. Engine의 client는 지금처럼 하나이고, `GameInstanceClient`가 인스턴스 목록을 가진다.

- `GameInstanceClient::AddInstance(const GameInstanceConfig&) → Result<ObjectHandle>`, `RemoveInstance(ObjectHandle)`. 생성자에 준 설정의 인스턴스가 주 인스턴스이고 `Instance()`·`WithInstance`는 그대로 주 인스턴스를 뜻한다. 주 인스턴스는 `RemoveInstance`로 없앨 수 없다. 서버를 함께 둘 때 주 인스턴스는 화면을 가진 클라이언트 쪽이고 서버 인스턴스를 나중에 더한다.
- World Tick 안에서 부른 추가·제거는 `WrongContext`다. 추가는 18.2절 표의 ①–⑦을 그 인스턴스에 대해 실행하고, 실패하면 역순으로 정리한다. 설정은 인스턴스가 복사해 가진다.
- 인스턴스마다 따로인 것: `NetMode`, 시간 정책, 현재 World와 미룬 `OpenWorld` 요청, LocalPlayer 목록, GameInstance·LocalPlayer Subsystem, World 바깥 조회 창, `NetHost`, CVar의 네트워크 역할. 같이 쓰는 것: Engine과 EngineSubsystem, 엔진 Registry, 이름 pool, 태그 사전, 에셋.
- 순서: `OnEngineTick`은 인스턴스를 만든 순서, `OnEngineShutdown`은 역순이다. World Tick은 지금처럼 **World를 만든 순서**다. 서버를 함께 둔 프로세스에서는 클라이언트가 서버의 승인을 받은 뒤 세션 World를 열므로 처음에는 서버 World가 앞이고, 월드 전환 뒤에도 서버가 먼저 연다. 어느 쪽이 앞이든 결과는 맞아야 한다. 바뀌는 것은 프레임 하나의 지연뿐이다.
- **표시 없는 서버 World.** 설정의 World Subsystem 목록에서 빼는 것으로는 모자란다. `moduleSubsystems`가 켜지면 로드된 모듈이 내놓은 목록(렌더 장면·오디오 포함)이 뒤에 붙는다. `WorldSubsystemType`에 `presentation` 표지를 더해 `RenderSceneSubsystem`·`AudioWorldSubsystem`처럼 화면과 소리만을 위한 형이 스스로 밝히고, `NetMode::DedicatedServer` 인스턴스는 두 목록을 합칠 때 그 형을 뺀다. 설정이 직접 넣은 것도 뺀다. 렌더와 오디오 컴포넌트는 Subsystem이 없으면 상태를 만들지 않는다. 월드 스트리밍은 서버 모드를 쓴다([월드 스트리밍](../WorldStreaming/04-Runtime.ko.md) 4.9절).
- 콘솔 명령은 주 인스턴스를 대상으로 한다. 다른 인스턴스를 고르는 방법은 NW17에서 정한다.
- **`NetMode::ListenServer` 삭제.** 한 World가 서버와 클라이언트를 겸하지 않는다는 결정(게임 네트워킹 NWD3)을 따른다. 플레이어 호스팅도 두지 않으므로(NWD146) 열거 값과 `NetModeName`에서 지웠다(2026-12-29). `WorldStreamingMode::AllCells`도 쓰는 곳이 없어져 함께 지웠다.

### 44.5 접속·로그인·끊김(19–21장)

**의존 방향.** 요청의 서명은 `Login(NetPlayer&)`와 `ApproveJoin(const NetJoinInfo&)`다. 두 타입은 `NetGame` 모듈에 있고 `NetGame`이 `Gameplay`에 의존하므로 `GameDirector`(Gameplay)가 이름을 쓸 수 없다. 그래서 Gameplay에 공통 기반과 값 타입을 두고 `NetGame`이 그것을 쓴다.

- `Player : Object`(Gameplay): 현재 World의 PlayerController handle을 가진다. `LocalPlayer`와 `NetPlayer`(NetGame, 연결 하나)가 파생한다. UE의 `UPlayer` 자리다. `NetPlayer`는 엔진 Registry 객체이고 `NetHost`가 `RootRef`로 소유한다. Sparks 이름은 `SessionPlayer`다(`ROCKS_CLASS(ScriptName = "SessionPlayer")` — Sparks SD88. 스크립트에 내는 NW7에서 붙인다).
- **`Player`의 수명.** World 객체가 아니므로 월드 전환과 재접속을 넘어 산다. `NetPlayer` 하나는 클라이언트가 월드를 다 읽었다고 알린 때(로그인 직전)부터 정상 종료 또는 재접속 시간 초과까지다. 재접속은 같은 `NetPlayer`에 새 연결을 붙인다. handle이 바뀌지 않으므로 RPC 문맥의 `Player*`(게임 네트워킹 8.4절)와 PlayerController의 연결이 그대로 맞다.
- RPC 문맥의 raw pointer는 그 호출 동안만 유효하다. 게임이 간직하려면 handle을 쓴다. 엔진 Registry의 객체라 World의 GC와 무관하고, `NetHost`는 RPC를 처리하는 동안 `NetPlayer`를 놓지 않는다.
- `PlayerJoinInfo`(Gameplay, 값): 계정 ID, 표시 이름, 접속 옵션, 주소 문자열, 관리자·개발자 표시.

| `GameDirector` hook | 언제 | 기본 동작 | UE |
|---|---|---|---|
| `ApproveJoin(const PlayerJoinInfo&, StringBuilderBase& reason) → Result<void>` | 정원·승인 토큰 검사 뒤 | 허용. 실패하면 `reason`이 거절 문구로 간다 | `PreLogin` |
| `Login(player) → Result<ObjectHandle>` | LocalPlayer는 `OpenWorld`에서, 원격은 클라이언트가 월드를 다 읽었을 때 | 지금과 같은 흐름. 코드의 서명은 이미 handle(`Login(ObjectHandle)`)이라 받는 대상만 `LocalPlayer`에서 `Player`로 넓힌다 | `Login` |
| `PostLogin(controller)` | `SetPlayer` 뒤 | 지금과 같다 | `PostLogin` |
| `OnPlayerStarted(controller)` | 원격은 레벨을 읽고 처음 상태를 다 받았을 때([게임 네트워킹](../GameNetworking/06g-ReplicationFramework.ko.md) 6.68절), LocalPlayer는 `PostLogin` 바로 뒤 | 아무것도 하지 않음 | 없음 |
| `OnPlayerDisconnected(controller)` | 연결이 끊겨 재접속을 기다리기 시작할 때 | Pawn을 그대로 두고 입력은 없음 | 없음(UE는 바로 `Logout`) |
| `OnPlayerReconnected(controller)` | 같은 플레이어가 새 연결로 돌아왔을 때 | 아무것도 하지 않음 | 없음 |
| `Logout(controller)` | 정상 종료, 또는 재접속 시간이 지났을 때 | 지금과 같다 | `Logout` |

- 정원(`net.session.max_players`)은 `NetHost`가 `ApproveJoin` 전에 본다. GameDirector에 같은 설정을 두지 않는다.
- 재접속을 기다리는 PlayerController는 `Player` 연결이 비어 있지만 파괴하지 않으므로 Pawn도 남는다.
- **나갈 때 Pawn.** 20.5절은 `Player` 연결이 없는 PlayerController가 파괴될 때만 Pawn도 파괴한다. 원격 플레이어는 정상 종료든 시간 초과든 `NetHost`가 `Player` 연결을 먼저 끊고 PlayerController를 파괴한다. 그래서 Pawn이 남지 않는다.
- **비활성 PlayerState**(19.6절이 후속으로 둔 것). 지금 `Controller::OnFrameworkEndPlay`는 `Logout` 뒤 PlayerState를 바로 파괴한다. 원격 플레이어의 `Logout` 뒤에는 `GameDirector::KeepInactivePlayerState(controller) → bool`을 묻는다(기본 참). 참이면 Owner와 Controller 연결을 끊고 GameState의 목록에서 빼서 비활성 목록으로 옮긴다. 거짓이면 지금처럼 파괴한다.
  - 목록은 GameDirector가 가지고 계정 ID로 찾는다. 수명 300초, 상한 16개이고 넘으면 오래된 것부터 파괴한다(UE `GameMode.cpp:46–47`의 기본값). UE는 복제본을 만들어 두지만 Rocks는 원래 객체를 옮긴다.
  - 같은 계정이 새로 들어오면 `Login`이 새 PlayerState를 만들지 않고 목록의 것을 잇는다. 목록은 World와 함께 없어진다. 월드 전환은 44.7절의 기록이 맡는다.

### 44.6 클라이언트 World의 시작

지금 `GameplayWorldSubsystem`은 GameDirector가 없으면 `BeginPlay`에서 바로 `DispatchBeginPlay`한다(19.5절). 네트워크 클라이언트에서는 시작 시점을 서버가 정한다.

1. 접속이 승인되면 `NetHost`가 `OpenWorld`를 부른다. `NetMode::Client`인 `OpenWorld`는 Director 생성과 Login을 건너뛰고, `populate` 뒤 `BeginPlay`를 부르지 않은 채 성공으로 끝난다. World는 Initialized로 남는다.
2. **주 Level과 공간 밖 셀**이 준비되면 `NetHost`가 서버에 준비됐다고 알린다. 공간 셀은 기다리지 않는다. 고를 기준인 스트리밍 소스가 PlayerController인데 아직 없기 때문이다. 그 뒤에 읽은 셀은 셀 보고(게임 네트워킹 7.4절)로 알린다.
3. 복제로 GameState·PlayerController·PlayerState·Pawn을 받는다. 이 객체들은 `OnAwake`까지만 진행한다.
4. 복제된 GameState의 `hasBegunPlay`가 참이 되면 `GameplayWorldSubsystem::RequestReplicatedBeginPlay()`로 **요청만 남긴다**. 이 값은 `NetReceive`, 곧 World Tick 안에서 오는데 `World::BeginPlay`는 Tick 안에서 `Busy`다. GameInstance가 다음 `OnEngineTick`에서 `World::BeginPlay`를 부르므로 시작은 한 프레임 뒤다.
5. 받은 PlayerController가 스트리밍 소스를 내므로 공간 셀을 읽고, `ready`를 세운 `LevelReport`를 보낸다(스트리밍이 없는 월드는 PlayerController를 받은 직후 항목 없는 보고). 서버는 이 보고를 처리한 뒤의 범위를 초기 집합으로 삼는다(게임 네트워킹 5.6절).
6. 초기 동기화가 끝나 `PlayerStart`를 받으면 `GameInstance::LinkReceivedPlayer`가 LocalPlayer와 받은 PlayerController를 잇고 참가와 조종을 알린다(게임 네트워킹 6.66절). `NetHost`는 그 뒤 `World::RequestStreamingBlock`을 한 번 부른다. 플레이어 둘레의 셀이 없는 채로 이동을 시작해 바닥 아래로 떨어지지 않게 하려는 것이다.

- **클라이언트의 PlayerController는 잇기 전에도 로컬이다.** 5번은 `SetPlayer`보다 앞이다. 지금 `PlayerController::AppendStreamingSources`는 LocalPlayer와 이어졌거나 권한이 있을 때만 소스를 내므로, 그대로면 클라이언트는 셀을 읽지 못하고 서버는 첫 보고를, 클라이언트는 `PlayerStart`를 기다리며 멈춘다. PlayerController는 소유 연결에만 복제되어 클라이언트 World에 있는 것은 언제나 자기 것이다. 그래서 `NetMode::Client` World에서 `PlayerController::IsLocalController()`는 연결과 무관하게 참이다. 입력은 여전히 `SetPlayer` 뒤에만 들어온다.
- 요청은 World마다 하나이고 되풀이해도 같다. 이미 시작했으면 무시하고, World가 먼저 닫히면 함께 버린다. `BeginPlay`가 실패하면 Error 한 줄을 남기고 `NetHost`가 `InternalError`로 접속을 닫는다. 자동으로 다시 시도하지 않는다.
- **권한 없는 Controller.** 지금 `Controller::OnFrameworkPostAwake`는 권한을 보지 않고 PlayerState를 만든다. 클라이언트에서는 복제로 온 것과 둘이 된다. 권한이 없으면 만들지 않고, 정리할 때도 파괴하지 않는다(UE `Controller.cpp:654`·`PlayerController.cpp:1073`의 `NM_Client` 검사).
- **복제된 연결 되살리기.** Controller의 `playerState`·`pawn`은 복제 필드다. 도착 순서가 정해져 있지 않으므로 어느 쪽이 나중에 와도 `Controller::LinkReplicated()`가 둘 다 있을 때 잇는다: Pawn의 Controller·PlayerState, Pawn Tick이 Controller Tick 뒤라는 간선, 이전 Pawn의 연결 해제. 로컬 PlayerController면 입력 컴포넌트와 카메라 view target도 정한다. `OnPossess`·`OnPossessed`는 권한 쪽 hook이라 부르지 않고 `OnControllerChanged`만 부른다. CameraDirector는 복제하지 않고 양쪽이 각자 만든다.
- `NetHost` 없이 `NetMode::Client`로 여는 시험은 요청을 직접 남긴다. 조용히 바로 시작하는 경로는 없다.
- NW4에는 GameState 복제가 없다. 그 단계의 클라이언트 World는 1·2번까지 가고 Initialized로 남았다. 3번부터는 NW6f가 잇는다.
- 2번은 World가 Initialized일 때도 월드 스트리밍이 공간 밖 셀을 읽고 편입한다는 뜻이다. WS6에서 시험으로 확인한다.

### 44.7 월드 전환 이어받기(21.3절)

- `MapDesc::keepPlayers`(기본 거짓). `NetHost::TravelTo`가 켠다. 꺼져 있으면 21.3절 그대로 `Logout`한다.
- **정리 대상.** 지금 `GameInstance::CleanupPlayers`는 LocalPlayer만 돈다. 서버에는 LocalPlayer가 없으므로 그대로면 원격 플레이어가 21.3절 순서를 거치지 않는다. `GameplayWorldSubsystem`의 Controller 목록에 있는 PlayerController 전부를 돌게 바꾼다. 재접속을 기다리는 것도 든다. 전환과 종료 모두 같다.
- 켜져 있으면 PlayerController를 파괴하기 전에 `GameDirector::OnTravelDetach(controller, TravelRecord&)`를 부르고, 그 PlayerController의 `OnFrameworkEndPlay`는 `Logout`을 건너뛴다. 정리 순서(Pawn → PlayerController)는 같다. 접속은 `NetPlayer`가 유지한다.
- **객체를 복사하지 않고 기록으로 넘긴다.** 요청의 `CopyForTravel`은 UE `CopyProperties`처럼 옛 PlayerState에서 새 PlayerState로 복사하는 모양이다. Rocks `OpenWorld`는 옛 World를 파괴한 뒤 새 World를 만들므로(18.5절) 두 객체가 함께 살아 있는 때가 없다. 그래서 `PlayerState::SaveForTravel(TravelRecord&)`와 `RestoreFromTravel(const TravelRecord&)` 둘로 나눈다.
- `TravelRecord`는 이름 → 값(수·문자열·에셋 참조·리플렉션 구조체)의 기록이다. World 객체의 handle은 새 World에서 뜻이 없으므로 넣으면 `InvalidArgument`다.
- 기록은 플레이어마다 하나이고 열쇠는 계정 ID, 계정이 없으면 `Player` handle이다. 재접속을 기다리던 플레이어의 기록도 남은 대기 시간과 함께 넘긴다. 게임 전체의 상태(요청의 "게임이 등록한 이어받기 객체")는 `GameDirector::SaveForTravel`·`RestoreFromTravel`이 쓰는 기록 하나에 담는다.
- GameInstance가 새 World의 Login까지 기록을 든다. 기본 구현은 `playerName`과 `isSpectator`를 넘긴다. `playerId`는 새 World의 GameDirector가 다시 매긴다. 새 World를 여는 데 실패하면 기록을 버리고 접속을 닫는다.

### 44.8 캐릭터 이동의 고정 스텝 경로(35장)

이동은 단독 실행에서도 고정 스텝 하나로 돈다(게임 네트워킹 NWD31). 지금은 PrePhysics 가변 Tick에서 프레임 delta로 돈다(35.4절).

- **모듈 경계.** `CharacterMovementComponent`(Gameplay)는 네트워크 타입을 모른다. 이동 한 스텝을 `SimulateMovementStep(const CharacterMoveInput&, const MovementStepContext&)`로 내고, 컴포넌트가 `NetSteppable`(Gameplay, 네트워크 타입 없음)로 그것을 부른다. 단독 실행과 네트워크 세션 모두 `StepSimulate` 단계의 `NetStepSubsystem`이 돌린다(ERD279).
- **입력.** 가변 Tick은 입력을 모으기만 한다. 고정 스텝이 여럿인 프레임은 같은 이동 방향을 스텝마다 쓰고, 점프처럼 눌린 순간이 뜻인 입력은 첫 스텝이 한 번만 쓴다. 스텝이 0번인 프레임의 입력은 다음 스텝까지 남는다.
- **화면.** 스텝 사이는 보간 비율로 화면용 하위 트리만 보간한다(게임 네트워킹 9.8절). 단독 실행도 같다. 그러지 않으면 화면이 60 Hz보다 빠를 때 이동이 끊겨 보인다.
- 35장을 고칠 때(NW12) 정할 것:
  - 애니메이션 순서. 이동이 Physics 단계로 가면 PrePhysics의 애니메이션은 지난 프레임의 이동 상태를 본다. root motion은 반대로 애니메이션이 이동보다 앞서야 한다.
  - 움직이는 바닥. 가변 Tick에서 움직인 바닥은 프레임의 첫 스텝에서만 위치가 바뀐다. 바닥도 고정 스텝에서 움직일지 정한다.
  - Tick 간선. 지금 이동은 Controller Tick과 바닥 Tick 뒤로 순서가 걸려 있는데 15.3절은 Fixed hook과 가변 hook 사이의 간선을 받지 않는다. 고정 스텝 안의 새 순서(Controller 입력 → 바닥 → 이동)를 정한다.
  - 이동의 겹침·hit 이벤트를 재실행에서 한 번만 내는 방법.
- ERD90(단독 실행 경로만)은 NW12까지 유효하다.

### 44.9 객체 단위 권한

지금 `GameplayWorldSubsystem::HasAuthority`는 World 하나의 답이다. 게임 네트워킹 6.14절(NWD57)에 맞춰 객체 단위로 넓힌다. World 값(`World::HasAuthority`)과 `Actor::HasAuthority`의 선언은 Sparks EI12와 함께 정했다.

- `Actor::HasAuthority()`와 `Component::HasAuthority()`를 World 모듈에 둔다. 권한 World(서버, 단독 실행)에서는 참이다. World가 권한 World인지는 만들 때 정한다(`WorldDesc::hasAuthority`, `WorldCreateDesc::hasAuthority` — 스트리밍 방식 `streamingMode`도 같다). `OpenWorld`가 `NetMode`로 채운다. 그래서 WorldSubsystem의 `Initialize`와 그 안에서 만든 Actor의 `OnAwake`도 맞는 답을 받는다. `GameplayWorldSubsystem::HasAuthority`는 이 값을 읽는다. 게임 프레임워크 없이 만든 World는 권한 World다.
- 클라이언트 World에서는 **로컬 묶음**만 참이다. 서버에서 복제로 받지 않았고, 루트 Actor와 그 component에 복제 클래스가 하나도 없는 묶음이다. 복제 클래스는 자기나 base에 복제 필드 또는 RPC가 있는 클래스다(RPC는 NW7부터 센다). `Actor`와 `Component` 자신의 복제 필드(44.13절)는 모두가 가지므로 세지 않는다. 타입 등록이 정한 복제 필드 수를 `Actor`나 `Component`의 수와 견줘 정하고, 답은 `World::IsReplicatedClass`다. component가 아닌 소유 객체는 World 장부에 없어 세지 않는다. 복제로 받는 소유 객체는 루트도 복제로 받은 것이다.
- 답은 World의 Actor 레코드에 있는 표시 둘로 정한다. "복제로 받음"(`World::MarkActorReceived`, 묶음 편입은 `ActorAdoptOptions::received`)과 "묶음에 복제 클래스가 있음"이다. component는 자기 Actor의 답을 쓴다. 물을 때마다 묶음을 훑지 않는다. 표시는 객체를 장부에 넣을 때 서고(끝내지 않은 component도 붙는 순간), component 하나를 뺀 뒤에만 다시 정한다. Actor를 정리하는 동안에는 그대로라 정리 hook이 순서와 관계없이 같은 답을 받는다. 묶음 편입은 한 호출 안에서 `OnAwake`까지 돌므로 "복제로 받음"을 나중에 세우면 늦다. 그래서 편입 인자로 받는다.
- 복제가 끊겨 남은 객체(`StopReplication(keepOnClients)`)는 거짓이다. UE `TearOff`와 다르다. 표시를 그대로 두는 것으로 충분하고, 뒷정리는 `OnNetDetached`에서 한다.
- **World 단위 판정이 남는 곳.** Controller의 PlayerState 만들기(44.6절), Possess, AI 자동 Possess는 "이 프로세스가 서버 쪽인가"를 묻는 것이라 World 단위 값을 쓴다. 객체 단위로 바꾸면 클라이언트가 로컬로 만든 Pawn이 Possess를 시작한다.

### 44.10 결정

| ID | 결정 | 이유 |
|---|---|---|
| ERD170 | 누적 배율과 멈춤은 `TimeStepPolicy`가 아니라 `GameClock` 상태 | 44.1절 |
| ERD171 | 네트워크 자리 일곱(ERD252로 하나 더함), 등록은 `NetHost`, Initialized World에서도 실행 | 44.2절 |
| ERD252 | `NetStarted`를 따로 둔다 | `NetReceive`는 시작 처리 앞이라 받은 RPC가 `OnStart`보다 먼저 돌고, 시작 알림 안에서 돌리면 같은 묶음의 다른 Actor가 시작 전이다 |
| ERD276 | 스크립트 자리 `ScriptStarted`를 `NetStarted`와 따로 둔다 | 자리마다 등록이 하나이고 `NetStarted`는 `NetHost`가 쓴다 |
| ERD172 | 스텝마다 물리 결과 반영은 World 단위로 켜고 기본은 끔 | 단독 실행의 비용과 이벤트 시점을 바꾸지 않는다 |
| ERD173 | `GameInstanceClient`가 인스턴스 여럿을 가진다. Engine의 client는 하나 | Engine의 수명 계약(18.2절)을 바꾸지 않는다 |
| ERD174 | 화면·소리만을 위한 World Subsystem은 스스로 표지를 달고 서버 인스턴스가 뺀다 | 렌더·오디오가 이미 Subsystem 유무로 붙고, 목록은 모듈이 자동으로 더하므로 설정에서 빼는 것으로는 모자란다 |
| ERD175 | `Player` 기반과 `PlayerJoinInfo`를 Gameplay에 둔다 | Gameplay가 NetGame에 의존할 수 없다 |
| ERD176 | 네트워크 클라이언트의 `BeginPlay`는 복제된 `hasBegunPlay`가 요청하고 다음 `OnEngineTick`이 부른다 | 서버보다 먼저 시작하지 않고, Tick 안에서는 시작할 수 없다 |
| ERD177 | 월드 전환은 `TravelRecord`로 넘긴다 | 옛 World와 새 World가 함께 살아 있지 않다 |
| ERD178 | 이동 스텝 함수는 네트워크 타입 없이 Gameplay에 두고 `NetGame`이 연결한다 | 이동 경로가 하나이고 의존 방향이 유지된다 |
| ERD279 | (ERD178의 부르는 쪽을 바꿈) 단독 실행과 세션 모두 `StepSimulate` 단계의 `NetStepSubsystem`이 이동 스텝을 부른다 | 부르는 쪽이 둘이면 한 tick에 두 번 움직이는 것을 막는 장치가 따로 있어야 한다. 단독 실행과 예측의 순서도 같아진다 |
| ERD179 | `NetHost`는 GameInstance Subsystem이 소유하고 World 열기·닫기 hook으로 붙는다 | 월드 전환과 World 없는 동안에도 접속이 살아야 한다 |
| ERD180 | `HasAuthority`는 객체 단위이고 답은 루트 Actor의 표시. 프레임워크의 서버 쪽 판정은 World 단위로 남긴다 | 44.9절 |
| ERD181 | 클라이언트 World의 PlayerController는 `SetPlayer` 전에도 로컬 | 소스가 없으면 첫 셀 보고와 `PlayerStart`가 서로 기다린다 |
| ERD182 | 매치 배정은 Gameplay 값 타입 `MatchMapInfo`로 받는다 | Gameplay가 네트워크 모듈에 의존할 수 없다 |
| ERD190 | 원격 플레이어의 PlayerController는 `SpawnPlayerController`가 만들 때부터, 곧 어떤 hook이 돌기 전부터 로컬이 아니다. `IsLocalController()`는 "원격이 아님"이다 | 클라이언트 World에는 원격으로 이은 것이 없으므로 ERD181이 따로 검사하지 않고도 성립한다 |
| ERD191 | 접속 값(계정·이름·옵션)은 `Player`가 복사해 갖는다 | Login·재로그인·월드 전환이 같은 값을 쓰고, 연결의 메모리에 기대지 않는다 |
| ERD192 | 비활성 PlayerState의 수명은 Actor LifeSpan으로 센다 | UE와 같고 따로 도는 시계가 없다 |
| ERD193 | GameInstance의 `NetMode`는 `Standalone`과 `Client` 사이에서 바뀔 수 있고 다음 `OpenWorld`부터 듣는다 | 메뉴는 혼자 돌다가 접속하면 클라이언트가 된다. 도는 World의 권한은 바뀌지 않는다 |
| ERD194 | 월드 이름은 `GameInstanceConfig::resolveMap`이 맵으로 바꾼다. 없으면 기본 맵의 이름만 안다 | 서버가 알린 이름을 그대로 파일 경로로 쓰지 않는다 |
| ERD203 | Actor 관찰자는 여럿이고 알림은 구조체 하나(`ActorNotice`)다. `Starting`은 `OnStart`보다 먼저이고 꺼진 Actor에도 온다 | 복제와 AI perception이 함께 듣는다. `OnStart`가 쓴 값과 꺼 둔 채 만든 Actor를 놓치지 않는다 |
| ERD204 | `owner`·`instigator`·`enabled`·`hidden`은 `Actor`의 복제 필드, `enabled`는 `Component`의 복제 필드다. `owner`·`instigator`는 저장하지 않는다 | UE `AActor`와 같다. 켜짐은 UE에 없는 상태라 더한다 |
| ERD205 | 미룬 편집 효과를 대기열에 넣지 못하면 다음 flush가 World를 모두 훑는다 | 효과를 버리면 꺼졌다고 답하는데 Tick은 도는 Actor가 남는다 |
| ERD206 | 복제 설정의 알림은 `replication` setter의 `Apply` 한 곳에서 낸다. 함께 복제할 객체의 목록은 Actor 레코드가 갖는다 | 편집 화면에서 바꾼 것도 놓치지 않는다. 목록의 수명을 따로 돌보지 않는다 |
| ERD213 | 서버에서 받은 Actor의 수명(`SetLifeSpan`)은 서버가 놓을 때까지(`World::ReleaseReceivedActor`) 세지 않는다. 언리얼의 권한 검사와 같다. 놓을 때 값이 있으면 그때부터 센다 |
| ERD208 | 시작에 실패한 것을 게임이 없앤 것과 가르는 `World::DidActorFail`·`DidComponentFail`. 복제가 받은 Actor의 실패를 알리는 데 쓴다 |
| ERD209 | 서버가 살려 두는 Actor(`World::IsActorHeldByServer`)는 엔진이 스스로 없애지 않는다(killZ, 월드 경계, 데칼 fade, 끝난 효과). 언리얼의 `CheckStillInWorld`와 같다 |
| ERD210 | 없어지는 부모의 자식은 월드 위치를 지키며 살아남을 바깥 조상에 붙거나 루트가 된다. 다른 Actor의 자식은 없어지는 Actor의 `OnDestroy` 뒤, component를 정리하기 앞에서 옮긴다 | 상대 값을 그대로 두면 원점 근처로 튄다. 월드 위치를 지키는 것은 언리얼과 같고, Actor를 없앨 때도 바깥 조상에 붙이는 것은 다르다(게임 네트워킹 6.34절) |
| ERD211 | 위치를 서버에서 받는 Actor(`World::IsActorMovedByServer`)의 루트는 물리 body가 `Kinematic`이고, 엔진의 이동 코드(이동 component, root motion, controller, 용수철)가 옮기지 않는다. 용접은 `Dynamic`인 것처럼 한다 | 게임 네트워킹 NWD76 |
| ERD212 | 배치 Actor의 복제 명단과 배치 번호는 World가 편입할 때 적는다 | hook이 바꾸기 전의 구성을 아는 곳이 여기뿐이다. 두 컴퓨터가 같은 차례를 만든다(게임 네트워킹 6.50절) |

### 44.11 시험(완료 조건)

- 시계: 배율 0.9·1·1.1에서 같은 게임 시간의 스텝 수, 가변 delta와 게임 시간 불변, 범위 밖·NaN 거부, 배율을 바꾼 프레임의 보간 비율, 멈춤 중 가변 delta만 흐름, pause·단일 스텝, `SetPolicy` 뒤 배율 유지.
- 단계: 여섯 자리와 이웃 자리의 전체 순서를 스텝 0·1·3번 프레임에서 비교. pause 중 도는 자리, Initialized World, 한 자리의 실패가 뒤 자리를 막지 않음, 스텝 문맥의 번호와 수, `NetReceive`에서 Spawn한 Actor가 같은 프레임에 `OnStart`를 받음.
- 물리: 켠 World에서 스텝마다의 컴포넌트 자세와 이벤트 수, 스텝 0번 프레임의 깨움 이벤트. 스텝 3번 프레임에서 Kinematic 목표가 1/3씩 가서 프레임 끝에 닿고, 가변 Tick에서 준 힘이 세 스텝 모두에 듣고, hit hook에서 준 힘은 다음 스텝에만 듣고, `OnEndPhysics`는 한 번. 끈 World의 결과가 지금과 같음.
- 연결: World 없이 접속 승인을 받음, `OpenWorld` 성공·단계별 실패·World 직접 파괴에서 열기·닫기 hook의 짝, 월드를 바꾼 뒤에도 tick rate 유지, World가 없을 때 접속 닫기.
- 인스턴스: 둘을 만들고 한쪽만 월드 전환·제거, 서로의 Subsystem·LocalPlayer가 보이지 않음, Tick·종료 순서, World 만든 순서가 반대여도 같은 결과, 두 번째 인스턴스 시작 실패의 역순 정리, World Tick 안 추가·제거 거부, `moduleSubsystems`를 켠 서버 World에 렌더 장면·오디오 상태가 없음.
- 접속: 승인 거절과 문구, LocalPlayer·원격 Player의 같은 Login 순서, 끊김 → 재접속과 끊김 → 시간 초과의 hook 순서, 끊긴 동안 Pawn 유지와 나간 뒤 Pawn 없음, 비활성 PlayerState의 이어받기·수명·상한.
- 클라이언트 시작: `hasBegunPlay`가 오기 전 `OnStart`가 돌지 않음, 온 다음 프레임에 한 번만 시작, 시작 실패와 시작 전 World 닫기. GameState·Controller·PlayerState·Pawn의 도착 순서를 모두 바꿔도 같은 결과이고 PlayerState는 하나.
- 공간 셀이 있는 월드의 접속: PlayerController 도착 → 셀 읽기 → `ready`인 `LevelReport` → `PlayerStart`가 막히지 않고 끝남, `SetPlayer` 전에는 입력이 들어오지 않음, 스트리밍이 없는 월드의 빈 보고.
- 재접속: 같은 `NetPlayer` handle이 유지되고 RPC 문맥의 플레이어가 같음.
- 매치 배정: 기본 구현이 맵을 엶, 재정의한 게임의 실패가 배정 거절로 감, 이미 World가 열린 서버의 배정.
- 권한: 권한 World의 모든 객체가 참. 클라이언트 World에서 복제로 받은 객체, 복제 클래스를 로컬로 만든 객체, 로컬 Actor에 복제 component를 붙인 때와 뗀 때, 복제가 끊겨 남은 객체, 복제 클래스가 없는 로컬 묶음의 답. Actor와 그 component의 답이 늘 같음.
- 월드 전환: 원격·로컬·재접속 대기 플레이어 모두 `Logout` 없이 `OnTravelDetach` 한 번, 기록 복원, handle 거부, 새 World 열기 실패 때 기록 폐기, `keepPlayers`가 꺼진 전환은 지금과 같음.
- 이동: 같은 입력을 30·60·144 Hz 화면에서 돌려 스텝마다의 상태가 같음, 점프 한 번이 스텝 여럿인 프레임에서 한 번, 스텝 0번 프레임의 입력 유지, 연결부를 붙이고 뗀 프레임에서도 스텝마다 한 번만 이동.

### 44.12 NW4c1 세부

NW4c를 셋으로 나눈다. **c1**은 이 장의 World·Gameplay 부분이고, **c2**는 `NetGame` 모듈(`NetInstanceSubsystem`·`NetHost`·`NetPlayer`), **c3**은 명령·CVar·통계다. c2와 c3은 [게임 네트워킹 5.11절](../GameNetworking/05-Session.ko.md)에 적는다.

**엔진 단계.** `NetReceive`와 `NetSend` 둘만 더한다. `NetStepBegin`은 NW7b에서 더했고 서버 World만 등록한다. `NetStarted`는 NW7c에서 더했고 서버에 접속한 World만 등록한다. 나머지 셋은 쓰는 쪽이 생기는 NW11에서 더한다.

**GameInstance Subsystem hook.** 셋 다 `GameInstance&`를 받는다. Subsystem은 GameInstance 포인터를 남길 수 없는데 `OnInstanceTick`은 `OpenWorld`를 불러야 한다.

- 열기는 초기화 순서로 부른다. 하나가 실패하면 성공한 것만 역순으로 닫고 `OpenWorld`가 `NetworkAttach` 단계 실패로 끝난다. 실패한 Subsystem의 `OnWorldClosing`은 부르지 않는다.
- 닫기는 역순이고 연 World마다 정확히 한 번이다. 부르는 자리는 넷이다: 21.3절 정리와 `EndPlay` 뒤, 열기에 실패해 World를 버리기 앞, 엔진 종료의 `EndPlay` 뒤, 그리고 누가 World를 직접 파괴한 `EngineClient::OnWorldDestroyed`(이때 World는 이미 `Destroyed`이지만 저장소는 유효하다).
- `OnWorldEnding`은 `CurrentWorld()`를 비우기 앞이다. 그 안의 `LogoutPlayer`는 여느 때처럼 PlayerController까지 내보낸다. 그 안에서 World를 파괴해도 된다. 그러면 닫기 hook이 그 자리에서 오고, 남은 Subsystem의 `OnWorldEnding`은 부르지 않는다.
- `BeginPlay`가 실패했을 때 World가 이미 `Playing`이면(`StartPlay`가 시작한 뒤 오류를 돌려줌) 보통 닫기와 같은 순서로 끝낸다: `OnWorldEnding` → 21.3절 정리 → `EndPlay` → `OnWorldClosing`.
- 게임 World가 아닌 종류(`Editor`·`Preview`·`Inactive`)에는 부르지 않는다.
- `OnInstanceTick`은 미룬 `OpenWorld`보다 앞이고, 그 안의 `OpenWorld`는 바로 실행된다.
- 시작하지 않은 World(서버의 시작을 기다리던 클라이언트, 열다가 실패)는 `EndPlay`가 할 일이 없으므로 닫기 hook 때 Actor가 아직 살아 있다. 등록을 푸는 쪽은 이것을 견뎌야 한다.
- `SetNetMode`는 옛 World를 닫는 hook까지 되고, 새 World를 만들기 시작할 때부터 여는 일이 끝날 때까지 `Busy`다. 접속을 떠나게 만든 `OpenWorld` 자신이 단독 실행으로 열리게 하려는 것이다.

**OpenWorld의 순서**(월드 스트리밍 WS6와 맞춘 것).

1. 권한과 스트리밍 방식을 정한다.
2. `OnWorldOpening`(`NetworkAttach`).
3. `prepare` → Director → `populate` → LocalPlayer마다 Login. 클라이언트 World는 Director와 Login이 없다.
4. 셀을 기다리고 `BeginPlay`한다. **클라이언트 World는 이 단계를 하지 않고** Initialized인 채 성공으로 끝난다. `GameplayWorldSubsystem::RequestReplicatedBeginPlay()`가 남긴 요청을 다음 `OnEngineTick`이 처리할 때 한다(순서: `OnInstanceTick` → 미룬 `OpenWorld` → 시작 요청). 실패하면 Error 한 줄을 남기고 `ReplicatedBeginPlay()`가 `Failed`가 된다. 다시 시도하지 않는다. 서버의 시작을 기다리는 게임 World가 아니면 요청을 무시한다.

기다리는 동안에도 시계와 물리는 돈다. UE도 물리 Tick을 `BeginPlay` 여부로 막지 않는다. 배치된 동적 물체가 먼저 움직일 수 있고, 복제하는 물체는 서버 상태가 덮는다.

**Player.**

- `Player`는 PlayerController handle과 접속 값 `PlayerJoinInfo`의 복사본을 가진다. 접속 값은 계정 ID, 표시 이름, 옵션 글(`?key=value`), 주소 글, 관리자·개발자 표시다. LocalPlayer의 접속 값은 비어 있다.
- `GameInstance::LoginPlayer(player)`가 LocalPlayer와 원격 플레이어의 로그인 하나다: `Login` → 잇기 → PlayerState에 이름과 계정 넣기 → `PostLogin`. 원격 플레이어는 World가 Playing이고 Director가 있어야 한다(아니면 `NotReady`). 이미 PlayerController가 있으면 `AlreadyExists`다. World Tick 밖이나 엔진 단계(`NetReceive`)에서 부른다.
- PlayerController는 `GameDirector::SpawnPlayerController(player, type)`가 만든다(UE 같은 이름). 원격 표시와 이을 PlayerState를 어떤 hook보다 먼저 정한다. `Login`을 재정의하는 게임도 이것을 쓴다.
- `GameInstance::LogoutPlayer(player)`는 연결을 먼저 끊고, 그 자리에서 `Logout`과 PlayerState 간직을 하고, PlayerController를 파괴 대기에 넣는다. 연결이 없으므로 Pawn도 파괴된다(20.5절). 간직을 프레임 끝까지 미루지 않으므로 같은 프레임에 다시 들어와도 PlayerState를 잇는다. 서버에 접속한 World에서는 이어진 플레이어면 `PermissionDenied`다(게임 네트워킹 6.66절).
- **로그인 hook 안에서 부르는 것.** 그 player의 `LoginPlayer`는 `Busy`다. 그 player의 `LogoutPlayer`는 로그인이 끝나는 자리로 미루고, `LoginPlayer`는 `Cancelled`로 끝난다. 다른 player의 로그인은 된다. `OpenWorld`는 쓰는 중인 World를 없애지 않게 다음 `OnEngineTick`으로 미룬다.
- 끝나지 못한 로그인은 `Logout`을 부르지 않는다. 이었던 PlayerState는 `KeepInactivePlayerState`를 묻지 않고 목록으로 돌려보내고, 새로 만든 것은 파괴한다.
- hot reload로 PlayerController가 재생성되는 것은 퇴장이 아니다. `Logout` 없이 새 PlayerController가 Player와 PlayerState를 잇는다(41.2절).
- `PlayerController::LocalPlayerHandle()`은 `PlayerHandle()`이 된다.

**비활성 PlayerState.** 목록은 GameDirector가 가진다.

- 넣는 조건: 계정 ID가 있고(LocalPlayer는 접속 값이 비어 있으므로 원격 플레이어다), World가 끝나는 중이 아니고, `KeepInactivePlayerState`가 참이다. 계정 ID가 없으면 다시 찾을 열쇠가 없다.
- 넣을 때 GameState 목록에서 빼고 Owner를 비우고 LifeSpan을 300초로 건다. 16개를 넘으면 가장 오래된 것부터 파괴한다. 같은 계정의 것이 이미 있으면 옛것을 파괴한다.
- 다시 들어오면 PlayerController가 새 PlayerState를 만들지 않고 목록의 것을 잇는다: LifeSpan 해제, Owner, GameState 목록. `playerId`는 그대로다. 로그인이 끝나지 못하면 목록으로 돌아간다(수명은 새로 센다).
- 비활성인 것은 GameState가 다시 만들어질 때도 모으지 않는다.

**CleanupPlayers.** `GameplayWorldSubsystem`의 Controller 목록에 있는 PlayerController 전부를 등록 순서로 돈다. Pawn → PlayerController 순서와 `Logout`은 지금과 같다.

### 44.13 Actor 관찰자와 복제 필드(NW6d2)

규칙의 까닭과 네트워크 쪽 쓰임은 [게임 네트워킹 6.22절](../GameNetworking/06c-ReplicationWorld.ko.md)에 있다. 여기에는 World가 지키는 계약을 적는다.

**관찰자.** `World::AddActorObserver(observer, context)`와 `RemoveActorObserver(observer, context)`다. 하나만 두던 `SetActorPlayObserver`를 대신한다. 같은 짝을 두 번 더하면 `AlreadyExists`, 없는 짝을 빼면 `NotFound`다.

| 알림 | 시점 |
|---|---|
| `Starting` | Actor와 그 component의 `OnStart` 앞. Actor마다 한 번. 꺼진 Actor는 첫 시작 처리에서 받고 켜질 때 다시 받지 않는다 |
| `Started` | Actor가 `Playing`이 된 뒤. 앞의 `Started`와 같다 |
| `Ending` | 정리 hook 앞. `Starting`을 받은 Actor면 시작하지 않았어도 온다. World API 밖에서 파괴된 Actor면 객체에 접근할 수 없다 |
| `Ended` | `Ending`을 알린 Actor의 `OnDestroy`까지 돈 뒤, component를 놓고 기록을 지우기 앞. hook이 Actor의 기록을 없애 정리가 일찍 끝나도 `Ending`과 짝으로 꼭 온다. 그때는 객체에 접근할 수 없다. `Ending`과 `Ended` 사이의 소유·복제 설정·component 변경은 알리지 않는다(NW7) |
| `OwnerChanged` | `Starting`과 `Ending` 사이에 소유자가 바뀐 뒤 |
| `ComponentAdded` | `Starting`과 `Ending` 사이에 더한 component의 등록과 `OnAwake`가 끝난 뒤 |
| `ComponentRemoving` | `Starting`과 `Ending` 사이에 component 하나를 정리하기 앞. World API 밖에서 파괴된 것도 온다. 그때는 객체에 접근할 수 없다. 다른 component의 `OnAwake`가 더한 component는 먼저 끝나므로 `ComponentAdded`도 먼저 온다 |

NW6d3이 더하는 알림은 다음과 같다. `ActorNotice`의 `component`는 `object`가 된다.

| 알림 | 시점 |
|---|---|
| `ReplicationChanged` | 복제 설정(`Actor::Replication`)이 바뀌었거나 `SetReplicated(true)`가 끝낸 복제를 다시 켠 뒤 |
| `ReplicationFilterRepeated` | `Actor::SetReplicationFilterData`가 이미 있던 값을 다시 정한 뒤(NW8e1). 필터가 보는 게임의 자료가 바뀌었다는 뜻이다. 값이 바뀌었으면 `ReplicationChanged`만 온다 |
| `ReplicationStopped` | `Actor::StopReplication` 뒤. `keepOnClients`가 함께 온다 |
| `SubobjectAdded`·`SubobjectRemoved` | 함께 복제할 객체를 목록에 넣거나 뺀 뒤. 객체는 이미 없을 수 있다 |
| `ComponentReplicationChanged` | `Component::SetReplicated`나 `SceneComponent::SetReplicateTransform`이 값을 바꾼 뒤(NW6d5d). `OnAwake`가 끝난 component만이다. 그 전에 바꾼 것은 `ComponentAdded`에서 읽는다. `OnEnable`이나 스크립트의 Awake·Enable에서 바꾸면 `ComponentAdded`보다 먼저 온다 |

ST10d1b(RocksStrata 54장)가 더하는 알림은 다음과 같다.

| 알림 | 시점 |
|---|---|
| `AttachmentChanged` | Actor의 루트가 다른 부모에 붙었거나 부모에서 떨어진 뒤. 부모가 없어져 떨어진 것도 온다. 같은 부모의 다른 socket으로 옮긴 것은 오지 않는다. 새 부모는 읽을 수 있지만 위치는 아직 앞 부모 기준일 수 있다. `SetRootComponent`로 루트를 바꿔 부모가 달라진 것도 온다 |
| `LabelChanged` | `Actor::SetLabel`이 편집 이름을 바꾼 뒤. 에디터 데이터가 있는 빌드에만 온다. 편집기의 값 명령은 필드를 바로 쓰므로 오지 않는다(문서가 알린다) |

- 버린 객체를 다음 `AddReplicatedSubobject`가 치울 때도 `SubobjectRemoved`가 온다.
- 모두 `Starting`과 `Ending` 사이에만 온다. 명단의 Actor(44.16절)는 편입할 때부터 온다. 함수의 규칙은 게임 네트워킹 6.23절에 있다.
- 더한 순서로 부른다. 알림 도중에 더한 관찰자는 다음 알림부터 받고, 뺀 관찰자는 그 뒤로 받지 않는다.
- 관찰자는 hook 범위 안에서 돈다. World 구조는 바꾸지 않는다(계약). 소유자, 복제 설정, 함께 복제할 객체도 바꾸지 않는다. 바꾸면 뒤의 관찰자가 새 알림을 지금 알림보다 먼저 받는다. `OwnerChanged`는 그 Actor를 쓰는 중에 온다.
- 편집 World처럼 Actor가 시작하지 않는 World에서는 오지 않는다.
- `Ending`의 조건이 "`Started`를 받은 Actor"에서 "`Starting`을 받은 Actor"로 넓어졌다. `Started`에서 만든 것을 `Ending`에서 지우는 쪽은 만든 적 없는 Actor의 `Ending`을 견뎌야 한다.

**복제 필드.** `Actor`의 `owner_`·`instigator_`는 `WeakObjectRef<Actor>` 필드가 됐다(`Replicated, Transient`). `enabled_`·`hidden_`과 `Component::enabled_`에 `Replicated`를 더했다. 공개 함수의 모양은 그대로다.

- `OwnerChanged`는 `owner` setter의 `Apply`가 낸다. `SetActorOwner`, 편집 되돌리기, 재생성의 참조 교체, 복제가 모두 이 길을 지난다. Spawn 인자와 레벨 편입은 시작 전이라 바로 쓴다.
- 복제로 받은 `owner`는 `SetActorOwner`의 고리 검사를 거치지 않는다. 그래서 소유 사슬은 `World::IsActorOwnedBy(actor, owner)`로만 걷는다. 자기부터 올라가고, 고리에 들면 거짓으로 끝난다. `SetActorOwner`와 AI 시야 판정이 이것을 쓴다.
- `FinishSpawning`은 시작할 때 숨김·충돌·수명의 장부 사본을 필드에 맞춘다. `SpawnActorDeferred` 뒤에 필드로 바로 쓴 값이 화면에 나타나게 하려는 것이다.

### 44.14 받은 Actor(NW6d4 — 게임 네트워킹 6.24절)

| 함수 | 뜻 |
| --- | --- |
| `World::IsActorReceived(actor)` | 서버에서 복제로 받았다. 서버가 놓은 뒤에도 참이다 |
| `World::IsActorHeldByServer(actor)` | 서버에서 받았고 서버가 아직 놓지 않았다. 이쪽 엔진이 스스로 없애지 않는다 |
| `World::DestroyFinishedComponent(component)` | 할 일을 마친 component를 엔진이 없앤다. 서버가 놓지 않은 Actor의, 서버에서 받은 component면 남긴다 |
| `World::SetComponentReceived(component, bool)`·`IsComponentReceived(component)` | 서버에서 받는 component인가. 클라이언트의 복제 계층이 적는다. 받지 않은 Actor의 것을 켜면 `InvalidArgument`다. 클래스로 가르지 않는 까닭은 필드 없는 component도 복제할 수 있기 때문이다(게임 네트워킹 6.35절) |
| `World::ReleaseReceivedActor(actor, keepNetObjects = false)` | 서버가 복제를 끝내고 이쪽에 남겼다. 수명을 지금부터 센다. 메모리가 없으면 `OutOfMemory`이고 다시 부르면 된다. `keepNetObjects`면 받은 소유 객체를 놓지 않고, 부른 쪽이 `DropNetObject`로 하나씩 놓는다. 그 객체에 온 RPC가 시작을 기다릴 때 쓴다(게임 네트워킹 8.15절) |
| `World::DidActorFail(actor)` | `FinishSpawning`이 실패해 World가 없애는 중이다. 정리가 끝나면 거짓이다 |
| `World::DidComponentFail(component)` | 등록, `OnAwake`, Tick 설정, 외부 통로의 시작에 실패해 정리를 기다린다. 정리가 끝나면 거짓이다 |
| `World::NewNetObject`·`DropNetObject`·`HoldsNetObject` | Component가 아닌 부분을 Actor 아래에 만들고(이름은 component처럼 자동으로 붙인다) Actor가 없어지거나 서버가 놓을 때까지 살려 둔다. World를 닫는 데 방해가 되지 않게 Actor 레코드가 갖는다. `Actor`나 `Component`를 물려받은 타입이면 `InvalidArgument`다(World의 장부에 들어야 한다) |

- 재생성은 받은 표시와 놓은 표시를 함께 옮긴다. 잡아 둔 객체는 옮기지 않는다(NW15). component 하나를 재생성하면 그 받은 표시, 서버가 옮기는 까닭, 추적 범위도 옮기고, 새것을 바뀐 것으로 적는다. Actor를 통째로 재생성하면 실행 중에 더한 component의 것도 옮기지 않는다(NW15).
- hook 안에서 게임이 Actor나 component를 먼저 없앤 뒤 그 hook이 실패를 돌려주면 게임이 없앤 것으로 친다.
- `NewNetObject`가 만든 객체는 World가 시작하기 전이어도 Runtime 출처다. 놓으면 다음 증분 GC가 회수한다.

### 44.15 위치의 복제(NW6d5 — 게임 네트워킹 6d장)

| 함수 | 뜻 |
| --- | --- |
| `World::TrackActorTransform(actor, ActorTransformTracking)` | `None`·`Own`·`WithParent`. 루트의 배치가 바뀌면 표시한다. `WithParent`는 부모에서 전해진 것도 표시한다. 루트를 바꾸면 따라간다 |
| `World::TakeMovedActors(out)` | 지난번 뒤로 움직인 Actor를 꺼내고 비운다. 각 항목은 명시한 순간이동이 있었는지(`teleported`), Actor 자신의 배치가 바뀌었는지(`ownMoved`), 그 가운데 순간이동이 있었는지(`ownTeleported`), 자리만 바뀐 것이 아닐 수 있는지(`isRelinked`)를 함께 준다. `ownMoved`와 `ownTeleported`가 거짓이면 부모가 움직였을 뿐이다. `isRelinked`가 거짓이면 부모, socket, 절대 플래그, 용접, 루트가 그대로다. 표시는 목록의 항목에 적고, 목록에 넣을 메모리가 없으면 Actor 레코드에 적어 꺼낼 때 훑는다. 이미 없어진 Actor가 나올 수 있다 |
| `World::SetSpawnTransform(actor, transform)` | `FinishSpawning` 전에 루트의 월드 위치를 정한다. 끝낸 Actor면 `InvalidArgument` |
| `SceneComponent::WorldTransformOrComponents()` | 월드 transform이다. 행렬을 나눌 수 없으면 성분별 근사다. 실패하지 않는다 |
| `World::SetActorMovedByServer(actor, bool)`·`IsActorMovedByServer(actor)` | 위치를 서버에서 받는다. 바꾸면 body의 운동 종류를 다시 정한다. 끄면 용접되지 않은 채 붙어 있던 시뮬레이션 루트를 뗀다 |
| `World::TakeRerootedActors(out)` | 지난번 뒤로 받은 배치를 잃은 받은 Actor를 꺼내고 비운다: 루트가 바뀜, 재생성, 부모의 파괴 때문에 엔진이 뗌. 목록에 넣지 못한 것은 레코드의 bit를 훑어 꺼낸다 |
| `SceneComponent::ApplyReceivedPlacement(const ReceivedPlacement&)` | `{parent, socket, transform, absolute 셋, welded, teleport}`를 한 번에 쓴다. 부모가 null이면 월드 값이다. Mobility를 검사하지 않고 통지와 겹침 갱신은 한 번이다. 새 부모가 자기 아래에 있으면 `InvalidArgument`다(고리를 푸는 것은 부르는 쪽이다). 실패하면 배치는 바뀌지 않는다 |
| `World::SetReceivedVelocity(actor, velocity)` | 받은 속도를 루트와 그 루트를 옮기는 이동 component에 준다. 서버가 옮기지 않는 동안이면 시뮬레이션하는 body에도 준다 |
| `World::MarkActorMoved(actor, teleported)` | 추적하는 Actor를 스스로 움직인 것으로 적는다. 다음에도 봐야 할 것(멈추는 순간의 속도)에 쓴다. 메모리가 없어도 잃지 않는다 |
| `World::MarkActorMoved(const MovedActor&)` | 꺼냈지만 다루지 못한 것을 꺼낸 그대로 되돌려 적는다 |
| `World::TakeActorTeleport(actor)` | 아직 꺼내지 않은 순간이동 둘(`teleported`, `ownTeleported`)을 돌려주고 지운다. 이동은 남는다 |
| `SceneComponent::DetachInPlace()` | 월드 자리를 지키며 뗀다. Mobility를 검사하지 않고 실패하지 않는다. ERD210과 같은 길이다 |
| `World::NewNetObject`·`DropNetObject`·`HoldsNetObject` | 44.14절의 것이다. 서버도 `NetTransform`에 쓴다 |

루트가 아닌 component(NW6d5d — 게임 네트워킹 6.35절):

| 함수 | 뜻 |
| --- | --- |
| `World::TrackComponentTransform(component, ComponentTransformTracking)` | `None`·`State`·`Own`·`WithParent`. `State`는 켜짐, 보임, 게임에서 숨김만 적는다. `Own`은 자기 배치와 용접도, `WithParent`는 부모에서 전해진 것도 적는다. 속도는 적지 않는다. Actor의 추적과 따로다 |
| `World::TakeMovedComponents(out)`·`MarkComponentMoved`·`TakeComponentTeleport` | Actor의 셋과 같은 규칙이다. 항목은 component와 소유 Actor와 순간이동 여부다. 소유 Actor의 루트가 바뀌면 추적하는 component를 모두 적는다 |
| `World::MarkAttachedMoved(component)` | 그 아래에 붙은 다른 Actor와 추적하는 component를 적는다. 사이에 다른 component를 두고 붙은 것도 든다. 가리킬 수 있는지가 바뀌었을 때 복제 계층이 부른다. 루트를 바꿀 때는 World가 옛 루트와 새 루트에 하고, 부모가 바뀐 component에도 한다(붙임, 뗌, 부모가 없어짐). 그 위에 있는 것이 달라졌는데 이미 다시 계산할 것으로 적힌 자손과 부모의 이동을 적지 않는 것(`Own`)에는 다른 표시가 닿지 않는다. 한 번도 추적하지 않은 World는 훑지 않는다 |
| `World::SetComponentMovedByServer(component, bool)` | 이 component의 배치를 서버에서 받는다. 루트라서 서버가 옮기는 것(`SetActorMovedByServer`)과 따로 켜고 끈다. 둘 가운데 하나라도 있으면 `SceneComponent::IsMovedByServer()`가 참이다. 루트라서인지만 묻는 것은 `IsRootMovedByServer()`다 |
| `World::HoldComponentStart(component)` | 아직 등록하지 않은 component를 소유 Actor의 `FinishSpawning`이 함께 시작하지 않게 한다. `FinishAddingComponent`가 푼다. 붙을 곳을 기다리는 component에 쓴다 |

- `ReleaseReceivedActor`는 그 Actor의 모든 component에서 배치를 받는 까닭을 푼다. 푸는 통지에서 component 목록이 바뀌면 처음부터 다시 본다.
- `TakeRerootedActors`에는 배치를 받는 component가 부모를 잃거나 다시 붙은 Actor도 든다.
- 뼈마다의 body(ragdoll)는 `IsRootMovedByServer()`일 때만 멈춘다. 그 뼈에 용접한 자식이 답하는 시뮬레이션 여부도 같다. 배치를 받는 mesh의 ragdoll은 돌지만 component를 옮기지 않는다. 풀면 그때의 자리부터 다시 루트 body를 따라간다.

- 추적 표시와 목록은 복제를 켠 World에서만 쓴다. 단독 실행에서는 이동마다 bool 하나를 읽는 비용이다.
- ERD210은 네트워크와 무관하게 모든 World에 적용된다. Level을 내릴 때도 다른 Level에 남는 자식에 적용한다. `EndPlay`가 Actor를 없애는 동안에도 적용한다. World의 메모리를 걷는 정리(`TearingDown`)에만 적용하지 않는다.
- `PrimitiveComponent`는 받은 용접 여부를 기억한다. 자기나 조상의 body가 늦게 생기거나 다시 만들어져도 서버와 같게 합친다(게임 네트워킹 6.33절). 떼면 잊고, 놓은 뒤에는 이쪽 설정이 정한다.
- `Actor::Velocity()`는 루트가 시뮬레이션하면 body의 선속도다(언리얼 `GetVelocity`와 같다). 루트가 용접돼 있고 용접 루트가 시뮬레이션하지 않으면 용접 루트의 `ComponentVelocity`다. 언리얼은 자기 `ComponentVelocity`를 돌려주어 클라이언트에서 용접된 것의 속도가 0이다.

### 44.16 레벨에 놓인 Actor의 복제(NW6e1 — 게임 네트워킹 6f장)

| 함수 | 뜻 |
| --- | --- |
| `ActorNoticeKind::Placed` | 명단의 Actor를 World에 넣고 묶음의 간선을 고친 뒤, 저장한 자리와 파괴를 반영하거나(`ReceiveSavedActorState`) hook을 부르기 앞에 온다. 저장한 필드 값은 공개하기 전에 이미 쓰였다(`ApplySavedActorValues`). 편입과 묶음 추가(배치된 prefab)에서 Actor마다 한 번이다. 묶음의 모든 Actor에 준 뒤에 첫 hook이 돈다. 명단에 없는 Actor에는 오지 않는다. 뒤에 복제를 켜면 처음부터 손댄 것이라 저장된 값이 필요 없다 |
| `World::SetKeepsPlacedNetActors(keeps)` | 명단을 적게 한다. 서버의 복제가 World에 붙을 때(맵을 편입하기 앞) 켠다. 클라이언트 World(`HasAuthority`가 거짓)는 언제나 적는다. 적을지는 레벨 본문을 넣을 때 한 번 정하고, 배치를 펼친 묶음은 그것을 따른다. 편입 도중에 바꿔도 일부만 든 명단이 생기지 않는다. 이미 편입한 Level에는 명단이 생기지 않는다 |
| `World::PlacedNetActors(level)`·`PlacedNetParts(level)` | 그 Level의 명단과 복제 부분. `AdoptionFinished`부터 ID 순이다. 항목(`PlacedNetActor`)은 Actor, ID, 타입, 위치를 복제하는지, 저장 기록이 있었는지, 복제 부분의 구간, 저장된 모든 component의 수와 타입의 해시다. 편입이 끝나기 전에 없어진 Actor의 것도 견줘야 하므로 넣을 때 읽어 둔다. 없어진 Actor의 자리는 handle만 null이 된다. 복제를 남기고 끊은 뒤에 없어졌으면 `keptOnClients`가 선다. 저장에서 없어진 것도 같다. 클라이언트의 것은 남아야 하므로 파괴와 가린다. 부분(`PlacedNetPart`)은 자기 복제 필드가 있거나 복제 표지를 켠 component다 |
| `World::FindPlacedNetActor(level, entity)`·`IsPlacedNetActor(actor)` | 명단에서 ID로 찾기, 명단의 Actor인지 |
| `World::FindSavedNetActor(actor)`·`SavedNetParts(actor)`·`IsActorPlacedInNetLevel(actor)` | 레벨에서 온 Actor의 저장된 구성(명단에 없어도 답한다). 명단이 있는 Level에 놓인 Actor인지. 꺼진 채 놓인 Actor는 자기 복제 필드가 있는 component나 모르는 타입이라 건너뛴 component가 있을 때만 적는다. 그 밖에는 null이다. 켜지 않은 Actor가 대부분이므로 모두 적지 않는다. 명단(`PlacedNetActors`)에는 나타나지 않고 해시에도 들지 않으며, 클라이언트도 받는 것으로 표시하지 않는다 |
| `World::GetPlacedIndex(component)`·`FindPlacedComponent(actor, index)` | 배치 번호. 실행 중에 더했으면 0 |
| `World::SetKeepsPrefabOrigins(keeps)`·`FindPrefabOrigin(actor)` | prefab으로 만든 Actor의 출처(`PrefabActorOrigin`: 인스턴스 기록, 루트의 번호, component의 수, 지운 번호, 딸린 것이 될 수 있는지)를 적게 하고 묻는다. 서버의 복제가 World에 붙을 때 켠다. 인스턴스 기록에는 override가 지운 루트의 번호도 있다. 이미 만든 것에는 생기지 않으므로 `GetActorLedgerEntry`로 가려낸다. 재생성이 옮긴다(게임 네트워킹 6.59절) |
| `ActorAdoptOptions::prefabParts` | prefab 인스턴스 하나의 출처와 배치 번호(`PrefabAdoption`). 명단이 있는 Level의 `fromLevel` 편입에 주면 `InvalidArgument`다. 그 번호는 명단이 정한다. 모양이 맞지 않아도 `InvalidArgument`이고 아무것도 남지 않는다 |
| `ActorAdoptOptions::deferred` | hook을 돌리지 않고 `SpawnActorDeferred`가 만든 상태로 둔다. Actor마다 `FinishSpawning`을 부르거나 없앤다. `fromLevel`, `spawnedPrefab`과 함께 줄 수 없다 |
| `World::UsesPlacedIndices(actor)` | 배치 번호로 component를 가리키는 Actor인지. 명단이 있는 Level에 놓였거나 `prefabParts`로 편입했다. 출처를 적지 않는 World에서는 서버에서 받은 것만 그렇게 편입한다 |
| `ActorReplication::createOnClients` | 복제하지 않는 Actor를, 함께 만든 복제하는 Actor가 있을 때 클라이언트에도 만들지. 기본은 켜짐이고 편입할 때 한 번 읽는다 |
| `World::PlacedRevision()` | 명단이 있는 Level에 놓인 Actor와 그 저장된 component가 생기거나 없어질 때마다 커지는 번호. 실행 중에 prefab으로 만든 것은 배치 번호가 있어도 세지 않는다. 저장된 ID로 찾아 둔 handle을 다시 찾을지 정하는 데 쓴다(게임 네트워킹 6.58절) |
| `World::GetPlacedLayout(component)` | 저장된 component의 첫 번째부터 이것까지의 타입으로 만든 값. 배치 번호가 같은 두 쪽의 component가 정말 같은 것인지 견준다. 재생성이 옮긴다 |
| `ActorAdoptOptions::entityLinks` | 편입하는 Actor의 약한 참조 자리와, 나중에 올 대상의 Entity ID와 이름 사슬이다. 실행 중 목록(`Spawned`)에 넣을 때만 준다. 편입이 실패하면 하나도 남지 않는다. 이미 있는 대상은 편입하면서 알리지 않고 채운다. 그 뒤에는 대상이 시작을 마칠 때마다 채우고, 담은 Actor가 시작하기 전이 아니면 알린다. 담은 Actor가 없어지면 버린다 |
| `ActorAdoptOptions::standsFor` | 편입하는 Actor마다 대신할 Entity ID다. 그 ID를 다른 Actor가 쥐고 있어 새 ID로 만들 때 준다. 시작을 마치면 연결만 그 ID로 이 Actor를 찾고, 쥐고 있던 것은 찾지 않는다. 그 ID를 받은 Actor가 새로 오면 그친다. 저장하지 않는다. 레벨 인스턴스인 Level과 `Placed`에는 줄 수 없고, 같은 ID를 둘이 대신하거나 묶음의 다른 Actor가 그 ID를 받아도 `InvalidArgument`다 |
| `World::SetEntityLinkFilter(filter, owner)` | 연결을 채우기 바로 앞에 묻는 곳 하나. 채울 자리를 받는다. 거짓이면 채우지 않고 연결을 버린다 |
| `World::TakeEntityLinkNotice(object, field)` | 지금 알리는 변경이 연결이 채운 자리인지. 한 번 답하면 잊는다. 그 통지를 받은 게임의 쓰기와 가린다 |
| `World::DropActorEntityLinks(actor, keeps, owner)` | Actor와 그 component의 연결마다 남길지 묻고 버린다. 클라이언트의 복제가 Actor를 놓기 바로 앞에 부른다 |
| `World::GetLevelNetKey(level)` | 인스턴스 Guid, 레벨 에셋, 셀 번호에서 유도한 값. 에셋도 인스턴스도 없거나, 편입할 때 `LevelAdoptOptions::hasNetKey`를 껐으면(전용 서버에 없는 HLOD 셀) 빈 값 |
| `SavedActorArrival::restored` | 이 Actor나 그 component에 저장 기록이 하나라도 있었다. 자리만이 아니라 값만 되살린 것도 든다. 복제는 이 Actor를 바뀐 것으로 본다 |
| `SavedActorArrival::replicated` | `removed`인 Actor가 없어질 때 클라이언트에도 알릴 것이었다(복제하던 중이거나 `StopReplication(false)`로 클라이언트에서 없앴다 — `World::TellsClientsOfDestroy`). `WorldSaveSource`가 파괴를 적을 때 함께 적는다. 명단에 없던 Actor의 끝을 알리는 데 쓴다. World는 명단에 없던 그런 Actor의 ID를 Level 레코드에 남긴다(`World::RemovedNetActors(level)`). 명단에 있던 것이 거짓이면 `keptOnClients`를 세운다. 적을 메모리가 없으면 명단이 온전하지 않은 것으로 한다 |
| `World::GetLevelRosterState(level)` | 명단이 온전한지와 아니면 그 까닭(명단에 들지 못한 배치의 수와 첫 오류). 배치의 실패가 모두 명단을 줄이지는 않는다. Actor를 World에 넣은 뒤 hook이 실패한 배치의 Actor는 명단에 있고 끝난 구성원이다. 그래서 실패한 수가 아니라, 실패가 있을 때 명단에 넣은 묶음의 수를 배치의 수와 견준다. 모르는 타입이라 건너뛴 객체의 수(`skippedObjects`)도 적는다. 목록의 빈 원소를 세지 않고 본문을 읽은 단계의 수(`LevelAdoptOptions::skippedObjects`)를 받는다. component의 빈 원소는 읽을 때 이미 지워진다. 온전함은 바꾸지 않는다(게임 네트워킹 6.50절) |
| `World::ReclaimReceivedActor(actor)` | 서버가 놓은 받은 Actor를 다시 받는 상태로 돌린다: 놓음 표시를 내리고 수명을 멈춘다. 할당하지 않는다. 놓을 때 GC에서 풀어 준 객체(`NewNetObject`)는 다시 쥐지 않는다. 다시 묶는 것은 저장된 구성뿐이고 그것은 Actor가 쥐고 있다. 더 있던 부분은 구성의 레코드가 새로 만든다. 서버가 옮기는지는 뒤에 오는 배치가 정한다. 받은 적이 없으면 `InvalidArgument`, 파괴를 기다리는 중이면 `Destroyed` |
| `World::RequestLevelReload(level)`·`AddLevelReloader` | 레벨을 올린 곳에 내렸다 다시 올리라고 부탁한다. 월드 스트리밍과 `LevelInstanceSubsystem`이 자기 레벨이면 받는다. 맡은 곳이 없으면 `NotFound`다. 받은 쪽은 부탁만 적고 다음 갱신에 한다. 그래서 통지 안에서도 부를 수 있다. 옛 Level이 World에서 다 정리된 뒤에 올린다. 같은 ID의 Actor가 남아 있으면 편입이 `AlreadyExists`다 |

- 명단은 `RecordActorBatch`가 Level 레코드에 적는다. 실패하면 묶음과 함께 되돌린다. 단독 실행과 편집 World에서는 적지 않는다. key가 없는 Level에도 적지 않고, 클라이언트도 그 안의 Actor를 받는 것으로 표시하지 않는다(서버가 실행 중에 생긴 것으로 새로 보낸다). `AdoptionFinished` 뒤에 넣은 묶음은 명단에 들지 않는다. 배치 번호는 언제나 적는다(component 레코드의 2 byte. 65,535를 넘는 자리는 0).
- 클라이언트 World는 명단의 Actor를 넣을 때 받는 Actor로 표시한다(`IsActorReceived`). 위치를 복제하면 서버가 옮기는 것으로도 표시한다. 명단에 적힌 component도 같다(`IsComponentReceived`, `replicateTransform`이면 서버가 옮김). hook보다 앞이다.
- 클라이언트 World(`HasAuthority`가 거짓)에는 `WorldSaveSubsystem`을 만들지 않는다. 되살리지도 담지도 않는다. 대기 중인 되살리기(`WorldSaveEngineSubsystem`)는 클라이언트 World를 열 때 버리고 경고한다.
- 명단의 Actor는 편입할 때부터 관찰자에게 알린다(`Ending`, component, 복제 설정, 소유). 지금은 `Starting`부터다. 표시는 `startAnnounced`와 따로 두고, `Starting`은 전처럼 시작할 때 한 번 온다. `startAnnounced`를 보는 곳을 모두 새 표시와 함께 고친다: `NoticeAnnouncedActor`, `ReplicationStopped`(`WorldActorReplication.cpp`), `Ending`(`WorldDestroys.cpp`), 관찰자 쪽의 `IsActorStartAnnounced`(`NetWorldReplication::SyncActor`). AI의 지각은 등록한 원천만 빼므로 그대로다. 새 표시까지 함께 묻는 것은 `World::IsActorAnnounced`다. 표시는 묶음의 `Placed`를 부르기 바로 앞에 한꺼번에 세운다. `Placed`는 레벨 listener의 `Adopted`보다 앞이다. 네트워킹이 여기서 저장된 값을 담으므로, 게임 코드인 listener가 바꾸기 전이어야 한다(게임 네트워킹 6.55절). 받은 관찰자는 읽기만 한다. 레벨을 넣고 없애는 것은 레벨 listener 안과 같이 `Busy`다. 없앨 수 있으면 listener가 `Adopted`도 `Removing`도 받지 못하거나, 스트리밍 셀의 상태가 읽는 중에 머문다.
- 명단이 있는 Level의 레벨 Actor에 복제를 켜면(값이 켜짐으로 쓰이면) 그 순간부터 관찰자에게 알린다. `OnAwake`가 켠 Actor가 `Starting` 앞에 없어지거나 복제를 끝내도 `Ending`과 `ReplicationStopped`가 간다. 클라이언트에는 레벨이 준 같은 Actor가 있으므로, 알리지 않으면 그쪽에만 남는다. 실행 중에 만든 Actor는 전처럼 `Starting`부터다. 그 앞에 없어지면 클라이언트는 있었던 줄도 모른다.
- `StopReplication(false)`로 끝낸 배치 Actor는 "클라이언트에서 없앰"을 적는다. `netStopped`만으로는 남기고 끝낸 것과 가리지 못한다. 켜면 `InvalidArgument`다. 재생성이 옮긴다. `WorldSettings`와 레벨 스크립트에는 `StopReplication(false)`가 `InvalidArgument`다. 레벨과 수명이 같아 클라이언트의 `DestroyActor`도 거절한다.
- 재생성은 명단의 자리와 배치 번호를 새 객체로 옮긴다. Actor를 다시 만들면 옛 component와 배치 번호의 짝을 끝내기 전에 적어 두고, handle을 옮기는 단계(`RemapRegeneratedHandles`)에서 새 component에 준다. 대신할 것이 없는 부분은 null이 된다. component만 다시 만들어도 같은 길이다. 배치 번호와 함께, 받는 component인지와 서버가 옮기는지도 옮긴다. 시작 앞의 알림 표시도 새 Actor가 이어받는다. 재생성한 Actor에는 `Placed`가 다시 오지 않는다. 명단은 저장된 구성의 기록이라 재생성이 바꾸지 않기 때문이다.
- World를 여는 쪽에서 되살리기를 버리는 일은 클라이언트 World에만 만드는 작은 관리자(`WorldSaveClientGuard`)가 한다. 읽는 중이던 되살리기도 취소한다. `WorldSaveSubsystem`이 없어 가져갈 곳이 없기 때문이다.
- `LevelInstanceActor`는 복제 필드 `source`(`LevelInstanceSource`)로 서버에 올라와 있는 레벨을 받는다: 인스턴스 Guid, 레벨 에셋, 레벨의 Transform(줄이지 않은 값). 서버는 실행 중에 만든 것에만, 로드에 성공했을 때 채우고 그 레벨을 내리면 비운다. 레벨에 놓인 것은 자기 ID와 값, 루트의 자리를 쓴다. 서버에서 받은 실행 중의 것은 Guid가 올 때까지 로드하지 않고, 값이 바뀌면 내렸다 새 값으로 올린다. 이 Actor의 복제는 기본으로 꺼져 있다(언리얼과 같다). 레벨에 놓였어도 그 Level에 key가 없으면 실행 중에 만든 것과 같이 다룬다. 클라이언트가 받는 것은 서버가 새로 보낸 Actor이기 때문이다.
- 레벨을 올리는 동안의 일은 끝난 뒤에 반영한다. 편입 알림이나 hook이 그 Level을 다시 올리라고 하면 부탁을 적어 두고 다 올린 뒤에 한다. hook이 그 Level을 없앴으면 올린 것으로 치지 않고 `source`를 채우지 않는다. 서버의 값이 바뀌어 다시 올리려던 옛 Level이 먼저 없어지면 새 값으로 올린다.
- `LevelInstanceSubsystem`은 같은 인스턴스 Guid의 Level이 내려가는 중이면 그것이 정리될 때까지 로드를 미룬다. 다시 올릴 때만이 아니라, 바깥 셀이 내려갔다 바로 올라와 같은 ID의 Actor가 새로 생길 때도 같다. 전에는 뒤의 경우에 편입이 `AlreadyExists`로 실패할 수 있었다. 같은 Guid를 쥔 다른 `LevelInstanceActor`가 파괴를 기다리는 중이어도 기다린다. 클라이언트에서 관심 밖으로 나갔다 바로 돌아온 Actor가 그렇다. 살아 있는 둘이 같은 Guid를 쥐면 기다리지 않는다. 편입이 오류를 남긴다.
- 로드한 뒤 Actor의 루트가 1 cm나 0.1도 넘게 움직이면 한 번 경고한다. 레벨의 내용은 따라가지 않기 때문이다. 틱마다 인스턴스 하나씩 돌아가며 보아 비용이 인스턴스 수에 비례하지 않는다.
- 시험: 알림의 차례(저장한 필드 값 → 간선 → `Placed` → 저장한 자리와 파괴 → hook), 편입과 시작 사이의 알림, 클라이언트 World에 저장 관리자가 없음, 다시 올리기의 부탁, prefab을 펼친 묶음, 실패마다의 되돌림, 두 World의 명단과 key가 같음, 재생성(시작 앞, 클라이언트, component만), 클라이언트의 첫 hook에서의 권한, `OnAwake`가 복제를 켠 Actor가 시작 앞에 없어짐, 편입 도중에 명단을 켜고 끔, `Placed` 안에서 자기 Level을 없애면 `Busy`, `Placed`가 `Adopted`보다 앞임, hook 안에서 자기 Level을 없앰.
