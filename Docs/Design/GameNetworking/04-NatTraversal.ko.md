# 4. NAT 통과·릴레이

[표지](README.ko.md)

NAT 뒤의 호스트(플레이어 호스팅, 2.7절)에 다른 플레이어가 붙는 길과, 주소를 숨기고 싶은 전용 서버에 붙는 길을 정한다. 연결(암호 세션, 패킷 번호, 복제 상태)은 길과 독립이다. 길이 바뀌어도 연결은 이어진다.

## 4.1 경로

| 경로 종류 | 쓰는 때 | 캡슐 | 추가 지연 |
| --- | --- | --- | --- |
| `Direct` | 상대 주소로 바로 닿는다(공인 주소의 전용 서버, 같은 LAN, port forwarding) | 없음 | 없음 |
| `Punched` | 양쪽이 NAT 뒤지만 홀펀칭이 성공했다 | 없음 | 없음 |
| `Relayed` | 홀펀칭이 실패했거나 주소를 숨긴다 | relay 헤더 11 byte | relay 경유 |
| `Platform` | 플랫폼 provider가 준 datagram 통로(4.8절) | provider 몫 | provider 몫 |
| `InProcess` | 같은 프로세스(3.11절) | 없음 | 없음 |

```cpp
namespace rocks::net {   // NetTransport/NetPath.h
enum class NetPathKind : uint8 { Direct, Punched, Relayed, Platform, InProcess };
enum class NetPathState : uint8 { Probing, Ready, Active, Failed };

struct NetPathInfo { NetPathKind kind; NetPathState state; NetAddress remote; uint32 maxPayload; float rttMs; };

class NetPathProvider {   // 경로 후보를 만든다. 내장 셋(Direct·Punch·Relay)과 플랫폼 구현
public:
    virtual Result<void> TryBegin(const NetPathRequest& request, NetPathSink& sink) noexcept = 0;   // 후보가 준비되면 sink에 알린다
    virtual void Cancel(NetPathRequestId id) noexcept = 0;
};
}
```

- 연결은 후보 경로를 여럿 가질 수 있고 그중 하나가 `Active`다. 송신은 `Active` 경로로만 나가고, 수신은 어느 경로로 와도 받는다(연결 조회가 `receiverIndex` 기준이므로).
- 경로마다 RTT·손실·송수신 byte를 따로 센다(`net.path.*`). 경로 종류별 연결 수와 전환 횟수는 항상 센다.

## 4.2 구성 요소와 신뢰

```text
                 ┌──────────────┐  서명한 ticket   ┌───────────────┐
                 │ 세션 backend │ ───────────────► │ 호스트·참가자 │
                 └──────────────┘                  └───────┬───────┘
                        ▲ 공개키만 공유                    │ ticket 제시
                        │                                  ▼
                 ┌──────────────┐                  ┌───────────────┐
                 │  rendezvous  │ ◄──── UDP ─────► │     relay     │
                 └──────────────┘                  └───────────────┘
```

- **세션 backend**: 플레이어를 인증하고 세션마다 ticket을 발급한다. 내장 구현은 매치메이킹 서버 `NetMatch`다(12.8절). 플랫폼 서비스를 쓰는 게임은 5.9절의 provider가 이 역할을 한다.
- **ticket**: `backend 키 ID(4) ‖ 세션 ID(16) ‖ peer 번호(2) ‖ 역할(호스트·참가자·판별) ‖ 만료 시각 ‖ 허용 byte/s ‖ 호스트의 서버 공개키 ID ‖ peer 공개키(Ed25519, 32) ‖ Ed25519 서명`. rendezvous와 relay는 backend의 공개키만 갖고 서명을 검증한다. 상태 조회나 backend 통신이 없다.
- **ticket만 가져서는 아무것도 묶지 못한다.** peer는 ticket을 요청할 때 임시 서명 키의 공개키를 backend에 내고, rendezvous·relay에 묶을 때 그 키로 서버가 준 쿠키에 서명한다(4.3·4.5절). ticket은 평문으로 오가서 경로 위에서 본 사람이 그대로 재생할 수 있는데, 서명이 없으면 남의 등록이나 slot을 가로채지 못한다.
- **판별 역할**의 ticket은 `RvBind`·`RvProbe`만 통한다. `RvKeep`·`RvConnect`·`RelayBind`는 거절된다. 호스트를 정하기 전에 구성원의 NAT 종류를 보는 데 쓴다(12.7절 플레이어 호스팅).
- ticket의 만료는 묶을 때만 보고, rendezvous·relay 기기의 벽시계로 판정한다(`--clock-skew`, 기본 30 s — backend와 시각이 맞는 서버 기기를 전제한다). 묶인 등록과 slot은 유휴 시한과 최대 수명(`--max-session-seconds`, 기본 12 h)으로 끝난다. 발급한 ticket의 즉시 폐기는 범위 밖이다(backend가 만료를 짧게 준다).
- **rendezvous**와 **relay**는 `NetRelay` 프로그램의 두 기능이다. 같은 프로세스로 띄우거나 따로 띄운다. 둘 다 게임 내용을 볼 수 없다(종단 간 암호화는 호스트와 참가자 사이에 걸린다).
- 개발·LAN용: `NetRelay --dev-key <공유 키>`는 서명 대신 공유 키 HMAC ticket을 받는다. 게임 쪽은 `net.nat.dev_key`로 같은 키를 써서 ticket을 스스로 만든다. 배포 빌드에서는 꺼져 있다.

## 4.3 rendezvous

rendezvous는 공인 주소 둘(주소 둘 또는 port 둘)을 연다. datagram 종류 16–23을 쓴다.

| 종류 | 이름 | 방향 | 내용 |
| --- | --- | --- | --- |
| 16 | `RvBind` | peer → rv | ticket, 요청 난수. **게임 소켓에서 보낸다**(NAT mapping이 게임 소켓의 것이어야 한다). 길이 고정 1,200 byte |
| 17 | `RvBound` | rv → peer | 요청 난수, rv가 본 출발 주소(reflexive 주소), 서버 시각, 주소 확인 쿠키 |
| 18 | `RvProbe` | peer → rv의 둘째 주소 | 쿠키. 응답 `RvBound`의 reflexive 주소를 첫째와 비교한다 |
| 19 | `RvKeep` | peer → rv | 쿠키, `서명(peer 키, 쿠키 ‖ 종류)`. 서명이 맞는 첫 `RvKeep`이 등록을 확정한다. 이후 15 s마다 보내 mapping과 등록을 유지한다 |
| 20 | `RvConnect` | 참가자 → rv | 쿠키, 서명, 참가자의 사설 주소 후보(최대 3개) |
| 21 | `RvPeer` | rv → 양쪽 | 상대 peer 번호, 상대 후보 주소 목록(최대 4개), punch 난수(16), 시작 시각, 응답 인증(8) |
| 22 | `RvRelay` | rv → 양쪽 | relay 주소 목록과 relay 세션 ID(4.5절), 응답 인증(8) |
| 23 | `RvError` | rv → peer | 사유(ticket 만료·서명 오류·세션 없음·한도·후보 거절), 응답 인증(8) |

절차:

1. **호스트 등록.** 호스트는 게임 소켓에서 `RvBind`를 보내고 `RvBound`로 reflexive 주소와 쿠키를 받은 뒤 서명한 `RvKeep`으로 등록을 확정한다. rv는 서명이 맞는 `RvKeep`을 받기 전에는 등록 표에 올리지 않는다(누가 재생한 `RvBind`로는 남의 등록을 덮지 못한다). 이후 `RvKeep`으로 유지한다.
2. **NAT 판별.** 호스트와 참가자는 `RvProbe`를 rv의 둘째 주소로 보낸다. 두 응답의 reflexive port가 같으면 **목적지와 무관한 mapping**(홀펀칭 가능), 다르면 **목적지마다 다른 mapping**(대칭형)이다. 결과는 `RvConnect`와 등록 정보에 싣는다.
3. **참가.** 참가자는 `RvBind` → `RvProbe` → `RvConnect`를 보낸다. 공인 쪽 후보는 rv가 관측한 reflexive 주소만 쓴다(IPv4와 IPv6는 각각 `RvBind`해서 얻는다). peer가 직접 적는 후보는 사설 대역(RFC 1918, link-local, ULA) 주소뿐이고 3개까지다(같은 NAT 뒤·hairpin이 안 되는 경우용). rv는 그 밖의 주소가 적힌 `RvConnect`를 거절한다. 요청자가 임의의 공인 주소를 적어 상대의 Punch를 제3자에게 쏘게 만들 수 없다.
4. **교환.** rv는 양쪽에 `RvPeer`(상대 후보, 같은 punch 난수, 시작 시각)와 `RvRelay`를 보낸다. 양쪽이 모두 대칭형이면 `RvPeer`를 생략하고 `RvRelay`만 보낸다(port 예측은 하지 않는다 — 실패율이 높고 NAT 장비를 자극한다).
5. rv의 일은 여기서 끝난다. 이후 통신은 peer 사이 또는 relay를 거친다.

- 증폭 방지: `RvBind`는 응답보다 크다(1,200 byte 고정). 나머지 요청은 쿠키가 맞아야 처리한다. 주소 prefix별 token bucket을 둔다.
- 쿠키는 `HMAC(rv 비밀, 주소 ‖ 시간 창 ‖ 세션 ID ‖ peer 번호)` 앞 16 byte다. rv는 등록 테이블(세션 → 호스트 주소·NAT 종류, 참가자 → 주소) 말고 상태를 두지 않는다.
- rv → peer 메시지(`RvPeer`·`RvRelay`·`RvError`)는 `HMAC(그 peer의 쿠키, 메시지)` 앞 8 byte를 싣는다(표의 응답 인증). peer는 맞지 않으면 버린다. 경로 밖에서 꾸민 메시지로 peer를 임의 주소나 가짜 relay로 보내지 못한다.
- rv 여러 대: 어느 rv를 쓸지는 backend가 정해 ticket과 함께 세션 정보에 싣는다(`NetMatch`는 지역 설정의 rv 목록에서 세션 ID 해시로 고른다 — 13.1절). 프로토콜은 한 세션의 양쪽이 같은 rv에 닿는다고만 가정한다.

## 4.4 홀펀칭

1. `RvPeer`의 시작 시각이 되면 양쪽이 상대의 모든 후보 주소로 `Punch`(종류 24)를 보낸다: `24 ‖ 세션 ID(16) ‖ 보내는 peer 번호(2) ‖ 순번(1) ‖ HMAC(punch 난수, 앞 필드) 앞 8 byte`. 간격 50 ms, 최대 `net.nat.punch_timeout`(기본 3 s).
2. 유효한 `Punch`를 받으면 그 출발 주소로 `PunchAck`(종류 25, 같은 형식 + 받은 순번)를 보낸다.
3. 참가자는 `PunchAck`를 받은 첫 주소 쌍을 후보 경로(`Punched`, `Ready`)로 올리고 그 주소로 Hello를 보낸다(3.3절). 호스트 쪽의 Hello 처리는 3.3절 그대로다(부하 상태면 쿠키를 요구한다 — `Punch`가 한 방향으로 온 것만으로는 주소가 증명되지 않는다).
4. 같은 LAN 후보가 먼저 성공하면 `Direct`로 표시한다.
5. 시간 안에 `PunchAck`가 없으면 홀펀칭 실패다. relay로 간다(4.6절).

- `Punch`·`PunchAck`는 37 byte 이하의 인증된 작은 패킷이고, 받은 쪽은 HMAC이 틀리면 응답하지 않는다. 증폭이 없다. 보내는 곳은 `RvPeer`가 준 후보(최대 4개)뿐이고 한 번의 시도는 `net.nat.punch_timeout`으로 끝난다.
- 호스트의 mapping 유지: 호스트는 연결된 peer와는 게임 패킷으로, rv와는 `RvKeep`으로 mapping을 유지한다.
- 실패 사유는 구분해서 센다: 양쪽 대칭형(시도 안 함), 시간 초과, 후보 없음. `net.nat.punch.*`와 NAT 종류 분포는 항상 세고 접속 로그에 남긴다(성공률은 망 환경에 따라 크게 달라진다. 공개 조사 수치에 기대지 않고 이 카운터로 직접 잰다).

## 4.5 relay

relay는 한 relay 세션의 호스트와 참가자들 사이에서 datagram을 그대로 옮긴다. 종류 26–31.

| 종류 | 이름 | 방향 | 형식 |
| --- | --- | --- | --- |
| 26 | `RelayBind` | peer → relay | ticket, 요청 난수. 길이 고정 1,200 byte |
| 27 | `RelayChallenge` | relay → peer | 요청 난수, 쿠키(주소 확인) |
| 28 | `RelayConfirm` | peer → relay | 쿠키, relay 세션 ID, `서명(peer 키, 쿠키 ‖ 세션 ID)` |
| 29 | `RelayBound` | relay → peer | relay 세션 ID(8), 배정된 slot(2) |
| 30 | `RelayData` | 양쪽 | `30 ‖ relay 세션 ID(8) ‖ slot(2) ‖ 안쪽 datagram` |
| 31 | `RelayClose` | 양쪽 | relay 세션 ID, slot, 사유 |

- `RelayData`의 `slot`: 참가자 → relay는 자기 slot, relay → 호스트는 보낸 참가자의 slot, 호스트 → relay는 받을 참가자의 slot, relay → 참가자는 0이다. 호스트는 relay 주소 하나와 slot으로 참가자를 구분한다(`NetAddress`의 relay 변형).
- relay는 `(세션 ID, slot) → 주소` 테이블만 둔다. 전달 조건: 세션 ID가 있고, 출발 주소가 그 slot에 묶인 주소와 같고, 상대가 묶여 있다. 맞지 않으면 버리고 센다.
- 안쪽 datagram은 종단 간 암호화된 패킷(종류 1–5)이다. relay는 내용을 읽지 않고 길이도 바꾸지 않는다(들어온 크기 − 0, 증폭 없음).
- 한도: ticket의 허용 byte/s를 slot마다 token bucket으로 건다. 넘으면 버린다(slot별로 센다). 세션은 마지막 전달에서 `--idle-timeout`(기본 30 s) 뒤 지운다. 묶였지만 아직 연결이 없는 slot(대기 중인 relay 후보)은 peer가 10 s마다 안쪽 길이 0인 `RelayData`를 보내 유지한다(relay는 이것을 전달하지 않는다).
- 주소가 바뀐 peer는 `RelayBind`부터 다시 해서 slot의 주소를 바꾼다. `RelayConfirm`의 서명이 그 slot을 묶은 peer 키의 것이어야 한다.
- 캡슐 때문에 이 경로의 안쪽 datagram 상한은 1,200 − 11 = 1,189 byte, 평문 본문 상한은 1,171 − 11 = 1,160 byte다. Hello도 1,189 byte로 채운다(3.2절).

`NetRelay` 프로그램:

- 인자: `--bind <주소>`(둘 이상), `--mode rendezvous|relay|both`, `--backend-key <공개키 파일>`(둘까지 — 키 교체, 12.8절), `--clock-skew`, `--dev-key <키>`, `--max-sessions`, `--max-rate`, `--idle-timeout`, `--metrics <statsd 주소>`, `--log-level`.
- 구조: 수신 lane N개(Linux `SO_REUSEPORT`, Windows는 lane 하나 + worker 분배)가 일괄 수신 → 테이블 조회 → 일괄 송신을 한다. 게임 서버의 수신 lane 코드(`NetSocket` 일괄 호출)를 그대로 쓴다. 테이블은 lane별 shard다.
- 통계(10.14절과 같은 내보내기): 세션 수, slot 수, 전달 패킷·byte, 거부 사유별 수, ticket·서명 검증 실패, slot별 한도 초과와 버림, lane별 처리 시간.
- 서버 상태 질의(종류 32·33, 5.9절)에 답한다. 이름과 인원이 없는 빈 응답이고 padding과 token bucket 규칙은 같다. 클라이언트가 지역 ping을 재는 대상이다(13.1절).
- relay는 상태가 작아 여러 대를 지역별로 둔다. 어느 relay를 쓸지는 rv가 `RvRelay`로 후보 목록을 주고 peer가 고른다(4.6절).

## 4.6 경로 선택과 전환

접속할 때:

1. 세션 정보에 서버의 공인 주소가 있으면 `Direct`만 시도한다(전용 서버).
2. 아니면 rendezvous를 거쳐 후보를 받고 **홀펀칭과 relay 준비를 겹쳐 진행한다**: 홀펀칭을 시작하고, 500 ms(`net.nat.relay_delay`) 안에 성공하지 않으면 relay 후보에 `RelayBind`를 시작한다. relay 후보가 여럿이면 `RelayChallenge`가 가장 먼저 온 것(가장 가까운 것)을 쓴다.
3. 먼저 `Ready`가 된 경로로 Hello를 보내 연결을 만든다.

연결된 뒤:

- **올리기.** `Relayed`로 붙었는데 홀펀칭이 뒤늦게 성공하면(또는 `net.nat.repunch_interval`, 기본 30 s마다 다시 시도해 성공하면) 3.10절의 경로 확인(`Ping`·`Pong`)을 거쳐 `Punched`로 바꾼다. 재접속이 아니다.
- **내리기.** `Punched`·`Direct` 경로에서 `net.path.fail_after`(기본 2 s) 동안 수신이 없고 relay 후보가 `Ready`면 relay로 바꾼다. relay 후보가 없으면 rendezvous부터 다시 한다(연결 timeout 전까지).
- 전환은 연결 이벤트 이력에 남고 `net.path.switch.*`로 센다. 전환 직후 RTT·`rate`는 초기화된다.
- 게임 UI는 `NetConnection::PathInfo()`로 지금 경로 종류를 읽는다(relay 표시용).

## 4.7 전용 서버와 relay

- 주소가 공개된 전용 서버는 `Direct`다. rendezvous·relay가 필요 없다.
- **주소 숨김 모드**(`net.server.relay_only 1`): 서버는 지역별 relay에 호스트로 `RelayBind`하고(서버용 ticket), 자기 소켓은 relay 주소에서 온 것만 받는다(방화벽 규칙과 같은 주소 필터). 클라이언트는 세션 backend에서 relay 주소와 ticket을 받아 `Relayed`로 붙는다. 서버 주소가 드러나지 않으므로 볼륨 공격은 relay가 받는다. relay는 ticket 없는 패킷을 조회 한 번으로 버린다.
- 이 모드에서 서버가 보는 출발 주소는 모두 relay다. 그래서 서버의 연결별 한도와 위반 집계는 slot 단위다(3.12절). 한 참가자가 보낸 깨진 패킷이 relay 주소 전체에 대한 조치로 번지지 않는다.
- 이 모드의 비용은 relay 대역과 지연이다. 기본값은 꺼짐이고 운영 판단이다.

## 4.8 플랫폼 relay

- 플랫폼이 NAT 통과와 relay를 제공하면(Steam Datagram Relay, EOS P2P, 콘솔) 그 SDK를 감싼 `NetPathProvider` 구현이 `Platform` 경로를 준다. 이 구현은 플랫폼 통합 모듈에 두고(범위 밖) 이 문서는 접점만 정한다:
  - `NetAddress`의 provider peer 변형(불투명 식별자)과 `maxPayload` 보고.
  - datagram 송수신 함수 둘. 순서·도착 보장은 요구하지 않는다.
- 플랫폼 경로 위에서도 3장의 연결(자체 암호화 포함)을 그대로 쓴다. provider가 이미 암호화하더라도 서버 키 확인과 코드 경로를 하나로 두는 쪽을 택한다(NWD12). 이중 봉인의 비용은 10.3절 `net.crypto.*` 시간으로 본다.
- 내장 경로(4.3–4.6절)와 플랫폼 경로는 함께 등록할 수 있고 4.6절의 선택 규칙이 종류와 무관하게 먼저 준비된 것을 쓴다.

## 4.9 한계와 주의

- 대칭형 NAT끼리, UDP가 막힌 망은 relay로만 붙는다. UDP가 완전히 막힌 망(일부 기업·공공 Wi-Fi)은 이 설계로 붙지 못한다. TCP·TLS 터널 relay는 범위 밖이고, 필요하면 `NetPathProvider` 하나로 더한다.
- 같은 NAT 뒤의 두 peer는 reflexive 주소로는 서로 닿지 못할 수 있다(hairpin 미지원). 그래서 로컬 주소 후보를 함께 보낸다. 로컬 주소가 rendezvous를 거쳐 상대에게 전달된다는 점은 개인정보 관점에서 문서화해 둔다(같은 세션의 상대에게만 간다).
- 모바일 망은 주소가 자주 바뀐다. 전용 서버 접속은 3.10절이 처리하고, `Punched` 경로는 4.6절의 내리기·올리기가 처리한다.
- 호스트가 나가면 세션이 끝난다. 호스트 이전(host migration)은 하지 않는다.
- IPv6: NAT가 없어도 방화벽이 들어오는 패킷을 막으므로 홀펀칭 절차는 같다. 후보에 IPv6 주소를 넣는다.
- 로그의 주소: 배포 빌드 로그는 주소의 뒷부분을 가린다(`net.log.mask_address`, 기본 1 — 10.5절).
