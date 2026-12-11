# ScriptRuntime 설계 — EI3 World bridge — 하위 단계

## 14. 설계(EI3 — World bridge)

- **EI3 계획(개정 84, 교차 검토 반영):**
  - **목표:** Sparks 스크립트가 World 안에서 돈다. 이를 위해 아래를 잇는다(SparksEngineIntegration 3절 EI3 행, 연동 요구 SE-R2·R7·C1–C4·W1–W4·W8·B8).
    - World 수명 hook(Awake…Destroy)을 VM instance hook(`VmSession::RunHook`)에 잇는다.
    - World 프레임의 정해진 지점에서 스크립트 단계(SL 5.4절)를 연다.
    - 이벤트(`on 경로.이벤트`, `Changed`)를 연결한다.
    - 파괴와 활성 전환을 지연 적용한다.
    - fault가 난 instance를 격리하고, 종료 경로별 hook을 부른다.
  - **UE 대응:**
    - UE에서 BP 클래스는 어떤 `UActorComponent`·`AActor`를 상속하든, 기반 C++ 가상 함수(`BeginPlay`·`TickComponent`·`EndPlay`)가 BlueprintImplementableEvent(`ReceiveBeginPlay`·`ReceiveTick`·`ReceiveEndPlay`)를 부른다. 그래서 BP 수명 이벤트는 기반 타입과 무관하게 닿는다.
    - Rocks도 같다. World의 수명 dispatch가 C++ 가상 함수 뒤에 타입의 외부 instance 수명 통로를 부른다(EI3b1). 이 통로는 Sparks를 모르고, 엔진 기반이 무엇이든 Sparks hook이 닿는다.
    - UE에는 스크립트 단계·발행 큐가 없다(BP 이벤트는 그 자리에서 실행된다). Rocks는 SL 5.4절의 지연 전달을 따른다(UE와 다른 점 — SL SD3).
  - **모듈:**
    - 새 런타임 모듈 `ScriptWorld`(World + ScriptRuntime 의존)에 `ScriptableComponent`, 스크립트 session 소유 객체, World별 단계 연결을 둔다.
    - ScriptRuntime은 World를 모르는 채로 둔다(ReflectionTestFixtures만으로 시험).
    - World는 Sparks를 모른다. World에 더하는 것은 엔진 단계 값(EI3a)과 일반 외부 instance 수명 통로(EI3b1)뿐이다.
    - 기능 bridge 방침: World만 쓰는 bridge는 ScriptWorld에 둔다. 다른 모듈 의존을 더하는 bridge는 `Script<기능>` 모듈로 따로 둔다(EI4 에셋·Spawn, EI5 입력·Tag — 물리 hook은 overlap·hit 발행 자리가 World 모듈이라 ScriptWorld에 둔다, 15장 19.9절). ScriptWorld의 의존이 늘지 않게 하기 위해서다.
  - **소유 계층(검토 필수 1):**
    - SL 9.1절과 종료 표(SD20)에 따르면 travel은 이전 World만 끝내고 session은 유지한다. CloseSession은 Tryout Stop·process 종료 때만 한다.
    - 그래서 ScriptRuntime·VmSession·모듈 적재·클래스 등록은 World 위에 있는 스크립트 session 소유 객체(`ScriptSession` — ScriptWorld)가 가진다. 이 객체는 게임 session 또는 Tryout session 계층이 소유한다.
    - World별 서비스는 그 World의 단계 연결과 bridge만 맡는다. `ScriptSession`은 World 밖 계층 창(outer subsystem 키)으로 찾는다.
    - 지금 host와 session은 Registry 하나에 묶인다(SR-D2). 여러 World(travel 뒤 World, Tryout)가 한 session을 쓰려면 handle의 Registry로 runtime을 찾는 dispatch(EI3g)가 필요하다.
    - 그래서 EI3b–f 동안은 `ScriptSession` 하나가 World 하나의 Registry에 묶인다. 다른 World의 연결은 원인과 함께 거부하고, travel 시나리오는 EI3g에서 연다. 소유 구조는 처음부터 World 위에 두므로 g에서 뒤집을 일이 없다.
  - **하위 단계(의존 순):**

    | 단계 | 내용 |
    |---|---|
    | EI3a World 단계 경계 | SE-W1·W3. 기존 엔진 단계 콜백 장치(`EngineStage`·`RunEngineStage`)에 스크립트 단계 경계 값 넷을 더한다. ScriptInput은 시계 진행 뒤, 시작 처리(`ProcessStarts`) 앞이다. ScriptFixedResume은 고정 step마다 그 step의 Physics tick 앞이다. ScriptResume은 PostPhysics 단계 시작이다(물리 결과·물리 이벤트 batch 뒤, PostPhysics tick 앞 — SL 5.4절 5행). ScriptFrameEnd는 파괴 정리(`FlushDestroys`) 뒤, GC 조각 앞이다. 물리 이벤트 batch 자리(EI3f)는 ScriptResume 앞에 둔다. 일시 정지 계약: ScriptInput·ScriptResume은 pause 중에도 부르고 context.paused를 넘긴다(콜백이 UI 시계 대기만 진행). 고정 step이 0이면 ScriptFixedResume은 없다. 시작 처리·Tick이 pause 중에 도는지는 World 규칙 그대로 적는다. 프레임 끝 정리의 반복 상한·지연 큐 계약은 EngineRuntime 7·8절에 적는다 |
    | EI3b1 수명 통로·단계 | 외부 instance 수명 통로를 둔다. World의 Component·Actor 수명 dispatch가 C++ 가상 함수 뒤에 이 통로를 부른다(Core `RuntimeExternalInstanceOps`에 수명 칸 — Sparks를 모름). ScriptRuntime이 Sparks 클래스 등록 때 그 칸을 채운다. 엔진 기반이 무엇이든(f9d `Gizmo : SubobjectScenePart` 포함) hook이 닿고, 조용히 빠지는 경우가 없다. Tick 등록은 hook(Tick·FixedTick·LateTick)을 선언한 클래스만 한다(빈 tick 없음). 기본 phase는 Tick = PrePhysics, LateTick = LateUpdate이고, full의 `@tick(Phase:, Interval:, Priority:)`를 엔진 `TickSettings`에 대응한다. `ScriptSession`(소유 계층)과 World별 서비스를 둔다. 엔진이 연 진입마다 스크립트 단계를 열고 닫는다: OpenPhase → hook → 전달 → ApplyRequests → FlushFieldWrites. EI3a 경계에서 `Advance`·`FixedStep`·`EndFrame`을 부른다. Awake는 `Initialize` 뒤 Awake hook이다. Start는 준비 대기 동안 Tick을 보류한다. `ScriptableComponent`(ScriptType·ScriptExtensible, SE-W4 component 몫)는 Sparks 전용 C++ 코드가 없는 순수 기반이다 |
    | EI3b2 지연 적용·격리·종료 | session의 활성 전환·파괴 요청을 World에 잇는다: Component(`SetComponentEnabled`·`DestroyComponent`)와 Actor(`SetActorEnabled`·`DestroyActor` — 소유 Actor 파괴 요청 포함). World 파괴 지연을 `SetPendingDestroyQuery`에 잇는다. 격리(SL 8.3절, SE-W3 격리 bridge)는 Tick 해제, 연결·유지 자원 해제, Destroy 때 hook을 다룬다. 종료 경로(World 종료·Tryout Stop·서브 레벨 unload·travel)별 Disable·Destroy 순서와 Teardown 예산(SL 9.3절)을 정하고, 그 뒤 CloseSession 시점을 정한다 |
    | EI3c Delegate C1–C4 | SE-C1–C4(Core `Delegate`·`MulticastDelegate`): 생존 판정을 밖에서 주는 회수 가능 대상(handle generation), `TryAdd`의 상한 compact, 단일 pass compact, `CompactDead`·`Stats`. compact는 할당하지 않는다. Core만 바꾸므로 a·b와 무관하다(순서상 d 앞). **끝(개정 96) — CU3 EV0·EV1b가 먼저 구현했다(13장 16절)** |
    | EI3d1 native 이벤트 연결 | SE-R2·W8. host가 Event 참조를 묶는다(`ScriptAssignable` 검사 — EI2g가 미룬 몫). `on Target.Died()`의 발행자는 엔진 객체다. 그 `Event<…>` 필드(`MulticastDelegate`)에 session 연결 항목을 C1 대상으로 넣는다. 엔진 `Broadcast`는 그 자리에서 C++ 구독자를 부르고, Sparks 몫은 `VmSession::Emit` 항목 하나로 기록한다(SL 5.4절 SD78 — 순회 밖이면 다음 단계로 이월·재검증). 연결 해제는 Detach·원천 변경·CloseSession이다. 확장·World·물리 이벤트 slot 표는 그 이벤트를 내는 엔진 기능이 생길 때 더한다 |
    | EI3d2 Sparks 이벤트의 엔진 노출 | Sparks 클래스의 `event`를 엔진 `FieldKind::Event`(`ScriptAssignable`)로 등록한다(ScriptClasses — 지금은 등록하지 않는다). 그러면 C++ 구독자가 연결할 수 있고, Sparks `emit` 항목이 C++ handler에도 전달된다(SL 5.4절 전달 순회). 객체 밖 Event 필드의 저장 형태는 ExternalFieldStorage의 미정 항목과 함께 정한다 |
    | EI3e 엔진 변경 → VM Changed | SE-R7. EI2f11을 이 단계로 옮긴다(05장 표에 표시 — 따로 구현하지 않는다). 스크립트 객체의 엔진 경로 쓰기(Registry 통지)가 VM Changed 자리를 낸다(엔진 batch 하나가 조각 하나 — SL 5.3절). native 필드의 `on Target.Hp.Changed`는 변경 통지 구독(CN 구독 API — 대상 FieldId)으로 잇는다. 계산 속성 `Changed`(B35)는 getter가 읽는 통지 대상으로 구독한다. 세부는 18절(e1a·e1b·e2 — reload Tick 재등록은 EI6으로) |
    | EI3f 그 밖의 스크립트 수명 타입(15장 19절) | SE-W4 나머지: Actor 파생 Sparks 클래스의 Actor 순서, `WorldService`(스크립트 서비스), `LevelScript`(LevelScript LD8 순서), World 이벤트 proxy(`on World.X`), 물리 hook(`on TriggerEnter` 등 — EI3a의 물리 이벤트 batch 자리, `ScriptPhysics`). 수명 통로는 b1 것을 그대로 쓰고 타입별 순서만 더한다 |
    | EI3g 공유 등록·추적 | 클래스 등록을 TypeRegistry 단위로 공유한다(04장 "알려진 한계"). 여러 Registry(travel 뒤 World·편집기·Tryout World)에 대해 handle의 Registry로 runtime을 찾는 dispatch와 runtime별 캡처를 둔다. travel 시나리오를 연다. Trace 채널 `script`(SE-B8)를 더한다. 편집기 핫 리로드(EI6) 앞에 둔다 |

  - **순서의 이유:**
    - 경계(a)가 있어야 b1이 단계를 연다.
    - b1(통로·단계)이 있어야 b2(적용·격리·종료)를 World에서 시험할 수 있다.
    - b가 있어야 이벤트(d)·Changed(e)를 실제 World에서 시험한다. C1–C4(c)는 d1이 처음 쓴다.
    - f는 b1 통로 위에 타입 순서만 더하고, g는 여러 World가 생기는 편집기 단계(EI6) 앞에서 한다.
  - **EI3 밖:**
    - 에셋 로드·`World.Spawn`(EI4).
    - 입력 action·Tag 등 게임 시스템(EI5).
    - 핫 리로드 적용(EI6), 네트워크·저장(EI7).
  - **시험 방침:**
    - World 모듈 시험의 기존 World 생성 도구에 ScriptWorld 서비스와 `ScriptSession`을 붙인다.
    - 시험 안에서 SparksCompiler로 컴파일한 모듈의 수명 hook·이벤트·단계 순서를 관찰한다. hook이 기록을 남기는 엔진 fixture native와, 실행 기록(`Deliveries`)으로 본다.
    - 시간 의존 없이 `World::Tick` 호출 수로 결정적으로 단언한다.
  - **각 하위 단계는** 시작할 때 이 장에 자기 설계를 적고(교차 검토), 구현 뒤 "구현에서 정한 점"을 더한다.

- **EI3a 설계(개정 85):**
  - **엔진 단계 값 넷(World `EngineStage` — `Count` 앞에 더한다):**

    | 값 | 자리(World::Tick) | 문맥 `phase` | SL 5.4절 |
    |---|---|---|---|
    | `ScriptInput` | 시계 진행 뒤, 시작 처리(`ProcessStarts`) 앞 | PrePhysics | 1 입력 batch |
    | `ScriptFixedResume` | 고정 step마다, 그 step의 Physics tick(`RunPhase`) 앞 | Physics(그 step 문맥 — `fixedStepIndex`·고정 step 길이, `PhysicsSimulate`와 같다) | 4 고정 재개 |
    | `ScriptResume` | PostPhysics 단계 시작, PostPhysics tick 앞(Physics 끝 엔진 단계 `PhysicsResults`·`SkeletalPhysicsFinalize` 뒤) | PostPhysics | 5 물리 이벤트 batch → 재개 |
    | `ScriptFrameEnd` | 파괴 정리와 우회 파괴 복구 정리 뒤, GC 조각 앞 | PreRender | 7 프레임 끝(reload 경계) |

    - 물리 이벤트 batch(EI3f)는 따로 자리를 두지 않는다. `ScriptResume` 콜백 안에서 재개보다 먼저 전달한다(SL 5.4절 5행이 한 스크립트 단계 안의 순서다).
    - 2 Start·3 Tick·6 LateTick은 엔진 단계가 아니다. World의 시작 처리와 tick이 부르는 수명 통로(EI3b1)로 돈다.
    - 7의 Disable·Destroy도 마찬가지로 `FlushDestroys`의 수명 통로로 돈다. `ScriptFrameEnd`는 session `EndFrame`(남은 지연 요청)과 reload 경계 자리다.
    - **우회 복구 정리를 프레임 끝 자리 앞으로 옮긴다(리뷰 must 1).** 지금 Tick은 `FlushDestroys` → `StepGarbageCollection`이고, GC 조각이 우회 파괴 복구(`RepairBypassedObjects`)가 참이면 `FlushDestroys`를 다시 부른다. 그대로 두면 `ScriptFrameEnd`(reload 경계) 뒤 같은 프레임에 Destroy hook이 또 돈다. 복구와 그 정리를 GC 조각에서 떼어 Tick의 PreRender 끝으로 옮긴다: 시스템 상태 갱신 → 파괴 정리 → 우회 복구 → (복구가 있었으면) 정리 → `ScriptFrameEnd` → GC 조각. Settle과 같은 모양이다. 그래서 `ScriptFrameEnd` 뒤에는 그 프레임에 수명 hook이 돌지 않는다.
    - **SL 5.4절과의 차이:** `ScriptFrameEnd`(7행) 안에서 요청한 비활성화는 곧바로 적용되지만 파괴의 Disable·Destroy hook은 다음 프레임 끝 정리에서 돈다(그 프레임 정리는 끝났다). SL 5.4절에 한 줄 적는다.
  - **일시 정지:**
    - 네 값은 pause 중에도 부르고 `context.paused`를 넘긴다. 콜백이 판단한다(SL 5.4절 — 입력 batch와 UI 시계 재개만 진행).
    - 고정 step이 0번인 프레임과 pause 중에는 고정 step이 없으므로 `ScriptFixedResume`이 돌지 않는다. 디버그 단일 스텝 프레임은 한 번 돈다(15.4절 `PhysicsSimulate`와 같다).
    - World의 시작 처리는 pause 중에도 돈다(지금 규칙 그대로). 스크립트 Start를 pause 동안 미루는 일은 bridge(EI3b1)가 한다.
  - **World 상태:** Initialized(BeginPlay 전) 프레임에도 네 값을 부른다. 시작 처리가 Playing에서만 도는 것과 같이 판단은 콜백 몫이다.
  - **`ScriptInput`의 Spawn:** 시작 처리 앞이므로 그 안에서 Spawn한 Actor(BeginPlay 뒤)는 같은 프레임 시작 처리에서 OnStart를 받는다. ER 7.2절 "다음 프레임 시작"은 Spawn 뒤 첫 시작 처리라는 뜻이고 목적은 다른 hook 실행 중 OnStart 재진입을 막는 것이다. `ScriptInput` 콜백이 끝난 뒤 도는 시작 처리는 그 목적에 맞는다(규칙의 예외가 아니라 첫 시작 처리다). 15.4절에 적는다.
  - **콜백 계약:** 기존 엔진 단계와 같다.
    - 자리마다 하나이고, 실패는 그 프레임 Tick 실패로 집계한다(첫 실패를 돌려준다). 실패해도 뒤 자리와 나머지 Tick은 그대로 돈다 — `ScriptFrameEnd`를 건너뛰는 일은 없다(지금 `RunEngineStage` 규칙).
    - 진단 시간은 `engineStageNanoseconds`에 쌓는다.
    - Spawn·Destroy·활성 전환 같은 World API를 부를 수 있다. 다만 `ScriptFrameEnd`에서 요청한 파괴는 다음 프레임 정리 몫이다(그 프레임 정리는 끝났다).
  - **프레임 끝 정리 반복 상한(SE-W3):**
    - 지금 `FlushDestroys`는 정리 hook이 낸 새 파괴를 큐가 빌 때까지 같은 정리에서 처리한다. 스크립트 Destroy hook이 파괴를 계속 내면 프레임이 끝나지 않는다.
    - Tick 안의 정리는 프레임마다 round 64회까지로 한다(SL 5.4절 적용 루프 64회와 같은 수 — 이름 있는 상수 `MaxFrameDestroyRounds`). Tick 안 정리는 둘이다: PreRender 끝 파괴 정리와 우회 파괴 복구 뒤 정리(위에서 GC 조각 밖으로 옮긴 것). 둘이 한 프레임 예산을 나눠 쓴다(첫 정리가 60 round를 쓰면 둘째는 4 round).
    - round 하나는 그 round 시작 때 두 큐(Component·Actor)에 있던 항목만큼이다. 처리 중 더해진 항목은 다음 round로 넘긴다(요청 순서는 그대로다). round 안은 Component 큐 → Actor 큐, 각 요청 순서다. 달라지는 hook 순서 하나: 지금은 Component 큐를 처리하는 중 더해진 Component도 같은 회차, 그 회차 Actor 큐 앞에 처리했으나 이제는 다음 round(그 Actor 큐 뒤)다(구현 리뷰 — 시험으로 단언).
    - 예산을 다 쓰고 남은 항목은 큐에 둔 채 다음 프레임 정리로 넘긴다. 넘긴 프레임마다 `WorldStats::deferredDestroyFrames`를 하나 센다. Warning은 넘김이 시작된 프레임에 한 번(남은 Component·Actor 수)이고, 넘긴 큐가 비면(Tick 정리든 Settle·EndPlay·Shutdown의 상한 없는 정리든) 그 자리에서 Info로 넘긴 프레임 수를 요약한다 — 끝없는 사슬이 프레임마다 경고를 쌓지 않는다.
    - **남은 항목의 안전(리뷰 must 2):** 파괴 요청과 정리 사이 상태는 지금도 한 프레임 안에 있다. 넘김은 그 상태를 프레임 너머로 늘릴 뿐 새 상태를 만들지 않는다.
      - Actor: 레코드가 PendingDestroy다. Tick 등록을 요청 때 뗐고, 시작 처리는 Initialized만 시작한다. 활성 전환(`SetActorEnabled`)은 지금처럼 효과 없이 성공하고 Component 추가는 `Destroyed`로 거부한다.
      - Component(Actor는 살아 있음): 상태가 PendingDestroy(`DestroyComponent`가 바로 바꾼다)이고 Tick 등록을 그때 뗐다. 시작 처리는 Initialized Component만 시작하고(`StartComponent`), `SetComponentEnabled`는 효과 없이 성공한다(지금 규칙). 엔진 이벤트 발행 대상에서 빼는 것은 스크립트 bridge 몫이다(EI3b2 PendingDestroyQuery — 스크립트 hook·handler는 PendingDestroy 대상에 돌지 않는다).
      - GC: 남은 항목은 World 간선(World 루트·Level 배열·Actor `components`)이 붙잡아 회수되지 않는다. 회수는 World 정리가 간선을 끊은 뒤다(7.4절). 우회 파괴 복구 자체는 상한 없이 매 프레임 돌아 대상을 큐에 넣는다(넘기는 것은 큐의 정리뿐이다). 그래서 Level 클러스터 소속이 고아로 남는 일도 없다 — 소속을 떼는 것도 정리이고, 떼지 않은 동안에는 간선이 살아 있다.
    - Settle·EndPlay·`DestroyAllActors`·Shutdown의 정리는 지금처럼 빌 때까지 한다. 종료 경로의 스크립트 hook은 Teardown 예산(SL 9.3절, EI3b2)이 끊는다.
  - **EngineRuntime 문서:** 15.4절 표에 네 자리를 더하고, 7.4절에 정리 상한을 적는다. 22.4절에 이 요청을 기록한다(요청 문서 ScriptRuntime 14절).
  - **시험(World 모듈 시험):**
    - 자리 순서: 입력 → 시작 처리 → PrePhysics tick → (고정 재개 → Physics tick → PhysicsSimulate) × n → PhysicsResults → PostPhysics 시작 자리 → PostPhysics tick → … → 파괴 정리 → 프레임 끝 자리 → GC. 콜백과 component tick이 남기는 기록 순서로 본다.
    - 고정 step 문맥(step 번호·길이), 0번 step 프레임에 고정 재개 없음.
    - pause 중 입력·재개·프레임 끝은 돌고 `paused` 참, 고정 재개 없음, 단일 스텝 한 번.
    - Initialized 프레임에서도 부름, 실패 집계.
    - 정리 상한: OnDestroy hook이 매번 새 Actor를 Spawn·파괴 요청하는 사슬이면 64 round 뒤 다음 프레임으로 넘어가고 계수가 남으며, 다음 프레임에 이어서 처리한다. 사슬이 64 round 안에 끝나면 계수가 없다. 경고는 시작·끝에 한 번씩이다. 끝없는 사슬에서 프레임마다 계수만 는다.
    - 예산 공유: 첫 정리가 60 round를 쓰면 우회 복구 정리는 4 round만 쓰고 넘긴다.
    - 남은 항목: 넘긴 Component(살아 있는 Actor 소속)는 다음 프레임 Tick·시작 처리를 받지 않고 `SetComponentEnabled`는 Enable hook을 부르지 않는다. 넘긴 Actor도 Tick·시작 처리를 받지 않는다. 넘긴 상태에서 전체 GC(`RequestFullCollection`)를 돌려도 회수되지 않고, 다음 프레임 정리 뒤 회수된다. 우회 파괴한 Component·Actor가 예산 부족으로 남은 경우도 같다.
    - 프레임 끝 뒤: `ScriptFrameEnd` 콜백 뒤에는 그 프레임에 OnDestroy가 없다(우회 파괴 복구 정리 포함). 콜백이 요청한 파괴는 다음 프레임 정리에서 처리한다.
    - Settle·Shutdown은 64 round를 넘는 사슬을 끝까지 비운다.
    - 진단 시간: 네 자리의 시간이 `engineStageNanoseconds`에 쌓인다.
    - `ScriptInput`에서 Spawn한 Actor는 같은 프레임 시작 처리에서 OnStart를 받는다.
    - 구현 확인 항목: `EngineStage::Count`가 늘면 `EngineStageName` 이름 표, Count 크기 배열(콜백 표·진단)을 함께 고친다.

- **EI3b1 나눔과 b1a 설계(개정 86):**
  - **나눔(의존 순):**

    | 단계 | 내용 |
    |---|---|
    | b1a World 수명 통로 | Core `RuntimeExternalInstanceOps`에 수명 칸(선언 hook 표지·통로 함수)을 둔다. World 수명 dispatch가 그 칸을 부르고, 선언한 Tick 계열만 Tick에 등록한다. Start 미완료(Pending)면 Tick을 보류하고 `World::CompleteExternalStart`로 푼다. Sparks 없이 World 시험(손으로 채운 함수표)으로 닫는다 |
    | b1b ScriptRuntime 통로 구현 | ScriptRuntime이 Sparks 클래스 등록 때 수명 칸을 채운다: 진입마다 OpenPhase → hook(`RunHook`) → 전달 → ApplyRequests → FlushFieldWrites, Destroy 뒤 Detach(SL 5.1절), 새 spawn Awake 앞 `Initialize`, Start 정지 → Pending과 완료 관찰자, 비활성화로 취소된 Start의 재시작. ReflectionTestFixtures 시험(함수표를 직접 부른다) |
    | b1c ScriptWorld | 새 모듈: `ScriptSession`(ScriptRuntime 소유, World 위 계층), World별 서비스(EI3a 자리에 OpenPhase·`FixedStep`·`Advance`·`EndFrame` 연결, Start 완료 → `CompleteExternalStart`), `ScriptableComponent`. World + SparksCompiler 시험 |
    | b1d `@tick` | 컴파일러가 `@tick(Phase:, Interval:, Priority:)`를 bytecode hook 표에 싣고(형식 올림), 수명 칸의 hook별 Tick 설정으로 엔진 `TickSettings`에 대응한다. 지금 bytecode hook 표는 종류·함수뿐이다 |

  - **Core 수명 칸(b1a):**
    - `ExternalLifecycleHook` 열거: Awake·Enable·Start·Tick·FixedTick·LateTick·Disable·Destroy. `RuntimeExternalInstanceOps::lifecycleHooks`는 그 비트 합(선언한 hook — 기반 사슬 누적)이고 `lifecycle`은 통로 함수다.
    - 호출 인자 `ExternalLifecycleCall`:
      - hook, `deltaSeconds`(Tick 계열).
      - `endReason`(Destroy): Core 의미 열거 `ExternalEndReason`(Destroyed·LevelTransition·RemovedFromWorld·Quit·TryoutEnded)다. World가 `EndPlayReason`을 switch로 옮긴다(값 동기에 기대지 않는다). ScriptRuntime은 World를 몰라도 뜻을 안다.
      - `fresh`(Awake): 값을 decode하지 않은 새 객체면 참이다(ScriptRuntime이 `Initialize`를 부를지 정한다). 실패 정책은 이 표지가 아니라 World의 경로별 규칙이 정한다(아래 표).
      - `spawning`(Awake·Enable): 그 객체를 처음 활성화하는 생성·편입 묶음 안이면 참이다(재활성화면 거짓).
    - 결과 `Result<ExternalLifecycleOutcome>`:
      - `Done`.
      - `Pending`: Start만이다(정지한 Start). 다른 hook의 Pending은 계약 위반이다. World가 Error 로그를 남기고 Done으로 다룬다.
      - `Faulted`: Awake와 `spawning` Enable만이다(SL 5.1절 SD43 — spawn 묶음의 Awake·Enable fault·`try` 실패는 spawn 실패). World가 그 경로의 Awake 실패 규칙으로 다룬다. 그 밖의 hook의 fault는 통로가 스스로 처리하고(격리·보고 — SL 8.3절) `Done`을 돌려준다.
      - Result 오류는 기반 오류(할당 등)다.
    - 등록 검사: hook 비트가 있으면 `lifecycle`과 attach·release가 함께여야 한다. 범위 밖 비트, 비트 없는 `lifecycle`은 `InvalidArgument`다.
    - 부르는 조건: 소유 스레드, Borrow 밖, 그 객체의 attach가 성공한 뒤. 통로 안에서 Registry·World API를 부를 수 있다(엔진 hook과 같은 규칙).
  - **World dispatch(b1a):**
    - 순서: 준비 hook(Awake·Enable·Start·Tick 계열)은 C++ 가상 함수 → 수명 통로, 정리 hook(Disable·Destroy)은 수명 통로 → C++ 가상 함수다. 스크립트 클래스는 C++ 타입의 파생이라 기반 먼저 준비하고 파생 먼저 정리한다(C++ 생성·소멸 순서, SL 5.1절 "기반 hook 먼저"와 같은 방향).
    - UE와 다른 점: UE BP 이벤트는 기반 C++ 함수(`UActorComponent::BeginPlay`·`EndPlay`) 안에서 불린다. 그래서 파생 C++가 `Super`를 어디서 부르느냐에 따라 순서가 바뀐다. Rocks는 World가 순서를 고정한다.
    - **재확인과 짝(리뷰 must 2):**
      - C++ 가상 함수는 Borrow(`With`) 안에서 부르고, 통로는 그 밖에서 부른다. 그래서 C++ hook이 끝난 뒤 상태를 다시 읽고 통로를 부른다.
      - 객체마다 통로 표지 둘을 둔다(Component 멤버·Actor 레코드): `externalAwake`(통로 Awake가 Done), `externalEnabled`(통로 Enable이 Done).
      - Enable은 그 시점에도 `enabledApplied`이고 `externalAwake`일 때만 부른다. Disable은 `externalEnabled`일 때만 부른다. Destroy는 `externalAwake`일 때만 부른다. C++ 쪽 표지(`awake_`)와 따로다.
      - 그래서 C++ `OnEnable` 안에서 자기를 끄면 전환이 다시 들어와 C++ `OnDisable`만 돌고, 통로 Enable·Disable은 둘 다 없다. C++ `OnAwake` 성공·통로 Awake 실패면 정리에서 C++ `OnDestroy`만 돈다.
      - Tick의 통로는 C++ hook 뒤 다시 Playing·활성인지 보고 부른다(C++ `OnTick`이 자기를 파괴·비활성화했으면 없다).
    - **편집 World(리뷰 must 3):** `RunsGameplayHooks()`가 거짓이면 C++ 게임 hook과 같이 통로도 부르지 않는다. 편집기 `on Validate`는 따로다(EI6).
    - **경로별 표(리뷰 rec 1):** dispatch는 World의 Awake·Enable 공통 함수에 두므로 모든 경로가 지난다.

      | 경로 | `fresh` | 실패(Awake·spawning Enable의 Faulted) |
      |---|---|---|
      | `SpawnActor`·`FinishSpawning` | 참 | Spawn 실패(그 Actor 정리 — C++ `OnAwake` 실패와 같다). 묶음 안 Component(선언 subobject·Spawn 전 추가·Actor `OnAwake` 안 추가)의 fault도 Spawn 실패다(SL 5.1절 SD43 — spawn 묶음 graph 전체) |
      | 실행 중 `AddComponent`(Actor가 깨어난 뒤) | 참 | 그 Component 제거(C++ `OnAwake` 실패와 같다) |
      | 레벨 편입 `AdoptLevel` | 거짓 | 그 Component·Actor만 제거하고 보고(엔진 편입 규칙 — SL 5.1절 배치 객체). Component fault는 Actor를 실패시키지 않는다 |
      | Actor 편입 `AdoptActors`(prefab instantiate 포함) | 거짓(값은 템플릿에서 decode) | 그 묶음 실패(편입의 group 실패 규칙). 묶음 안 Component fault도 같다 |
      | 구조 복원 `RestoreActor`·`RestoreComponent`(undo) | 거짓 | 복원의 Awake 실패 규칙 |
      | 복제 spawn | EI7 | EI7 |

    - 묶음 판정(리뷰 must 1): Actor 레코드가 decode되지 않았거나(`SpawnActor`) 실행 중 생성 목록(`spawnedList` — 게임 World `AdoptActors`)이면 spawn 묶음이다. 레벨 배치 객체(decode·배치 목록)는 아니다.
    - Awake: `OnAwake` 성공 뒤 통로 Awake다. Faulted·오류는 위 표의 실패다.
    - Enable·Disable: `OnEnable` 뒤, `OnDisable` 앞이다. `spawning` Enable의 Faulted는 위 표의 실패다(그 객체는 Disable 없이 Destroy만 받는다 — 통로 Enable이 Done이 아니므로).
    - **Start 보류(리뷰 rec 3·4·5):**
      - `OnStart` 뒤 통로 Start가 Pending이면 `startHeld` 표지를 둔다(Actor 레코드·Component 멤버).
      - Tick을 켜는 판단은 술어 하나 `TicksActive` = 활성 적용 && 원하는 Tick 켜짐 && !startHeld로 모은다. 쓰는 지점: 활성 전환(`EnableActor`·`EnableComponent`), `SetActorTickEnabled`·`SetComponentTickEnabled`, 시작 등록(Actor·Component `RegisterTicks`), Tick 설정 다시 맞추기(편집 효과 포함).
      - 원하는 Tick 값은 Actor `tickEnabled_`·Component `tickEnabled_`가 이미 저장한다(`SetTickEnabled`가 쓰고 World에 알린다 — 레코드에 더할 것 없음).
      - 등록 하나를 C++와 통로가 같이 쓰므로 보류 중에는 C++ 기반 `OnTick` 계열도 멈춘다(리뷰 rec 4 — 스크립트 클래스의 Tick은 Start 완료 뒤부터라는 SL 5.1절 규칙이 C++ 기반에도 걸린다).
      - `World::CompleteExternalStart(handle)`가 표지를 지우고 `TicksActive`면 켠다. TickScheduler의 활성 전환은 즉시 반영되므로 완료 뒤 같은 프레임의 다음 해당 단계부터 돈다(SL 5.1절 "완료한 뒤의 첫 해당 tick phase").
      - 계약: 표지가 없는 객체(보류하지 않았거나 이미 완료)는 `InvalidArgument`다(호출자 버그 — 조용히 넘기지 않는다). 파괴 대기·없는 객체는 할 일이 없다(성공).
      - 비활성화로 스크립트 Start가 취소돼도 표지는 남는다. 다시 활성화되면 통로가 Start를 처음부터 다시 돌리고(b1b), 그 완료가 표지를 푼다.
    - **Tick 등록(리뷰 rec 6):**
      - 등록은 C++ 설정과 선언 hook의 합이다(`tick`·`fixedTick`·`lateTick`에 Tick·FixedTick·LateTick 비트를 더한 실효 설정 — 의존 선언의 `InvalidArgument` 판정도 실효 설정). 등록 하나를 C++와 통로가 같이 쓰고, 의존 선언도 그 등록에 걸린다.
      - 판정 비트는 Awake 직전(C++ `OnAwake` 앞) 객체에 담은 값 하나다(리뷰 rec 1 — 실효 설정·Tick 실행·의존 판정이 같은 출처). 타입 revision 교체(reload) 뒤 담은 비트를 갱신하고 Tick을 다시 맞추는 일은 EI3e다.
      - 비트만 있는 hook의 등록은 `tickWhenPaused` 거짓이다. 둘 다 있는 hook은 C++ 설정(phase·interval·priority·`tickWhenPaused`)을 쓰고, 통로는 pause면 부르지 않는다(SL 5.1절 — 스크립트 Tick은 pause 중 없음).
      - 실행에서 C++ 가상 함수는 C++ 설정이 원한 hook일 때만 부른다.
      - b1d에서 `@tick` 설정이 C++ 설정과 다르면 등록을 나눌지 그때 정한다(지금은 같은 설정을 쓴다 — 시험으로 고정).
    - 종료 경로(리뷰 rec 8): Level unload·EndPlay·Shutdown의 정리도 같은 통로 순서다. 우회 파괴는 C++ hook처럼 통로도 없고 release만 있다. LevelScript를 먼저 정리하는 순서는 EI3f다.
    - 다른 엔진 수명 타입(리뷰 rec 7): b1a는 World Actor·Component다. `WorldService`·`LevelScript`는 EI3f, widget controller는 UI 단계다.
    - 통로의 Result 오류(기반 오류)는 Warning(`ExternalLifecycleFailed` — 객체·hook·오류)과 `WorldStats::externalLifecycleFailures`다. Awake·spawning Enable의 오류는 세고 나서 Faulted처럼 위 표의 실패이고, 그 밖의 hook은 Done으로 다룬다(리뷰 rec 2).
  - **시험(b1a, World):** 손으로 채운 수명 칸을 가진 시험 Component·Actor 타입.
    - 순서: Awake·Enable·Start·Tick·FixedTick·LateTick이 C++ 뒤, Disable·Destroy가 C++ 앞. Level unload·EndPlay에서도 같다.
    - 선언하지 않은 Tick 계열은 등록하지 않는다(C++ 설정도 없으면 Tick 항목 0). C++ 설정만 있는 hook은 통로를, 비트만 있는 hook은 C++ 가상 함수를 부르지 않는다. 함께 쓰는 등록의 interval·priority가 C++ 설정과 같다.
    - pause 중 통로 Tick 없음(C++ `tickWhenPaused`여도), 비트만 있는 등록은 pause 중 돌지 않는다.
    - 짝: C++ `OnEnable` 안 자기 비활성화(통로 Enable·Disable 없음), C++ `OnTick` 안 자기 파괴(통로 Tick 없음), C++ 성공·통로 Awake Faulted 뒤 정리(C++ `OnDestroy`만).
    - 경로: Spawn Awake Faulted → Spawn 실패, spawning Enable Faulted → Spawn 실패(Disable 없음), 실행 중 AddComponent Faulted → 제거, 레벨 편입·Actor 편입·복원의 `fresh` 거짓, 재활성화 Enable의 `spawning` 거짓.
    - 편집 World에서 통로 없음.
    - Start Pending: Tick 보류, 활성 전환·`SetActorTickEnabled(true)`·`SetComponentTickEnabled(true)`·편집 효과 Tick 다시 맞추기를 거쳐도 보류, `CompleteExternalStart` 뒤 같은 프레임 다음 단계부터, 표지 없는 객체·중복 완료는 `InvalidArgument`, 보류 중 파괴 뒤 완료는 성공(할 일 없음).
    - Destroy의 `endReason` 옮김(Destroyed·RemovedFromWorld·LevelTransition).
    - 다른 hook의 Pending은 Error 로그와 Done, 통로 오류는 Warning·계수.
    - 등록 검사 거부.
  - **b1a 구현 기록:**
    - 통로 표지는 Actor 레코드(`externalAwake`·`externalEnabled`·`startHeld`·`decoded`·`spawnFaulted`·`externalHooks`)와 Component 멤버(`externalAwake_`·`externalEnabled_`·`externalStartHeld_`·`externalDecoded_`·`externalHooks_`)다. hook 비트는 Awake 때 객체에 담아 Tick 실행이 타입 lease를 잡지 않는다.
    - `decoded`는 `RecordActorBatch`(레벨 편입·Actor 편입·복원 공통)가 Actor와 그 Component에 둔다. 구조 복원(`RestoreActor`·`RestoreComponent`)은 편집 World 전용이라 통로를 부르지 않는다 — 표의 복원 행은 게임 World 복원이 생길 때 그 경로가 같은 표지를 쓴다.
    - `ActivateActor`는 `Result<void>`를 돌려준다(spawning Enable Faulted → 그 Actor 정리와 `DependencyFailed`). `FinishSpawning`이 그 결과를 돌려주고, Actor 편입 구간은 켜기 실패도 깨우기 실패처럼 구간 전체를 정리한다.
    - `EnableComponent`는 spawning Enable Faulted로 그 Component를 제거했을 때만 거짓을 돌려준다(`AdvanceComponent`가 `DependencyFailed`로 옮긴다).
    - Awake·spawning Enable의 Faulted 오류 코드는 `DependencyFailed`다.

- **EI3b1b 설계(개정 87, 교차 검토 반영):** ScriptRuntime이 Sparks 클래스 등록 때 b1a 수명 칸을 채운다. World·ScriptWorld 없이 ReflectionTestFixtures로 시험한다(통로 함수를 직접 부른다).
  - **b1a 보강(같은 단계에서 고친다):**
    - Core `ExternalLifecycleCall`에 `frameIndex`(World 프레임 번호)·`phase`(엔진 계층 단계 번호 — World `TickPhase` 값, Core는 해석하지 않는다)·`paused`(그 프레임이 pause인지 — 디버그 단일 스텝은 pause 아님)를 더한다. World가 Tick 계열은 Tick 문맥에서, Start는 시작 처리의 프레임(`clock_.IsPaused() && !singleStep`, BeginPlay 안은 시계 pause)에서 채운다. 통로가 단계를 나누고 pause를 판단하는 데 호출 순서에 기대지 않게 한다(리뷰 rec 1·3).
    - 통로 Enable이 Result 오류면(중첩 거부 등) Enable이 전달되지 않은 것이다: `externalEnabled`를 세우지 않는다(뒤에 짝 없는 Disable이 없다 — 리뷰 must 4). 생성 Enable이면 지금처럼 실패다.
  - **hook 비트(등록 때 — 기반 Sparks 사슬 누적):**
    - Awake·Enable·Disable·Destroy는 늘 싣는다. hook 함수가 없어도 통로가 할 일이 있다: Awake는 `Initialize`(NeedsInit), Enable·Disable은 VM의 연결 켜기·끄기와 정지 실행 취소(`RunHook`이 hook 함수 없이도 한다), Destroy는 `Detach`.
    - Start·Tick·FixedTick·LateTick은 사슬에 그 hook을 선언한 클래스만 싣는다(빈 Tick 등록·빈 Start 보류 없음).
    - 물리 hook·Validate는 수명 칸이 아니다(EI3f·EI6).
  - **통로 동작(hook별):**

    | hook | 동작 | 결과 |
    |---|---|---|
    | Awake | `fresh`면 `Initialize`(NeedsInit 클래스의 `RunInit`) → `RunLifecycleHook(Awake, spawning)` | fault → `Detach` 뒤 `Faulted` |
    | Enable | `RunLifecycleHook(Enable, spawning)`. Start가 `Wanted`면 이어서 Start를 다시 돌린다(아래) | `spawning` fault → `Detach` 뒤 `Faulted`, 재활성화 fault → `Done`(VM이 격리) |
    | Start | Start 상태 기계 | 즉시 끝 → `Done`, 정지·pause → `Pending` |
    | Tick·FixedTick·LateTick | `RunLifecycleHook(kind, dt)` | fault → `Done`(VM Tick 중지) |
    | Disable | `RunLifecycleHook(Disable)`(VM이 정지 실행 취소·유지 자원 해제·연결 끄기) | fault → `Done`(기록만) |
    | Destroy | `RunLifecycleHook(Destroy)` → `Detach`(SL 5.1절 "반환한 직후 Detach"). 뒤의 release는 instance가 없어 할 일이 없다 | fault → `Done` |

    - **spawn 실패의 Detach(리뷰 must 2):** Awake·spawning Enable이 fault면 `Faulted`를 돌려주기 전에 그 instance를 Detach한다(SL 8.3절 spawn 행 — rollback·발행 폐기·Detach). World 정리가 부르는 통로 Destroy는 instance가 없어 hook을 돌리지 않는다. 같은 묶음에서 Awake·Enable이 성공한 다른 객체는 C++ `OnDestroy`와 같은 규칙으로 Destroy hook을 받는다(깨어난 객체 — World 묶음 실패 정리).
    - **Detach 뒤의 접근(리뷰 must 3):** Destroy 뒤 객체가 회수될 때까지 instance가 없다. 엔진 경로의 읽기·쓰기·subobject 칸 비우기·encode는 `Destroyed`이고, trace는 간선이 없다(VM 저장소가 없다). World의 Component 필드 비우기는 `Destroyed`를 경고하지 않는다(지금 규칙). 저장은 파괴된 객체를 싣지 않는다.
    - `endReason`은 지금 쓰지 않는다(SL `on Destroy()`는 인자가 없다 — 종료 경로별 예산은 EI3b2).
    - `RunLifecycleHook`의 Result 오류(할당 등)는 그대로 돌려준다(World가 Warning·계수, 생성 hook이면 실패 — b1a).
  - **진입 규칙:**
    - **중첩 거부(리뷰 must 4·rec 8):** ScriptRuntime이 먼저 `VmSession::Running()`으로 걸러 실행 중이면 `WrongContext`를 돌려준다(VM `RunHook`을 직접 실행 중 부르면 지금처럼 `InvalidArgument` — host 계약 위반). World는 Warning·계수하고, 생성 hook이면 생성 실패, Enable이면 전달 안 됨이다(위 b1a 보강). SL은 `World.Spawn`의 Awake·Enable만 호출자 조각 안 중첩을 허용하는데 Spawn은 EI4이고 VM 중첩 진입도 그때 정한다. 지금 엔진의 활성 전환·파괴는 스크립트에 노출돼 있지 않다(`enabled`는 ScriptReadOnly, `SetEnabled`·`Destroy`는 ScriptCallable이 아니다) — 스크립트 요청은 EI3b2의 지연 적용으로 간다(SD25).
    - **스크립트 단계(리뷰 rec 1·2):** SL 5.4절의 단계는 World phase 단위다. ScriptRuntime은 "지금 연 단계" 키 하나를 둔다. 통로는 Start·Tick·LateTick 진입의 (`frameIndex`, `phase`, hook 종류)가 그 키와 다를 때만 `OpenPhase`를 부르고 키를 바꾼다. 객체마다 열면 단계당 전달 상한과 이월 반복 판정(연속 60 단계)이 객체 수만큼 어긋나므로 그렇게 하지 않는다.
      - ScriptRuntime의 단계 진입 `OpenStage()`·`Advance(…)`·`FixedStep()`(b1c가 EI3a 자리에서 부른다 — VM 같은 이름의 진입을 감싼다)은 키를 "단계 밖이 연 단계"로 바꾼다. 그래서 그 사이에 낀 Tick·LateTick 진입은 단계를 다시 연다.
      - FixedTick은 열지 않는다. 고정 재개·FixedTick·고정 물리가 한 단계이고(SL 5.4절 4행) `FixedStep`이 연다.
      - Awake·Enable·Disable·Destroy와 Start 다시 돌리기(Enable·`RunWantedStarts` 안)는 단계를 열지 않는다 — 바깥 단계에 속하고 그 진입의 발행은 진입 안에서 전달된다(지금 `RunHook` 규칙).
      - SL 5.1절 "엔진이 연 진입" 문장을 이 규칙으로 고친다(spec first).
    - 진입 끝에 `FlushFieldWrites`(VM 쓰기의 엔진 통지 — EI2d2b)를 부르고, 그다음 완료 관찰자 대기열을 비운다(아래). 통로 진입과 ScriptRuntime 단계 진입(`OpenStage`·`Advance`·`FixedStep`·`RunWantedStarts`·`SettleStarts`)이 모두 바깥 진입이다(구현 — 개정 88). Start 작업 목록·관찰자 대기열은 attach가 instance마다 한 자리를 잡는다(hook 안 할당 없음).
    - `ApplyRequests`는 b1b에서 부르지 않는다. 요청을 내는 native가 없고, 요청을 World에 잇는 일과 시점(단계 끝)은 EI3b2다. VM 자체 정리 경로(`RequestDestroy`·`EndFrame`의 Disable → Destroy → Detach)는 World 통로 Destroy와 겹치면 Destroy가 두 번 돌 수 있다 — b1c가 `EndFrame`을 부르더라도 그 경로는 비어 있어야 하고, EI3b2가 요청을 World 경로로 바꾼다(리뷰 rec 7).
  - **Start 상태 기계(instance별):**
    - 상태: 없음 → `Wanted`(돌려야 함) → `Running`(Start에서 시작한 정지 실행이 남음) → `Done`.
    - World Start 진입: `paused`면 `Wanted`·`Pending`(SL 5.4절 — pause 중 Start 없음). 아니면 `RunLifecycleHook(Start)` 뒤 Start 실행 수가 0이면 `Done`·`Done` 결과, 아니면 `Running`·`Pending`.
    - Disable 진입: `Running`이면 `Wanted`(VM이 실행을 취소했다 — SL "완료 전에 비활성화되면 취소되고 다시 활성화될 때 처음부터"). 이전 실행이 바꾼 필드는 되돌리지 않는다(SD24).
    - Enable 진입(재활성화): `Wanted`이고 `paused`가 아니면 Start를 다시 돈다(위와 같은 판정). Enable 진입의 `paused`는 Start 진입과 같이 World가 채운다.
    - **`RunWantedStarts(paused)`(리뷰 rec 4):** b1c가 `ScriptInput`(시작 처리 앞 — SL 5.4절 Start 행 자리)에서 부른다. pause가 아니면 `Wanted`이고 활성인 instance의 Start를 돈다. pause가 풀린 뒤 첫 프레임의 Start 자리에서 미룬 Start가 돈다.
    - **`SettleStarts()`:** `Running` instance 중 Start 실행 수가 0이 된 것을 `Done`으로 둔다. b1c는 VM 재개 진입(`Advance`·`FixedStep`·`OpenStage`) 뒤에 부른다.
    - 작업 목록(리뷰 rec 5): `Wanted`·`Running` instance만 담은 목록을 두고 그것만 훑는다(1M+ 객체 — 전체 instance를 훑지 않는다). Detach가 목록에서 뺀다.
    - **완료 관찰자(리뷰 rec 6):** World가 `Pending`을 받은 instance가 `Done`이 되면(재개로 끝남, fault로 격리, 다시 돌린 Start가 바로 끝남) handle을 관찰자 대기열에 넣는다. 대기열은 바깥 진입(통로 진입·`RunWantedStarts`·`SettleStarts`)의 끝, VM 실행 밖에서 `SetStartObserver(fn, user)`로 받은 콜백에 넘긴다. b1c는 그 콜백에서 `World::CompleteExternalStart`를 부른다 — Enable 진입 끝이면 World `EnableActor`·`EnableComponent` 안이므로 b1c가 그 재진입을 World 시험으로 확인한다. World Start 진입이 바로 `Done`이면 넣지 않는다(보류가 없다).
    - fault: Start fault는 VM이 격리하므로 `Done`이다(보류를 풀어 C++ 기반 Tick은 돈다 — 스크립트 Tick은 VM이 격리 instance에 돌리지 않는다).
    - Detach(Destroy·release·spawn 실패)는 상태와 대기열 항목을 지운다. reload의 Start 취소·다시 부르기와의 관계는 EI6다.
  - **VM 변경:**
    - **fault 문맥 통일(리뷰 must 1):** `RunLifecycleHook(instance, kind, spawning, scalars…)`을 더한다. spawn 경로 판정은 VM의 `!enabledOnce && !nested_` 대신 넘긴 `spawning`이다(꺼진 채 Spawn한 객체를 나중에 켜는 Enable은 World가 재활성화로 본다 — VM도 격리). 기존 `RunHook`(SparksTestHost·VM 자체 적용 루프)은 지금 판정 그대로다.
    - hook 인자 맞춤: 사슬의 hook 함수마다 선언한 Scalar 매개변수 수만큼만 앞에서 넘긴다(`on Tick()`과 `on Tick(dt: float)`가 한 사슬에 섞일 수 있다). 넘긴 인자가 선언보다 적으면 지금처럼 거부한다.
    - Start 실행 수: 맨 아래 frame이 그 instance 클래스 사슬의 Start hook 함수인 정지 실행(하위 실행 제외)을 instance마다 센다(정지 때 +1, 끝·fault·취소로 놓을 때 -1 — 재개 뒤 다시 정지하면 같은 실행). `StartExecutions(instance)`로 읽는다(O(1)). reload가 쓰는 판정(`VmHookOf(…, Start) == bottom.function`)과 같다.
    - 실행 중 조회 `Running()`.
  - **시험(ReflectionTestFixtures — 통로 함수를 직접 부른다, 구현 `ScriptLifecycleTests`):** SL Start는 준비 대기만 기다릴 수 있어(SD12) 정지하는 Start는 Start hook 자리를 `async fn`으로 바꾼 손 bytecode로 모사하고, NeedsInit은 `$init` 자리를 로그를 남기는 메서드로 바꾼다. 중첩은 스크립트의 엔진 Notify 필드 쓰기 통지(VM 실행 중) 안에서 진입한다.
    - 비트: hook 없는 클래스는 Awake·Enable·Disable·Destroy만, 선언한 Start·Tick 계열이 더해짐, Sparks 기반 사슬 누적.
    - Awake: NeedsInit 클래스의 `fresh`면 `RunInit`이 Awake hook 앞, `fresh` 거짓이면 없음, Awake fault → `Faulted`·instance 없음(그 진입 발행 없음), 뒤 Destroy 통로는 hook 없음.
    - Enable: `spawning` fault → `Faulted`·Detach·뒤 Destroy hook 없음, 첫 Enable이지만 `spawning` 거짓(꺼진 채 Spawn 뒤 켜기) fault → `Done`·격리.
    - Detach 뒤 엔진 경로 읽기·쓰기·subobject 칸 비우기가 `Destroyed`(Sparks 클래스와 그 Sparks component subobject).
    - Start: 즉시 끝 `Done`(관찰자 없음), `await NextTick` → `Pending` → `Advance` 뒤 `SettleStarts`에서 관찰자 한 번, `paused` → `Pending`·hook 안 돎 → `RunWantedStarts(…, false)`가 돌림, pause 중 단일 스텝(`paused` 거짓)은 바로 돎, 정지 중 Disable → 재활성화 Enable이 Start를 처음부터 다시 돌림(바로 끝나면 관찰자가 진입 끝에 한 번), 기반·파생 Start 중 하나만 정지했을 때 실행 수와 완료, Start fault → `Done`.
    - Tick: dt 전달, 한 사슬에 dt 있는·없는 hook, Tick fault 뒤 다음 Tick은 돌지 않음.
    - Destroy: hook 뒤 instance 없음(`Find`), 뒤 release 성공.
    - 단계: 같은 (프레임, phase, 종류) 진입 여럿에 `OpenPhase` 한 번(진단 계수), 프레임·phase가 바뀌면 다시, 사이에 `Advance`가 끼면 다시, FixedTick·Awake·Start 다시 돌리기는 열지 않음.
    - 진입 끝 `FlushFieldWrites`: Tick의 SETF가 엔진 통지로 나감.
    - 중첩: native 호출 안에서 통로 진입 → `WrongContext`.
    - World(b1a 보강): Enable 통로가 오류면 뒤 Disable 통로 없음, 호출 인자 `frameIndex`·`phase`·`paused`(단일 스텝 포함).
    - 진입 끝 통지 재진입(구현 리뷰): 통지 handler 안의 수명 진입이 쓴 스크립트 필드가 같은 바깥 진입에서 통지된다. Start 실행 수: `All`(하위 실행)로 정지한 Start는 1, 재개 뒤 다시 정지해도 1.
    - b1c 몫(World 결합): Sparks Actor와 Sparks Component subobject를 함께 파괴할 때 Component 필드 비우기가 `Destroyed`(instance를 뗀 뒤)를 경고하지 않는다(WorldDestroys `ClearComponentFields`).
    - VM: `RunLifecycleHook` spawning 판정, hook 인자 맞춤, Start 실행 수(정지·재개 뒤 재정지·끝·취소·fault).

- **EI3b1c 설계(개정 89):** 새 런타임 모듈 `ScriptWorld`가 ScriptRuntime을 World에 잇는다. ScriptRuntime은 World를 모르는 채다.
  - **모듈:** `Engine/Source/Runtime/ScriptWorld`(엔진 계층, 공개 의존 Core·ObjectRuntime·World·ScriptRuntime·SparksVm). EngineTests 시험 모듈에 더하고, 시험만 SparksCompiler에 의존한다(SR-D1과 같다).
  - **`ScriptableComponent`(SE-W4 component 몫):** `ROCKS_CLASS(WorldOnly, ScriptType, ScriptExtensible)` Component 파생이다. 멤버·가상 함수 재정의가 없는 순수 기반이다(Sparks 전용 C++ 코드 없음 — 수명은 b1a 통로가 Component 기반에서 잇는다). 안정 TypeId를 등록한다.
  - **`ScriptSession`(소유 계층 — 게임·Tryout session):**
    - 모듈 목록(빌린 `BytecodeModule` — session보다 오래 산다)과, World에 묶였을 때의 `ScriptRuntime`을 가진다.
    - `AddModule(module, reason)`: 묶였으면 바로 `ScriptRuntime::AddModule`·`RegisterClasses`, 아니면 목록에만 넣는다(묶을 때 넣은 순서로 등록한다). 실패는 그 오류와 reason이고 목록에 남기지 않는다. 수명 진입 안(VM 실행 중, 자리 콜백·관찰자·통지 안 — `ScriptRuntime::InEntry()`)이면 `WrongContext`다(등록이 공유 실행 문맥을 쓴다).
    - `BindWorld(world)`: World의 Registry로 runtime을 만들고 목록의 모듈을 등록하며 Start 완료 관찰자를 `World::CompleteExternalStart`에 잇는다. 이미 묶였으면 `InvalidArgument`(원인 로그 — 여러 World는 EI3g). 실패하면 만든 것을 되돌린다.
    - `EndWorld(world)`: 소유 계층이 그 World의 `Shutdown`이 성공한 뒤(Registry가 닫혀 스크립트 객체가 모두 회수된 뒤), World 소멸 전에 부른다. 클래스 등록을 풀고 runtime을 소멸한다(SR-D2 종료 순서). World Subsystem 정리 안에서는 할 수 없다: `Shutdown`은 정리 hook(통로 Disable·Destroy — runtime이 살아 있어야 한다) → Subsystem 정리 → GC 회수(release가 Detach) → Registry 닫기 순서다. 실패: 묶인 World가 아님 `InvalidArgument`, World 상태가 `Destroyed`가 아님(Shutdown 전이거나 중간 실패 — Registry가 열려 있다) `WrongContext`, 등록 해제 `Busy`는 그 오류(모두 원인 로그 — 상태는 그대로라 다시 부를 수 있다).
    - 소멸 때 묶인 runtime이 남아 있으면 Fatal이다(종료 순서 위반 — ScriptRuntime 소멸 규칙과 같다).
    - World를 넘는 session 유지(travel)는 EI3g다. 그때까지 session 하나가 World 하나의 Registry에 묶이고 VM session도 그 World와 같이 끝난다.
  - **World 서비스 `ScriptWorldSubsystem`(WorldSubsystem):**
    - 만드는 World: Game·Tryout 종류만(생성 판정). 편집·미리보기 World의 Sparks 타입 runtime은 EI6·Strata 단계다(편집 World와 Tryout World는 runtime을 공유하지 않는다 — SR-D2).
    - `Initialize`: 바깥 계층 창에서 `SubsystemKeyOf<ScriptSession>()`로 session을 찾는다. 창은 그 키에 `ScriptSession*`을 돌려준다(이 키의 계약 — 게임·Tryout session 계층의 창이 처리한다, 연결은 그 계층이 생길 때). 없으면 `NotFound`(원인 로그 — 서비스를 넣고 session을 주지 않은 설정 오류)로 World 초기화가 실패한다. 찾으면 포인터를 서비스에 두고(창은 정리 단계에서 닫힌다) `BindWorld` 뒤 EI3a 자리 넷에 콜백을 둔다. 자리 등록이 실패하면 둔 자리를 비운다(묶음은 남는다 — 아래 소유 순서).
    - 자리별 콜백(SL 5.4절 표의 자리):

      | 자리 | 콜백 |
      |---|---|
      | `ScriptInput` | `BeginFrame()`(VM 프레임 경계 — 아래) → `OpenStage()`(1 입력 batch — 이월 항목 전달, 입력 이벤트는 EI5) → `RunWantedStarts(context.paused)`(미룬 Start — 시작 처리 앞) |
      | `ScriptFixedResume` | `FixedStep()` → `SettleStarts()` |
      | `ScriptResume` | `Advance(context.deltaSeconds, context.unscaledDeltaSeconds, context.paused)` → `SettleStarts()`(물리 이벤트 batch는 EI3f가 Advance 앞에 둔다) |
      | `ScriptFrameEnd` | b1c는 VM `EndFrame`을 부르지 않는다(VM 자체 정리 경로는 EI3b2가 World 경로로 바꾼다 — b1b 설계). 남은 VM 요청(`PendingRequests`)이 있으면 묶음마다 처음 한 번 Error 로그(개수 — 지금은 요청을 내는 native가 없다, 계약 확인). reload 경계는 EI6 |

    - 콜백 오류는 그 프레임 Tick 실패로 집계된다(EI3a 계약). pause·Initialized·단일 스텝 프레임에도 불리고 판단은 runtime 진입이 한다(pause면 Start 미룸, Advance가 Game 시계 대기를 멈춤). `BeginFrame`·`Advance`는 World 프레임마다 정확히 한 번이라 VM 프레임 수(재개 순서 키, 격리 창)는 World `Tick` 수와 같이 간다(값은 VM 자기 수 — `frameIndex`와 같은 값일 필요는 없다).
    - **VM 프레임 경계(구현 중 발견 — SL 6.1절):** VM은 프레임을 `Advance` 안에서 올리므로, 재개 단계(`ScriptResume` — PostPhysics 시작) 앞에서 등록한 `NextTick`·`Delay(0 이하)` 대기(Start·PrePhysics Tick 등)가 같은 World 프레임의 재개 단계에서 풀렸다. SL은 "다음 프레임의 재개 스크립트 단계"다. `VmSession::BeginFrame()`이 프레임 경계를 열고(프레임 +1), 그 뒤 같은 프레임의 `Advance`는 프레임을 올리지 않는다. 부르지 않으면 `Advance`가 올린다(단독 VM·기존 시험 그대로). `ScriptRuntime::BeginFrame()`(VM 실행 중 `WrongContext`)이 그것을 부르고 ScriptWorld가 `ScriptInput` 첫머리에 부른다. `NextFixedTick`은 그대로다(같은 프레임의 다음 고정 tick이 "다음 고정 tick"이다). 양수 `Delay`도 VM 판정(`frame_ > wait.frame` — 등록 프레임에는 풀리지 않는다)이 그대로라, 재개 단계 앞에서 등록해도 기한과 무관하게 같은 World 프레임에 풀리지 않는다(SL 6.1절 "등록한 프레임의 시계 값 + seconds" — 등록 프레임 뒤의 첫 재개 단계). `BeginFrame`을 `Advance` 없이 두 번 부르면 프레임이 두 번 오른다(부를 때마다 경계 하나 — 빠진 재개 자리는 대기를 늦출 뿐이다).
    - **후속(구현 리뷰):** World registry는 WorldOnly 클래스(Sparks Actor·component)의 기본값 탐침을 그 World의 생성으로만 만들어 레코드 대조(SR-D13)가 돌지 않는다(Info). ScriptWorld가 World 생성 경로로 탐침을 만드는 통로는 EI3b2와 함께 정한다. 묶인 session의 `AddModule`이 링크 뒤 등록에서 실패하면 링크한 모듈은 runtime에 남는다(풀기 API 없음 — 원인 로그, 그 runtime이 끝날 때 놓인다).
    - Start 관찰자: `CompleteExternalStart`의 파괴 대기·회수는 성공이다(World 계약 — Shutdown 정리 hook 중 불려도 성공). 그 밖의 오류(`InvalidArgument` 보류 표지 없음 — bridge 버그, `StaleHandle` 등)는 모두 원인 로그(Error)다.
    - `Deinitialize`: 자리 넷을 비우고 관찰자를 뗀다(뒤의 GC 회수 중 관찰자가 World를 부르지 않는다). runtime은 놓지 않는다(위 `EndWorld`).
  - **소유 순서(계약 — 시험 도구가 따른다):** session 생성 → World 생성(`subsystems`에 서비스, `outerSubsystems` 창이 session을 돌려줌) → `Initialize`(묶음) → `AddModule`(언제든, 수명 진입 밖) → … → `World::Shutdown` → `session.EndWorld(world)` → World 소멸 → session 소멸. World `Initialize`가 실패해도(뒤 Subsystem 실패 — World는 Created로 돌아오고 묶음은 남는다) 소유 계층은 `Shutdown` → `EndWorld`를 밟는다: 실패한 초기화가 만든 Sparks 객체도 Registry 닫기에서 회수되기 때문이다(World 소멸자의 자동 Shutdown에 맡기면 `EndWorld` 자리가 없어 session 소멸이 Fatal이다).
  - **시험(ScriptWorld 모듈 — World + SparksCompiler):** binding schema는 시험이 쓴다(`Actor`·`Component`·`ScriptableComponent` — 등록 ID 펼침). `World::Tick` 호출 수로 결정적으로 단언한다.
    - Sparks component(`ScriptableComponent` 파생)와 Sparks Actor(`Actor` 파생)의 hook 순서가 Spawn·Tick·파괴에서 돈다(필드 기록).
    - 정지하는 Start(손 bytecode — b1b 시험과 같다): Tick 보류 → `ScriptResume` 재개·`SettleStarts` → 관찰자 → `CompleteExternalStart` → 다음 해당 단계부터 Tick.
    - pause 중 Spawn: Start 미룸 → pause를 풀면 다음 프레임 `ScriptInput`에서 돈다. pause 중 단일 스텝 프레임은 그 프레임에 돈다.
    - 재진입: Start 정지 중 Actor 비활성화 → 재활성화(Start가 바로 끝남) → Enable 진입 끝 관찰자가 World `EnableActor` 안에서 `CompleteExternalStart`를 부르고 Tick이 돈다.
    - Start 보류 중 `Shutdown`: 오류·경고 없이 끝나고 `EndWorld`가 성공한다.
    - Sparks Actor와 그 Sparks component subobject(소유 component 필드)를 함께 파괴할 때 Component 필드 비우기의 `Destroyed`가 경고되지 않는다(b1b 넘김 항목).
    - session 없는 World 초기화 `NotFound`, 묶인 session 다시 묶기 `InvalidArgument`, 뒤 Subsystem 실패로 World 초기화가 실패해도 `Shutdown` → `EndWorld` 뒤 새 World에 다시 묶인다, `Shutdown` 전 `EndWorld` `WrongContext`, `EndWorld` 뒤 붙은 instance 0, 묶기 전 넣은 모듈이 묶을 때 등록된다, 편집 World에는 서비스가 없다.
    - 수명 진입 안(Notify 통지 handler) `AddModule` → `WrongContext`.
    - 관찰자의 비-`InvalidArgument` 오류 로그(다른 World handle — `StaleHandle`).
    - 자리 콜백 수: 보통·pause·Initialized 프레임마다 VM 프레임이 하나씩 오른다. 고정 step 대기의 Start는 그 프레임 `ScriptFixedResume`에서 끝난다.
    - VM 프레임 경계: Start의 `NextTick`은 같은 프레임 재개 단계에서 풀리지 않고 다음 프레임에 풀린다, 짧은 양수 `Delay`도 같다, pause 중에는 프레임이 올라도 `NextTick`이 풀리지 않고 해제 다음 프레임에 풀린다, 미룬 Start(`ScriptInput`)의 `NextFixedTick`은 같은 프레임 첫 고정 step에서 풀린다(World 시험). `BeginFrame` 뒤 같은 프레임 `Advance`는 대기를 풀지 않고 다음 `BeginFrame`·`Advance`에서 푼다(ScriptRuntime 시험). Sparks hook(Awake·Tick 계열)은 대기할 수 없어 그 자리 등록 경로는 Start 손 bytecode로만 닿는다.
- **EI3b1d 설계(개정 90 — 교차검증 반영):** full의 `@tick(Phase:, Interval:, Priority:)`를 bytecode hook 표에 싣고, 그 클래스의 Tick 설정 기본값으로 엔진 `TickSettings`(phase·`intervalSeconds`·`priority`)에 대응한다(SL 5.1절 표).
  - **의미 — 클래스 기본값(UE BP 클래스 기본값의 PrimaryActorTick과 같다):** 우선순위는 C++ 생성자 값 < `@tick` < 지연 Spawn 중 호출자가 바꾼 값·C++ `OnAwake` 안 `SetTick*` < 실행 중 `SetTick*`이고, 저장·편집 값(decode)이 `@tick`을 이긴다. 그래서 잠금·충돌 규칙이 없고, 등록·의존 판정·`SetTick*`·`RefreshTicks`가 모두 객체의 `tickSettings` 하나를 출처로 쓴다(hook 비트와 값 출처가 갈리지 않는다).
  - **언어(SL 3.13절 표 개정):**
    - `Phase:`는 `on Tick`에만 쓰고 값은 엔진 OnTick 단계와 같은 `PrePhysics`·`PostPhysics`·`PreRender`다. LateUpdate는 `on LateTick`, Physics는 `on FixedTick`이 맡는다. `on FixedTick`·`on LateTick`의 `Phase:`와 다른 값은 S0623이다.
    - `Interval:`(0 이상)·`Priority:`(int32 범위)는 셋 모두에 쓴다. 단, 엔진 Tick 설정은 객체 하나에 하나라(priority·interval이 모든 hook 공통) **한 객체의 Tick 등록 값은 하나이고 사슬 안에서는 파생이 이긴다**. 한 클래스 사슬의 Tick 계열 hook들이 같은 값(Interval 또는 Priority)에 서로 다른 값을 주면 오류다: 같은 클래스 안이면 컴파일러 S0623(두 번째 attribute 인자), 사슬을 지나면(기반은 다른 모듈일 수 있다) ScriptRuntime 등록이 `InvalidArgument`와 reason이다.
    - 사슬 규칙: 값마다 기반부터 훑어 나중(파생) 지정이 이긴다(파생이 Interval만 정하면 기반의 Phase는 남는다). 기반의 `on Tick`도 등록이 하나라 파생이 정한 값으로 돈다(UE 상속 기본값과 같다).
  - **bytecode(형식 13 → 14):** `BytecodeHook`에 `tickFlags`(bit0 Phase·bit1 Interval·bit2 Priority — 쓴 인자), `tickPhase`(`BytecodeTickPhase` PrePhysics 0·PostPhysics 1·PreRender 2), `tickInterval`(double), `tickPriority`(int32)를 더한다. 표지가 0이면 값 칸은 0이어야 한다. 읽기 검증(`BadTable`): Tick 계열 밖 hook의 표지, Tick 밖 hook의 Phase 표지, 정의 밖 표지 비트·phase 값, 유한한 0 이상이 아닌 interval, 표지 없는 값 칸이 0이 아님. 쿡된 Sparks bytecode 산출물은 저장소에 없다(형식 올림에 다시 만들 콘텐츠 없음 — 확인함).
  - **컴파일러:** hook 항목을 만들 때 그 handler의 `@tick` 인자를 값으로 바꿔 싣는다. 인자 값은 검사와 같은 해석이다(정수·실수 리터럴, 앞의 `-`, 모듈 최상위·import const, 별칭 멤버 const — `TypeChecker::AttributeNumber`가 검사와 값을 함께 낸다). 같은 클래스의 hook 사이 Interval·Priority 다름은 검사가 S0623으로 알린다.
  - **Core 수명 칸:** `ExternalTickPhase`(PrePhysics·PostPhysics·PreRender)와 `ExternalTickDefaults`(지정 표지 `set` — 비트는 bytecode와 같은 뜻, phase, `intervalSeconds`, priority)를 `RuntimeExternalInstanceOps::tickDefaults`에 싣는다(사슬과 hook을 모은 클래스 하나의 값 — 표지 0이면 지금과 같다).
  - **ScriptRuntime 등록:** 위 사슬 규칙으로 `tickDefaults`를 만든다. hook 사이 다름은 reason(클래스·값·두 hook)과 `InvalidArgument`로 등록 실패다.
  - **World(적용 지점):** World 생성 경로가 객체를 공개한 직후, 호출자에게 돌려주기 전·hook 앞에 칸의 지정 값을 객체 `tickSettings`에 쓴다 — `SpawnActorDeferred`(Actor와 선언 subobject), `AddComponent`. Tick의 Phase는 `phase`, Interval·Priority는 `intervalSeconds`·`priority`다. 쓴 결과가 `IsValidTickSettings`를 통과하지 않으면(C++ 설정이 OnTick을 쓰지 않는 객체의 Phase는 그대로 기록되고 판정은 실효 설정이 한다) 그 값을 쓰지 않고 Warning이다. decode로 만드는 경로(Level 로드·그래프 로드·편입)는 쓰지 않는다 — 저장된 값이 이긴다. 편집 World도 같은 생성 경로라 배치할 때 기본값이 들어가 저장된다.
    - 선언 subobject의 C++ 기본값(`InitSubobjectDefaults`)보다 뒤에 쓴다: 지금 C++ 소유자가 Sparks component를 선언 subobject로 둘 수 없고, Sparks 소유 component의 생성 인자는 ReadOnly인 `tickSettings`를 줄 수 없어 겹치지 않는다.
    - 함께 쓰는 등록이라 C++ 기반 `OnTick` 계열도 파생이 정한 phase·interval로 돈다(UE BP 기본값과 같은 방향). 엔진 C++ Component가 특정 단계를 전제해 고정하고 싶을 때의 수단(클래스 메타 "Tick 단계 고정")은 필요해질 때 정한다(메모).
    - 기본값은 생성 시점에 객체 값으로 들어간다(C++ 생성자 값과 같다): 편집 배치·프리팹 template을 저장하면 그때 값이 저장 값이 되고, 뒤에 클래스 `@tick`을 바꿔도 이미 저장된 인스턴스에는 퍼지지 않는다(고치지 않은 인스턴스에 CDO 변경이 퍼지는 UE와 다르다 — 인스턴스별 차이 저장이 생길 때 다시 본다).
    - 무효 결과 경고는 World·타입마다 한 번이다(같은 타입은 생성마다 같은 결과 — 경고에 기본값과 객체 값의 phase·interval). 쓰기는 setter·통지를 거치지 않는 직접 쓰기다(Tick 등록·관찰자보다 앞인 생성 경로 자리라서).
    - interval의 첫 실행은 C++ 설정과 같은 TickScheduler 규칙이다(따로 다루지 않는다). reload의 기본값 변경은 이미 만든 객체를 바꾸지 않는다(EI3e가 정한다 — SL 12.3절의 Tick 설정 재등록).
  - **시험:**
    - 컴파일러(conformance `Attributes`·Codegen golden): 양성 — 세 인자·const·import const·음수 Priority가 hook 항목에 실린다(golden 덤프). 음성 — `Phase: LateUpdate`, `on FixedTick`·`on LateTick`의 Phase, int32 밖 Priority, 같은 클래스 hook 사이 Interval 다름 S0623(인자 없음·두 번 쓰기·음수 Interval은 기존 음성 유지).
    - bytecode: 왕복(값 보존), 읽기 거부(Tick 밖 hook 표지, Tick 밖 Phase, 음수·비유한 interval, 정의 밖 비트·phase, 표지 없는 값).
    - ScriptRuntime: 사슬 파생 우선(기반 Phase + 파생 Interval), 기반만 지정해도 파생 클래스 칸에 실림, 사슬 hook 사이 다름 등록 거부(reason).
    - World(손 함수표 칸): Spawn·AddComponent·선언 subobject에 기본값이 쓰임, 지연 Spawn 중 호출자 `SetTick*`가 이김(쓰기는 공개 직후 — 호출자 앞), decode한 객체는 저장 값 유지, 무효 결과는 Warning·안 씀, 덮은 phase로 의존 선언 판정·`GetTickEffectivePhase`, 실행 중 `SetTick*` 뒤 `RefreshTicks`에도 값 유지.
    - ScriptWorld 통합: Sparks `@tick(Phase: PostPhysics, Interval: …) on Tick`이 그 단계·간격으로 돈다.
