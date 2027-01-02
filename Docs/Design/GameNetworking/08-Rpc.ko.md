# 8. RPC

[표지](README.ko.md) · 다음: [구현 규칙](08b-RpcDesign.ko.md)

복제 객체의 함수를 상대 쪽에서 실행시키는 호출이다. 상태로 표현할 수 있는 것은 상태로 보낸다(늦게 들어온 연결도 받는다). RPC는 일회성 사건과 요청에 쓴다.

## 8.1 선언

```cpp
ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10, NetBurst = 20)
void RequestOpen(bool open) noexcept;           // 본문: 서버에서 실행된다
ROCKS_RPC_SENDER(SendRequestOpen, Door::RequestOpen)  // 보내는 함수의 선언. 본문은 생성 코드다

ROCKS_FUNCTION(Rpc = "AllClients", Unreliable, SkipOwner)
void PlayOpenEffect(Vector location) noexcept;  // 본문: 클라이언트에서 실행된다
ROCKS_RPC_SENDER(SendPlayOpenEffect, Door::PlayOpenEffect)
```

- RPC 함수마다 보내는 함수 `Send<이름>(인자…)`를 둔다. `ROCKS_RPC_SENDER(보내는 이름, 클래스::RPC 이름)`으로 선언하고 본문은 메타 컴파일러가 만든다(생성 멤버를 매크로로 드러내 선언하는 것은 `ROCKS_SETTER`와 같은 규칙이다 — 변경 통지 CN-D13). 게임 코드는 `SendRequestOpen(true)`를 부른다. 선언한 함수 자체를 직접 부르면 그 자리에서 본문이 도는 보통의 C++ 호출이다(네트워크를 타지 않는다).
- `Send<이름>`의 동작은 부른 쪽에 따라 정해진다(8.2절). 이미 실행 쪽이면 본문을 바로 부른다. Sparks의 `Server.F()`는 이 경우 본문을 지금 실행 조각이 끝난 뒤로 미룬다(Sparks 14.4절 SD83 — 언어의 효과 규칙 때문이고 wire와 무관하다).
- Sparks는 `@rpc(Server, Reliable) fn …`으로 선언하고 `Server.`·`AllClients.`·`OwnerClient.` 접두로 부른다(Sparks 14장). 뜻이 같고 실행부(`ScriptNet`)가 같은 RPC 표를 쓴다.
- 인자는 복제 필드와 같은 직렬화기를 쓴다. 인자마다 `NetRange`·`NetPrecision`·`NetMaxCount`를 줄 수 있다. 매개변수의 지정자는 `ROCKS_PARAMETER(…)`로 단다(8.10절). 반환값은 `void`만 된다.
- RPC는 schema의 RPC 표에 든다(6.2절). 번호는 타입 안의 선언 순서이고 schema 해시에 포함된다.
- 지정자(`Rpc`·`Reliable`·`Unreliable`·`SkipOwner`·`NetRateLimit`·`NetBurst`·`Validate`)는 함수 리플렉션 FD12의 이름 공간에 더한다. FD12가 네트워크 단계 몫으로 예약해 둔 `Server`·`Client`·`NetMulticast`는 쓰지 않고 `Rpc = …` 하나로 바꾼다(11.5절).

## 8.2 방향

| `Rpc =` | 부르는 쪽 | 실행되는 곳 | 조건 | UE 대응 |
| --- | --- | --- | --- | --- |
| `Server` | 그 객체를 소유한 클라이언트 | 서버 | 부른 연결이 객체의 소유 연결이어야 한다 | `Server` |
| `OwnerClient` | 서버 | 객체의 소유 연결 | 소유 연결이 없으면 실행되지 않는다 | `Client` |
| `AllClients` | 서버 | 그 객체가 범위에 든 모든 연결 | `SkipOwner`면 소유 연결 제외 | `NetMulticast` |

`Send<이름>`을 부른 쪽별 동작:

| RPC | 서버에서 부름 | 소유 클라이언트에서 부름 | 다른 클라이언트에서 부름 |
| --- | --- | --- | --- |
| `Server` | 본문을 바로 실행 | 서버로 보냄 | 버림(개발 빌드 경고, `net.rpc.dropped.not_owner`) |
| `OwnerClient` | 소유 연결로 보냄 | 본문을 바로 실행 | 버림(경고) |
| `AllClients` | 범위에 든 연결로 보냄 | 버림(경고) | 버림(경고) |

- 서버 쪽 검사: `Server` RPC를 받으면 보낸 연결이 그 객체의 소유 연결인지 본다. 아니면 버린다. 다만 클라이언트가 보낸 뒤에 서버에서 일어난 일과 엇갈린 것은 위반이 아니다: 대상이 없거나 generation이 다른 경우(파괴, slot 재사용)와 소유가 바뀐 것을 그 연결이 아직 확정하지 않은 경우는 세기만 한다(`no_object`·`not_owner`). 그 밖의 소유 불일치는 위반으로 센다(8.16절, 2.8절 — 정상 클라이언트는 보내지 않는다).
- 단독 실행(`NetHost` 없음)에서는 모든 `Send<이름>`이 본문을 바로 부른다. `AllClients`도 한 번 실행된다.
- 서버 World에는 로컬 플레이어가 없다(2.7절). `AllClients`가 서버 World에서 실행되는 일은 없다.
- **`AllClients`의 대상은 그 순간 범위에 든 연결이다.** 범위 밖 연결과 나중에 들어온 연결은 받지 않는다. 그런 연결도 알아야 하는 것은 상태 필드로 둔다. FishNet의 "마지막 호출 보관"(BufferLast) 같은 선택지는 두지 않는다 — 상태가 그 일을 한다.

## 8.3 전달

| 종류 | 보장 | 실리는 곳 |
| --- | --- | --- |
| `Reliable` | 도착한다. 같은 루트 객체(와 그 subobject)의 신뢰 RPC끼리는 부른 순서대로 실행된다. 객체의 생성보다 앞서 실행되지 않는다 | 한 패킷에 들면 객체 레코드의 `rpc` 항목(서버 → 클라)이나 `Rpc` frame(클라 → 서버). 크면 본문이 제어 흐름 메시지로 간다. 손실되면 다시 실린다 |
| `Unreliable` | 없다. 손실·예산 부족이면 버려진다 | 같은 자리(한 패킷에 드는 것만). `net.rpc.unreliable_life_ms`(기본 100) 안에 실리지 못하면 버린다. 부른 뒤의 첫 송신 패스는 언제나 해 본다 |

- 서버 → 클라이언트: RPC는 `State` frame의 객체 레코드 뒤에 붙는다(7.9절 `rpc`). RPC가 걸린 객체는 신뢰·비신뢰 모두 보낼 것 목록에 든다. 둘 다 그 패스에 송신 주기 단계를 적용하지 않게 하고(2·4 패스 단계의 연결에서 수명 안에 차례가 오지 않는 일이 없게), 신뢰 RPC는 우선순위를 두 배로 친다(`net.priority.rpc_boost`, 7.18절). 최대로 치면 RPC를 계속 부르는 객체가 언제나 앞선다. 그 객체에 상태 변경이 없으면 RPC만 든 레코드가 된다. 예산이 모자라 수명을 넘긴 비신뢰 RPC는 버린다(`net.rpc.dropped.unreliable_expired`).
- 클라이언트 → 서버: `Rpc` frame(3.5절) = 월드 번호, RPC 수, RPC마다 `(객체 index + generation, subobject 번호, RPC 번호, flag, [객체 흐름 순번], 인자 byte 길이, 인자)`. 인자 길이가 있으므로 서버는 대상을 모르는 RPC 하나만 건너뛰고 같은 패킷의 나머지(다른 RPC, `Input`, `Ack`)를 그대로 처리한다. 패킷이 ACK되므로 버린 신뢰 RPC가 다시 오지 않는다.
- 신뢰 RPC의 순서 단위가 객체인 이유: 연결 전체를 한 줄로 세우면 패킷 하나의 손실이 무관한 객체의 RPC까지 막는다. 서로 다른 객체의 신뢰 RPC 사이에는 순서 보장이 없다. 순서가 필요한 호출은 같은 객체(예: PlayerController)에 둔다. UE와 같은 보장이다.
- 객체가 한 연결에서 "생성 전송 중"이면 그 연결로 가는 신뢰 RPC는 생성 레코드 뒤에 붙어 함께 간다. 객체가 그 연결의 범위에 없으면 `AllClients`는 그 연결에 보내지 않는다. 객체가 범위를 벗어나거나 파괴되면 그 연결에 아직 확정되지 않은 RPC는 버린다(파괴 레코드가 우선한다). 단, 서버가 객체를 없애기 직전에 부른 신뢰 RPC는 파괴 레코드에 붙어 함께 도착한다(8.15절).
- 객체 흐름의 대기 상한: 객체·연결당 미확정 신뢰 RPC 256개 또는 64 KiB(8.14절). 한꺼번에 가는 중인 것은 받는 쪽 창과 같은 32개까지다. 넘으면 그 연결을 `ReliableOverflow`로 닫는다(대개 매 tick 신뢰 RPC를 부르는 설계 실수다. 개발 빌드는 상한의 절반에서 RPC 이름과 함께 경고한다). 멈춤 상태 객체(6.6절)의 흐름 순번은 유지된다.
- 큰 인자: 한 패킷에 들지 않는 신뢰 RPC(상한 `net.rpc.max_large_bytes`, 기본 16 KiB)는 객체 흐름 순번을 받고 본문은 제어 흐름 메시지로 간다(조각·재전송은 제어 흐름이 한다 — 3.6절). 받는 쪽은 본문이 도착할 때까지 그 객체 흐름의 뒤 순번을 붙잡아 둔다. 예산에서는 제어 흐름 몫으로 센다(7.7절). 비신뢰 RPC는 한 패킷에 들어가야 한다(3.7절).

## 8.4 실행 시점과 문맥

- 서버: 받은 RPC는 `NetReceive`에서 검증한 뒤 대기열에 넣고, 다음 고정 스텝의 `NetStepBegin`에서 받은 순서대로 실행한다(2.6절). **pause 중에는 고정 스텝이 돌지 않으므로 `NetReceive` 끝에서 실행한다**(`net.rpc.paused_executed`). pause를 푸는 요청, 치트, 운영 명령이 pause 중에도 실행돼야 하고 대기열이 차서 연결이 끊기지 않아야 한다. 이때 문맥의 `serverTick`은 멈춘 tick이다.
- 클라이언트: `State` frame 적용이 끝난 뒤(7.11절 3단계) 그 frame에 실린 순서대로 실행한다. 같은 frame에 실린 그 객체의 상태 변경과 `OnReplicated`가 먼저다. 대상이 켜져 있는데 아직 시작하지 않았으면 루트의 대기열에서 `OnStart` 뒤까지 기다리고, 꺼진 대상이면 첫 시작 처리를 지난 뒤에 돈다(6.19절 "RPC의 대기").
- 실행 중 문맥 `RpcContext::Current()`(8.12절. `time`은 tick 시계와 함께 NW11에서 더한다):

| 항목 | 뜻 |
| --- | --- |
| `caller` | 호출한 플레이어(`Player*` — `NetPlayer`와 `LocalPlayer`의 공통 기반, 5.3절). 서버 RPC에만 있다. Sparks의 `Caller`(타입 `SessionPlayer?` — `Player`의 Sparks 이름은 `SessionPlayer`다, Sparks SD88. 엔진 타입 이름을 게임 타입 이름으로 쓸 수 없어 게임의 `class Player`와 부딪치지 않게 했다) |
| `connection` | 보낸 연결의 번호. 네트워크로 온 호출에만 있다(아니면 0) |
| `fromNetwork` | 네트워크로 온 호출이면 참이다. 플레이어가 보낸 요청과 권한 측이 스스로 부른 호출을 가른다(권한 검사, 감사 로그). Sparks는 서버 RPC 본문의 문맥 이름 `FromNetwork: bool`로 드러낸다(`connection`과 `serverTick`은 Sparks에 드러내지 않는다) |
| `time` | `RpcTime { uint64 tick; float fraction; uint64 viewTick; float viewFraction; }` — 보낸 쪽이 호출한 tick, tick 안 진행률(0–1), 그때 화면에 보던 관찰 객체의 보간 시각(되감기 판정에 넘긴다 — 9.10절). Sparks의 `RpcTime`(`Tick`·`Fraction`·`ViewTime`) |
| `serverTick` | 서버가 받은 tick |

- `time`은 클라이언트가 주장한 값이다. 서버는 허용 범위로 자른 뒤 넘긴다(9.10절).
- **`caller`의 값.** 네트워크로 온 호출은 보낸 연결의 `NetPlayer`다(8.2절의 소유 검사를 지났으므로 그 객체의 소유 플레이어와 같다). 권한 측이 스스로 부른 호출(서버 코드의 `Send`, 단독 실행)은 그 객체의 소유 플레이어다: 단독 실행이면 `LocalPlayer`, 서버면 소유 연결의 `NetPlayer`. **소유 플레이어가 없는 객체에서 권한 측이 스스로 부르면 `caller`는 null이다**(AI가 플레이어와 같은 요청 함수를 쓰는 경우). 그래서 Sparks의 `Caller` 타입은 `Player?`다. 이때 `time`은 지금 tick, 진행률 0, `viewTime`은 지금 시각이다.
- **`caller`의 수명.** 대기열에 든 RPC는 실행 직전에 `caller`가 살아 있는지 다시 본다. 보낸 연결이 그사이 닫혀 플레이어가 없어졌으면 그 호출을 버린다(`net.rpc.dropped.caller_gone`). 재접속(5.7절)은 같은 `NetPlayer`를 새 연결로 옮기므로 `caller`는 그대로이고 `connection`만 새 연결이다.

## 8.5 검증과 빈도 제한

서버가 `Server` RPC를 받았을 때의 순서:

1. 객체가 있고 보낸 연결이 소유자인가(8.2절).
2. 인자가 선언한 범위 안인가(직렬화기가 읽으면서 검사한다. 범위 밖 bit 패턴은 위반). **객체 참조 인자**는 보낸 연결의 범위에서 "있음"·"멈춤" 상태인 복제 객체(index와 generation이 맞는 것)로만 풀린다. 풀리지 않는 참조가 하나라도 있으면 그 호출을 버리고 센다(`net.rpc.dropped.arg_unresolved`). 보낸 뒤에 대상이 파괴되거나 범위를 벗어난 엇갈림일 수 있으므로 위반으로 치지 않는다. 클라이언트가 자기 범위 밖 객체의 번호를 추측해 넣어도 서버 객체에 닿지 못한다. 복제하지 않는 레벨의 객체는 배치 이름으로 가리킬 수 있다. 그 레벨을 올린 연결만이다(8.16절). 클라이언트가 null로 보낸 참조는 null 그대로다. 에셋 참조 인자는 ID를 값 그대로 넘기고 자동으로 로드하지 않는다. 모르는 이름과 클래스는 풀리지 않은 참조로 친다.
3. 빈도 제한을 넘지 않았나.
4. 대기열에 넣는다.
5. 돌기 직전에 `Validate = 함수`가 있으면 그 함수(같은 인자, `bool` 반환)를 부른다. 앞의 RPC가 바꾼 상태를 보고 판정한다. 거짓이면 `RpcValidationFailed`로 연결을 닫는다(UE `WithValidation`과 같은 처리 — 정상 클라이언트가 보낼 수 없는 값일 때만 거짓을 돌려준다. 게임 규칙상 거절은 본문에서 무시한다).

구현은 이 가운데 빈도(3)를 인자(2)보다 먼저 본다(8.16절의 표).

빈도 제한:

- RPC마다 token bucket. `NetRateLimit = 값`은 초당 허용 횟수(양의 실수), `NetBurst = 값`은 한꺼번에 허용하는 횟수(1 이상의 정수)다. `NetBurst`를 생략하면 `NetRateLimit`의 2배를 올림한 값이고, `NetBurst`만 쓸 수는 없다. 둘 다 없으면 방향 기본값이다: `Server` RPC는 `net.rpc.default_rate`(기본 초당 60)와 `net.rpc.default_burst`(기본 120).
- 연결마다 전체 한도: 초당 RPC 수 `net.rpc.max_per_second`(기본 240), 초당 인자 byte `net.rpc.max_bytes_per_second`(기본 8 KiB — 클라이언트 송신 상한 16,000 byte/s 안에 든다).
- 넘친 비신뢰 호출은 버리고 센다. 신뢰 호출은 한도가 찰 때까지 미룬다(8.16절 — 회선이 멈췄다 풀리면 정상 호출도 한꺼번에 온다). 한도의 `net.rpc.flood_factor`(기본 4)배를 1 s 넘게 지속하고, 접속한 뒤로 한도 안에서 부를 수 있던 것보다도 많이 보냈으면 `RpcFlood`로 닫는다(8.16절).
- 클라이언트 쪽에도 같은 bucket을 둬서 정상 클라이언트는 한도를 넘는 호출을 보내기 전에 버리고 개발 빌드에서 경고한다(서버에서 끊기기 전에 개발자가 안다).
- 빈도 제한 값은 schema 해시에 들지 않는다(6.2절). 서버만 값을 고쳐 배포할 수 있다. 그때 옛 클라이언트의 미리 버리기는 자기 값으로 돌고 최종 판정은 서버가 한다. **서버의 값만 낮추면 정상 클라이언트의 신뢰 호출이 서버의 대기열에 쌓인다.** 4배 넘게 낮추면 옛 클라이언트의 호출이 넘침 판정(8.16절)에 닿아 대기열이 차기 전에 `RpcFlood`로 끊긴다. 크게 낮출 때는 클라이언트도 함께 배포한다. 대기열이 차면 서버가 RPC의 이름과 함께 연결마다 한 번 경고하고, 그래도 이어지면 클라이언트가 `ReliableOverflow`로 끊긴다. 낮출 때는 클라이언트도 함께 배포한다.

서버 → 클라이언트 방향은 신뢰하는 쪽이므로 검증하지 않는다. 형식 오류만 위반으로 센다.

## 8.6 빌드별 코드 제거

- **Sparks.** 컴파일러가 **게임 타깃의 종류**에 따라 본문을 뺀다(Sparks 14.7절 — 쿠킹이 아니라 게임 타깃을 빌드할 때 정해진다. `Game`과 `Editor` 타깃은 빼지 않는다): `Client` 타깃에서는 `Server` RPC의 본문과 권한 구역(`if HasAuthority` 블록으로 분석된 구역 — Sparks 14장의 권한 구역 분석)을, `Server` 타깃에서는 `OwnerClient`·`AllClients` RPC의 본문을 뺀다. 권한 구역은 **복제 클래스**(복제 필드나 RPC가 있는 클래스 사슬. `Actor`·`Component` 자신의 복제 필드는 세지 않는다 — 6.22절)에서만 뺀다. 복제 클래스가 아닌 타입의 객체는 클라이언트에서도 `HasAuthority()`가 참이라(6.14절) 그 구역이 클라이언트에서 실제로 돌기 때문이다(Sparks 14.7절). 반대로 복제 클래스의 instance는 클라이언트 World에서 언제나 거짓이고, 그 판정은 루트 Actor 묶음 단위라 복제 클래스 component 안의 `Owner.HasAuthority()`도 거짓이다(`keepOnClients`로 남은 객체, 로컬 spawn, 로컬 Actor에 붙인 복제 component 포함 — 6.14절, NWD57). 뺀 구역이 돌아야 했던 경우가 생기지 않는다. 호출 stub과 RPC 표는 남는다(번호가 같아야 한다). 뺀 본문만 참조하던 함수·상수도 도달 불가로 지운다.
  - 뺀 자리에 실행이 닿으면 지나가지 않고 fault `StrippedCode`가 난다(Sparks SD89). 위 규칙에서는 닿을 수 없으므로 엔진의 오류를 드러내는 안전망이다.
  - 실행 파일의 타깃과 뺀 방식이 다른 스크립트 프로그램은 시작할 때 `Unsupported`로 실패한다.
  - RPC 함수는 interface 함수를 구현할 수 없다(S0621). interface로 부르면 RPC라는 것이 부르는 자리에 드러나지 않고 본문이 부른 쪽에서 돈다.
- **C++.** 자동으로 빼지 않는다. 서버 전용 구현은 `#if ROCKS_WITH_SERVER_CODE`, 클라이언트 전용 구현은 `#if ROCKS_WITH_CLIENT_CODE` 안에 둔다. 메타 컴파일러는 RPC 본문이 가드 밖에 있어도 오류로 보지 않는다(`Game`의 단독 플레이와 `Editor`는 양쪽 다 필요하다).
- 목적은 클라이언트 실행 파일에 서버 로직(판정식, 드롭 표)이 실리지 않게 하는 것이다. schema 해시는 본문과 무관하므로 양쪽 빌드가 서로 붙는다. 스크립트의 `contentHash`와 `interfaceHash`도 타깃과 무관하게 같다(함수별 `bodyHash`는 다르므로 양쪽을 견주는 데 쓰지 않는다).

## 8.7 엔진이 쓰는 RPC

| 쓰임 | 내용 |
| --- | --- |
| 치트 함수 전달 | `ROCKS_FUNCTION(Cheat, Authority)` 함수를 클라이언트 콘솔에서 부르면 그 줄이 PlayerController의 내장 `Server` RPC `RunServerCommand`로 간다(8.18절). 서버는 그 연결의 `Developer`·`Admin` flag(5.4절)와 치트 허용 설정을 확인한 뒤 실행한다(CVar 24장이 예고한 경로). 실행한 계정·연결·문구를 `LogNetAudit`에 남긴다(10.5절) |
| CVar의 네트워크 역할 | `NetHost`가 세션 상태가 바뀔 때 `ConfigContext::SetNetworkRole`을 부른다(CVar 13.2절이 넷 모듈 몫으로 둔 지점): 서버 host 시작 → `Server`, 클라이언트 접속 완료 → `Client`, 종료 → `Standalone`. 한 프로세스에 서버와 클라이언트 host가 함께 있는 구성(2.7절)은 문맥의 역할이 GameInstance마다 있어야 한다(11.5절) |
| 권한 이벤트 | 이벤트 리플렉션의 권한 전용 발행은 `HasAuthority()` 검사다. 클라이언트로 알려야 하는 이벤트는 게임이 `AllClients` RPC나 상태 필드로 싣는다. 이벤트 자체를 자동으로 복제하지 않는다 |
| 서버 콘솔 명령 | `net.server.exec <명령>`: `Admin` 연결이 서버 콘솔 명령을 실행한다. 같은 `RunServerCommand`이고 결과 문구는 `OwnerClient` RPC `ShowServerReply`로 돌아온다. `LogNetAudit`에 남긴다 |
| 디버그 요청 | 10장의 서버 쪽 질의(`net.why`, 객체 조회)를 클라이언트에서 부르는 것도 같은 RPC다. `Developer` 계정은 보기만 하는 `net.` 명령을 쓸 수 있다 |

## 8.8 Sparks 14장 개정 요청 요약

- 조건: `@net(OwnerOnly)`에 더해 `SkipOwner`·`InitialOnly`·`Group(이름)`(6.10절).
- `@rpc`의 `SkipOwner`, `RateLimit:`·`Burst:`(8.5절의 `NetRateLimit`·`NetBurst`), `Validate:`.
- 신뢰 RPC의 순서 보장은 "같은 루트 객체 안"임을 명시(8.3절).
- 문맥 이름 `Caller`(`Player?`)에 더해 `RpcTime`(8.4절의 `RpcTime`).
- 빌드별 본문 제거(8.6절)와 그 진단: 제거된 구역에서만 쓰는 import는 경고하지 않는다.
- `@deterministic`과 예측 실행 문맥의 연결(9.6절).
- `@net` 표준 타입: `NetArray`·`NetList`·`NetMap`·`NetSet`·`NetTimer`·`NetStopwatch`(6.12절).

Sparks 14.10절의 질문 Q1–Q11에 대한 답(개정 3. 개정 5에서 Q2·Q3·Q8·Q10·Q11을 보완했다):

| 질문 | 답 | 자리 |
| --- | --- | --- |
| Q1 빈도 제한 표기 | 초당과 burst를 따로 받는다. burst 생략은 2배 올림 | 8.1·8.5절 |
| Q2 스스로 부른 서버 RPC의 `Caller` | 타입을 `Player?`로 한다. Sparks 타입은 `SessionPlayer?`다(C++ `Player`의 Sparks 이름 — SD88). 소유 플레이어가 있으면 그 플레이어, 없으면 null. 문맥에 `fromNetwork`(Sparks `FromNetwork`)를 더했다(개정 5) | 8.4절 |
| Q3 권한 구역 제거의 범위 | 복제 클래스에서만 뺀다. 클라이언트에서 `HasAuthority()`는 로컬 묶음만 참이고 판정 단위는 루트 Actor다(개정 5 — `keepOnClients`로 남은 객체, 로컬 Actor에 붙인 복제 component 포함. 막지 않고 개발 빌드가 경고한다) | 8.6·6.14절 |
| Q4 초기 상태의 통지 시점 | BeginPlay 앞이 맞다. 초기 적용은 `OnReplicated`만 부르고 변경 통지를 내지 않는다. 통지 문맥에 적용 종류(`Initial`·`Update`·`Reconcile`)가 있다 | 6.6·7.11절 |
| Q5 보통 `Array`·`Map`·`Set` | 필드 전체를 보내는 직렬화기 | 6.12절 |
| Q6 `RpcTime` | `RpcTime { tick, fraction, viewTick, viewFraction }` | 8.4절 |
| Q7 보정 뒤 `Changed` 묶기 | 재실행 중 통지를 미루고 `NetReconcile` 끝에 필드마다 한 번 | 9.5절 |
| Q8 정적 토큰 표 | 두지 않는다. 에셋·클래스는 ID를 연결마다 한 번 보내고 그 뒤로 번호를 쓴다(개정 34) | 6.9절 |
| Q9 RPC 객체 인자의 범위 검사 | 받는 쪽 검사에 더했다. 풀리지 않으면 호출을 버린다 | 8.5절 |
| Q10 schema 해시 | 이름이 아니라 안정 ID로 해시한다(타입도). 빈도 제한은 해시에서 뺐다(개정 5) | 6.2절 |
| Q11 Sparks의 예측 입력 | 묶음 구성원마다 입력 조각 하나. 표기는 Sparks가 정한다. 조각은 입력 자리 번호로 구분하고 배치 번호는 없앴다(개정 5 — Sparks가 볼 것은 달라지지 않는다) | 9.2절 |
