# 엔진 런타임 — 5. 시간

[목차](README.ko.md)

## 5. 시간

Core에 `Core/Time/GameClock.h`를 둔다(계획 8.3절의 StepPlanner).

- `TimeStepPolicy{fixedStepSeconds, maxFrameDeltaSeconds, maxSubsteps}`.
- `GameClock::Advance(realDeltaSeconds) → StepPlan{unscaledDelta, delta, fixedSteps, fixedStep, alpha, droppedSeconds}`.
- 실제 시간 delta는 `maxFrameDeltaSeconds`로 자른다. 게임 delta = 잘린 실제 delta × scale이며 pause면 0이다. 고정 accumulator에는 게임 delta만 더하므로 scale·pause가 같은 값을 두 번 적용하지 않는다.
- 한 프레임의 고정 스텝 수는 `maxSubsteps`를 넘지 않으며, 넘는 누적은 버리고 `droppedSeconds`로 보고한다.
- 네트워크 클라이언트가 쓸 고정 누적 배율(스텝 길이는 그대로, 쌓이는 속도만 [0.9, 1.1])은 [44.1절](44-NetworkWorld.ko.md)이다(설계만).
- pause 중 `RequestSingleStep(debugDelta)`은 단일 스텝을 요청하고, 다음 `Advance`가 이를 소비해 고정 스텝 정확히 한 번과 디버그 delta(생략 시 fixedStep)를 계획한다(`StepPlan::singleStep`). 실제·unscaled 시간은 측정값 그대로 흐르고, World는 그 프레임을 pause가 아닌 것처럼 실행한다.
- scale은 [0, 1000] 범위의 유한한 값이다. 0은 게임 시간을 멈추지만 pause 상태가 아니다(단일 스텝 요청 거부, `TickWhenPaused` 미실행). 음수·NaN은 `InvalidArgument`다. scale과 pause는 별도 상태라 pause 해제 시 이전 scale이 그대로 적용된다.
- 고정 스텝은 [10µs, 1s], 프레임당 고정 스텝 상한은 [1, 1024], 프레임 delta 상한은 (0, 60s]다. 고정 시간은 스텝 길이가 바뀐 시점을 기준점으로 누적한다. 극단값에서도 보간 비율과 잔여 누적을 [0, 1)·[0, step)으로 고정한다.
- Engine은 실제 시간과 프레임 번호를, World는 자기 `GameClock`을 가진다. World별 pause·scale이 독립이다.
- WorldSettings 시간 범위(WT5d — [WorldSettings](../WorldSettings/03-Fields.ko.md) 3.4.5절): 게임 코드의 배율 설정은 `World::SetTimeDilation`(유효 `min/maxGlobalTimeDilation`으로 자름 — UE `SetTimeDilation`, 스크립트는 Sparks 내장 `Time.SetDilation` 요청 WTR6)이고 `GameClock::SetTimeScale`은 낮은 층이다. 게임 delta는 `GameClock::SetGameFrameTimeRange`(World가 프레임마다 유효 `min/maxUndilatedFrameTime`으로 정함 — UE `FixupDeltaSeconds`, 기본 범위 [0, +∞)는 자르지 않음, min은 60초 이하, 자르기는 UE 5.8 `FMath::Clamp` — min > max면 늘 min, 렌더 view delta도 `ClampGameFrameSeconds`로 자른 값)로 자른 뒤 배율을 곱한다. 0 delta도 min으로 올라간다. unscaled delta와 단일 스텝 delta는 자르지 않는다.

### 5.1 게임 pause, 디버그 pause, 네트워크 pause

pause는 세 상태다. 게임이 스스로 거는 **게임 pause**(`SetPaused`)와, 에디터 Tryout의 Pause·Resume·한 프레임 진행이 거는 **디버그 pause**(`SetDebugPaused`), 접속한 서버가 멈춰 있는 **네트워크 pause**(`GameClock::SetNetPaused`, 게임 네트워킹 9.18절)다. 셋은 서로의 값을 바꾸지 않는다. 그래서 게임이 pause한 World에 에디터가 Pause 뒤 Resume을 해도 게임 pause는 남는다.

| API(`GameClock`·`World` 같은 이름) | 뜻 |
|---|---|
| `SetPaused(bool)` · `IsGamePaused()` | 게임 pause. 게임 코드·스크립트가 쓴다(UE `UGameplayStatics::SetGamePaused` 대응) |
| `SetDebugPaused(bool)` · `IsDebugPaused()` | 디버그 pause. 에디터·디버거만 쓴다(UE `UWorld::bDebugPauseExecution` 대응) |
| `GameClock`에만: `SetNetPaused(bool)` · `IsNetPaused()` | 네트워크 pause. 네트워크 클라이언트가 서버의 멈춤을 따라갈 때만 쓴다 |
| `IsPaused()` | 실제로 멈췄는가 = 셋 중 하나라도 켜져 있다. 게임 delta 0, `TickWhenPaused`만 실행, 오디오·line batch 등 기존 소비자는 모두 이 값을 본다 |

- 단일 스텝(`RequestSingleStep`)은 `IsPaused()`일 때 받는다(하나라도 켜져 있으면). 그 프레임은 **pause를 모두 무시**하고 pause가 아닌 것처럼 실행한다. 스텝이 pause 상태를 바꾸지 않으므로 다음 프레임은 다시 멈춘다.
- 하나를 풀어도 다른 것이 남아 `IsPaused()`가 참이면 대기 중인 단일 스텝 요청은 남는다. 풀어서 `IsPaused()`가 거짓이 될 때만 요청을 버린다(지금 규칙 "pause를 풀면 버린다"의 일반화).
- 이름 `SetPaused`는 바꾸지 않는다. 지금까지 쓰던 자리(게임 코드·시험)는 모두 게임 pause 뜻이었다. `IsPaused`는 전처럼 실제 정지 여부다 — 디버그 pause가 없으면 지금과 같다.
- 이름 주의: UE `UGameplayStatics::IsGamePaused`(`Kismet/GameplayStatics.cpp:579–583`)는 `World->IsPaused()`, 곧 디버그 pause까지 포함한 실제 정지를 돌려준다. Rocks `IsGamePaused`는 게임 pause만 본다. 스크립트에 UE식 "IsGamePaused"를 내줄 때는 `IsPaused`에 잇는다.
- World는 `IsFramePaused()`(= `IsPaused() && !LastStep().singleStep`)를 둔다. Tick 프레임(`TickFrame::paused`)·외부 수명 hook·Subsystem(line batch 수명 등)이 같은 판정을 쓰므로 단일 스텝 프레임은 어디서나 pause가 아니다.
- Tryout(`TryoutSession::SetPaused`)은 디버그 pause를 건다. pause 중 RunFrame 전에 디버그 pause가 빠진 World(그 뒤 열린 World)를 찾을 때도 `IsDebugPaused`로 본다 — `IsPaused`로 보면 게임 pause만 걸린 World에 디버그 pause가 걸리지 않아, 게임이 pause를 풀면 에디터 Pause 중에도 돈다.

UE 5.8 대조(로컬 클론 `release` f45729c0b):

- `UWorld::IsPaused`(`Engine/Private/LevelTick.cpp:443–451`)는 pauser PlayerState(게임 pause) **또는** `IsPlayInEditor() && bDebugPauseExecution`이다(그 밖의 조건 — 클라이언트 비동기 로드 대기·맵 전환 대기 — 은 여기서 다루지 않는다). 두 상태를 따로 두고 실제 정지는 OR로 보는 구조가 같다.
- PIE Pause·Resume은 `SetPIEWorldsPaused`(`UnrealEd/Private/PlayLevel.cpp:1065–1067`)가 `bDebugPauseExecution`만 바꾼다. 게임 pause는 건드리지 않는다.
- 한 프레임 진행은 `bDebugFrameStepExecution = true`와 디버그 모드 나가기(`Kismet2/DebuggerCommands.cpp:1741`)다. `LevelTick.cpp:1956–1961`에서 그 tick이 끝나면 `bDebugPauseExecution`을 다시 켠다.
- **차이:** UE의 한 프레임 진행은 디버그 pause만 비키므로, 게임 pause가 걸린 World는 그 프레임에도 멈춰 있다. Rocks는 단일 스텝이 두 pause를 모두 무시한다. 에디터 "한 프레임 진행"이 게임 pause 여부와 상관없이 늘 한 프레임을 보여 주게 하려는 것이고, Strata 요청([Strata 35장](../RocksStrata/35-Tryout.ko.md) 주의 ST10c)대로다. 게임 pause 화면을 한 프레임씩 보는 일이 필요하면 이 차이가 그 수단이다.

시험(`GameClockTests`·`WorldTests`):

- 각 pause만 켠 경우, 둘 다 켠 경우의 `IsPaused`·`IsGamePaused`·`IsDebugPaused`와 게임 delta 0.
- 둘 다 켠 뒤 디버그만 풀면 계속 멈춘다(게임 delta 0). 게임만 풀어도 마찬가지다.
- 게임 pause만 켠 상태와 디버그 pause만 켠 상태 각각에서 단일 스텝을 받는다. 둘 다 켠 상태에서는 한 프레임만 흐르고 다음 프레임은 다시 멈춘다.
- 대기 중 단일 스텝: 다른 pause가 남은 채 한쪽을 풀면 요청이 남는다. 마지막 pause를 풀면 버려진다(다시 pause해도 그 요청으로 흐르지 않는다).
- pause가 없으면 단일 스텝 요청은 `InvalidArgument`다(지금과 같음).
- World: `SetDebugPaused` 중 `TickWhenPaused` 등록만 unscaled delta로 돌고 일반 Tick은 멈춘다. 게임 pause 위에 디버그 pause를 걸었다 풀면 일반 Tick은 계속 멈춘다. 단일 스텝 프레임은 두 pause가 모두 켜져 있어도 일반 Tick이 돈다(`TickFrame::paused` 거짓).
- scale 0 위에 디버그 pause를 걸면 단일 스텝을 받고 요청 delta로 흐른다.
- line batch(`LineBatcherTests`): pause 중 persistent 선 수명은 줄지 않고, 단일 스텝 프레임에는 준다.
- Tryout(`TryoutSessionTests` `TryoutSession_EditorResumeKeepsGamePause`): 게임 pause가 에디터 Pause → Resume 뒤에도 남는다. 디버그 pause가 빠진 World에 Step이 다시 건다(게임 pause가 있어도). 한 프레임 진행은 게임 pause 위에서도 흐른다.
