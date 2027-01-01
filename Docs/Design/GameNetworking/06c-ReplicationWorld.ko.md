# 6c. 복제 — World 연결(NW6d)

NW6d의 구현 규칙이다. 6.17절에 이어지고, 7.11절(수신 쪽 적용)을 자세히 정한다.

## 6.18 단계

여섯으로 나눈다. 앞의 것은 뒤의 것 없이 끝나고 시험한다.

| 단계 | 내용 | 모듈 |
| --- | --- | --- |
| NW6d1 | 받는 쪽의 필드 통지: 적용 순서, 바뀐 필드 가리기, 이전 값, 원소별 변경, `NetApplyContext` | ObjectRuntime·메타 컴파일러·`NetReplication` |
| NW6d2 | World의 자리: Actor 관찰자 여럿과 새 알림, World가 끝나기 전의 hook, 배치 표시, 복제 클래스 표시, 객체 단위 `HasAuthority` | ObjectRuntime·World·Gameplay·AiPerception |
| NW6d3 | 서버: `ActorReplication`과 Actor의 함수(d3a), 기본 부분의 빈 자리(d3b), 실행 중에 생긴 Actor의 등록·해제, subobject, 소유 사슬, 세션 연결(d3c). 레벨에 배치된 Actor는 등록하지 않는다(NW6e) | World(d3a)·`NetReplication`(d3b)·`NetGame`(d3c) |
| NW6d4 | 클라이언트: 지연 spawn, 시작, 떼어 낸 객체, 거절된 frame. 서버와 이은 끝에서 끝까지의 시험 | `NetGame` |
| NW6d5 | `NetTransform`: 위치·회전·붙은 부모([6d장](06d-ReplicationTransform.ko.md)). 보간은 NW11 | World·Physics·`NetReplication`·`NetGame` |
| NW6d6 | 진단([6e장](06e-ReplicationDiagnostics.ko.md)): 검증 설정의 합의, `net.object`, `net.top`, `net.schemas`, `net.dump_state`, 클라이언트 쓰기 경고, 상한 CVar | `NetSession`·`NetReplication`·`NetGame` |

## 6.19 받은 값의 적용과 통지(NW6d1)

**번호와 자리.** 받는 쪽의 기록은 번호(index)의 자리에 있다. 떼어 낸 객체의 번호가 다시 쓰일 때까지 그 객체를 가리키는 것은 6.17절과 같다. 알릴 목록(`NetFieldChanges`)은 그 자리가 쥔다. 자리를 지우거나 다시 쓰면 목록도 함께 없어지므로 옛 객체의 통지가 새 객체에 갈 수 없다. 자리와 대기열은 통지를 받은 코드가 바꿀 수 없다(받는 함수를 안에서 부르면 Fatal이다). 객체는 언제든 없어질 수 있으므로 부를 때마다 놀이 상태를 묻고 handle을 다시 푼다. 목록의 단위는 복제 번호다. `NetSplit` 필드도 하나이고 멤버가 여럿 바뀌어도 한 번 알린다.

**묶음.** `State` frame 하나, 또는 큰 레코드의 메시지 하나가 묶음이다. 순서의 약속은 묶음 안에서만 한다. 한 패킷에 frame이 둘이면 앞 묶음의 통지까지 끝난 뒤에 뒤 묶음을 읽는다. 에셋이나 메모리를 기다리던 것(`ApplyPending`)도 묶음 하나로 친다.

- **묶음을 끊는 때.** 떼어 내기를 아직 끝내지 못한 번호에 새 객체의 생성이 오면, 그 레코드를 상태에 쓰기 전에 거기까지 읽은 것으로 묶음을 끝낸다(2–9를 한다). 그래도 못 끝낸 떼어 내기는 아래 "끝내지 못한 떼어 내기를 놓는 법"으로 놓는다. 그 뒤의 레코드는 새 묶음이다. 두 객체의 상태를 한 자리에 함께 둘 수 없고, 읽는 단계에서는 게임 코드를 돌리지 않기 때문이다. 그 번호를 모든 연결이 확인한 뒤에만 다시 쓰므로 드물다.
  - 하나가 더 있다. 이미 떼어 낸 객체의 번호에 새 객체가 오는데, **앞 frame부터** 기다리는 다른 떼어 내기가 있을 때다. 기다리는 객체의 값에 그 번호가 남아 있을 수 있고, 새 객체가 오면 그 참조는 null이 된다. 그 전에 한 번 더 써 본다(6.17절). 억지로 놓지는 않는다. frame마다 한 번만 한다. 이번 frame에 온 떼어 내기는 보지 않는다. 서버는 끝낸 순서로만 번호를 다시 쓰므로 거기에는 그 번호가 없다.
  - 이 두 때에만 frame의 나머지를 읽기 전에 게임 코드가 돈다. 나머지가 틀린 frame이면 앞부분은 이미 적용됐다. "거절된 뒤"의 규칙은 끊은 뒤의 묶음에만 적용된다. 앞부분은 형식 검사를 지난 레코드이고, 앞 frame으로 따로 왔어도 같은 결과다.
  - 나머지가 `Retry`면 그 패킷을 확인하지 않고, 서버는 손실로 보고 지금 상태로 새 frame을 쓴다. 내용과 나뉘는 자리가 처음과 다를 수 있다(큰 메시지만 같은 byte로 다시 온다). 앞부분은 이미 적용됐으므로 보통의 갱신과 같다: 이쪽 객체의 값과 같으면 알리지 않고, 다르면 알린다. 끊은 생성도 그때는 끝내지 못한 떼어 내기가 없으므로 다시 끊지 않는다. 한 frame에 같은 번호의 떼어 내기와 생성이 함께 있을 수 없다(서버는 떼어 내기가 확인된 뒤에 번호를 다시 쓴다).
  - 끊은 앞부분의 통지가 연결을 닫아도 같은 frame의 나머지는 읽고 적용한다. frame 하나가 받는 쪽의 단위다.

묶음마다 다음 순서다.

1. **읽기.** 레코드를 상태 저장소에 쓴다. 게임 코드는 돌지 않고 `NetObjectHost`도 부르지 않는다. 파괴와 부분 빼기는 상태와 자리를 바로 지우고, host에 넘길 것(번호, 루트와 부분의 handle, 까닭)만 목록에 적는다. 아직 알리지 않은 것이 쥔 이전 값의 사본도 이 목록에 옮겨 두었다가 2에서 host를 부른 뒤에 없앤다. 원소의 소멸자는 게임 코드다. 목록의 자리는 레코드를 읽기 전에 잡는다. 없으면 `Retry`다. 통지 목록은 아직 없으므로 지운 자리를 가리키는 것이 남지 않는다.
2. **없애기와 만들기.** 적어 둔 파괴와 부분 빼기를 온 순서대로 host에 넘긴 뒤 새 객체를 지연 spawn한다(`NetObjectHost::Spawn`). 새 부분도 같다. 서버는 파괴 레코드를 frame의 앞에 쓴다. 파괴 레코드에는 generation이 없으므로, 한 frame 안에서 같은 번호의 생성이 파괴보다 앞에 오면 새 객체가 없어진다. 읽는 쪽은 생성 뒤에 온 같은 번호의 파괴 레코드를 형식 오류로 거절한다. "이 frame에서 만들었다"는 표시는 묶음을 끊어도 남고 frame마다 지운다.
3. **쓰기.** 표시된 필드를 객체에 쓴다. 통지는 나가지 않는다. 끝으로 역할과 소유가 바뀐 객체마다 host가 저장한 값만 바꾼다(`NetObjectHost::SetRole` — 게임 코드를 부르지 않는다). 소유자(`owner`)도 이 단계에서 필드에 바로 쓰이므로(6.22절), 뒤 단계의 게임 코드는 새 값, 새 역할, 새 소유자를 함께 본다. 아직 끝내지 않은 객체에도 `SetRole`은 한다. 아직 만들지 못한 객체는 만들 때의 역할로 `Spawn`한다.
4. **끝내기와 옮기기.** 새 객체마다 `FinishSpawn`, 있던 객체의 새 부분마다 `FinishSubobject`, 위치를 받은 객체마다 `Place`다. 붙을 부모가 준비된 것부터 되풀이한다(6.32절). 부모를 기다리는 새 객체는 이번에 끝내지 않는다. 기다리는 끝난 객체에는 `Hold`가 간다. 무엇을 끝낼지는 첫 호출 전에 모두 정한다. 앞의 것이 끝내기에 실패해 뒤의 것의 필드에 다시 쓸 표시가 서도, 뒤의 것은 이번에 끝낸다(부모를 기다리는 것만 다르다). 끝내기 전에 이쪽 코드가 없앤 객체에는 부르지 않는다.
5. **첫 통지.** 4의 객체와 부분에서, 만든 직후와 다른 필드의 `OnReplicated`만 부른다(`Initial`).
6. **필드 통지.** 있던 객체의 바뀐 필드마다 `Apply` 함수 → 변경 통지 → `OnReplicated`(`Update`). 객체가 실린 순서, 객체 안에서는 부분·필드 순서다.
7. **역할 알림.** 바뀐 객체의 `OnRoleChanged`. 값은 3에서 이미 바뀌었다. 이번에 끝낸 객체와 아직 끝내지 않은 객체에는 부르지 않는다. 첫 역할은 `OnAwake`부터 보이는 값이고, 끝내기 전의 변화는 게임 코드가 본 적이 없다.
8. **RPC.** 묶음에 실린 RPC(NW7). NW6d에서는 자리만 둔다. 대상이 아직 받을 때가 아니면 대기열에서 기다린다("RPC의 대기").
9. **떼어 내기.** `Detached`를 받은 객체의 `Detach`. 마지막 값의 통지와 RPC가 끝난 뒤다. 대기열에 RPC가 남아 있으면 그것이 돈 뒤다.

4에서 다시 쓸 것이 두 가지 생긴다. 끝내기에 실패해 버린 객체를 가리키던 필드(null이 된다)와, `OnAwake`가 덮은 받은 값(아래 "첫 값")이다. 4가 모두 끝난 뒤 이것을 한 번 쓰고, 쓴 뒤의 칸을 고쳐 적고, 5로 간다. 이전 값은 3에서 처음 쓰기 전의 값 그대로다. 게임 코드가 받은 객체를 스스로 없앤 것은 여기에 들지 않는다. 받는 쪽은 그것을 듣지 않는다. 그 객체를 가리키던 참조는 World가 파괴를 처리할 때까지 약한 것도 강한 것도 객체에 닿는다. `DestroyActor`는 `PendingDestroy`로 표시만 한다. 통지를 받은 코드는 앞의 코드가 없앤 객체를 그 상태로 볼 수 있다. 처리된 뒤에는 약한 참조는 null로 읽히고 강한 참조로 빌리려는 접근은 실패한다. 어느 쪽이든 뒤에 그 필드를 다시 쓸 때 null이 된다. 5–9에서 생긴 표시는 이 묶음에서 쓰지 않는다. `NetReceive`의 끝에서 `ApplyPending`이 `Update`로 쓴다. 묶음 안에서 되풀이하면 끝나지 않을 수 있다.

- 새 Actor의 BeginPlay는 여기서 부르지 않는다. World가 시작 대기 목록을 `ScriptInput` 뒤에 시작하므로 같은 frame의 9 뒤에 온다. 7.11절 3단계의 4를 이렇게 고친다. 6이 새 객체의 BeginPlay보다 먼저이므로, 통지를 받은 코드가 새 객체를 볼 때 아직 시작 전일 수 있다(`NetApplyContext`가 아니라 그 Actor의 상태로 본다).
- 2와 4–9에서 도는 게임 코드는 객체를 만들고 없앨 수 있고 다른 필드를 쓸 수 있다. 그래서 목록에 주소를 적지 않고 위의 확인을 부를 때마다 한다.
- 앞의 통지를 받은 코드가 목록에 남은 필드 Y를 고칠 수 있다. Y의 통지는 그래도 한 번 나간다. 받는 쪽이 읽는 값은 그때 객체에 있는 값이고, 이전 값은 이 묶음이 쓰기 전의 것, 종류는 `Update`다. setter가 스스로 낸 변경 통지와 합치지 않는다. 그 통지의 문맥은 `None`이다.
- 받는 함수(`ReadState`·`ReadMessage`·`ApplyPending`·`Clear`)를 2–9 안에서 다시 부르거나, Registry의 통지 묶음(`BeginNotifyGroup`) 안에서 부르는 것은 계약 위반(Fatal)이다. 묶음 안이면 통지가 뒤로 밀려 위 순서가 깨진다. 06b의 "통지는 frame이나 큰 레코드 메시지 하나를 다 쓴 뒤에 모아서 낸다"와 "모을 메모리가 없으면 Registry가 통지를 바로 낸다"는 이 절로 바뀐다. `BeginNotifyGroup`은 쓰지 않는다.
- 통지를 받은 코드가 연결을 끊거나 World를 여는 요청은 할 수 있다. World 열기는 frame 뒤로 미뤄진다. 연결 닫기(`Disconnect`)는 연결의 상태를 바로 바꾸고, 같은 패킷의 남은 frame과 뒤의 패킷은 읽지 않는다. 어느 쪽이든 지금 묶음의 남은 통지는 그대로 나간다. `NetGame`은 연결이 닫혔다는 알림 안에서 `NetClientReplication`을 비우거나 없애지 않는다(6.24절의 "수명").
- 변경 통지 안에서 새로 구독한 쪽은 그 통지를 받지 않는다. 다음 것부터 받는다. 필드 하나를 구독했든 객체 전체를 구독했든 같다. `Apply` 함수 안에서 구독한 쪽은 바로 뒤의 변경 통지를 받는다. 둘은 다른 단계다.
- 앞의 구독자가 객체를 없애면 같은 통지의 나머지 구독자는 듣지 않는다. 파괴를 요청하면 Registry가 그 객체의 구독을 지운다(CN-D11).
- 부분 하나만 없어졌거나 끝나는 중이면 그 부분의 통지만 건너뛴다. 루트가 그러면 객체의 남은 통지를 모두 버린다("놀이 상태").
- 기다리는 것은 객체가 아니라 필드다. 있던 객체에서 필드 하나를 쓰지 못해도 나머지 필드의 통지와 역할 알림은 그대로 나간다. 못 쓴 필드는 다 쓴 때에 알린다. `Detach`만 모두 쓸 때까지 기다린다.
- 새 객체는 모든 필드를 쓴 뒤에 끝낸다. 메모리가 없어 다음으로 미루는 동안에도 다른 객체의 참조는 그것을 가리킨다. 그래서 통지를 받은 코드가 아직 끝나지 않은 객체를 볼 수 있다. 시작 전 객체를 보는 것과 같다. 끝내기에 실패하면 그 객체를 가리키던 필드는 null이 되고 바뀐 것으로 알린다.

**RPC의 대기.** 켜진 객체의 RPC 본문은 언제나 `OnStart` 뒤에 돈다. 언리얼에서 새 Actor의 RPC가 BeginPlay 뒤에 도는 것과 같다. RPC마다 돌기 직전에 대상을 본다. 대상은 RPC를 가진 Actor나 component이고, component의 "켜짐"은 자기와 Actor가 모두 켜졌는가다.

- 시작했으면 돈다.
- 시작하지 않았고 켜져 있으면 기다린다. 꺼진 채 만든 Actor를 서버가 켜면서 RPC를 함께 보내면, 켜짐 값은 3에서 이미 들어갔고 `OnEnable`과 `OnStart`는 아직이다. 이 RPC도 기다린다.
- 시작하지 않았고 꺼져 있으면, 첫 시작 처리를 지났을 때 돈다. 꺼진 Actor는 켜질 때까지 시작하지 않으므로 시작을 기다리면 RPC가 끝없이 쌓인다. 이때 본문은 `OnStart`보다 먼저 돈다. Sparks 14.4절의 "비활성 instance에서는 실행한다"와 맞다.
- 시작에 실패했거나 끝나는 중이면 버리고 센다.
- 대기열은 루트마다 하나다. 맨 앞 RPC의 대상이 기다리면 뒤의 것도 기다린다. 같은 루트의 신뢰 RPC 순서를 지킨다. 그래서 대기열이 비지 않은 객체에 온 RPC는 대상이 준비됐어도 뒤에 붙는다.
- 준비되지 않은 Actor(`IsReadyToStart`)와, World의 BeginPlay를 기다리는 객체는 계속 기다린다. 5 s가 넘으면 경고한다(6.25절).
- 대기열은 그 frame의 시작 처리가 모두 끝난 뒤에 객체가 실린 순서로 돈다. 시작 처리의 알림 안에서 돌리지 않는다. 같은 묶음의 다른 객체가 아직 시작 전이다. World의 자리는 `NetStarted`다(8.15절).
- 객체의 파괴를 받으면 남은 RPC를 같은 프레임의 `NetStarted`에서 돌린 뒤에 없앤다. 그때도 시작하지 않았으면 남은 것을 버리고 `not_started`로 센다(8.15절). 떼어 내기는 대기열이 빌 때까지 기다린다.
- 비신뢰 RPC는 `NetStarted`에서도 돌 수 없으면 버린다. 대기열의 상한과 넘칠 때의 동작은 8.15절이다.

**끝내지 못한 떼어 내기를 놓는 법.** 묶음을 끊는 때와 `Clear`가 함께 쓴다. 다 쓰지 못한 채 놓더라도 값이 조용히 바뀐 채로 남기지 않고, 끝내지 않은 객체를 World에 남기지 않는다. 놓을 객체가 여럿이면 걸음마다 모든 객체를 지난 뒤 다음 걸음으로 간다. 한 객체의 통지가 돌 때 다른 객체도 끝나 있어야 한다.

1. **버리기.** 이쪽에 만들지 못한 객체와 부분은 버린다. 이쪽에 남길 것이 없다.
2. **끝내기와 옮기기.** 끝내지 않은 새 객체는 그때까지 쓴 값으로 `FinishSpawn`하고 `Place`한다. 순서와, 부모가 끝내 오지 않은 것을 다루는 법은 6.32절의 "떼어 내기"다. 끝낸 객체에 붙은, 끝내지 않은 새 부분은 `FinishSubobject`한다. 실패하면 host가 이미 정리했으므로 버린다. 버린 객체에는 통지도 `Detach`도 없다. 부분이 실패하면 그 부분만 버리고 나머지는 그대로 간다.
3. **되돌리기.** `OnAwake`가 덮은 받은 값을 한 번 다시 쓴다. 못 쓰면 이쪽 코드가 쓴 값이 남는다. 다음 묶음이 없으므로 미루지 않는다. 통지는 하지 않는다. 오류 로그는 객체마다 하나이고 쓰지 못한 필드 수, 만들지 못한 부분 수, 첫 필드의 이름을 적는다. 그 값은 게임 코드가 스스로 쓴 것이라 이미 알고 있다.
4. **알리기.** 2에서 끝낸 것의 첫 통지, 이어서 있던 객체의 필드 통지다. 중간까지 쓴 필드는 쓰기 전과 한 번 견줘 다르면 알린다(`Update`). 쥐고 있던 이전 값은 버린다. 쓰기를 시작하지 못한 필드는 옛 값 그대로이므로 알리지 않는다.
5. **놓기.** 대기열의 RPC는 버리고 센다. 그다음 `Detach`하고 `net.repl.detached_unfinished`로 센다.

**거절된 뒤.** 읽기가 메모리가 아닌 오류로 끝나면 이 `NetClientReplication`은 **실패 상태**가 된다. 그 묶음은 2로 가지 않는다. 앞 레코드는 이미 상태에 섞였으므로, 막지 않으면 다음 `ApplyPending`이 객체에 쓴다.

- 실패 상태에서 `ReadState`·`ReadMessage`는 읽지 않고 같은 오류를 돌려준다. `ApplyPending`은 아무 일도 하지 않고 0을 돌려준다. 읽는 함수는 그대로 답한다.
- `Clear`는 값을 쓰지도 통지하지도 않는다. 떼어 내기를 기다리던 객체 가운데 끝낸 것은 지금 값으로 놓고 `net.repl.detached_unfinished`로 센다. 중간까지 쓴 필드도 알리지 않고 오류 로그에 타입과 필드를 남긴다. 끝내지 않은 것과 나머지는 없앤다. 끝나면 실패 상태도 풀린다. 재접속은 빈 상태에서 시작한다.
- 메모리 오류(`Retry`)는 실패 상태가 아니다. 앞 레코드로 2–9를 한다. 확인하지 않은 패킷의 내용은 서버가 지금 상태로 다시 쓰고, 큰 메시지는 같은 byte로 다시 온다. 이미 읽은 레코드가 다시 와도 결과는 같다. 이쪽 값과 같으면 알리지 않는다.

**`Clear`(실패 상태가 아닐 때).** 두 걸음이다.

1. 떼어 내기를 기다리던 객체만 묶음 하나로 끝낸다: 만들고, 쓰고, 끝내고, 알리고, 놓는다. 그 값이 가리키는 다른 객체는 아직 있다. 끝내지 못한 것은 위의 방법으로 놓는다.
2. 나머지 객체를 `Destroy(Reset)`으로 없앤다. 아직 끝내지 않은 새 객체에는 `FinishSpawn` 없이 `Destroy`가 간다. 이 객체들에 남은 필드 통지와 역할 알림, 나누어 쓰던 필드가 쥔 이전 값, 대기열의 RPC는 버린다. 곧 없어질 객체다. 떼어 낸 객체의 번호도 버린다.

**무엇이 바뀌었는가.** 쓰기 전과 쓴 뒤의 객체 값을 **같은 방식으로 양자화해** 견준다. 상태 저장소의 옛 값과 견주지 않는다. 읽을 때 이미 새 값이 됐다.

- 언리얼의 `REPNOTIFY_OnChanged`와 같다. 받은 값이 이쪽 객체의 지금 값과 다를 때 알린다. 클라이언트 코드가 그 필드를 먼저 고쳐 두었으면 그 값이 이전 값이다.
- 정밀도 아래의 차이는 바뀐 것이 아니다. 양쪽을 같은 함수로 양자화하므로 형식의 왕복이 완전하지 않아도 판정은 같다.
- 견주려고 양자화하는 함수는 보내려고 양자화하는 것과 따로 둔다(`NetSchema::QuantizeForCompare`). 잘림과 거절을 세거나 알리지 않고 이력을 만들지 않는다. 대신 값이 범위에서 잘렸는지를 돌려준다. 쓰기 전의 값이 잘렸으면 바뀐 것으로 친다. 이쪽 값이 1,500이고 범위의 끝이 1,000일 때 1,000이 오면, 잘린 칸끼리는 같아도 객체의 값은 바뀐다.
- 참조는 번호가 아니라 이쪽의 handle로 견준다. 그래서 견주기만 하는 codec(`NetCompareReferences`)을 따로 둔다. 객체 참조는 handle의 slot과 generation 전체를 담고, null이 아닌 handle이 null로 읽히지 않게 한다(`NetObjectId::IsNull`은 하위 24 bit만 본다). 이름·에셋·클래스는 그대로이고 이름의 글자는 이름 표에서 얻는다. 이쪽 코드가 다른 이름 표의 이름을 넣어 두었으면 글자를 얻을 수 없다. 그 값만 양자화하지 못한 것으로 친다. 그 밖에는 거절하지 않고 사용 기록도 적지 않는다. 클라이언트의 codec은 값을 번호로 바꾸는 길이 없어 Fatal이다.
- handle은 가리키는 객체가 살아 있는지와 무관하게 견준다. 대상이 없어져 null로 바꾼 것도 바뀐 것이다.
- 쓰기 전의 값을 양자화할 수 없으면(이쪽 코드가 상한을 넘긴 컨테이너 등) 바뀐 것으로 친다. 원소별 변경은 앞의 원소를 모두 없어진 것, 지금 원소를 모두 더한 것으로 준다.
- 듣는 곳이 없는 필드는 견주지 않는다: `Apply`도 `OnReplicated`도 없고 그 객체에 구독자도 없을 때다. 구독자가 있는지는 필드마다 쓰기 직전에 본다.

**메모리.** 필드 하나를 알리는 데 드는 것을 첫 쓰기 전에 모두 잡는다: 알릴 목록의 자리, 쓰기 전의 칸, 이전 값의 사본. 하나라도 없으면 쓰지 않고 표시를 남긴다. 참조의 사용 기록은 쓴 뒤에 적는다. 무엇을 가리키는지는 써 보아야 안다. 적을 메모리가 없으면 그 필드를 아직 다 쓰지 못한 것으로 친다: 쥔 것을 그대로 두고 표시를 남겨 다음에 다시 쓰고, 알리는 것도 그때다. 받는 쪽이 미룬 것은 까닭과 무관하게 `net.repl.apply_retry`로 센다(`net.repl.deferred`는 서버의 것이다). 썼는데 알리지 못하는 길이 없다.

- 쓴 뒤의 칸과 원소 자리의 배열은 크기를 쓰기 전에 알 수 없어 쓴 뒤에 잡는다. 없으면 견주지 않고 바뀐 것으로 친다. 원소별 변경은 `wholeChanged`다. 같은 값을 한 번 더 알릴 수는 있어도 바뀐 값을 빠뜨리지는 않는다.
- 범위에서 잘린 칸은 무엇과도 같지 않다(`NetSchema::IsSame`). 원소 단위 컨테이너면 원소 하나만 잘렸어도 앞의 것을 모두 뺀 것, 지금 것을 모두 더한 것으로 준다.
- 여러 번에 나누어 쓰는 필드(강한 참조가 여럿인 struct, `ObjectRefMap`·`StructRefArray`)가 중간에 멈출 수 있다(`Busy`, 메모리). 그때는 이전 값과 견줄 칸을 **끝까지 쓸 때까지** 쥐고 있다가 한 번 알린다. 그사이 새 값이 또 와도 이전 값은 처음 것이다. 마지막에 같아졌으면 알리지 않는다. 다만 있던 객체의 필드가 멈췄을 때 값이 쓰기 전과 같으면(아직 아무것도 쓰지 못했다) 쥔 것을 놓고 다음에 다시 남긴다. 그사이 이쪽 코드가 고치면 그 값이 이전 값이다.
- 끝까지 쓰기 전에 그 객체가 없어지면 버린다. 떼어 낼 객체는 다 쓰고 알린 뒤에 떼어 낸다.
- 중간까지 쓴 뒤 다시 해도 같은 오류(타입이 맞지 않는 값, 변조한 ID)가 나면 더 쓰지 않는다. 그때 쓰기 전과 견줘 다르면 한 번 알리고 쥔 것을 버린다. 값은 바뀌었는데 알리지 않는 길을 남기지 않는다.
- 새 객체는 만든 직후의 칸과 다 쓴 뒤의 칸을 끝낼 때까지 쥔다. 듣는 곳이 없는 필드도 같다. `Initial`의 판정과 `OnAwake`가 덮은 값의 판정이 이것을 쓴다. 만든 직후의 칸은 쓰기 전에 잡는다. 다 쓴 뒤의 칸이 없으면 `OnAwake` 뒤에 받은 값을 그냥 다시 쓴다. 칸은 객체의 상태 크기와 같으므로 드는 메모리는 이번 묶음에서 생긴 객체의 상태만큼이다.
- 이전 값은 `OnReplicated`가 받겠다고 한 필드와, 원소 단위 컨테이너이고 구독자가 있는 필드만 복사한다. 뒤의 것은 `RuntimeContainerOps::values`로 만든다. 사본이 없으면(복사할 수 없는 원소, 묶음 도중에 구독) 원소별 변경은 `wholeChanged`다. 형식은 복사할 수 있는데 지금 값만 복사할 수 없는 때가 있다(복제하지 않는 멤버의 `InstancedStruct`가 복사할 수 없는 struct를 담았다). 메모리가 아닌 오류로 복사에 실패하면 미루지 않고 쓴다. 다시 해도 같다. 이전 값을 받는 함수에는 새로 만든 빈 값을 넘기고, `NetApplyContext::previous`는 null, 원소별 변경은 `wholeChanged`다. 필드마다 한 번 오류를 남기고 `net.repl.previous_lost`로 센다. 강한 참조와 Registry 컨테이너는 이전 값을 받을 수 없다(메타 컴파일러가 막는다). 이전 대상이 이미 회수됐을 수 있다.

**쓰는 동안의 통지.** Registry의 쓰기 연산은 스스로 변경 통지를 낸다. 받은 값을 객체에 쓰는 모든 자리에서 `ObjectRegistry::SuppressNotifications(access, object, field)`(RAII)로 끈다: 3의 쓰기, 4 뒤의 다시 쓰기, 미뤘다가 `ApplyPending`에서 쓰는 것. 쓰는 함수 하나가 이것을 열고 모든 자리가 그 함수를 쓴다. 메모리가 들지 않는다.

- 덮는 범위는 한 객체의 한 필드를 쓰는 호출 하나다. 여러 객체나 `Spawn`을 덮지 않는다.
- 그 안에서 도는 게임 코드는 원소 struct의 생성자·소멸자·복사뿐이다. 거기서 객체의 필드를 쓰는 것은 계약 위반이다. 지금 쓰는 필드가 아닌 통지가 나오면 어느 객체의 것이든 막고, `net.repl.suppressed_notifications`로 세고 타입과 필드를 오류로 남긴다. 반쯤 쓴 컨테이너를 게임 코드에 보이지 않으려는 것이다.
- 중첩은 계약 위반(Fatal)이다.

**첫 값(`Initial`).** 있던 객체인지, 이번에 생긴 객체인지는 부분마다 정한다. 실행 중에 더해진 component의 첫 값도 `Initial`이다.

- 견주는 기준은 만든 직후(`Spawn`이 돌아온 때)의 칸이다.
- `Apply`와 변경 통지는 내지 않는다. 끝내기 전에 값이 들어가 있어 component가 그 값으로 시작한다(6.6절).
- `OnAwake`가 받은 값을 덮을 수 있다. 서버에서 하던 초기화를 클라이언트도 하기 때문이다. 그래서 이번 묶음의 새 객체와 새 부분을 **모두** 끝낸 뒤, 받은 필드를 다 쓴 뒤의 칸과 한꺼번에 다시 견준다. 하나씩 끝내며 견주면 뒤 객체의 hook이 앞 객체를 덮은 것을 놓친다. 다르면 받은 값을 다시 쓴다. `net.repl.initial_overwritten`으로 세고 개발 빌드가 필드 이름을 한 번 경고한다(`HasAuthority()`를 보고 쓰라는 뜻이다).
  - 되돌린 필드는 5에서 `Apply` → 변경 통지 → `OnReplicated`를 모두 낸다(`Initial`). hook이 setter로 썼으면 그 값에서 나온 파생 상태가 이미 있다. 받은 값의 것으로 다시 맞춰야 한다.
  - 다시 쓰지 못하면(메모리, `Busy`) 표시를 남기고 다음 묶음에서 쓴다. 그때 위와 같이 알리고, 그 전에는 알리지 않는다. 있던 객체에서도 같다. 다시 써야 할 필드는 다 쓴 때에 한 번 알린다.
  - 객체가 받지 않은 값(타입이 맞지 않는 값, 변조한 ID)은 덮였는지 보지 않는다. 객체에는 처음부터 이쪽 값이 있었다.
- `FinishSpawn`은 `Result<NetFinishResult>`다. `NetFinishResult`는 끝내는 동안 없어진 기본 부분의 mask다(bit는 `Spawn`이 준 순서). `FinishSubobject`는 `Result<void>`다. `OnAwake`가 실패하면 host가 그 객체를 정리하고 오류를 돌려준다. 받는 쪽은 그 자리를 "버린 것"으로 두고 레코드를 읽어서 버린다. 다시 만들지 않는다. 같은 까닭으로 또 실패하고, hook이 두 번 돈다. 오류가 `OutOfMemory`여도 같다. hook이 어디까지 돌았는지 알 수 없다. 오류 로그를 남기고 `net.repl.finish_failed`를 센다. `FinishSubobject`도 같고 그 부분만 버린다.
  - hook이 새 객체를 일부러 없앤 것은 실패가 아니다. host가 성공을 돌려준다. 상태는 서버가 파괴할 때까지 쌓이고, 통지는 "놀이 상태"의 규칙으로 버려진다. 클라이언트에서 복제 객체를 없앴다는 경고(6.24절)는 나간다. 이쪽 코드가 없앤 객체에는 뒤에 온 부분을 만들지 않고, 만들어 둔 부분도 끝내지 않는다. 다른 객체의 코드가 아직 끝내지 않은 새 객체를 없앴어도 `FinishSpawn`은 부르고, 없어졌는지는 host가 가려 성공을 돌려준다. 오류 로그는 없다.
  - 루트의 `FinishSpawning`은 성공했는데 그 안에서 기본 component 하나의 `OnAwake`가 실패할 수 있다. World가 그 component를 없앤다. host는 끝낸 뒤 부분을 다시 확인해, 없어진 부분을 `NetFinishResult`로 알린다. 받는 쪽은 그 부분만 버린다.

**놀이 상태.** 통지하기 전에 host에 묻는다(`NetObjectHost::PhaseOf(root, part)`): `BeforePlay`, `Playing`, `Ending`. `Apply`, 변경 통지, `OnReplicated`, 역할 알림마다 바로 앞에서 묻는다. 셋 가운데 앞의 것이 객체를 없앨 수 있다.

- 루트가 `Ending`(파괴 대기, EndPlay를 지남)이면 그 객체의 남은 통지를 버린다. 부분만 `Ending`이면 그 부분의 것만 버린다. 파괴를 요청한 component는 frame 끝까지 살아 있으므로 handle만 보아서는 모른다.
- `BeforePlay`면 문맥의 `beforeBeginPlay`가 참이다. 부분은 자기가 시작했는지로 답한다.

**Sparks의 `Changed`.** 버리는 기준은 BeginPlay가 아니라 **그 instance의 `on Enable`이 끝났는가**다. `on Enable`은 spawn을 끝낼 때 돌고 `on Start`는 BeginPlay에서 돈다. 그 사이에 온 `Update`를 버리면 `on Enable`이 이미 옛 값으로 화면을 맞춘 뒤라 새 값이 영영 반영되지 않는다. 되돌린 필드의 통지도 `on Enable` 뒤이므로 `Changed`가 된다. `Initial`이라는 까닭만으로 버리지 않는다. 처음 받은 값에는 변경 통지 자체가 없다.

## 6.20 원소별 변경

`OnReplicated` 함수의 네 번째 모양이 `void F(const NetElementChanges<C>& changes) noexcept`다. `C`는 원소 단위 컨테이너(`NetArray`·`NetList`·`NetMap`·`NetSet`)다.

```cpp
ROCKS_PROPERTY(Replicated, OnReplicated = "OnItems") NetArray<Item> items;

void OnItems(const NetElementChanges<NetArray<Item>>& changes) noexcept {
    for (const uint32 index : changes.added) { ShowItem(items[index]); }
    for (const uint32 index : changes.changed) { UpdateItem(items[index]); }
    for (const uint32 index : changes.removed) { HideItem(changes.previous[index]); }
}
```

- 원소마다 함수를 부르지 않고 한 번에 준다. 한 묶음에 원소 백 개가 와도 화면을 한 번만 고친다. 6.12절의 `OnAdded`·`OnChanged`·`OnRemoved`를 이것으로 바꾼다.
- `added`·`changed`는 지금 컨테이너의 자리, `removed`는 이전 컨테이너의 자리다. `NetArray`·`NetList`에서는 `[]`에 쓰는 번호다. `NetMap`·`NetSet`에서는 `KeyAt`·`ValueAt`에만 쓰는 번호다(표의 칸 번호 — 빠진 칸이 있어 이어지지 않고, 순회하며 세지 않고 바로 찾는다). 양자화한 원소는 키 순서이므로 키마다의 자리는 순회하며 따로 적는다.
  - `KeyAt`·`ValueAt`은 참조가 아니라 const 포인터를 준다. 빈 칸이나 범위 밖이면 null이다. 앞의 구독자가 컨테이너를 고쳐 자리가 낡았을 때 `[]`처럼 죽지 않고 null로 드러난다. 다만 그 칸에 다른 원소가 들어왔으면 그 원소가 나온다.
  - 사본은 빈 칸 없이 채워지므로 원본과 칸 번호가 다르다. `removed`의 자리는 쓰기 전의 원본이 아니라 `previous`로 줄 **사본**을 순회해 얻는다.
- 원소 ID가 같고 내용이 다르면 `changed`다. 클라이언트가 스스로 넣은 원소의 ID가 서버의 것과 우연히 같아도 그렇다.
- 자리는 저마다 작은 것부터 준다.
- 견주는 것은 6.19절의 두 칸이다. 키 순서로 함께 지난다. 원소에 `operator==`가 필요 없다. `NetArray`·`NetList`의 키는 원소 ID다.
- 이전 값의 사본은 원소 ID와 다음 ID(`nextId_`)도 옮긴다(`ValueCopy`). 지금은 바탕 `Array`만 복사해 사본의 `IdAt`이 다른 번호를 준다. 사본을 필드에 되돌리면(실행 취소) 다음 ID도 옛 값이 되어 이미 쓴 ID가 다시 나올 수 있다. 받는 쪽은 ID가 같고 내용이 다르면 `changed`로 보므로 값은 맞게 이른다.
- **앞 단계의 코드가 컨테이너를 바꿨을 때.** `Apply` 함수나 구독자가 그 컨테이너를 고치면 뒤 단계의 자리가 틀린다. 그래서 앞 단계에서 게임 코드가 돌았으면 쓰기 전의 칸과 지금 값을 언제나 다시 견줘 자리를 새로 만든다. 바뀌었는지 묻지 않는다. 바뀜을 세는 수를 컨테이너에 두면 codec과 경로 쓰기처럼 기반 `Array`로 바꾸는 길을 놓치고, 지금 값의 칸이 같은지만 보면 키를 뺐다가 다시 넣어 자리만 바뀐 것을 놓친다. 비용은 여러 단계가 함께 듣는 컨테이너에만 든다. 견줄 메모리가 없으면 원소마다의 자리를 주지 않고 `wholeChanged`를 참으로 준다(`NetElementChanges`와 `NetElementIndices` 둘 다에 있다). 받는 쪽은 컨테이너 전체를 다시 본다.
  - 한 단계 안에서 구독자가 여럿이고 앞의 구독자가 컨테이너를 고치면 뒤의 구독자가 받은 자리는 맞지 않을 수 있다. 자리로 읽기 전에 크기를 본다. 받은 컨테이너를 클라이언트가 고치는 것 자체를 개발 빌드가 경고한다(6.24절).
- 이전 값의 만들기·복사·없애기는 `RuntimeReplicatedHandler`가 `RuntimeValueOps`로 준다. `previousOps`가 `takesPrevious`를 대신한다(null이면 받지 않는다). 복사할 수 없는 값(강한 참조를 담은 것)을 이전 값으로 받으려 하면 메타 컴파일러가 막는다(RMC3507).
- Sparks의 `ItemAdded`·`ItemChanged`·`ItemRemoved`는 이 자리를 쓰지 않는다. VM이 받기 전 값과 받은 값을 원소 ID로 견주어 낸다(ScriptRuntime 56.6절 7b-D26). 그래서 Sparks 필드에 쓰는 쪽(NW15)은 받은 원소 ID를 함께 넘기고, 객체 하나의 적용 한 번을 다 쓸 때마다 VM의 전달을 한 번 부른다.

## 6.21 `NetApplyContext`

ObjectRuntime에 둔다. Sparks 실행부와 게임 코드가 `NetReplication`에 의존하지 않고 읽는다.

| 값 | 뜻 |
| --- | --- |
| `kind` | `None`·`Initial`·`Update`·`Reconcile` |
| `object`·`field` | 지금 알리는 객체와 필드 ID(안정 ID `Guid`) |
| `beforeBeginPlay` | 그 Actor가 아직 시작 전이다 |
| `previous` | 이전 값의 주소. 복사하지 않았으면 null |
| `elements` | 원소 단위 컨테이너의 자리들과 `wholeChanged`. 아니면 null |

- 통지를 받은 코드가 다른 필드를 쓰면 그 통지는 받은 값의 통지가 아니다. 그래서 받은 값의 변경 통지는 문맥을 넘기는 전용 입구(`ObjectRegistry::NotifyReplicated`)로만 낸다. 다른 모든 통지는 도는 동안 문맥을 `None`으로 가리고 끝나면 되돌린다. 문맥이 이미 `None`이면 하는 일이 없다. 구독자는 `object`·`field`를 견주지 않아도 된다.
- setter가 부르는 `Apply` 함수와 spawn hook은 Registry를 거치지 않으므로 가려지지 않는다. 받은 값의 통지 안에서 다른 필드의 setter를 부르면 그 `Apply`는 바깥 문맥을 본다. `Apply`와 hook에서 문맥을 읽는 코드는 `NetApplyContext::Current().IsFor(object, field)`로 자기 것인지 본다.
- 값은 스레드마다 따로다. 한 프로세스에서 서버와 클라이언트가 다른 스레드로 돌 수 있다.

## 6.22 World의 자리(NW6d2)

- **배치된 Actor인지**는 `World::IsActorFromLevel(actor)`로 안다. 등록과 `HasAuthority()`가 함께 쓴다. World 상태 저장(SV5)이 같은 뜻으로 이미 둔 표시라 새로 만들지 않는다.
  - `ActorRecord::spawnedList`로는 답할 수 없다. 목록을 가를 뿐이고, 레벨에 배치된 prefab의 instance도 그 목록에 든다.
  - 참이 되는 곳은 레벨 편입(`AdoptLevel`)과, 편입이 배치된 prefab을 펼치는 길 둘이다. 편집 재생성은 앞 Actor의 표시를 옮긴다. 그 밖은 모두 거짓이다.
  - `Pawn::IsPlacedInWorld`와는 다르다. 그것은 `OpenWorld`의 `prepare`에서 코드로 만든 것도 참이다. 클라이언트에는 그 객체가 없으므로 복제에는 쓰지 않는다.
- **World가 끝나기 전의 알림**은 `GameInstanceSubsystem::OnWorldEnding(GameInstance&, World&)`다. `NetGame`에는 GameInstance Subsystem만 있고, World 쪽 hook으로는 자리가 늦다. `Logout`은 `CleanupPlayers`가 대기에 넣은 PlayerController의 EndPlay에서 돈다.
  - `GameInstance`가 `CleanupPlayers` 바로 앞에서, 붙은 Subsystem마다 역순으로 부른다. World 전환, GameInstance 종료, `BeginPlay`가 World를 시작한 뒤 실패해 버릴 때의 세 곳이다. World의 Actor와 Player가 모두 살아 있을 때다.
  - 게임 코드가 `World::EndPlay`나 `Engine::DestroyWorld`를 직접 부르면 오지 않는다. 그래서 `OnWorldClosing`이 이 hook의 일을 되풀이해도 되게 한다(이미 했으면 하지 않는다). 그 길에서는 객체의 `Ending`이 하나씩 파괴 레코드가 되고, 보내기 전에 World가 없어진다.
  - 시작하지 않은 World(`OpenWorld`가 도중에 실패, BeginPlay를 기다리는 클라이언트)는 `EndPlay`가 바로 돌아온다. Actor의 `Ending`이 없을 수 있다. 정리는 `Ending`에 기대지 않고 `OnWorldClosing`이 한다.

- **Actor 관찰자를 여럿 받는다.** 등록한 순서로 부른다. 알림은 구조체 하나(`ActorNotice`: 종류, Actor, component)다. 종류에 `Starting`, `OwnerChanged`, `ComponentAdded`, `ComponentRemoving`을 더한다.
  - 알림 도중에 관찰자를 더하고 뺄 수 있다. 더한 것은 다음 알림부터 받는다. 뺀 것은 그 뒤로 받지 않는다(지금 도는 알림에서 아직 차례가 오지 않았어도). 목록은 알림이 모두 끝난 뒤에 줄인다.
  - `AiPerceptionSystem`은 관찰자를 하나만 두는 지금 API를 쓴다(이전 관찰자를 넘겨받는 방식). 같은 단계에서 새 API로 바꾼다.
- `Starting`은 Actor의 `OnStart`와 그 component들의 `OnStart`보다 먼저다. 서버가 여기서 등록하므로 `OnStart`에서 쓴 값과 RPC가 이미 등록된 객체의 것이다.
  - **꺼진 Actor에도 온다.** 꺼진 Actor는 켜질 때까지 시작하지 않는다. 첫 시작 처리에서 미룰 때(`startDeferred`) `Starting`을 보내고, 켜져서 정말 시작할 때는 다시 보내지 않는다. 그러지 않으면 꺼 둔 채 만든 Actor가 까닭 없이 클라이언트에 없다. 켜짐은 `Actor`의 복제 필드이므로(아래) 클라이언트에서도 꺼진 채 생긴다.
  - 준비되지 않아(`IsReadyToStart`) 기다리는 Actor에는 준비된 뒤에 온다. 꺼진 Actor는 준비를 묻지 않고 바로 온다. 켜질 때 준비를 묻는다.
  - 관찰자가 없어도 보낸 것으로 적는다. 그래서 늦게 더한 관찰자는 그 Actor의 `Starting`은 못 받고 나머지 알림은 받는다. 늦게 붙는 쪽은 `World::IsActorStartAnnounced`로 이미 알린 Actor를 찾아 등록한다.
  - 이때 아직 끝내지 않은 component(`AddComponentDeferred`)가 목록에 보일 수 있다. 등록이 끝나면 `ComponentAdded`가 온다. 받는 쪽은 두 번 더하지 않게 한다.
  - `Starting`을 받은 Actor는 시작하지 않았거나 시작에 실패했어도 `Ending`을 받는다.
- `ComponentAdded`는 component의 등록이 끝난 뒤다. `AddComponentDeferred`면 `FinishComponent`가 성공한 때다. 시작 전인 Actor의 component에는 오지 않는다(`Starting`에서 처음부터 본다).
- `ComponentRemoving`은 어느 길로 없어져도 온다. World API 밖에서 파괴된 component를 `FlushDestroyRound`가 색인으로 정리하는 길도 같다. 그 길에서는 객체에 접근할 수 없으므로 받는 쪽은 handle만 쓴다. 다만 Actor가 정리될 때는 `Ending` 하나만 오고 component마다 오지 않는다. 등록에 실패해 없어지는 component는 `ComponentAdded` 없이 이것만 온다.
- 소유가 바뀌는 길이 여럿이다: `SetOwner`, spawn 인자, 레벨 편입, 편집 재생성의 직접 대입. `OwnerChanged`는 모두에서 온다. 시작 전이면 오지 않는다(`Starting`에서 처음부터 본다).
- **`Actor`의 복제 필드**는 소유자(`owner`), 원인(`instigator`), 켜짐(`enabled`), 숨김(`hidden`)이다. 언리얼의 `AActor`가 `Owner`·`Instigator`·`bHidden`을 복제하는 것과 같고, 켜짐은 언리얼에 없는 상태라 더한다. 넷 다 다른 필드처럼 3단계에서 필드에 바로 쓴다. World 함수를 거치지 않으므로 값을 쓰는 데 실패하는 길이 없다.
  - `owner`·`instigator`는 지금 리플렉션 밖의 handle이다. `WeakObjectRef<Actor>` 필드로 바꾸고 저장하지 않는다(`Transient`). 대상이 이쪽에 없으면 null이고, 오면 채워진다. 새 객체에서도 끝내기 전에 써지므로 `OnAwake`가 소유자를 본다.
  - `SetActorOwner`의 검사(없는 대상, 파괴 대기, 고리)는 권한 쪽이 이미 했다. 받는 쪽은 다시 하지 않는다. 한 frame에서 "A가 B의 소유"가 "B가 A의 소유"로 바뀌면 차례로 쓰는 동안 고리다. 두 값이 다른 frame으로 오면 frame 사이에도 고리다. 한쪽이 범위 밖이거나(`keepWhenOutOfScope`) 복제를 끝내고 남은 객체면 옛 소유자가 그대로이므로 고리가 끝없이 남을 수도 있다. 그래서 **소유 사슬을 걷는 코드는 모두 걸음 수에 상한이 있어야 한다**. `SetActorOwner`는 이미 Actor 수로 막는다. 고리에서 끝까지 못 가면 소유자가 없는 것으로 친다.
  - `owner`의 `Apply`는 World에 `OwnerChanged`를 알리게 한다(6단계). `Apply`는 생성 setter가 있어야 한다(RMC2904). `SetActorOwner`도 이 setter로 쓴다. 알림을 내는 곳은 `Apply` 하나다. `Notify`는 달지 않는다. 달면 통지 도중의 `SetOwner`가 `Busy`로 실패하는 길이 생긴다. 재생성의 handle 다시 맺기(`RemapRegenerationHandles`)도 새 필드 형식에 맞춘다. 새 객체에는 오지 않는다. `Starting`에서 처음부터 본다.
  - `enabled`·`hidden`의 `Apply`는 지금처럼 전환을 미룬다(`DeferEditEffect`). 받는 쪽 `NetGame`이 `NetReceive`의 끝, `ScriptInput` 앞에서 `World::FlushDeferredEditEffects`를 부른다. 부르지 않으면 다음 frame의 Tick 시작까지 늦는다. 그래서 `OnReplicated`에서는 `IsEnabled()`가 새 값이고 `OnEnable`·`OnDisable`은 아직 돌지 않았다. 한 `NetReceive`에서 여러 번 바뀌면 마지막 상태로 한 번 전환한다.
  - 전환을 미루는 목록에 넣을 메모리가 없으면 지금은 로그만 남기고 효과를 버린다. 꺼졌다고 답하는데 Tick은 도는 Actor가 남는다. 그래서 객체의 비트를 지우지 않고 "모두 다시 살핀다"는 표시를 세운다. 다음 flush가 World의 Actor와 component를 훑어 비트가 선 것을 처리한다. flush마다 한 번만 훑는다. 훑는 동안 또 넣지 못한 것은 그다음 flush가 찾는다.
  - `hidden`은 World의 장부에 사본이 있고 화면은 그 사본을 읽는다. 사본은 `SpawnActorDeferred`에서 한 번 맞추므로, 그 뒤에 쓴 첫 값은 화면에 나타나지 않는다. `FinishSpawning`이 시작할 때 다시 맞춘다(`SyncActorFlags`). 장부에 사본을 둔 다른 필드도 함께 맞춰진다. `enabled`는 끝낼 때 필드를 바로 읽으므로 그대로다.
  - 권한 쪽에서 setter를 거치지 않고 `enabled_`·`hidden_`·`owner_`·`instigator_`를 쓰는 길(spawn 인자, 레벨 편입, 재생성, `SetActorOwner`)도 변경 표시를 남긴다.
- **복제 component의 켜짐**(`Component::enabled`)도 복제한다. 언리얼의 `UActorComponent::bIsActive`와 같다. 복제하지 않는 component의 켜짐은 보내지 않는다. 전환 시점은 Actor와 같다.
- **복제 클래스 표시**는 타입 등록이 정한 복제 필드 수로 정한다(`World::IsReplicatedClass`). 자기나 base에 복제 필드나 RPC가 있으면 참이다(RPC는 NW7부터 센다). **`Actor`와 `Component` 자신의 복제 필드는 세지 않는다.** 세면 모든 Actor가 복제 클래스가 되어 클라이언트의 로컬 Actor가 모두 `HasAuthority()`에 거짓을 답하고 경고를 낸다. `Pawn`처럼 그 아래의 엔진 클래스는 센다. 어느 component가 복제 부분인지도 이 표시로 정한다. Sparks가 권한 구역을 빼는 판정(14.7절)도 같은 표시를 쓴다. 핫 리로드로 바뀔 수 있다. 그때 이미 있는 객체의 표시를 다시 정하는 일은 NW15다.
- `Actor::HasAuthority()`는 World 값과 Actor 레코드의 두 표시("복제로 받음", "묶음에 복제 클래스가 있음")로 답한다(엔진 런타임 44.9절). 받은 Actor는 클라이언트가 만든 직후 `World::MarkActorReceived`로 표시한다. prefab처럼 묶음으로 편입하는 Actor는 편입 인자 `ActorAdoptOptions::received`로 표시한다(6.59절). 편입 한 번에 `OnAwake`까지 돌기 때문이다. 레벨에 배치된 Actor는 복제가 켜져 있으면 복제로 받은 것과 같다. 복제 클래스가 아니어도 그렇다. 상태의 주인이 서버다(6.50절). `Component::HasAuthority()`는 루트 Actor의 답이다.

## 6.23 서버(NW6d3)

**게임이 부르는 자리.** `ActorReplication`(6.1절)은 편집하는 설정 struct라 자기 Actor를 모른다. 함수는 `Actor`에 둔다. World 모듈은 `NetReplication`에 의존하지 않으므로 함수는 관찰자 알림을 보내고, 등록은 `NetGame`이 한다.

| 함수 | UE | 알림 |
| --- | --- | --- |
| `Actor::SetReplicated(bool)` | `SetReplicates` | `ReplicationChanged` |
| `Actor::SetReplicationFilter(filter, name)`·`SetReplicationFilterData(data)`(NW8e, 7.25절) | `bAlwaysRelevant` 등을 직접 바꿈 | `ReplicationChanged`. 같은 값이면 `ReplicationFilterRepeated` |
| `Actor::StopReplication(keepOnClients)` | `TearOff` | `ReplicationStopped` |
| `Actor::AddReplicatedSubobject(object)` | `AddReplicatedSubObject` | `SubobjectAdded` |
| `Actor::RemoveReplicatedSubobject(object)` | `RemoveReplicatedSubObject` | `SubobjectRemoved` |

- 알림은 시작을 알린 Actor의 것만 간다(엔진 런타임 44.13절). 시작 전에 부른 것은 `Starting`에서 값으로 읽는다.
- 더한 객체의 목록은 `ActorRecord`가 포인터 하나로 갖고, 처음 더할 때 만든다(`World::ReplicatedSubobjects`). 레코드와 함께 없어지므로 정리하는 길을 따로 두지 않는다. handle만 들고 수명은 게임 몫이다. 넣을 메모리가 없으면 함수가 `OutOfMemory`를 돌려준다.
- 더할 수 있는 것은 Outer 사슬에 그 Actor가 있고 복제 필드가 있는 객체다. component는 저절로 복제하므로 `InvalidArgument`다.
- 게임이 끝낸 것(`netStopped`)과 등록을 포기한 것(`netRefused`)은 `ActorRecord`의 bit다. 적는 데 메모리가 들지 않는다. `SetReplicated(true)`가 둘 다 지운다. 등록할지는 `World::WantsActorReplication` 하나로 묻는다(켜짐, 끝내지 않음, 포기하지 않음). 끝낸 뒤 다시 켜면 새로 등록한 객체다. 클라이언트에 남겨 둔 옛 Actor는 그대로 남는다. 핫 리로드로 Actor를 다시 만들면 두 bit와 목록을 옮긴다. 목록의 handle이 다시 만든 객체면 새 handle로 바꾸고, 옛 Actor와 함께 끝난 객체면 뺀다. 시작을 알린 Actor면 그때마다 `SubobjectRemoved`와 `SubobjectAdded`를 알린다. 옮기는 때는 옛 Actor의 정리 hook이 모두 끝난 뒤다. 그 안에서 끄거나 뺀 것까지 새 Actor가 이어받는다. 편집 데이터가 없는 빌드는 엔진 필드를 옮기지 않으므로 설정(`Actor::Replication`)도 따로 옮긴다.
- 게임이 빼지 않고 버린 객체는 다음에 더할 때 목록에서 빠지고, 그때도 `SubobjectRemoved`를 알린다.
- 끝냈거나 포기한 Actor의 설정을 편집 화면에서 켜도 복제하지 않는다. 다시 켜는 것은 `SetReplicated(true)`뿐이다. 까닭은 `net.object`가 보여 준다(NW6d6).
- 받은 Actor(6.22절)에 부르면 `InvalidArgument`이고 Actor마다 한 번 경고한다. 서버가 옮기는 레벨에 배치된 Actor도 같다(6.50절).
- `cullDistance`는 `Spatial`이 쓴다(7.14절). `priority`·`minInterval`·`distanceInterval`은 7.18·7.19절이 쓴다. `Custom`은 `filterName`의 필터가 정하고 `filterData`를 그 필터에 준다(7.25절). 그 이름의 필터가 없으면 소유 연결에만 가고 이름마다 한 번 오류를 남긴다. 모두에게 보내면 감추려던 것이 샌다. Pawn·PlayerController 같은 프레임워크 클래스의 기본값은 NW6f에서 정한다.

**타입 표.** World를 열 때 등록된 클래스를 TypeId 순으로 훑어 만들 수 있고 복제 필드가 있는 것의 schema를 모은다. component는 `Component` 자신의 복제 필드(`enabled`)보다 많이 가진 것만 넣는다. 모든 component가 `enabled`를 물려받으므로 그것까지 세면 모든 component가 복제 부분이 된다. 양쪽이 같은 순서로 만들므로 번호가 같다. 목록이 다른 상대는 NW6f의 해시가 거절한다. schema를 만들 수 없는 타입(복제할 수 없는 필드나 RPC의 인자)이 하나라도 있으면 표 전체의 실패이고 복제를 열지 않는다. 까닭은 타입마다 로그에 남기고, 고칠 것이 한 번에 보이게 끝까지 살핀다. 빼고 열면 두 쪽이 똑같이 빼므로 접속은 되고, 그 클래스의 복제만 조용히 사라진다. 메모리가 없어 만들지 못한 것도 표 전체의 실패다. 표에 없는 타입의 객체는 등록을 포기한다. World를 닫을 때 비운다. 쥐고 있으면 모듈을 내릴 수 없다. 연 뒤에 등록된 타입은 표에 없다. 만드는 시간은 World를 열 때 한 번이고 로그로 남긴다. SandboxServer(Debug, 클래스 39개, 다른 빌드로 CPU가 100%인 기계)에서 다섯 번 잰 값은 0.71·0.71·0.73·1.38·7.66 ms다.

**등록.** `Starting`에서 `replication.enabled`인 Actor를 등록한다. 이미 등록됐으면 그대로 둔다. 레벨에 배치된 Actor는 편입이 끝날 때 레벨과 함께 등록된다(6.55절). 시작 전에 `replication.enabled`를 바꾸면 그때의 값을 본다. 시작한 뒤에 켜고 끄는 것은 `Actor::SetReplicated`이고, 켜면 등록, 끄면 `Unregister`다. 한 tick 안에서 켜고 끄기를 되풀이해도 마지막 값대로 된다.

알림을 받는 규칙은 넷이다. 관찰자가 여럿이고 알림이 겹칠 수 있어, 알림의 순서를 믿지 않고 지금 상태를 다시 묻는다.

- `ReplicationChanged`는 언제나 `WantsActorReplication`을 다시 묻는다. 참이면 등록하고 거짓이면 푼다. 이미 등록한 것이면 필터의 설정과 반경만 바꾼다(`NetServerReplication::SetAudience`, 7.14·7.26절). 다시 등록하면 클라이언트의 객체가 새로 생긴다.
- 등록하지 않은 Actor의 `SubobjectAdded`·`SubobjectRemoved`·`ReplicationStopped`는 버린다. 등록할 때 목록을 읽는다.
- 이미 더한 객체의 `SubobjectAdded`는 건너뛴다.
- World를 `GameInstance`를 거치지 않고 직접 파괴하면 `OnWorldEnding`이 오지 않는다. 그때는 복제가 살아 있는 채로 모든 Actor의 `Ending`을 받아 푼다.
- `ReplicationStopped`는 `keepOnClients`면 떼어 내고, 아니면 `Unregister`다.

누가 받는지는 7.13절이 정한다. `keepWhenOutOfScope`는 `OwnerOnly`의 소유자가 바뀔 때 이미 쓴다. 배치된 Actor는 편입 때 등록하므로 `OnAwake`가 등록 뒤에 바꾼 설정과 목록을 `Starting`에서 다시 맞춘다.

- **실행 중에 prefab으로 만든 Actor**는 NW6e5(6.59절)까지 등록하지 않는다. 클라이언트가 같은 prefab으로 만들려면 생성 레코드에 prefab 에셋이 있어야 하고, 그 에셋을 기다리는 길(6.6절)이 있어야 한다. 클래스만 보내면 부분의 목록이 달라 연결이 닫힌다. 복제가 켜져 있으면 prefab마다 한 번 경고한다. 레벨에 배치된 prefab은 레벨의 것으로 등록한다(6.50절).
- **기본 부분**의 1번은 언제나 `NetTransform`이다(6.28절). 그 뒤는 클래스 기본 객체가 가진 복제 component다. 양쪽이 같은 목록을 갖는다. 순서는 기본 객체의 순서이고, 이 Actor의 component와는 `SubobjectGuid`로 맞춘다. 이름은 실행 중에 바뀔 수 있다.
- 시작 전에 없어진 기본 부분은 빈 자리로 등록한다. 그러려면 `NetObjectDesc`가 부분마다 객체와 타입을 받아야 한다(`NetBasePart{object, type}` — `object`가 null이면 빈 자리). 받는 쪽은 첫 레코드의 구성으로 그 부분을 없앤다. 부분의 타입은 살아 있는 객체가 아니라 클래스의 펼친 subobject 표(`Schema().subobjects[i].type` — `SubobjectClass`로 바꾼 타입이 들어 있다)에서 읽는다. 받는 쪽이 표의 타입으로 만들기 때문이다. 게임이 필드를 갈아 끼워 실제 타입이 표와 다르면 그 자리는 빈 자리로 등록하고, 실제 객체는 더한 것으로 보낸다.
- 기본 목록에 없는 복제 component는 `AddSubobject`로 더한다. 시작 전에 더한 것도 같다.
- **component가 아닌 소유 객체**(06의 6.7절, 엔진 런타임 44.9절)는 저절로 등록하지 않는다. 언리얼처럼 게임이 이름을 대어 더한다(`Actor::AddReplicatedSubobject`, `RemoveReplicatedSubobject`). 언제나 "더한 것"으로 간다. 기본 부분으로 치지 않으므로 양쪽의 순서를 맞출 일이 없다. 받는 쪽 host는 Registry에 객체를 만들고 그것이 부분인 동안 스스로 잡아 둔다(`RootRef`). 빠지면 놓는다. 떼어 낼 때도 놓으므로, 그 뒤에는 Actor의 복제된 강한 참조가 살려 둔다. 복제 필드가 있는 타입의 객체를 복제된 강한 참조가 가리키는데 부분으로 더하지 않았으면 개발 빌드가 타입마다 한 번 경고한다.
- 복제 component는 권한 쪽에서만 더한다. 클라이언트에서 더하면 로컬 것이고 개발 빌드가 경고한다.
- 기본 부분으로 치는 객체는 살아 있고, 이 Actor의 것이고, 타입이 표와 같고, 앞 자리에서 쓰지 않은 것이다. 하나라도 아니면 빈 자리다. 두 필드가 한 객체를 가리켜도 번호는 하나다.
- 기본 목록은 등록할 때마다 클래스의 표에서 읽는다. 타입마다 만들어 두지 않는다. 핫 리로드 때 비울 것이 없다.

**등록 실패.** 메모리가 없으면 "모두 다시 살핀다"는 표시 하나를 세우고, 다음 `NetSend`에서 World의 Actor를 훑어 등록하지 못한 것과 더하지 못한 부분을 다시 한다. 다시 할 목록은 두지 않는다. 목록에 넣을 메모리도 없을 수 있어 훑는 길은 어차피 있어야 하고, 길이 둘이면 드문 쪽을 시험하기 어렵다. 메모리가 모자란 frame에만 도는 일이라 비용은 문제가 아니다. 훑는 도중에 또 실패하면 표시가 남는다.

- 훑을 때 건너뛰는 것: 시작 전, 끝나는 중, 배치된 것, prefab의 것, 게임이 `StopReplication`한 것, 등록을 포기한 것. 뒤의 둘은 Actor마다 bit로 적는다.
- 송신 패스가 스스로 푼 등록(6.17절)은 다시 하지 않는다. 처음 상태를 읽기 전에 파괴 요청된 객체라 `Ending`이 뒤따른다. 한 tick에 생기고 없어지는 객체는 흔하므로 그때마다 World를 훑으면 비싸다. 예외는 핫 리로드다. 타입이 바뀐 객체의 상태를 다시 만들 메모리가 없으면 `Ending` 없이 등록이 풀리고 오류가 남는다. 이때 다시 등록하는 것은 핫 리로드를 잇는 NW15가 맡는다.
- 그 밖의 실패(상한, 복제할 수 없는 타입)는 다시 하지 않는다. 오류를 남기고 그 Actor는 복제하지 않는다. `net.object`가 까닭을 보여 준다. 그사이 없어진 Actor(`StaleHandle`, `Destroyed`)는 실패가 아니다.
- 더한 부분 하나가 그렇게 실패하면 그 부분만 뺀다. Actor와 다른 부분은 그대로 간다. 오류는 객체마다 한 번 남긴다.
- 게임은 멈추지 않는다. GameState·PlayerController·PlayerState처럼 없으면 접속이 성립하지 않는 객체는 그 연결을 닫는다(NW6f).

**해제.** `Ending`에서 `Unregister`한다. `StopReplication`으로 끝낸 것은 이미 풀렸다. 알림 없이 회수된 객체는 다음 패스가 정리한다(6.17절). component는 `ComponentRemoving`에서 `RemoveSubobject`한다.

**소유 연결.** Owner 사슬을 따라 PlayerController까지 올라가 찾는다. PlayerController 자신도 자기 연결의 소유다.

- 다시 계산하는 때: 등록할 때, `OwnerChanged`, PlayerController에 연결이 붙거나 떨어질 때, 사슬 가운데의 Actor가 없어질 때. 그 Actor를 사슬에 가진 등록 객체를 모두 다시 본다. World에는 아래로 찾는 색인(Owner → 소유물)이 없다. `NetGame`의 서버가 **소유 트리**를 갖는다. 마디는 등록한 객체와 그 사슬에 든 모든 Actor다(가운데에는 등록하지 않은 Actor도 있다). 소유자가 바뀌면 마디를 옮기고 그 아래만 다시 본다. 등록한 객체도 자식도 연결도 없는 마디는 지운다. 마디를 만들 메모리가 없으면 소유 연결이 없는 것으로 두고 다음 `NetSend`에서 다시 한다. `OwnerOnly`가 남에게 새지 않는 쪽이다.
- 시작하지 않은 Actor는 `OwnerChanged`도 `Ending`도 알리지 않는다. 사슬에 그런 Actor가 있으면 소유자가 바뀌어도 모르고 옛 연결로 계속 보내게 된다. 그래서 `IsActorStartAnnounced`가 거짓인 Actor의 마디에 표시를 하고 `NetSend`마다 그 소유자를 다시 읽는다. 고리에 든 마디와 소유자의 마디를 만들지 못한 것도 같다. 보통은 비어 있다.
- `Ending`에서 다시 걸을 때는 끝나는 Actor를 없는 것으로 친다. 그때는 약한 참조가 아직 풀린다.
- 사슬은 64단까지 본다. 넘으면 소유 연결이 없는 것으로 치고 오류를 남긴다.
- 조종 연결(`SetController`)은 소유와 따로다. `NetSend`에서 `BeginPass` 앞에 접속자마다 PlayerController의 Pawn을 지난 값과 견주어 다르면 정한다. 맡고 놓는 길이 여럿이라 알림에 기대면 빠뜨릴 수 있고, 견주는 비용은 접속자 수에 비례한다. 실패하면 지난 값을 그대로 두어 다음에 다시 한다.

**세션.** 접속자가 `Ready`가 되면 `AddConnection` → `Login` → PlayerController의 연결 정하기 → 시작의 순서다. `Login`이 만드는 PlayerController의 소유 연결 번호가 먼저 있어야 한다. 중간에 실패하면 거꾸로 되돌리고 연결을 닫는다. 나가면 `Logout` → `RemoveConnection`이다. 세션 ID와 복제의 연결 번호는 같지 않으므로 대응표를 `NetGame`이 갖는다. 떠난 연결의 결말은 세션이 넘기지 않는다.

**송신.** `NetSend`에서 다시 할 등록 → `BeginPass` 한 번 → 연결마다 `SendLargeRecords` → 세션의 송신이 `WriteState`를 부른다. `BeginPass`가 실패해도 뒤를 계속한다. 담긴 것까지 보내고 나머지는 다음 패스가 한다.

**World가 끝날 때.** 6.22절의 `OnWorldEnding`에서 관찰자를 풀고 복제를 바로 없앤다. 그래서 객체의 `Ending`이 하나씩 파괴 레코드를 만들지 않는다. World를 닫는 순서는 `OnWorldEnding` → Player를 정리 대기에 넣기 → EndPlay(그 안에서 `Logout`) → `OnWorldClosing`이다.

- 없앤 뒤에 오는 `Logout`, 연결의 결말, 메시지의 결말, 송신은 복제가 없는 것으로 보고 넘어간다. EndPlay에서 스스로 `SetReplicated(false)`를 부르는 게임 코드도 그대로 돈다. 듣는 쪽이 없을 뿐이다. 객체를 남겨 두고 "닫힌 상태"를 갖게 하지 않는 까닭은 함수마다 닫혔는지 묻는 자리를 빠뜨릴 수 있기 때문이다.
- `OnWorldEnding`이 오지 않는 길에서는 `OnWorldClosing`이 같은 일을 한다. 이미 했으면 하지 않는다.
- World EndPlay·Shutdown에는 `LevelChange::Removing`이 오지 않는다.

## 6.24 클라이언트(NW6d4)

- `Spawn`은 `SpawnActorDeferred`, `FinishSpawn`은 `FinishSpawning`이다. 만든 Actor에 "복제로 받음" bit를 먼저 세운다. hook에서 `HasAuthority()`를 물어도 맞는 답이 나온다.
- **받은 위치.** `FinishSpawning`은 root가 이미 있으면 Component를 등록하기 전에 Spawn 위치를 쓴다(엔진 런타임 17.3절 ERD196). 그래서 처음 위치는 `FinishSpawn` 앞에 정해져 있어야 `OnRegister`·물리 body·`OnAwake`가 원점이 아니라 받은 자리를 본다.
  - `Spawn`은 `SpawnParams`에 위치를 넣지 않는다(`hasTransform`이 거짓). 넣으면 `FinishSpawning`이 뒤에 받은 값을 Spawn 위치로 덮는다.
  - 처음 위치를 넘기는 길은 6.31절이다. 두 경우를 모두 다룬다: root가 선언 subobject라 등록 전에 있는 Actor, 그리고 root를 `OnRegister`나 `OnAwake`에서 만드는 Actor(받을 때는 root가 없다). 뒤의 것은 `FinishSpawning`이 root가 생긴 뒤에 쓰는 자리를 함께 쓴다.
  - `OnAwake`가 root를 바꿔 끼우면 `FinishSpawning`은 새 root에 위치를 쓰지 않는다. 서버와 클라이언트가 같은 코드를 지나므로 새 root의 위치도 받은 값으로 맞춘다. NW6d5의 시험에 넣는다.
- **Level.** 실행 중에 만든 Actor는 서버의 어느 Level에 있었든 persistent Level에 넣는다. 셀의 Level에 넣으면 이쪽 셀이 내려갈 때 서버가 살려 둔 객체가 없어진다. 수명은 서버가 정한다. 서버에서 셀이 내려가 없어지면 파괴 레코드가 온다. 서버의 Level은 보내지 않는다. 받은 Actor의 수명은 이쪽 레벨과 상관이 없고, 그 레벨이 이쪽에 없을 수도 있다. Owner와 Instigator는 6.22절의 복제 필드다.
- 받은 Actor는 World가 시작하기 전에 만들어도 게임 중에 만든 것으로 친다(`SpawnParams::spawnedDuringPlay`). 레벨의 것이 아니다.
- 만든 Actor의 기본 부분은 `NetTransform` 하나와, 서버와 같은 함수(`NetReplicatedTypes::ReadBaseParts` — 클래스의 subobject 표)로 찾는다. 수나 타입이 다르면 `TypeMismatch`다. 콘텐츠가 다르다는 뜻이므로 타입 이름을 남기고 연결을 `ContentMismatch`로 닫는다(`NetClientReplication::HasTypeMismatch`). 게임이 생성자에서 비운 자리처럼 이쪽에만 객체가 없으면 그 Actor만 만들지 못한 것으로 한다.
- `SpawnSubobject`는 `AddComponentDeferred`, `FinishSubobject`는 그 끝내기다. 그 전에 Actor의 `FinishSpawning`이 함께 끝냈거나 다른 hook이 끝냈으면 성공으로 친다. component가 아닌 타입이면 `World::NewNetObject`가 Actor를 Outer로 만들고 World의 Actor 레코드가 잡아 둔다(6.23절). 표에 없는 타입이면 `NotFound`, Actor면 `InvalidArgument`이고 그 부분은 만들지 않는다. 내용이 다르거나 망가진 서버가 보낼 수 있다. 이름은 이쪽에서 새로 붙인다. 서버의 이름과 다를 수 있으므로 게임은 이름으로 찾지 않는다. 받는 쪽이 잡으면 World를 직접 파괴하는 길에서 놓을 때가 없어 World가 닫히지 않는다.
- **끝내기의 실패와 게임이 없앤 것을 가른다.** `World::DidActorFail`과 `World::DidComponentFail`로만 가른다(엔진 런타임 44.14절). 오류 코드로 가르지 않는다. hook이 돌려준 오류가 그대로 오므로 `Destroyed`로 실패할 수도 있고, 스스로 없앤 뒤 다른 오류를 돌려줄 수도 있다. 다른 객체의 hook이 먼저 끝냈거나 없앴어도 같은 판정을 거친다. 한계가 하나 있다. 값을 다 쓰지 못해 기다리는 객체를 다른 코드가 끝내다 실패하면, 다음 수신 전에 World가 정리해 실패였다는 것을 알 수 없다. 이쪽에서 없앴다는 경고가 대신 나간다. 객체가 이쪽에 없는 것은 같고, 실패의 까닭은 끝내기를 부른 코드가 돌려받는다.
- **수명.** 받은 Actor의 `LifeSpan`은 이쪽에서 세지 않는다. 언리얼의 `SetLifeSpan`도 권한 쪽에서만 센다. 세면 서버보다 먼저 없어진다. 서버가 놓으면(`Detach`) `World::ReleaseReceivedActor`가 그때부터 센다. 이제 없애 줄 쪽이 없다. 권한은 놓은 뒤에도 생기지 않는다.
- **엔진이 스스로 없애는 길.** 서버가 놓기 전에는 이쪽 엔진이 받은 Actor를 없애지 않는다(`World::IsActorHeldByServer`). killZ와 월드 경계(`Actor::CheckStillInWorld`, 이동 component), 데칼의 fade, 끝난 효과의 `EffectActor`가 그렇다. 할 일을 마치면 스스로 없어지는 component(데칼, 효과, 소리)도 서버가 복제하는 부분이면 남는다(`World::DestroyFinishedComponent`). 예측이 틀린 것만으로 서버가 살려 둔 것이 없어지면 되돌릴 길이 없다. 언리얼의 `CheckStillInWorld`도 권한 쪽에서만 없앤다.
- **알림.** 모든 빌드가 타입마다 한 번 경고한다. 서버는 그대로이고 이쪽만 달라지는 일이라 증상만으로는 찾기 어렵다.
  - 게임 코드가 받은 Actor나 그 부분을 이쪽에서 없앰. 레코드는 상태에만 쌓이고 서버가 파괴하면 정리된다. World가 끝나며 없앤 것과 서버가 놓은 Actor는 뺀다. 끝낸 뒤 시작하기 전에 없앤 Actor는 알리지 못한다(World가 시작하지 않은 Actor의 끝을 알리지 않는다 — 44.13절).
  - 이쪽에서 만든 Actor나 component가 복제 클래스임. 서버에는 없는 객체다. 레벨에 배치된 Actor는 뺀다.
  - 클라이언트가 복제 필드를 쓰는 것의 경고는 NW6d6에서 한다. setter를 거치지 않은 쓰기까지 찾으려면 `VerifyDirty`처럼 받은 값과 견줘야 한다. 되돌리지는 않는다. 다음 변경이 덮는다.
- `SetRole`은 할 일이 없다. 값은 `NetClientReplication`이 갖는다(`RoleOf`). Pawn에 조종이 바뀐 것을 알리는 일은 NW6f다.
- 수신 단계의 끝에 미룬 켜짐·숨김의 효과를 낸다(`World::FlushDeferredEditEffects` — 6.22절).
- **거절된 frame.** 읽던 수신이 끝나자마자 닫는다. 형식이 틀린 `State` frame이나 메시지는 까닭(타입, 필드, index, 순번)을 남기고 그 연결을 바로 닫는다(`ProtocolViolation`). 서버의 상태를 다시 맞출 길이 없다. 위반 한도(2.8절)를 기다리지 않는다. 그 묶음에서 앞서 읽은 레코드도 객체에 적용하지 않는다(6.19절의 실패 상태). 틀린 상대가 보낸 값으로 게임 코드를 돌리지 않는다. 메모리가 없는 것은 `Retry`이고 닫지 않는다. 그때는 앞 레코드를 적용한다.
- 게임이 `World::EndPlay`를 바로 부르면 World는 남아 Tick을 돌 수 있다. 그 뒤의 상태는 읽지 않는다(다음 수신 단계에 받는 쪽을 없앤다).
- 스크립트 hot reload가 받은 Actor를 재생성하면 받는 쪽은 옛 Actor를 가리킨다. 새 Actor는 서버의 변경을 받지 못한다. NW15에서 잇는다.
- **수명.** `NetClientReplication`은 연결이 아니라 World에 딸린다. `NetHost`가 World를 열 때 만들고 World를 닫을 때 없앤다. 세션이 끝나 클라이언트 host가 없어져도(`NetHost::Tick`의 `FinishClient`) 남는다. `NetReceive` 자리도 World를 닫을 때까지 그대로 둔다.
  - 접속을 닫은 뒤 World가 남아 있는 동안 객체는 마지막 상태로 남는다. 실패 상태가 아니면 `ApplyPending`은 계속 돈다. 에셋을 기다리던 객체가 그제서야 나타날 수 있다. 이미 받은 상태의 일부다.
  - 실패 상태면 끝내지 않은 Actor는 끝내지 않은 채 남는다. 시작하지도 보이지도 않는다. World가 닫히거나 `Clear`할 때 없어진다.
  - 재접속은 새 접속의 첫 상태를 읽기 전에 `NetHost::Tick`에서 `Clear`한다. 받는 단계 밖이다.
- **World가 끝날 때.** 서버처럼 `OnWorldEnding`에서 없앤다. 객체는 World가 없애므로 host를 부르지 않는다. 그 뒤에 온 frame은 아래의 World가 없는 동안과 같이 다룬다.
- **World가 없는 동안**(전환 중) 온 `State` frame과 복제 메시지는 읽지 않고 받은 것으로 한다. 서버는 `WorldReady`를 받은 뒤에 `AddConnection`을 하므로 새 World의 것은 아직 오지 않는다. 앞 World의 것은 버려도 된다.

## 6.25 진단

- 필드를 읽지 못하면 타입·필드·index·순번을, 쓰지 못하면 거기에 까닭을 남긴다. 객체를 가리키는 로그는 모두 index와 generation을 함께 적는다.
- 만들지 못하거나 쓰지 못한 채 오래 기다리는 객체(`net.repl.asset_wait_warn`과 같은 5 s)를 한 번 경고한다. 까닭과 함께다.
- 명령과 검증 설정, 등록되지 않은 객체를 가리키는 필드의 경고, 적용 기록은 [6e장](06e-ReplicationDiagnostics.ko.md)이 정한다(NW6d6).

## 6.26 시험

- 순서: 한 묶음에 생성·갱신·역할·떼어 내기·파괴가 섞인 모든 짝, 서로 가리키는 새 객체, 같은 번호의 떼어 내기와 생성, 한 패킷의 두 frame, frame과 큰 메시지.
- 되돌아 들어옴: 각 단계의 게임 코드가 자기·다른 객체를 없애기, 만들기, 부분 더하고 빼기, 다른 필드 쓰기, 구독하고 끊기, 받은 컨테이너 바꾸기.
- 판정: 형식마다(회전, 각도, `Text`, 소수, 방향, 참조, 컨테이너) 같은 값이 다시 오면 알리지 않음, 정밀도 아래의 차이, 클라이언트가 먼저 고친 값, 참조의 대상이 오고 가고 다시 옴, 양자화할 수 없는 이쪽 값.
- 메모리와 `Busy`: 모든 할당 자리에서 한 번씩 실패시켜, 쓴 것은 반드시 한 번 알리고 쓰지 않은 것은 알리지 않음을 센다. 나누어 쓰는 필드가 중간에 멈춘 채 새 값이 오는 경우.
- 임의 시험: 6.17절의 수렴 시험에 통지를 붙인다. 구독자가 통지만으로 만든 사본이, 묶음이 끝날 때마다 객체의 값을 양자화한 것과 같아야 한다. 원소별 변경으로 만든 사본도 같다. 묶음 도중에는 같지 않을 수 있다.
- 4차 리뷰가 찾은 장면: 클라이언트의 평범한 로컬 Actor는 `HasAuthority()`가 참이고 경고가 없음, 복제 component를 붙이면 거짓; 소유가 한 frame에서 뒤집힘과 두 frame에 나뉘어 뒤집힘(고리인 동안 사슬을 걸음); 통지가 새 소유자를 봄; `enabled`가 한 `NetReceive`에서 두 번 바뀜, 전환이 `ScriptInput` 앞에 끝남; 복제 component의 켜짐; 꺼진 Actor·준비되지 않은 Actor의 RPC 대기, 기다리는 RPC가 있는 객체의 파괴와 떼어 내기(NW7); 중간까지 쓴 필드가 있는 떼어 내기를 묶음 끊기와 `Clear`와 실패 상태에서 놓음; 끊은 뒤의 나머지가 틀림, 메모리가 없음; 끊은 앞부분의 통지가 연결을 닫음; 4 뒤의 다시 쓰기가 통지를 새지 않음; 끝내기를 기다리는 객체의 역할 변경; 생성 뒤에 온 같은 번호의 파괴 레코드.
- 5차 리뷰가 찾은 장면: 억지로 놓기에서 끝내지 않은 새 부분, 실패한 `FinishSpawn`·`FinishSubobject`, 되돌리지 못한 필드, 서로를 가리키는 여러 객체(통지가 끝나지 않은 객체를 보지 않음); 끊은 뒤 `Retry`와 그사이 이쪽 코드가 고친 필드; 통지가 없앤 객체를 다음 통지가 봄; 숨긴 채 받은 새 Actor가 보이지 않음; 효과 목록의 메모리 실패 뒤 다음 flush; 접속을 닫은 뒤 늦게 온 에셋, 송신 중에 닫힌 연결, 재접속 전의 `Clear`; 끝없이 남는 소유 고리; `OwnerChanged`가 한 번만 옴; 꺼진 Actor를 켜며 보낸 RPC, 나중에 더한 component의 RPC와 루트의 순서(NW7).
- 3차 리뷰가 찾은 장면: 거절된 frame 뒤의 `ApplyPending`·`ReadState`·`ReadMessage`·`Clear`(앞 레코드가 객체에 가지 않음); 떼어 내기를 기다리는 객체와 끝내지 못한 새 객체가 있을 때의 `Clear`; 묶음을 끊는 생성; 통지를 받은 코드의 `Disconnect`와 `OpenWorld`; BeginPlay 전에 닫는 World; `EndPlay`·`DestroyWorld`를 직접 부르는 길; `OwnerOnly` 값과 소유가 한 frame에 옴(통지가 새 역할을 봄); 꺼진 채 만든 복제 Actor와 뒤에 켜기; 성공한 `FinishSpawning` 안에서 실패한 기본 component; `OnAwake`가 자기를 없앰; 통지가 부분만 없앤 뒤 그 부분의 남은 통지; 통지가 목록에 남은 필드를 고침; 셀에 생긴 Actor; component 아닌 부분의 더하기·빼기·떼어 내기; 받은 Owner가 늦게 옴; 한 프로세스의 서버와 클라이언트 World(문맥과 이름 표가 섞이지 않음).
- 2차 리뷰가 찾은 장면: 한 `NetReceive`에 생성과 갱신이 다른 패킷으로 온 뒤 Sparks의 `Changed`; BeginPlay를 기다리는 동안의 갱신; 파괴가 다른 레코드 뒤에 온 frame; `OnAwake`의 setter가 덮은 필드의 `Apply` 파생 상태; 0 → 5 → 0과 0 → 5 → 5로 덮고 되돌림, 되돌리기 실패; 떼어 내기를 기다리는 객체가 참조의 주인·대상일 때와 그 번호의 생성·갱신·파괴; `FinishSpawn`이 실패한 객체를 가리키던 필드; 이쪽 값이 범위 밖; 영구 오류로 반만 쓴 컨테이너; `Apply`가 경로·codec·통째 대입으로 바꾼 뒤의 자리; 원소 생성자·소멸자의 쓰기; 통지 안에서 부른 setter의 `Apply`가 읽는 문맥; `StopReplication` 뒤의 훑기; `AddSubobject` 실패의 재시도; prefab·배치 Actor의 알림; World가 끝나는 중의 `Logout`과 `Ending`.
- 서버 등록(NW6d3): 등록하고 부분을 더하는 모든 할당 자리에서 한 번씩 실패한 뒤 다음 `NetSend`에서 회복함; 포기한 부분 하나가 Actor를 막지 않음; 거르기를 실행 중에 바꿈; 사슬이 고리·65단·시작 전 가운데 Actor를 지남; 접속이 끊긴 뒤 새 접속이 같은 연결 번호를 받음; `OnWorldEnding` 뒤의 `Logout`과 결말.
- World: 시작 전·`OnAwake`·`OnStart`에서 더한 component, 시작 전에 없앤 기본 component, 사슬 가운데의 소유 변경, 시작 실패, 우회 파괴, 관찰자 목록이 알림 중에 바뀜.
- 끝에서 끝까지: 손실·지연을 넣은 메모리 소켓으로 서버와 클라이언트 World를 잇는다. 접속·나감·World 전환을 섞는다.

## 6.27 함께 고치는 문서

| 문서 | 내용 |
| --- | --- |
| 2.8절 | 틀린 `State` frame은 위반 한도를 기다리지 않고 닫음 |
| 6.6·6.12절 | 만들기·끝내기의 실패, BeginPlay를 기다린 RPC의 자리, `OnAdded`·`OnChanged`·`OnRemoved`를 `NetElementChanges`로 |
| 6.7절 | component가 아닌 소유 객체는 이름을 대어 더함 |
| 6.17절(06b) | 통지 묶음, 묶음을 끊는 때, 거절된 frame의 앞 레코드 |
| 7.11절 | 3단계의 순서(BeginPlay는 `ScriptInput` 뒤, 역할, RPC, 떼어 내기), 읽기 실패 뒤, Sparks가 버리는 기준 |
| 6.14·8.6절 | 복제 클래스에서 `Actor`·`Component` 자신의 필드를 뺌 |
| 8.4절 | 클라이언트에서 시작하지 않은 객체의 RPC는 루트의 대기열에서 기다림 |
| 10장 | `net.repl.initial_overwritten`·`suppressed_notifications`·`finish_failed`·`previous_lost`, `net.rpc.dropped.not_started` |
| 엔진 런타임 44.4·44.9·44.12절 | 객체 단위 `HasAuthority`, 관찰자 여럿, `GameInstanceSubsystem::OnWorldEnding`, `IsPlacedInLevel`, `Actor`의 복제 필드, component가 아닌 소유 객체 |
| Sparks 5.3·14.3절 | 활성화 전의 기준은 `on Enable`이 끝났는지. 생성과 함께 온 RPC는 켜진 객체면 `on Start`가 불린 뒤에 실행(`on Start`가 기다리는 중일 수는 있음) |
| Sparks 14.4·14.7절 | 꺼진 instance의 RPC는 첫 시작 처리 뒤에 실행. 권한 구역 판정에서 `Actor`·`Component` 자신의 필드를 뺌 |
