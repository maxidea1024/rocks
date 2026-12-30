# ScriptRuntime 설계 — EI3c·EI3d Delegate·이벤트 연결

## 16. 설계(EI3c·EI3d — Delegate·이벤트 연결)

- **EI3c 확인(개정 96):** SL 5.5절의 Core 변경 C1–C4는 CU3 이벤트 리플렉션이 먼저 구현했다 — C2–C4는 EV0(`ea1fe75b9`), C1은 EV1b(`26645a118`, [이벤트 리플렉션](../EventReflection.ko.md) ED7·개정 4). 이 단계는 코드를 바꾸지 않고 요구와 구현을 대조했다.
  - **C1 생존 대상:** lambda 호출 대상이 `bool IsAlive() const noexcept`를 가지면 그것이 생존 판정이다(`detail::DelegateCallableHasLiveness`). `IsBound`·`ExecuteIfBound`·`MulticastDelegate`의 Broadcast·정리가 본다. 죽은 대상은 불리지 않고(Execute는 약한 대상처럼 Fatal) 다음 정리에서 해제된다. d1의 Sparks 연결 항목(연결 slot·generation key·handler ID — SL 5.5)이 이 대상으로 들어간다. 인라인 용량은 `DelegateInlineBytes`(48 byte)다.
  - **C2 상한:** `TryAdd`는 항목 수가 직전 정리 뒤 남은 수 L의 두 배 + `MulticastCompactSlack`(8)에 닿으면 정리한다. SL 5.5절·SE-C2의 이전 문구("죽은 항목 ≤ L + 8")는 구현과 달랐다 — 생존을 밖에서 판정하면 죽은 수는 훑지 않고 알 수 없으므로 상한은 항목 수에 건다(메모리 ≤ 2L + 8, 비용은 분할 상환 O(1)). 문구를 구현 규칙으로 고쳤다.
  - **C3 단일 pass:** 대상 소멸자를 부르지 않는 안정 분할로 살아 있는 항목을 등록 순서대로 앞으로 모은 뒤, 죽은 묶음을 뒤에서부터 배열에서 떼어 해제한다. 재진입한 제거가 앞쪽 항목을 표시했을 때만 한 번 더 돈다. 배열 끝 제거만 하므로 할당하지 않는다.
  - **C4:** `CompactDead()`(해제 수, Broadcast·제거 중이면 0)·`Stats()`(`MulticastDelegateStats` — 항목·호출될 항목·직전 정리 뒤 남은 수).
  - **시험(Core `DelegateTests.cpp`, 이미 있음):** `MulticastDelegate_CompactKeepsOrder`·`TryAddBoundsDeadEntries`(Broadcast 없이 항목 수 ≤ 2L + 8)·`CompactAllowsReentrantTargets`, C1 생존 대상 시험(IsAlive false → 불리지 않음·한 pass 정리). 코드를 바꾸지 않았으므로 다시 돌리지 않았다.
  - **다음:** EI3d1(native 이벤트 연결).

- **EI3d1 설계(개정 97, 교차 검토 반영):** `on Source.Scored(points)`처럼 엔진 객체의 리플렉션 이벤트 필드(`Event<Args...>` — `ScriptAssignable`, SparksBinding B20)에 Sparks handler를 잇는다. SL 5.5절(연결 저장·해제)·5.4절(전달 순회)·SparksBinding B27(native 발행의 전달)을 따른다.
  - **지금 있는 것:** VM은 연결 표(`Connection` — 발행자 handle·key·구독 instance·handler), 경로 해석(`ResolvePath`), 원천 변경 때 다시 풀기(`Reconnect`), (발행자, key) 대조 전달(`Drain`), host 진입 발행(`Emit`)을 이미 갖는다. 빠진 것은 셋이다. (가) 엔진 `Event` 필드에 session 구독을 거는 통로(`RuntimeEventOps`에 형식 지움 native 구독 연산이 없다), (나) 엔진 선언 Event 참조의 host 묶기(지금 VM은 Event 참조를 host에 묻지 않는다 — EI2g가 `ScriptAssignable` 검사를 미뤘다), (다) 실행 조각 밖 native 발행을 다음 스크립트 단계로 미루는 VM 통로(`Emit`은 실행 밖에서 부르면 바로 전달한다 — 엔진 코드 한가운데서 Sparks handler가 돈다).
  - **나눔:** d1a — 구독 통로·연결 통지·구독 수리·단계 밖 발행 미루기·기본 인자 형식(정수·실수·bool·enum·`string`·객체 참조 `T?`). d1b — native 이벤트 `await`(이벤트 대기도 구독을 연다)와 나머지 인자 형식(엔진 struct·수학 값·Optional·`Soft<T>?`·`Array<T>`). d1a 동안 host는 d1b 형식 인자를 가진 이벤트의 묶기를 거부하고, VM 링크는 host가 묶은 Event 참조의 대기(`await` — 대기 명령)와 `EMIT`(컴파일러가 S0811로 먼저 막는다 — 방어)을 거부한다(원인 글자와 함께 — 모듈 링크가 실패한다, 조용히 멈추거나 C++ 구독자를 건너뛰지 않는다).
  - **d1-D1 형식 지움 구독(ObjectRuntime — `Object/EventOps.h`·`RuntimeTypeOps.h`):**
    - `EventSubscriber { const EventSubscriberOps* ops; void* state; uint64 key; }`, `EventSubscriberOps { alive(const void* state, uint64 key) → bool; deliver(void* state, uint64 key, const void* frame, ErrorCode error); release(void* state, uint64 key); }` — 모두 noexcept. C++ 형식을 모르는 구독자(Sparks host)를 위한 것이다.
    - `RuntimeEventOps`에 두 연산을 더한다. `subscribe(registry, access, publisher, subscriber) → Result<DelegateHandle>`(쓰기 Borrow — 다른 연산과 같은 Registry 오류, `ops` null은 InvalidArgument). `unsubscribe(registry, access, publisher, handle) → Result<void>`(native 구독 handle을 `Event::Remove` — 없으면 NotFound). 기존 `unbind`는 리플렉션 바인딩 전용 그대로다.
    - 항목 대상은 이름 있는 struct(`Event::BoundTarget`과 같은 모양 — `{subscriber, ObjectRegistry*}` 32 byte, `DelegateInlineBytes` 안)이고 Core C1 대상이다(`IsAlive()` = `ops->alive(state, key)` — 죽은 항목은 불리지 않고 다음 정리에서 해제된다). 이동 생성은 원본의 `ops`를 null로 두고 소멸은 `ops`가 있을 때만 `release`를 부른다(Delegate 저장·이동·relocate가 여러 번 옮겨도 release는 하나다). 호출되면 `BindingFrame<Args...>`(발행자 Registry의 ObjectAllocator)에 인자를 한 번 복사하고(ED11 — 깊은 복사) `deliver(state, key, frame, None)`, 복사 실패면 `deliver(state, key, nullptr, 오류)`다.
    - **release 계약:** `subscribe`에 넘긴 구독자마다 `release`가 정확히 한 번 불린다. 성공이면 항목이 없어질 때(Remove·정리·`Event::Clear`·발행자 회수 — 회수가 지연이면 여러 프레임 뒤), 실패면 `subscribe`가 돌아오기 전이다(항목을 만들기 전 실패는 thunk가 직접 부르고, `TryAdd` 실패는 남은 delegate의 소멸이 부른다). 그래서 host는 넘기기 전에 남은 수를 올리고 `release`에서 내린다.
    - 구독자 계약: `alive`·`release`는 할당하지 않고 사용자 코드를 부르지 않으며 같은 Event를 바꾸지 않는다 — `unsubscribe`의 `Remove` 안, `TryAdd` 상한 정리 안에서 다른 항목의 `release`가 재진입한다. `deliver`는 발행 안에서 불리므로 같은 Event의 재진입 규칙(Core)을 따른다. `state`·`ops` 코드는 항목이 남아 있는 동안 살아 있어야 한다(아래 D4).
  - **d1-D2 엔진 Event 참조의 host 묶기(VM 링크·ScriptHost):**
    - VM 링크는 정규 key의 경로가 빈 Event 참조(엔진 선언 — 이 모듈·다른 Sparks 모듈의 이벤트가 아님)를 host `Bind`에 넘긴다(`HostBound`). host가 없으면 거부한다(필드와 같다). 묶음 결과는 `id`와 정규 key(`VmHostBinding::eventKey` — host 저장소의 글자, 링크한 모듈보다 오래 산다)를 쓴다. VM은 그 참조의 `keys_`를 정규 key로 바꾼다 — 대조(`Drain`)가 참조 이름 글자가 아니라 host 정체성으로 맞는다(이름만 다른 두 모듈의 같은 이벤트도 같은 key).
    - ScriptHost `Bind(Event)`: owner TypeId·FieldId(참조의 안정 ID)로 타입과 `FieldKind::Event` schema 필드를 찾는다. `ScriptAssignable`이 없으면 거부("the event is not ScriptAssignable" — EI2g가 미룬 검사), 서술자(`x` + 인자 letter)가 schema `eventParameters`의 Sparks 표기와 다르면 거부, d1b 인자 형식이면 거부("event parameter type <표기> is not supported yet (EI3d1b)"). 같은 (TypeId, FieldId)는 묶음 하나를 같이 쓴다(묶음 표 — `RuntimeEventOps*`·schema 필드·정규 key 글자; 글자는 칸마다 따로 할당해 표가 커져도 옮겨지지 않는다).
    - 가짜 host(SparksTestHost)도 엔진 Event 참조를 받는다(묶음 번호와 자기 저장소의 이름 key — golden의 `emit #n.Event(...)` 진입은 그대로 `Emit`).
  - **d1-D3 연결 통지(VM → host):**
    - `VmHost`에 `OnEventConnected(publisher, binding, key) → Result<void>`(기본 성공)와 `OnEventDisconnected(publisher, binding)`(기본 없음)을 둔다. `Connection`은 연결 당시 묶음 `id`를 갖고(0이면 host 이벤트가 아님) 해제 통지를 그 `id`로 낸다. 연결 하나에 통지 한 쌍이고 host가 센다.
    - 더하기: 배열 용량을 먼저 확보한 뒤 통지하고, 통지가 성공하면 push한다(push는 실패하지 않는다). `OnEventConnected`는 할당 실패만 실패로 돌려준다(그 밖의 상황은 host가 수리 대기로 받는다 — D4). 할당 실패는 `Connect`의 실패다.
    - 지우기: 모든 제거 자리가 한 helper를 지난다 — `Connect`의 사라진 발행자, `Disconnect`(Detach·격리), reload의 handler 삭제·재구성, `CloseSession`, 새 `DisconnectPublisher`(D4). 비활성 표시(Disable)는 항목을 지우지 않으므로 통지가 없다(SL 5.5절).
    - reload: reload 동안 제거 통지는 미뤄 두고(목록), 확정 때 낸다. 더하기 통지는 바로 낸다(실패할 수 있다). 되돌리기는 미룬 제거 목록을 버리고 이번 reload에서 더한 host 연결만 해제 통지한다 — 사본 복원 뒤 host 수와 구독이 reload 전과 같다.
    - 격리: 격리된 Sparks instance가 엔진 Event의 발행자여도 그 연결(묶음 `id`가 있는 것 — 다른 구독자의 연결)은 지우지 않는다(C++가 계속 발행한다 — 격리는 그 instance의 코드만 멈춘다). `Connect`가 격리된 발행자를 건너뛰는 규칙도 Sparks 이벤트에만 쓴다. Detach(파괴)도 발행자 쪽 엔진 Event 연결은 남긴다 — 그 C++ Event는 엔진 객체의 것이고, 발행자 정리(`Clear`)의 `release`가 host 수리로 연결을 지운다(이월 native 항목을 먼저 전달한 뒤 — d1a 리뷰 M1). 구독자 쪽 연결은 Detach가 지운다. 엔진 Event 대기도 같다 — 발행자 Detach·격리(`EndEventWaits`)는 Sparks 이벤트 대기만 끝내고, 엔진 Event 대기는 host 수리의 `DisconnectPublisher`가 이월 항목 뒤에 끝낸다(d1b1 리뷰).
    - host 훅은 VM을 다시 부르지 않는다(연결 갱신은 VM 진입 중이다).
  - **d1-D4 host 구독 표·수리(ScriptRuntime):**
    - (발행자, 묶음)마다 구독 하나다(B27의 두 방식 중 "session마다 이벤트별 native 구독 하나" — 발행 1회가 항목 하나라는 SL 5.4절 규칙이 구조로 지켜진다). 칸: 발행자 handle·묶음·연결 수·`DelegateHandle`·generation·상태(구독 중·수리 대기·없음). 빈 칸은 재사용하고 generation을 올린다. `HashMap<(발행자, 묶음), 칸>`으로 찾는다. 칸 배열은 `subscribe` 전에 늘려 둔다(재진입한 `release`가 칸을 읽는 동안 옮겨지지 않게).
    - 연결 수 0 → 1에서 `subscribe`. 1 → 0에서 generation을 올리고(그 순간부터 `alive` 거짓) 구독 중이면 `unsubscribe`. `unsubscribe` 실패: StaleHandle·Destroyed·NotFound는 정상(이미 갔다), 그 밖(Busy)은 Warning이고 항목은 죽은 채 발행자의 다음 정리에서 해제된다.
    - **수리 대기:** `subscribe`가 Busy면(발행자를 누가 빌림 — 예: C++ tick이 쓰기 Borrow를 쥔 채 Sparks 자식을 Spawn하고 자식 Enable이 연결) 칸을 수리 대기로 두고 연결은 그대로 둔다. `release`가 구독 중인 칸(같은 generation)에 오면(살아 있는 발행자의 `Event::Clear`, 발행자 논리 파괴·회수) 칸을 수리 대기로 바꾼다(release는 수·상태만 만지고 표 HashMap·VM은 만지지 않는다). 수리 대기 칸에 연결이 더해져도 수리 대기 그대로다(1 → 2에서 구독이 조용히 빠지지 않는다).
    - **수리 시점:** 다음 스크립트 단계의 VM 진입 앞(수명 진입의 시작)과 그 진입의 전달이 끝난 뒤. 수리는 칸마다: 발행자가 살아 있고 파괴 대기가 아니면 다시 `subscribe`(Busy면 다음 경계 — 그 사이 발행은 놓친다, 한계), 죽었거나 파괴 대기면 VM `DisconnectPublisher(handle, binding)`으로 그 발행자의 그 이벤트 연결을 통지와 함께 지운다(전달 뒤에 하므로 이월된 마지막 발행 항목 — died 등 — 이 먼저 전달된다). 살아 있는 발행자의 `Clear`가 Sparks 연결을 끊지 않는 것은 SL 5.5절의 삭제 사유(Detach·격리·원천 변경·reload·CloseSession)에 발행자 `Clear`가 없기 때문이다(UE `Clear`는 Blueprint 바인딩도 지운다 — 다른 점, 그 사이 발행은 놓친다).
    - Busy·죽음이 아닌 `subscribe` 오류(WrongThread·WrongContext·ShuttingDown — 계약 위반)는 Error 로그 뒤 칸을 없음으로 두고 연결은 남긴다(다음 수리에서 다시 시도하지 않는다 — 원인 로그가 남는다).
    - **구독 상태 묶음(`state`):** runtime과 따로 할당한다(칸 배열·남은 항목 수·닫힘 표지). runtime이 소멸할 때 남은 구독 칸에 `unsubscribe`를 다시 시도하고 닫힘을 켠다(그 뒤 `alive`는 거짓, `deliver`는 아무것도 안 한다, 칸 배열을 읽지 않는다). 남은 항목이 0이면 바로, 아니면 마지막 `release`가 묶음을 해제한다. 조건: 묶음 allocator와 ScriptRuntime 모듈 코드(`ops` 함수)는 남은 항목의 마지막 `release`(지연 회수 포함)까지 살아 있어야 한다 — 엔진 모듈 내리기는 Registry 종료 뒤다.
    - `CloseSession`: VM 닫기가 모든 연결을 지우며 통지하므로 구독 칸도 모두 비워진다. 구독 중·수리 대기 칸이 남으면 Error(통지 짝이 어긋난 버그 신호)다. release를 기다리는 죽은 항목은 정상이다.
  - **d1-D5 발행 → 항목(B27):**
    - `deliver`: 닫혔거나 칸 generation이 다르면 버린다. frame 칸을 schema `eventParameters` 순서로 VM 값으로 바꾼다 — `RuntimeParameterOps::read`로 `FieldValue`를 읽고 기존 결과 변환 규칙(수 → Scalar, enum → case 번호, 객체 → `ToVm`, 문자열 → 새 `string` 버퍼)으로 bank별 배열을 채운다. 항목은 인자를 깊게 가진다(버퍼는 항목이 참조를 더하고 host는 자기 참조를 놓는다).
    - VM 새 진입 `PostNative(publisher, key, scalars, refs, buffers)`: 실행 중(조각이 부른 `ScriptCallable` 안의 발행 — `running_`)이면 `Emit`의 실행 중 길과 같다(그 조각 깊이 + 1, 같은 루트, 전달은 바깥 진입). 실행 밖이면 inbox에 넣고 전달하지 않는다(항목 일련번호는 넣을 때 붙인다 — d1b 대기의 "등록 뒤 항목" 대조). 다음 `OpenPhase`가 inbox를 큐(기존 이월 항목 뒤)로 옮겨 이월 항목(새 루트·재검증 — 죽은 객체 인자는 null)으로 전달한다. 다른 진입(RunHook 등)의 `Drain`은 inbox를 건드리지 않는다. 그래서 스크립트 단계 밖·전달 순회 뒤(활성 전환·파괴 적용 중) native 발행은 다음 스크립트 단계로 이월된다(SL 5.4절, B27). `CloseSession`은 inbox 항목의 버퍼를 놓고(ReleaseItem) 비운다 — host 표를 지우기 전이다.
    - 상한: inbox는 따로 `MaxNativeInboxItems`(이름 있는 상수 — 262,144)다. 넘으면 새 native 항목을 버리고 센다(`DroppedNativeEvents()`). 큐로 옮긴 native 항목은 스크립트 `emit`·Changed의 큐 상한(`MaxQueuedItems`) 판정에서 빼고 센다 — 엔진 부하가 스크립트 `BudgetExceeded`가 되지 않는다. 실행 중 길의 상한·연쇄 상한 거부도 fault가 아니라 버린 수다(엔진발). host는 스크립트 단계마다 처음 버린 때 Warning 하나를 남긴다(누적 수 포함). SL 5.4절·B27의 "같은 종류를 합치고"는 "버리고 센다"로 고친다 — 인자가 다른 항목은 합칠 수 없다(SD33도 같이).
    - 전달 순회에서 native 이벤트 항목은 Sparks handler만 실행한다(C++ 구독자는 발행 때 이미 불렸다 — 연결 표에는 Sparks 연결만 있다).
    - 비용: 구독자가 모두 비활성(Disable)이어도 발행마다 항목·인자 버퍼를 만든다(host는 활성 여부를 모른다 — 전달이 거른다). 한계로 적는다.
  - **d1-D6 수명 경로:**
    - 구독자 instance가 끝남(Detach·격리): `Disconnect`가 그 구독자의 연결을 지우며 통지 → 마지막 연결이면 구독 해제.
    - 발행자가 끝남: 논리 파괴의 `Event::Clear`(ED8)나 회수가 항목을 지우고 `release`가 칸을 수리 대기로 → 다음 수리가 `DisconnectPublisher`로 연결을 지운다(구독자 Detach까지 연결·예산이 남지 않는다).
    - 원천 변경: `Reconnect`가 사라진 발행자 연결을 지우고 새 발행자 연결을 더한다(각각 통지 — 같은 발행자로 다시 풀면 통지도 구독 변화도 없다).
    - 파괴 대기 발행자: 엔진 `Broadcast`는 발행자를 붙잡지 못해 발행하지 않는다(ED6) — 따로 거르지 않는다.
  - **d1-D7 시험:**
    - ObjectRuntime(`EventTests`): `subscribe`가 C1 대상을 넣고 발행이 frame과 함께 `deliver`를 부른다, `alive` 거짓이면 불리지 않고 정리에서 `release` 한 번, `unsubscribe`·`Clear`·Event 소멸의 `release` 한 번, 이동·relocate를 지나도 `release` 한 번, `TryAdd` 할당 실패 주입·Borrow 실패(Busy·Destroyed)에서도 `release` 한 번(돌아오기 전), 발행 중 앞쪽 C++ 구독자가 `Clear`·`Remove`하면 `deliver` 없음·`release` 한 번, null ops 거부.
    - VM(SparksVm 시험): host 묶음 Event 참조의 연결 더하기·지우기 통지 짝(Connect·Reconnect·같은 발행자 다시 풀기는 통지 없음·Detach·격리는 발행자 쪽 host 연결 유지·CloseSession·`DisconnectPublisher`), reload의 handler 삭제 통지와 되돌리기 뒤 host 수 그대로, `OnEventConnected` 할당 실패, `PostNative` 실행 밖 → 다른 진입이 전달하지 않음·다음 `OpenPhase`에 전달(이월 — 죽은 인자 null), 실행 중 → 같은 진입에서 깊이 + 1, inbox 상한 버림 수·native 폭주에도 스크립트 `emit` 성공, 엔진 Event 참조의 `await`·`EMIT` 링크 거부, 정규 key 교체(이름이 다른 두 참조가 같은 key).
    - ScriptRuntime 묶기(`ScriptExposureTests` 계열): `ScriptAssignable` 없는 이벤트 거부, 서술자 불일치 거부, d1b 인자 형식 거부, 같은 이벤트 묶음 공유.
    - ScriptWorld 통합(`EventBeacon` — ReflectionTestFixtures의 `ScriptAssignable` 이벤트 넷: 정수, 문자열 + enum, 인자 없음, 약한 참조): Sparks 클래스의 원천 필드 `on Source.Scored(amount)` 등이 스크립트 단계 밖 발행은 다음 단계에 한 번, 실행 중(`ScriptCallable` 안) 발행은 같은 진입에 돈다. C++ 구독자가 먼저 불린다. 같은 발행자에 handler 둘·instance 둘이면 엔진 구독은 하나. 원천 필드 변경 → 옛 발행자 구독 해제·새 발행자 구독. 구독자 Destroy·Disable(비활성 동안 전달 없음·구독 유지)·발행자 Destroy(이월 항목 전달 뒤 연결 정리, 이후 전달 없음), 발행자를 빌린 동안의 연결(수리 대기 → 다음 경계에 구독), 살아 있는 발행자 `Clear` 뒤 다음 경계에 다시 구독, World 적용 중 발행이 다음 단계에 전달, 문자열 인자 항목이 CloseSession을 지나도 안전, EndWorld 뒤 남은 구독 0·묶음 해제(시험 allocator 수).
  - **한계(d1a):** native 이벤트 `await`와 d1b 인자 형식은 d1b(그때까지 링크 거부). 수리 대기 동안의 발행은 놓친다. 비활성 구독자의 항목 비용. 확장·World·물리 이벤트 slot 표(SL 5.5절)는 그 이벤트를 내는 엔진 기능이 생길 때(EI3f). Sparks 이벤트의 엔진 노출은 d2.

- **EI3d1a 구현(개정 98):**
  - ObjectRuntime: `EventSubscriberOps`·`EventSubscriber`, `RuntimeEventOps::subscribe`·`unsubscribe`(`detail::MakeEventOps` — `SubscriberTarget`는 이동하면 원본 `ops`를 비우고 소멸 때 `release` 한 번), 등록 검사(둘 다 필수).
  - VM: `VmHostBinding::eventKey`, `VmHost::OnEventConnected`·`OnEventDisconnected`, 연결의 묶음 `id`, 제거 helper(`NoteConnectionRemoved`)·reload 미룬 제거·되돌리기, 격리의 발행자 쪽 host 연결 유지, `PostNative`·inbox(`MaxNativeInboxItems`, `DroppedNativeEvents`, `InboxCount`)·`DisconnectPublisher`. inbox는 `OpenPhase`뿐 아니라 `Advance`·`FixedStep`의 단계 시작에서도 이월 항목으로 옮긴다(셋 모두 스크립트 단계를 연다). 링크는 host 묶음 Event의 `WAITEV`·`EMIT`을 거부한다.
  - ScriptHost: `Bind(Event)`(서술자는 컴파일러와 같은 `x` + 인자 + `>void`), `EventBinding` 표(`EventBindingOf`, 정규 key `EventKeyOf` — 빈 경로와 처음 묶은 이름), `EventArgumentsToVm`, 연결 통지는 `SetEventLinkSink`로 ScriptRuntime에 넘긴다.
  - ScriptRuntime: `detail::ScriptEventLinks`(따로 할당 — 첫 엔진 Event 연결에서 만들고 소멸 때 `Close`) — 칸 상태 Free·Pending·Subscribed·Repair·None. subscribe 동안은 Pending이고 `alive`는 Pending·Subscribed를 산 것으로 본다(TryAdd가 넣기 전에 죽은 대상을 InvalidArgument로 거부하므로 — 수리의 재구독도 같다). 수리는 `OpenStage`·`Advance`·`FixedStep`·수명 단계 열기 앞(살아 있는 발행자만 재구독)과 바깥 진입 끝(재구독, 죽음·파괴 대기는 `DisconnectPublisher`). 진단 `EngineEventSubscriptions`·`EngineEventRepairs`·`DroppedEngineEvents`.
  - 확인한 계약: 발행자의 `RequestDestroy`만으로는 `release`가 오지 않는다 — 논리 파괴의 정리가 `Clear`를 불러야 한다(EventReflection ED8 — World Actor·Component 파괴 정리). 정리 없이 파괴 요청만 받은 일반 객체의 구독은 저장소 회수(Event 소멸자)의 `release`까지 남는다.
  - 시험: ObjectRuntime `EventField_OpsSubscribeReleasesOnce`. ScriptRuntime `ScriptSession_EngineEvent*`(통지 짝·같은 발행자 다시 풀기·Detach·`DisconnectPublisher`·CloseSession, 통지 할당 실패, 정규 key 대조, 실행 밖·실행 중 발행, inbox 상한, reload의 handler 삭제 통지, `await` 링크 거부)·`ScriptEventBind_RefusesAndShares`(ReflectionTestFixtures `EventBeacon`에 엔진 struct 인자 이벤트 `paired`를 더했다 — d1b 형식 거부). ScriptWorld `ScriptWorldEvents_*`(다음 단계 전달·C++ 구독자 먼저·인자 넷·구독 공유·구독자 파괴, 발행자 Clear 뒤 재구독·파괴 전 이월 전달 뒤 정리, Busy 발행자 — encode 고정 — 의 수리).
  - 덜 본 것: 조각 안 발행의 ScriptWorld 통합(VM 시험이 실행 중 길을 본다 — fixture에 발행하는 ScriptCallable이 없다), 비활성 구독자의 전달 없음은 기존 연결 규칙(SL 5.5절) 시험에 기댄다.
  - **리뷰 반영:**
    - M1: 죽었거나 파괴 대기인 발행자의 연결은 그 발행자의 native 항목이 inbox·큐에 남아 있으면 지우지 않는다(`VmSession::HasNativeItems`). 2차 리뷰(must — 죽은 칸 × 항목 수 훑기): 발행자별 전달 전 native 항목 수 표(`nativePending_` HashMap — 발행·inbox 옮기기·버림·전달 시작·CloseSession이 맞춘다, 수 표 할당 실패는 발행을 버린다)로 O(1)이다. 단계가 아닌 수명 진입(Spawn 등)의 끝 수리도 이월 항목을 잃지 않는다. VM `Disconnect`는 isolating 인자를 지우고 언제나 발행자 쪽 host 연결을 남긴다(위 격리 항목).
    - M2: `MoveInbox`도 큐의 native 항목을 `MaxNativeInboxItems`로 제한한다 — 단계마다 전달 상한(`MaxDeliveriesPerPhase`)보다 많이 발행이 이어지면 넘친 inbox 항목은 버리고 센다(`NativeQueuedCount` 진단).
    - VM이 버린 native 항목(상한·옮기기 실패)도 `DroppedEngineEvents`에 더하고 진입 끝에 한 번 경고한다. 묶음 중복 검사는 `FieldId`만 본다(전역 유일 — 파생 타입 owner도 하나). `RuntimeEventOps::subscribe` 주석에 구독자 계약(호출 동안 `alive` 참)을 적는다.
    - 시험: ScriptWorld 발행자 Clear·파괴 뒤 Spawn(단계 아닌 진입)에서 연결 유지 → 다음 Tick 전달 뒤 정리, VM 두 단계 연속 범람에서 native 큐 상한·버림 수.
    - 남긴 것(rec): ObjectRuntime TryAdd OOM·Busy의 release 시험, VM 되돌리기 주입·범람 중 EMIT·통지 부분 실패 시험, World `DestroyActor` 발행자 시험, 수리 칸 목록·묶음 중복 검사 HashMap(지금은 선형 — 묶음 수가 작다).
  - **다음:** EI3d1b(native 이벤트 `await`·나머지 인자 형식).

- **EI3d1b 설계(개정 99):** d1a가 링크에서 거부한 둘 — 엔진 Event의 `await`와 나머지 인자 형식 — 을 연다. 둘로 나눈다.
  - **d1b1 엔진 Event 대기(VM):**
    - 대기는 연결과 같은 host 구독을 쓴다(d1-D4 — (발행자, 묶음)마다 하나). `Wait`에 묶음 `id`(0이면 Sparks 이벤트)와 통지 표지를 둔다. `NewEventWait(publisher, key, binding)`은 대기를 만든 뒤 `OnEventConnected(publisher, binding, key)`를 부르고, 실패(할당)면 대기를 돌려놓고 실패한다(`WAITEV`의 할당 실패 — 기존 길).
    - 해제 통지는 대기마다 한 번이다(표지): 끝남(`CompleteWait`), 취소 표시(`CancelWaitTree`), 돌려받음(`FreeWaitTree` — 모든 대기가 결국 지나는 곳, 실패·Detach·CloseSession·reload 취소 포함). 끝나거나 취소된 대기는 더 받지 않으므로 그 자리에서 구독을 놓는다.
    - `DisconnectPublisher(publisher, binding)`는 그 발행자·묶음의 끝나지 않은 엔진 Event 대기도 실패시킨다(`FailWait` — 발행자 Advance 판정과 같은 결과: 기다리는 실행이 취소된다). 발행자 정리(`Clear`) 뒤 수리가 죽은 발행자를 정리할 때 연결과 대기가 함께 끝난다.
    - 대조는 그대로다: 대기 key는 host 정규 key(링크가 바꾼 `keys_`), "등록 뒤 항목"은 `afterSequence`(inbox 항목은 넣을 때 번호 — d1-D5). 링크의 `WAITEV` 거부를 지운다(`EMIT` 거부는 남는다 — 엔진 Event 발행은 엔진만).
    - 시험(VM — ScriptRuntime 시험 host): 대기 통지 짝(끝남·취소(Race 진 쪽)·Detach·CloseSession), 대기만 있는 발행자도 host 구독 하나, inbox 항목이 다음 단계에 대기를 깨움, 등록 전 항목은 깨우지 않음, `DisconnectPublisher`가 대기를 실패시킴, 통지 할당 실패. ScriptWorld: `await Source.Pinged` 뒤 C++ 발행 → 다음 단계 재개, 발행자 Clear·파괴 → 대기 취소.
  - **d1b2 나머지 인자 형식(ScriptHost):**
    - 대상: 엔진 struct(`st` — struct 버퍼), 수학 값(미러 — Scalar 여러 칸), `Soft<T>?`(Scalar 3칸), `Optional<T>`, `Array<T>`. frame 칸(`ParameterSchema::offset` — `BindingFrame` 배치)을 값 경로 대상(`PathTarget::Value` — struct 결과 읽기 `StructResultBuffer`와 같은 길)이나 `RuntimeParameterOps::read`(`FieldValue`)로 읽어 함수 결과 변환 규칙과 같은 VM 값을 만든다. 형식별 길은 구현 전에 함수 결과 경로(`WriteOutcome`·`StructResultBuffer`·`ReadMathResult`·`WriteOptionalResult`·컨테이너 결과)에서 frame 칸을 받는 helper로 뽑아 공유한다(이벤트 전용 변환을 따로 두지 않는다).
    - 묶기의 d1b 거부(`IsBasicEventParameter`)를 지우고, 함수 매개변수가 받는 형식 표와 같게 한다 — 표는 한 함수(`AppendParameterLetter`)를 함수 묶기와 이벤트 묶기가 같이 쓴다(갈라지지 않게 — d1b 설계 리뷰). 그래서 `Optional<T>`는 단일 값 내부(수·enum·문자열)뿐이고, 강한 참조 멤버가 있는 struct와 컨테이너(`Array<T>` 등)는 함수 매개변수처럼 거부한다(컨테이너는 EI2f6c — 함수 매개변수와 함께 연다. 그때 발행마다 깊은 복사 두 번(BindingFrame·VM 배열)의 비용을 측정 항목으로 둔다).
    - 변환: 수학 값은 frame 칸의 C++ 값에서 성분을 읽고(`MathMirror::fromBox`), 엔진 struct는 frame 칸을 값 경로 대상(`PathTarget::Value`)으로 struct 버퍼를 만들며(`StructBufferOf` — 함수 struct 결과와 같은 image 길), `Optional`은 Scalar [있음, 값] 또는 문자열 Buf(없으면 null), `Soft<T>?`는 Scalar 3칸(`ScalarsOf`)이다.
    - 시험: ReflectionTestFixtures `EventBeacon.paired`(struct)로 묶기·전달, 수학·Soft·Optional·Array 인자 이벤트는 fixture를 더해 본다.
  - 순서: d1b1 → d1b2.
- **EI3d1b1 구현(개정 100):**
  - VM: `Wait::binding`·`noticed`, `NewEventWait(publisher, key, binding)`(WAITEV가 링크 묶음 id를 넘긴다 — 통지 실패는 대기를 돌려놓고 그 실행의 실패), `EndWaitNotice`(끝남 `CompleteWait`·취소 표시 `CancelWaitTree`·돌려받음 `FreeWaitTree`·CloseSession 안전장치에서 한 번), `DisconnectPublisher`가 그 발행자·묶음의 끝나지 않은 대기를 `FailWait`, 링크의 `WAITEV` 거부 삭제(`EMIT` 거부는 남는다).
  - reload: 대기 해제 통지는 미루지 않는다 — reload의 실행 취소는 확정 뒤에만 일어나고(되돌릴 수 없어 연결 뒤에 한다), 대기는 되돌리기가 복원하는 표가 아니다.
  - 시험: ScriptRuntime `ScriptSession_EngineEventAwait`(등록 전 항목 무시, 다음 단계 깨움과 해제, Race 진 쪽 취소의 해제, `DisconnectPublisher`가 실행 취소, 통지 할당 실패, 기다리는 채 CloseSession). ScriptWorld `ScriptWorldEvents_AwaitEngineEvent`(연결과 대기가 구독 하나, C++ 발행이 연결과 대기를 함께 깨움, 발행자 Clear·파괴가 실행 취소·구독 0), `ScriptWorldEvents_AwaitBusyPublisher`(Busy 동안 등록 → 수리 → 그 뒤 발행이 깨움).
  - 덜 본 것: 이미 죽은 발행자에 await(스크립트의 `let s = Source`가 파괴 대기 객체를 null로 보아 대기가 생기지 않는다 — VM `DisconnectPublisher` 시험이 실패 경로를 본다). 끝난 대기의 해제를 진입 끝에 모으는 최적화는 하지 않는다(같은 단계 다시 await의 subscribe·unsubscribe 반복 — 비용 작음).
  - 리뷰 반영: `EndEventWaits`는 `binding != 0` 대기를 건너뛴다(Sparks 발행자의 Detach·격리가 이월 항목 전에 대기를 실패시키지 않게). `DisconnectPublisher`는 `FailWait`가 그대로 둔 대기(기다리기 전·부모가 이미 끝남)를 취소 표시하고 구독을 놓는다. 진단 `NativePendingPublishers`(다 전달하면 0). 시험: Sparks instance 발행자 Detach 뒤 이월 항목이 대기를 깨움, 범람 뒤 다 전달하면 수 표가 빔. 남긴 것: reload 확정 뒤 취소 순서를 엔진 Event 대기의 host 수로 고정하는 시험.
  - **다음:** EI3d1b2(나머지 인자 형식 — 형식 표를 함수 매개변수와 한 함수로 공유, 컴파일러 양성·음성·golden 시험, `Array<T>` 인자 복사 비용은 한계로 적는다).
- **EI3d1b2 구현(개정 101):**
  - ScriptHost: `AppendParameterLetter`(함수 묶기·이벤트 묶기가 같이 쓰는 형식 표 — `IsBasicEventParameter` 삭제), `EventArgumentsToVm`이 수학 값(`fromBox` → `SlotsFromValues`), 엔진 struct(`StructBufferOf` + `PathTarget::Value`), Optional(문자열 Buf·null, 수 [있음, 값]), Soft(`ScalarsOf` 3칸)를 바꾼다.
  - fixture: EventBeacon에 `moved`(Vec3d)·`limited`(`Optional<int32>`)·`noted`(`Optional<String>`) — `paired`(struct)는 d1a부터 있었다. Soft 인자 이벤트는 두지 않는다 — fixture 모듈(Core)에 에셋 타입이 없어 메타 컴파일러가 `Soft<T>`를 거부한다(RMC2602). Soft 변환은 필드·함수와 같은 `ScalarsOf` 길이라 그쪽 시험에 기댄다(덜 본 것).
  - 시험: ScriptRuntime `ScriptEventBind_RefusesAndShares`(struct·수학·Optional 묶임, struct를 수로 쓴 서술자 불일치), ScriptWorld `ScriptWorldEvents_WideArguments`(struct 노출 멤버만, vec3 성분, Optional 있음·없음 — 수·문자열), 컴파일러 `SparksRules_WideEventHandlerTypes`(양성 넷, 음성 넷 — S0810이 schema 타입 `Pair`·`vec3`·`int32?`·`string?`을 알려 준다).
  - 리뷰 반영: struct 인자의 값 형식 lease·host 배치 번호는 묶을 때 한 번 받아 `EventBinding`에 둔다(발행마다 찾지 않는다). 덜 본 것: Soft 인자 전달(위), 컨테이너 인자 거부의 음성 시험(fixture에 컨테이너 인자 이벤트가 없다 — EI2f6c 때 함께), 이월된 struct 인자 안의 약한 참조는 null로 바꾸지 않는다(Ref bank만 — 스크립트가 읽을 때 생존 관찰(`IsVisible`)이 죽은 객체를 null로 본다).
  - **다음:** EI3d2.

## 17. 설계(EI3d2 — Sparks 이벤트의 엔진 노출, 개정 102)

목표: Sparks 클래스의 `event`를 엔진 `FieldKind::Event`(`ScriptAssignable`)로 등록한다. C++ 엔진 코드가 연산표(`RuntimeEventOps::subscribe`)로 구독하고 도구·UI가 리플렉션 바인딩(`bind` — 대상 + FunctionId)을 걸 수 있으며, Sparks `emit`이 그 구독자에게도 전달된다. UE의 Blueprint `Event Dispatcher`(BlueprintAssignable 멀티캐스트 delegate 변수)에 대응한다.

- **d2-D1 정체성:** Sparks 이벤트도 FieldId를 받는다. 패키지 manifest의 `field` 종류이고 이름 키는 필드와 같은 `<패키지>/<모듈>.<클래스>.<이벤트>`다(엔진 이벤트 필드가 FieldId 공간이다 — 같은 클래스의 필드·이벤트 이름은 이미 겹칠 수 없다). 컴파일러의 안정 ID 맞춤(`CheckStableIds`)이 클래스 이벤트를 필드와 같은 규칙(S1005–S1008, 발급 대기, `@formerly`)으로 맞추고, bytecode `BytecodeEvent`에 `id`(발급 대기면 0)를 둔다(형식 버전을 올린다). 확장 이벤트(`event Actor.Pushed(...)` — 다른 타입에 붙인 이벤트)는 노출하지 않는다(주인 클래스의 schema가 아니다 — 지금 그대로 VM 이벤트). 클래스 이벤트에 `@formerly`를 둘 수 있다(필드와 같은 rename 규칙). 발급 대기(id 0) 이벤트는 발급 대기 필드와 같이 처리한다(d2c에서 필드 규칙을 그대로 따른다).
- **d2-D2 연산표 문맥(Core):** `RuntimeEventOps`의 thunk는 필드 문맥이 없어 런타임 타입이 이벤트마다 다른 함수를 만들 수 없다. 객체 밖 필드(ExternalFieldStorage XF-D4)와 같은 방법으로 thunk마다 첫 인자 `const RuntimeEventOps& self`를 더하고 `const void* context`를 둔다. 생성 thunk(`detail::MakeEventOps`)는 무시한다. 하위호환은 두지 않는다(생성 템플릿·호출자를 같은 커밋에서 바꾼다).
- **d2-D2b frame 배치 함수(Core, 리뷰 M2):** 리플렉션 바인딩은 `FrameLayout` digest가 같아야 부른다(ED5). 배치 규칙(칸 정렬, 뒤의 `ErrorCode` 칸, 전체 정렬 — 지금은 constexpr `BindingFrameShape::Compute`뿐)을 런타임 함수 `ComputeFrameLayout(칸 크기·정렬 목록)`로도 두고 constexpr 판과 같은 규칙 하나를 공유한다(두 벌 계산 금지). 시험: 같은 형식 목록에서 `FrameLayoutOf<Args...>()`와 digest가 같다.
- **d2-D3 형식 지운 이벤트 상태(Core):** `Object/FrameEvent.h`의 `FrameEvent`. `Event<Args...>`와 같은 의미(ED2·ED4·ED6–ED8·ED24)를 발행 frame 위에서 형식 없이 한다.
  - 항목: native 구독(`EventSubscriber` — d1의 형식 지운 구독자), 리플렉션 바인딩(`FunctionBinding::CreateWithLayout` + frame 호출), 미해결 레코드. 호출 순서는 섞인 등록 순서이고, 같은 (대상, 함수) 쌍은 `AlreadyExists`, 죽은 대상의 바인딩은 죽음 표시, 발행 중 추가·제거는 Core 규칙이다. 상태는 첫 구독에 할당한다(구독 없는 객체 비용 없음 — ED13).
  - 발행 `TryBroadcast(registry, access, publisher, frame)`: 발행자를 붙잡고(파괴 요청·생성 중이면 발행 안 함), native 구독은 `deliver(frame)`, 리플렉션 바인딩은 frame으로 부른다. frame 배치는 상태를 만들 때 받은 `RuntimeEventOps`(construct·destroy·parameters·frameLayout)다.
  - `Event<Args...>`를 이 위로 옮기지 않는다(생성 이벤트의 typed delegate 비용을 바꾸지 않는다). 같은 시험 표를 두 구현에 돌린다.
- **d2-D4 등록 규칙(Core):** XF-D5의 Event 거부를 "`context`가 없는 Event"로 좁힌다(ExternalFieldStorage·EventReflection 문서에도 같은 문구 — 이벤트 필드에 `RuntimeFieldOps`가 없다는 ED15 규칙과 순서 규칙(상속 포함)은 객체 밖 이벤트에도 그대로다). 객체 밖 Event 필드는 `RuntimeEventOps::context`가 있는(host 연산표) 이벤트다 — 그 타입은 instance hook이 있어야 하고(객체 밖 필드와 같은 조건), 연산표 수·순서 규칙(ED15 — 상속 이벤트 포함)은 그대로다. 등록은 그 이벤트의 `eventParameters`·`parameters`·`frameLayout`을 다른 이벤트처럼 깊게 복사한다(지금 Core 등록이 `frameLayout`까지 복사하는지 d2b에서 확인한다). host thunk의 발행자 해석은 ED16과 같다(바꾸는 연산은 쓰기 Borrow, 발행은 읽기 Borrow를 쥔 채).
- **d2-D5 host 저장(ScriptRuntime):** Sparks 클래스 등록(`ScriptClasses`)이 자기 이벤트마다 schema 이벤트 필드(`ScriptAssignable`, `Params` = Sparks 매개변수 이름)와 `RuntimeEventOps`(context = 클래스 레코드의 이벤트 항목)를 기반 이벤트 뒤에 붙인다.
  - 발행 frame 배치는 host가 매개변수 형식마다 칸 크기·정렬(`RuntimeParameterOps::value`의 size·alignment — `FrameSlot<T>`는 T와 같은 크기·정렬)을 모아 d2-D2b의 Core 함수로 계산한다. 값 연산(ValueType → `RuntimeParameterOps`)은 객체 밖 필드가 쓰는 형식별 표(`MakeExternalFieldOps<T>`와 같은 분기)를 재사용하고, 엔진 struct는 struct 레코드의 값 연산(read·write null — RuntimeTypeOps 규칙)이다. 형식 표는 d1b2의 `AppendParameterLetter`와 같다(엔진에서 나타낼 수 없는 Sparks 형식 — Sparks struct·enum·컨테이너 — 의 이벤트는 노출하지 않고 VM 이벤트로 남긴다, 원인 로그 없이 문서 규칙).
  - instance 레코드에는 포인터 하나만 두고, 이벤트 상태 배열(`FrameEvent` — 클래스 이벤트 수만큼)은 첫 subscribe·bind 때 만든다(구독 없는 1M instance에 할당 없음 — ED13과 같은 이유, 리뷰 rec). 논리 파괴(Sparks `Destroy` hook 뒤 — Detach 경로)에서 `Clear`하고(ED8), release에서 해제한다.
- **d2-D6 전달 시점(VM·host, 리뷰 M1로 고침):** C++ 구독자는 `EMIT` 실행 때 **동기로** 부르고, Sparks handler 몫만 지금처럼 큐에 넣는다. 엔진 이벤트의 "C++ 구독자는 발행 때 바로, Sparks handler는 큐로"(ED6·ED11·B27)와 같은 대칭이다. (Drain 때 부르면 이월 사이 발행자가 파괴 요청되어 C++ 쪽만 died류 이벤트를 잃고, 구독자 안의 흔한 반응인 Sparks Actor Spawn이 재진입 거부에 걸린다.)
  - VM은 링크 때 클래스 이벤트마다 host 노출 여부(host 묶음 번호)를 받아 두고, 노출된 이벤트의 `EMIT`에서 host 훅 `OnScriptEventEmitted(publisher, 이벤트 번호, 인자 레지스터)`를 큐에 넣기 **전에** 부른다. host는 instance의 상태 포인터가 null이거나 그 이벤트 구독이 없으면 바로 돌아간다(frame 없음). 있으면 frame을 만들어(construct → VM 값을 엔진 값으로 — 함수 인자 변환 `ReadArgument`와 같은 길 → 칸 쓰기) `FrameEvent::TryBroadcast` 뒤 destroy한다.
  - 재진입: 이 호출은 Sparks의 native 함수 호출(`ScriptCallable`)과 같은 자리이고 같은 재진입 규칙이다 — 그 안의 Spawn·Destroy·엔진 이벤트 발행·Sparks 호출은 native 호출 안과 같이 동작한다(b2 지연, d1의 실행 중 길). 비용은 발행한 조각의 예산에 들어가고, 연쇄(구독자 → Sparks 호출 → emit → 구독자) 깊이는 native 호출 중첩 상한을 그대로 따른다.
  - Sparks 쪽 연결(`on Source.Fired`)은 지금처럼 VM 연결이다(엔진 구독을 거치지 않는다). 다른 모듈의 `on Other.Fired`는 key 경로가 비지 않은 VM 이벤트라 d1 엔진 Event 묶기(`path.IsEmpty()`)를 거치지 않으므로 두 번 전달되지 않는다.
- **d2-D6b 엔진 쪽 발행(리뷰 M3):** 엔진 코드·도구가 연산표 `broadcastFromFrame`으로 Sparks 이벤트를 발행하면 C++ 구독자를 바로 부르고, Sparks handler에도 VM `PostNative`(발행자, 그 이벤트의 Sparks 정규 key — 값은 d1 엔진 Event와 같은 frame → VM 변환)로 전달한다(UE Event Dispatcher의 `Call`에 대응 — 어느 쪽이 발행해도 받는 쪽이 갈라지지 않는다).
- **d2-D7 저장·도구:** 리플렉션 바인딩 저장(ED19–ED21)·에디터 보존(ED24)은 연산표 `bindings`·`keepUnresolved`로 이미 형식 없이 돈다. `FrameEvent`가 이를 구현하므로 Sparks 이벤트의 바인딩도 같은 길로 저장된다(시험은 한 번 왕복).
- **단계:**
  - d2a 정체성: 컴파일러 안정 ID(클래스 이벤트), bytecode `BytecodeEvent.id`(형식 버전), VM 읽기. 시험: 컴파일러 양성·음성(S1005·S1007·S1008)·golden, bytecode 왕복.
  - d2b Core: `RuntimeEventOps` self·context, 런타임 frame 배치 함수, `FrameEvent`, 등록 규칙(객체 밖 이벤트). 시험: 배치 digest가 constexpr 판과 같음, FrameEvent를 Event 시험 표로(구독·바인딩·중복·죽은 대상·발행 중 변경·Clear·Compact·미해결·release 한 번), 등록 거부(hook 없음·순서).
  - d2c ScriptRuntime 등록·저장: 이벤트 필드·연산표·frame 배치, instance 상태, 논리 파괴 Clear. 시험: 연산표 subscribe·bind·bindings·저장 왕복, 노출하지 않는 형식.
  - d2d 전달: VM `EMIT` 훅·변환·엔진 쪽 발행. 시험: emit 때 C++ 구독자가 바로(인자 형식별, Sparks handler보다 먼저), 리플렉션 바인딩 호출, 구독 없으면 frame 없음, 구독자 안의 Sparks Actor Spawn이 동작, 연쇄 상한, `broadcastFromFrame`이 Sparks handler에도 전달, 상속한 Sparks 기반 클래스의 이벤트 순서(기반 먼저).
  - 리뷰 반영(교차검증): M1 전달 시점(Drain → `EMIT` 동기), M2 Core 배치 함수 하나, M3 엔진 쪽 발행이 Sparks handler에도. rec: 상태 배열 지연 할당, XF-D5 문구, 발급 대기 이벤트, 재쿠킹은 필요 없음(Sandbox TestContent에 Sparks bytecode가 없다 — 형식을 올리면 golden·fixture manifest만 같은 커밋에서).

### 17.1 d2a 구현(개정 103)

- 컴파일러: `CheckStableIds`가 class 이벤트를 `field` 키(`<패키지>/<모듈>.<클래스>.<이벤트>`)로 맞춘다(발급 대기·`@formerly`·S1005·S1007·S1008이 필드와 같다). `@formerly`는 class 이벤트에 둘 수 있고(attribute 자리 `ClassEvent`) 확장 이벤트에는 둘 수 없다(S0621).
- bytecode 형식 15: CLAS 이벤트 항목에 FieldId(u64 high·low — 발급 대기면 0)를 더한다. verifier의 모듈 안 ID 유일성 검사가 클래스·필드·이벤트를 함께 본다. 덤프는 0이 아닌 ` id <hex>`.
- 시험: `SparksStableIds_ClassEventsAreFields`(발급 대기, manifest로 푼 ID와 rename, 덤프, 파일 왕복, 이벤트 ID가 클래스·필드·다른 이벤트와 겹치면 거부, S1005·S1007·S1008, 확장 이벤트 `@formerly` 거부).
- 재쿠킹: 필요 없다(Sandbox TestContent에 Sparks bytecode가 없다).
- 리뷰 반영: 시험 보강(클래스 둘 — 뒤 클래스 이벤트 ID가 앞 클래스의 클래스·필드·이벤트 ID와 겹침, 같은 클래스에서 앞선 쪽이 필드, 발급 대기 0 둘은 겹치지 않음).
  - 필드와 이벤트 사이의 `@formerly` 승계는 컴파일러가 막지 않는다. manifest 종류가 둘 다 `field`이기 때문이다(C++ 이벤트 필드도 `field`로 발급한다 — 종류를 나누면 C++·Sparks의 ID 종류 공간이 갈라진다). 이것이 조용히 넘어가지는 않는다: 그래프 로드는 schema의 필드 종류로 기록을 읽는다(이벤트면 바인딩 기록 — EventReflection ED21). 그래서 다른 종류로 저장된 기록은 해독이 실패해 로드가 거부된다. 종류를 바꾸는 rename 대신 은퇴(`rocks ids retire`)와 새 발급을 쓴다(SparksBytecode 6.1절 "ID의 kind는 바뀌지 않는다"와 같은 취지).
  - verifier 유일성 검사는 모듈 안 ID 수에 대해 이차다. 모듈은 원문 파일 하나라 ID 수가 작으므로 그대로 둔다(큰 모듈이 생기면 공용 HashSet으로 바꾼다).

### 17.2 d2b 구현(개정 104)

- `RuntimeEventOps`: 모든 thunk의 첫 인자 `const RuntimeEventOps& self`, 칸 `context`(EventReflection ED16 개정 11). 생성 thunk(`detail::MakeEventOps`)는 무시한다. 호출자(GraphEvents·ScriptEventLinks·시험)는 같은 커밋에서 바꿨다.
- 런타임 배치: `ComputeFrameLayout(Span<const FrameSlotLayout>)`(Object/FunctionBinding.h). constexpr `BindingFrameShape`와 같은 규칙 `detail::FramePlacer` 하나를 쓴다. `FrameLayout`에 `errorOffset`을 더했다(digest에는 넣지 않는다 — 칸으로 정해진다). 실패: 칸 수 초과·정렬 오류 InvalidArgument, 크기 Overflow.
- `FunctionBinding::InvokeWithDigest`를 공개했다(형식 지운 frame 호출).
- `FrameEvent`(Object/FrameEvent.h, ED25): `TrySubscribe`(release 계약은 연산표 subscribe와 같다)·`TryBind`·`TryKeepUnresolved`·`Remove`·`Unbind` 둘·`UnbindAll`·`Clear`·`Compact`·`ForEachBinding(visitor, user)`·`TryBroadcast(context, frame)`.
- 등록 규칙: Core 등록은 이벤트를 연산표로만 다루므로(이벤트 필드에 `RuntimeFieldOps`가 없다) 객체 밖 이벤트를 위해 바꿀 검사가 없다. instance hook 확인은 host 연산표가 자기 상태를 찾는 방법이라 Core가 보지 않는다. `context`·`frameLayout`은 포인터를 그대로 복사한다. XF-D5 문구를 고쳤다.
- 리뷰 반영:
  - 수명 문구: `context`·host `frameLayout`은 그 타입 레코드가 retire될 때까지 산다(교체 뒤에도 옛 레코드 lease가 있으면 옛 연산표가 불린다 — ExternalFieldStorage 6절과 같다). d2c는 옛 클래스 레코드의 이벤트 항목·배치를 retire까지 보존한다(`RetireStructLayout`과 같은 방법).
  - 등록 검증: 배치 digest가 내용과 같고 error 칸이 마지막 칸 뒤·frame 안이어야 한다(아니면 InvalidArgument — 손 배치의 오배치를 등록이 거부한다).
  - 정렬 상한 `MaxFrameSlotAlignment`(256).
  - 시험: 정렬 상한·Overflow 경계, `FrameEvent_StringArgument`(비자명 칸 frame 하나를 native와 바인딩이 함께 읽음). host 연산표 등록 왕복(context를 받는 thunk)은 d2c의 ScriptClasses 시험이 끝까지 증명한다.
- 시험: `EventTests`를 템플릿으로 바꿔 Event와 FrameEvent 어댑터(런타임 배치·형식 지움 구독자) 둘에 돌린다(10개 표). 더해 `FrameEvent_RuntimeLayoutMatchesTemplate`(4칸·0칸 digest 같음, 칸 수·정렬·Overflow 거부), `FrameEvent_SubscriberContract`(ops 누락은 release 없음, 죽은 구독자 release 한 번, null frame, 소멸 때 release).
- **다음:** d2c(ScriptRuntime 등록·저장).

### 17.3 d2c 세분과 d2c1 구현(개정 105)

- d2c를 둘로 나눈다. bytecode 이벤트 항목에는 인자 서술자만 있고 매개변수 이름이 없어서, 엔진 schema의 `Params`를 채울 수 없기 때문이다.
  - d2c1: bytecode 형식 16.
  - d2c2: ScriptClasses 등록·instance 상태.
- d2c2 규칙(설계 보충):
  - 발급 대기(id 0) 이벤트: 발급 대기 필드와 같이 클래스 등록을 거부한다(원인 — 필드 규칙).
  - 엔진에 노출할 수 있는 인자 형식: 숫자·bool·문자열·수학 미러(엔진 double struct)·객체(`T?` — 엔진 `WeakObjectRef<Object>`)다.
    - 대상 TypeId가 서술자에 없어 객체 칸의 대상은 `Object`다. 그래서 바인딩할 함수의 매개변수도 `WeakObjectRef<Object>`여야 한다.
    - 그 밖(enum·struct·Optional·Soft·컨테이너)과 버린 매개변수(`_` — 엔진 이름이 없다)의 이벤트는 노출하지 않고 VM 이벤트로 남는다. 등록이 이벤트 이름과 원인을 Info 로그로 남긴다.
  - 옛 클래스 레코드(교체·reload 뒤)의 이벤트 항목·배치는 retire될 때까지 보존한다(17.2절 리뷰).
- d2c1 구현:
  - bytecode 형식 16: CLAS 이벤트 항목에 매개변수 이름(문자열 번호 — `,`로 잇고 버린 매개변수는 `_`, 인자가 없으면 NoIndex)을 더했다.
  - verifier는 이름 번호 범위를 보고, 인자와 이름이 함께 있거나 함께 없는지 본다. 덤프는 ` params "<이름>"`이다.
  - golden `Codegen/Objects.bc`를 갱신했다.
  - 시험: `SparksStableIds_ClassEventsAreFields`(덤프의 이름, 인자 없는 이벤트는 NoIndex, 한쪽만 있으면 거부).
- **다음:** d2c2(17.4절).

### 17.4 d2c2 세부 설계와 구현(개정 106)

- **노출 형식 표:** 인자 서술자 글자 → 엔진 칸 형식이다(칸 서술은 `detail::BindingSlotLayoutOf<T>`, 값 연산은 `ParameterOpsOf<T>` — 생성 이벤트와 같은 표라 C++ 함수 바인딩의 서명과 맞는다).

  | 글자 | 엔진 형식 |
  |---|---|
  | `b` | `bool` |
  | `i8`·`i16`·`i32`·`i64` | `int8`·`int16`·`int32`·`int64` |
  | `u8`·`u16`·`u32`·`u64` | `uint8`·`uint16`·`uint32`·`uint64` |
  | `f32`·`f64` | `float`·`double` |
  | `s` | `String` |
  | `v2`·`v3`·`v4`·`q`·`r` | `Vec2d`·`Vec3d`·`Vec4d`·`Quatd`·`Rotator<double>` |
  | `c`·`t` | `LinearColor`·`Transform` |
  | `?<x>` | `WeakObjectRef<Object>` |

  - 그 밖(`x` — non-optional 객체, `e`·`n`·`st`·`m`·`A<…>`·`S<…>`·`M<…>`·`?<…>`·`z…`)과 `_` 매개변수·ASCII 식별자가 아닌 이벤트 이름·`MaxFunctionParameters`를 넘는 인자는 노출하지 않는다. 등록이 클래스·이벤트 이름과 원인을 Info 로그로 남긴다(17.3절 — 조용히 빠지지 않게).
  - non-optional 객체(`x`)를 빼는 까닭: 엔진 쪽 발행(d2-D6b)의 null 약한 참조를 Sparks의 non-null 매개변수로 넘길 수 없다.
- **클래스 레코드:**
  - `ScriptEventRecord`(노출 이벤트 하나 — 주소 고정 UniquePtr): 주인 클래스 레코드, 사슬 번호(Sparks 기반 사슬의 노출 이벤트 중 위치 — 기반 먼저), 모듈 이벤트 번호(d2d가 `EMIT`을 이 항목에 잇는다), FieldId, 이름(모듈 문자열), `ParameterSchema`·`RuntimeParameterOps` 배열, `FrameLayout`.
    - 매개변수 이름은 모듈 문자열(`,`로 이은 이름)의 부분을 가리킨다(모듈은 등록보다 오래 산다).
  - `ScriptClassRecord`에 `events`(자기 항목), `chainEvents`(기반 Sparks 사슬 + 자기 항목의 포인터 — instance 상태 배열 순서), `eventOps`(기반 연산표 + 자기 연산표)를 둔다.
  - schema 이벤트 필드: `FieldKind::Event`, flag `ScriptAssignable`(저장 — Transient가 아니다: 바인딩은 그래프 저장으로 왕복한다, ED19), `eventParameters`. 필드 표에서 자기 값 필드 뒤에 붙인다(이벤트 필드 순서 = 연산표 순서 — 기반 이벤트 먼저).
- **retire 보존:** ScriptRuntime은 클래스를 교체(RegisterRevision)하지 않는다. 클래스 레코드는 `UnregisterClasses`까지 살고, Core `Unregister`는 lease·의존이 0일 때만 성공하므로 레코드의 이벤트 항목·배치는 마지막 lease보다 오래 산다(17.3절 규칙이 성립한다). 교체가 생기면(SparksReload의 클래스 모양 변경) 옛 레코드를 retire까지 남기는 규칙을 그 단계에서 더한다.
- **instance 상태:** `InstanceState::events`(포인터 하나, null로 시작)가 이벤트 블록(머리 + 사슬 노출 이벤트 수만큼의 `FrameEvent` — 할당 한 번)을 가리킨다.
  - 블록은 첫 subscribe·bind·keepUnresolved에 instance 클래스의 사슬로 만든다. 읽는 연산(bindings·broadcast)과 지우는 연산(unbind·unbindAll·clear·compact)은 블록이 없으면 할당하지 않는다(없음 = 비었음: NotFound·0·성공).
  - `ForgetInstance`(Destroy hook 뒤 Detach·spawn 실패·release)가 블록을 `Clear`하고 해제한다 — 논리 파괴의 ED8 `Clear`다. 그 instance의 발행 중이면(C++ 구독자가 발행자를 파괴) 해제를 그 발행이 끝날 때로 미룬다(`FrameEvent` 발행 중 파괴는 Fatal). runtime 닫기의 instance 표 비우기도 같은 길이다.
- **host 연산표 thunk:** context는 `ScriptEventRecord`다.
  - 발행자 해석: 바꾸는 연산은 `ResolveForWrite<Object>`, 읽는 연산은 `Resolve<Object>` Borrow를 연산 끝까지 쥔다(ED16과 같다). registry가 runtime의 것이 아니면 `WrongContext`다.
  - instance 상태: host handle로 찾는다. 없으면 발행자 타입이 이벤트 주인 클래스의 파생이면 `Destroyed`(논리 파괴 뒤 — Detach됨), 아니면 `TypeMismatch`. 있으면 instance 클래스의 기반 사슬에 주인 클래스가 있어야 한다(아니면 `TypeMismatch`).
  - subscribe: ops 검사(null이면 `InvalidArgument` — release 없음) 뒤에는 실패해도 release를 정확히 한 번 부른다(해석 실패·블록 할당 실패 포함 — RuntimeEventOps 계약).
  - broadcastFromFrame: frame이 null이면 `InvalidArgument`. 블록이 없으면 구독이 없으므로 성공이다. d2c2는 C++ 구독자(native·리플렉션 바인딩)만 부르고, Sparks handler 전달(PostNative — d2-D6b)은 d2d에서 더한다.
  - construct·destroy: 칸마다 값 연산 construct·destroy, error 칸은 `ErrorCode::None`.
- **파일:** 이벤트 등록·thunk·블록은 `ScriptClassEvents.cpp`(`detail::ScriptEventOps` — ScriptRuntime의 friend)로 둔다(ScriptClasses.cpp는 5천 줄이 넘는다).
- **시험(`ScriptClassEvent_*`):** schema(필드 kind·flag·매개변수 이름·형식·offset, 기반 Sparks 사슬의 이벤트 순서), 노출하지 않는 형식과 `_`의 Info 로그, id 0 이벤트의 등록 거부, 연산표 subscribe(구독 없는 instance는 블록 없음)·bind(CallTarget `Add`·`Note`·`Bump`)·broadcastFromFrame(construct·칸 쓰기·destroy)·bindings·unbind·clear·compact, 상속 이벤트의 thunk가 파생 instance에 동작, 다른 클래스 발행자는 `TypeMismatch`, Destroy 뒤 `Destroyed`·release 한 번, 발행 중 발행자 파괴(해제 지연), 그래프 저장 왕복(바인딩이 다시 묶인다).
- **구현:** `ScriptClassEvents.cpp`(형식 표·`BuildScriptEvents`·host thunk·이벤트 블록), `ScriptClasses.h`(`ScriptEventRecord`·클래스 레코드 칸), `InstanceState::events`·`ForgetInstanceEvents`(ForgetInstance·runtime 닫기). 시험 `ScriptClassEvent_SchemaAndExposure`·`_PendingIdRefusesClass`·`_HostOps`.
- **다음:** d2c2 리뷰 반영(17.5절), d2d.

### 17.5 d2c2 리뷰 반영(개정 107)

- 손상 bytecode(R1): 매개변수 이름 수와 인자 수가 다르면(적거나 많거나) 노출을 조용히 빼지 않고 클래스 등록을 `CorruptData`와 사유로 거부한다(verifier는 둘이 함께 있는지만 본다). 시험 `ScriptClassEvent_CorruptNamesRefuseClass`.
- 이후 단계 규칙(R2):
  - 블록의 진행 중 발행 계수(`broadcasting`)는 그 블록의 `FrameEvent`로 발행하는 모든 길이 올린다 — d2d의 `EMIT` 훅도 같은 도움 함수를 쓴다(아니면 발행 중 해제가 Fatal이거나 해제된 메모리를 쓴다).
  - 블록 크기·`chainIndex`는 instance의 클래스 레코드(Attach 때 정함) 사슬 기준이다. reload가 instance의 레코드를 바꾸게 되면 그 단계가 블록을 다시 만들거나 옮긴다.
- 종료 경로(R3):
  - CloseSession의 순회 안 `Clear`가 부르는 구독자 release는 runtime에 재진입하지 않는다(Core `EventSubscriberOps` 계약 — 할당하지 않고 사용자 코드를 부르지 않는다). 리플렉션 바인딩은 콜백이 없다.
  - `~ScriptRuntime`: VM에 붙은 instance가 없는데 host instance 표가 남으면(host·VM 불일치 버그) Error 로그 뒤 이벤트 블록을 놓는다.
- 작은 것(R4):
  - host thunk는 registry가 runtime의 것인지 해석 **앞에** 본다.
  - ASCII 식별자 판정을 Core 공용 `Core/Text/AsciiIdentifier.h`(`IsAsciiIdentifier(StringView)`)로 모았다 — Config·TypeRegistry 등록·이 파일이 같은 함수를 쓴다.
  - subscribe가 블록을 만든 뒤 `TrySubscribe`가 실패하면(alive 거짓 등) 빈 블록이 남는다(할당 하나 — instance 수명 동안, 다음 구독이 쓴다).
  - `?<x>` 인자는 `WeakObjectRef<Object>` 칸이라 대상 TypeId가 없다: 바인딩할 C++ 함수의 매개변수도 `WeakObjectRef<Object>`여야 한다(`WeakObjectRef<Actor>`면 서명 불일치 — 17.3절과 같다).
- 시험(R5): 블록 할당 실패(release 한 번, 다음 구독이 블록을 만든다), 같은 블록의 중첩 발행 중 논리 파괴(계수 2 → 0에서 해제, 구독마다 release 한 번), 구독이 살아 있는 CloseSession(release 한 번 — 뒤 연산은 `Destroyed`), 상속 엔진 필드와 이름이 겹치는 이벤트(TypeRegistry 거부 사유 — 컴파일러는 schema에 없는 엔진 필드 이름을 모른다), 손상 bytecode.
- **다음:** d2d(17.6절).

### 17.6 d2d 세부 설계(개정 108)

- **VM 훅:** `VmHost::OnScriptEventEmitted(VmHostCall& call, uint64 publisher, const VmEventKey& key)`(기본 구현은 아무것도 하지 않고 None)를 둔다.
  - `EMIT`이 큐에 넣기 **전에** 부른다(C++ 먼저 — d2-D6). Sparks가 선언한 이벤트(정규 key 경로가 비지 않은 것)에만 부른다. 엔진 이벤트는 `EMIT`할 수 없다(d1-D2). 확장 이벤트의 경로는 선언한 모듈이고, 발행자 클래스의 노출 이벤트가 아니므로 C++ 구독자 없이 지나간다.
  - call의 창은 인자만이다: Scalar·Buf는 `EMIT` 창 그대로, Ref는 발행자(창 Ref 0번)를 뺀 나머지다. 발행자는 따로 넘긴다.
  - 결과는 native 호출과 같다: fault면 그 조각의 fault, `call.Fail`이면 실행 실패다. 재진입 규칙도 native 호출과 같다 — VM 실행 중이라 수명 통로·`Call`은 거부되고, 엔진 이벤트·Sparks 이벤트의 엔진 쪽 발행은 `PostNative`의 실행 중 길(지금 조각 깊이 + 1)이다. 그래서 연쇄 깊이는 큐 깊이 상한이 막는다.
- **host(ScriptRuntime):** `ScriptHost`가 훅을 sink(`SetEventEmitSink` — ScriptRuntime)로 넘긴다.
  - 빠른 길: instance 상태가 없거나 블록이 없으면 바로 돌아간다. key가 instance 클래스 사슬의 노출 이벤트(정규 key = 모듈 경로·`선언클래스.이벤트`)가 아니거나 그 `FrameEvent`에 구독이 없어도(`IsBound` 거짓) 바로 돌아간다. 이때는 frame을 만들지 않는다.
  - 구독이 있으면 frame을 만든다(512 byte·정렬 16 이하면 스택, 아니면 runtime allocator). 그 뒤 construct → 창 값을 칸에 쓰기(`ScriptHost::EventArgumentsFromVm` — 함수 인자와 같은 `ReadArgument`·수학 미러 `ValuesFromSlots`, 담을 수 없는 값은 원인 로그 뒤 ContractViolation) → 블록 발행 도움 함수(진행 중 발행 계수 — 17.5절 R2) → destroy 순서다.
  - 발행 오류: `Destroyed`·`StaleHandle`(파괴 요청·회수된 발행자 — ED8)은 정상으로 건너뛴다. 그 밖은 Warning 로그(이벤트 이름·오류)이고 조각은 계속된다(C++ 구독자의 실패는 Sparks 조각의 fault가 아니다 — 엔진 `Broadcast`와 같다).
- **엔진 쪽 발행(d2-D6b):** `broadcastFromFrame`은 C++ 구독자(블록이 있으면)를 부른 뒤 frame 인자를 VM 값으로 바꿔(`ScriptHost::FrameArgumentsToVm` — d1 `EventArgumentsToVm`을 매개변수·값 연산 목록판으로 일반화) `PostNative(발행자, 정규 key)`로 Sparks handler에 넘긴다.
  - 실행 밖이면 inbox(다음 OpenPhase), 실행 중이면 지금 진입이 전달한다(d1-D5와 같다).
  - 넘기지 못하면(상한 `CapacityExceeded` — VM이 센다, 할당 실패) Warning 로그를 남기고, C++ 구독자 발행 결과를 돌려준다.
  - 발행자에 붙은 instance가 없으면(논리 파괴 뒤) 연산표가 이미 `Destroyed`다.
- **정규 key 글자 수명:** `PostNative` 항목은 key 글자를 전달까지 빌린다. 클래스 등록 해제 뒤에도 inbox에 남을 수 있으므로 key 이름(`선언클래스.이벤트`)은 runtime 수명 저장소(같은 글자는 하나)에 둔다. 경로는 모듈 문자열이다(모듈은 runtime보다 오래 산다 — AddModule 계약).
- **시험(`ScriptClassEvent_Emit*`):**
  - Sparks `emit` 때 C++ native 구독자·리플렉션 바인딩이 동기로 불리고 Sparks handler(`on this.Rang`)보다 먼저다(구독자가 본 Sparks 필드는 handler 전 값).
  - 형식별로 본다: int32·문자열·수학 값·약한 객체 참조.
  - 구독이 없으면 frame이 없다(할당 수가 그대로).
  - 상속 이벤트를 파생 instance에서 `emit`한다.
  - `broadcastFromFrame`이 Sparks handler에도 전달한다(실행 밖 → OpenStage).
  - C++ 구독자가 `broadcastFromFrame`으로 Sparks 이벤트를 다시 발행하면(실행 중 길) 같은 진입이 전달한다.
  - 담을 수 없는 값(`LinearColor` float 범위 밖)은 fault와 원인 로그다.
- **구현(개정 108):**
  - VM: `VmHost::OnScriptEventEmitted`(기본 None)와 `VmExecution::EmitEvent`의 호출(발행자 0이면 부르지 않는다 — 큐가 계약 위반을 낸다).
  - `ScriptHost`: `SetEventEmitSink`·`OnScriptEventEmitted`(관찰 문맥 — native 호출과 같다), `EventArgumentsFromVm`(수학 값은 `toBox`, 그 밖은 `ReadArgument` 뒤 칸 `write` — 할당 실패는 `call.Fail`), `FrameArgumentsToVm`(`EventArgumentsToVm`은 이것의 묶음판이다).
  - `ScriptRuntime`: 정규 key 이름 저장소 `eventKeys_`(등록 때 선형 탐색), EMIT sink(`ScriptEventOps::OnEmitted`), 블록 발행 도움 함수 `BroadcastBlock`, 엔진 쪽 발행의 `PostToScript`(C++ 구독자가 발행자를 논리 파괴했으면 넘기지 않는다).
  - 엔진 쪽 발행은 C++ 구독이 없어도(블록 없음) VM에 넘긴다 — handler 연결 유무는 VM이 안다(VM 연결 표는 발행자별 색인이 없어 host가 미리 보지 않는다). 그래서 Sparks handler가 없는 발행도 inbox 항목 하나를 쓴다.
  - 문법 메모: 클래스는 자기 이벤트를 받지 않는다(`on this.X`는 엔진·확장 이벤트만). Sparks 클래스 이벤트의 handler는 그 클래스를 담은 필드 원천이다(`on Source.Rang(...)`).
  - 시험: `ScriptClassEvent_EmitReachesNativeFirst`(C++ 구독자·리플렉션 바인딩이 handler보다 먼저, int32·문자열·vec3·약한 참조 null/객체·Color, 구독 없는 이벤트의 frame 없음, float 범위 밖 Color fault·원인 로그, 파생 instance 발행, 다른 발행자 분리), `ScriptClassEvent_EngineBroadcastReachesHandlers`(블록 없는 엔진 쪽 발행 → OpenStage, C++ 먼저·handler는 다음 단계, EMIT의 C++ 구독자가 다시 발행하면 같은 진입이 전달). `ScriptClassEvent_HostOps`의 할당 비교는 inbox 저장소를 먼저 만든 뒤 잰다.
- **다음:** d2d 리뷰 반영(17.7절).

### 17.7 d2d 리뷰 반영(개정 109)

- **듣는 이 없는 엔진 쪽 발행을 거른다(M1):**
  - VM이 발행자별 청취 수를 센다(`VmSession::listeners_` — 연결 수 + 끝나지 않은 이벤트 대기 수, `HasListeners(publisher)` O(1)).
  - 연결은 더할 때 올리고 `NoteConnectionRemoved`(모든 제거 길이 부른다)가 내린다. 이벤트 대기는 `NewEventWait`가 올리고 `EndWaitNotice`(취소·완료·해제·종료)가 내린다.
  - reload 되돌리기는 연결 표를 사본으로 되돌린 뒤 다시 센다. 그때 할당이 실패하면 색인을 버리고 `HasListeners`가 늘 참이다(거르지 않을 뿐 — 전달은 맞다).
  - `PostToScript`는 인자 변환 전에 `HasListeners`로 거른다(실행 밖·실행 중 모두). 그래서 듣는 이 없는 발행은 할당·inbox 항목이 없고, 공용 inbox 상한을 빼앗지 않는다.
  - 스크립트 `emit`의 큐 넣기는 그대로다(VM 규칙 — 이 단계에서 바꾸지 않는다).
- **스크립트 결과는 C++ 구독 유무와 무관하다(R1):** EMIT 훅에서 엔진 값으로 담을 수 없는 인자(float 범위 밖 성분 등)는 C++ 전달만 건너뛰고 Error 로그를 남긴다. fault는 없고 Sparks handler 큐는 그대로다. 할당 실패는 실행 실패이고 창 불일치(R2)는 계약 위반이다.
- **창 소진 검사(R2):** `EventArgumentsFromVm`은 끝에서 창(Scalar·Ref·Buf)을 다 읽었는지 본다. 남으면 `CorruptData`이고 훅은 ContractViolation이다. 결과형을 `Result<void>`로 바꿨다(InvalidArgument 담을 수 없음, CorruptData 창 불일치, OutOfMemory).
- **작은 것:**
  - 엔진 쪽 발행의 VM 인자 목록은 runtime의 작업 배열을 함께 쓴다(R4 — 변환과 PostNative 사이에 재진입이 없다).
  - VmHost 훅 주석에 "register bank를 늘리는 VM 경로를 부르지 않는다"를 적었다.
  - keyPath 주석에 모듈 표 수명 전제를 적었다.
- **받지 않은 것:**
  - R3(조회 캐시): 사슬 노출 이벤트 수만큼의 선형 비교이고 구독이 있을 때만 한다(작다).
  - R5 중 훅 안 attach 재해시 시험: 훅은 BroadcastBlock 뒤 `state`를 쓰지 않는다(코드 규칙). 손상 창 음성 시험은 링크가 창을 대조하므로 만들 길이 bytecode 조작뿐이라 미룬다.
- **시험:**
  - 듣는 이 없는 발행자의 엔진 쪽 발행은 할당 0이다(`HasListeners` 참·거짓).
  - 범위 밖 Color는 조각이 Returned이고 C++ 전달만 빠진다(원인 로그).
  - 512 byte 넘는 frame(Transform 일곱)의 heap 길을 본다.
  - EMIT 훅 안의 수명 통로 Destroy는 WrongContext이고, instance·블록이 남아 다음 발행이 전달된다.
  - `ScriptClassEvent_HostOps`의 inbox warm-up은 뺐다.
- **다음:** EI3e(14장 18절 — 엔진 변경 → VM Changed).
