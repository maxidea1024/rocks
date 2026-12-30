# 엔진 런타임 — 6. Engine

[목차](README.ko.md)

## 6. Engine

```text
Uninitialized → Initializing → Running → Stopping → Stopped
                     └──(실패)──→ Failed(이미 초기화한 단계를 역순 정리)
```

- 모듈 로더([모듈 로더](../ModuleLoader/03-Design/03.11-ML1Details.ko.md) 3.11절, ML1): `EngineConfig::modules`(프로세스 로더, 필수)에 엔진 `TypeRegistry`의 타입 등록기를 붙이고(이미 시작한 모듈의 타입을 몰아서 등록) 엔진 묶음(`PreDefault`–`PostDefault`, 동시에 여러 Engine이면 참조 수)을 시작한다. 엔진 단계 모듈(World·Engine 등)의 타입은 그 모듈 `Startup` 직전에 등록된다. 클라이언트 시작 뒤 `PostEngineInit` 단계를 돈다. 종료는 ObjectRegistry 정리·최종 GC 뒤 엔진 묶음 종료 → 등록기 떼기 → `TypeRegistry::Shutdown`이다.
- `Initialize(EngineConfig)`: TypeRegistry·ModuleRegistration → 타입 등록(모듈 로더 등록기와 엔진 묶음 — World 리플렉션 타입 등 → `EngineConfig.registerModuleTypes(ModuleRegistration&)` — 게임 리플렉션 모듈, 같은 registration → `EngineConfig.registerTypes(TypeRegistry&)` — native 타입, 리플렉션 타입을 base로 둘 수 있으므로 마지막) → 엔진 Registry → EngineSubsystem(의존 순서) → 클라이언트(`EngineClient`, 예: GameInstance) 순. 어느 단계든 실패하면 앞 단계를 역순 정리하고 `Failed`.
- 종료(`Shutdown`과 초기화 실패 정리 모두): World 파괴 → Subsystem 역순 정리 → 엔진 Registry 정리 → ModuleRegistration 파괴(붙잡은 lease 해제) → `TypeRegistry::Shutdown`. Engine은 타입을 Unregister하지 않는다 — 게임이 토큰을 버린 native 파생이 리플렉션 base의 dependent로 남아 Unregister가 Busy로 멈추기 때문이다. `TypeRegistry::Shutdown`은 남은 lease만 검사하고 레코드를 dependent 순서로 반납한다. ModuleRegistration 멤버는 TypeRegistry 멤버 뒤에 선언해 먼저 소멸한다.
- 종료 게이트(2026-11-22 설계, [오디오 시스템](../AudioSystem/05-Decisions.ko.md) AD23): 외부 실행 문맥(장치 콜백·전용 스레드)이 Subsystem 소유 메모리를 쥐고 있을 수 있는 Subsystem은 `CompleteInFlightWork`에서 그 문맥이 멈췄음을 확인하지 못하면 `Busy`를 돌려준다. Engine은 `Busy`를 다른 실패처럼 누적하지 않고 그 자리에서 `Shutdown`을 멈추고 `Busy`를 돌려준다(Subsystem 해제·Registry 정리로 넘어가지 않는다 — 해제 뒤 접근 방지). `Shutdown`을 다시 부르면 아직 완료하지 않은 Subsystem부터 `CompleteInFlightWork`를 이어 부른다(끝낸 것은 다시 부르지 않는다). 엔진 호스트는 `MaxShutdownGateRetries`(= 3)번까지 다시 부르고, 그래도 `Busy`면 `platform::Fatal`로 끝낸다(소유자를 풀지 않고 끝내는 것이 해제 뒤 접근보다 안전하다 — [크래시 처리·실행](../CrashHandlingAndLaunch.ko.md) 20절). 대기 시간 상한은 Subsystem 안에 있다(오디오 `ShutdownDrainTimeoutMs`). 지금 코드는 모든 실패를 `KeepFirst`로 누적하고 해제로 진행한다(`Engine/Source/Runtime/Engine/Private/Engine.cpp:767–794`) — 오디오 AU3에서 바꾼다.
- `RunFrame()`: ① hook `PumpEvents` ② 시간 갱신 ③ hook `FrameBegin` ④ WorldContext마다 `World::Tick` ⑤ 엔진 지연 작업 ⑥ hook `FrameEnd`(렌더 추출·제출).
- `Run()`: `RequestExit()`까지 `RunFrame` 반복. `Shutdown()`은 상태와 무관하게 여러 번 호출해도 안전하다.
- `EngineClient`는 Engine이 Gameplay를 모르게 하는 경계다. GameInstance가 이를 구현한다. hook은 `OnEngineStart`(Initializing — 실패하면 초기화 실패), `OnEngineReady`(Running이 되고 PostEngineInit 모듈이 시작된 뒤 한 번 — 실패하면 정상 종료 순서로 정리한 뒤 `Failed`, 18.2절), `OnEngineTick`(③), `OnEngineShutdown`, `OnWorldDestroyed`(World 정리 뒤 저장소를 놓기 직전 — 누가 파괴했든, 18.6절)이다.
- `DestroyWorld`는 World Tick(④) 안과 다른 World를 파괴하는 중에만 ⑤로 미루고 그 밖(client hook·hook·프레임 밖)에서는 즉시 파괴한다. ⑤는 파괴 중에 새로 미룬 것까지 같은 프레임에 끝낸다(18.5절 — OpenWorld가 새 World를 만들기 전에 이전 World의 `Deinitialize`가 끝나야 한다).
- **한 프로세스의 Engine 여럿**(2026-12-12, [Rocks Strata Tryout](../RocksStrata/35-Tryout.ko.md) STD175·STD180 점검): 같은 모듈 로더로 Engine을 여럿 둘 수 있다(Tryout 세션 = Engine). 프로세스 전역 상태 규칙은 다음과 같다.
  - 로그 프레임·실행 단계: `EngineConfig::publishProcessState`(기본 true)가 false면 Engine은 `Log::SetFrame`(프레임마다)과 `platform::SetRunPhase`(크래시 기록 단계)를 부르지 않는다. 둘 다 프로세스에 하나라 Engine 여럿이 부르면 섞인다. 프레임 번호·단계를 호스트가 알리는 Engine(Tryout)은 끈다.
  - World 문맥: `CreateWorld`의 ContextId는 `{WorldContextHigh, n}`이고 n은 프로세스 전체에서 센다(에셋 Registry·Prefab 펼치기 임시 Registry와 같은 방식). 그래서 Engine 둘의 World가 같은 문맥을 받지 않는다(`ObjectAccessScope`는 문맥이 같은지만 본다). 엔진 Registry 문맥(`EngineConfig::context`)은 호출자가 정한다. Engine 여럿이 함께 오래 살면 서로 다른 값을 준다(Tryout은 `{0x5452594f55540000, sessionId}`). 기본값끼리 겹쳐도 Initialize는 막지 않는다(시험이 기본값 Engine 둘을 쓴다).
  - C++ 태그(`ROCKS_DEFINE_TAG`): 번호는 프로세스에 하나다. 둘째 이후 사전 결합은 같은 이름이 같은 번호인지 확인하고, 다르면 태그마다 Error 뒤 그 Engine의 초기화가 실패한다(같은 원천 폴더면 같다 — Tryout 세션 사이에 프로젝트 태그를 더하면 새 세션은 앞 세션이 끝난 뒤 시작해야 한다). 마지막 사전이 풀리면 0이 된다([태그 사전](../TagDictionary.ko.md) 7절).
  - 이름 pool은 Engine마다 하나다(31.2절). `Name` 값은 Engine 사이에 옮기지 않는다 — 다른 Engine의 객체로 값을 넘기는 쪽은 본문 encode·decode처럼 글자를 거친다.
  - 대기 작업 등록소는 엔진 묶음 수명의 하나다([진행 보고](../ProgressReporting/08-PendingWork.ko.md) 8장 개정 8).
  - 진행 보고: `Engine::Initialize`의 진행 범위(시작 화면 단계)는 그 스레드의 진행 바인딩에 보고한다. 프로세스 상태가 아니라 호출 스레드 상태이므로 `publishProcessState`와 상관없다 — 셸 스레드에서 Tryout Engine을 시작하면 셸 진행 표시에 시작 단계가 보인다(호스트가 원하지 않으면 바인딩을 비우고 부른다).
  - 물리의 Jolt 전역(factory·타입 등록)은 참조 수 lease이고, 오디오 출력 장치·GC scheduler는 Engine마다 하나다. 설정 문맥 하나를 Engine 여럿이 같이 쓰는 경우의 콘솔 명령 대상은 22.4절 규칙을 따른다.
