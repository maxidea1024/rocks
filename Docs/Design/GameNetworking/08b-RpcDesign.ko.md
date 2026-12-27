# 8. RPC — 구현 규칙

[표지](README.ko.md) · 앞: [8. RPC](08-Rpc.ko.md)

NW7에서 만드는 것의 세부다. 8장이 게임이 보는 규칙이고, 이 장은 그것을 지키는 구조와 형식, 상한, 실패했을 때의 동작이다. 두 장이 다르면 이 장이 맞고 8장을 고친다.

## 8.9 나눔

| 단계 | 내용 | 끝나면 되는 것 |
| --- | --- | --- |
| NW7a | 지정자, 매개변수 지정자, 보내는 함수의 생성, 등록 검사, RPC 표, schema 해시, 갈래 정하기, 실행 문맥 | 단독 실행에서 `Send…`가 본문을 부른다. 서버에서 부른 `Server` RPC도 같다 |
| NW7b | 클라이언트 → 서버: `Rpc` frame, 객체 흐름(보내기·받기), 검증, 빈도 제한, 실행 대기열, `NetStepBegin` | 소유 클라이언트의 요청이 서버에서 돈다 |
| NW7c | 서버 → 클라이언트: 레코드의 `rpc`, 파괴와 함께 가는 RPC, 인자가 가리키는 객체 기다리기, 클라이언트 대기열과 `NetStarted`, 양쪽의 큰 인자 | `OwnerClient`·`AllClients`가 돈다 |
| NW7d | 엔진이 쓰는 RPC(치트, 서버 명령), `net.rpcs`, 통계, 감사 로그, 캡처, 이벤트 이력 | 8.7절 |

단계마다 리뷰하고, 빌드와 push는 넷을 한 묶음으로 한다. `NetProtocolVersion`은 이 묶음에서 한 번 올린다(3).

뒤로 미루는 것과 그 자리: 보낸 쪽의 tick·진행률·보간 시각(`NetRpcTime`)은 tick 시계가 생기는 NW11에서 frame과 문맥에 함께 더한다. 지금은 뜻이 정해지지 않은 값을 싣지 않는다. Sparks의 `@rpc`와 문맥 이름은 NW15다. 연결 작업의 병렬화는 NW9다.

## 8.10 선언과 생성(NW7a)

```cpp
ROCKS_FUNCTION(Rpc = Server, Reliable, NetRateLimit = 10, Validate = "CanAim")
void RequestAim(ROCKS_PARAMETER(NetPrecision = 0.01) const Vec3& direction, WeakObjectRef<Actor> target) noexcept;
ROCKS_RPC_SENDER(SendRequestAim, Turret::RequestAim)

bool CanAim(const Vec3& direction, WeakObjectRef<Actor> target) const noexcept;
```

- **보내는 함수의 선언.** `ROCKS_RPC_SENDER(보내는 이름, 클래스::RPC 이름)`이다. 매크로는 `detail::RpcSenderType<decltype(&Turret::RequestAim)> SendRequestAim;`으로 펼친다. 함수 형식의 별칭으로 멤버 함수를 선언하는 것이라 인자의 형식이 RPC와 언제나 같고, template이 아니므로 정의가 생성 `.cpp`에 하나만 있다. 클래스 이름이 필요한 까닭은 클래스 본문에서 자기 함수의 형식을 얻는 길이 `&클래스::함수`뿐이기 때문이다. 8.1절의 인자 하나짜리 이름은 이 모양으로 바꾼다.
- RPC마다 보내는 함수가 꼭 하나 있어야 한다. 접근 수준은 매크로를 둔 자리의 것이다. RPC 함수 자신은 private여도 된다.
- **매개변수 지정자** `ROCKS_PARAMETER(…)`(UE `UPARAM`)를 함수 리플렉션에 더한다. 지금 받는 것은 `NetRange`·`NetPrecision`·`NetQuantize`·`NetBits`·`NetMaxCount`·`NetMaxElementBytes`이고 RPC 함수의 매개변수에만 쓴다. 뜻과 검사는 필드의 것(6.16절)과 같다.
- **실행 schema.** `FunctionSchema::net`(`const FunctionNetMeta*`)과 `ParameterSchema::net`(`const FieldNetMeta*`)이다. `FunctionNetMeta`(`<Meta/FunctionNetMeta.h>`)는 방향, 신뢰 여부, `skipOwner`, 선언 순서, 초당 횟수, burst, 검증 함수의 자리다. 데이터만 있으므로 RPC를 선언하는 모듈은 네트워크 모듈에 의존하지 않는다. 등록이 깊게 복사한다.
- **검증 함수**는 리플렉션 함수가 아니어도 된다. 생성 코드가 frame을 받아 부르는 thunk를 `RuntimeFunctionOps::validate`에 둔다. 모양은 같은 인자, `bool` 반환, `const noexcept`다.
- RPC의 수는 기반을 합쳐 클래스마다 256개까지다. 번호는 기반의 것이 앞이고 자기 것이 선언 순서로 뒤다. `TypeLease::NetRpcCount`·`NetRpcAt`·`NetRpcIndex`가 준다.
- RPC가 있는 클래스는 복제 클래스다(6.22절). `World::IsReplicatedClass`가 복제 필드와 함께 RPC를 센다. 복제 필드 없이 RPC만 있는 클래스도 schema 표에 든다.

메타 컴파일러의 검사:

| 번호 | 내용 |
| --- | --- |
| RMC3510 | 지정자의 값: 모르는 `Rpc`, 양수가 아닌 `NetRateLimit`, 1보다 작은 `NetBurst`, 식별자가 아닌 `Validate` |
| RMC3511 | 지정자의 짝: `Rpc` 없이 쓴 나머지, `Reliable`과 `Unreliable` 가운데 정확히 하나가 아님, `AllClients`가 아닌데 `SkipOwner`, `Server`가 아닌데 `NetRateLimit`·`NetBurst`·`Validate`, `NetRateLimit` 없는 `NetBurst` |
| RMC3512 | 함수의 모양: `static`·`const`, `void`가 아닌 반환, interface나 struct의 함수, `Cheat`·`Pure`·`Notify`·`EditorOnly`·Sparks 노출 지정자와 함께 씀 |
| RMC3513 | 매개변수: 복제할 수 없는 종류, 원소 단위 컨테이너(`NetArray` 등), 형식에 맞지 않는 지정자, RPC가 아닌 함수의 `ROCKS_PARAMETER` |
| RMC3514 | 보내는 함수: 없음, 둘 이상, RPC가 아닌 함수나 다른 클래스의 함수를 가리킴 |
| RMC3515 | 검증 함수: 없음, 오버로드, 모양이 다름 |
| RMC3516 | 클래스의 RPC 수가 256을 넘음 |

**생성되는 보내는 함수.** 다음과 같다. 본문이 바로 도는 길에서는 인자를 복사하지도 할당하지도 않는다.

```cpp
void Turret::SendRequestAim(const Vec3& p0, WeakObjectRef<Actor> p1) noexcept {
    detail::RpcSend send(*this, functionId);
    if (send.Route() == RpcRoute::Local) {
        RequestAim(p0, p1);
    } else if (send.Route() == RpcRoute::Remote) {
        const void* arguments[] = {&p0, &p1};
        send.Submit(arguments);
    }
}
```

`Submit`은 인자의 주소를 그대로 양자화한다. 호출 frame을 만들지 않는다. `StringView` 인자만 `String`으로 옮긴다.

## 8.11 갈래(NW7a)

`Send…`가 어디로 갈지는 World의 Registry가 정한다. Registry는 네트워크를 모르므로 `NetDirtySink`처럼 받는 쪽을 건다.

```cpp
enum class RpcRoute : uint8 { Local, Remote, Dropped };

class NetRpcSink {
    virtual RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept = 0;
    virtual void Submit(ObjectHandle object, uint32 rpc, Span<const void* const> arguments) noexcept = 0;
};
```

받는 쪽은 복제가 열린 동안만 있다. 그 앞뒤에도 게임 코드는 돈다. 이때 "받는 쪽이 없으면 로컬"로 정하면 접속이 끝나는 클라이언트의 `OnEnd`가 서버의 본문을 돌린다. 그래서 World가 만들어질 때 Registry에 자기 종류를 적는다(`SetRpcWorld`). 받는 쪽이 없을 때의 답은 이렇다.

| World | `Server` | `OwnerClient`·`AllClients` |
| --- | --- | --- |
| 단독 실행 | 로컬 | 로컬 |
| 서버 | 로컬 | 버림 |
| 클라이언트 | 버림 | 버림 |

받는 쪽이 있을 때는 8.2절의 표다. 덧붙는 것:

- 서버에서 아직 등록하지 않은 객체(생성자, `OnAwake`)의 `OwnerClient`·`AllClients`는 버리고 경고한다. 등록은 `OnStart`보다 먼저다(6.22절). 조용히 미루면 등록되지 않는 객체의 호출이 끝없이 쌓인다.
- 클라이언트의 로컬 묶음과 떼어 낸 객체는 상대에 대상이 없으므로 `Server`를 버린다. 까닭은 `no_object`다.
- 소유 연결이 없는 객체의 `OwnerClient`는 세기만 한다(`net.rpc.dropped.no_owner`). AI가 조종하는 Pawn에서는 정상이다.
- 파괴를 요청한 객체: 서버의 `OwnerClient`·`AllClients`는 받는다(8.15절의 "파괴와 함께"). 클라이언트의 `Server`는 버린다.
- 다른 스레드에서 부르면 Fatal이다. 복제 필드를 쓰는 것과 같은 규칙이다.
- 버릴 때의 경고는 (RPC, 까닭)마다 처음 한 번과 그 뒤 10 s에 한 번이고 그사이의 수를 적는다. 출시 빌드도 센다.

## 8.12 실행 문맥(NW7a)

`RpcContext`(`<Gameplay/RpcContext.h>`)다. 8.4절의 `NetRpcContext`를 `Gameplay`로 옮기고 이름에서 `Net`을 뺀다. 단독 실행에서도 뜻이 있고, 이것 하나 때문에 게임 모듈이 `NetGame`에 의존하지 않게 한다.

| 칸 | 네트워크로 온 호출 | 이쪽이 부른 호출 |
| --- | --- | --- |
| `Caller()` | 보낸 접속자의 `Player`. 클라이언트에서 도는 RPC면 null | `Server` RPC면 그 객체의 소유 플레이어(없으면 null) |
| `ConnectionId()` | `net.conn`에 보이는 번호(`NetPlayer::ConnectionId`) | 0 |
| `IsFromNetwork()` | 참 | 거짓 |
| `ServerTick()` | 서버가 받은 tick(pause면 멈춘 tick) | 지금 tick |

- `RpcContext::Current()`는 도는 RPC가 없으면 null이다. 겹쳐 부르면 가장 안쪽의 것이고 본문이 끝나면 바깥 것으로 돌아온다. 네트워크로 온 본문이 다른 `Send…`를 불러 바로 돌면, 안쪽에서는 `IsFromNetwork()`가 거짓이다.
- RPC 함수를 직접 부르면 보통의 C++ 호출이라 문맥이 바뀌지 않는다.
- 문맥의 사슬은 ObjectRuntime이 스레드마다 갖는다(`detail::RpcScope`). `Caller()`는 물을 때 구한다.

## 8.13 RPC 표와 해시(NW7a)

- `NetTypeSchema::Rpcs()`는 RPC마다 함수의 handle, 방향, 신뢰 여부, `skipOwner`, 빈도, 인자의 `NetSchema`를 갖는다. 인자의 schema는 매개변수를 필드로 삼아 `NetSchema::TryMake`로 만든다. 값의 주소는 호출 frame의 칸이거나 보낸 쪽 인자의 주소다. 직렬화기를 따로 만들지 않으므로 필드에서 고친 결함이 RPC에도 적용된다.
- 만들지 못하면(지원하지 않는 종류, 상한) 그 타입의 schema가 실패한 것이다. 서버는 열리지 않는다(6.69절).
- **해시.** 타입의 해시를 `NetTypeSchema::Hash()`로 옮긴다. 필드의 해시, 선언 subobject의 지문과 함께 RPC마다 안정 함수 ID, 방향, 신뢰 여부, 인자의 해시를 번호 순으로 넣는다. `skipOwner`, 빈도, 검증 함수, 이름은 넣지 않는다. 서버만 쓰는 값이다. `SchemaHashVersion`은 4다.
- 불일치 진단(6.69절)은 RPC를 필드 뒤에 이어 견준다. 목록에 RPC의 수를 더하고, 서버의 로그는 `rpc RequestAim`처럼 적는다.

## 8.14 객체 흐름

신뢰 RPC의 순번을 갖는 단위다. (연결, 루트 객체, 방향)마다 하나이고 신뢰 RPC를 처음 부를 때 만든다. 부분의 RPC도 루트의 흐름을 쓴다.

**번호.** 순번은 16 bit로 세고 wire에는 하위 6 bit를 싣는다. 창이 32이므로, 받는 쪽이 다음에 기다리는 순번의 앞뒤 32개 안에서 하나로 정해진다. 앞의 것은 이미 받은 것이라 버린다.

**회차.** 객체는 같은 번호와 generation으로 범위를 드나들 수 있다(6.6절). 서버는 파괴의 도착을 기다리지 않고 다시 만들기를 보내므로, 받는 쪽이 객체를 새로 만들었는지 있던 것에 이어 썼는지 서버가 모른다. 순번을 0에서 시작하면 뒤의 경우에 새 RPC가 "이미 받은 것"으로 버려지고, 이어 가면 앞의 경우에 끝없이 기다린다. 그래서 흐름에 회차(8 bit)를 둔다.

- 서버가 연결마다의 객체 기록에 갖는다. 만들기를 시작할 때와 레벨의 번호가 이어질 때 1 올린다. 소유가 바뀌어 처음부터 다시 보낼 때는 올리지 않는다.
- 생성 레코드와, 역할을 싣는 갱신 레코드(확정될 때까지 매번 실린다)가 싣는다. 받는 쪽은 회차가 갖고 있던 것과 다르면 두 방향의 흐름을 모두 처음으로 돌린다.
- 클라이언트 → 서버의 RPC와 큰 인자의 메시지는 회차를 싣는다. 지금 회차와 다르면 옛 객체의 것이므로 버리고 `no_object`로 센다.

**빈 순번.** 순번을 받은 뒤에 보낼 수 없게 되는 일이 있다: 대상인 부분이 없어짐, 클라이언트가 소유를 잃음, 멈춘 객체. 그냥 버리면 받는 쪽이 그 순번을 기다리며 뒤의 것을 모두 붙잡는다. 그래서 내용 없이 순번만 보낸다(`live` bit가 0). 받는 쪽은 받은 것으로 치고 넘어간다. 까닭은 보내는 쪽이 센다.

**손실.** RPC 하나가 패킷 항목 하나다(`NetRpcItemKind`: 객체 번호, 순번, 회차). 도착하면 끝나고, 잃으면 순번 순서의 제자리로 돌아가 다시 실린다. 토큰의 정의는 레코드와 같은 길로 확정한다. 비신뢰 RPC는 항목을 만들지 않는다.

**상한.** 흐름 하나의 확정되지 않은 신뢰 RPC는 32개이고 인자의 합은 16 KiB다(큰 인자는 제어 흐름의 상한이 센다). 넘으면 그 연결을 `ReliableOverflow`로 닫고 RPC의 이름과 쌓인 RPC의 이름별 수를 로그에 남긴다. 절반에서 한 번 경고한다. 비신뢰 RPC는 객체·연결마다 16개까지 기다리고, 넘으면 가장 오래된 것을 버린다(`unreliable_expired`).

**부분의 이름.** 번호는 부분이 더해지고 빠지면 밀리므로 두 쪽이 엇갈린 동안 다른 부분을 가리킨다. 기본 부분은 번호로, 실행 중에 더한 부분은 `serial`로 가리킨다: `added(1)`, 거짓이면 기본 부분의 번호, 참이면 `serial(16)`. 서버 → 클라이언트도 같다. 실을 때마다 객체에서 다시 구한다.

## 8.15 서버 → 클라이언트(NW7c)

**담기.** `Submit`이 인자를 한 번 양자화해 `NetRpcCall`(공유, 바뀌지 않음)을 만들고, 받을 연결마다 흐름에 넣는다. 받을 연결은 부른 때에 정한다: 그 객체의 기록이 만드는 중·있음·레벨의 번호를 기다리는 중인 연결이고, 멈췄거나 없애는 중이면 아니다. 양자화가 실패하면 아무 연결에도 보내지 않고 RPC와 매개변수의 이름, 까닭을 로그에 남기고 센다(`net.rpc.dropped.bad_argument`). 메모리가 없으면 비신뢰는 버리고, 신뢰는 받을 연결을 `InternalError`로 닫는다. 도착을 약속한 것을 조용히 잃지 않는다.

**형식.** 레코드의 끝(`tail` 앞)에 붙는다.

```text
rpcs := (1 rpc)* 0
rpc  := part number live? seq? args
part := 부분이 하나뿐이면 없음, 아니면 8.14절의 이름
number := 그 타입의 RPC 수로 정해지는 폭
seq  := 신뢰 RPC만: 6 bit
live := 신뢰 RPC만: 1 bit. 0이면 args가 없다
```

- RPC가 없는 레코드는 1 bit를 더 쓴다.
- 신뢰 여부는 표에 있으므로 싣지 않는다. 레코드 경계 표식은 RPC까지 감싼다.
- 레코드를 다 쓴 뒤 자리가 되는 만큼 순번 순서로 싣는다. 들어가지 않으면 그 RPC 앞에서 되돌리고 레코드는 그대로 나간다. 객체는 보낼 것에 남는다. 신뢰 RPC를 먼저 싣고 비신뢰를 싣는다. 둘 사이의 순서는 보장하지 않는다.
- 필드의 변경이 없어도 RPC가 있으면 갱신 레코드가 나간다. 그 레코드의 확정은 지금의 갱신과 같다.
- 한 패킷에 들어가지 않아 메시지로 가는 레코드에는 RPC를 싣지 않는다. 메시지가 처리된 뒤의 레코드에 실린다.
- 비신뢰 RPC의 수명은 부른 뒤의 송신 패스 `net.rpc.unreliable_life`(2)번이다. 그 안에 만들기 레코드가 나가면 함께 간다.

**인자가 가리키는 객체.** 방금 만든 객체를 인자로 넘기는 일은 흔하다. 그 객체의 생성 레코드가 뒤의 패킷에 실리거나 사라지면 받는 쪽에는 대상이 없다. UE의 기본값(`net.DelayUnmappedRPCs` 0)은 null로 부른다. 여기서는 보내는 쪽이 이미 답을 알고 있으므로 보내는 쪽이 맞춘다.

- 신뢰 RPC의 인자가 가리키는 객체가 이 연결에 "만드는 중"이나 "번호를 기다리는 중"이면, 확정될 때까지 그 RPC와 뒤의 신뢰 RPC를 싣지 않는다. 자기 자신은 기다리지 않는다.
- 범위에 없거나, 없애는 중이거나, 보낼 수 없는(너무 큰) 객체면 기다리지 않고 null이 간다. 기다리는 동안 그렇게 되면 바로 풀린다. 그래서 끝없이 기다리는 일이 없다.
- 비신뢰 RPC는 기다리지 않는다.
- 받는 쪽에서 풀리지 않은 참조(에셋을 기다리는 객체, 만들지 못한 객체)는 null이다. 호출은 돈다. `net.rpc.unresolved_arg`로 센다. 서버가 받을 때 버리는 것(8.5절)과 다르다. 그쪽은 믿지 않는 상대의 값이고, 이쪽은 필드와 같은 규칙이다.

**파괴와 함께.** 서버가 객체를 없애기 직전에 부른 신뢰 RPC가 사라지면 "마지막 말"을 전할 길이 없다. UE는 채널의 순서로 이것을 지킨다.

- 끝난 객체의 확정되지 않은 신뢰 RPC는 파괴 레코드에 붙는다: `Destroy := reason hasRpcs [회차 rpcs]`. 파괴가 확정될 때까지 다시 실리므로 도착한다. 8.3절의 "한 번 시도"보다 강하다.
- 인자는 이미 양자화돼 있으므로 객체의 상태가 없어도 쓸 수 있다. 부분의 이름은 등록을 풀기 전에 구해 둔다.
- 파괴 레코드 하나에 다 들어가지 않으면 앞에서부터 들어가는 만큼만 싣고 나머지는 버린다(`net.rpc.dropped.with_object`). 큰 인자와, 아직 만드는 중이던 객체의 것도 버린다.
- 까닭이 범위에서 나감이면 붙이지 않고 버린다(`out_of_scope`). 남기는 끝(`Detached`)은 붙인다.
- 받는 쪽은 그 객체의 파괴를 RPC가 돈 뒤로 미룬다. 6.19절의 떼어 내기와 같은 자리다. 다만 기다리지는 않는다. 그 묶음에서 돌 수 없는 것(시작하지 않은 대상)은 버리고(`not_started`) 없앤다.

**받아서 돌리기.** 6.19절의 8단계다.

- 읽으면서 순번을 가른다: 이미 받은 것은 버리고, 앞이 비었으면 붙잡고, 차례면 루트의 대기열에 넣는다. 인자는 상태로 쥔다. 값과 참조는 돌기 직전에 푼다. 기다리는 동안 생기거나 없어진 객체가 반영된다.
- 대상이 이미 시작했고 대기열이 비었으면 그 자리에서 돈다. 아니면 World의 새 자리 `NetStarted`에서 돈다. 시작 처리가 끝난 뒤, PrePhysics Tick 항목과 `CrowdUpdate`의 앞이다. 새로 만든 Actor의 RPC가 같은 프레임의 `OnStart` 뒤, 첫 Tick 앞에 돈다.
- 비신뢰 RPC는 `NetStarted`에서도 돌 수 없으면 버린다. 몇 초 뒤에 울리는 효과음은 필요 없다.
- 루트의 대기열은 신뢰 RPC 1,024개와 256 KiB까지다. 이미 도착을 확인한 것이라 버릴 수 없으므로 넘으면 오류와 함께 `ReliableOverflow`로 닫는다. 메모리가 없어 넣지 못하면 읽기가 `Retry`다.
- 본문이 이 객체나 다른 객체를 없애거나, 접속을 끊거나, 다른 RPC를 보낼 수 있다. 대기열은 하나를 꺼낸 뒤에 부르고, 부른 뒤에는 모든 것을 다시 찾는다. 도는 동안 대기열에 더해진 것은 같은 자리에서 이어 돈다.

## 8.16 클라이언트 → 서버(NW7b)

```text
Rpc  := worldEpoch(4) indexBits(5) (1 item)* 0
item := index generation(8) stream(8) part number(8) length(14) reliable(1) [live(1) seq(6)] args(length bit)
```

- `Rpc` frame은 `NetClientRpcs`(`NetReplication`)가 쓴다. `NetClientHost::WriteFrames`가 부른다. 신뢰 RPC를 순번 순서로 먼저, 비신뢰를 뒤에 싣는다. 객체 사이에는 돌아가며 싣는다.
- **번호가 없는 값.** 클라이언트는 토큰의 번호를 만들 수 없다. 이름은 글자, 에셋과 클래스는 ID, 레벨에 저장된 객체는 배치 이름 그대로 싣는다. 객체는 서버가 준 번호로 가리킨다. 서버가 모르는 객체는 null로 가고, 타입마다 한 번 경고한다.
- **시작하기 전.** 서버는 `Started` 전의 RPC를 받지 않는다(6.68절). 그런데 PlayerController의 `OnStart`에서 서버에 첫 요청을 보내는 것은 흔한 방식이다. 그래서 클라이언트는 `PlayerStart`를 받기 전에 부른 신뢰 RPC를 흐름에 쥐고 있다가 받은 뒤에 보낸다. 비신뢰는 버린다(`not_started`). 서버는 `PlayerStart`를 보낸 뒤로는 받으므로 엇갈리지 않는다. 그 앞에 온 것은 위반이다.
- 소유를 잃으면 확정되지 않은 것을 빈 순번으로 바꾼다. 옛 소유자의 요청이 늦게 닿아 위반으로 세어지지 않는다.
- 떼어 낸 객체와 없어진 객체의 것은 버린다. 서버에도 대상이 없으므로 빈 순번을 보낼 필요가 없다.

**서버가 받는 순서.** 항목마다 다음 차례로 본다. 앞에서 끝나면 뒤는 하지 않는다. 어느 결과든 순번이 있으면 받은 것으로 적는다. 적지 않으면 뒤의 RPC가 막힌다.

| 차례 | 검사 | 아니면 |
| --- | --- | --- |
| 1 | frame의 월드 번호가 지금 것인가 | frame을 건너뛴다 |
| 2 | 형식(상한 안의 번호, 길이가 남은 bit 안) | 위반, frame 거절 |
| 3 | 이 연결이 시작했는가 | 위반 |
| 4 | 이 연결의 기록에서 객체가 있음·멈춤이고 generation과 회차가 맞는가 | `no_object` |
| 5 | 순번이 창 안인가, 처음 온 것인가 | 창 밖은 위반, 이미 받은 것은 무시(세지 않는다) |
| 6 | 소유 연결인가 | 소유가 `net.rpc.owner_grace` 안에 바뀌었으면 `not_owner`, 아니면 위반 |
| 7 | `live`인가 | 빈 순번이면 여기서 끝 |
| 8 | 부분이 있고 그 타입의 `Server` RPC인가 | 부분이 없으면 `no_object`, 번호가 틀리면 위반 |
| 9 | 빈도와 한도 | `rate`. 지속되면 `RpcFlood` |
| 10 | 인자를 읽는다. 길이를 꼭 맞게 썼는가 | 위반. 메모리가 없으면 `Retry` |
| 11 | 참조가 모두 풀리는가(8.5절) | `arg_unresolved` |

- 소유자가 아닌 연결은 6에서 끝나므로 인자를 읽지도 붙잡지도 않는다. 상대가 쓰게 할 수 있는 메모리는 자기가 소유한 객체 수 × 32개 × 한 패킷이고, 연결마다 64 KiB로 묶는다. 넘으면 `Retry`다.
- 빈도를 인자보다 먼저 보는 까닭은 읽는 비용도 한도 안에 두기 위해서다.
- 차례가 된 것은 실행 대기열에, 앞이 빈 것은 흐름에 넣는다. 대기열은 서버 전체에 하나이고 받은 순서다. 연결마다 256개까지다. 넘으면 `Retry`다. ACK하지 않으므로 상대가 다시 보낸다. 빈도 제한이 먼저 막으므로 정상에서는 닿지 않는다.
- `Retry`로 패킷을 ACK하지 않아도 앞 항목은 다시 돌지 않는다. 신뢰는 순번으로 걸러지고 비신뢰는 다시 보내지 않는다.

**실행.** `NetStepBegin`에서, pause 중이면 `NetReceive`의 끝에서 받은 순서대로 돈다. 돌기 직전에 다시 본다: 보낸 접속자가 있는가(`caller_gone`), 대상이 있고 파괴를 요청하지 않았는가(`no_object`), 아직 소유자인가(`not_owner`). 그다음 인자를 frame에 풀고, 참조를 다시 풀고, `Validate`를 부르고, 본문을 부른다.

- `Validate`를 받을 때가 아니라 돌기 직전에 부른다(8.5절의 4를 여기로 옮긴다). 앞의 RPC가 바꾼 상태를 보고 판정해야 하고, `NetReceive`는 World의 객체를 읽는 게임 코드를 돌릴 자리가 아니다. 거짓이면 `RpcValidationFailed`로 닫고 그 연결의 남은 것을 버린다.
- 고정 스텝이 없는 프레임에서는 다음 프레임을 기다린다. 스텝이 여럿이면 첫 스텝에서 모두 돈다.
- 본문이 월드 전환을 부르면 남은 것은 그 World의 끝에서 버린다.
- `NetStepBegin`은 엔진 런타임 44.2절의 자리를 지금 더한다. 입력과 tick 번호는 NW11이 같은 자리에 더한다. 입력이 RPC보다 앞이다(2.6절).

**빈도.** 값은 8.5절이다.

- bucket은 (연결, RPC)마다 하나이고 처음 온 때 만든다. 객체마다 두면 객체를 많이 소유한 연결의 한도가 그만큼 는다. 시각은 수신 단계의 시각이다.
- 연결 전체의 한도도 bucket이고 burst는 초당 값의 2배다. 인자의 byte에는 항목의 머리를 더해 센다.
- `RpcFlood`는 1 s 구간마다 버린 것을 포함해 센 수가 어느 한도의 `flood_factor`배를 두 구간 이어서 넘을 때다. 손실 뒤에 한꺼번에 온 것으로 끊지 않는다.
- 클라이언트의 bucket은 `Submit`에서 센다. 넘으면 비신뢰와 신뢰 모두 버리고 경고한다.

## 8.17 큰 인자(NW7c)

- 신뢰 RPC만이다. 항목 하나가 보장된 패킷 본문(`NetGuaranteedContentBytes`)에 혼자서도 들어가지 않으면 메시지로 보낸다. `Submit`에서 재고 상한은 `net.rpc.max_large_bytes`(16 KiB)다. 넘으면 보내지 않고 오류로 남긴다(`net.rpc.dropped.too_large`). 비신뢰는 패킷에 들어가지 않으면 그렇다.
- 메시지의 종류는 22(`NetRpcMessageKind`)이고 두 방향이 같다: 월드 번호, 객체, 회차, 부분의 이름, 번호, 순번, 인자. 이름과 ID는 번호 없이 내용을 싣는다. 제어 흐름과 패킷은 서로의 순서를 모르므로 토큰의 정의에 기대지 않는다.
- 객체의 만들기가 확정된 뒤에 보낸다. 제어 흐름이 처리됐다고 알리면 순번이 확정된다.
- 메시지가 가는 동안 뒤의 작은 RPC는 레코드로 먼저 갈 수 있다. 받는 쪽이 순번으로 붙잡는다.
- 서버가 받을 때의 검사는 8.16절과 같다. 빈도의 byte 한도에도 든다. 한 번에 16 KiB가 한도(8 KiB/s, burst 16 KiB)를 다 쓰므로 이어서 보내는 용도로는 쓸 수 없다.

## 8.18 엔진이 쓰는 RPC(NW7d)

둘을 `PlayerController`에 둔다. 서버의 실행은 `NetGame`이 `GameplayWorldSubsystem`에 건 처리기가 한다. 처리기가 없으면(단독 실행) 콘솔이 바로 실행하므로 이 길로 오지 않는다.

| RPC | 내용 |
| --- | --- |
| `RunServerCommand(String line)` | `Server`, `Reliable`, 초당 10번. 줄은 1,024 byte까지다 |
| `ShowServerReply(String text)` | `OwnerClient`, `Reliable`. 출력은 16,000 byte에서 자르고 잘렸다고 적는다. 받은 쪽의 콘솔에 쓴다 |

- 클라이언트의 콘솔에서 `ROCKS_FUNCTION(Cheat, Authority)` 치트를 부르면 `CheatSystem`이 그 줄을 그대로 `RunServerCommand`로 보낸다. `net.server.exec <줄>`도 같은 RPC를 쓴다. 8.7절의 `ExecCheat`와 디버그 요청을 따로 두지 않는다. 세 가지가 하는 일(권한 확인, 실행, 기록, 답)이 같다.
- 서버의 권한 검사:

| 계정 flag | 할 수 있는 것 |
| --- | --- |
| `NetAuthAdmin` | 모든 콘솔 명령 |
| `NetAuthDeveloper` | 치트(서버의 `cheat.enabled`가 켜져 있을 때)와, 서버의 상태를 보기만 하는 `net.` 명령(목록은 `NetGame`이 갖는다) |
| 없음 | 거절하고 답으로 알린다. 닫지 않는다 |

- 실행한 줄과 거절한 줄을 모두 `LogNetAudit`에 남긴다: 계정, 연결, 결과, 줄. 비밀번호처럼 값이 비밀인 CVar는 값을 가린다.
- 명령은 콘솔의 대기열에 넣어 다음 Sync에서 돈다. 답은 그 뒤에 간다. 그사이 접속자가 나갔으면 실행은 하고 답은 버린다.
- 출시 빌드에도 RPC는 있다. 없애면 개발 서버와 출시 클라이언트의 해시가 갈린다. 출시 규칙에서는 치트가 등록되지 않으므로 치트 줄은 "없는 명령"이 된다.

## 8.19 진단(NW7d)

- **통계**(10.2절 표에 더함): `rpc.sent`·`rpc.executed`·`rpc.paused_executed`·`rpc.resent`·`rpc.large`·`rpc.unresolved_arg`·`rpc.validation_failed`, `rpc.dropped.`의 `rate`·`not_owner`·`no_owner`·`no_object`·`unreliable_expired`·`out_of_scope`·`arg_unresolved`·`caller_gone`·`not_started`·`bad_argument`·`too_large`·`with_object`·`no_memory`, gauge `rpc.queue_depth`·`rpc.waiting`(붙잡힌 것). 부르고 사라진 RPC는 반드시 이 가운데 하나에 든다. 시험이 `sent + 받은 것 = executed + dropped의 합 + 대기 중`을 확인한다.
- **`net.rpcs [이름]`**: RPC마다 보낸 수, 돈 수, 다시 보낸 수, 버린 수와 가장 많은 까닭, byte, 빈도 한도에 가장 가까이 간 비율. 이름을 주면 까닭별 수와 지금 쌓인 흐름을 적는다.
- **`net.object`**(6.40절)에 흐름을 더한다: 회차, 다음 순번, 확정되지 않은 RPC의 이름과 기다리는 까닭(보내지 않음, 가는 중, 가리키는 객체의 생성을 기다림, 빈 순번), 대기열과 대상이 시작하지 않은 까닭.
- **`net.log_rpc 1`**: 부름, 버림, 실행마다 한 줄. 이름, 객체, 연결, 순번, 인자의 값(256 byte에서 자름). 개발 빌드만이다.
- 막힘 경고: 신뢰 RPC가 5 s 넘게 확정되지 않았거나 대기열에 있으면 무엇을 기다리는지와 함께 한 번 경고한다.
- 연결이 비정상으로 끝나면 이벤트 이력에 확정되지 않은 RPC의 이름과 수를 남긴다.

## 8.20 시험

| 대상 | 장면 |
| --- | --- |
| 메타 컴파일러 | 지정자마다 받는 것과 거절하는 것(RMC3510–3516), 두 앞단의 결과가 같음, 보내는 함수의 생성 코드 golden, private RPC, 기반의 RPC, `ROCKS_PARAMETER`의 descriptor |
| 등록 | 상한, 순서, 틀린 조합의 거절, 다시 등록 |
| 갈래 | World 셋 × 방향 셋 × 받는 쪽 있음·없음, 소유자 있음·없음, `OnAwake`·`OnStart`·`OnEnd`에서 부름, 로컬 묶음, 떼어 낸 객체, 겹쳐 부른 문맥 |
| 해시 | 방향·신뢰·인자의 범위가 바뀌면 다름, 이름·빈도·`SkipOwner`가 바뀌면 같음, 불일치 진단이 RPC의 이름을 댐 |
| 흐름 | 손실·뒤섞임·중복에서 순서와 한 번만 돎, 순번이 한 바퀴를 넘음, 빈 순번이 뒤를 막지 않음, 한 객체의 손실이 다른 객체를 막지 않음, 창과 byte의 상한 |
| 회차 | 범위를 나갔다 돌아옴(파괴가 닿은 것과 사라진 것), 레벨을 내렸다 올림, 소유 변경, 옛 회차의 늦은 RPC와 큰 메시지 |
| 받기 | 표의 차례마다 하나씩, 남의 객체, 옛 generation, 길이가 틀린 항목, 뒤의 항목은 그대로 처리됨, 시작 전, 월드 전환과 엇갈림, 모르는 이름·에셋·클래스, 범위 밖 객체의 번호 |
| 빈도 | RPC별·연결별·byte, burst, 지속된 넘침만 닫음, 클라이언트가 먼저 버림 |
| 실행 | 스텝 0·1·3번인 프레임, pause, 본문이 대상을 없앰·자기를 내보냄·월드를 옮김, 검증 실패 뒤의 남은 것, 기다리는 사이 소유가 바뀜 |
| 받는 쪽 대기 | 생성과 같은 패킷, 꺼진 Actor, 켜면서 부름, 첫 Tick보다 앞, 에셋 대기, BeginPlay 대기, 비신뢰는 버림, 대기열의 상한 |
| 인자의 객체 | 방금 만든 객체(생성이 뒤 패킷에, 사라짐), 범위 밖, 기다리는 중에 없어짐, 자기 자신, 서로를 가리키는 두 RPC |
| 파괴 | 부르고 바로 없앰, 그 패킷이 사라짐, 다 들어가지 않음, 떼어 내기, 만들자마자 없앰 |
| 큰 인자 | 앞뒤의 작은 것과 순서, 조각의 손실, 상한, 가는 중에 객체가 없어짐 |
| 메모리 | 할당마다 실패(보내기, 받기, 실행). 신뢰 RPC가 조용히 사라지지 않음 |
| 끝단 | 두 엔진으로 치트·서버 명령·답, 권한 없음, 감사 로그, `net.rpcs`. 손실 10%·지연 200 ms에서 호출 수의 등식(8.19절) |
| 악의 입력 | `Rpc` frame과 메시지의 무작위 byte와 변조, 붙잡는 메모리의 상한 |

## 8.21 고치는 곳

| 문서 | 내용 |
| --- | --- |
| 8.1–8.5·8.7절 | 보내는 함수의 모양, 파괴와 함께 가는 RPC, 문맥의 이름과 칸, 검증의 자리, 엔진 RPC를 둘로 |
| 3.5·7.9절 | `Rpc` frame과 레코드의 형식, 파괴 레코드의 RPC, 회차 |
| 6.19절 | 대기열의 상한, 비신뢰 RPC, `NetStarted` |
| 엔진 런타임 44.2절 | `NetStepBegin`을 지금 더함, 새 자리 `NetStarted`(ERD252) |
| 함수 리플렉션 | FD12의 지정자, `ROCKS_PARAMETER`, `FunctionSchema::net`·`ParameterSchema::net`·`RuntimeFunctionOps::validate` |
| CVar 24장 | `Authority` 치트의 클라이언트 경로 |
| Sparks 14.4절 | 받은 쪽에서 풀리지 않은 객체 인자의 뜻(서버는 버림, 클라이언트는 null) |
