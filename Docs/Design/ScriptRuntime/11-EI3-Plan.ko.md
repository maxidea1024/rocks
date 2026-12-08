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
    - 기능 bridge 방침: World만 쓰는 bridge는 ScriptWorld에 둔다. 다른 모듈 의존을 더하는 bridge는 `Script<기능>` 모듈로 따로 둔다(물리 hook은 `ScriptPhysics`, EI4 에셋·Spawn, EI5 입력·Tag). ScriptWorld의 의존이 늘지 않게 하기 위해서다.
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
    | EI3c Delegate C1–C4 | SE-C1–C4(Core `Delegate`·`MulticastDelegate`): 생존 판정을 밖에서 주는 회수 가능 대상(handle generation), `TryAdd`의 상한 compact, 단일 pass compact, `CompactDead`·`Stats`. compact는 할당하지 않는다. Core만 바꾸므로 a·b와 무관하다(순서상 d 앞) |
    | EI3d1 native 이벤트 연결 | SE-R2·W8. host가 Event 참조를 묶는다(`ScriptAssignable` 검사 — EI2g가 미룬 몫). `on Target.Died()`의 발행자는 엔진 객체다. 그 `Event<…>` 필드(`MulticastDelegate`)에 session 연결 항목을 C1 대상으로 넣는다. 엔진 `Broadcast`는 그 자리에서 C++ 구독자를 부르고, Sparks 몫은 `VmSession::Emit` 항목 하나로 기록한다(SL 5.4절 SD78 — 순회 밖이면 다음 단계로 이월·재검증). 연결 해제는 Detach·원천 변경·CloseSession이다. 확장·World·물리 이벤트 slot 표는 그 이벤트를 내는 엔진 기능이 생길 때 더한다 |
    | EI3d2 Sparks 이벤트의 엔진 노출 | Sparks 클래스의 `event`를 엔진 `FieldKind::Event`(`ScriptAssignable`)로 등록한다(ScriptClasses — 지금은 등록하지 않는다). 그러면 C++ 구독자가 연결할 수 있고, Sparks `emit` 항목이 C++ handler에도 전달된다(SL 5.4절 전달 순회). 객체 밖 Event 필드의 저장 형태는 ExternalFieldStorage의 미정 항목과 함께 정한다 |
    | EI3e 엔진 변경 → VM Changed | SE-R7. EI2f11을 이 단계로 옮긴다(05장 표에 표시 — 따로 구현하지 않는다). 스크립트 객체의 엔진 경로 쓰기(Registry 통지)가 VM Changed 자리를 낸다(엔진 batch 하나가 조각 하나 — SL 5.3절). native 필드의 `on Target.Hp.Changed`는 변경 통지 구독(CN 구독 API — 대상 FieldId)으로 잇는다. 계산 속성 `Changed`(B35)는 getter가 읽는 통지 대상으로 구독한다 |
    | EI3f 그 밖의 스크립트 수명 타입 | SE-W4 나머지: Actor 파생 Sparks 클래스의 Actor 순서, `WorldService`(스크립트 서비스), `LevelScript`(LevelScript LD8 순서), World 이벤트 proxy(`on World.X`), 물리 hook(`on TriggerEnter` 등 — EI3a의 물리 이벤트 batch 자리, `ScriptPhysics`). 수명 통로는 b1 것을 그대로 쓰고 타입별 순서만 더한다 |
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
