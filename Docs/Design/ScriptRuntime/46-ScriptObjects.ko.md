### 33.12 AI7 선행 — World 범위 스크립트 객체(S1–S3, 개정 407)

[목차](README.ko.md) · 요청: [AiRuntime 14.2절](../AiRuntime/14-ScriptNodes.ko.md) · 재정의 dispatch: [33.10절 EI10d](44-EI10d.ko.md)

Ai 모듈의 스크립트 노드(AI7 — BT `BtScriptTask` 등, StateTree SR7도 같은 기반)가 엔진에서 받아야 하는 기반 셋이다. 요청(AID85·AID88·AID89)은 계약만 정했고 위치·이름은 여기서 정한다. Ai는 ScriptWorld·ScriptRuntime에 의존하지 않으므로(`Ai.Build.cs`) 공개면은 ObjectRuntime(S1)과 World(S2·S3)에 둔다.

#### 33.12.1 지금 코드(2026-12-18 확인)

- 재정의 판정은 `detail::ScriptOverrides(const Object&, const Guid&)`(Object/ScriptProxy.h)뿐이다. 생성 대리만 쓰는 `detail` 이름이다.
- World 범위 Sparks 객체의 수명 hook을 부르는 길은 WorldService(`ScriptWorldSubsystem::CreateServices` — 19.5절 f2b)와 World Actor·Component 통로뿐이다. 순서: 클래스 검사(LateTick·`@tick` 거부) → `NewObject` → 함수표(`externalInstance.lifecycle`) 확인 → 문맥 배열에 넣음 → `@cvar` 거울(`MirrorCVarFields`) → Awake(fresh — `$init` 포함)·Enable(spawning). 생성 hook fault는 DependencyFailed.
- `World::GetSubsystem<T>`는 정확한 타입 key로만 찾는다(추상 기반으로 찾을 수 없다).
- 모든 Sparks 클래스의 수명 hook 비트에는 Awake·Enable·Disable·Destroy·Construct가 늘 있다(`LifecycleHooks` — 루트 기본). Start·Tick·FixedTick·LateTick은 선언했을 때만이다.
- 수명 통로(`ScriptRuntime::RunLifecycle`)는 VM 실행 중이면 spawn 범위의 Awake·Enable만 받는다(29.18절 b-D6). Construct(`$init`만 — 32.110절 f3c-D2)는 실행 중이면 거부된다.
- 캡처하지 않은 클래스(필드 초기값이 상수식이 아님)의 `$init`은 Awake(fresh)가 돌린다. 그 전에 쓴 필드 값은 `$init`이 다시 쓴다.
- VM 정지 실행 취소는 private `VmSession::CancelExecutions(instance, frames)`다. Disable hook(`frames` 거짓)과 Detach(`frames` 참)가 부른다. `frames`면 그 instance를 `this`(frame의 Ref 0번)로 쓰는 frame이 있는 실행도 취소한다. 실행 중인 조각은 suspended 목록에 없다(재개 때 `live`를 내린다).
- 재정의 호출(`InvokeOverride`)은 수명 진입 경계를 연다(d-D8 — World `BeginScriptEntry`). 그 안의 Actor·Component 파괴는 World가 미룬다(EngineRuntime 7.4절 ERD104). 일반 Object 파괴에는 미루는 길이 없다.

#### 33.12.2 UE 대응

- S1: UE는 클래스 초기화 때 구현 비트를 모은다(`FBTNodeBPImplementationHelper::CheckEventImplementationVersion` — `BTNode.cpp`). Rocks는 R2가 재정의를 바꾸면 다음 호출부터라 호출 때마다 묻는다(AID85).
- S2: UE BT는 노드 instance를 `NewObject<UBTNode>(OwnerComp, ...)`로 만들고(`BTNode.cpp:90–117`) BP 생성 스크립트가 그 안에서 돈다. Rocks는 Sparks 객체의 수명 hook(`$init`·Awake·Enable)이 runtime 통로를 지나야 instance가 붙고 돈다.
- S3: `BlueprintNodeHelpers::AbortLatentActions(OwnerComp, Node)` — `FLatentActionManager::RemoveActionsForObject`(그 객체를 callback 대상으로 등록된 latent action을 지운다). 지금 돌고 있는 BP 코드는 끝까지 돈다.

#### 33.12.3 결정

- **so-D1 S1 공개판 `QueryScriptOverride`(ObjectRuntime).**
  - `ScriptOverrideCheck QueryScriptOverride(const Object& object, const Guid& functionId) noexcept`(`rocks` 이름공간, Object/ScriptProxy.h). `detail::ScriptOverrides`와 같은 판정·같은 결과다(NotOverridden·Overridden·OffThread·NotReady).
  - 잠금 없음·할당 없음. 소유 스레드의 slot 조회와 함수표 판정 하나다.
- **so-D2 World 추상 `ScriptObjectHost`(World/ScriptObjectHost.h).**
  - 순수 가상 셋: `CreateScriptObject`·`DestroyScriptObject`·`CancelPendingScriptCalls`. 소멸자는 protected(World는 소유하지 않는다).
  - `ScriptObjectPrepare { Result<void> (*run)(void* context, World& world, ObjectHandle object) noexcept; void* context; }` — `run`이 null이면 할 일이 없다. AI7c가 노드별 값을 쓰는 자리다.
  - World 멤버: `SetScriptObjectHost(ScriptObjectHost*)`(null은 뗀다)·`ScriptObjects()`와 넘기는 함수 셋. host가 없으면:
    - `CreateScriptObject` → Unsupported(로그 없음 — 호출자가 맥락과 함께 남긴다, AID91).
    - `DestroyScriptObject` → Registry `RequestDestroy`만(StaleHandle·Destroyed는 성공, 그 밖은 Warning). host가 없는 World의 스크립트 객체는 session 끝(so-D6)이 이미 instance를 뗐다. Actor·Component handle(World 레코드가 있음)은 Warning 뒤 무시한다 — World 자기 파괴 경로가 끝내야 레코드가 남지 않는다.
    - `CancelPendingScriptCalls` → 할 일 없음.
  - 반환은 `Result<RootRef<Object>>`다(요청 권장안은 `Result<ObjectHandle>`). 호출자가 강한 참조를 넣을 때까지 GC가 회수하지 않게 생성 루트를 넘긴다. 루트는 World `Shutdown` 전에 놓아야 한다(Registry Shutdown은 밖의 루트가 남으면 Busy다 — 다른 생성 루트와 같은 계약).
  - 문맥(개정 419): 세 함수는 World 자신의 `ObjectAccessScope`를 연다. 부르는 쪽이 다른 Registry의 문맥(엔진 프레임, 에셋 객체를 다루는 코드)에 있어도 된다. 첫 소비자는 프레임 시작에 스크립트를 만드는 GameFeatures다.
  - 스레드: World 게임 스레드 전용.
- **so-D3 `ScriptWorldSubsystem`이 host다.**
  - `WorldSubsystem`과 `ScriptObjectHost`를 함께 상속한다(따로 할당하지 않는다). 구현은 새 파일 `ScriptWorldObjects.cpp`.
  - Initialize가 WorldService 생성이 끝나고 자리를 잡은 뒤 `world.SetScriptObjectHost(this)`. 편집 World(f3-D10 — 수명 hook 없음)는 두지 않는다. 그래서 편집 World의 만들기는 Unsupported다.
  - 떼기: EndPlay·Unwind가 so-D6 정리 뒤 null로 둔다.
- **so-D4 만들기 순서(요청 순서의 정정 하나 — `$init`을 prepare 앞으로).**
  1. 클래스 검사(만들기 전, 아무것도 바꾸지 않는다): 타입을 Acquire하고 `externalInstance.lifecycle`이 있어야 한다(아니면 InvalidArgument "… is not a Sparks class"). 수명 hook 비트에 Start·Tick·FixedTick·LateTick이 있거나 `@tick` 인자(`tickDefaults.set`)가 있으면 Unsupported(원인 Error — 이 host는 그 hook을 부르지 않는다. 요청은 Tick·LateTick만 적었지만 Start·FixedTick도 부르는 쪽이 없어 조용히 빠지지 않게 거부한다).
  2. 추적 표 자리 확보(so-D7 — 실패는 OutOfMemory).
  3. VM 실행 중(host 호출 안)이면 spawn 범위를 연다(`BeginSpawnScope` — 상한 초과는 그 오류). 끝에서 닫는다.
  4. `NewObject<Object>(access, type, outer, name)`(WorldOnly 클래스 — Sparks Actor·Component는 여기서 Unsupported). outer 아래 빈 이름은 대표 자식 하나뿐이라 outer가 있으면 이름을 `<Class>_<n>`으로 짓는다(n은 host의 증가 번호, 겹치면 다음 번호로 다시 — 상한 64번, UE `MakeUniqueObjectName` 대응). outer가 없으면 이름 없는 객체다.
  5. `@cvar` 거울(`MirrorCVarFields` — WorldService와 같은 자리).
  6. Construct(fresh) — `$init`만이다(캡처 클래스는 할 일 없음).
  7. `prepare.run`(있으면).
  8. Awake(fresh 거짓 — `$init`을 다시 돌리지 않는다)·Enable(spawning).
  - 정정 근거: 요청 순서(prepare → Awake(fresh))면 캡처하지 않은 클래스의 `$init`이 prepare가 쓴 노드별 값을 초기값으로 덮는다. UE도 노드 instance 값은 template 복제(생성 기본값 뒤)다.
  - 실행 중 Construct를 받도록 `RunLifecycle`의 중첩 허용을 spawn 범위의 Awake·Enable·Construct로 넓힌다(spawn 범위가 이미 "instance 붙이기·`$init`·떼기"를 허용한다 — 29.18절 b-D6 문구 그대로).
  - 실패: 생성 hook(Construct·Awake·Enable)의 fault는 DependencyFailed, 기반 오류는 그 오류(통로가 이미 instance를 뗐다). 거울·prepare·추적 색인 실패는 그 오류. 어느 실패든 원인을 담은 Error 한 줄 뒤 만든 객체를 `RequestDestroy`하고(남은 instance는 회수의 release가 뗀다 — hook은 돌지 않는다) 추적 항목을 빼고 돌려준다.
  - `RuntimeTypeOps.h`의 Construct 설명(게임 hook 계층은 부르지 않는다)에 이 host를 예외로 적는다.
- **hook을 선언할 수 있는 클래스.** Sparks는 수명 hook·event handler를 lifecycle 클래스(Actor·Component·WidgetController·WorldService 파생)에만 허용한다(HookUnavailable). 일반 Object 파생 스크립트 객체(AI 노드 등)는 hook을 선언하지 못하고 재정의 함수(`override fn`)로 엔진과 만난다. 그래도 Sparks 클래스는 기반과 관계없이 Awake·Enable·Disable·Destroy·Construct 비트를 늘 가진다 — 이 host에서 그런 클래스의 Construct는 `$init`, Destroy는 instance 떼기(정지 실행 취소 포함)만 한다. host는 기반을 가리지 않으므로 WorldService 파생 클래스도 만들 수 있고 그때는 선언한 hook이 돈다(service 목록 밖의 instance다).
- **so-D5 파괴 — 수명 진입 안이면 미룬다.**
  - 추적하지 않는 handle(이 host가 만들지 않았거나 이미 파괴됨)은 Warning 뒤 무시한다.
  - runtime 수명 진입 안(`ScriptRuntime::InEntry()` — VM 실행 중 포함)이면 미룬다: 먼저 대기 중 비동기를 취소하고(S3 — 같은 진입이 적용 전에 그 객체의 정지 실행을 재개하지 않게, 지금 조각과 아직 기다려지지 않은 하위 실행은 남는다 so-D9), 객체를 루트로 고정하고(`TryPin` — 할당 없음) 대기 목록에 넣는다(자리는 만들기 때 확보 — 실패 없음). 이미 대기면 할 일 없음. 근거: 그 안의 Disable·Destroy는 통로가 거부한다(WrongContext). 노드 `Receive*` 안의 `StopLogic`이 자기 객체를 파괴해도 호출 동안 산다(AID 14.4절).
  - 적용: runtime의 가장 바깥 진입이 끝날 때(ScriptSession 진입 끝 콜백 — World 지연 변경 적용과 같은 자리) 대기 목록을 요청 순으로 비운다. 적용이 낳은 새 요청은 같은 비우기가 이어서 처리한다(재귀 없음).
  - 즉시 파괴: Enable됐으면 Disable → Destroy(`endReason = Destroyed`) → 추적 항목 빼기 → `RequestDestroy`. hook 오류·fault는 Warning이고 파괴는 계속한다. Destroy hook이 instance를 떼며(Detach) 정지 실행을 `frames` 참으로 취소한다 — S3를 따로 부를 필요가 없다.
- **so-D6 World 끝.** EndPlay(BeginPlay 없이 끝나면 Deinitialize·Unwind)가 service 정리 뒤 남은 스크립트 객체를 끝낸다. 먼저 host와 진입 끝 일을 뗀다(정리 hook이 내는 만들기·파괴는 host 없는 World 경로다). 그다음 추적 표의 역순으로 모두 Disable → 모두 Destroy(`endReason` — service와 같이 Tryout이면 TryoutEnded, 아니면 Quit). 표 순서는 만든 순에서 시작하지만 항목을 빼면 끝 항목이 빈자리로 옮겨 온다(so-D7) — 남은 객체 사이의 정리 순서는 약속하지 않는다(서로 다른 노드의 instance라 의존이 없다). 객체는 World에 남는다(소유자가 쥔다 — 소유자의 뒤 파괴는 host 없는 World 경로). 미룬 파괴는 `RequestDestroy`까지 하고 고정을 놓고 비운다.
- **so-D7 추적 표.** 항목은 `{handle, enabled, queued, pin}`이다. 찾기는 handle → 표 번호 HashMap 색인이다(노드 수천 개에서 만들기·파괴가 O(1) — 빼기는 끝 항목을 옮겨 채운다, 할당 없음). 함수표·hook 비트는 캐시하지 않고 부를 때마다 타입에서 읽는다(R2 revision 교체 뒤에도 맞다 — b2-D5의 캐시 문제가 없다). 추적은 루트가 아니다(GC 수명은 소유자의 강한 참조 — AID87). 소유자가 파괴 없이 놓아 회수된 객체의 항목은 표가 가득 차서 늘리기 전에 걸러 낸다(`GetOuter`가 StaleHandle·Destroyed — 남이 파괴한 미룬 항목도 대기 목록에서 함께 뺀다). 회수된 객체의 hook은 로그 없이 건너뛴다. 대기 목록 용량은 표 용량 이상으로 맞추고 목록 항목은 표의 queued 항목뿐이다(표에서 빼는 길이 목록에서도 뺀다). 색인 넣기는 삭제 칸 정리로 할당할 수 있다 — 실패면 만들기 실패(OutOfMemory)로 되돌린다.
- **so-D8 R2 revision.** 추적 객체의 새 revision이 Start·Tick 계열·`@tick`을 선언하면 Error 한 줄 뒤 그대로 둔다(이 host는 부르지 않는다 — WorldService 관찰자와 같은 꼴). 그 밖은 ScriptSession 관찰자로 넘긴다(일반 Object는 StaleHandle로 할 일 없음).
- **so-D9 S3 `CancelPendingScriptCalls`.**
  - VM: 새 공개 `uint32 VmSession::CancelWaitingCalls(uint32 instance) noexcept` — `CancelExecutions(instance, true)`와 같은 대상(그 instance가 시작한 실행과 그 instance를 `this`로 쓰는 frame이 있는 실행)이되, 정지했지만 부모가 아직 기다리지 않은 하위 실행(지금 조각이 만든 `All`·`Race` 인자 — 대기 묶음에 정지 실행이 없다)은 남긴다. 그것을 취소하면 지금 조각이 이어서 그 묶음을 기다릴 때 끝나지 않는다. 돌려주는 값은 줄어든 정지 실행 수다(부모 묶음으로 번진 취소 포함). 실행 중에도 부를 수 있다.
  - 실행 중인 조각은 취소하지 않는다. 취소는 await 지점에서만이다(SL 6.1절). UE `AbortLatentActions`도 등록된 latent만 지운다. 그 조각이 이 호출 뒤 다시 기다리면 그 실행은 남는다.
  - 실행 중인 하위 실행(`All`·`Race` 인자)의 부모가 취소되면 하위 실행은 부모 없이 끝까지 돈다. 끝의 부모 통지는 대기 세대가 바뀌어 할 일이 없다(`FinishChild`의 DecodeWait — 이미 있는 Race 패배 경로).
  - runtime: `Result<uint32> ScriptRuntime::CancelPendingCalls(ObjectHandle object) noexcept` — handle 변환 실패는 그 오류, 붙은 instance가 없으면 0.
  - host: 오류면 Warning. 추적하지 않는 객체도 받는다(스크립트 객체면 누구든).
- **so-D11 `ScriptRevision`(2026-12-25).** 스크립트를 다시 읽을 때마다 커지는 1부터의 번호다(`World::ScriptRevision`, host가 없으면 0). 함수 본문만 바뀐 reload(R1)는 클래스의 TypeSchema revision을 바꾸지 않는다. 스크립트에 기대어 만든 것이나 한 번만 남긴 로그를 다시 살필 때는 이 번호를 본다. runtime은 확정한 reload를 센다(`ScriptRuntime::ReloadCount`).
- **so-D12 `IsScriptObjectIsolated`(2026-12-25).** 거듭 멈춰(또는 `on Start`·`on Enable`이 멈춰) 격리됐거나 지금 진입이 끝나면 격리할 객체인지다(`VmSession::RefusesCalls`). 격리는 되돌릴 수 없으므로, 객체 하나를 여럿이 함께 쓰는 쪽은 이것을 보고 새로 만든다. 첫 소비자는 능력 효과의 스크립트 규칙이다(Abilities 9.7절). Actor와 Component에도 물을 수 있다. 다시 쓰려고 모아 두는 Actor(능력 연출)는 격리됐으면 버린다.
- **so-D10 시험(`ScriptWorldObjectTests.cpp`, `ScriptObjects_` 접두).** 엔진 기반은 ReflectionTestFixtures.
  - 시험용 fixture는 `ScriptObjectProbe`(재정의 가능 `Ping`, 스크립트가 부르는 `Call`, 정적 `Signal` — 시험 hook)다. 재정의·`$init`·실행 중 만들기·파괴는 Probe 파생 클래스로, hook 순서·handler 취소는 WorldService 파생 클래스로 본다(위 "hook을 선언할 수 있는 클래스").
  - S1: 만든 객체에 `QueryScriptOverride` Overridden·NotOverridden, Registry 밖 객체 NotOverridden.
  - S2 만들기: hook 순서(Construct → prepare → Awake → Enable — 필드 기록), prepare 값이 `$init` 뒤에 남고 `$init`이 한 번만 돎(캡처하지 않는 클래스 — 손 bytecode NeedsInit, 실행 중 만들기 포함), outer, 재정의 호출이 Sparks로 감, Tick·Start·`@tick` 클래스 거부(아무것도 만들지 않음), Sparks 클래스 아닌 타입 InvalidArgument, Awake fault DependencyFailed·객체 파괴 요청, prepare 실패 되돌림, 편집 World·script session 없는 World Unsupported, VM 실행 중(재정의 본문 안) 만들기.
  - S2 파괴: Disable·Destroy 순서, 재정의 본문 안 자기 파괴가 진입 끝까지 미뤄짐(호출 동안 필드 읽기 가능), 두 번 파괴, 추적 밖 Warning, World EndPlay가 남은 객체를 끝냄·그 뒤 파괴는 host 없는 경로, BeginPlay 없는 Shutdown도 끝냄. 회수된 항목 걸러 내기는 GC 회수 시점을 시험이 고정하기 어려워 리뷰로 본다(같은 `GetOuter` 판정은 다른 시험이 덮는다).
  - S3: 그 객체를 `this`로 기다리는 handler 실행 취소(재개 안 됨), 다른 객체의 실행은 남음, 파괴가 대기를 취소함, 실행 중 자기 취소(지금 조각은 계속), 실행 중 자기 파괴가 대기를 그 자리에서 취소함, 아직 기다리지 않은 하위 실행은 남아 `All`이 끝남.

#### 33.12.4 단계

한 묶음(S1–S3)으로 구현·시험·리뷰·빌드 뒤 push하고 Components 세션에 위치·이름을 알린다(AI7a가 이어 받는다).
