## 35. Tryout(ST10 상세 설계)

[목차](README.ko.md)

ST10(09장)의 기준이다. 편집 World를 복제해 에디터 안에서 게임을 돌리는 Tryout(UE Play In Editor — 전체 계획 22.6절, 이름은 같은 문서 1.15절)을 Strata에 단다. 상태: 개정 16(2026-12-16 — 디버그 pause 분리 반영). 개정 15(2026-12-15 — ES4b 리뷰: 문맥 lane 묶음). 개정 14(2026-12-15 — ES4b 맞춤: Tryout 설정 문맥과 EngineAssets). 개정 13(2026-12-15 — Build가 모든 실패를 기록, 셸 기록 뺌). 개정 12(2026-12-15 — SP-AS5 설계 확정에 맞춤: AssetManager는 Engine마다, 원천 하나 공유). 개정 11(2026-12-15 — ST10f 게임 시작 설명 연결). 개정 10(2026-12-12 — 설계와 교차 검증 반영, ST10b1·ST10b2·ST10b3·ST10c 끝).

### 35.1 확인한 사실

UE 5.8(`Editor/UnrealEd/Private/PlayLevel.cpp`):

- 시작과 끝은 프레임 안 정해진 자리에서 한다. `RequestPlaySession`(985행)은 요청을 담기만 하고, 다음 편집기 Tick 앞부분의 `StartQueuedPlaySessionRequest`(1099행, 부르는 곳 `EditorEngine.cpp:2064`)가 `StartPlayInEditorSession`(2575행)을 부른다. 끝은 `RequestEndPlayMap`(1400행)이 표시만 하고, 다음 Tick에서 play World가 tick한 뒤 `bEndPlayMapThisFrame`이면 `EndPlayMap`(224행)을 부른다(`EditorEngine.cpp:2504-2507`).
- 시작 순서: `PreBeginPIE`(2584행) → 열린 transaction 취소(2612행) → 허가(`IPIEAuthorizer`)·에셋 등록부 완료 대기(`IAssetRegistry::WaitForCompletion`) → 대기 중인 로드 끝내기(2634행) → `BeginPIE`(2644행) → 편집 World 소리 끄기·viewport 실시간 갱신 멈춤(2700행 뒤 주석) → 인스턴스마다 `CreateInnerProcessPIEGameInstance`(2995행).
- 복제: `CreatePIEWorldByDuplication`(2313행)이 편집 World를 메모리에서 복제한다(`UWorld::GetDuplicatedWorldForPIE` — `StaticDuplicateObject`). 패키지 이름에 `UEDPIE_<n>_` 접두를 붙인다(`Runtime/Engine/Private/World.cpp:4422` `ConvertToPIEPackageName`). World 초기화는 `UGameInstance::InitializeForPlayInEditor`(`Runtime/Engine/Private/GameInstance.cpp:368`)가 부르는 `PostCreatePIEWorld`(PlayLevel.cpp 2404–2429행 — `InitWorld`와 편집 World에도 있는 Actor 표시)이고, BeginPlay는 그 뒤 GameInstance 시작 단계가 한다. 에셋은 편집기가 연 UObject를 그대로 쓴다(쿠킹 없음).
- 편집 World는 그대로 남고, PIE 동안에도 편집할 수 있다.
- 끝 순서: `PrePIEEnded` → 선택 해제(PlayLevel.cpp 296–299행) → `EndPIE`·`OnPIEEnded` → World마다 `TeardownPlaySession`(721행) → GC. PIE에서 바뀐 값은 버린다. Simulate의 Keep Simulation Changes만 명시 반영이다.
- Pause와 한 프레임 진행: `UWorld::bDebugPauseExecution`(`World.h:1356`)·`bDebugFrameStepExecution`(1366). PIE World 모두에 같이 건다(PlayLevel.cpp:1065).
- 명령(`Kismet2/DebuggerCommands.cpp` 345–364행 `FPlayWorldCommands`): `RepeatLastPlay`("Play", Alt+P), `StopPlaySession`(Esc), `TogglePlayPauseOfPlaySession`(Pause 키), `PausePlaySession`·`ResumePlaySession`(키 없음), `SingleFrameAdvance`("Skip", 키 없음).
- 여러 인스턴스: `PlayNumberOfClients`만큼 GameInstance·World를 만든다. 인스턴스마다 World 이름이 다르다(`PIEInstance`). Simulate(SIE)는 한 개·Standalone이다.

Rocks:

- `Engine`(`Engine/Engine.h`)은 자기 TypeRegistry·엔진 Registry·EngineSubsystem·World를 소유한다. 같은 모듈 로더를 쓰는 Engine을 한 프로세스에 여럿 둘 수 있다(`EngineConfig::modules` 설명). `RunFrame`이 한 프레임이고 게임 스레드 전용이다.
- `GameInstance::OpenWorld(MapDesc)`가 World를 만들어 `populate` → BeginPlay한다. `MapDesc::kind`에 `WorldKind::Tryout`이 있다. Physics·ScriptWorld·Navigation·Gameplay가 Tryout을 Game처럼 다룬다. ScriptWorld는 Tryout World 종료 사유를 `TryoutEnded`로 낸다.
- 게임이 쓰는 `GameInstanceConfig`(Director 타입·Subsystem 목록)를 만드는 곳은 Sandbox 호스트뿐이다(`Programs/Sandbox/Private/SandboxGame.cpp`). 게임 모듈이 그 설명을 내는 공용 길은 없다.
- 게임 pause `World::SetPaused`와 디버그 pause `World::SetDebugPaused`가 따로 있고(런타임 506e80f72 — EngineRuntime 5.1절), `IsPaused`는 둘 중 하나라도 켜졌으면 참이다. `Clock().RequestSingleStep()`은 어느 pause든 그 한 프레임을 돌린다(UE는 디버그 pause만 비킨다 — Rocks는 게임 pause 위에서도 한 프레임이 흐른다).
- Strata에는 Engine이 없다. `EditorLevelSession`이 셸 타입 Registry(`ShellAssets::Types()`)로 편집 World(WorldKind::Editor)를 홀로 만든다(24장 STD60).
- 레벨 패키지 6장: Tryout 복제는 "Tryout World의 허가 → `AdoptLevel`" 경로다. EditorOnly 빼기(`StripEditorOnlyLevelObjects`)는 버릴 임시 Registry의 사본에만 쓴다(Tryout World는 EditorOnly Component를 거부한다). 쿠커가 같은 변환을 한다(`LevelAssetsEditor/Private/LevelCook.cpp` — 편집 본문을 임시 Registry로 읽어 Strip → Cooked 인코딩).
- World 편집 기반 WE-D4: Tryout 복제는 Entity Guid를 유지한다(원본 대응표·Apply Simulation Changes가 쓴다).
- 에셋: World 컴포넌트의 에셋 참조는 `ComponentAssetLoader`가 `AssetManager`로 푼다(엔진 런타임 33장). `AssetManager`는 쿠킹 매니페스트 전용이고, 에디터 패키지는 `EditorPackageSet`의 별도 Registry에 있다(에셋 시스템 6.1절). 지금 Strata 안의 World는 메시·사운드 같은 에셋을 읽을 길이 없다.
- 런타임 `LevelLoader`는 쿠킹 레벨 패키지만 읽는다(`LevelAssets/LevelLoader.h`).
- 입력: 전체 계획 22.6절의 세션별 소비 scope(`InputConsumerScope`)는 아직 없다.

### 35.2 UE 대응

| UE | Rocks | 단계 |
|---|---|---|
| `RequestPlaySession` → 다음 Tick 시작 | `ShellTryout::RequestPlay` → 셸 프레임 맨 앞에서 시작 | ST10b3 |
| `CreatePIEWorldByDuplication` | 레벨 복제: 편집 레벨 → 메모리 본문 → Strip → Tryout World 편입 | ST10b1 |
| PIE GameInstance(같은 UEngine 안 World 문맥) | Tryout 세션 하나 = Engine 하나 + GameInstance 하나 | ST10b2 |
| `EndPlayMap`·`TeardownPlaySession` | `TryoutSession::Stop`(다음 셸 프레임에 Engine Shutdown) | ST10b2 |
| `FPlayWorldCommands`(Play Alt+P·Stop Esc·Toggle Play/Pause Pause 키·Skip) | 명령 셋 `Strata.PlayWorld` 같은 이름·키, 주 툴바 Play·Stop | ST10b3·ST10c |
| `bDebugPauseExecution`·`bDebugFrameStepExecution` | `World::SetDebugPaused`·`Clock().RequestSingleStep()` | ST10c |
| 여러 클라이언트·dedicated server | 세션 여럿(Engine 여럿) | ST10d |
| Keep Simulation Changes | Apply Simulation Changes(명시 transaction — 22.6절) | ST10d |
| PIE viewport | ST9b viewport가 Tryout World를 그림 | ST9b 뒤 |

### 35.3 결정

| ID | 결정 | 이유 |
|---|---|---|
| STD175 | **Tryout 세션 하나는 Engine 하나다.** 세션이 Engine·`GameInstanceClient`를 소유하고 Stop은 Engine Shutdown이다 | 22.6절 세션 격리(clock·RNG·physics·audio·task·GC root — PI03)와 1,000회 Play/Stop 뒤 남은 것 0(PI06)을 Engine 종료 순서 하나로 지킨다. UE는 한 UEngine 안 World 문맥이지만 Rocks Engine은 한 프로세스에 여럿 둘 수 있다. 세션마다 타입 등록 비용이 든다 — ST10b2에서 잰다. **엔진 묶음은 셸이 하나 쥔다:** 첫 Play 때 셸이 `ModuleLoader::StartEngineGroup`을 부르고 셸 종료 때 `ShutdownEngineGroup`한다. 그래서 Stop마다 마지막 Engine이 되어 World·Engine 단계 모듈이 내려갔다 올라가는 일이 없다(Engine Shutdown은 묶음 참조만 놓는다 — `Engine.h:233`) |
| STD176 | **복제는 메모리 본문 왕복이다.** 편집 레벨 → 편집 구성 본문(메모리) → Tryout Engine 타입으로 임시 Registry에 읽음 → `StripEditorOnlyLevelObjects` → Cooked 구성 본문 → Tryout World 허가 → `AdoptLevel`. Entity Guid는 유지한다(WE-D4) | UE `StaticDuplicateObject`의 메모리 복제와 같은 결과다. 쿠커와 같은 변환이라 Tryout이 쿠킹 게임과 같은 레벨을 본다. 편집 World에서 읽으므로 저장하지 않은 레벨 편집도 들어간다. 편집 World와 Tryout World는 타입 Registry가 다르므로(Engine마다 자기 Registry) 객체 대응은 handle이 아니라 Guid다. **본문은 TypeId·포인터가 아니라 안정 ID(타입·필드 — `ids add`)로만 잇는다.** 두 Registry의 모듈 집합은 같아야 한다(셸이 ST7로 적재한 게임·플러그인 모듈이 Tryout Engine에도 적재되어 타입 등록기가 같은 모듈 타입을 등록한다). 한쪽에만 있는 타입은 본문 해석의 미등록 타입 오류(NotFound)로 시작 실패다 |
| STD177 | **에셋은 Tryout Engine이 제 `AssetManager`로 셸의 에디터 에셋 원천에서 읽는다**(SP-AS5 — AssetSystem 22장 개정 4, 267f5e20e). `AssetManager`는 Engine마다 따로다(Engine마다 TypeRegistry·NamePool이 달라 에셋 Registry를 나누면 Name 비교가 틀린다). 셸이 공유하는 것은 원천(`EditorAssetSource` — 준비자·쿠킹 캐시) 하나다: 요청한 에셋의 Hard 폐포를 프로세스 안에서 쿠킹해 `<Saved>/EditorCooked/<프로파일>`에 쓰고 기존 로더가 읽는다(쿠킹 게임과 같은 byte — 텍스처 mip·메시 버퍼 포함). 서비스(`EditorAssetSourceService`)가 있으면 Tryout `EngineAssets`가 원천 모드로 만든다(빠지기는 CVar `asset.editor_source=false`). 셸: 에셋 DB 잠금 안에서 원천을 만들어 서비스로 올리고, 셸 프레임마다(Engine 프레임 밖) `EditorAssetSource::Tick()` 한 번(첫 쿠킹이 여기서 — Game 스레드 동기, 스레드로 옮기기는 AS5f), 원천은 모든 `AssetManager`가 끝난 뒤 파괴한다(어기면 Fatal) | UE PIE는 편집기 UObject를 그대로 쓴다. Rocks는 Engine마다 객체 세계가 따로라 쿠킹 byte를 각자 읽는다(쿠킹은 한 번, 에셋 메모리는 Engine마다 한 벌). 저장하지 않은 에셋 편집은 보이지 않는다(35.6절) |
| STD178 | **게임 시작 설명은 프로젝트 설정과 게임 모듈 등록에서 온다**(새 선행 SP-GM1 — 런타임 세션). 게임 실행 파일과 Tryout이 같은 설명으로 `GameInstanceConfig`를 만든다 | UE는 GameInstance 클래스·기본 GameMode·기본 맵을 프로젝트 설정(`UGameMapsSettings`)에서 읽어 게임과 PIE가 같이 쓴다. 지금은 Sandbox만 손으로 만든다 |
| STD179 | **시작·끝은 셸 프레임 경계에서 한다.** 요청은 표시만 하고 다음 셸 Tick 맨 앞(창 집합 Step 전)에서 실행한다 — 시작은 UE와 같고, 끝은 UE가 play World tick 뒤 같은 Tick에서 하는 것과 달리 다음 프레임 앞이다(Tryout Engine의 마지막 `RunFrame`이 이미 끝난 자리라 순서가 같다). 시작 전에 편집 문서의 열린 transaction·끌기를 취소한다. 저장을 묻지 않는다. Tryout 중에도 편집 World를 편집할 수 있다 | UE와 같다(`RequestPlaySession`·`RequestEndPlayMap`이 다음 Tick으로 미룬다). 프레임 중간에 Engine을 만들거나 부수지 않는다 |
| STD180 | **Tryout Engine 프레임은 셸이 돌린다.** 셸 프레임마다 세션 Engine마다 `RunFrame` 한 번이다(창 집합 Step 앞 — UE도 play World tick은 편집기 Tick 안이다). 계약: (1) Engine hook은 Strata 구현이다(`PumpEvents` 무동작 — OS 이벤트는 셸이 펌프). (2) 설정 문맥은 Tryout 전용이다 — 셸(`ShellTryout`)이 시작 때 프로젝트 설정 층으로 따로 만들어 세션이 끝날 때까지 쥐고 세션은 빌린다(`RunFrame` 2단계 sync가 셸 설정을 프레임 중간에 바꾸지 않는다). (3) 로그·Trace 프레임 번호는 셸 것이다 — 세션의 Engine 호출(`Initialize`·`RunFrame`·`Shutdown`)은 로그 문맥 "Session=Tryout<n>" 안에서 돈다(ST10b2). 셸 프레임 갱신이 맨 앞에서 셸 프레임 번호를 `Log::SetFrame`으로 알리고, Tryout Engine은 `EngineConfig::publishProcessState = false`로 돌아 덮어쓰지 않는다(35.13절 7). (4) `IsInFrame` 동안 셸 콜백은 Tryout Engine API를 부르지 않는다(Busy) — 셸은 `RunFrame` 밖에서만 세션을 바꾼다. (5) 셸은 `RunFrame` 안에서 다시 불리지 않는다 — `ShellTryout::Tick` 재진입(Tryout 프레임 안에서 중첩 셸 `Step`이 프레임 갱신을 다시 부름 — 모달 펌프는 진행 창 갱신만 부르므로 해당하지 않는다)은 중첩 구간마다 Error 한 번 뒤 건너뛴다(35.13절 9). 시간은 실제 시간이고, 시험·self-test는 `fixedFrameDeltaSeconds`를 준다 | UE PIE World는 편집기 Tick 안에서 돈다. Rocks Engine::Run 루프는 쓰지 않는다 |
| STD181 | **ST10b–ST10c는 화면 없이 돈다.** viewport(ST9b)와 입력 scope 전에는 Tryout World를 그리지 않고 입력도 주지 않는다. 보이는 것은 툴바 상태·Output Log·상태 표시줄의 세션 표시다 | 선행(SP-RN1·입력 scope)과 상관없이 복제·세션 수명·Pause를 먼저 굳힌다. 화면이 생기면 같은 세션을 viewport가 그린다 |

### 35.4 구조

- 레벨 복제(SP-WD3, 이 세션):
  - Developer `LevelAssetsEditor` 공개 `LevelAssetsEditor/TryoutLevelCopy.h`: `EncodeLevelForTryout(allocator, edit, level, TryoutLevelBody&)`(편집 구성 본문, 메모리)와 `AdoptTryoutLevel(allocator, tryout, const TryoutLevelBody&, diagnostic) → Result<TryoutLevelAdoption>`(임시 Registry 읽기 → Strip → Cooked 본문 → 편입). `OpenLevel`·`LevelCook`과 같은 모듈이다. 앞에 프리팹 세션의 `SyncLevelsForTryout`(배치 기록·안전 지점)을 부른다.
  - 편입은 런타임 `LevelAssets`의 공개 함수 `BeginLevelBody`·`ValidateWorldBody`·`AdoptLevelBody(cookedLoad)`를 그대로 쓴다(LevelLoader와 같은 길 — 나눌 것이 없었다).
- 세션(EditorBackend `Tryout/` — 04장이 `PlayLevel.cpp`를 EditorBackend에 대응시켰다):
  - `TryoutSession`: Engine·`GameInstanceClient` 소유, 상태 `Idle → Running → (Stopping) → Stopped`, 시작 실패는 `Failed`(pause는 상태가 아니라 `IsPaused`), `SessionId`, 시작 결과(편입한 Actor 수·빠진 EditorOnly 수). `Start(TryoutStartArgs&&, TryoutLevelBody&&)`·`RequestStop()`·`Step()`(셸 프레임 — RunFrame 또는 종료 진행)·`SetPaused`·`RequestSingleStep`.
  - `TryoutStartArgs`: 게임 시작 설명(`GameInstanceConfig` — SP-GM1 전에는 호출자가 만든다), 모듈 로더, 설정 문맥, 로더 밖 모듈 등록 함수·EngineSubsystem 목록(선택), 고정 delta(선택), GC worker 수, SessionId, 맵 이름. 레벨 본문은 `Start`의 둘째 인자다.
- 셸(EditorFramework private `Shell/ShellTryout`): 요청 표시와 프레임 실행, 명령 셋 `Strata.PlayWorld`(Play Alt+P, Stop Esc, Pause/Resume Pause 키, Single Frame Advance — UE `FPlayWorldCommands` 이름·키), 주 툴바 Play·Stop 단추, 실패 알림(Show Log), 상태 표시줄 세션 표시.

### 35.5 세부

1. **Play 조건.** 열린 레벨이 있고 세션·시작 요청이 없을 때만 켠다. 아니면 꺼짐이고 툴팁은 명령의 고정 설명이다 — 꺼진 이유 툴팁("Open a level to play", "A Tryout session is already running")은 후속(명령 목록에 동적 툴팁이 생길 때). 그 전에는 무시된 Play가 이유를 Info 로그로 남긴다(레벨 없음·이미 요청됨·앞 세션이 아직 끝나는 중·세션이 돎). 읽기 전용 레벨도 된다(저장하지 않으므로).
2. **시작 순서(ST10b3 — 셸 프레임 맨 앞, 35.13절 3).** 열린 transaction·끌기 취소 → (에셋 색인은 셸 에셋 Tick이 같은 프레임 앞에서 동기로 끝내므로 기다릴 것이 없다 — UE `WaitForCompletion` 대응, 비동기 색인이 생기면 여기서 미룬다) → `SyncLevelsForTryout`(편집 World 정착) → `EncodeLevelForTryout` → `TryoutSession::Start`: Engine 초기화(같은 모듈 로더, 프로젝트 설정 문맥, 게임 시작 설명의 Subsystem 목록, `GameInstanceClient`) → `OpenWorld(MapDesc{name = 레벨 이름, kind = Tryout, populate = AdoptTryoutLevel})` → Running. 어느 단계든 실패하면 만든 것을 거꾸로 정리하고(Engine Shutdown) Error 로그 한 번 + 실패 알림이다. 편집 World는 바뀌지 않는다.
3. **프레임.** Running·Paused면 셸 프레임마다 `RunFrame` 한 번이다. `RunFrame`이 오류를 돌려주면 세션은 계속 돈다(World Tick 오류는 Engine이 스스로 기록한다 — `Engine.h` 로그 규칙 "World Tick 실패(연속 실패는 첫 번째와 요약 한 번)"). 셸은 다시 기록하지 않는다. 연속 실패로 세션을 자동으로 끝내지 않는다(UE PIE도 끝내지 않는다 — 사람이 Stop한다).
4. **Stop.** `RequestStop`은 표시만 하고 다음 셸 프레임에 Engine `Shutdown`이다(World EndPlay 사유 Quit, ScriptWorld 종료 사유 `TryoutEnded`). Shutdown이 Busy(외부 Borrow)면 Warning 한 번 뒤 다음 프레임에 다시 한다(Engine 계약). 끝나면 세션을 부수고 툴바를 되돌린다.
5. **Pause·한 프레임(ST10c).** Pause는 세션 Engine의 모든 World에 `SetDebugPaused(true)`이고(게임 스스로의 pause는 건드리지 않는다 — 에디터 Resume 뒤에도 남는다) `RunFrame`은 계속 돈다(UI·IO 완료·정리는 계속 — 22.6절). Single Frame Advance는 `RequestSingleStep` 뒤 다음 `RunFrame` 하나가 정확히 한 tick을 돈다.
6. **Tryout 중 셸 동작.** 레벨 닫기·다른 레벨 열기·프로젝트 바꾸기는 세션을 끝낸다(묻지 않는다 — UE도 맵이 바뀌면 PIE를 끝낸다): 레벨이 바뀐 뒤 다음 셸 프레임 Tick이 끝낸다(편입한 본문은 편집 World를 가리키지 않아 그동안 안전하다 — 35.13절 4). 나가기는 셸 소멸이 그 자리에서 끝낸다. Outliner·Inspector는 편집 World만 본다(Tryout World 보기는 ST10d).
7. **에셋 원천(ES4b — 39장 STD218).** 셸 에셋 원천(`ShellAssetSource`, ES4a)이 실행 중이고 Tryout 설정 문맥이 있으면 셸이 Tryout 시작 인자 `subsystems`에 `EngineAssets`를 넣고, Tryout Engine은 원천 모드로 에셋을 읽는다. 게임 기능은 에셋으로 켜지므로 `GameFeatureSubsystem`도 함께 넣는다(ModularGameplay 6.7절). 세션 Engine에 `EngineAssets`가 없거나 원천 모드가 아니면 시작 때 Warning 한 줄("Tryout session <n> has no editor asset source; asset references stay unloaded")을 남기고 돈다(프로젝트 없음·원천 시작 실패·boot 칸 없음). 에셋 참조 컴포넌트가 시작 준비 hook에서 막히는지는 에셋 참조 레벨 시험과 함께 정하고 이 절에 적는다(ST10b2 시험 레벨에는 에셋 참조가 없다).

### 35.6 한계·UE와 다른 점

- 세션 = Engine 하나다(UE는 한 엔진 안 World 문맥). 세션마다 타입 등록 비용이 든다.
- 저장하지 않은 에셋 편집은 Tryout에 보이지 않는다(SP-AS5 원천은 디스크 상태 — UE는 메모리 UObject라 보인다). 후속으로 에셋 원천이 열린 `EditorPackageSet`의 메모리 상태를 읽게 넓힌다. 상주 중인 에셋은 저장해도 Discard 뒤 다음 요청부터 바뀐다(그 사이 Warning 한 번). 머티리얼 셰이더는 원천이 주지 않는다(SP-AS6 — 그 전에는 렌더러가 머티리얼마다 엔진 기본 머티리얼로 그린다, Renderer RS0b).
- Tryout World 화면·입력은 ST9b(SP-RN1)·입력 scope 뒤다.
- 스트리밍 하위 레벨은 없다(24장과 같다).
- 레벨 navigation 데이터는 복제하지 않는다(편입 옵션 `navigationData`가 비어 있다 — Tryout World는 navmesh 없이 시작한다). 편집 World에 navigation 데이터가 붙는 길이 생기면 ST10b2에서 함께 넘긴다.
- 동시 세션 수는 모듈 로더의 타입 등록기 상한(`ModuleLoader::MaxTypeRegistrars` = 4)에서 다른 사용자가 쥔 수를 뺀 만큼이다(ST10d에서 넘으면 Play가 이유와 함께 비활성).
- Engine마다 GC 표식 scheduler를 따로 만든다. 편집기 작업자와 CPU를 나눠 쓰므로 Tryout Engine은 `TryoutDefaultGcWorkers` = 2로 시작한다(ST10b2). 큰 레벨에서 표식 시간을 재는 것은 Actor 1,000개 시작 측정과 같이 ST10b3 self-test에서 한다.
- 쿠커와 달리 본문 다시 쓰기에 모르는 타입 건너뛰기(LevelLoader LP9 `skipUnknownTypes`)가 없다 — 편집기와 Tryout Engine은 같은 모듈 집합이라(STD176) 모르는 타입은 계약 위반 NotFound다.
- 다른 레벨을 가리키는 Entity 참조 표(`entityLevels`)를 만들지 않는다 — 스트리밍 하위 레벨이 없어 Tryout World의 레벨은 하나다.
- 본문 다시 쓰기 위반 로그는 쿠커와 같은 점검 지점 이름(`LevelCheckPoint::Cook`)으로 나온다(같은 검사다 — 용도는 같은 줄의 "tryout"으로 구분).
- 본문 다시 쓰기는 호출자의 접근 scope와 상관없이 임시 Registry 문맥의 `ObjectAccessScope`를 열고 한다(ST10b2 — Tryout World populate 동안에는 Engine Registry의 scope가 열려 있어 그대로면 WrongContext였다).
- World 문맥 번호는 프로세스 전체에서 센다(런타임 badfd7315 — EngineRuntime 6장 끝 "한 프로세스의 Engine 여럿"). 세션 둘의 World ContextId가 겹치지 않으므로 세션 사이 Borrow 격리(PI03)는 `ObjectAccessScope` 문맥 비교로 지켜진다. Engine Registry 문맥은 세션이 정한다(`{TryoutEngineContextTag, SessionId}`). 전에 적었던 겹침 위험은 해소됐다.
- Tryout 묶음 아래에서 도는 셸 코드는 Tryout 설정 snapshot을 읽는다(ES4b): Tryout `RunFrame` 3-1이 프로세스 공용 `PendingWorkRegistry`의 셸 쪽 완료 작업을 적용하는 경우와 중첩 셸 펌프(STD180 5). 두 문맥은 같은 파일·명령줄로 서므로 값은 대개 같지만 셸 실행 중 변경(Console 층)은 보이지 않고, 그 안의 묶인 `CVar::Set`은 Tryout 문맥으로 간다. 셸 작업을 셸 묶음으로 돌리는 것은 ST10d(세션 여럿)에서 PendingWork 소유 나누기와 함께 본다.
- 게임의 `Engine::RequestExit`는 세션 끝내기 요청이다(UE PIE quit → `RequestEndPlayMap`).
- PendingWork 등록소는 엔진 묶음이 소유한다(런타임 badfd7315 — Engine 모듈 Startup이 만들어 호스트 서비스로 올림, 진행 보고 8장 개정 8). 등록소 Shutdown은 묶음의 마지막 사용자 Engine만 하므로 셸이 묶음을 쥐는 동안 Tryout Stop이 셰이더 일을 취소하지 않는다. Engine이 없는 동안 결과 적용은 셸 몫이다: 세션이 없는 셸 프레임마다 `ShellTryout` Tick이 `ApplyCompleted`(프레임 예산 `PendingWorkFrameBudgetNanoseconds`)를 부른다(세션이 있으면 Tryout Engine 프레임이 부른다 — 두 번 불려도 된다). 전에 적었던 소유 위험은 해소됐다.

### 35.7 선행

| ID | 무엇 | 담당 | 쓰는 단계 |
|---|---|---|---|
| SP-WD3 | 편집 World 복제(35.4절 레벨 복제)와 세션 격리 | 이 세션(레벨 패키지 6장 World 몫과 같이) | ST10b1·ST10b2 |
| SP-GM1 | 게임 시작 설명: 프로젝트 설정의 Director·GameInstance 타입·기본 맵과 게임 모듈의 Subsystem 목록에서 `GameInstanceConfig`를 만드는 공용 함수 | 런타임 세션 | ST10b2 |
| SP-AS5 | 에디터 에셋 원천 `EditorAssetSource`(프로세스 안 cook-on-the-fly — 셸 하나, `AssetManager`는 Engine마다 — STD177, AssetSystem 22장 개정 4) | 런타임 세션(AS5a–AS5f) | ST10b2 에셋 |
| SP-AS6 | 개발 머티리얼 셰이더 공급(원천이 머티리얼 셰이더를 주지 않음) | 머티리얼 세션 | Tryout·viewport 머티리얼 |
| SP-IN1 | 세션별 입력 소비 scope. 세션마다 `input::InputState`를 하나 두어 해결한다(53.1절 — 새 형식 없음) | Strata | ST10e2 |
| SP-RN1 | 장면을 render target에 그리는 경로 | 렌더 세션 | Tryout 화면(ST9b 뒤) |
| SP-RN5 | 렌더 캐시를 `SessionId`/`WorldEpoch` 영역으로 나눔(전체 계획 22.6절 PI03·PI05 — `TryoutSession`의 SessionId가 그 값) | 렌더 세션 | ST10d |

### 35.8 시험

- EditorTests ST10b1(PI01): 복제 뒤 편집 World revision·dirty·Actor 수 그대로, Tryout World Actor의 Entity Guid가 원본과 같음, EditorOnly Actor·Component가 빠지고 수가 결과에 남음, 저장하지 않은 편집이 들어감, 다른 모듈 타입(시험 모듈) Component가 든 레벨이 옮겨짐, 한쪽 Registry에만 있는 타입은 NotFound로 실패, 실패 주입(본문 손상 CorruptData·할당 실패) 뒤 Tryout World에 남은 것 없음.
- EditorTests ST10b2(PI06): 작은 레벨로 Play/Stop 1,000회 뒤 살아 있는 Engine 0·세션 0, 마지막 Stop 뒤 할당 수가 시작 전과 같음, 엔진 묶음 사용자 수가 셸 몫 1로 돌아옴. 시작 단계별 실패 주입(Engine 초기화·`OpenWorld`·`AdoptTryoutLevel`·없는 Director 타입) 뒤 정리. Shutdown Busy(외부 Borrow) 뒤 다음 Step에서 끝남. 세션 중 편집 World 편집이 Tryout World를 바꾸지 않고 그 반대도 같음. 시작 시간 측정(빈 레벨·Actor 1,000개 레벨 — 타입 등록과 복제 구간을 따로, 기준값을 이 절에 적는다).
- EditorTests ST10c(PI02): pause 중 Single Frame Advance 한 번에 World tick 정확히 1, pause만이면 0.
- 셸 self-test ST10b3: Play → 세션 Running·툴바 Stop 켜짐·Tryout World Actor 수 = 편집 World 비EditorOnly 수, Stop → 세션 없음, 레벨 닫기·프로젝트 바꾸기·나가기가 세션을 먼저 끝냄.
- PI03·PI04·PI05는 ST10d에서 쓴다.

### 35.9 단계

| 단계 | 내용 | 확인 |
|---|---|---|
| ST10a | 이 장과 교차 검증 | 리뷰어 |
| ST10b1 | 레벨 복제(SP-WD3): `TryoutLevelCopy` — 끝(35.10절) | EngineTests PI01 |
| ST10b2 | `TryoutSession`: Engine·GameInstance 수명, 시작·끝·실패 정리 — 끝(35.12절, 게임 시작 설명은 SP-GM1 전까지 호출자가 만든다). 두 Engine 동시 존재 때 프로세스 전역 상태 점검은 런타임 세션이 PF7g 뒤 회신(ST10d 전 필요) | EditorTests PI06 |
| ST10b3 | 셸 `ShellTryout`: 명령·툴바·알림·셸 동작(35.5절 6) — 끝(35.13절 8) | self-test |
| ST10c | Pause·Resume·Toggle·Skip(ST10b3 뒤 — 셸 명령이 있어야 self-test가 된다) | EditorTests PI02, self-test |
| ST10d | 상세 설계와 단계는 [54장](54-TryoutWorldViews.ko.md)이다. Outliner Tryout World 보기·조종 놓기·Simulate·바뀐 것 가져오기·여러 세션(렌더 세션 영역 SP-RN5) | PI03·PI04·PI05 |
| ST10f | 게임 시작 설명 연결(SP-GM1 — `BuildGameStartConfig`, 35.15절) | self-test |
| ST10e | 상세 설계와 단계는 [53장](53-TryoutViewport.ko.md)이다. Tryout 게임 viewport(개정 10 — 맡는 쪽을 적음): Strata가 한다. 레벨 편집 viewport(ST9b)를 Tryout 동안 Tryout World 보기로 바꿔 그 자리에서 보이고(UE 기본 Play In "Selected Viewport" — Level Editor viewport 안, 새 창 보기는 후속), 게임 입력은 그 viewport 초점일 때만 세션에 준다(SP-IN1, Shift+F1 마우스 풀기 — UE). 장면을 render target에 그리는 경로는 렌더 세션 몫(SP-RN1 — 화면 마일스톤 진행 중)이고 세션별 렌더 캐시 영역은 SP-RN5다. 선행: ST9b(SP-RN1), SP-IN1 | self-test 캡처 |

### 35.10 ST10b1 구현 기록(개정 3)

- `LevelAssetsEditor/TryoutLevelCopy.h`: `TryoutLevelBody`(AssetId·편집 구성 본문·타입 표·Actor 수 — 값만), `TryoutLevelAdoption`(편입 결과·뺀 EditorOnly Actor·Component 수), `EncodeLevelForTryout`(편집 World·안전 지점 확인 → `ValidateLevelForSave(EditorSave)`의 펼친 노드 참조 행 → `EncodeLevelBody(Editor)`), `AdoptTryoutLevel`(Tryout World 확인 → 다시 쓰기 → `BeginLevelBody(Cooked)`·`ValidateWorldBody` → `AdoptLevelBody(cookedLoad)`, Entity Guid 다시 매기지 않음). 실패는 함수 안에서 Error 로그 한 번이다.
- 쿠커의 본문 다시 쓰기(`LevelCook.cpp` 익명 `RecodeBody`)를 private `LevelRecode.h/.cpp`의 `level_detail::RecodeLevelBodyCooked`(용도 이름 "cooking"·"tryout", 보고 `LevelRecodeReport` — 진단·위반 수·Strip 결과)로 옮겨 쿠커와 Tryout이 같이 쓴다.
- 시험(EngineTests `TryoutLevelCopy_*` 2): 편집기 Registry와 다른 Registry(같은 모듈 집합)의 Tryout World로 복제 — Entity Guid·값(저장하지 않은 편집 포함) 옮김, EditorOnly Actor 1·Component 1 빠짐, Level 하나 늘어남, 편집 World Actor 수·값 그대로. 실패: 편집·Tryout World 아닌 World InvalidArgument, fixture 모듈 없는 Registry NotFound, 잘린 본문 CorruptData — Level·Actor가 늘지 않는다. 기존 `LevelCook_*` 4·`LevelEditing_*` 5·`LevelLoader_*` 15 통과.

### 35.11 ST10b1 리뷰 반영(개정 4)

- `EncodeLevelForTryout`이 본문을 쓰기 전에 `SyncLevelPlacements(level, Tryout)`로 배치 기록을 맞춘다(프리팹 배치 레벨).
- 편입의 `BeginLevelBody`가 `skippedFlags = DuplicateTransient`(`TryoutSkippedFieldFlags`)로 그 필드를 건너뛴다(STD176 — NonTryoutDuplicateTransient는 남긴다). 시험: `PrefabCacheActor`의 DuplicateTransient 필드는 0, 일반 필드는 값 그대로.
- 헤더 문서: 실패는 원인 로그와 요약 Error 한 줄이다.
- 미룬 시험(후속): 할당 실패 주입, 패키지가 있는 레벨(`GetLevelAsset` 있음·dirty·revision), ObjectRef·Weak·Name 필드 확인, 프리팹 배치 레벨(`orphanedReferences`).

### 35.12 ST10b2 구현 기록(개정 4)

- EditorBackend `Tryout/TryoutSession.h/.cpp`(공개 의존 `LevelAssetsEditor`·`Engine`·`Gameplay` 추가): `TryoutState`·`TryoutStateName`, `TryoutStartArgs`, `TryoutSession`. Start: `GameInstanceConfig`의 `defaultMap`을 kind Tryout·populate = 복제 본문 편입(`AdoptTryoutLevel`)으로 덮어 `GameInstanceClient`를 만들고 `Engine::Initialize`(문맥 `{TryoutEngineContextTag, SessionId}`) — 기본 맵 열기와 편입은 `OnEngineReady` 안이다. 실패는 단계 이름과 Error 한 줄, Engine 정리, `Failed`. Step: `RunFrame` 한 번, Stop 요청 뒤에는 `Shutdown`(Busy면 Warning 한 번 뒤 다음 Step에 다시). Pause·한 프레임은 Engine의 모든 World에 `SetPaused`·`Clock().RequestSingleStep()`.
- 시작 성공 때 Info(편입 Actor·빠진 EditorOnly 수)와 에셋 원천 없음 Warning(35.5절 7)을 남긴다.
- 시험(EditorTests `TryoutSession_*` 4): 편집기 Registry의 편집 World(저장 Actor 2·EditorOnly 1) → 본문 → 세션 — Running, Tryout World 하나(kind Tryout), 편입 Actor 2·EditorOnly 1 빠짐, 돌린 프레임 수, 두 번째 Start Busy, Stop 뒤 Engine 없음·편집 World 그대로. Pause 중 Step은 게임 시간 그대로, Single Frame Advance 뒤 Step 하나만 진행, Resume 뒤 다시 진행(PI02 일부 — 셸 명령은 ST10c). 시작 실패 셋(로더 없음 InvalidArgument·fixture 모듈 없음 NotFound·잘린 본문 CorruptData) 뒤 `Failed`·Engine 없음·엔진 묶음 사용자 수 그대로. Play/Stop 1,000회(PI06) 뒤 엔진 묶음 사용자 수 그대로 — Debug 20.4초(한 번 약 20 ms), Start·10프레임·Stop 한 번 92 ms(프로세스 시작 포함).
- 리뷰 반영: `Step`·`SetPaused`·`RequestSingleStep`은 RunFrame 안에서 Busy(소멸자는 Fatal — STD180 4), Engine 호출은 로그 문맥 "Session=Tryout<n>" 안, Initialize·Shutdown 실패는 세션이 다시 기록하지 않음(Engine 로그 규칙 — 세션 Error는 이름·client·Engine 할당 단계만), 시작 실패 정리가 Busy면 Engine을 두고 Stopping → 다음 Step 뒤 Failed, pause 중 새 World에도 pause, `RequestSingleStep`은 모든 World를 pause로 맞춘 뒤 건다, 게임 `RequestExit`는 끝내기 요청(시험 `TryoutSession_GameExitStops`). 시험 보강: 시작 실패 오류 코드·진단, 한 프레임 진행의 `LastStep().singleStep`·고정 스텝 1, Engine 프레임 번호.
- 미룬 시험(후속): RunFrame 안 호출 Busy(hook 필요), Shutdown Busy(외부 Borrow) 뒤 다음 Step 종료, 할당 수 비교, 없는 Director 타입, Actor 1,000개 레벨 시작 시간(타입 등록·복제 구간 따로).

### 35.13 ST10b3 세부(개정 5)

1. **명령 셋 `Strata.PlayWorld`**(셸 넷째 셋 — `ShellCommandSetCount` = 4, 범주 "Play World", id 영역 "STRAPLAY" `0x53545241504C4159`, UE `FPlayWorldCommands`): `PlayWorldPlayCommand`(1, "Play", Alt+P — UE `RepeatLastPlay`), `PlayWorldStopCommand`(2, "Stop", Esc — UE `StopPlaySession`). ST10c가 `TogglePlayPause`(3)·`SingleFrameAdvance`(4, "Skip")를 더한다. Esc는 창 단위 명령이라 초점 경로(메뉴·대화상자·끌기 취소)가 먼저 받고, 세션이 없으면 Stop이 꺼져 있어 키가 지나간다(꺼진 명령은 처리하지 않음).
2. **`ShellTryout`**(EditorFramework private `Shell/ShellTryout.h/.cpp`, RunWindows 소유 — 레벨 재료 뒤에 만들어 먼저 부순다): `TryoutSession` 하나(ST10d5부터는 플레이어마다 하나 — [57장](57-TryoutPlayers.ko.md) `TryoutPlayer`), 엔진 묶음 참조 마커, 주 창 명령 목록(Play·Stop 매핑), 레벨 세션 관찰자. `RequestPlay`는 표시만 하고 `RequestStop`은 세션에 표시한다(STD179). `Tick`은 셸 프레임 갱신 맨 앞에서 시작 요청 처리 → 세션 `Step` → 끝난 세션(Stopped·Failed) 놓기다.
3. **시작(`Tick` 안).** 레벨이 없으면 Info 뒤 요청을 버린다. 편집 문서에 열린 transaction이 있으면 `History().Cancel(OpenId())`로 취소하고 Info(UE 2612행). 에셋 색인은 셸 에셋 Tick이 같은 프레임 앞에서 동기로 끝내므로 기다릴 것이 없다(UE `WaitForCompletion` 대응 — 비동기 색인이 생기면 여기서 미룬다). `SyncLevelsForTryout` → `EncodeLevelForTryout` → 첫 Play면 `StartEngineGroup`(STD175) → `TryoutSession::Start`(게임 설명은 ST10f부터 `BuildGameStartConfig`(35.15절) + 맵 이름 = 레벨 짧은 이름, SessionId는 1부터 증가). 실패는 원인 로그가 이미 남았으므로 알림 하나("Tryout could not start", 부제 오류 이름, Show Log)다.
4. **끝.** Stop 명령·레벨 바뀜(`EditorLevelSessionListener::OnLevelChanged` — 다른 레벨 열기·닫기·프로젝트 바꾸기 전 레벨 닫기)은 `RequestStop`이고 다음 셸 프레임 `Tick`이 끝낸다(프레임 중간에 Engine을 부수지 않는다 — 편입한 본문은 편집 World를 가리키지 않아 그동안 안전하다). 셸 종료(소멸자)는 그 자리에서 끝낸다(`RequestStop` + `Step`, 끝나지 않으면 세션 소멸자가 Warning과 함께 Shutdown). 그 뒤 `ShutdownEngineGroup`.
5. **툴바.** `Shell.MainToolBar` Play 묶음의 꺼진 자리 항목을 명령 항목 Play·Stop으로 바꾼다(`ShellToolBar` 채우기 문맥에 Tryout 명령 목록을 더한다). 둘 다 보이고 켜짐이 바뀐다(UE는 실행 중 Play 자리에 Pause·Stop을 보인다 — Pause는 ST10c, 숨김 전환은 ST10c에서 UE처럼 맞춘다).
6. **self-test**(`ShellSelfTest` Tryout 검사): 레벨을 연 상태에서 Play 명령 → 다음 Tick 뒤 세션 Running·Stop 켜짐·Play 꺼짐·Tryout World Actor 수 = 편집 World 비EditorOnly 수 → Stop 명령 → 다음 Tick 뒤 세션 없음·Play 켜짐 → 다시 Play → 레벨 닫기 → 다음 Tick 뒤 세션 없음. self-test는 고정 delta를 준다.
7. **설정 문맥과 한계(ST10b3, ES4b).** Tryout 설정 문맥은 ES4b가 만든다(39장 STD218): 호스트가 준 boot 칸(`EditorShellArgs::bootTryoutSettings`)으로 세션마다 둘째 `HostSettings`(`processDefault = false`, hot reload 없음)를 셸 snapshot 묶음 안에서 띄우고, 세션 Engine `settings`로 준다. 세션 Engine 호출(`Start`·`RunFrame`·`Reset`)과 `BuildGameStartConfig`는 Tryout 문맥 lane 묶음(`cvar::ContextLaneBinding` — CVar 10.1절 개정 22) 안에서 돌아, 범위 안 Tryout 게시(Engine 프레임 Sync·동적 등록)는 바로 보이고 셸 스레드는 끝난 뒤 셸 문맥 묶음으로 돌아온다. 셸 설정 문맥이 없는데 boot 칸이 있으면 Error 뒤 설정 문맥 없이 돈다. boot 실패는 시작 실패 알림(`DependencyFailed`)이고, boot 칸이 없으면 Info 한 줄 뒤 설정 문맥 없이 돈다(Tryout World가 CVar·프로젝트 설정 기본값). 문맥은 세션과 함께 놓는다. 상태 표시줄 세션 표시는 ST10d(세션 여럿일 때 의미가 있다 — 그 전에는 툴바 Stop 켜짐과 Output Log가 보인다). 로그 프레임 번호: Tryout Engine은 `EngineConfig::publishProcessState = false`로 돈다(런타임 badfd7315 — `Log::SetFrame`·크래시 기록 단계 `SetRunPhase`를 부르지 않는다, STD180 3). 셸 프레임 갱신이 맨 앞에서 셸 프레임 번호(1부터)를 `Log::SetFrame`으로 알린다.
8. **구현 기록(ST10b3).** `ShellCommandSets`에 `Strata.PlayWorld`(id·단축키는 `GenericCommandIds.h`·`ShellCommandSets.h`), `Shell/ShellTryout.h/.cpp`, RunWindows 연결(레벨 재료 뒤 생성·주 메뉴 조립 때 창 명령·프레임 갱신 맨 앞 `Tick`·툴바), `ShellLevels::LevelName` 공개(맵 이름), UiCore `icons::Stop`. 툴바 명령 항목은 채우기 문맥의 목록에서 찾는다: `ToolBarBuilder::AddCommand(id, commands, …)` 오버로드(UE ToolMenus가 항목마다 `GetActionForCommand`로 찾은 목록을 `PushCommandList`로 쓰는 것과 같다 — 빌더 생성자 목록 하나로는 Tryout 목록 명령을 넣지 못했다), `MenuRegistry::FillToolBar`가 문맥 → 빌더 목록 순으로 찾는다. 시험: EngineTests `ToolElements_ToolBarCommandFromGivenList`, 셸 self-test 툴바 검사(Save·Browse Level·구분선·Play·Stop, 레벨 없이 둘 다 꺼짐)와 Tryout 검사(`ShellSelfTestTryout.cpp` — Alt+P → Running·편입 Actor 2·Stop 켜짐, Esc → 세션 없음·Play 켜짐, 레벨 없을 때 Esc 지나감, 다시 Play 뒤 레벨 닫기 → 세션 끝). `ToolBar.ppm` 캡처에서 Play·Stop이 꺼진 모양으로 보이는 것을 확인했다. 함께 고친 것: World `WorldKindName`·`ComponentStateName` 내보내기(ST10b1 `TryoutLevelCopy`가 모듈 빌드에서 링크되지 않았다).
9. **리뷰 반영(ST10b3).** (1) 셸 유휴 대기: 창 집합은 그린 것이 없으면 최대 1초 잠들므로(백그라운드 갱신이 참이면 16ms 상한) 화면 없는 Tryout이 약 1Hz로 돌았다 — `ShellTryout::NeedsFrames`(세션·시작 요청이 있음)를 백그라운드 갱신 반환에 더해 셸 프레임 간격을 짧게 한다(STD180 실제 시간). (2) self-test 키는 주 창 Application `RouteKey`로 보낸다(창 단위 명령 붙이기·초점 경로까지 검사 — Alt는 누름 → P → 뗌). (3) 35.5절 1·2·6 문구를 구현에 맞췄다(꺼진 이유 툴팁 후속, 색인 대기 없음, 레벨 바뀐 뒤 다음 Tick에 끝). (4) `Tick` 재진입(중첩 셸 `Step`)은 중첩 구간마다 Error 한 번 뒤 건너뛴다(STD180 5). (5) 무시된 Play 로그 이유를 나눈다(이미 요청됨·앞 세션이 끝나는 중). (6) 셸 종료 때 끝나지 않은 세션 Warning은 세션 소멸자 하나만 남긴다. (7) 툴바 명령 찾기는 매핑된 목록이 먼저다(문맥 매핑 → 빌더 목록 매핑 → 정의만 있는 것).

### 35.14 ST10c 세부(개정 7)

1. **선행 — 입력 키 `Key::Pause`**(UE `EKeys::Pause`, `InputCoreTypes.cpp` 37행): `input::Key` 끝(`Back` 뒤 — 앞 값이 바뀌지 않게)에 더하고 이름 표(`InputState`·`InputKey`)에 "Pause". 플랫폼: Win64 스캔코드 0x45 확장 아님(확장 0x45는 NumLock — UE `WindowsPlatformInput.cpp` 24행 `VK_PAUSE`), Android `AKEYCODE_BREAK`(UE `AndroidPlatformInput.cpp` 78행), iOS HID usage 0x48(UE `IOSPlatformInput.cpp` 51행). Mac은 없다(UE `MacPlatformInput`도 매핑하지 않는다 — Mac 키보드에 Pause가 없다, 사용자가 단축키를 바꾼다).
2. **명령**(`Strata.PlayWorld` 3–6, UE `DebuggerCommands.cpp` 359–364행): `PlayWorldTogglePauseCommand`(3, "Toggle Play/Pause", Pause 키, "Resume playing if paused, or pause if playing"), `PlayWorldPauseCommand`(4, "Pause"), `PlayWorldResumeCommand`(5, "Resume"), `PlayWorldSkipCommand`(6, "Skip", "Advances a single frame"). 셋은 키가 없다.
3. **동작.** Pause·Resume·Toggle·Skip은 그 자리에서 한다(Engine을 만들거나 부수지 않는다 — UE도 `bDebugPauseExecution`을 바로 건다). 셸 명령은 셸 프레임 안 RunFrame 밖에서만 불리므로 `TryoutSession::SetPaused`·`RequestSingleStep`이 Busy가 되지 않는다(Busy면 Warning). Skip은 다음 셸 프레임 RunFrame 하나가 정확히 한 tick을 돈다.
4. **보임·켜짐**(UE `MapAction` 392–513행): Play — 세션이 없을 때 보이고(UE `CanShowNonPlayWorldOnlyActions`) 레벨이 있으면 켜짐. Pause — Running이고 pause가 아닐 때 보이고 켜짐. Resume — pause일 때 보이고 켜짐. Skip — 늘 보이고 pause일 때 켜짐. Stop — 늘 보이고 Running일 때 켜짐. Toggle — Running일 때 보이고 켜짐(UE `HasPlayWorld` — 툴바에 없는 키 전용 명령). 툴바 순서 Play·Resume·Pause·Skip·Stop.
5. **시험.** EditorTests PI02는 `TryoutSession_PauseAndSingleStep`(ST10b2)이 본다. self-test Tryout 검사에 더한다: Pause 키 → 세션 pause·World pause·Pause 숨김·Resume 보임 → 셸 프레임 뒤 게임 시간 그대로 → Skip → 셸 프레임 뒤 `LastStep().singleStep` 한 번 → Resume → 게임 시간 다시 진행. 툴바 검사: 레벨 없을 때 블록 Play·Resume·Pause·Skip·Stop 가운데 보이는 것은 Play·Skip·Stop. 입력: EngineTests 키 이름 왕복, Win64·Android·iOS 매핑 시험이 있으면 Pause를 더한다.
6. **구현 기록(ST10c).** 입력 `Key::Pause`(Win64 스캔코드 0x45 확장 아님·Android `AKEYCODE_BREAK`·iOS HID 0x48, 이름 "Pause"), `GenericCommandIds.h` 명령 3–6과 `PlayWorldTogglePauseChord`, `ShellTryout`의 `Pause`·`Resume`·`TogglePause`·`Skip`·`IsPaused`와 보임·켜짐 매핑(Toggle은 Running일 때 보이고 켜짐 — 키 전용), 툴바 항목 다섯(Resume은 Play 아이콘 — UE "PlayWorld.ResumePlaySession"도 재생 삼각형, UiCore `icons::Pause`·`icons::Skip` — `Common/Skip.svg`는 Rocks가 그린 삼각형과 막대). 무시(세션 없음·이미 그 상태)는 Info, Busy는 Warning이다. 시험: EngineTests 키 이름(`InputStateTests`의 Back과 같은 자리 — `Input_TouchIndexAllocator` 안 `KeyName` 검사, 표 크기는 `Input_KeyNamesCoverEveryKey`)·`InputActionKey_NamesRoundTrip` 기대표·iOS 매핑 표, 셸 self-test 툴바 검사(블록 8, 레벨 없이 Play 묶음 모두 꺼짐·Play·Skip·Stop만 보임)와 Tryout 검사(Pause 키 → pause·Resume 보임·Skip 켜짐 → 셸 프레임 셋 동안 게임 시간 그대로 → Skip → 다음 셸 프레임에 `singleStep`·고정 스텝 1 → 그다음 프레임 pause 유지 → Resume → 게임 시간 진행). `ToolBar.ppm` 캡처에서 Play·Skip·Stop만 꺼진 모양으로 보이는 것을 확인했다.

### 35.15 ST10f — 게임 시작 설명 연결(개정 11, SP-GM1 회신 — 런타임 GM1c cafe904d4)

게임 실행 파일과 같은 설정으로 Tryout 게임을 시작한다(EngineRuntime 40장 ERD136·40.3절 — `Gameplay/GameStartConfig.h`).

1. **만들기.** `ShellTryout`(ST10d5부터 `TryoutPlayer` — [57장](57-TryoutPlayers.ko.md))은 시작마다 새 `GameStartConfig`를 만들어 세션과 같은 수명으로 쥔다(세션을 놓는 자리마다 세션을 부순 뒤 함께 놓는다 — `Game()`의 문자열을 `GameInstanceClient`가 가리킨다, 살아 있는 동안 같은 객체로 다시 Build하지 않는다). 시작은 세션이 없을 때만 한다(있으면 Error 뒤 무시 — 수명 보장을 시작 함수 안에서 닫는다). `BuildGameStartConfig` 입력:
   - `settings`: Tryout 설정 문맥이 있으면 그것(35.13절 7 — Tryout 묶음 안에서 부른다), 없으면 셸 설정 문맥(`EditorShellArgs::settings` — HostSettings 문맥). 읽기만 한다.
   - `netMode`: Standalone(여러 세션·NetMode 고르기는 ST10d).
   - `engineDirectory`: 에셋 배치의 엔진 디렉터리. `projectDirectory`: 게임 마운트가 있을 때 프로젝트 뿌리(없으면 빈 칸 — 건너뛴다). 플러그인 폴더는 아직 없다.
2. **덮어쓰기(호출자 몫).** 기본 맵 이름은 비운다 — 세션이 편집 레벨 이름(`mapName`)으로 연다(UE PIE는 지금 편집 맵을 연다, 설정의 기본 맵이 아니다). `kind`·`populate`는 지금처럼 세션이 덮어쓴다. Director·GameInstance·LocalPlayer 클래스 이름, 액션 이름 폴더, `moduleSubsystems = true`는 설정 그대로다(게임 실행 파일과 같다 — 적재된 엔진 모듈의 World·GameInstance·LocalPlayer Subsystem catalog가 Tryout World에도 들어간다).
3. **수동 Subsystem.** Tryout은 World Subsystem을 직접 넣지 않는다 — catalog와 키가 겹칠 것이 없다. `ScriptWorldSubsystem`은 게임 실행 파일도 넣지 않아 Tryout도 넣지 않는다(넣게 되면 게임 실행 파일과 함께 바꾼다).
4. **실패.** Build가 실패하면 세션을 시작하지 않고 실패 알림이다(시작 실패와 같은 `NotifyStartFailed`). 실패는 Build가 모두 Error로 남긴다(설정 절 없음은 struct·모듈 이름, 그 밖은 단계 이름 — 엔진 런타임 40장 ERD136, a72bf6d84). 셸은 다시 기록하지 않는다.
5. **시험.** self-test Tryout 흐름(ST10b3·ST10c)이 이 경로로 시작한다 — 셸 설정 문맥에 두 설정 절이 등록돼 있어야 한다(LevelAssets·Gameplay 모듈). 설정 화면의 클래스 칸 선택 목록·Base 클래스 표지는 후속(EngineRuntime 40.4절).

### 35.16 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-12 | 설계: UE PlayLevel 확인 사실, STD175–STD181, 구조·세부·한계, 선행 SP-WD3·SP-GM1·SP-AS5·SP-IN1, 시험·단계 ST10a–ST10d |
| 2 | 2026-12-12 | 교차 검증 반영: UE 끝 시점(play World tick 뒤 같은 Tick)·`PostCreatePIEWorld` 호출처·시작 순서(허가·에셋 등록부 대기)·`FPlayWorldCommands` 키 정정, 셸이 엔진 묶음 하나 쥠(STD175), 안정 ID·모듈 집합 조건(STD176), `RunFrame` 호출 계약 다섯(STD180), 오류 기록 근거, 한계(세션 상한·GC worker·PendingWork 소유), 선행 SP-RN5, 시험 보강, ST10c 순서 |
| 3 | 2026-12-12 | ST10b1 구현 기록(35.10절), 35.4절 편입은 런타임 공개 함수 그대로(LevelLoader 나누기 없음), navigation 데이터 한계 |
| 4 | 2026-12-12 | ST10b1 리뷰 반영(35.11절), ST10b2 구현 기록(35.12절), 35.4절 상태·인자 정정, 35.6절 GC worker 2·모르는 타입·`entityLevels`·점검 지점 이름·접근 scope |
| 5 | 2026-12-12 | ST10b3 세부(35.13절): `Strata.PlayWorld` 셋·`ShellTryout`·시작·끝·툴바·self-test·한계(설정 문맥·상태 표시·로그 프레임 번호). ST10b2 리뷰 반영(35.12절): RunFrame 안 Busy, 로그 문맥, 다시 기록 없음, 시작 실패 Stopping, pause 유지, 게임 exit, STD180 2·3 문구, 35.6절 World 문맥 위험 |
| 6 | 2026-12-12 | ST10b3 구현 기록(35.13절 8): 툴바 명령 항목은 채우기 문맥 목록(`ToolBarBuilder::AddCommand` 목록 오버로드), self-test 결과 |
| 7 | 2026-12-12 | ST10c 세부(35.14절): 입력 `Key::Pause`, 명령 3–6, 바로 하는 동작, UE 보임·켜짐 규칙, 시험 |
| 8 | 2026-12-12 | ST10c 구현 기록(35.14절 6), ST10b3 리뷰 반영(35.13절 9 — 셸 유휴 대기·self-test 키 경로·재진입·툴바 명령 찾기 순서), 35.5절 1·2·6과 STD180 5 문구를 구현에 맞춤 |
| 9 | 2026-12-12 | 런타임 회신 반영(badfd7315): Tryout Engine `publishProcessState` 거짓·셸이 로그 프레임 번호를 알림(STD180 3·35.13절 7), 35.6절 World 문맥·PendingWork 위험 해소와 세션 없을 때 셸 `ApplyCompleted`. ST10c 리뷰 반영: Toggle 보임(UE), Play 요청 때 메시지 대기 깨우기, 재진입 Error 구간당 한 번·STD180 5 문구(중첩 Step), 35.6절 pause 하나 주의, 시험 기록 정정 |
| 10 | 2026-12-12 | ST10e 행: Tryout 게임 viewport는 Strata가 한다(레벨 viewport를 Tryout World 보기로 — UE Selected Viewport), 그리기 경로는 렌더 SP-RN1, 입력 SP-IN1 |
| 11 | 2026-12-15 | ST10f(35.15절): SP-GM1 회신 — 셸 설정 문맥으로 `BuildGameStartConfig`, 맵 이름은 편집 레벨, 설정의 클래스·액션 폴더·모듈 Subsystem은 그대로, 수동 World Subsystem 없음, 실패 알림. 개정 이력 절 번호 35.16 |
| 12 | 2026-12-15 | ST10f 리뷰 반영(35.15절 1·4 — 세션과 함께 놓음·세션 있을 때 시작 거부, NotFound 밖 Build 오류는 셸이 기록, 35.13절 3 문구). SP-AS5 설계 확정(AssetSystem 22장 개정 4, 267f5e20e)에 맞춤: STD177 — `AssetManager`는 Engine마다, 셸은 원천 `EditorAssetSource` 하나를 공유(cook-on-the-fly, Tick·파괴 순서), 35.6절 한계(디스크 상태·상주 에셋 Discard 뒤·머티리얼 셰이더 SP-AS6), 35.7절 SP-AS5·SP-AS6 행 |
| 13 | 2026-12-15 | 35.15절 4: Build가 모든 실패를 기록하게 됨(런타임 a72bf6d84) — 셸 Error 기록 뺌 |
| 14 | 2026-12-15 | ES4b 구현 맞춤(39장 STD218): 35.5절 7 에셋 원천(셸 원천 실행 중이면 `EngineAssets`, Warning 조건), 35.13절 7 Tryout 설정 문맥(boot 칸·둘째 `HostSettings`·묶음 순서·실패 알림), 35.15절 `settings`는 Tryout 문맥 우선. 개정 이력 12·13 행 순서 맞춤 |
| 15 | 2026-12-15 | ES4b 리뷰 반영: 35.13절 7 묶음은 `cvar::ContextLaneBinding`(셸 Sync 없앰)·셸 문맥 없음+boot 칸 Error, 35.6절 Tryout 묶음 아래 셸 코드 한계 |
| 16 | 2026-12-16 | 런타임 디버그 pause 분리(506e80f72) 반영: 35.1절 사실, 대응표 `World::SetDebugPaused`, 35.5절 5 Pause는 디버그 pause(게임 pause는 Resume 뒤에도 남음), 35.6절 pause 하나 주의 지움 |
| 17 | 2026-12-24 | 35.5절 7: Tryout Engine에 `EngineAssets`와 함께 `GameFeatureSubsystem`(ModularGameplay 6.7절) |
| 18 | 2026-12-26 | ST10e의 상세 설계를 53장으로 옮기고 SP-IN1의 해결 방법을 적음 |
