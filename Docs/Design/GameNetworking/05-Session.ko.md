# 5. 세션

[표지](README.ko.md)

연결이 선 뒤 플레이어가 게임에 들어오고 나가는 흐름이다. 메시지는 모두 제어 흐름(3.6절)의 신뢰 메시지다.

메시지·검증·승인·질의는 엔진 타입을 모르는 `NetSession` 모듈의 `NetSessionServer`와 `NetSessionClient`가 맡는다. `NetHost`(NetGame)는 그것을 소유하고 World·GameDirector와 잇는다.

## 5.1 접속 메시지

| 메시지 | 방향 | 내용 |
| --- | --- | --- |
| `JoinRequest` | 클라 → 서버 | 빌드 ID, schema 묶음 해시, 콘텐츠 manifest 해시, 콘텐츠 요약(에셋 수 4 byte와 에셋 ID의 해시 8 byte — 개발 빌드만, 아니면 0), 승인 토큰, 재접속 토큰(있으면), 플레이어 이름과 옵션(게임이 정한 key·value), 원하는 `rate`, 플랫폼 |
| `JoinRejected` | 서버 → 클라 | 사유 코드(5.8절), 문구, 불일치 상세(개발 빌드), 타입의 목록을 보내면 어느 것이 다른지 답한다는 표시 1 byte(0·1 — `SchemaMismatch`에만, 개발 빌드) |
| `SchemaList` | 클라 → 서버 | 이쪽이 복제하는 타입의 목록(6.69절). 위의 표시를 받은 뒤에만 |
| `SchemaDiff` | 서버 → 클라 | 다른 타입과 그 필드(6.69절) |
| `JoinAccepted` | 서버 → 클라 | 연결의 플레이어 ID, tick rate, 지금 서버 tick, 송신 주기, 승인된 `rate`, 로드할 월드(레벨 패키지 이름·옵션)와 월드 번호, 재접속 토큰, 재접속으로 이어 붙었는지(5.7절), 레코드에 더 싣는 검증(`stateChecks` — 6.38절) |
| `WorldReady` | 클라 → 서버 | 로드한 월드 ID. 주 Level과 공간 밖 셀까지 로드한 뒤에 보낸다. 공간 셀은 스트리밍 소스인 PlayerController가 생긴 뒤에야 고를 수 있으므로 그 뒤의 `LevelReport`로 보고한다(6.51절) |
| `PlayerStart` | 서버 → 클라 | 월드 번호와 보낼 때 PlayerState가 있었는지 1 byte(0·1). 초기 동기화가 끝났다는 표시(6.13절). PlayerController의 번호는 싣지 않는다(6.66절) |
| `TravelBegin` | 서버 → 클라 | 새 월드, 월드 번호(전환마다 1 오른다) |
| `TravelReady` | 클라 → 서버 | 월드 번호 |

- 첫 byte가 종류다: 1 `JoinRequest`, 2 `JoinRejected`, 3 `JoinAccepted`, 4 `WorldReady`, 5 `PlayerStart`, 6 `TravelBegin`, 7 `TravelReady`, 8 `SchemaList`, 9 `SchemaDiff`. 16 이상은 위 계층(복제·셀 보고·큰 상태)의 것이고 참가한 연결(`WorldReady` 뒤)에서만 오간다. 나머지는 `NetBitWriter`로 쓴다. 모르는 종류, 잘리거나 남는 내용, 방향이나 순서가 틀린 메시지는 위반이고 연결을 닫는다. 클라이언트의 위 계층 frame은 `WorldReady`가 도착한 것을 확인한 뒤부터 나간다. frame은 신뢰 메시지를 앞지를 수 있어, 먼저 닿으면 서버가 위반으로 센다.
- 길이 상한: 빌드 ID 64, 이름 64, 승인 토큰 1,024, 옵션 16개(key 32, value 256, 합계 1,536), 월드 이름 256, 월드 옵션 1,024, 거절 문구 512, 거절 상세 1,024 byte. `JoinRequest`는 어떤 값으로도 참가 전 상한(4 KiB)을 넘지 않는다.
- 프로토콜 번호는 싣지 않는다. handshake의 version 칸과 `Open` frame이 이미 본다(3.3절).
- 정상 종료를 미리 알리는 메시지는 두지 않는다. `Close` frame이 사유와 함께 세 번 나가므로 같은 일을 두 번 하는 셈이다. 상대가 `Close`를 보냈으면 정상 종료다. 세 번을 모두 잃으면 timeout으로 닫히고 재접속을 기다리는 시간만 헛돈다.

첫 Transport 패킷에 `JoinRequest`가 함께 실린다(3.3절). 왕복 수는 Hello·Welcome 1회 + `JoinRequest`·`JoinAccepted` 1회다.

참가 전 연결의 한도:

- handshake가 끝난 뒤 `net.session.join_timeout`(기본 5 s) 안에 `JoinRequest`가 다 도착하지 않으면 `JoinTimeout`으로 닫는다.
- `JoinRequest`를 기다리는 연결 수는 `net.session.max_pending`(기본 64)까지다. 넘으면 가장 오래된 것부터 `JoinTimeout`으로 닫는다. 거절을 받고 닫히기를 기다리는 연결도 여기에 넣고 먼저 닫는다(ACK하지 않는 상대가 거절당한 채 자리를 차지하지 못한다). 한도는 받은 패킷을 모두 처리한 뒤(`Send`)에 본다. 받는 도중에 보면 요청이 이미 도착한 연결도 요청 전으로 보인다. 끝점의 연결 수는 `정원 + 2 × max_pending`까지다(닫는 중인 연결의 몫). 그것도 넘으면 `ServerFull`로 거절하고 `handshake.dropped.full`로 센다. 승인을 기다리는 연결은 여기에 넣지 않는다. 정원과 승인 시한이 따로 묶고, 넣으면 새 연결을 많이 여는 것으로 남의 승인을 밀어낼 수 있다.
- 참가 전에는 제어 흐름 메시지 상한이 4 KiB, 수신 창이 8개다(3.6절의 256 KiB·256개는 참가한 연결의 값이다).
- `net.session.join.pending`(gauge)과 `pending_timeout`으로 센다.

## 5.2 검증

서버는 `JoinRequest`를 아래 순서로 본다. 하나라도 실패하면 `JoinRejected`를 보내고 그것이 도착한 뒤 닫는다(`CloseAfterMessages`).

1. **프로토콜 번호.** 정확히 같아야 한다. handshake에서 이미 봤다(3.3절). wire 형식(3–9장, 접속 메시지 포함)이 바뀌면 올린다(NWD100). **빌드 ID는 검증하지 않는다.** 로그와 캡처에 남길 뿐이다. 서버만 고친 빌드나 플랫폼별 빌드가 서로 붙을 수 있어야 하고, 붙어도 되는지는 아래 두 해시가 정한다.
2. **schema 묶음 해시.** 모든 복제 schema와 RPC 서명의 해시(6.2절)를 안정 타입 ID 순으로 모아 BLAKE3로 묶은 값이다(타입 이름을 바꿔도 값이 같다). 다르면 `SchemaMismatch`다. 개발 빌드는 클라이언트가 이어서 schema별 해시 목록을 보내고 서버가 다른 schema 이름을 돌려준다(어느 타입의 어느 필드가 다른지 양쪽 로그에 남는다). 배포 빌드는 이름을 보내지 않는다.
3. **콘텐츠 manifest 해시.** 쿠킹한 레벨과 prefab의 저장 내용의 해시다(6.69절). 쿠킹 대상(클라이언트·서버)이 달라도 같다. 다르거나 어느 쪽이든 값이 없으면 `ContentMismatch`. 개발 빌드는 서버가 `net.dev.skip_content_check 1`로 건너뛸 수 있다(쿠킹하지 않은 콘텐츠로 시험할 때).
4. **정원.** 접속 수가 정원(`net.session.max_players`)에 닿았으면 `ServerFull`이다. 외부 호출이 드는 다음 단계보다 먼저 본다. 승인을 기다리는 연결도 센다(여럿이 함께 기다리다 정원을 넘지 않는다).
5. **승인 토큰.** `NetAuthProvider`가 검증한다(5.4절).
6. **게임 규칙 승인.** GameDirector의 `ApproveJoin`(5.3절).

두 해시를 만드는 법과 schema별 해시 목록은 6.69절이다. 승인과 접속 전체에 걸린 시간(`net.session.join.auth_ms`·`time_ms`)과 사유별 거절 수를 센다.

## 5.3 게임 프레임워크 연결

[엔진 런타임](../EngineRuntime/19-GameDirector.ko.md) 19–21장의 Login 흐름에 네트워크 입구를 더한다(11.5절 개정 요청).

| 시점 | 호출 | UE 대응 |
| --- | --- | --- |
| `JoinRequest` 검증 6단계 | `GameDirector::ApproveJoin(const PlayerJoinInfo&, StringBuilderBase& reason) → Result<void>` — 인원·비밀번호·차단 목록. 실패 문구가 `JoinRejected`에 실린다 | `PreLogin` |
| `WorldReady` 받음 | `GameDirector::Login(플레이어 handle) → Result<ObjectHandle>` — PlayerController 생성. 지금의 `Login`과 같은 함수이고 플레이어가 `NetPlayer`일 뿐이다 | `Login` |
| 그 직후 | `PostLogin(PlayerController&)` → `HandleStartingNewPlayer` → `RestartPlayer` | `PostLogin` |
| 연결 종료 | PlayerController 파괴 → `Logout(Controller&)`. 재접속 대기면 5.7절 | `Logout` |

- `NetPlayer`는 연결에 붙은 플레이어다(UE의 원격 `UPlayer`인 `UNetConnection` 역할). `LocalPlayer`와 공통 기반 `Player`를 갖는다. 서버 World에는 `LocalPlayer`가 없다. `Player` 기반 클래스와 `PlayerJoinInfo`는 Gameplay 모듈에 있고 `NetPlayer`는 `NetGame`에서 `Player`를 파생한다(`NetGame`이 Gameplay에 의존하므로 GameDirector는 `NetGame`의 타입을 쓸 수 없다 — 엔진 런타임 44장). 재접속(5.7절)에서는 같은 `NetPlayer`가 새 연결로 옮겨 붙는다.
- 클라이언트 쪽 흐름: `JoinAccepted` → 월드 로드(`OpenWorld`, GameDirector는 만들지 않는다 — 클라이언트 World에는 Director가 없다) → `WorldReady` → 복제로 GameState·PlayerController·PlayerState·Pawn을 받는다(GameState의 `hasBegunPlay`가 World를 시작한다) → `PlayerStart`를 받고 기다릴 것이 끝나면 `LocalPlayer`와 PlayerController를 잇는다(6.66절).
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
4. 서버가 `OpenWorld`로 새 World를 연다. 연결과 `NetPlayer`는 유지된다. 복제 객체 등록부와 토큰 표를 비운다. slot의 generation은 0으로 되돌리지 않고 이어 간다(6.1절).
5. 클라이언트는 `TravelBegin`을 받으면 새 월드를 로드하고 `TravelReady`를 보낸다. 서버는 그 연결에 대해 5.3절의 Login부터 다시 한다(이어받은 PlayerState를 붙인다).

- 연결마다의 복제 기록도 새로 시작한다. 건너뛴 frame과 메시지도 ACK되므로, 옛 기록을 이어 쓰면 서버만 확정된 것으로 안다. `NetServerReplication`과 `NetClientReplication`은 World마다 하나이고 월드 번호는 만들 때 정해져 바뀌지 않는다. 그래서 옛 기록을 이어 쓰는 길이 없다. 새것에 연결을 더할 때(`AddConnection`) 그 연결이 다음에 쓸 패킷 번호를 주고, 그보다 앞선 패킷의 결말은 버린다. 전환과 엇갈린 `WorldReady`·`TravelReady`는 위반으로 치지 않고 버린다.
- 전환 중 timeout은 로드 timeout(3.9절)을 쓴다.
- tick 번호는 전환해도 이어진다.
- UE의 seamless travel처럼 중간 월드를 거치지 않는다. 연결을 유지한 채 월드만 바꾼다.
- 엔진 런타임 21.3절의 `OpenWorld` 정리는 PlayerController를 파괴하면서 `Logout`을 부른다. 월드 전환에서는 접속이 유지되므로 `Logout`이 아니라 이어받기 hook(`OnTravelDetach`)을 부르도록 개정을 요청한다(11.5절).

## 5.6 초기 동기화

- 범위에 처음 드는 연결은 받을 것이 많다. 예산 안에서 우선순위대로 여러 tick에 걸쳐 보낸다(6.13절). 그동안 연결 상태는 "초기 동기화"다.
- 서버는 그 연결의 `LevelReport` 가운데 `ready`가 처음 참인 것(PlayerController를 받은 클라이언트가 공간 셀까지 올렸다는 보고 — 6.51절)을 처리하고 그 레벨의 번호를 모두 보낸 뒤, 그때의 범위를 그 연결의 **초기 집합**으로 찍어 둔다(6.68절). `WorldReady` 시점에는 공간 셀의 레벨 배치 객체가 아직 범위에 없다. 초기 집합의 객체가 모두 확정됐거나 그 사이에 범위를 벗어났을 때 `PlayerStart`를 보낸다. 그 뒤에 범위에 든 객체는 기다리지 않는다(객체가 계속 생기는 전투 중에 들어와도 조건이 끝난다). 클라이언트는 `PlayerStart`를 받고 플레이어를 이은 뒤(`Started` — 6.66절) 로딩 화면을 내린다.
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
| 12 | `ProtocolViolation` | 형식 위반 누적, 받을 수 없는 신뢰 메시지(2.8절) |
| 13 | `Flood` | 수신 한도 초과 지속(3.12절) |
| 14 | `ReliableOverflow` | 신뢰 대기열 넘침(3.6절) |
| 15 | `RpcValidationFailed`·16 `RpcFlood` | RPC 검증 실패·빈도 한도(8.5절) |
| 17 | `ServerShutdown` | 서버 종료 |
| 18 | `Travel` | 월드 전환 실패 |
| 19 | `PathLost` | 경로 실패 뒤 대체 경로 없음(4.6절) |
| 20 | `Superseded` | 같은 계정의 새 연결이 대체 |
| 21 | `InternalError` | 서버 쪽 오류 |
| 22 | `JoinTimeout` | 참가 요청이 시한 안에 오지 않음, 또는 요청을 기다리는 연결이 많아 밀려남 |
| 23 | `StartTimeout` | 클라이언트가 `PlayerStart`를 받고도 시한(`net.client.start_timeout_ms`) 안에 플레이어를 시작하지 못했거나, 서버의 시한(`net.session.start_timeout_ms`) 안에 레벨을 알리고 처음 상태를 다 받지 못함(6.66·6.68절) |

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
  - **직접 주소.** `net.open <주소>[:port]` 콘솔 명령과 `net.connect` 설정(명령줄에서는 `--set=net.connect=<주소>`). 개발용(3.3절의 키 신뢰 주의).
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

- 서버는 **기록 연결**을 만들 수 있다: 소켓 대신 파일 sink에 붙은 `NetConnection`이다. 복제 파이프라인에서는 다른 연결과 같고, 필터는 "전부"(또는 `NetHost::AddView`로 정한 시점 하나를 따라가는 관심 격자 — 7.16절)이며, 손실이 없으므로 모든 송신이 즉시 확정된다. 대역 예산은 따로 준다(`net.record.rate`).
- 기록 파일은 tick별 평문 패킷의 나열에 주기적인 keyframe(그 시점의 전체 상태 — 임의 지점 탐색용)을 더한 것이다. 재생은 클라이언트 `NetHost`가 소켓 대신 파일 source에서 패킷을 읽는 것이다. 클라이언트 수신 경로가 그대로 돈다.
- 기록 전용 복제 경로와 조건(UE의 replay 조건 5개, demo 드라이버)은 없다. 기록에만 보내거나 빼야 하는 필드는 복제 그룹(6.10절)으로 다룬다.
- 클라이언트 쪽 기록(자기가 받은 패킷을 저장)은 패킷 캡처(10.10절)가 한다. 캡처를 재생 source로 쓸 수 있게 형식을 같게 둔다.
- 구현 단계는 NW16이다. 기록 파일 형식 상세는 그 단계에서 이 절을 늘린다.

## 5.11 엔진 연결(NW4c2·c3)

`NetGame` 모듈이 `NetSession`을 게임에 잇는다. 엔진 쪽 자리(엔진 단계, GameInstance Subsystem hook, `Player`, 로그인)는 [엔진 런타임 44.12절](../EngineRuntime/44-NetworkWorld.ko.md)이 만든다(NW4c1).

### 5.11.1 타입과 소유

| 타입 | 내용 |
| --- | --- |
| `NetInstanceSubsystem` | GameInstance Subsystem. `NetHost` 하나를 소유하고 hook을 넘긴다. 모듈이 Subsystem 목록에 올리므로 `NetGame`을 링크하고 `moduleSubsystems`를 켠 게임은 따로 넣을 것이 없다 |
| `NetHost` | 게임이 쓰는 창이다: 설정(`TryConfigure`), 접속(`TryConnect`·`Disconnect`), 상태(`State`·`LastEnd`), 추방(`TryKick`), 접속자(`PlayerCount`·`PlayerAt`). 서버 세션과 클라이언트 세션을 하나씩 가질 수 있지만 둘을 함께 쓰지 않는다 |
| `NetPlayer` | 접속한 사람(`Player` 파생, 엔진 Registry 객체). 연결 번호를 안다. `NetHost`가 `RootRef`로 소유한다 |
| `NetHostHandler` | 게임이 구현하는 알림(선택): `OnHostStateChanged`, `DescribeServer`(5.9절의 이름과 속성) |

- `NetHost`는 `GameInstance&`를 남기지 않는다. hook이 준 참조를 쓰고, World 엔진 단계 안에서는 handle로 엔진 Registry에서 빌린다.
- `NetHostDesc`(설정)는 `GameInstance::OnPostInit`에서 `TryConfigure`로 준다. 비워 둔 칸은 기본값으로 돈다: 서버 키는 시작할 때마다 새로 만들고, port는 `net.server.port`, 승인은 `NetAuthNone`, 해시는 0이다(해시는 NW6에서 `NetGame`이 스스로 채운다). 세션이 있는 동안에는 `Busy`다.
- `NetAuthNone`으로 여는 서버는 `net.server.allow_unverified_players`가 참이어야 한다(개발 빌드 기본 1, 배포 빌드 기본 0). 아니면 Error를 남기고 `PermissionDenied`로 시작하지 않는다.

### 5.11.2 서버

- **듣기 시작.** `NetMode::DedicatedServer` 인스턴스가 첫 게임 World를 열 때(`OnWorldOpening`)다. port를 쓸 수 없거나 설정이 틀리면 `NetworkAttach` 단계 실패라 서버가 시작하지 않는다. 빈 port를 찾아 옮기지 않는다(운영 도구가 아는 port와 달라진다).
- 월드 이름과 옵션은 `MapDesc`의 것을 그대로 알린다. 옵션은 접속자 모두가 보므로 비밀을 넣지 않는다.
- 세션 tick rate는 World의 고정 스텝에서 얻는다(`1 / fixedStepSeconds`). 정수가 아니거나 범위(10–240)를 벗어나면 `InvalidArgument`다. CVar를 다시 읽지 않는다(2.5절 — 루프가 이미 맞춘 값이다).
- **tick 번호**는 `앞 World들의 스텝 합 + 이 World의 고정 스텝 수`다. pause 중에는 오르지 않는다. wire 범위의 끝을 보는 검사(2.5절)는 tick을 wire에 싣기 시작하는 NW6에서 넣는다.
- `NetReceive`에서 `Receive`, `NetSend`에서 `Send`를 부른다. 붙은 World가 없으면(열기에 실패한 뒤) `OnInstanceTick`이 부른다. 그때 온 접속은 월드가 없다는 문구와 함께 거절한다.
- `ApproveJoin`은 `PlayerJoinInfo`를 만들어 `GameDirector::ApproveJoin`에 묻는다. 접속 옵션은 `?key=value`로 이어 붙인다. 열쇠에 `?`나 `=`, 값에 `?`가 있으면 다른 옵션을 끼워 넣을 수 있으므로 거절한다.
- **`WorldReady`를 받으면** `NetPlayer`를 만들어 `GameInstance::LoginPlayer`로 로그인시키고 바로 `TryStartPlayer`를 부른다(보낼 초기 상태가 NW6에서 생긴다). 어느 것이든 실패하면 `InternalError`로 닫는다. 로그인 hook이 그 사람을 내보냈으면 게임의 결정이므로 `Kicked`다.
- **나갔을 때.** `OnPlayerLeft`는 `Send` 중에도 오는데 `NetSend` 단계에서는 게임 객체를 파괴할 수 없다. 그래서 표시만 하고, 로그아웃과 `NetPlayer` 놓기는 이번 `Receive`의 끝이나 다음 `Receive`의 앞에서 한다.
- **월드를 바꾸면**(`TravelTo`는 NW16) 접속자를 `Travel`로 닫는다. 엔진이 끝나는 중이면 `ServerShutdown`이다. 닫기 알림은 그 자리에서 세 번 보낸다. 새 월드는 `TrySetWorld`로 알리고 실패하면 월드 열기가 실패한다.
- 소켓을 더 쓸 수 없으면(`IoError`) Error를 남기고 엔진 종료를 요청한다. 아무도 들어올 수 없는 서버를 살려 두지 않는다.

### 5.11.3 클라이언트

`NetHost::TryConnect(NetConnectDesc)`가 시작한다. 주소 글이나 `NetAddress`, 이름, 옵션, 승인 토큰이나 비밀번호, 서버 공개키(있으면)를 준다. 상태는 아래 순서다.

| 상태 | 하는 일 |
| --- | --- |
| `Preparing` | 이름 풀기 → 공개키 묻기 → 비밀번호 키 만들기. 필요한 것만 한다 |
| `Connecting`·`Joining` | handshake, 접속 요청. 메뉴 World는 그대로 돈다 |
| `Loading` | 서버가 알린 월드를 연다 |
| `Syncing`·`Playing` | `PlayerStart` 전과 뒤 |
| `Started` | 플레이어와 받은 PlayerController를 이었다. 로딩 화면을 내릴 때다(6.66절) |
| `Closing` | 닫기 알림을 보내는 중 |

- 이름 풀기와 비밀번호 키 만들기는 막히는 일이라 접속마다 스레드 하나에서 한다. 취소하면 기다리지 않고 떼어 두었다가 끝난 뒤 정리한다. 떼어 둔 것이 넷이면 새 접속은 `Busy`다. 엔진이 끝날 때는 모두 기다린다.
- 이름이 푼 주소는 넷까지 쓴다. 공개키를 모르면 모두에게 묻고 먼저 답한 곳으로 간다. 알면 앞의 것부터 붙어 보고 handshake가 시한을 넘기면 다음으로 간다.
- 공개키를 모르면 `net.dev.trust_any_key`가 참일 때만 상태 질의로 받는다(개발 빌드 기본 1, 배포 빌드 기본 0). 아니면 `PermissionDenied`다.
- **월드 열기.** 승인은 `Receive`의 콜백으로 온다. 그 안에서는 표시만 하고 `OnInstanceTick`에서 `Receive`가 끝난 뒤 연다: `FindMap`(모르는 이름이면 실패 — 서버가 준 글을 파일 경로로 쓰지 않는다. 게임 World가 아니어도 실패) → `SetNetMode(Client)` → `OpenWorld` → `TryReportWorldReady`. 실패하면 `InternalError`로 닫고, World가 없으면 바로 `Standalone`으로 돌린다(닫는 동안 게임이 여는 World가 서버를 기다리지 않게). 게임이 미뤄 둔 `OpenWorld`가 있으면 세션 World가 이기고 Warning을 남긴다.
- 이때 World의 `fixedStepSeconds`를 서버 tick rate로 정한다. 다른 정책 값은 게임 설정 그대로다.
- 메뉴 World에는 붙지 않는다. 송수신은 세션 World가 있으면 엔진 단계, 없으면 `OnInstanceTick`이 한다.
- World는 받은 GameState의 `hasBegunPlay`가 시작하고, 플레이어는 `PlayerStart`가 시작한다(6.66절). World의 시작이 실패하면 `InternalError`로 닫는다.
- **끝나면** 까닭을 `LastEnd()`에 복사하고 `Standalone`으로 돌아간다. 세션 World를 열었으면 기본 맵을 연다(UE와 같다). 메뉴에서 끝났으면 그 World를 그대로 둔다. `OnHostStateChanged(Offline)`은 그 뒤에 부른다. 알림 안에서 `TryConnect`를 다시 불러도 된다. 한 frame 안에 끝난 접속도 알린다. `TryConnect`가 그 자리에서 아는 실패(글, 포트, 소켓)는 알림이 아니라 반환값으로 준다.
- 세션 중에 게임이 `OpenWorld`를 부르면 떠나는 것으로 본다: 옛 World를 닫을 때 `Quit`로 끊고 새 World는 `Standalone`으로 연다.
- 클라이언트의 tick 번호는 NW11의 시계가 생길 때까지 frame 수다(진단 표시에만 쓰인다).

### 5.11.4 설정 문맥과 진단

- `ConfigContext::SetNetworkRole`은 서버가 듣기 시작할 때 `Server`, 클라이언트가 세션 World를 열 때 `Client`, 끝나면 `Standalone`이다. 설정 문맥이 없는 엔진(시험)에서는 건너뛴다.
- `NetHost`가 `NetDiagnostics`를 가진다. 끝점 이름은 `server`와 `client`다. 명령은 Subsystem 초기화 때 묶는다. 한 설정 문맥에 GameInstance가 둘이면 나중에 만든 쪽이 명령을 받는다(인스턴스 여럿은 NW14).

### 5.11.5 명령과 CVar(NW4c3)

| 이름 | 내용 |
| --- | --- |
| `net.open <주소>` | 접속한다. 이름은 `net.player.name`이다. 접속 중이면 먼저 나가라고 답한다 |
| `net.disconnect` | 나간다 |
| `net.status` | 형태, 상태, 월드, tick rate와 실제 속도, 접속자, 들어오고 나가는 kbps |
| `net.kick <연결> [문구]` | 추방한다(서버). `NetHost::TryKick`과 같다 |
| `net.connect` | 비어 있지 않으면 기본 맵을 연 뒤 한 번 접속한다. 콘솔에서는 바꿀 수 없다. 설정이라 실행 파일마다 인자를 읽을 필요가 없다(`--set=net.connect=127.0.0.1`) |
| `net.server.port` | 듣는 port(기본 7777, 0이면 OS가 고른다) |
| `net.player.name` | `net.open`과 `net.connect`가 쓰는 이름(기본 `Player`) |
| `net.server.name` | 상태 질의에 답하는 이름. `NetHostDesc::serverName`이 비었을 때 쓴다 |
| `net.server.allow_unverified_players`·`net.dev.trust_any_key` | 위 규칙. 둘 다 콘솔에서는 바꿀 수 없다(명령줄과 설정 파일) |
| `net.dev.skip_content_check` | 콘텐츠가 다르거나 쿠킹하지 않은 상대도 받는다(서버, 기본 0). 그 뒤에 연 서버부터다. 배포 빌드에는 없다(6.69절) |
| `net.overlay` | 화면 표시 단계(10.7절). c3에서는 값만 두고 그리기는 UI가 붙인다 |

`net.tick.*` 통계(10.3절)는 전용 서버 루프의 `ServerLoopStats`에서 채운다. `DedicatedServer`가 `NetGame`을 링크하고, 엔진을 시작한 뒤 `NetHost::SetTickStatsSource`로 읽는 함수를 준다(`NetGame`은 클라이언트도 링크하므로 `ServerOnly`인 `DedicatedServer`에 의존할 수 없다). `NetHost`는 tick마다 그 값을 끝점의 호스트 통계에 더한다. 그래서 전용 서버 실행 파일은 따로 링크하지 않아도 접속을 받는다. `net.server.port`와 두 허용 설정은 c2의 동작에 필요하므로 c2에서 만든다.

### 5.11.6 시험

엔진 하나와 엔진 없는 상대 세션을 메모리 망으로 잇는다(엔진 둘은 NW14).

- 서버: 접속 → 로그인 → `PlayerStart`, 이름·계정·옵션 전달, 게임 규칙 거절과 문구, 옵션 끼워 넣기 거절, 나감(정상·시한)과 로그아웃·비활성 PlayerState, 로그인 실패, 월드 바꾸기(`Travel`과 새 월드 번호), 엔진 종료(`ServerShutdown`), port 충돌, 확인하지 않는 승인 금지, pause 중 송수신과 tick 멈춤.
- 클라이언트: 접속 → 월드 열기 → `WorldReady` → 시작, 고정 스텝, 모르는 월드, 거절과 메뉴 World 유지, 끊김 뒤 기본 맵, 나가기, 세션 중 `OpenWorld`, 키 묻기와 금지, 준비 중 취소, 알림 안의 재접속.
