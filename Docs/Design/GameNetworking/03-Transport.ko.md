# 3. 전송

[표지](README.ko.md)

## 3.1 소켓

```cpp
namespace rocks::net {   // NetSocket/NetSocket.h
struct NetReceiveSlot { Span<uint8> buffer; NetAddress address; uint32 byteCount; uint64 receiveTimeNs; };
struct NetReceived { uint32 count; bool isDrained; };   // isDrained: 소켓이 비었다고 답했다. count가 0이어도 거짓일 수 있다
struct NetSendDatagram { NetAddress address; Span<const uint8> bytes; };
enum class NetWaitOutcome : uint8 { Readable, TimedOut, Woken };

class NetSocket {        // UDP 소켓 하나. move-only
public:
    static Result<NetSocket> TryOpen(const NetSocketDesc& desc) noexcept;   // bind 주소, 버퍼 크기, backend
    Result<NetReceived> TryReceive(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept;
    Result<uint32> TrySend(Span<const NetSendDatagram> datagrams, NetStatBlock& stats) noexcept;  // 처리한 개수
    Result<NetWaitOutcome> TryWaitReadable(uint32 timeoutMs) noexcept;      // 수신 lane의 대기
    void Wake() noexcept;                                                   // 다른 스레드에서 대기를 깨운다(lane 종료)
    Result<void> TryRebind() noexcept;                                      // 새 port로 다시 연다(주소 이동 시험)
    NetAddress LocalAddress() const noexcept;
    NetConditionSimulator* Simulator() noexcept;                            // 10.9절. 빠진 빌드에서는 null
};
}
```

- 통계 블록은 호출마다 받는다. 수신 lane과 게임 스레드가 같은 소켓을 쓰므로 소켓이 블록 하나를 갖고 있으면 쓰는 스레드가 둘이 된다(10.2절).
- 소켓이 오류로 닫히면 그 끝점의 `Receive`·`Send`가 `IoError`를 돌려준다. `TryRebind`가 성공하면 오류가 지워지고 연결은 이어진다(주소 이동과 같은 길). 서버는 소켓을 잃으면 끝낸다.
- `TrySend`가 돌려주는 것은 **처리한** 개수다. 송신 버퍼가 차면 거기서 멈추고(`socket.send_blocked`) 호출자가 나머지를 다음에 다시 넘긴다. 한 datagram만의 실패(닿을 수 없는 주소, 너무 큰 길이)는 그 하나를 세고(`socket.send_failed`) 넘어간다. 한 목적지의 오류가 같은 묶음의 다른 연결을 막지 않게 하기 위해서다.
- 받는 buffer보다 긴 datagram은 버리고 센다(`socket.recv_truncated`). 그 자리를 메우느라 slot끼리 buffer가 바뀔 수 있다.
- 받는 스레드 하나와 보내는 스레드 하나가 동시에 쓴다. `TimedOut`은 제한 시간보다 이를 수 있다(가상 시각이 바뀜). `Readable`은 시뮬레이터가 내보낼 때가 된 것도 뜻한다.
- LAN 찾기(5.9절)를 위해 `allowBroadcast`(broadcast 주소로 보내기)와 `multicastGroup`(여는 때 켜져 있는 망마다 IPv6 그룹에 든다)이 있다. 이 기계의 망 목록은 `TryListNetInterfaces`(`NetInterfaces.h`)가 준다.
- `bindAddress`를 주면 그 주소 체계만 쓰는 소켓이다. `reusePort`는 Linux·Android만 된다(그 밖은 `Unsupported`).

- `NetAddress`는 IPv4·IPv6 주소(link-local은 scope 번호 포함)와 port, 메모리 소켓의 번호, 또는 플랫폼 provider의 peer 식별자(불투명 32 byte 이하)다. 종류 tag로 가른다. IPv4-mapped IPv6 주소는 만들 때 IPv4로 바꾼다. 주소 문자열의 해석은 `Core/Text/IpAddressText.h`(URI와 같이 쓴다)다. 같은 상대가 두 값으로 보이지 않게 하기 위해서다.
- 소켓은 IPv6 dual-stack 하나를 연다(IPv4는 mapped 주소). IPv6이 꺼진 환경에서는 IPv4 소켓을 연다. 호스트 이름은 OS resolver로 푼다(`TryResolveNetHost` — 막히는 호출이라 I/O task에서 부른다. NAT64 망에서 합성 주소를 받기 위해 IPv4 literal을 직접 쓰지 않는다).
- backend:

| backend | 수신 | 송신 | 비고 |
| --- | --- | --- | --- |
| Win64 | non-blocking `WSARecvFrom` 반복 | `WSASendTo` 반복 | `SIO_UDP_CONNRESET`을 꺼서 ICMP port unreachable이 수신 오류로 돌아오지 않게 한다. Registered I/O는 NW9g 측정에서 수신·송신이 병목일 때만 더한다 |
| Posix | `recvmsg` 반복. Linux는 `recvmmsg` | `sendmsg` 반복. Linux는 `sendmmsg` | Linux `UDP_SEGMENT`(GSO)와 `SO_REUSEPORT`는 BS6 뒤의 측정으로 정한다(7.60절) |
| 메모리 | 프로세스 안 queue | 같은 queue | 시험, 프로세스 안 연결, `NetBot`의 한 프로세스 부하. 시간은 호출자가 넣는다(3.11절) |

- 소켓 옵션: 수신·송신 버퍼(서버 기본 4 MiB, 클라이언트 512 KiB — `net.socket.recv_buffer`·`net.socket.send_buffer`), IP 조각 금지(DF), 수신 시각은 수신 lane이 monotonic clock으로 찍는다.
- 조건 시뮬레이터(10.9절)는 backend와 `NetSocket` 사이에 끼는 층이다. 모든 backend에서 같게 동작한다.
- 통계: `net.socket.*`(10.3절). 송신 버퍼가 차서 밀린 횟수와 수신 버퍼 넘침은 항상 센다. 넘침은 Linux·Android(`SO_RXQ_OVFL`)와 메모리 소켓에서만 알 수 있다. Windows와 Apple은 소켓별 값을 주지 않는다.

## 3.2 datagram 형식

첫 byte가 종류다. 1–4는 [보안 채널](../SecureChannel.ko.md) 4.1절이 정한 것이고 나머지를 이 문서가 더한다(11.5절 개정 요청).

| 종류 | 이름 | 방향 | 형식 |
| --- | --- | --- | --- |
| 1 | Hello | 클라 → 서버 | 보안 채널 4.1절. 길이는 1,200 byte 고정 |
| 2 | Welcome | 서버 → 클라 | 보안 채널 4.1절 |
| 3 | CookieReply | 서버 → 클라 | `3 ‖ cookie(16) ‖ Hello의 e 앞 8 byte` — 부하 때 쿠키를 요구한다 |
| 4 | Transport | 양쪽 | `4 ‖ receiverIndex(LE32) ‖ counter(LE64) ‖ 봉인(AD = 앞 13 byte)` |
| 5 | Reject | 서버 → 클라 | `5 ‖ 사유(1) ‖ 서버 version(LE32) ‖ Hello의 e 앞 8 byte` — version·키 불일치의 평문 거절. 클라이언트는 표시용으로만 쓰고 재시도 정책을 바꾸는 데만 쓴다(인증되지 않은 정보) |
| 16–31 | 쓰지 않음 | | |
| 32–33 | 서버 상태 질의·응답 | 5.9절 | |

- **datagram 상한은 1,200 byte**(UDP payload)다. IPv6 최소 MTU 1,280에서 IP·UDP 헤더를 빼고 남는 값 안이고, 터널을 지나도 조각나지 않는 경험적 안전값이다. Transport의 평문 본문 상한은 1,200 − 13(헤더) − 16(tag) = **1,171 byte**다.
- **Hello는 1,200 byte로 채운다**(보안 채널 4.1절). 서버는 길이가 다르면 버린다. Welcome은 늘 Hello보다 작으므로 증폭 방지는 그대로다.
- 경로 MTU 탐색은 하지 않는다. 필요가 측정으로 확인되면 더한다(더 큰 datagram을 padding probe로 확인하는 방식).
- 모르는 종류, 길이가 맞지 않는 datagram, 모르는 `receiverIndex`는 응답 없이 버리고 센다.

## 3.3 연결 수립

모든 연결은 암호화한다. 평문 모드는 없다. 메모리 소켓(3.11절)도 같다.

1. 클라이언트는 서버 주소와 서버 공개키(`ChannelPublicKey` — 세션 정보로 받거나 개발용 고정 키)를 갖고 Hello를 보낸다. 응답이 없으면 250 ms부터 두 배씩 늘려 다시 보내고(같은 e) 5 s 뒤 실패한다.
2. 서버(게임 스레드의 `NetReceive`)는 형식과 `serverKeyId`를 본다. 부하 상태(half-open 수나 초당 Hello 수가 `net.handshake.cookie_threshold`를 넘음 — 3.12절)면 쿠키를 요구하고(없으면 CookieReply), 쿠키로 확인된 주소에 prefix별 token bucket을 건다(보안 채널 4.2절). 부하 상태가 아닐 때의 한도는 전역 handshake 예산뿐이다. 확인되지 않은 출발 주소로 prefix bucket을 깎으면 위조 주소로 남의 접속을 막을 수 있기 때문이다. 통과하면 그 자리에서 DH를 한다. 접속이 몰릴 때의 비용이 크면 Task로 넘긴다(7.40절).
3. 서버는 half-open 레코드를 만들고 Welcome을 보낸다. 같은 e의 Hello가 **같은 주소에서** 다시 오면 저장한 Welcome을 그대로 다시 보낸다. 다른 주소에서 오면 답하지 않고 센다(`handshake.dropped.address`). 그래서 Welcome을 읽은 쪽은 레코드의 주소에서 받은 것이다. 접속하는 5초 사이에 주소가 바뀐 클라이언트는 다시 접속해야 한다.
4. 클라이언트는 Welcome을 읽어 세션을 만들고 첫 Transport 패킷을 보낸다. 첫 패킷 본문에는 자기 `receiverIndex`를 실은 `Open` frame과 접속 요청(5.1절)이 든다.
5. 서버는 첫 유효 Transport 패킷을 받으면 half-open을 연결로 올린다. **연결의 주소는 그 패킷의 출발 주소가 아니라 레코드의 주소다.** 출발 주소는 누구나 꾸밀 수 있다. 둘이 다르면 새 주소는 경로 확인(3.10절)을 거친 뒤에 쓴다. 정원이 차서 보내는 `Close`도 레코드의 주소로 간다. 그 전에는 Hello 하나에 Welcome 한 번 말고 아무것도 보내지 않는다(증폭 방지).

- **끝점.** `NetEndpoint`가 소켓 하나, 연결 테이블(`receiverIndex` → 연결), handshake 상태를 갖는다. `NetHost`(NW4)·`NetMatch`가 이것을 소유한다. 연결 상태는 `Connecting`(클라이언트만) → `Open` → `Closing`(`Close` 보내는 중) → `Closed`다. 서버의 half-open은 연결이 아니라 handshake 테이블의 항목이고, 연결로 오른 뒤에도 handshake 시한까지 남는다(늦게 온 같은 e의 Hello에 DH를 다시 하지 않는다).
- Reject의 사유는 1 version 불일치, 2 모르는 서버 키다. 클라이언트는 Reject를 받아도 재시도를 멈추지 않고 시한이 끝났을 때의 진단에만 쓴다(위조한 Reject로 접속을 끊지 못한다).
- 쿠키는 `HMAC-SHA-256(비밀, 주소 ‖ e)`의 앞 16 byte다. 시간 창은 비밀의 교체(2분, 직전 비밀까지 받음)가 대신한다.
- `receiverIndex`는 받는 쪽이 고른 0이 아닌 32 bit 난수 번호다(연결 조회 키). 상대는 그 번호를 헤더에 싣는다. 주소가 아니라 번호로 연결을 찾으므로 주소 이동(3.10절)과 경로 전환(4.6절)이 연결을 유지한다.
- 재키잉은 없다. counter가 2^63에 닿으면 연결을 닫는다(실제로는 닿지 않는다). 열기(인증) 실패는 버리고 셀 뿐 연결을 닫는 조건으로 쓰지 않는다(위조 패킷으로 남의 연결을 끊지 못하게 — 3.12절).
- 서버 키: 전용 서버는 시작할 때 `ChannelServerKey`를 만들거나 받는다. 공개키는 세션 정보(5.9절)로 클라이언트에 전달된다. 주소만 치고 들어가는 개발 접속(`net.open <주소>`)은 `net.dev.trust_any_key 1`일 때 Hello 앞에 상태 질의(종류 32 — 5.9절)를 보내 응답에 든 공개키를 쓴다. 이 모드는 중간자에 열려 있으므로 배포 빌드 기본값은 0이다. `net.open`과 함께 NW4에서 만든다.

## 3.4 패킷 번호와 ACK

- **패킷 번호는 봉인 counter다.** 따로 번호를 싣지 않는다. 방향마다 0부터 1씩 늘고 재전송도 새 번호를 쓴다(같은 번호로 두 번 보내지 않는다).
- **받는 쪽은 번호가 늘어나는 순서로만 처리한다.** `NetReceive`가 수신 queue를 비울 때 그 frame에 쌓인 패킷을 번호 순으로 정렬해서 처리한다(같은 frame 안에서 순서가 바뀐 것은 손실이 아니다). 이전 frame까지 처리한 가장 큰 번호보다 작은 패킷은 복호에 성공해도 버리고 받지 않은 것으로 친다(`net.packet.late`). 상태 갱신을 옛 값으로 되돌리지 않기 위한 규칙이고, 신뢰 메시지는 재전송으로 메운다.
- UE는 다르다: `net.DoPacketOrderCorrection`(기본 1)이 순서가 어긋난 패킷을 cache(기본 32개)에 모았다가 순서대로 처리한다(`EN/Private/NetConnection.cpp:88–97, 3475–3486`). Rocks는 frame을 넘겨 기다리지 않는 쪽을 택했다(지연을 더하지 않는다). 대신 늦어서 버린 수를 상대에게 알려 손실 통계와 가른다(아래 `late`).
- ACK frame: `largest`(받은 가장 큰 번호의 하위 16 bit), `delayUs`(그 패킷을 받고 이 ACK를 쓰기까지의 시간), `mask`(그 앞 64개의 수신 여부. 손실이 길게 이어지면 64 bit 단위로 최대 4개까지 잇는다), `late`(지난 ACK 뒤에 늦게 와서 버린, ACK를 부르는 패킷 수, 4 bit 포화. ACK만 든 패킷은 상대가 손실로 세지 않으므로 알리면 진짜 손실이 가려진다).
  - `largest`의 복원: ACK를 받은 쪽(그 번호를 보낸 쪽)이 "내가 보낸 가장 큰 번호 이하이면서 하위 16 bit가 같은 가장 큰 값"으로 푼다. 미확정 패킷은 송신 기록 ring(1,024개)을 넘지 않으므로 답이 하나다.
  - ACK frame은 재전송되지 않는다. 그래서 직전 ACK와의 차이처럼 앞 ACK의 도착에 기대는 부호화를 쓰지 않는다(앞 ACK 하나가 빠지면 뒤의 모든 번호가 어긋난다).
  - 배치(종류 byte 뒤): `largest` 16 bit, `late` 4 bit, mask 묶음 수 − 1 2 bit, `delayUs` 가변 길이, mask 64 bit × 묶음 수, byte 정렬. 묶음 수는 상대가 받은 것을 아는 우리 ACK의 `largest` 뒤를 모두 덮을 만큼이다(최대 4). NW9f4부터 끝을 맞추며 언제나 남는 2 bit에 "멈춘 횟수"를 싣는다(7.54절).
- ACK는 보내는 패킷마다 싣는다. 보낼 것이 없어도 **ACK를 부르는 패킷**을 2개 받았거나 하나를 받고 25 ms가 지나면 ACK만 든 패킷을 보낸다. 다음 송신이 25 ms를 넘길 것 같으면(송신 간격의 평활값으로 본다) 지금 보낸다. 그러지 않으면 tick이 긴 쪽의 ACK가 tick 하나를 더 기다려 상대의 손실 시한을 넘긴다.
- `Ack`·`Close`·padding 말고 다른 frame이 하나라도 든 패킷이 ACK를 부르는 패킷이다. 이 구분이 없으면 ACK만 든 패킷끼리 끝없이 ACK를 주고받는다. ACK를 부르지 않는 패킷도 번호를 쓰고 상대의 mask에 들며 송신 기록 머리를 남기지만, 손실 시한이 지나면 손실로 세지 않고 지운다. RTT 표본은 새로 확정된 `largest`가 ACK를 부르는 패킷일 때만 뜬다(손실로 처리한 뒤에 확정된 것도 든다. 아래).
- 보낸 쪽은 패킷마다 **송신 기록**을 둔다: 번호, 보낸 시각, 크기, 실린 것의 목록(신뢰 메시지 조각, 객체 레코드의 (객체, from 순번, to 순번), 신뢰 RPC, 토큰 정의, 경로 probe). 패킷 머리는 연결별 ring(1,024개)에, 목록 항목은 연결별 pool(`net.packet.record_pool`, 기본 8,192개 × 12 byte)에 둔다. ring은 접속 때 한 번 잡고, pool은 2,048개와 한 tick 몫의 두 배 가운데 큰 것으로 시작해 4분의 1을 넘게 쓰면 위의 상한까지 두 배씩 는다(7.34절. 기본 설정에서 연결당 약 78 KiB로 시작해 144 KiB까지 — 11.4절 메모리 목표에 든다). 이 크기와 제어 흐름 창·수신 queue 크기, keep-alive 간격·timeout·ACK 지연·수신 한도·신뢰 대기 상한·이벤트 이력 크기는 끝점을 만들 때 주는 **연결 설정**의 값이다. 복제를 싣지 않는 끝점(매치메이킹)은 작은 값을 쓴다(13.4절의 표). ring이나 pool이 차면 그 tick의 그 연결에는 기록이 필요한 내용(신뢰 조각, 객체 레코드)을 더 쓰지 않는다(`net.packet.record_pool_full`).
- 확정: ACK mask에 든 번호의 기록은 "도착"으로 처리한다. 한 ACK frame이 확정하는 기록들은 번호 오름차순으로 처리한다(7.10절이 이 순서에 기댄다). 손실: 번호가 `largest`보다 3 이상 작은데 ACK되지 않았거나, 보낸 지 `max(1.25 × RTT, 지연 하한 20 ms) + 4 × RTT 편차 + 상대의 ACK 지연`이 지난 기록은 "손실"로 처리한다. (아래의 "확인에 걸린 시간"이 더 길면 그것을 따른다.) 두 사건은 기록의 항목마다 해당 계층에 통지된다(신뢰 메시지 3.6절, 복제 7.10절).
- 손실 시한의 "상대의 ACK 지연"은 약속한 상한(25 ms)과 최근 10–20 s에 상대가 알린 `delayUs`의 최댓값(125 ms까지) 가운데 큰 쪽이다. 상대는 자기 tick에만 보내므로 20 Hz 서버의 ACK는 50 ms까지 밀린다. 이것을 넣지 않으면 한가한 연결의 keep-alive가 거듭 손실로 보인다.
- **확인에 걸린 시간.** 지금 경로로 보낸, ACK를 부르는 패킷이 처음 확인되면(손실로 처리한 뒤여도) `받은 시각 − 보낸 시각`을 최근 10–20 s의 최댓값으로 기억하고(평활 RTT + 1 s까지), 손실 시한은 그 1.25배보다 짧지 않다. 표본만으로는 모자란다. 소켓은 도착한 때가 아니라 읽은 때를 알리므로, 받는 쪽의 frame이 100 ms면 앞의 패킷은 100 ms를 기다리는데 표본은 거의 기다리지 않은 마지막 패킷(`largest`)에서만 나온다. 과부하이거나 10 fps 아래인 상대와의 연결에서 도착한 패킷의 3분의 1 이상을 계속 손실로 보게 된다. 늦은 것만 기억하면 잊을 때마다 몇 개를 다시 손실로 보므로 제때 온 것도 기억한다. 번호가 3 넘게 앞선 ACK로 손실을 아는 길은 그대로이므로 시한이 길어져도 이어 보내는 연결의 재전송은 늦지 않는다. 자기 프로세스가 멈춘 시간은 넣지 않고, 상대가 멈춘 시간은 넣는다(7.54절).
- 기록의 자리를 뒤의 패킷이 다시 쓴 뒤에 온 ACK는 보낸 때를 모른다. 왕복 시간이 기록 ring이 덮는 시간보다 길다는 뜻이므로, 그때마다 시한을 두 배로 늘린다(10 s까지). 시한이 ring보다 길어지면 ring이 차서 송신이 쉬고, 다음 ACK는 표본이 된다.
- 연결을 닫으며 놓는 기록은 항목에 손실로 통지하되 손실 통계에는 넣지 않는다.
- 손실로 처리한 기록은 결말을 바꾸지 않는다. 내용은 이미 다시 보냈고 받는 쪽은 중복을 거른다(3.6·7.11절). 그 뒤에 온 그 번호의 ACK는 도착으로 치지 않고(`net.packet.ack_unknown`, 손실률에서는 뺀다. 손실로 세지 않은 ACK만 든 패킷은 여기서도 세지 않는다. 주소를 옮기기 전에 보낸 것은 손실률에 없으므로 빼지 않는다) **RTT 표본으로는 쓴다**. 번호를 다시 쓰지 않으므로 모호하지 않다(RFC 9002 5.1절과 같다). 표본에서 빼면 지연이 손실 시한보다 길어진 순간부터 모든 ACK가 늦은 것이 되어, 시한이 영영 늘지 않고 신뢰 내용이 하나도 확정되지 않는다. 수신 lane이 직접 보낸 keep-alive(3.9절)는 기록이 없으므로 그 번호의 ACK도 같은 길로 무시된다.
- RTT: ACK의 `largest`가 새로 확정될 때 `받은 시각 − 보낸 시각 − delayUs`를 표본으로 삼아 평활 RTT와 편차를 갱신한다(RFC 6298의 계수). 최솟값(최근 10 s)도 함께 둔다. 어느 쪽이든 멈춘 시간이 섞인 표본은 버리고, 시간으로 정하는 손실은 다 읽은 때까지만 본다(7.54절).
- 통계: 연결마다 RTT·편차·최솟값, 손실률(1 s·10 s 창), 늦게 온 패킷, 중복, ACK 지연을 항상 센다. 손실률에서는 상대가 `late`로 알린 수를 뺀다(순서 바뀜은 혼잡 신호가 아니다. 3.8절의 조절이 이 값을 쓴다).

## 3.5 frame

Transport 패킷의 평문 본문은 frame의 나열이다. frame은 byte 경계에서 시작하고 `종류(1 byte)`로 시작한다. 본문 끝까지 0이면 padding이다.

| 종류 | frame | 내용 | 손실 때 |
| --- | --- | --- | --- |
| 1 | `Ack` | 3.4절 | 다음 ACK가 덮는다 |
| 2 | `Open` | 보내는 쪽의 `receiverIndex`, 프로토콜 번호. 연결 확정까지 매 패킷에 싣는다 | 다시 실린다 |
| 3 | `Close` | 사유 코드(5.8절), 짧은 문구. 3번 보내고 닫는다 | 받는 쪽은 timeout으로 닫힌다 |
| 4 | `Ping`·5 `Pong` | 경로 확인용 8 byte 난수(3.10절). 난수 0인 `Ping`은 keep-alive이고 `Pong`을 받지 않는다(ACK로 충분하다) | 다시 보낸다 |
| 6 | `Message` | 제어 흐름 메시지 조각(3.6절) | 재전송 |
| 7 | `State` | 복제 상태: 복제 순번·서버 tick + 객체 레코드들(7.9절) | 7.10절 |
| 8 | `Input` | 클라이언트 입력: tick + 입력 N개(9.2절) | 겹쳐 보낸 다음 것이 덮는다 |
| 9 | `Clock` | 서버 tick 시계 정보(9.1절) | 다음 것이 덮는다 |
| 10 | `Unreliable`(NW22 앞의 코드에서는 `Datagram`) | 객체에 묶이지 않은 비신뢰 메시지. 음성이 첫 소비자다([3.13절](03b-UnreliableMessages.ko.md)) | 버린다 |
| 11 | (비움) | 토큰 정의는 쓰는 자리에 바로 싣는다(6.9절) | |
| 12 | `Debug` | 개발 빌드 전용: 서버 디버그 도형·주석 전달(10.12절) | 버린다 |
| 13 | `Rpc` | 클라이언트 → 서버 RPC(8.16절) | 신뢰 RPC는 재전송, 비신뢰는 버린다 |

- frame 안은 bit 단위로 채운다(`NetBitWriter`). 모르는 종류를 만나면 패킷의 나머지를 버리고 위반으로 센다(프로토콜 번호가 같으면 모르는 종류가 올 수 없다).
- frame 길이: 종류 6 이상(연결이 직접 처리하지 않는 것)은 모두 종류 뒤에 byte 길이(16 bit)를 싣는다. 길이는 내용을 쓴 뒤에 채우므로 고정 폭이다. 받는 쪽이 내용을 쓰지 않기로 해도(아래 월드 번호) 그 frame만 건너뛸 수 있고, 연결과 `net-report`가 내용을 몰라도 frame을 나눌 수 있다. 1–5는 종류가 길이를 정한다.
- `State`·`Input`·`Rpc` frame은 **월드 번호**(월드 전환 횟수의 하위 4 bit — 5.5절)를 싣는다. 받는 쪽의 지금 월드와 다르면 그 frame을 건너뛰고 센다(`net.repl.epoch_skipped`). 전환 중에 엇갈린 패킷이므로 위반이 아니다.
- 방향별 운반 자리는 하나씩이다:

| 내용 | 서버 → 클라이언트 | 클라이언트 → 서버 | 조각 |
| --- | --- | --- | --- |
| 제어 흐름 메시지(세션, 레벨 보고와 `LevelBlock`, 큰 객체 상태, 큰 RPC의 본문) | `Message` | `Message` | 있음 |
| RPC(한 패킷에 드는 것 — 신뢰·비신뢰) | `State` 객체 레코드의 `rpc` 항목 | `Rpc` | 없음 |
| 객체 상태 | `State` | 없음 | 없음(큰 것은 제어 흐름, 3.7절) |
| 입력 | 없음 | `Input` | 없음 |

- 본문을 읽다 실패한 패킷은 ACK하지 않는다(받지 않은 것으로 친다). 그 전에 처리한 frame은 되돌리지 않는다. 신뢰 메시지는 순번으로 중복을 거르고, 상태는 다시 실려 온다.
- 쓰는 순서와 예산 배분은 7.7절이 정한다.
- 연결은 종류 1–6을 직접 처리한다. 7 이상은 끝점의 소유자가 준 `NetConnectionClient`가 맡는다: 받은 frame 읽기(`OnFrame` — 결과는 셋이다. `Accepted`, 위반으로 세고 ACK하지 않는 `Rejected`, 메모리가 없어 지금 받을 수 없을 때의 `Retry`. `Retry`는 위반이 아니고, ACK하지 않으므로 상대가 손실로 보고 다시 보낸다. `net.conn.recv_retried`로 세고, 이어서 16번이면 경고를 한 번 남긴다. 하나라도 받으면 다시 센다), 보낼 frame 쓰기(`WriteFrames` — 결말을 알아야 하는 것은 항목으로 적는다. 연결마다 다른 스레드에서 함께 불릴 수 있고, 그때 받는 worker 번호는 함께 도는 것끼리 다르다. 그 안에서 연결을 닫거나 무엇을 보내면 Fatal이다: 7.35절), 한 송신의 그것이 모두 끝난 때(`OnFramesWritten` — 통계를 게시하기 앞이고 끝점의 스레드다), 항목의 도착·손실(`OnPacketFate`), 상태 변화(`OnStateChanged`). 신뢰 메시지는 `NetConnection::TrySendMessage`로 보내고, `OnMessage`(순서대로)와 `OnMessageDelivered`(보낸 것의 도착)로 받는다. `OnMessage`의 결과도 위의 셋이다. `Rejected`면 바로 닫는다(2.8절). `Retry`면 그 메시지와 뒤의 메시지를 전달하지 않은 것으로 두고, 상대가 다시 보낸 조각으로 이어 간다. `OnMessageDelivered`는 보낸 순서로 오고, 상대의 `OnMessage`가 `Accepted`를 돌려준 것만 온다.
- 항목의 종류 15는 연결이 메시지 조각에 쓴다. 위 계층은 0–14를 쓰고 자기 항목만 통지받는다.

## 3.6 신뢰 메시지

순서와 도착을 보장하는 메시지 흐름이다. byte stream이 아니라 메시지 단위다.

- 흐름 둘:
  - **제어 흐름**: 연결마다 하나. 조각과 재전송을 하는 운반로는 이것 하나다. 세션 메시지(5장), 레벨 보고와 `LevelBlock`(6.51절), 큰 객체 상태(3.7절), 큰 RPC의 본문(8.3절)이 탄다.
  - **객체 흐름**: (연결, 루트 복제 객체)마다 있는 **순서 영역**이다. 따로 운반로를 갖지 않는다. 그 객체와 subobject의 신뢰 RPC가 이 흐름의 순번을 받고, 본문은 한 패킷에 들면 객체 레코드나 `Rpc` frame에 그대로 실리고 크면 제어 흐름 메시지로 간다(8.3절). 받는 쪽은 객체 흐름 순번 순서로 실행한다. 서로 다른 객체의 흐름은 서로를 막지 않는다.
- 순번은 제어 흐름 32 bit, 객체 흐름 16 bit다(wire에는 창 기준 하위 bit만). 받는 쪽은 순번 순서로 전달하고, 먼저 온 것은 창(제어 256개, 객체 32개) 안에서 붙잡아 둔다. 보내는 쪽의 미확정 상한도 같은 수다.
- 한 패킷에 다 못 싣는 제어 흐름 메시지는 조각으로 나눈다: `Message` frame = 순번, 조각 번호·총수, byte들. 보내는 쪽의 상한은 `net.reliable.max_message`(기본이자 최대 256 KiB)이고, 받는 쪽은 자기 설정과 무관하게 256 KiB까지 받는다(wire 상수). 양쪽 설정이 달라도 위반이 되지 않는다. 참가 전 연결은 4 KiB까지만 받는다(5.1절). 넘으면 보내는 쪽에서 오류다.
- `Message` frame의 배치(길이 뒤): 순번의 하위 10 bit, 비밀인지 1 bit([7.64절](07i-CaptureNotes.ko.md)), 조각인지 1 bit, 조각이면 조각 번호 8 bit와 총수 − 1 8 bit, byte 정렬, 내용. 창이 256이므로 10 bit로 순번이 하나로 정해진다.
- 조각은 **1,024 byte 고정**이고 마지막만 짧다. 크기가 정해져 있어 재전송이 (순번, 조각 번호)만으로 된다. 한 패킷에 ACK와 함께 들고, 256 KiB가 꼭 256조각이다. 1,024 byte 이하의 메시지는 나누지 않고 한 패킷에 여럿을 싣는다.
- **크기 창**: 가장 오래된 미확정 메시지부터 센 크기 합이 512 KiB(wire 상수)를 넘게 새 메시지를 시작하지 않는다. 받는 쪽이 붙잡은 합도 이것을 넘을 수 없고, 넘기면 위반이다(보내는 쪽의 가장 오래된 순번은 받는 쪽의 다음 순번보다 앞서지 않으므로 올바른 상대는 걸리지 않는다). 상대 하나가 쓰게 할 수 있는 메모리가 여기서 정해진다.
- 위반: 창 밖의 순번, 상한을 넘는 크기, 빈 내용, 마지막이 아닌데 1,024 byte가 아닌 조각, 앞 조각과 다른 총수. 참가 전에는 메시지 크기와 붙잡아 둘 수를 함께 줄인다(`SetReceiveLimits` — 4 KiB, 8개). 이미 받은 조각과 이미 전달한 순번은 버리고 ACK한다. 메모리가 모자라 담지 못하면 위반이 아니고 ACK하지 않는다(다시 온다).
- 재전송: 조각이 실린 패킷이 손실 처리되면 그 조각을 대기열 앞에 다시 넣는다. 확정되면 버린다. 보내는 쪽 미확정 창이 차면 그 흐름의 새 메시지는 대기하고, 보내지 않은 것과 미확정을 더한 byte(메시지마다 관리 비용 64 byte를 더해 센다)가 상한(`net.reliable.max_queued`, 기본 1 MiB)을 넘으면 `ReliableOverflow`로 연결을 닫는다(UE의 신뢰 버퍼 넘침과 같은 처리. 상한과 현재 깊이는 통계로 본다).
- 신뢰 메시지는 대역 예산에서 상태보다 앞선다(7.7절). 단, 큰 메시지 하나가 tick의 예산을 다 쓰지 않도록 tick당 제어 흐름 몫에 상한(`net.reliable.tick_share`, 기본 예산의 50%)을 둔다. 위 계층이 더 쓸 것이 없으면 남은 예산은 이 몫과 무관하게 메시지에 쓴다.

## 3.7 큰 payload

- 객체 레코드 하나가 빈 패킷에도 들어가지 않으면(초기 상태가 큰 객체, 큰 필드 여럿이 한꺼번에 바뀐 갱신) 제어 흐름의 메시지 하나로 보낸다. 생성 레코드면 그 객체는 메시지가 확정될 때까지 "생성 전송 중", 갱신 레코드면 "큰 갱신 전송 중"이다. 어느 쪽이든 그동안 그 객체의 일반 레코드를 싣지 않고, 메시지가 확정되면 `ackedRev`를 그 레코드의 to 순번으로 올린다(손실은 제어 흐름이 다시 보낸다). 받는 쪽은 메시지를 `State` frame의 레코드와 같은 경로로 적용한다(7.11절). `net.repl.large_records`로 세고 개발 빌드는 schema 이름과 크기를 한 번 경고한다(대개 설계 실수다). 메시지 상한(256 KiB)에도 들어가지 않으면 보내지 않고 오류를 남긴다(`net.repl.oversize`).
- 메시지의 형식은 종류 1 byte(`NetLargeRecordMessageKind` = 16), `State` frame의 머리, 레코드 하나다. 남는 bit는 0이다. 메시지 종류 16–31이 복제의 것이다. 17은 클라이언트가 객체의 전체 상태를 청하는 것이다(6.39절).
- 연결마다 상대가 아직 처리하지 않은 큰 레코드의 합을 256 KiB로 묶는다. 하나도 없으면 크기와 무관하게 하나를 보낸다. 나머지는 앞의 것이 처리된 뒤에 간다. 큰 객체 여럿이 한꺼번에 생겨도 제어 흐름의 상한(1 MiB)에 닿아 연결이 닫히지 않는다.
- 다른 계층의 메시지도 같은 대기열을 쓴다. 그래서 큰 레코드는 대기열의 절반까지만 채운다. 넣기 전에 남은 자리를 묻고(`NetConnection::MessageRoom`), 모자라면 연결을 닫지 않고 기다린다. 대기열이 비어도 들어가지 않는 크기는 `net.repl.oversize`다. `net.reliable.max_queued`가 `net.reliable.max_message`의 두 배(관리 비용 포함)보다 작으면 그만큼 올려 쓴다.
- 자리가 없어 기다리는 레코드의 크기를 기억해 두고, 그만한 자리가 나기 전에는 다시 직렬화하지 않는다. 그동안 레코드가 작아져도 처음 크기의 자리를 기다린다. 다시 재려면 매번 직렬화해야 한다. 느린 연결 하나가 매 tick 256 KiB를 만들게 하지 않는다. 기다린 횟수는 `net.repl.large_waiting`이다.
- 메시지는 `ackedRev` 이후의 변경을 싣는다. 앞서 보낸 레코드를 잃어도 메시지만으로 이어진다.
- 비신뢰 메시지와 비신뢰 RPC는 조각내지 않는다. 한 패킷에 안 들어가면 보내지 않고 오류로 남긴다(8.17절). 문자열과 컨테이너의 상한은 실제 크기보다 훨씬 크므로 선언할 때 막지 않는다.

## 3.8 대역 예산

- 연결마다 목표 송신 속도 `rate`(byte/s)를 둔다. 서버 → 클라이언트 기본 상한 `net.rate.max` **64,000**(512 kbps), 하한 `net.rate.min` 8,000. 클라이언트는 접속 요청에 원하는 값을 싣고 서버가 상한으로 자른다. 클라이언트 → 서버 상한은 `net.rate.client_max` 16,000이다.
- tick마다 예산 = `rate × 지난 시간`(100 ms까지)을 token bucket에 넣는다(bucket 크기 = 예산 2회분과 datagram 하나 가운데 큰 쪽. 송신 간격은 잰 값을 평활해 쓴다). **빚을 허용한다**: 남은 것이 0보다 크면 패킷 하나를 통째로 보내고 크기를 뺀다. 하한 8,000 byte/s면 60 Hz의 한 tick 몫이 133 byte라 "몫 안에 드는 패킷만"으로는 큰 조각을 영영 보내지 못한다. 평균은 `rate`를 넘지 않는다. 빚은 bucket 크기의 두 배까지만 쌓인다(예산과 무관하게 나가는 ACK가 많아도 곧 회복한다). 제어 흐름 몫도 같은 방식의 bucket이다.
- ACK·`Open`·`Close`·keep-alive·경로 확인은 예산이 없어도 나가고 크기는 뺀다. 패킷을 쓸 때마다 datagram 크기 + IP·UDP 헤더 추정(IPv4 28, IPv6 48)을 뺀다. 한 tick에 보내는 패킷 수 상한은 `net.send.max_packets`(기본 4)다.
- **적응.** 혼잡 제어를 TCP처럼 하지는 않는다. 손실과 지연으로 `rate`를 조절한다:
  - 최근 1 s 손실률이 5%를 넘거나(그 사이 결말이 난 패킷이 10개 이상일 때만 본다 — keep-alive 넷 가운데 하나가 25%다) 평활 RTT가 최솟값보다 `max(50 ms, 최솟값의 50%)` 넘게 늘면 `rate × 0.85`(하한까지).
  - 마지막으로 그랬던 때부터 2 s가 지나면 평가마다 `rate + 상한의 5%`(상한까지).
  - 상한은 서버가 받은 연결이면 `net.rate.max`, 클라이언트가 연 연결이면 `net.rate.client_max`다. 접속 요청의 값으로 자르는 것은 NW4다(`SetMaxSendRate`).
  - 조절 이력은 연결 이벤트 이력(10.13절)에 남고 `net.rate.current`로 본다.
  - 평가는 `net.rate.eval_interval`(기본 500 ms)마다 한 번 한다. 처음 값은 승인된 상한이다(낮은 값에서 올라가게 두면 초기 동기화가 늦어진다).
- 예산이 모자라 밀린 양은 `net.budget.deferred_bytes`와 "굶은 객체 수"(7.6절)로 드러난다.

## 3.9 keep-alive와 timeout

| 항목 | 기본값 | CVar |
| --- | --- | --- |
| 보낼 것이 없을 때 keep-alive 간격 | 250 ms | `net.conn.keep_alive` |
| 수신 없음 timeout(세션 중) | 10 s | `net.conn.timeout` |
| 수신 없음 timeout(맵 로드 중 — 클라이언트가 알린 상태) | 60 s | `net.conn.load_timeout` |
| 멈춘 서버를 대신해 수신 lane이 keep-alive를 보내는 상한(0이면 보내지 않음) | 60 s | `net.conn.stall_limit` |
| handshake 재시도 총 시간 | 5 s | `net.conn.handshake_timeout` |
| 수신이 끊긴 지 이 시간이 지나면 "불안정" 표시(게임 UI용 이벤트) | 1 s | `net.conn.unstable_after` |

- 서버는 로드 중에도 수신 lane과 keep-alive가 돈다(게임 스레드가 로드로 막혀도 연결이 유지된다). 클라이언트에는 lane이 없고, 로드로 막힌 동안은 서버의 로드 시한이 지킨다. 게임 스레드가 250 ms 넘게 `NetSend`를 돌리지 못하면 수신 lane이 끝점의 송신 문을 잡아 보고 연결마다 `Ping` 하나만 든 패킷을 보낸다(7.40절). 이 패킷은 ACK를 싣지 않고 송신 기록을 남기지 않는다. 멈춘 지 `net.conn.stall_limit`이 지나면 보내지 않는다. 돌아오지 않는 서버의 연결은 그 뒤 클라이언트의 수신 없음 timeout이 끝낸다(7.53절).
- **침묵은 지켜본 시간으로 잰다**(NWD167). 패킷을 처리하면(연결이 열린 것도 같다) 0으로 돌리고 그 뒤의 첫 갱신부터 센다. 연결의 시각을 갱신할 때마다 지난번부터의 시간을 1초까지만 재어 두었다가, 다음 갱신까지도 받은 것이 없으면 더한다. 멈췄다 깨어나면 그동안 온 것을 한 번은 읽어 보고 센다. 자기가 멈춰 있던 시간을 상대의 침묵으로 세지 않는다. timeout과 불안정 표시가 이것을 쓴다.
- 디버거로 멈춘 프로세스: 개발 빌드는 `net.conn.timeout 0`(끄기)을 쓸 수 있고 Strata Tryout은 기본으로 끈다.
- 종료는 `Close` frame을 3번(연속 3 tick) 보내고 닫는다. 아직 도착하지 않은 신뢰 메시지는 버린다. 거절 사유처럼 메시지를 보내고 끊을 때는 `CloseAfterMessages`를 쓴다(모두 도착하거나 2 s가 지나면 닫는다). 받은 쪽은 응답 없이 닫는다.

## 3.10 주소 이동과 경로 확인

- 유효한 Transport 패킷이 연결의 현재 주소와 다른 주소에서 오면(NAT 재바인딩, Wi-Fi ↔ 셀룰러) 그 주소를 후보 경로로 올리고 `Ping`(8 byte 난수)을 그 주소로 보낸다. 같은 난수의 `Pong`이 그 주소에서 오면 현재 경로를 바꾼다.
- 후보로 삼는 것은 지금까지 처리한 것보다 번호가 큰 패킷뿐이다(옛 패킷을 다른 주소에서 다시 보내 경로를 흔들지 못한다). 후보는 하나이고 더 새 패킷이 또 다른 주소에서 오면 바꾼다. `Ping`은 200 ms마다 5번까지 보내고, 1 s 안에 답이 없으면 (받은 byte가 적어 다 보내지 못했어도) 후보를 버리고 센다(`net.path.probe_failed`). 확인하는 동안 일반 패킷은 옛 주소로 간다.
- `Pong`은 `Ping`이 온 주소로 보낸다. 현재 주소가 아니면 그 frame만 든 패킷이고 크기를 위의 받은 byte 한도에서 뺀다(모자라면 버린다).
- 확인 전에는 새 주소로 보내는 byte를 그 주소에서 받은 byte 이하로 제한한다(경로 위 공격자가 패킷을 먼저 가로채 다른 주소로 유도하는 것을 막는다 — 보안 채널 4.2절).
- 경로를 바꾸면 RTT 추정, 손실 창, `rate`를 초기값으로 되돌리고 `net.path.migrated`로 센다. 송신 기록은 그대로 두고(ACK는 주소가 아니라 번호로 온다) 재전송도 그대로 하지만, 옮기기 전에 보낸 패킷의 결말은 새 경로의 손실률과 RTT에 넣지 않는다. 넣으면 끊긴 옛 길의 손실이 새 길의 속도를 깎는다.

## 3.11 메모리 소켓과 프로세스 안 연결

- 메모리 소켓은 `NetSocket` backend 하나다. 주소는 프로세스 안 번호이고 datagram은 queue로 전달된다. 시간은 호출자가 넣는 가상 시각이며 실제 시계를 보지 않는다.
- 시험(`NetTestBed`)은 암호화를 켠 채 메모리 소켓을 쓴다. wire 형식 전체가 시험 대상이다.
- 한 프로세스 안의 서버(2.7절)와의 연결도 암호화한다. 봉인을 건너뛰는 연결 종류는 두지 않는다. 시험이 보는 길과 실제로 쓰는 길이 하나여야 한다.

## 3.12 방어

- handshake: 고정 길이 Hello, 쿠키, 쿠키로 확인된 주소의 prefix별 token bucket, half-open 상한(`net.handshake.max_half_open`, 기본 1,024 — 연결로 오른 뒤 시한까지 남는 항목도 센다), 같은 e의 응답 캐시(보안 채널 4.2절). 쿠키를 요구하기 시작하는 부하 기준은 끝나지 않은 handshake 256개(`net.handshake.cookie_threshold`) 또는 초당 Hello 200개(`net.handshake.cookie_rate`)다. prefix 한도는 초당 20개(`net.handshake.prefix_rate`), 한꺼번에 40개(`net.handshake.prefix_burst`)다.
- 인증 전 수신 예산: 비싼 것은 키 합의(X25519)이므로 그 수를 초당 `net.handshake.max_per_second`(기본 2,000)로 제한한다. 넘친 것은 버리고 센다. 그 앞의 형식 검사, 저장한 응답 조회, 쿠키 응답은 싸므로 세기만 하고 버리지 않는다. 쿠키로 확인되기 전에 버리면 위조한 Hello로 예산을 채워 남의 접속을 막을 수 있다. 확인되지 않은 Hello는 부하 기준(초당 200개)에서 쿠키로 넘어가므로 키 합의 예산을 다 쓰지 못한다. 한 번의 수신이 읽는 datagram 수에도 상한이 있어 Transport 패킷 처리가 굶지 않는다.
- 클라이언트는 한 번의 수신에서 Welcome을 32개까지만 읽어 본다(서버 주소로 위조한 것이 키 합의를 거듭 시키지 못하게).
- 연결별: 초당 수신 패킷·byte 상한(`net.conn.max_recv_packets` 기본 tick rate × 4, `net.conn.max_recv_bytes` 기본 `net.rate.client_max` × 4). 넘치면 버리고(`net.conn.recv_limit_dropped`), 이어진 3초 동안 계속 넘치면 `Flood`로 닫는다. 이 집계는 열기에 성공한 패킷만 센다(위조 패킷으로 남의 한도를 채우지 못한다). 서버가 받아들인 연결에만 건다(클라이언트가 자기 서버의 상태 전송을 버릴 까닭이 없다).
- 정원(`NetEndpointDesc::maxConnections`)이 찼으면 half-open이 첫 유효 패킷을 보낸 순간에 봉인한 `Close`(`ServerFull`)로 답한다. half-open은 시한까지 남겨 그 뒤의 패킷에도 다시 답한다(`Close`가 사라져도 클라이언트가 까닭을 안다). 메모리가 모자라 연결을 만들지 못하면 사유는 `InternalError`다. 평문 거절이 아니므로 위조할 수 없다.
- **주소 차단은 하지 않는다.** 출발 주소는 위조할 수 있으므로 "이 prefix에서 쓰레기가 많이 왔다"로 prefix를 버리면 공격자가 남의 주소를 차단시킬 수 있다(같은 CGNAT 뒤의 다른 사용자 포함). 모르는 `receiverIndex`는 조회 한 번으로 버리고 센다. 살아 있는 연결의 열기 실패는 버리고 연결별로 세기만 한다(`net.conn.open_failed`). 한 prefix의 Hello가 한도를 넘으면 그 prefix에는 부하 상태가 아니어도 쿠키를 요구한다(`net.handshake.cookie_forced`). 쿠키는 주소를 증명하므로 위조 주소로는 남의 접속을 막지 못한다.
- 서버의 주소는 드러나 있다고 본다. 이 절의 방어는 연결 하나하나에 대한 것이고, 회선을 채우는 공격은 서버를 두는 곳의 DDoS 방어 서비스가 막는다(4.3절).
- 모든 방어 동작은 카운터와 연결 이벤트 이력에 남는다. 조용히 버리는 것은 응답만이고 기록은 남긴다.
