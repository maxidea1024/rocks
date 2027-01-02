# 12. 매치메이킹

[표지](README.ko.md)

플레이어와 파티를 대기열에서 모아 매치를 구성하고, 그 매치를 돌릴 게임 서버를 정해 접속 정보를 돌려주는 서버다. 자체 프로그램 `NetMatch`로 만든다(사용자 지시 2026-12-22). 유니티와 구글의 매치메이킹 시스템을 기준으로 삼는다(사용자 결정 2027-01-01). 거기서 더할 것은 13.9절에 있고 NW18의 첫 일로 이 장에 넣는다. 5.4절 승인 토큰의 발급자도 이 서버가 맡는다. 운영 쪽(지역, 방어, 장애 복구, 실행 구조, 진단, 게임 쪽 API, 시험)은 [13장](13-MatchmakingOperations.ko.md)이다.

## 12.1 범위와 구성

범위:

- 신원 확인 접점, 파티, 대기열, 매치 구성, 수락 확인, 전용 게임 서버 배정, 진행 중 매치 보충, 실력 평점, 세션 목록(커스텀 게임)과 참가 코드.
- 승인 토큰(5.4절)의 발급.
- 진단: 통계, 질의 명령, 요청 이력, 매치 기록, 모의 실행 도구, 봇(13.5절).

범위 밖:

- 계정 시스템(가입·로그인·결제). 계정이 누구인지는 `MatchIdentityProvider`가 증명을 받아 확인한다(12.2절).
- 친구 목록·presence·채팅. 파티 초대는 참가 코드로 한다.
- 서버 프로세스를 여러 기기에 띄우고 내리는 일(컨테이너 스케줄러 등). `MatchHostAllocator` 접점과 한 기기용 내장 실행기만 둔다(12.7절).
- `NetMatch` 여러 대가 한 인구를 나눠 처리하는 수평 확장. 첫 구현은 한 프로세스가 한 인구(여러 지역 포함)를 맡는다(13.4절).

```text
                    매치 요청·파티·세션 목록                 등록·배정·결과
 게임 클라이언트 ◄──────────────────────────► NetMatch ◄──────────────────────► 전용 게임 서버
 (MatchClient)        NetTransport 연결          │         NetTransport 연결    (MatchHostAgent)
        │                                        │ 서명: 승인 토큰, 배정 증서
        │ 승인 토큰 제시(5.2절)                  ▼ (공개키만 배포)
        └──────────────► 게임 서버
```

모듈과 프로그램(2.1절에 더한다):

| 이름 | 자리 | 내용 |
| --- | --- | --- |
| `NetMatchClient` | `Runtime/` | 메시지 정의, 연결을 구동하는 `MatchClient`(게임 쪽)와 `MatchHostAgent`(게임 서버 쪽), 승인 토큰 검증 함수. `NetTransport`·Crypto에만 의존한다. 엔진 타입을 모르고 결과는 이벤트로 낸다 |
| `NetGame`(기존) | `Runtime/` | 위 모듈을 엔진에 잇는다: `NetAuthMatch`(5.4절)·`NetSessionMatch`(5.9절) 구현, 배정 뒤 자동 접속, GameInstance hook(13.6절) |
| `NetMatchService` | `Developer/` | 서버 로직 전부: 연결 처리, 파티, 대기열, matcher, host 목록, 평점, 저장소, 질의. `NetMatchClient`(메시지)까지만 의존하고 엔진 없이 돈다 |
| `NetMatch` | `Programs/` | `NetMatchService`를 띄우는 실행 파일. Windows x64·Linux x64 |
| `match-sim`·`match-cert` | `NetCommandlets` | 대기열 정의 모의 실행(13.5절), host 인증서 발급(12.7절) |

- **통신은 `NetTransport` 연결이다(NWD46).** 3장의 handshake·암호·신뢰 메시지·방어·캡처를 그대로 쓴다. 메시지는 모두 제어 흐름(3.6절)에 싣는다. 서버가 먼저 보내야 하는 알림(매치 성사, 파티 변화)이 많고, HTTP·TLS 구현을 따로 들일 필요가 없다. 복제·예측·`NetHost`는 쓰지 않는다.
- `NetMatch`의 서버 공개키는 프로젝트 설정(`net.match.server_key`)에 고정한다. 클라이언트와 게임 서버는 이 키로만 handshake한다(Noise NK — 서버가 증명된다). 교체: 프로젝트 설정은 다음 키(`net.match.server_key_next`)를 하나 더 가질 수 있고 `NetMatch`는 전송 키를 둘까지 받는다. 어느 키로 온 Hello인지는 두 키로 차례로 풀어서 가린다(부하 상태에서는 쿠키를 지난 Hello만).
- 서버 로직을 `Developer/` 모듈에 둔 것은 시험(`NetTestBed`), Tryout, 봇이 같은 프로세스에서 띄우기 위해서다(13.5절). 배포 구성의 게임 실행 파일에는 실리지 않는다.
- `NetMatch`의 인자: `--bind <주소>`, `--config <파일>`(이 장의 `net.match.*` CVar 값), `--queues <파일>`, `--server-key <파일>`(전송용, 둘까지), `--signing-key <파일>`(12.8절), `--identity dev|signed|<provider>`와 `--identity-key`, `--fleets <파일>`(fleet 공개키·host 수 상한·폐기 목록), `--store memory|file:<폴더>`, `--allocator registered|local:<설정 파일>`, `--regions <파일>`, `--dev-key <키>`, `--metrics <statsd 주소>`, `--log-level`. 구성 오류(없는 키 파일, 형식이 틀린 정의)는 시작을 실패시킨다.
- 용어: 대기열에 든 단위는 **매치 요청**이다.
- **서명과 HMAC의 용도 구분.** `NetMatch`가 만드는 모든 서명·HMAC의 입력은 용도 문자열(`rocks.match.join.v1`, `…assign.v1`, `…queue_proof.v1` 등)로 시작한다. 한 용도의 값이 다른 용도로 통하지 않는다.
- **시각.** 만료가 있는 값은 발급 시각을 함께 싣고, 받는 쪽은 자기 벽시계가 아니라 **`NetMatch` 시각**으로 판정한다. `NetMatch`는 `MatchWelcome`·`HostRegistered`·`HostHeartbeatAck`·`HostAssign`에 자기 시각을 싣고, 받는 쪽은 받은 순간의 monotonic 시계와의 차이를 유지한다(허용 오차 `net.match.clock_skew`, 기본 5 s). 받는 기기의 시계가 틀려도 토큰 판정이 어긋나지 않는다.

## 12.2 신원

```cpp
class MatchIdentityProvider {   // NetMatchService/MatchIdentityProvider.h
public:
    virtual void BeginVerify(Span<const uint8> credential, const MatchIdentityContext& context, MatchIdentitySink& sink) noexcept = 0;
};
struct MatchIdentity { PlayerAccountId account; String displayName; uint32 flags; /* Admin, Developer */ MatchAttributes trusted; };
```

- 클라이언트는 연결 뒤 첫 메시지 `MatchHello`에 증명(credential) 또는 재개 토큰을 싣는다. `net.match.hello_timeout`(기본 5 s) 안에 오지 않거나 검증이 `net.match.identity_timeout`(기본 5 s)을 넘기면 닫는다.
- **신원 확인 전 연결의 한도**는 게임 서버(5.1절)와 따로 둔다: 수 `net.match.max_pending`(기본 4,096), `MatchHello` 크기 8 KiB(플랫폼 증명이 크다), 그 밖의 메시지는 받지 않는다. 넘치면 `MatchHello`를 아직 보내지 않은 연결을 오래된 것부터 닫는다. 검증 중인 연결은 닫지 않는다. 동시에 도는 검증은 `net.match.identity_concurrency`(기본 256)개이고 나머지는 줄을 선다(줄에 선 시간은 `identity_timeout`에 넣지 않는다).
- 내장 구현:
  - `Dev`: 이름만 받는다. 개발·LAN용이고 배포 구성의 `NetMatch`는 명시 인자(`--identity dev`) 없이는 쓰지 않는다.
  - `SignedToken`: 게임사의 계정 서버가 Ed25519로 서명한 `계정 ID(16) ‖ 표시 이름 ‖ flags ‖ 신뢰 속성 ‖ audience(이 NetMatch의 키 ID) ‖ 발급 시각 ‖ 만료 ‖ 난수`. `NetMatch`는 공개키만 갖는다(`--identity-key`). 쓴 난수는 만료까지 기억해 재사용을 거절한다. 이 기억은 재시작하면 없어지므로, 발급 시각이 지금 부팅 시각보다 앞선 증명은 받지 않는다(재시작을 넘겨 재생되지 않는다).
  - 플랫폼 계정(Steam 등)은 provider 구현 자리다. 외부 호출이 필요하면 HTTP 요청 모듈을 쓴다.
- **재개 토큰.** `MatchWelcome`은 `HMAC(저장 비밀, 계정 ‖ 표시 이름 ‖ flags ‖ 신뢰 속성 ‖ 만료)`를 붙인 재개 토큰을 준다(수명 `net.match.resume_ttl`, 기본 12 h). 끊긴 뒤의 재접속과 `idle_disconnect` 뒤의 재접속은 증명 대신 이 토큰을 낸다. 일회용 증명을 다시 쓰지 않는다. 저장 비밀은 저장소에 있어 재시작을 넘긴다(13.3절). 토큰이 만료됐거나 거절되면 `MatchClient`가 게임이 등록한 `MatchCredentialSource`에 새 증명을 요청한다.
- `trusted`는 신원 provider가 보증하는 속성이다(플랫폼, 계정 등급 등). 대기열 규칙이 `source: "server"`로 쓴다(12.3절).
- 계정 하나에 살아 있는 연결은 하나다. 같은 계정이 새로 붙으면 옛 연결을 `Superseded`로 닫고 새 연결이 상태를 이어받는다. 이어받은 연결에는 `MatchWelcome` 뒤에 **지금 상태를 다시 보낸다**: `PartyState`, 요청이 있으면 `QueueStatus`, `Proposed`면 `MatchProposed`(남은 시한), 배정됐고 아직 게임 서버에 붙지 않았으면 `MatchAssigned`(새 승인 토큰), 재참가 대상이면 `MatchRejoinOffer`(12.9절), 만드는 중인 방이 있으면 그 상태(12.12절).
- `MatchWelcome`: 계정 ID, `NetMatch` 시각, 지역 목록(13.1절), 재개 토큰.

## 12.3 대기열 정의

`NetMatch`가 시작할 때 읽는 JSON5 파일이다(`--queues <파일>`, 사람이 고치는 파일). `net.match.reload`로 다시 읽는다. 다시 읽을 때 형식 오류가 있으면 옛 정의를 유지하고 오류를 보고한다.

```json5
{
  queues: [{
    name: "ranked_5v5",
    teams: { count: 2, size: 5 },          // 개인전은 size 1, count N
    min_players: 10,                        // 이보다 적으면 시작하지 않는다
    party_max: 5,
    hosting: { kind: "dedicated", fleet: "main", world: "/Game/Maps/Arena", options: { mode: "ranked" } },
    rating: { pool: "ranked", window: { start: 2.0, per_second: 0.1, max: 8.0, pull_max: 4.0 }, team_gap: { start: 1.0, per_second: 0.05, max: 4.0 }, party: "average" },
    ping: { start_ms: 60, per_second_ms: 2, max_ms: 150, pull_max_ms: 100 },
    roles: [{ name: "support", per_team: 1 }],                       // 선택
    rules: [{ kind: "overlap", attribute: "maps", min: 1 },           // 선택(12.5절)
            { kind: "equal", attribute: "platform", source: "server" }],
    accept_seconds: 0,                      // 0이면 수락 확인 없음(12.6절)
    max_wait_seconds: 600,                  // 넘기면 MatchFailed(Timeout). 0이면 상한 없음
    partial: { after_seconds: 120 },        // 선택: min_players만 차도 시작
    backfill: { enabled: true, until_seconds: 300 },
    rated: true, rejoin: true,
  }],
}
```

- 값의 단위와 범위는 읽을 때 검사한다. 모르는 키는 오류다(조용히 무시하지 않는다).
- 빌드가 다른 플레이어는 섞이지 않는다. 매치 요청은 **빌드 묶음**(프로토콜 번호, schema 묶음 해시, 콘텐츠 manifest 해시 — 5.2절이 검증하는 셋)을 갖고, matcher는 묶음이 같은 요청끼리만 본다. 설정으로 끌 수 없다(붙어도 5.2절에서 거절된다). 빌드 ID는 묶음에 넣지 않는다(5.2절 — 접속 검증에 쓰지 않는 값이라 넣으면 플랫폼별 빌드나 서버만 고친 빌드가 인구를 가른다).
- `window`·`team_gap`·`ping`은 기다린 시간에 따라 넓어지는 허용 폭이다: `min(max, start + per_second × 대기 초)`. 대기 초는 `net.match.widen_step_seconds`(기본 5 s) 단위로 내림한다(폭이 계단으로 넓어져야 바뀐 요청만 다시 평가할 수 있다 — 12.5절). 평점 단위는 12.10절의 `mu`다.
- `pull_max`·`pull_max_ms`는 **끌려가는 쪽의 한계**다(12.5절). 생략하면 `max`와 같다.
- 플레이어가 요청에 실을 수 있는 속성은 그 대기열의 `rules`와 `roles`가 이름을 든 것 가운데 `source`가 `client`(기본)인 것뿐이다. 여러 대기열에 함께 들 때는 그 대기열들이 이름 든 속성의 합집합까지 받고, 대기열마다 자기가 이름 든 것만 본다. 그 밖의 속성이 오면 요청을 거절한다. `source: "server"`인 속성은 신원의 `trusted`와 저장소의 플레이어 레코드에서 읽는다.

## 12.4 파티와 매치 요청

클라이언트 → `NetMatch` 메시지(제어 흐름. 번호는 `NetMatchClient`의 메시지 표가 정한다):

| 메시지 | 내용 |
| --- | --- |
| `MatchHello` | 프로토콜 번호, 빌드 묶음, 증명 또는 재개 토큰, 플랫폼 |
| `PartyCreate`·`PartyLeave`·`PartyKick`·`PartyPromote` | 파티 만들기·나가기·내보내기·장 넘기기 |
| `PartyInvite` | 참가 코드 요청(12.11절의 코드와 같은 기구, 유효 10분). 파티의 유효 코드는 하나다(새로 받으면 옛 코드는 죽는다) |
| `PartyJoin` | 참가 코드 |
| `PartySetReady`·`PartySetAttributes` | 준비 표시, 자기 속성(역할, 맵 선택 등) |
| `PartyResume` | 파티 증서(13.3절 — 재시작 뒤 복원) |
| `QueueJoin` | 대기열 이름(최대 4개), 요청 속성, 지역별 ping, 대기 증명(있으면 — 13.3절). 파티장만 보낸다 |
| `QueueLeave` | 요청 ID. 파티원 누구나. `Queued`에서만 통한다 |
| `MatchAccept` | 제안 ID, 수락·거절(12.6절) |
| `RejoinAccept` | 매치 ID, 수락·거절(12.9절) |
| `SessionFind`·`SessionJoin`·`SessionJoinByCode` | 12.11절 |
| `SessionCreate`·`SessionClose` | 12.12절 |
| `RegionPing` | 지역별 ping 갱신 |

`NetMatch` → 클라이언트:

| 메시지 | 내용 |
| --- | --- |
| `MatchWelcome`·`MatchRejected` | 12.2절. 거절 사유(프로토콜 불일치, 증명 실패, 벌점 중 등) |
| `PartyState` | 파티 ID, 구성 순번, 구성원(파티 안 번호·표시 이름·준비·속성), 파티장, 파티 증서. 바뀔 때마다 전체를 보낸다 |
| `QueueStatus` | 요청 ID, 상태, 기다린 시간, 예상 대기(최근 성사 요청의 중앙값), 지금 허용 폭 단계, 대기 증명. 5 s마다와 상태가 바뀔 때 |
| `MatchProposed` | 제안 ID, 수락 확인 요청과 시한 |
| `MatchAssigned` | 매치 ID, 세션 정보(`NetSessionInfo` — 주소, 서버 공개키), 승인 토큰, 팀·자리 |
| `MatchFailed` | 요청 ID, 사유(취소, 수락 실패, 배정 실패, 대기 상한, 빌드 불일치 등)와 다시 대기열에 들어갔는지 |
| `MatchRejoinOffer` | 매치 ID, 시한(12.9절) |
| `SessionFound`·`SessionJoined`·`SessionJoinFailed` | 12.11절. 실패 사유(없음, 찼음, 아직 열리지 않음, 닫혔음, 코드 시도 초과) |
| `SessionCreated`·`SessionCreateFailed` | 12.12절 |
| `MatchGoodbye` | 계획된 종료 예고와 다시 붙을 시각(13.3절) |

- 요청·제안·매치를 가리키는 메시지는 **그 ID를 싣는다**. ID가 지금 것과 다른 메시지는 버리고 센다(`stale_message`). 시한 직후에 도착한 옛 `MatchAccept`가 새 제안의 수락으로 읽히지 않는다.
- **파티**는 `NetMatch`의 메모리에만 있다. 혼자인 플레이어는 크기 1인 파티로 다룬다. 파티원 모두가 연결돼 있고 준비 표시를 했고 빌드 묶음이 같아야 `QueueJoin`이 받아들여진다. 아니면 누가 어떤 이유로 막는지 문구에 든다. 진행 중 매치의 명단에 든 계정이 있는 파티는 대기열에 들 수 없다(그 계정은 재참가 대상이다 — 12.9절).
- 파티장이 나가거나 `member_grace`를 넘겨 끊기면 가장 먼저 든 구성원이 파티장이 된다.
- **매치 요청** 하나는 파티 하나다: 요청 ID, 구성원(계정, 평점 — 서버가 저장소에서 읽은 값, 역할 후보), 대기열 목록, 속성, 지역별 ping, 빌드 묶음, 들어온 시각. 파티는 한 팀에 함께 들어가고 나뉘지 않는다. 어느 지역도 자기 `ping.max_ms` 안에 들지 않는 요청은 `QueueJoin`에서 거절한다(`NoRegion` — 영원히 잡히지 않는 요청을 받지 않는다).
- 상태: `Queued → Proposed → Assigning → Assigned → Closed`. 옆길은 `Cancelled`(취소·파티 변화·연결 끊김), `Failed`(대기 상한 포함). 수락 확인이 없으면 `Proposed`를 건너뛴다. 구성원이 모두 게임 서버에 붙었거나 명단에서 빠졌으면 `Closed`다.
- **상태별 파티 조작.**

| 상태 | `QueueLeave` | `PartyLeave`·끊김(`member_grace` 초과) | `PartyKick`·`PartyJoin`·`PartyPromote` |
| --- | --- | --- | --- |
| `Queued` | 요청 취소 | 요청을 취소하고 파티에 알린다 | 요청을 취소한다 |
| `Proposed` | 거절 | 그 제안의 거절로 친다(12.6절) | 거절 |
| `Assigning` | 거절 | 그 구성원만 명단에서 뺀다(`HostRosterRemove`). 매치는 진행한다 | 거절 |
| `Assigned` 뒤 | 해당 없음 | 파티에서만 빠진다. 매치 명단은 그대로다 | 받는다(매치와 무관) |

- 연결이 끊긴 구성원은 `net.match.member_grace`(기본 20 s) 동안 기다린다(재접속으로 이어받을 수 있게).
- 여러 대기열에 든 요청은 어느 하나에서 성사되면 그 순간 나머지 분할의 색인에서 빠진다(12.5절 1).

## 12.5 매치 구성

matcher는 `net.match.cycle_ms`(기본 500 ms)마다 한 주기를 돈다. **입력(주기 시작 때의 요청 집합, 가상 시각, 정의, 이어 갈 자리)이 같으면 출력이 같은 순수 함수다(NWD47).** 난수와 실제 시계를 쓰지 않는다. 모의 실행과 시험이 여기에 기댄다.

1. **분할.** 요청을 (대기열, 빌드 묶음)으로 나눈다. 분할은 **정의 파일의 대기열 순서, 그 안에서 빌드 묶음 해시 순서**로 처리한다. 분할마다 평점 순으로 정렬한 색인과, (역할, 파티 크기)별 보조 색인을 유지한다. 한 분할에서 묶인 요청은 바로 다른 분할의 색인에서 빠지므로 한 요청이 두 매치에 들지 않는다.
2. **보충 먼저.** 그 분할의 열린 보충(12.9절)을 오래된 순으로 처리한다(아래 "보충의 매치 구성").
3. **anchor.** 아직 묶이지 않은 요청 가운데 **다시 볼 것**만 오래 기다린 순으로 하나씩 anchor로 삼는다. 다시 볼 요청은 새로 들어온 것, 허용 폭 단계가 오른 것, 자기 폭 안의 평점 구간에 요청이 새로 든 것이다(색인의 평점 구간마다 든 순번을 두고 anchor의 마지막 평가 순번과 견준다). 조건이 그대로인 anchor를 주기마다 다시 평가하지 않는다.
4. **후보.** anchor 평점에서 가까운 순으로 색인을 훑어 최대 `net.match.candidates_max`(기본 256)개를 모은다. 평점 조건은 `|후보 − anchor| ≤ W`이고 `|후보 − anchor| ≤ max(후보의 지금 폭, pull_max)`다. `W = min(max, anchor의 폭 + anchor의 sigma × net.match.rating.sigma_window)`다. 벌점 중이거나 다른 제안에 묶인 요청은 뺀다.
5. **채우기.** 구성 중인 매치는 **집합 상태**를 갖는다: 공통 지역 집합(모든 구성원이 그 지역에서 자기 허용 ping 안 — anchor는 자기 지금 폭, 후보는 `max(자기 지금 폭, pull_max_ms)`), 규칙별 상태(`equal`의 값, `difference`의 최솟값·최댓값, `overlap`의 교집합, `distinct`의 쓴 값 집합, 사용자 규칙의 상태), 팀별 남은 자리와 역할 자리. anchor로 시작한다. 후보를 가까운 순(같으면 오래 기다린 순, 그다음 요청 ID 순)으로 하나씩 보고, **넣은 뒤에도 집합 상태가 성립하면** 넣는다: 공통 지역이 남고, 모든 규칙이 성립하고, 파티가 통째로 들어갈 팀이 있고(자리가 남은 팀 가운데 평점 합이 가장 낮은 팀부터 본다), 그 팀의 역할 짝짓기가 된다(팀 크기가 작아 증가 경로 탐색으로 충분하다). 아니면 걸린 조건을 세고 건너뛴다.
   - **결핍 채우기.** 후보를 다 봤는데 자리가 남으면, 남은 자리가 요구하는 (역할, 파티 크기)의 보조 색인에서 같은 평점 조건으로 후보를 더 모아 이어서 넣는다. 가까운 256개 안에 필요한 역할이나 맞는 크기의 파티가 없어서 같은 실패를 되풀이하지 않는다.
   - **되돌림.** 그래도 남으면 마지막에 넣은 파티(anchor 제외)를 빼고 그 파티를 이번 평가에서 금지한 뒤 이어 간다. 상한 `net.match.backtrack_steps`(기본 16). 파티 크기가 4·4·2처럼 어긋나 탐욕 채우기가 막히는 경우를 푼다.
6. **균형과 판정.** 다 찼으면 팀 사이에서 파티 단위 교환을 시도해 팀 평점 차를 줄인다(교환 뒤에도 역할 짝짓기가 성립해야 한다. 반복 상한 `net.match.balance_steps`, 기본 64). 팀 평점 차가 anchor의 `team_gap` 폭 안이면 성사다. 아니면 이 anchor는 실패다.
7. **부분 시작.** 정원이 차지 않았어도 `partial.after_seconds`를 넘긴 anchor는 `min_players` 이상이고 팀 크기가 같게 나뉘면 성사시킨다.
8. **지역.** 성사된 매치의 지역은 공통 지역 집합에서 구성원 ping의 최댓값이 가장 낮은 곳이다(같으면 지역 이름순). 그 지역에 host를 구하지 못하면 집합 안의 다음 지역으로 간다(12.7절).

- 실패한 anchor가 잡았던 후보는 놓는다. 같은 주기의 다음 anchor가 쓸 수 있다.
- **허용 폭은 anchor의 것을 쓴다(NWD48).** 양쪽 폭을 모두 요구하면 막 들어온 요청의 좁은 폭 때문에 평점이 외진 요청이 끝없이 밀린다. 대신 막 들어온 요청이 오래 기다린 요청의 넓은 폭에 끌려가고, 그 한계가 `pull_max`·`pull_max_ms`다(기본은 `max` — 한계 없음). 끌려가는 쪽의 품질을 지키려면 이 값을 `max`보다 작게 준다.
- **보장하는 것.** 매치의 모든 구성원은 anchor 평점에서 `W` 안에 있다(구성원끼리는 `2W`까지 벌어질 수 있다). 공통 지역과 규칙은 구성원 전체에 대해 성립한다(쌍마다가 아니라 집합으로 본다 — `overlap`은 쌍마다 겹쳐도 전원의 교집합이 빌 수 있다).
- **진행.** 폭 안에 빈 자리 수만큼의 1인 요청이 있고 그들이 지역·규칙·역할을 만족하면 그 anchor는 그 주기에 성사된다(결핍 채우기가 찾는다). 그 밖의 조합은 되돌림 상한 안에서 찾는 데까지 찾는다. 끝내 잡히지 않는 요청은 `max_wait_seconds`에서 `MatchFailed(Timeout)`으로 끝난다.
- `rules`의 종류: `equal`(속성 값이 같다), `difference`(숫자 속성의 최댓값과 최솟값의 차가 `max` 이하), `overlap`(목록 속성의 교집합이 `min`개 이상 — 맵 선택. 성사된 매치에는 교집합이 실린다), `distinct`(값이 서로 달라야 한다). 종류마다 대기 시간에 따른 완화(`relax_after_seconds` — anchor의 대기 시간으로 본다)를 줄 수 있다.
- **사용자 규칙**: `MatchRule` 인터페이스(`Begin(anchor) → 상태`, `CanAdd(상태, 후보)`, `Add(상태, 후보)`, `Adjust(매치)`)를 구현한 C++ 모듈을 게임 프로젝트의 `NetMatch` 변형이 링크하고 정의에서 `kind: "custom", name: …`으로 쓴다. 상태는 고정 크기 값이고 규칙은 순수 함수여야 한다. Sparks 스크립트를 `NetMatch`에 싣는 길은 두지 않는다.
- **보충의 매치 구성.** 보충 항목은 가상 anchor다: 기준 평점은 빈 자리가 난 팀의 남은 구성원 평균(`NetMatch`가 명단에서 계산한다), 대기 시간은 보충이 열린 뒤의 시간, 공통 지역 집합은 그 host의 지역 하나, 규칙 상태는 명단에 남은 구성원의 속성으로 채운 것이다. 4·5단계를 빈 자리에만 적용하고 6단계(교환과 팀 평점 차 판정)는 하지 않는다. 후보는 `allow_backfill`이 참인 요청뿐이다.
- **품질 점수**(0–1): 평점 폭 ÷ `window.max`, 팀 평점 차 ÷ `team_gap.max`, 최대 ping ÷ `ping.max_ms`, 가장 오래 기다린 시간 ÷ `max_wait_seconds`(0이면 600 s)의 가중 평균을 1에서 뺀 것이다. 판정에는 쓰지 않고 기록과 통계에만 쓴다.
- matcher는 요청마다 **마지막 평가 요약**을 남긴다(고정 크기): anchor였는지, 후보 수, 조건별로 걸러진 수, 가장 가까웠던 후보와 걸린 조건, 그때의 허용 폭. `net.match.why`(13.5절)가 읽는다.
- **예산은 작업 단위로 센다.** 주기 하나의 상한은 후보 검사 `net.match.cycle_work`(기본 200,000)회다. 넘으면 남은 anchor를 다음 주기로 넘기고 센다(`cycle.overrun`). 이어 갈 자리(분할과 anchor 위치)는 matcher 상태의 일부라 입력과 출력에 든다. 시간(`cycle.ms`)은 경보로만 본다(`net.match.cycle_warn_ms`, 기본 50). 기기 속도가 달라도 출력이 같다.
- **주기 중의 변화.** 주기는 서비스 loop 여러 번에 걸쳐 조각으로 돈다(13.4절). 그사이 들어온 `QueueJoin`·취소는 모았다가 주기 끝에 반영한다. 그 주기에 묶인 요청이 취소돼 있었으면 그 매치를 풀고 나머지 요청을 들어온 시각 그대로 `Queued`로 돌린다(벌점 없음).

## 12.6 수락 확인

`accept_seconds`가 0보다 큰 대기열에만 있다.

- 성사된 매치의 구성원 모두에게 `MatchProposed`(제안 ID)를 보낸다. 모두 `MatchAccept(제안 ID, true)`를 보내면 배정으로 넘어간다.
- 거절하거나 시한을 넘긴 구성원의 **파티**는 대기열에서 빠지고 벌점을 받는다(13.2절). 나머지 요청은 들어온 시각을 유지한 채 `Queued`로 돌아간다.
- 수락을 기다리는 요청은 다른 매치의 후보가 되지 않는다.

## 12.7 게임 서버 배정

**host 목록.** 전용 게임 서버는 시작하면 `MatchHostAgent`로 `NetMatch`에 붙는다.

| 메시지 | 방향 | 내용 |
| --- | --- | --- |
| `HostRegister` | host → | host 인증서, 이 연결의 handshake 해시에 대한 host 키 서명, 지역, 빌드 묶음, 세션 정보(주소, 서버 공개키), 정원, 지금 상태. 재등록이면 진행 중인 매치마다 배정 증서·접속한 계정·열린 보충 |
| `HostRegistered` | → host | host ID, `NetMatch` 시각, 서명 공개키 목록(12.8절), heartbeat 간격 |
| `HostHeartbeat`·`HostHeartbeatAck` | host ↔ | 상태, 인원, tick 넘침 수. 5 s마다. 답은 `NetMatch` 시각 |
| `HostAssign` | → host | 매치 ID, 대기열, 월드와 옵션, 명단(계정·표시 이름·팀·자리·파티·평점·속성), 규칙의 교집합 값, **배정 증서**. 방이면 12.12절의 내용과 방 증서 |
| `HostAssignResult` | host → | 준비됨 또는 실패 사유 |
| `HostAssignCancel` | → host | 그 매치를 접는다. host는 월드를 닫고 `HostMatchEnded`로 답한다 |
| `HostRosterAdd`·`HostRosterAck`·`HostRosterRemove` | ↔ | 더한 구성원(추가 증서 포함)과 host의 확인, 뺀 구성원 |
| `HostPlayerJoined`·`HostPlayerLeft` | host → | 명단의 계정이 접속(잰 RTT 포함)·이탈. 방이면 드나든 계정 모두 |
| `HostBackfillOpen`·`HostBackfillClose` | host → | 12.9절 |
| `HostMatchResult`·`HostMatchResultAck` | host ↔ | 팀 순위, 중도 이탈 표시, 게임 정의 통계, 배정 증서. 답은 저장소에 내린 뒤에 보낸다 |
| `HostMatchEnded` | host → | 다음 상태(`Ready`로 돌아감, 또는 종료)와 끝난 사유(정상·취소) |
| `SessionAdvertise`·`SessionAdvertised`·`SessionUnadvertise` | host ↔ | 12.11절 |

- **host 신원(NWD53).** fleet 키는 host마다 **host 인증서**를 서명하는 데만 쓴다: `fleet ‖ host 이름 ‖ host 서명 공개키 ‖ 권한(Match·Listing) ‖ 만료 ‖ fleet 키 서명`. `match-cert issue`가 만든다. host는 자기 비밀키(`--host-key`)로 그 연결의 handshake 해시에 서명한다(다른 연결에서 재생되지 않는다). `NetMatch` 설정(`--fleets`)은 fleet마다 공개키, host 수 상한, 폐기한 host 이름 목록을 둔다. 게임 서버 한 대가 탈취돼도 그 host만 폐기하면 되고 host를 마음대로 늘리지 못한다. 개발용은 공유 비밀(`--dev-key`)이다.
- **배정 증서.** `HostAssign`은 `NetMatch` 서명 키로 서명한 `매치 ID ‖ 명단 해시 ‖ host 서명 공개키 해시 ‖ 대기열 ‖ rated ‖ 발급 시각`을 준다. `HostRosterAdd`는 `매치 ID ‖ 계정 ‖ 팀·자리`의 추가 증서를 준다. **재등록 때 신고하는 진행 중 매치와 `HostMatchResult`는 증서가 있어야 받는다.** `NetMatch`의 메모리가 비어도(재시작 뒤) host의 자기 신고만으로 매치나 결과가 생기지 않는다. 증서 없는 신고는 버리고 센다(`host.claim_rejected`).
- host 상태: `Starting → Ready → Reserved → InMatch → Draining`. 옆길은 `Suspect`(배정에 답하지 않았다), `Lost`(heartbeat가 `net.match.host_timeout`, 기본 15 s 동안 없다), `Gone`(제거).
  - `HostAssign`을 **보내는 순간** `Reserved`다. 답을 기다리는 동안 다른 매치가 같은 host를 고르지 못한다.
  - `net.match.assign_timeout`(기본 20 s) 안에 `HostAssignResult`가 없으면 `HostAssignCancel`을 보내고 그 host를 `Suspect`로 둔다(`net.match.host.suspect_seconds`, 기본 60 s 동안 배정하지 않는다. 그 뒤 heartbeat가 정상이고 `HostMatchEnded`가 왔으면 `Ready`). 매치는 다른 host로 다시 한다(`net.match.assign_retries`, 기본 2회).
  - `Lost`는 `net.match.host.lost_grace`(기본 60 s) 동안 둔다. 그 안에 재등록하면 신고한 상태와 증서로 맞춘다. 넘기면 `Gone`이다: 그 host의 진행 중 매치를 닫고(재참가 제안과 보충을 멈춘다) 명단을 놓는다. 그 뒤에 같은 host가 증서를 들고 재등록하면 매치를 되살려 결과를 받는다.
  - `Draining`은 운영자가 내리려는 host다(지금 매치가 끝나면 종료, 새 배정 없음. 방은 12.12절).
- **배정**: 성사된 매치의 지역·fleet·빌드 묶음이 맞는 `Ready` host 가운데 가장 오래 쉰 것을 고른다(최근 heartbeat의 tick 넘침 비율이 `net.match.host.overrun_exclude`를 넘는 host는 뒤로 미룬다) → `HostAssign` → host가 월드를 열고 명단을 `NetAuthMatch`에 넘긴 뒤 `HostAssignResult` → 구성원에게 `MatchAssigned`.
- `Assigning` 전체의 시한은 `net.match.alloc_wait`(기본 30 s)다(host가 없어 기다리는 시간과 다시 하는 시간을 합친다). 넘기면 매치를 풀고 요청을 들어온 시각 그대로 `Queued`로 돌린다(`alloc.failed`).
- `MatchAssigned`를 받고 `net.match.join_timeout`(기본 60 s) 안에 접속하지 않은 구성원은 명단에서 뺀다(`HostRosterRemove`). **벌점은 그 host가 살아 있고 같은 매치의 다른 구성원이 하나라도 접속했을 때만 준다**(host가 죽어 아무도 못 들어간 경우를 벌하지 않는다).
- 시작할 때 접속한 인원이 `min_players`보다 적으면 host는 매치를 취소한다(`HostMatchEnded(취소)`). 결과와 평점이 없고 접속한 구성원의 요청은 들어온 시각 그대로 `Queued`로 돌아간다.

**host가 없을 때.**

```cpp
class MatchHostAllocator {   // NetMatchService/MatchHostAllocator.h
public:
    virtual void Request(const MatchHostRequest& request, MatchHostAllocSink& sink) noexcept = 0;   // fleet, 지역, 빌드 묶음
    virtual void Release(MatchHostId host) noexcept = 0;
};
```

- `Registered`(기본): 아무것도 띄우지 않는다. 등록된 host가 `Ready`가 되기를 기다린다.
- `LocalProcess`: `NetMatch`가 같은 기기에서 서버 실행 파일을 띄운다. 설정은 빌드 묶음별 명령줄 템플릿, port 범위, 동시 실행 상한이다. 띄운 프로세스는 `HostRegister`로 돌아온다. 개발과 소규모 자체 운영용이다.
- 여러 기기의 fleet을 늘리고 줄이는 일은 외부 도구(Agones 같은 게임 서버 orchestrator)를 감싼 구현 자리다(NWD50).

## 12.8 승인 토큰

`NetMatch`는 서명 키(Ed25519)를 하나 갖는다(`--signing-key`). 전송용 서버 키와는 다른 키다.

- **승인 토큰**(5.4절): `키 ID ‖ 종류(Match·Session) ‖ 매치 ID 또는 세션 ID(16) ‖ 계정 ID(16) ‖ 표시 이름(32 byte까지) ‖ 팀·자리 ‖ flags ‖ audience(게임 서버 공개키의 해시) ‖ 발급 시각 ‖ 만료(발급 + 90 s) ‖ 난수(16) ‖ 서명`. 게임 서버의 `NetAuthMatch`(`NetAuthProvider` 구현)가 검증한다: 서명, 만료(`NetMatch` 시각 기준 — 12.1절), audience가 자기 키인지, 난수를 처음 보는지, 그리고 종류가 `Match`면 계정이 그 매치의 명단에 있는지(`HostAssign`·`HostRosterAdd`), `Session`이면 세션 ID가 자기 세션인지, 방이 아직 `WaitingCreator`면 만든 계정인지(12.12절). 외부 호출이 없다. `NetAuthResult`의 표시 이름은 토큰의 것이다.
- 재접속(5.7절)은 게임 서버의 재접속 토큰으로 한다. 승인 토큰은 처음 들어갈 때와 재참가(12.9절)에만 쓴다.
- 키 교체: 토큰·증서에 키 ID가 든다. 검증하는 쪽은 공개키를 둘(지금 것과 직전 것)까지 받는다(게임 서버는 `HostRegistered`로 받는다). 교체는 새 키 배포 → `NetMatch` 전환 → 옛 키 제거 순이다.
- 서명 키가 새면 누구나 임의 계정의 토큰을 만들 수 있다. 키 파일 권한 검사를 시작 때 한다(다른 사용자가 읽을 수 있으면 경고).
- **가림.** 증명, 재개 토큰, 승인 토큰, 대기 증명, 파티 증서가 든 메시지는 종류의 표에 비밀로 적는다. 패킷 캡처(ring, 자동 dump 포함)는 그 메시지의 내용을 모두 지운다(7.64절). 로그에는 그 값을 적지 않는다.

## 12.9 보충과 재참가

진행 중 매치의 **자리는 `NetMatch`가 주인이다.** 한 자리에 두 사람이 배정되지 않게 보충·재참가·재접속을 한 곳에서 가른다.

- **보충.** 진행 중인 매치에 빈 자리가 나면 host가 `HostBackfillOpen`(팀별 빈 자리와 역할, 남은 시간)을 보낸다. host는 5.7절의 재접속 창이 끝난 자리만 연다(`MatchHostAgent::OpenBackfill`이 "연결 끊김" 상태의 자리를 빼 준다 — 돌아올 플레이어의 자리를 남에게 주지 않는다). `NetMatch`는 그 분할에 보충 항목을 만들고 matcher가 먼저 채운다(12.5절). 채워지면 host에 `HostRosterAdd`를 보내고 **`HostRosterAck`를 받은 뒤에** 구성원에게 `MatchAssigned`를 보낸다(명단에 오르기 전에 토큰이 먼저 도착해 거절되지 않는다). 정의의 `until_seconds`가 지나거나 host가 `HostBackfillClose`를 보내면 닫는다.
- 진행 중 매치에 들어가기 싫은 요청은 속성 `allow_backfill: false`를 싣는다(대기열 기본값은 참).
- **재참가.** `rejoin: true`인 대기열의 매치에서 나간 계정이 `NetMatch`에 붙어 있거나 다시 붙으면(게임이 죽었다 켜진 경우 등 5.7절의 창이 지난 뒤) `MatchRejoinOffer`를 보낸다. 제안하는 동안 그 자리는 **예약**되고 보충 항목의 빈 자리에서 빠진다(`net.match.rejoin_offer_seconds`, 기본 30 s). `RejoinAccept(true)`면 `HostRosterAdd` → `HostRosterAck` → 새 승인 토큰의 `MatchAssigned` 순이다. 거절·시한이면 자리를 보충에 돌려준다. host가 `HostMatchEnded`를 보내기 전까지다. 그 자리가 보충으로 이미 찼거나, 그 계정이 배정 뒤 미접속으로 명단에서 빠졌으면 제안하지 않는다.

## 12.10 평점

- 계정마다 평점 묶음(`rating.pool` 이름별)에 `mu`·`sigma`·판수·마지막 판 시각을 둔다. 새 계정은 `mu` 25, `sigma` 25/3이다(`net.match.rating.initial_mu`·`initial_sigma`).
- 갱신식은 Weng–Lin의 Bayesian 근사(Plackett–Luce 모형)다(NWD49). 팀이 둘보다 많은 순위 결과를 다루고, 수식이 닫힌 형태라 수치 적분이 없다(R. C. Weng, C.-J. Lin, "A Bayesian Approximation Method for Online Ranking", JMLR 12, 2011). `NetMatchService`에 직접 구현한다. 연산은 `DeterministicMath`로 해서 Windows와 Linux의 결과가 같다.
- matcher가 쓰는 값: 구성원은 `mu`, 파티는 정의의 `party`(`average` 또는 `max`)에 구성원 수에 따른 가산(`party_bonus`)을 더한 값, 팀은 구성원 `mu`의 합이다. 판수가 적어 `sigma`가 큰 anchor는 그만큼 폭을 넓게 본다(12.5절 4 — `max`를 넘지는 않는다).
- **갱신은 그 매치를 배정받은 전용 서버의 `HostMatchResult`로만 한다(NWD54).** 배정 증서가 맞아야 하고(12.7절) 결과의 계정이 증서와 추가 증서의 명단에 있어야 한다. 플레이어가 연 방(12.12절)과 `rated: false` 대기열은 갱신하지 않는다. 클라이언트가 보낸 평점이나 결과는 어디에도 쓰지 않는다.
- **한 번만, 빠짐없이.** 결과는 저장소의 `ApplyMatchResult`가 매치 ID와 함께 원자적으로 반영한다. 같은 매치 ID가 다시 오면 저장소가 `AlreadyApplied`를 돌려주고 값은 바뀌지 않는다. `NetMatch`는 반영(또는 `AlreadyApplied`)이 디스크에 내려간 뒤에 `HostMatchResultAck`를 보내고, host는 그 답을 받을 때까지 결과를 붙잡고 다시 보낸다(상한 `net.match.host.result_hold`, 기본 1 h). 답이 가기 전에 어느 쪽이 죽어도 결과가 없어지거나 두 번 들어가지 않는다. 결과 처리는 **한 줄로 순서대로** 한다(읽기 → 계산 → 반영이 끝나야 다음 결과). 같은 계정이 든 두 결과의 갱신이 겹쳐 하나가 사라지지 않는다.
- 중도 이탈로 표시된 구성원은 벌점을 받고, 평점은 "실제 결과로 계산한 변화"와 "자기 팀이 꼴찌였다고 보고 계산한 변화" 가운데 낮은 쪽을 받는다. 팀의 나머지는 실제 결과대로다. 보충으로 들어온 구성원은 `net.match.rating.backfill_min_share`(기본 0.5)보다 적게 뛰었으면 그 판의 갱신에서 뺀다. 인원이 모자란 채 시작한 매치(12.7절의 취소 기준은 넘은 것)는 실제 인원의 팀 평점으로 계산한다.
- 오래 쉰 계정은 `sigma`가 하루에 `net.match.rating.sigma_per_day`만큼 늘어난다(처음 값까지).
- 화면에 보일 등급은 게임이 정한다. `MatchClient`는 `mu`·`sigma`만 준다.

**저장소.**

```cpp
class MatchStore {   // NetMatchService/MatchStore.h
public:
    virtual void LoadPlayers(Span<const PlayerAccountId> accounts, MatchPlayerSink& sink) noexcept = 0;   // 평점 묶음, 벌점, 속성, 지역별 실측 ping
    virtual void SavePenalty(const MatchPenaltyRecord& record, MatchStoreSink& sink) noexcept = 0;
    virtual void AppendFormed(const MatchRecord& record) noexcept = 0;                                    // 성사 때(13.5절)
    virtual void ApplyMatchResult(MatchId match, const MatchResultRecord& result,
                                  Span<const MatchPlayerRecord> players, MatchStoreSink& sink) noexcept = 0;   // 원자적·멱등
    virtual void LoadServerState(MatchServerStateSink& sink) noexcept = 0;                                // 저장 비밀, 부팅 번호, 살아 있음 시각
    virtual void SaveServerState(const MatchServerState& state, MatchStoreSink& sink) noexcept = 0;
};
```

- 내장: `Memory`(시험·개발), `File`(한 프로세스용. 추가 전용 기록 파일 + 주기적 snapshot. 기록을 디스크에 내린 뒤에 갱신을 확정으로 본다). 외부 DB는 구현 자리다. 반영한 매치 ID는 `result_hold`의 두 배 동안 기억한다.
- 저장소 호출은 worker에서 돈다. 실패하면 갱신을 메모리에 붙잡고 다시 시도하며 센다(`store.errors`). 평점을 읽지 못한 계정은 대기열에 넣지 않는다(기본값으로 넣으면 고수가 초보 매치에 들어간다).

## 12.11 세션 목록과 참가 코드

커스텀 게임과 커뮤니티 서버용이다. `NetSessionProvider`(5.9절)의 내장 구현 `NetSessionMatch`가 `MatchClient`·`MatchHostAgent`를 통해 한다.

- **광고**: 전용 서버는 host 연결로 `SessionAdvertise`(`NetSessionInfo`: 이름, 월드, 인원·정원, 빌드 묶음, 게임 정의 속성, 비밀번호 여부)를 보내고 `SessionAdvertised`(세션 ID)를 받는다. 이름과 속성의 길이는 상태 질의(5.9절)와 같다. 세션 ID는 `NetMatch`가 준다. 배정받은 방(12.12절)의 host만 배정의 ID를 싣고, `NetMatch`는 그 host에 배정한 ID일 때만 받는다. 남의 세션을 사칭할 수 없다. 30 s마다 갱신하고 90 s 동안 없으면 목록에서 뺀다. 닫을 때는 `SessionUnadvertise`로 바로 내린다.
- **광고만 하는 서버의 자격.** host 인증서의 권한이 `Listing`뿐인 서버는 세션 광고만 할 수 있다. 배정을 받지 못하고 결과를 보고하지 못한다. 커뮤니티 서버 운영자에게는 이 인증서를 준다(fleet 키나 `Match` 권한을 주지 않는다). 이 서버에 주는 토큰의 계정 ID는 서버마다 다른 가명(`HMAC(저장 비밀, fleet ‖ host 이름 ‖ 계정 ID)` 앞 16 byte)이다. 이 서버의 `HostPlayerJoined`는 받지 않는다(실측 ping을 꾸밀 수 있다 — 13.1절).
- **찾기**: `SessionFind`(속성 조건 — 같음·범위, 지역, 빈 자리 있음, 이름 앞부분)에 결과를 50개씩, 메시지 상한(13.2절)에 닿으면 나눠서 준다. `Lost`인 host의 세션은 뺀다. 빌드 묶음이 다른 세션은 보이지 않는다. 정렬은 그 지역 ping, 인원 순이다.
- **참가**: `SessionJoin(세션 ID)`·`SessionJoinByCode(코드)` → 세션 정보와 종류 `Session`인 승인 토큰(12.8절 — 명단 검사가 없고 세션 ID와 audience로 묶인다). 비밀번호와 차단 목록은 게임 서버의 `ApproveJoin`(5.3절)이 본다. `NetMatch`는 비밀번호를 받지도 보관하지도 않는다.
- **참가 코드**: 목록에 올리지 않는 세션과 파티 초대에 쓴다. 8자(혼동되는 글자를 뺀 32종, 40 bit), 쓰는 동안만 유효하다. 세션·파티마다 유효한 코드는 하나다. 계정당 시도는 분당 5회다.
- 참가는 계정마다 한다. 파티를 통째로 옮기거나 자리를 잡아 두지 않는다. `Proposed`를 지난 요청이 있거나 진행 중 매치의 명단에 든 계정의 `SessionJoin`은 거절한다.
- 세션 목록의 세션은 matcher를 거치지 않는다. 평점을 갱신하지 않는다.

## 12.12 플레이어가 여는 방

방은 전용 서버에 열린다(NWD147). 플레이어의 기기는 서버가 되지 않는다. 방은 매치가 아니다: 명단·보충·재참가·벌점·평점이 없다.

**방의 종류.** 정의 파일의 `sessions` 목록이 정한다. 없는 종류·월드·옵션은 거절한다.

```json5
sessions: [{
  name: "custom",
  fleet: "custom",
  worlds: ["/Game/Maps/Arena", "/Game/Maps/Dock"],
  max_players: 16,                                   // 플레이어는 이보다 작게 고를 수 있다
  options: { mode: ["free", "teams"], bots: { min: 0, max: 8 } },
  ping_max_ms: 150,
  max_active: 200,                                   // 준비 중인 방부터 센다
  empty_close_seconds: 60,
  max_lifetime_seconds: 14400,                       // 반드시 적는다
}]
```

- 대기열과 fleet을 함께 쓰는 종류에 `max_active`가 없으면 정의 오류다. 한 fleet에서 host가 모자라면 기다리는 매치가 방보다 먼저다.

**상태.** `Creating → WaitingCreator → Open → Closed`. 상태는 `NetMatch`가 갖는다.

1. **만들기.** `SessionCreate`(요청 ID, 종류, 이름, 월드, 정원, 옵션, 목록에 올릴지, 지역별 ping). 요청 ID는 클라이언트가 뽑은 난수이고, 같은 ID가 다시 오면 지금 상태로 답한다. 한도를 넘으면 기다리지 않고 `SessionCreateFailed(TooMany)`다.
2. **host 고르기**(`Creating`). 만든 사람의 ping이 낮은 지역부터 본다. `ping_max_ms`를 넘는 지역은 뺀다. 그 host가 등록한 정원이 방의 정원 이상이어야 한다. 그 밖의 조건, 시한, 다시 하기, host가 없을 때의 기다림은 12.7절과 같다. 끝내 구하지 못하면 `SessionCreateFailed(NoHost)`다.
3. **배정.** `HostAssign`의 종류가 `Session`이다: 세션 ID, 참가 코드, 만든 계정, 이름, 월드와 옵션, 정원, 목록 여부, `empty_close_seconds`·`max_lifetime_seconds`, **방 증서**. 세션 ID와 코드는 이때 `NetMatch`가 정한다. host는 세션의 정원을 방의 것으로 바꾸고 월드를 연다.
4. **만든 사람 기다리기**(`WaitingCreator`). `HostAssignResult`가 오면 `SessionCreated`(요청 ID, 세션 정보, 참가 코드, 종류 `Session`인 승인 토큰)를 준다. 그동안 다른 계정의 `SessionJoin`·`SessionJoinByCode`에는 토큰을 주지 않고 `NotOpenYet`으로 답한다. host도 만든 계정이 아닌 토큰을 거절한다(토큰에 서명된 계정 ID로 본다).
5. **열림**(`Open`). 만든 사람의 `JoinAccepted`를 보내면 host가 `HostPlayerJoined`를 보내고 광고를 시작한다. 목록에 올리지 않는 방도 광고를 보내고(목록 여부 거짓) `NetMatch`가 찾기 결과에서만 뺀다. 방과 코드의 수명은 광고가 아니라 배정을 따른다.

**닫기.** 시한은 host만 센다. 둘이 세면 막 들어온 사람을 `NetMatch`가 내보내는 일이 생긴다. host는 까닭을 담은 `HostMatchEnded`로 닫는다.

| 까닭 | 조건 |
| --- | --- |
| 만든 사람이 오지 않음 | `HostAssignResult`를 보내고 `net.match.join_timeout` 안에 만든 사람이 붙지 않음 |
| 비었음 | 접속자가 `empty_close_seconds` 동안 하나도 없음. 승인을 기다리는 연결, 월드를 읽는 사람, 재접속을 기다리는 자리(5.7절)도 접속자로 센다 |
| 수명이 다함 | 연 지 `max_lifetime_seconds`가 지남. 5분 전에 게임에 알린다 |
| host를 내림 | host가 `Draining`이 되면 새 참가를 막고 게임에 알린 뒤 `net.match.session_drain_seconds`(기본 300)에 닫는다 |
| 닫으라고 함 | 만든 사람의 `SessionClose`(`NetMatch`가 `HostAssignCancel`을 보냄) 또는 게임의 `NetInstanceSubsystem::CloseSession` |
| 준비 중에 그만둠 | `Creating`에서 `SessionClose`가 오거나 만든 사람이 `member_grace`를 넘겨 끊김. 기다림을 멈추고 보낸 배정은 `HostAssignCancel`로 접는다 |
| host를 잃음 | host가 `Gone`이 됨. 코드와 한도를 놓는다. 나중에 방 증서를 들고 돌아오면 한도를 넘더라도 되살린다 |

**만든 사람.**

- 계정 하나가 열어 둔 방은 하나다. `Creating`부터 센다. 만들기는 계정당 분당 2회이고, 만들고 오지 않은 것은 13.2절의 벌점으로 세어 만들기를 늦춘다.
- 만든 사람이 나가면(재접속 창이 지난 `HostPlayerLeft`) 방은 남고, 그 계정의 한도에서 빠지고, `SessionClose` 권한도 없어진다. 방장을 넘기는 규칙은 게임이 정한다.
- `Creating`·`WaitingCreator`에서 끊겼다 다시 붙으면 `NetMatch`가 지금 상태를 다시 보낸다. `WaitingCreator`면 새 토큰의 `SessionCreated`다.

**대기열과의 관계.** 요청이 있는 계정은 방을 만들 수 없다. `Creating`·`WaitingCreator`인 계정이 든 파티의 `QueueJoin`은 거절한다. 열린 방 안에서는 대기열에 들 수 있고, 배정되면 클라이언트가 방을 나가 매치로 간다.

**비공개 방.** 방에는 비밀번호를 두지 않는다. 목록에 올리지 않은 방은 참가 코드로만 들어온다. 코드는 추측할 수 없고(12.11절) 비밀번호처럼 게임 서버까지 나를 일이 없다. 내보낸 사람이 코드로 다시 오는 것은 게임의 `ApproveJoin`이 막는다.

**방 증서.** `용도(방) ‖ 세션 ID ‖ 만든 계정 ‖ 종류 ‖ 정원 ‖ 목록 여부 ‖ 참가 코드 ‖ host 서명 공개키 해시 ‖ 발급 시각`을 `NetMatch`의 서명 키로 서명한 것이다. host는 재등록 때 증서와 지금 상태(만든 사람이 붙었는지·나갔는지, 접속한 계정)를 낸다. `NetMatch`는 그것으로 방·코드·한도를 되살린다. 재시작을 넘겨도 친구가 받은 코드가 그대로 통한다. 이 증서로는 `HostMatchResult`와 보충을 받지 않는다. 참가 코드는 비밀이다: 로그에 남기지 않고, 든 메시지의 종류를 비밀로 적는다(12.8·7.64절).
