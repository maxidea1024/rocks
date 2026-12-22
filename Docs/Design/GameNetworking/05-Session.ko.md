# 5. 세션

[표지](README.ko.md)

연결이 선 뒤 플레이어가 게임에 들어오고 나가는 흐름이다. 메시지는 모두 제어 흐름(3.6절)의 신뢰 메시지다.

메시지·검증·승인·질의는 엔진 타입을 모르는 `NetSession` 모듈의 `NetSessionServer`와 `NetSessionClient`가 맡는다. `NetHost`(NetGame)는 그것을 소유하고 World·GameDirector와 잇는다.

## 5.1 접속 메시지

| 메시지 | 방향 | 내용 |
| --- | --- | --- |
| `JoinRequest` | 클라 → 서버 | 빌드 ID, schema 묶음 해시, 콘텐츠 manifest 해시, 승인 토큰, 재접속 토큰(있으면), 플레이어 이름과 옵션(게임이 정한 key·value), 원하는 `rate`, 플랫폼 |
| `JoinRejected` | 서버 → 클라 | 사유 코드(5.8절), 문구, 불일치 상세(개발 빌드) |
| `JoinAccepted` | 서버 → 클라 | 연결의 플레이어 ID, tick rate, 지금 서버 tick, 송신 주기, 승인된 `rate`, 로드할 월드(레벨 패키지 이름·옵션)와 월드 번호, 재접속 토큰, 재접속으로 이어 붙었는지(5.7절) |
| `WorldReady` | 클라 → 서버 | 로드한 월드 ID. 주 Level과 공간 밖 셀까지 로드한 뒤에 보낸다. 공간 셀은 스트리밍 소스인 PlayerController가 생긴 뒤에야 고를 수 있으므로 그 뒤의 `CellsChanged`로 보고한다(7.4절) |
| `PlayerStart` | 서버 → 클라 | 이 연결의 PlayerController `NetObjectId`. 초기 동기화가 끝났다는 표시(6.13절) |
| `TravelBegin` | 서버 → 클라 | 새 월드, 월드 번호(전환마다 1 오른다) |
| `TravelReady` | 클라 → 서버 | 월드 번호 |

- 첫 byte가 종류다: 1 `JoinRequest`, 2 `JoinRejected`, 3 `JoinAccepted`, 4 `WorldReady`, 5 `PlayerStart`, 6 `TravelBegin`, 7 `TravelReady`. 16 이상은 위 계층(복제·셀 보고·큰 상태)의 것이고 참가한 연결(`WorldReady` 뒤)에서만 오간다. 나머지는 `NetBitWriter`로 쓴다. 모르는 종류, 잘리거나 남는 내용, 방향이나 순서가 틀린 메시지는 위반이다. 클라이언트의 위 계층 frame은 `WorldReady`가 도착한 것을 확인한 뒤부터 나간다. frame은 신뢰 메시지를 앞지를 수 있어, 먼저 닿으면 서버가 위반으로 센다.
- 길이 상한: 빌드 ID 64, 이름 64, 승인 토큰 1,024, 옵션 16개(key 32, value 256, 합계 1,536), 월드 이름 256, 월드 옵션 1,024, 거절 문구 512, 거절 상세 1,024 byte. `JoinRequest`는 어떤 값으로도 참가 전 상한(4 KiB)을 넘지 않는다.
- 프로토콜 번호는 싣지 않는다. handshake의 version 칸과 `Open` frame이 이미 본다(3.3절). 정적 토큰 테이블 해시도 싣지 않는다. 콘텐츠 manifest 해시에 들어 있다(5.2절).
- 정상 종료를 미리 알리는 메시지는 두지 않는다. `Close` frame이 사유와 함께 세 번 나가므로 같은 일을 두 번 하는 셈이다. 상대가 `Close`를 보냈으면 정상 종료다. 세 번을 모두 잃으면 timeout으로 닫히고 재접속을 기다리는 시간만 헛돈다.

첫 Transport 패킷에 `JoinRequest`가 함께 실린다(3.3절). 왕복 수는 Hello·Welcome 1회 + `JoinRequest`·`JoinAccepted` 1회다.

참가 전 연결의 한도:

- handshake가 끝난 뒤 `net.session.join_timeout`(기본 5 s) 안에 `JoinRequest`가 다 도착하지 않으면 `JoinTimeout`으로 닫는다.
- `JoinRequest`를 기다리는 연결 수는 `net.session.max_pending`(기본 64)까지다. 넘으면 가장 오래된 것부터 `JoinTimeout`으로 닫는다. 거절을 받고 닫히기를 기다리는 연결도 여기에 넣고 먼저 닫는다(ACK하지 않는 상대가 거절당한 채 자리를 차지하지 못한다). 한도는 받은 패킷을 모두 처리한 뒤(`Send`)에 본다. 받는 도중에 보면 요청이 이미 도착한 연결도 요청 전으로 보인다. 끝점의 연결 수는 `정원 + 2 × max_pending`까지다(닫는 중인 연결의 몫). 그것도 넘으면 `ServerFull`로 거절하고 `handshake.dropped.full`로 센다. 승인을 기다리는 연결은 여기에 넣지 않는다. 정원과 승인 시한이 따로 묶고, 넣으면 새 연결을 많이 여는 것으로 남의 승인을 밀어낼 수 있다.
- 참가 전에는 제어 흐름 메시지 상한이 4 KiB, 수신 창이 8개다(3.6절의 256 KiB·256개는 참가한 연결의 값이다).
- `net.session.join.pending`(gauge)과 `pending_timeout`으로 센다.

## 5.2 검증

서버는 `JoinRequest`를 아래 순서로 본다. 하나라도 실패하면 `JoinRejected`를 보내고 그것이 도착한 뒤 닫는다(`CloseAfterMessages`).

1. **프로토콜 번호.** 정확히 같아야 한다. handshake에서 이미 봤다(3.3절). wire 형식(3–9장)이 바뀌면 올린다. **빌드 ID는 검증하지 않는다.** 로그와 캡처에 남길 뿐이다. 서버만 고친 빌드나 플랫폼별 빌드가 서로 붙을 수 있어야 하고, 붙어도 되는지는 아래 두 해시가 정한다.
2. **schema 묶음 해시.** 모든 복제 schema와 RPC 서명의 해시(6.2절)를 안정 타입 ID 순으로 모아 BLAKE3로 묶은 값이다(타입 이름을 바꿔도 값이 같다). 다르면 `SchemaMismatch`다. 개발 빌드는 클라이언트가 이어서 schema별 해시 목록을 보내고 서버가 다른 schema 이름을 돌려준다(어느 타입의 어느 필드가 다른지 양쪽 로그에 남는다). 배포 빌드는 이름을 보내지 않는다.
3. **콘텐츠 manifest 해시.** 쿠킹 manifest의 네트워크 관련 부분(레벨 패키지의 복제 객체 목록, 정적 토큰 테이블)의 해시다. 이 부분은 쿠킹 대상과 무관한 입력으로 만든다(6.9절). 다르면 `ContentMismatch`. 에디터·개발 빌드는 `net.dev.skip_content_check 1`로 건너뛸 수 있다(쿠킹하지 않은 콘텐츠로 시험할 때).
4. **정원.** 접속 수가 정원(`net.session.max_players`)에 닿았으면 `ServerFull`이다. 외부 호출이 드는 다음 단계보다 먼저 본다. 승인을 기다리는 연결도 센다(여럿이 함께 기다리다 정원을 넘지 않는다).
5. **승인 토큰.** `NetAuthProvider`가 검증한다(5.4절).
6. **게임 규칙 승인.** GameDirector의 `ApproveJoin`(5.3절).

schema별 해시 목록과 `net.dev.skip_content_check`는 두 해시를 실제로 만드는 NW6에서 넣는다. 승인과 접속 전체에 걸린 시간(`net.session.join.auth_ms`·`time_ms`)과 사유별 거절 수를 센다.

## 5.3 게임 프레임워크 연결

[엔진 런타임](../EngineRuntime/19-GameDirector.ko.md) 19–21장의 Login 흐름에 네트워크 입구를 더한다(11.5절 개정 요청).

| 시점 | 호출 | UE 대응 |
| --- | --- | --- |
| `JoinRequest` 검증 6단계 | `GameDirector::ApproveJoin(const PlayerJoinInfo&) → Result<void>` — 인원·비밀번호·차단 목록. 실패 문구가 `JoinRejected`에 실린다 | `PreLogin` |
| `WorldReady` 받음 | `GameDirector::Login(플레이어 handle) → Result<ObjectHandle>` — PlayerController 생성. 지금의 `Login`과 같은 함수이고 플레이어가 `NetPlayer`일 뿐이다 | `Login` |
| 그 직후 | `PostLogin(PlayerController&)` → `HandleStartingNewPlayer` → `RestartPlayer` | `PostLogin` |
| 연결 종료 | PlayerController 파괴 → `Logout(Controller&)`. 재접속 대기면 5.7절 | `Logout` |

- `NetPlayer`는 연결에 붙은 플레이어다(UE의 원격 `UPlayer`인 `UNetConnection` 역할). `LocalPlayer`와 공통 기반 `Player`를 갖는다. 서버 World에는 `LocalPlayer`가 없다. `Player` 기반 클래스와 `PlayerJoinInfo`는 Gameplay 모듈에 있고 `NetPlayer`는 `NetGame`에서 `Player`를 파생한다(`NetGame`이 Gameplay에 의존하므로 GameDirector는 `NetGame`의 타입을 쓸 수 없다 — 엔진 런타임 44장). 재접속(5.7절)에서는 같은 `NetPlayer`가 새 연결로 옮겨 붙는다.
- 클라이언트 쪽 흐름: `JoinAccepted` → 월드 로드(`OpenWorld`, GameDirector는 만들지 않는다 — 클라이언트 World에는 Director가 없다) → `WorldReady` → 복제로 GameState·PlayerController·PlayerState·Pawn을 받는다 → `PlayerStart`를 받으면 `LocalPlayer`와 PlayerController를 잇는다(`SetPlayer`).
- **BeginPlay 시점.** 클라이언트 World의 BeginPlay는 GameState가 복제로 도착하고 그 `hasBegunPlay`가 참일 때 돈다(19장의 규칙 — 매치 시작 상태와는 별개다). `hasBegunPlay`는 World Tick 안에서 도착하는데 그 안에서는 `World::BeginPlay`를 시작할 수 없어 다음 `OnEngineTick`에서 시작한다(한 frame 뒤 — 엔진 런타임 44장). 그 전에 도착한 복제 객체는 생성만 되고 BeginPlay를 기다린다.
- 복제되는 프레임워크 객체: GameState(모든 연결), PlayerState(모든 연결), PlayerController(소유 연결만 — 다른 클라이언트에는 없다), Pawn(범위 규칙대로). GameDirector는 복제하지 않는다.

## 5.4 승인 토큰

```cpp
class NetAuthProvider {   // NetSession/NetAuthProvider.h. 온라인 서비스 adapter가 구현한다
public:
    virtual void BeginVerify(uint64 request, Span<const uint8> token, const NetAuthContext& context, NetAuthSink& sink) noexcept = 0;
    virtual void CancelVerify(uint64 request) noexcept = 0;   // 연결이 끊겼거나 시한이 지났다
};
struct NetAuthResult { String account; String displayName; uint32 flags; /* Admin, Developer */ };
```

- 검증은 비동기다. 결과가 `net.session.auth_timeout`(기본 5 s) 안에 오지 않으면 `AuthTimeout`으로 거절한다. 그동안 연결은 "승인 대기"이고 복제 범위에 들지 않는다. 결과는 `sink.OnVerified(request, 결과)`로 준다. 같은 호출 안에서 바로 불러도 되고, 나중이면 세션과 같은 스레드에서 부른다. 이미 끝난 요청의 답은 버린다.
- 토큰은 audience(서버 키 ID 또는 세션 ID), 만료, 일회용 난수를 담아야 한다(보안 채널 4.3절). 형식은 provider 몫이다.
- 내장 구현 셋: `NetAuthNone`(이름만 받는다 — 개발·LAN, 배포 빌드에서 쓰려면 프로젝트 설정으로 명시), `NetAuthSharedSecret`(서버 비밀번호 — 비공개 서버, 아래), `NetAuthMatch`(매치메이킹 서버가 서명한 승인 토큰을 공개키로 검증한다. 토큰 종류는 매치 명단에 묶인 것과 세션에 묶인 것 둘이다. 외부 호출이 없다 — 12.8절).
- **서버 비밀번호.** 비밀번호를 보내지 않는다. 양쪽이 비밀번호와 서버 키 ID(salt)로 Argon2id 키를 만들고, 클라이언트는 `HMAC-SHA-256(키, "rocks-join" ‖ handshakeHash)`를 토큰으로 낸다. `handshakeHash`가 연결마다 달라 다른 연결에서 다시 쓸 수 없다. 키 만들기는 수십–수백 ms가 걸리므로 서버는 시작할 때 한 번, 클라이언트는 접속을 시작하기 전에 worker에서 한다(`NetSharedSecret::TryDerive`). 비밀번호를 아는 것만 증명하므로 계정은 비어 있다.
- `flags`의 `Admin`·`Developer`는 치트 명령 전달(8.7절)과 서버 디버그 도형 전달(10.12절)의 허용 조건이다.

## 5.5 월드 전환

1. 서버 게임 코드가 `NetHost::TravelTo(월드, 옵션)`을 부른다.
2. 서버는 모든 연결에 `TravelBegin`(새 월드 번호)을 보내고 복제 범위를 비운다(객체 파괴 레코드를 보내지 않는다 — 클라이언트는 World를 통째로 버린다). 클라이언트는 `TravelBegin`을 받으면 아직 보내지 않은 RPC와 입력을 버린다. 그 사이에 엇갈린 `State`·`Input`·`Rpc` frame은 월드 번호가 달라 양쪽에서 건너뛴다(3.5절).
3. 서버는 이어받을 상태를 모은다: PlayerState의 `SaveForTravel`이 `TravelRecord`를 만들고, 새 World의 PlayerState가 `RestoreFromTravel`로 받는다(`OpenWorld`는 옛 World를 파괴한 뒤 새 World를 만들어 두 PlayerState가 함께 살아 있지 않다. UE `CopyProperties` 대응). 게임이 등록한 이어받기 상태는 GameDirector의 같은 이름 함수가 맡는다(엔진 런타임 44장).
4. 서버가 `OpenWorld`로 새 World를 연다. 연결과 `NetPlayer`는 유지된다. 복제 객체 등록부와 동적 토큰 표를 비운다. slot의 generation은 0으로 되돌리지 않고 이어 간다(6.1절).
5. 클라이언트는 `TravelBegin`을 받으면 새 월드를 로드하고 `TravelReady`를 보낸다. 서버는 그 연결에 대해 5.3절의 Login부터 다시 한다(이어받은 PlayerState를 붙인다).

- 전환 중 timeout은 로드 timeout(3.9절)을 쓴다.
- tick 번호는 전환해도 이어진다.
- UE의 seamless travel처럼 중간 월드를 거치지 않는다. 연결을 유지한 채 월드만 바꾼다.
- 엔진 런타임 21.3절의 `OpenWorld` 정리는 PlayerController를 파괴하면서 `Logout`을 부른다. 월드 전환에서는 접속이 유지되므로 `Logout`이 아니라 이어받기 hook(`OnTravelDetach`)을 부르도록 개정을 요청한다(11.5절).

## 5.6 초기 동기화

- 범위에 처음 드는 연결은 받을 것이 많다. 예산 안에서 우선순위대로 여러 tick에 걸쳐 보낸다(6.13절). 그동안 연결 상태는 "초기 동기화"다.
- 서버는 그 연결의 첫 `CellsChanged`(PlayerController를 받은 클라이언트가 공간 셀을 로드하고 보내는 첫 보고 — 스트리밍이 없는 월드는 빈 보고)를 처리한 뒤 처음 계산한 범위를 그 연결의 **초기 집합**으로 찍어 둔다. `WorldReady` 시점에는 공간 셀의 레벨 배치 객체가 아직 범위에 없다. 초기 집합의 객체가 모두 확정됐거나 그 사이에 범위를 벗어났을 때 `PlayerStart`를 보낸다. 그 뒤에 범위에 든 객체는 기다리지 않는다(객체가 계속 생기는 전투 중에 들어와도 조건이 끝난다). 클라이언트는 그때 로딩 화면을 내린다.
- 걸린 시간·byte·객체 수는 연결마다 기록한다(`net.session.initial_sync.*`).

## 5.7 재접속

- 서버는 `JoinAccepted`에 재접속 토큰(32 byte 난수)을 준다.
- 연결이 timeout·경로 실패로 끊기면(상대가 `Close`를 보내지 않은 종료) 서버는 PlayerController를 파괴하지 않고 "연결 끊김" 상태로 `net.session.resume_window`(기본 30 s) 동안 둔다. GameDirector는 `OnPlayerDisconnected(Controller&)`를 받고 Pawn을 어떻게 둘지 정한다(기본: 그대로 두고 입력 없음).
- 클라이언트는 자동으로 다시 붙는다: 새 Hello → `JoinRequest`(재접속 토큰 포함). 서버는 토큰이 맞으면 Login을 건너뛰고 기존 PlayerController를 새 연결에 잇는다(`OnPlayerReconnected`). 그 플레이어의 옛 연결이 아직 살아 있으면 `Superseded`로 닫고 진행한다. 복제 상태는 처음부터 다시 보낸다(연결별 확정 상태는 이어받지 않는다).
- 이어 붙었다는 표시가 든 `JoinAccepted`를 받은 클라이언트는 **복제 상태를 버린다**: 동적 복제 객체를 모두 파괴하고, 레벨 배치 객체의 묶음을 풀고, index 표·저장소·미해결 참조·예측 이력·객체 흐름 순번을 비운 뒤 `WorldReady`부터 다시 한다. 월드는 다시 로드하지 않는다. 끊긴 동안 서버의 slot이 다시 쓰였을 수 있으므로 옛 index 표를 이어 쓰지 않는다.
- 창이 지나면 `Logout`이 돌고 PlayerState는 비활성 목록으로 간다(새로 만들지 않고 원래 객체를 목록으로 옮긴다 — 기본 300 s·16개, 엔진 런타임 44장). 같은 계정이 새로 들어오면 GameDirector가 비활성 PlayerState를 찾아 붙일 수 있다.
- 클라이언트의 재시도: 1 s 간격으로 창이 끝날 때까지. 게임 UI는 `NetHost`의 상태 이벤트(`Reconnecting`·`Reconnected`·`Lost`)를 받는다.

## 5.8 종료 사유

`Close` frame과 `JoinRejected`가 싣는 코드다. 코드마다 카운터가 있고(`net.session.close.<이름>` — 이름은 snake_case로 바꾼 것. 서버에서 상대가 닫은 것은 사유와 상관없이 `net.session.close.by_peer`로만 센다. 사유를 상대가 고르기 때문이다) 연결 이벤트 이력의 마지막 항목이 된다.

| 코드 | 이름 | 뜻 |
| --- | --- | --- |
| 1 | `Quit` | 정상 종료 |
| 2 | `Timeout` | 수신 없음 |
| 3 | `ProtocolMismatch` | 프로토콜 번호 불일치 |
| 4 | `SchemaMismatch` | schema 묶음 해시 불일치 |
| 5 | `ContentMismatch` | 콘텐츠 manifest 불일치 |
| 6 | `AuthFailed`·7 `AuthTimeout` | 승인 실패·시간 초과 |
| 8 | `ServerFull` | 인원 초과 |
| 9 | `Rejected` | 게임 규칙이 거절(문구 포함) |
| 10 | `Kicked`·11 `Banned` | 운영 조치 |
| 12 | `ProtocolViolation` | 형식 위반 누적(2.8절) |
| 13 | `Flood` | 수신 한도 초과 지속(3.12절) |
| 14 | `ReliableOverflow` | 신뢰 대기열 넘침(3.6절) |
| 15 | `RpcValidationFailed`·16 `RpcFlood` | RPC 검증 실패·빈도 한도(8.5절) |
| 17 | `ServerShutdown` | 서버 종료 |
| 18 | `Travel` | 월드 전환 실패 |
| 19 | `PathLost` | 경로 실패 뒤 대체 경로 없음(4.6절) |
| 20 | `Superseded` | 같은 계정의 새 연결이 대체 |
| 21 | `InternalError` | 서버 쪽 오류 |
| 22 | `JoinTimeout` | 참가 요청이 시한 안에 오지 않음, 또는 요청을 기다리는 연결이 많아 밀려남 |

## 5.9 세션 찾기와 서버 정보

```cpp
class NetSessionProvider {   // 세션 광고·조회·참가. 온라인 서비스 adapter가 구현한다
public:
    virtual void Advertise(const NetSessionInfo& info, NetSessionSink& sink) noexcept = 0;   // 호스트·서버가 주기적으로. 첫 답에 세션 ID와 (있으면) ticket
    virtual void Unadvertise(NetSessionId id) noexcept = 0;                                  // 닫을 때 바로 내린다
    virtual void Find(const NetSessionQuery& query, NetSessionSink& sink) noexcept = 0;
    virtual void Join(const NetSessionJoin& join, NetSessionJoinSink& sink) noexcept = 0;    // 세션 ID 또는 참가 코드 → 세션 정보(주소·서버 공개키·ticket)와 승인 토큰
};
```

- `NetSessionInfo`: 세션 ID, 이름, 월드, 인원·정원, 빌드 묶음(12.3절 — 찾기는 묶음이 같은 세션만 보여 준다)과 빌드 ID(표시용), 서버 공개키와 그 신뢰 수준(`keyTrust` — `Verified`·`Unverified`), 주소(있으면), rendezvous·relay 주소와 ticket(있으면), 게임 정의 속성.
- 내장 구현:
  - **직접 주소.** `net.open <주소>[:port]` 콘솔 명령과 `--connect=` 명령줄. 개발용(3.3절의 키 신뢰 주의).
  - **LAN 찾기.** 게임 port의 범위(`net.lan.port`부터 `net.lan.port_count`개, 기본 7777부터 8개)로 IPv4 broadcast와 IPv6 link-local multicast 질의(종류 32)를 보내고 응답(종류 33)을 모은다. 서버는 게임 소켓으로 답한다. 찾기 전용 소켓과 port를 두면 한 기기에 띄운 서버 여럿이 그 port를 나눠 받아야 한다. 응답에 세션 정보와 서버 공개키가 실린다. 이 키는 인증되지 않은 키다(같은 LAN의 누구나 응답을 꾸밀 수 있다). `keyTrust`가 `Unverified`로 표시되고, 배포 빌드에서 이런 세션에 붙으려면 프로젝트 설정 `net.lan.allow_unverified_key`가 필요하다.
- **서버 상태 질의**(종류 32·33): 인증 없이 서버 상태를 답한다. 운영 감시(`net-query`, 10.10절), 서버 목록, LAN 찾기, 개발용 키 받기(3.3절)가 모두 이 질의 하나를 쓴다. `net.server.status_query 0`으로 끈다.
  - 질의: `32 ‖ 형식 번호(1) ‖ 난수(8) ‖ 1,200 byte까지 0`. 응답: `33 ‖ 형식 번호(1) ‖ 난수(8) ‖ 정보`. 길이가 1,200이 아닌 질의는 버리므로 응답이 질의보다 클 수 없다(증폭 방지). 받는 쪽은 자기가 낸 난수의 응답만 본다.
  - 정보(`NetServerStatus`): instance 번호(8 — 서버를 띄울 때 뽑은 난수), 프로토콜 번호, tick rate, 인원(승인 대기 포함)·정원, 비밀번호가 필요한지, 서버 공개키, schema 묶음 해시, 콘텐츠 해시, 서버 이름(≤64), 월드 이름(≤256), 빌드 ID(≤64), 게임이 정한 속성(16개, 합계 512 byte까지). 가장 긴 값으로 채워도 1,200 byte 안이다. 해시가 있어 찾는 쪽이 붙을 수 없는 서버를 미리 표시한다. 세션이 아는 값을 먼저 채우고 게임이 `DescribeServer`에서 이름과 속성을 더한다.
  - 한도는 주소 prefix(IPv4 /32, IPv6 /64, link-local은 주소와 망 번호 전체 — LAN의 모두가 `fe80::/64`를 쓴다)마다 초당 5개(몰아서 10개)와 서버 전체 초당 200개다. 넘으면 답하지 않고 센다(`net.query.limited`). prefix 한도를 먼저 보아 한 곳의 홍수가 전체 몫을 쓰지 못한다.
  - 끝점은 종류 16 이상의 datagram을 `NetRawDatagramHandler`로 넘기고 `TrySendRaw`로 답을 받는다. `TrySendRaw`는 끝점의 어느 콜백에서나 부를 수 있다. NW14의 rendezvous·relay도 같은 입구를 쓴다.
- **`NetServerBrowser`**(`NetSession`)가 묻는 쪽이다. 주소 하나를 묻거나(`TryQuery`) LAN을 찾는다(`TrySearchLan`). 자기 소켓을 갖고 접속과 무관하게 돈다. `Update`를 frame마다 부르면 결과가 `OnServerFound`와 `OnQueryFinished`로 온다.
  - 질의는 0·250·500·1,000 ms에 네 번 보내고 2 s에 끝난다(UDP 손실). 보낼 때마다 난수가 달라 RTT를 정확히 잰다. 주소 질의는 첫 답에서 끝나고 LAN 찾기는 시한까지 모은다.
  - LAN 찾기가 보내는 곳: 켜져 있는 망마다 그 subnet의 directed broadcast 주소(`255.255.255.255`는 여러 망 가운데 하나로만 나간다)와 IPv6 multicast 그룹 `ff12::526f:636b`, 그리고 이 기계(`127.0.0.1`). 서버는 소켓을 열 때 망마다 그룹에 든다. 나중에 생긴 망은 IPv4로만 찾힌다.
  - 여러 망으로 같은 서버의 답이 오면 instance 번호로 하나로 합치고 먼저 온 주소를 쓴다. 찾은 서버는 256개까지다(LAN의 누가 꾸민 답으로 메모리를 쓰지 못한다).
  - 휴대 기기의 제약: Android는 `WifiManager.MulticastLock`과 `CHANGE_WIFI_MULTICAST_STATE` 권한이 없으면 multicast(기기에 따라 broadcast도)를 거를 수 있고, iOS는 multicast·broadcast를 보내는 데 entitlement가 필요하다. 휴대 기기에서 찾는 쪽은 보내고 unicast 답만 받으면 되므로 Android는 그대로 되고, 휴대 기기가 여는 서버(플레이어 호스팅, NW14)를 LAN에서 찾히게 할 때 lock과 권한을 넣는다. iOS entitlement는 iOS 플랫폼 작업에서 넣는다. 그 전에는 주소를 직접 쳐서 붙는다.
- **매치메이킹 서버.** `NetSessionMatch`가 `NetMatch`의 세션 목록과 참가 코드를 쓴다(12.11절).
- 매치메이킹은 12·13장이다. 그 결과물도 `NetSessionInfo` 하나와 승인 토큰이다. 친구 목록과 초대 알림은 범위 밖이다.

## 5.10 기록 연결

- 서버는 **기록 연결**을 만들 수 있다: 소켓 대신 파일 sink에 붙은 `NetConnection`이다. 복제 파이프라인에서는 다른 연결과 같고, 필터는 "전부"(또는 지정한 시점 하나를 따라가는 관심 격자)이며, 손실이 없으므로 모든 송신이 즉시 확정된다. 대역 예산은 따로 준다(`net.record.rate`).
- 기록 파일은 tick별 평문 패킷의 나열에 주기적인 keyframe(그 시점의 전체 상태 — 임의 지점 탐색용)을 더한 것이다. 재생은 클라이언트 `NetHost`가 소켓 대신 파일 source에서 패킷을 읽는 것이다. 클라이언트 수신 경로가 그대로 돈다.
- 기록 전용 복제 경로와 조건(UE의 replay 조건 5개, demo 드라이버)은 없다. 기록에만 보내거나 빼야 하는 필드는 복제 그룹(6.10절)으로 다룬다.
- 클라이언트 쪽 기록(자기가 받은 패킷을 저장)은 패킷 캡처(10.10절)가 한다. 캡처를 재생 source로 쓸 수 있게 형식을 같게 둔다.
- 구현 단계는 NW16이다. 기록 파일 형식 상세는 그 단계에서 이 절을 늘린다.
