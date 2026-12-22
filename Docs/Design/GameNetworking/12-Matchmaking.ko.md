# 12. 매치메이킹

[표지](README.ko.md)

플레이어와 파티를 대기열에서 모아 매치를 구성하고, 그 매치를 돌릴 게임 서버를 정해 접속 정보를 돌려주는 서버다. 자체 프로그램 `NetMatch`로 만든다(사용자 지시 2026-12-22). 4장의 "세션 backend"(ticket 발급)와 5.4절 승인 토큰의 발급자도 이 서버가 맡는다.

## 12.1 범위와 구성

범위:

- 신원 확인 접점, 파티, 대기열, 매치 구성, 수락 확인, 게임 서버 배정(전용 서버 fleet과 플레이어 호스팅), 진행 중 매치 보충, 실력 평점, 세션 목록(커스텀 게임)과 참가 코드.
- 승인 토큰(5.4절)과 rendezvous·relay ticket(4.2절)의 발급.
- 진단: 통계, 질의 명령, 요청 이력, 매치 기록, 모의 실행 도구, 봇(12.16절).

범위 밖:

- 계정 시스템(가입·로그인·결제). 계정이 누구인지는 `MatchIdentityProvider`가 증명을 받아 확인한다(12.2절).
- 친구 목록·presence·채팅. 파티 초대는 참가 코드로 한다.
- 서버 프로세스를 여러 기기에 띄우고 내리는 일(컨테이너 스케줄러 등). `MatchHostAllocator` 접점과 한 기기용 내장 실행기만 둔다(12.7절).
- `NetMatch` 여러 대가 한 인구를 나눠 처리하는 수평 확장. 첫 구현은 한 프로세스가 한 인구(여러 지역 포함)를 맡는다(12.15절).

```text
                    매치 요청·파티·세션 목록                 등록·배정·결과
 게임 클라이언트 ◄──────────────────────────► NetMatch ◄──────────────────────► 전용 게임 서버
 (MatchClient)        NetTransport 연결          │         NetTransport 연결    (MatchHostAgent)
        │                                        │ 서명: 승인 토큰, ticket
        │ 승인 토큰 제시(5.2절)                  ▼ (공개키만 배포)
        └──────────────► 게임 서버        NetRelay(rendezvous·relay, 4장)
```

모듈과 프로그램(2.1절에 더한다):

| 이름 | 자리 | 내용 |
| --- | --- | --- |
| `NetMatchClient` | `Runtime/` | 메시지 정의, 게임 쪽 `MatchClient`, 게임 서버 쪽 `MatchHostAgent`, 토큰 검증(`NetAuthMatch`). `NetTransport`·Crypto에 의존한다 |
| `NetMatchService` | `Developer/` | 서버 로직 전부: 연결 처리, 파티, 대기열, matcher, host 목록, 평점, 저장소, 질의. 엔진 없이 돈다(`NetTransport`까지만 의존) |
| `NetMatch` | `Programs/` | `NetMatchService`를 띄우는 실행 파일. Windows x64·Linux x64 |
| `match-sim` | `NetCommandlets` | 대기열 정의 모의 실행(12.16절) |

- **통신은 `NetTransport` 연결이다(NWD46).** 3장의 handshake·암호·신뢰 메시지·방어·캡처를 그대로 쓴다. 메시지는 모두 제어 흐름(3.6절)에 싣는다. 서버가 먼저 보내야 하는 알림(매치 성사, 파티 변화)이 많고, HTTP·TLS 구현을 따로 들일 필요가 없다. 복제·예측·`NetHost`는 쓰지 않는다.
- `NetMatch`의 서버 공개키는 프로젝트 설정(`net.match.server_key`)에 고정한다. 클라이언트와 게임 서버는 이 키로만 handshake한다(Noise NK — 서버가 증명된다).
- 서버 로직을 `Developer/` 모듈에 둔 것은 시험(`NetTestBed`), Tryout, 봇이 같은 프로세스에서 띄우기 위해서다(12.16절). 배포 구성의 게임 실행 파일에는 실리지 않는다.
- `NetMatch`의 인자: `--bind <주소>`, `--config <파일>`(이 장의 `net.match.*` CVar 값), `--queues <파일>`, `--server-key <파일>`(전송용), `--signing-key <파일>`(12.8절), `--identity dev|signed|<provider>`와 `--identity-key`, `--fleet-keys <파일>`, `--store memory|file:<폴더>`, `--allocator registered|local:<설정 파일>`, `--regions <파일>`, `--dev-key <키>`, `--metrics <statsd 주소>`, `--log-level`. 구성 오류(없는 키 파일, 형식이 틀린 정의)는 시작을 실패시킨다.
- 용어: 대기열에 든 단위는 **매치 요청**이다. ticket은 4장의 rendezvous·relay ticket만 가리킨다.

## 12.2 신원

```cpp
class MatchIdentityProvider {   // NetMatchService/MatchIdentityProvider.h
public:
    virtual void BeginVerify(Span<const uint8> credential, const MatchIdentityContext& context, MatchIdentitySink& sink) noexcept = 0;
};
struct MatchIdentity { PlayerAccountId account; String displayName; uint32 flags; /* Admin, Developer */ };
```

- 클라이언트는 연결 뒤 첫 메시지 `MatchHello`에 증명(credential)을 싣는다. `net.match.hello_timeout`(기본 5 s) 안에 오지 않거나 검증이 `net.match.identity_timeout`(기본 5 s)을 넘기면 닫는다. 그 전의 연결은 5.1절의 참가 전 한도와 같은 한도를 받는다.
- 내장 구현:
  - `Dev`: 이름만 받는다. 개발·LAN용이고 배포 구성의 `NetMatch`는 명시 인자(`--identity dev`) 없이는 쓰지 않는다.
  - `SignedToken`: 게임사의 계정 서버가 Ed25519로 서명한 `계정 ID(16) ‖ 표시 이름 ‖ flags ‖ audience(이 NetMatch의 키 ID) ‖ 만료 ‖ 난수`. `NetMatch`는 공개키만 갖는다(`--identity-key`). 쓴 난수는 만료까지 기억해 재사용을 거절한다.
  - 플랫폼 계정(Steam 등)은 provider 구현 자리다. 외부 호출이 필요하면 HTTP 요청 모듈을 쓴다.
- 계정 하나에 살아 있는 연결은 하나다. 같은 계정이 새로 붙으면 옛 연결을 `Superseded`로 닫고 파티·대기 상태를 새 연결이 이어받는다.
- `MatchWelcome`은 계정 ID, 서버 시각, 지역 목록(12.12절), 진행 중이던 매치가 있으면 재참가 제안(12.9절)을 준다.

## 12.3 대기열 정의

`NetMatch`가 시작할 때 읽는 JSON5 파일이다(`--queues <파일>`, 사람이 고치는 파일). `match.reload`로 다시 읽는다. 다시 읽을 때 형식 오류가 있으면 옛 정의를 유지하고 오류를 보고한다.

```json5
{
  queues: [{
    name: "ranked_5v5",
    teams: { count: 2, size: 5 },          // 개인전은 size 1, count N
    min_players: 10,                        // 이보다 적으면 시작하지 않는다
    party_max: 5,
    hosting: { kind: "dedicated", fleet: "main", world: "/Game/Maps/Arena", options: { mode: "ranked" } },
    rating: { pool: "ranked", window: { start: 2.0, per_second: 0.1, max: 8.0 }, team_gap: { start: 1.0, per_second: 0.05, max: 4.0 }, party: "average" },
    ping: { start_ms: 60, per_second_ms: 2, max_ms: 150 },
    roles: [{ name: "support", per_team: 1 }],                       // 선택
    rules: [{ kind: "overlap", attribute: "maps", min: 1 }],          // 선택(12.5절)
    accept_seconds: 0,                      // 0이면 수락 확인 없음(12.6절)
    partial: { after_seconds: 120 },        // 선택: min_players만 차도 시작
    backfill: { enabled: true, until_seconds: 300 },
    rated: true, rejoin: true,
  }],
}
```

- 값의 단위와 범위는 읽을 때 검사한다. 모르는 키는 오류다(조용히 무시하지 않는다).
- 빌드가 다른 플레이어는 섞이지 않는다. 매치 요청은 **빌드 묶음**(프로토콜 번호, 빌드 ID, schema 묶음 해시, 콘텐츠 manifest 해시 — 5.2절이 보는 넷)을 갖고, matcher는 묶음이 같은 요청끼리만 본다. 설정으로 끌 수 없다(붙어도 5.2절에서 거절된다).
- `window`·`team_gap`·`ping`은 기다린 시간에 따라 넓어지는 허용 폭이다: `min(max, start + per_second × 대기 초)`. 평점 단위는 12.10절의 `mu`다.
- 플레이어가 요청에 실을 수 있는 속성은 정의의 `rules`와 `roles`가 이름을 든 것뿐이다. 그 밖의 속성이 오면 요청을 거절한다.

## 12.4 파티와 매치 요청

클라이언트 → `NetMatch` 메시지(제어 흐름. 번호는 `NetMatchClient`의 메시지 표가 정한다):

| 메시지 | 내용 |
| --- | --- |
| `MatchHello` | 프로토콜 번호, 빌드 묶음, 증명, 플랫폼, 임시 서명 공개키(4.2절 ticket용) |
| `PartyCreate`·`PartyLeave`·`PartyKick`·`PartyPromote` | 파티 만들기·나가기·내보내기·장 넘기기 |
| `PartyInvite` | 참가 코드 요청(12.11절의 코드와 같은 기구, 유효 10분) |
| `PartyJoin` | 참가 코드 |
| `PartySetReady`·`PartySetAttributes` | 준비 표시, 자기 속성(역할, 맵 선택 등) |
| `QueueJoin` | 대기열 이름(최대 4개), 요청 속성, 지역별 ping, 대기 증명(있으면 — 12.14절). 파티장만 보낸다 |
| `QueueLeave` | 대기 취소. 파티원 누구나 |
| `MatchAccept` | 수락·거절(12.6절) |
| `SessionFind`·`SessionCreate`·`SessionJoin`·`SessionJoinByCode` | 12.11절 |
| `RegionPing` | 지역별 ping 갱신 |

`NetMatch` → 클라이언트:

| 메시지 | 내용 |
| --- | --- |
| `MatchWelcome`·`MatchRejected` | 12.2절. 거절 사유(프로토콜 불일치, 증명 실패, 벌점 중 등) |
| `PartyState` | 파티 ID, 구성원(표시 이름·준비·속성), 파티장. 바뀔 때마다 전체를 보낸다 |
| `QueueStatus` | 요청 상태, 기다린 시간, 예상 대기(최근 성사 요청의 중앙값), 지금 허용 폭 단계, 대기 증명. 5 s마다와 상태가 바뀔 때 |
| `MatchProposed` | 수락 확인 요청과 시한 |
| `MatchAssigned` | 매치 ID, 세션 정보(`NetSessionInfo` — 주소 또는 rendezvous·relay 주소와 ticket, 서버 공개키), 승인 토큰, 팀·자리 |
| `MatchFailed` | 사유(취소, 수락 실패, 배정 실패, 빌드 불일치 등)와 다시 대기열에 들어갔는지 |

- **파티**는 `NetMatch`의 메모리에만 있다. 혼자인 플레이어는 크기 1인 파티로 다룬다. 파티원 모두가 연결돼 있고 준비 표시를 했고 빌드 묶음이 같아야 `QueueJoin`이 받아들여진다. 아니면 누가 어떤 이유로 막는지 문구에 든다.
- **매치 요청** 하나는 파티 하나다: 요청 ID, 구성원(계정, 평점 — 서버가 저장소에서 읽은 값, 역할 후보), 대기열 목록, 속성, 지역별 ping, 빌드 묶음, 들어온 시각. 파티는 한 팀에 함께 들어가고 나뉘지 않는다.
- 상태: `Queued → Proposed → Assigning → Assigned → Closed`. 옆길은 `Cancelled`(취소·파티 변화·연결 끊김), `Failed`. 수락 확인이 없으면 `Proposed`를 건너뛴다.
- 대기 중 파티 구성이 바뀌면(나감·끊김) 요청을 취소하고 파티에 알린다. 연결이 끊긴 구성원은 `net.match.member_grace`(기본 20 s) 동안 기다렸다가 취소한다(재접속으로 이어받을 수 있게).
- 여러 대기열에 든 요청은 어느 하나에서 성사되면 나머지에서 빠진다.

## 12.5 매치 구성

matcher는 `net.match.cycle_ms`(기본 500 ms)마다 돈다. **입력(요청 집합, 지금 시각, 정의)이 같으면 출력이 같은 순수 함수다(NWD47).** 난수와 실제 시계를 쓰지 않는다. 모의 실행과 시험이 여기에 기댄다.

1. **분할.** 요청을 (대기열, 빌드 묶음)으로 나눈다. 분할마다 평점 순으로 정렬한 색인을 유지한다(요청이 들고 날 때 갱신).
2. **보충 먼저.** 그 분할의 열린 보충(12.9절)을 오래된 순으로 처리한다. 고정 구성원이 있는 매치로 보고 아래 4–6을 빈 자리에 적용한다.
3. **anchor.** 아직 묶이지 않은 요청을 오래 기다린 순으로 하나씩 anchor로 삼는다.
4. **후보.** anchor의 지금 허용 폭 안에 든 요청을 색인에서 모은다(상한 `net.match.candidates_max`, 기본 256 — 평점이 가까운 순). 후보 조건: 평점 차 ≤ anchor의 `window`, 공통 지역이 있고 그 지역의 ping이 각자의 지금 `ping` 폭 안, `rules`를 모두 만족, 벌점 중 아님.
5. **채우기.** 후보를 평점이 anchor에 가까운 순(같으면 오래 기다린 순, 그다음 요청 ID 순)으로 넣는다. 파티는 통째로 한 팀에 넣는다: 큰 파티부터, 자리가 남은 팀 가운데 평점 합이 가장 낮은 팀에. `roles`가 있으면 팀마다 역할 자리와 구성원의 역할 후보를 짝짓는다(팀 크기가 작아 증가 경로 탐색으로 충분하다). 짝이 안 맞는 후보는 건너뛴다.
6. **균형과 판정.** 다 찼으면 팀 사이에서 파티 단위 교환을 시도해 팀 평점 차를 줄인다(반복 상한 `net.match.balance_steps`, 기본 64). 팀 평점 차가 anchor의 `team_gap` 폭 안이면 성사다. 아니면 이 anchor를 이번 주기에 건너뛴다.
7. **부분 시작.** 정원이 차지 않았어도 `partial.after_seconds`를 넘긴 anchor는 `min_players` 이상이고 팀 크기가 같게 나뉘면 성사시킨다.
8. **지역.** 성사된 매치의 지역은 구성원 ping의 최댓값이 가장 낮은 공통 지역이다.

- **허용 폭은 anchor의 것을 쓴다(NWD48).** 양쪽 폭을 모두 요구하면 막 들어온 요청의 좁은 폭 때문에 평점이 외진 요청이 끝없이 밀린다. 대신 막 들어온 요청이 오래 기다린 요청의 넓은 폭에 끌려갈 수 있고, 그 한계는 정의의 `max`다.
- `rules`의 종류: `equal`(속성 값이 같다), `difference`(숫자 속성의 차가 `max` 이하), `overlap`(목록 속성의 겹침이 `min`개 이상 — 맵 선택. 성사된 매치에는 겹친 값들이 실린다), `distinct`(값이 서로 달라야 한다). 종류마다 대기 시간에 따른 완화(`relax_after_seconds`)를 줄 수 있다.
- **사용자 규칙**: `MatchRule` 인터페이스(`IsCompatible(a, b, context)`, `Adjust(match, context)`)를 구현한 C++ 모듈을 게임 프로젝트의 `NetMatch` 변형이 링크하고 정의에서 `kind: "custom", name: …`으로 쓴다. 규칙도 순수 함수여야 한다. Sparks 스크립트를 `NetMatch`에 싣는 길은 두지 않는다.
- **품질 점수**(0–1): 평점 폭, 팀 평점 차, 최대 ping, 기다린 시간을 정의의 `max`로 나눈 값의 가중 평균을 1에서 뺀 것이다. 판정에는 쓰지 않고 기록과 통계에만 쓴다.
- matcher는 요청마다 **마지막 평가 요약**을 남긴다(고정 크기): anchor였는지, 후보 수, 조건별로 걸러진 수, 가장 가까웠던 후보와 걸린 조건, 그때의 허용 폭. `match.why`(12.16절)가 읽는다.
- 주기 하나의 시간 상한은 `net.match.cycle_budget_ms`(기본 50)다. 넘으면 남은 anchor를 다음 주기로 넘기고 센다(`match.cycle.overrun`). 다음 주기는 넘긴 자리부터 잇는다(같은 요청이 계속 밀리지 않게).

## 12.6 수락 확인

`accept_seconds`가 0보다 큰 대기열에만 있다.

- 성사된 매치의 구성원 모두에게 `MatchProposed`를 보낸다. 모두 `MatchAccept(true)`를 보내면 배정으로 넘어간다.
- 거절하거나 시한을 넘긴 구성원의 **파티**는 대기열에서 빠지고 벌점을 받는다(12.13절). 나머지 요청은 들어온 시각을 유지한 채 `Queued`로 돌아간다.
- 수락을 기다리는 요청은 다른 매치의 후보가 되지 않는다.

## 12.7 게임 서버 배정

**host 목록.** 전용 게임 서버는 시작하면 `MatchHostAgent`로 `NetMatch`에 붙는다.

| 메시지 | 방향 | 내용 |
| --- | --- | --- |
| `HostRegister` | host → | fleet 이름, 증명(fleet 키로 서명한 `fleet ‖ 서버 공개키 ‖ 시각`), 지역, 빌드 묶음, 세션 정보(주소 또는 relay 전용 — 4.7절, 서버 공개키), 정원, 지금 상태와 진행 중인 매치(재등록 때) |
| `HostRegistered` | → host | host ID, 서버용 ticket(주소 숨김 모드 — 4.7절), heartbeat 간격 |
| `HostHeartbeat` | host → | 상태, 인원, tick 넘침 수. 5 s마다 |
| `HostAssign` | → host | 매치 ID, 대기열, 월드와 옵션, 명단(계정·팀·자리·파티·평점·속성), 겹친 규칙 값 |
| `HostAssignResult` | host → | 준비됨 또는 실패 사유 |
| `HostRosterAdd`·`HostRosterRemove` | → host | 보충으로 더한 구성원, 접속하지 않아 뺀 구성원 |
| `HostPlayerJoined`·`HostPlayerLeft` | host → | 명단의 계정이 접속·이탈 |
| `HostBackfillOpen`·`HostBackfillClose` | host → | 12.9절 |
| `HostMatchResult` | host → | 팀 순위, 중도 이탈 표시, 게임 정의 통계 |
| `HostMatchEnded` | host → | 다음 상태(`Ready`로 돌아감, 또는 종료) |

- fleet 키: `NetMatch` 설정에 fleet마다 Ed25519 공개키를 둔다. 서버는 비밀키 파일(`--fleet-key`)로 서명한다. 개발용은 공유 비밀(`--dev-key`, 4.2절과 같은 키)이다.
- host 상태: `Starting → Ready → Reserved → InMatch → Draining → Gone`. `HostHeartbeat`가 `net.match.host_timeout`(기본 15 s) 동안 없으면 `Gone`이다. `Draining`은 운영자가 내리려는 host다(지금 매치가 끝나면 종료, 새 배정 없음).
- **배정**: 성사된 매치의 지역·fleet·빌드 묶음이 맞는 `Ready` host 가운데 가장 오래 쉰 것을 고른다 → `HostAssign` → host가 월드를 열고 명단을 `NetAuthMatch`에 넘긴 뒤 `HostAssignResult` → `Reserved` → 구성원에게 `MatchAssigned`. `net.match.assign_timeout`(기본 20 s) 안에 답이 없으면 그 host를 `Gone`으로 치고 다른 host로 다시 한다.
- `MatchAssigned`를 받고 `net.match.join_timeout`(기본 60 s) 안에 접속하지 않은 구성원은 명단에서 뺀다(`HostRosterRemove`). 벌점 대상이다.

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
- 기다리는 동안 요청은 `Assigning`이다. `net.match.alloc_wait`(기본 30 s)를 넘기면 매치를 풀고 요청을 들어온 시각 그대로 `Queued`로 돌린다(`match.alloc.failed`).

**플레이어 호스팅.** `hosting.kind: "player"`인 대기열은 구성원 하나가 호스트가 된다(2.7절).

1. 판별: 성사되면 구성원 모두에게 그 세션의 ticket을 준다(`MatchHostProbe`). 각자 rendezvous에 `RvBind`·`RvProbe`를 해서(4.3절) NAT 종류를 보고한다. `net.match.probe_timeout`(기본 2 s) 안에 답이 없는 구성원은 대칭형으로 친다.
2. 호스트 선정: NAT 종류(공인 > 목적지 무관 > 대칭형), 같으면 그 지역 ping이 낮은 순, 그다음 계정 ID 순. 정의로 플랫폼을 제한할 수 있다.
3. `NetMatch`가 호스트에게 `MatchHostRequest`(`HostAssign`과 같은 내용)를 보낸다. 호스트는 프로세스 안 서버를 띄우고 rendezvous에 등록한 뒤 `MatchHostReady`(서버 공개키)로 답한다.
4. 나머지 구성원은 `MatchAssigned`를 받는다(ticket은 1에서 받은 것). 서버 공개키가 인증된 연결로 전달되므로 `keyTrust`는 `Verified`다.
5. 호스트가 준비에 실패하면 다음 순위 구성원으로 한 번 다시 한다. 그래도 실패하면 매치를 푼다.

- 호스트가 나가면 매치가 끝난다(4.9절). `NetMatch`는 호스트의 연결이 끊기면 그 매치를 닫는다.
- 플레이어 호스팅 매치는 평점을 갱신하지 않는다(12.10절).

## 12.8 승인 토큰과 ticket

`NetMatch`는 서명 키(Ed25519)를 하나 갖는다(`--signing-key`). 전송용 서버 키와는 다른 키다.

- **승인 토큰**(5.4절): `키 ID ‖ 매치 ID(16) ‖ 계정 ID(16) ‖ 팀·자리 ‖ flags ‖ audience(게임 서버 공개키의 해시) ‖ 만료(발급 + 90 s) ‖ 난수(16) ‖ 서명`. 게임 서버의 `NetAuthMatch`(`NetAuthProvider` 구현)가 검증한다: 서명, 만료, audience가 자기 키인지, 계정이 `HostAssign` 명단에 있는지, 난수를 이 매치에서 처음 보는지. 외부 호출이 없다.
- 재접속(5.7절)은 게임 서버의 재접속 토큰으로 한다. 승인 토큰은 처음 들어갈 때와 재참가 제안(12.9절)에만 쓴다.
- **ticket**(4.2절): `NetMatch`가 4장의 세션 backend다. `MatchHello`의 임시 서명 공개키를 ticket에 넣어 서명한다. `NetRelay`의 `--backend-key`가 이 서명 키의 공개키다. 주소 숨김 모드의 전용 서버(4.7절)는 `HostRegister` 응답으로 서버용 ticket을 받는다.
- 키 교체: 토큰과 ticket에 키 ID가 든다. 검증하는 쪽은 공개키를 둘(지금 것과 직전 것)까지 받는다. 교체는 새 키 배포 → `NetMatch` 전환 → 옛 키 제거 순이다.
- 서명 키가 새면 누구나 임의 계정의 토큰을 만들 수 있다. 키 파일 권한 검사를 시작 때 하고(다른 사용자가 읽을 수 있으면 경고), 토큰과 증명이 든 메시지 필드는 `NetSensitive`로 표시해 로그와 캡처에서 가린다(10.10절).

## 12.9 보충과 재참가

- **보충.** 진행 중인 매치에 빈 자리가 나면 host가 `HostBackfillOpen`(팀별 빈 자리와 역할, 그 팀의 평균 평점, 남은 시간)을 보낸다. `NetMatch`는 그 분할에 보충 항목을 만들고 matcher가 먼저 채운다(12.5절 2). 채워진 구성원은 바로 `MatchAssigned`를 받고 host는 `HostRosterAdd`를 받는다. 정의의 `until_seconds`가 지나거나 host가 `HostBackfillClose`를 보내면 닫는다.
- 진행 중 매치에 들어가기 싫은 요청은 속성 `allow_backfill: false`를 싣는다(대기열 기본값은 참).
- **재참가.** `rejoin: true`인 대기열의 매치에서 나간 계정이 `NetMatch`에 다시 붙으면(게임이 죽었다 켜진 경우 등 5.7절의 창이 지난 뒤) `MatchWelcome`이 재참가 제안을 싣고, 받아들이면 새 승인 토큰을 준다. host가 `HostMatchEnded`를 보내기 전까지다. 그 자리가 보충으로 이미 찼으면 제안하지 않는다.

## 12.10 평점

- 계정마다 평점 묶음(`rating.pool` 이름별)에 `mu`·`sigma`·판수·마지막 판 시각을 둔다. 새 계정은 `mu` 25, `sigma` 25/3이다(`net.match.rating.initial_mu`·`initial_sigma`).
- 갱신식은 Weng–Lin의 Bayesian 근사(Plackett–Luce 모형)다(NWD49). 팀이 둘보다 많은 순위 결과를 다루고, 수식이 닫힌 형태라 수치 적분이 없다(R. C. Weng, C.-J. Lin, "A Bayesian Approximation Method for Online Ranking", JMLR 12, 2011). `NetMatchService`에 직접 구현한다.
- matcher가 쓰는 값: 구성원은 `mu`, 파티는 정의의 `party`(`average` 또는 `max`)에 구성원 수에 따른 가산(`party_bonus`)을 더한 값, 팀은 구성원 `mu`의 합. 판수가 적어 `sigma`가 큰 계정은 그만큼 허용 폭을 넓게 본다(`window`에 `sigma × net.match.rating.sigma_window`를 더한다).
- **갱신은 그 매치를 배정받은 전용 서버의 `HostMatchResult`로만 한다.** 매치 ID와 host가 배정 기록과 맞아야 하고 매치당 한 번이다. 플레이어 호스팅 매치와 `rated: false` 대기열은 갱신하지 않는다. 클라이언트가 보낸 평점이나 결과는 어디에도 쓰지 않는다.
- 중도 이탈로 표시된 구성원은 꼴찌 순위로 계산하고 벌점을 받는다. 보충으로 들어온 구성원은 `net.match.rating.backfill_min_share`(기본 0.5)보다 적게 뛰었으면 그 판의 갱신에서 뺀다.
- 오래 쉰 계정은 `sigma`가 하루에 `net.match.rating.sigma_per_day`만큼 늘어난다(처음 값까지).
- 화면에 보일 등급은 게임이 정한다. `MatchClient`는 `mu`·`sigma`만 준다.

**저장소.**

```cpp
class MatchStore {   // NetMatchService/MatchStore.h
public:
    virtual void LoadPlayer(PlayerAccountId account, MatchPlayerSink& sink) noexcept = 0;      // 평점 묶음, 벌점
    virtual void SavePlayers(Span<const MatchPlayerRecord> players, MatchStoreSink& sink) noexcept = 0;   // 한 매치의 갱신은 한 번에
    virtual void AppendMatch(const MatchRecord& record) noexcept = 0;                          // 12.16절
};
```

- 내장: `Memory`(시험·개발), `File`(한 프로세스용. 추가 전용 기록 파일 + 주기적 snapshot. 기록을 디스크에 내린 뒤에 갱신을 확정으로 본다). 외부 DB는 구현 자리다.
- 저장소 호출은 worker에서 돈다. 실패하면 갱신을 메모리에 붙잡고 다시 시도하며 센다(`match.store.errors`). 평점을 읽지 못한 계정은 대기열에 넣지 않는다(기본값으로 넣으면 고수가 초보 매치에 들어간다).

## 12.11 세션 목록과 참가 코드

커스텀 게임과 커뮤니티 서버용이다. `NetSessionProvider`(5.9절)의 내장 구현 `NetSessionMatch`가 `MatchClient`·`MatchHostAgent`를 통해 한다.

- **광고**: 전용 서버는 host 연결로 `SessionAdvertise`(`NetSessionInfo`: 이름, 월드, 인원·정원, 게임 정의 속성, 비밀번호 여부)를 보낸다. 플레이어 호스팅은 `SessionCreate`로 만든다(`NetMatch`가 rendezvous ticket을 준다). 30 s마다 갱신하고 90 s 동안 없으면 목록에서 뺀다.
- **찾기**: `SessionFind`(속성 조건 — 같음·범위, 지역, 빈 자리 있음, 이름 앞부분)에 결과를 50개씩 준다. 빌드 묶음이 다른 세션은 보이지 않는다. 정렬은 그 지역 ping, 인원 순이다.
- **참가**: `SessionJoin(세션 ID)` → 승인 토큰과 세션 정보. 비밀번호와 차단 목록은 게임 서버의 `ApproveJoin`(5.3절)이 본다. `NetMatch`는 비밀번호를 받지도 보관하지도 않는다.
- **참가 코드**: 목록에 올리지 않는 세션과 파티 초대에 쓴다. 8자(혼동되는 글자를 뺀 32종, 40 bit), 쓰는 동안만 유효하다. 계정당 시도는 분당 5회다.
- 세션 목록의 세션은 matcher를 거치지 않는다. 평점을 갱신하지 않는다.

## 12.12 지역과 ping

- 지역은 `NetMatch` 설정의 목록이다: 이름과 ping 대상 주소(그 지역의 게임 서버나 `NetRelay` — 5.9절의 상태 질의에 답하는 주소).
- 클라이언트는 `MatchWelcome`을 받으면 지역마다 상태 질의를 5번 보내 중앙값을 잰다. 대기 중에는 60 s마다 다시 잰다. 결과를 `QueueJoin`·`RegionPing`에 싣는다.
- ping은 클라이언트가 주장하는 값이다. 속여서 얻는 것은 자기가 먼 지역에 배정되는 것뿐이라 검증하지 않는다. 배정된 뒤 게임 서버가 잰 RTT를 `HostPlayerJoined`로 받아 주장한 값과의 차이를 센다(`match.ping.mismatch` — 지역 설정이 틀렸을 때 드러난다).

## 12.13 방어와 한도

| 항목 | 기본값 |
| --- | --- |
| 연결당 메시지 | 초당 10, burst 30. 넘치면 버리고 세며, 4배를 1 s 넘게 지속하면 닫는다 |
| 메시지 크기 | 4 KiB(명단이 든 host 메시지는 64 KiB) |
| 요청 속성 | 16개, 키 32 byte, 값 64 byte, 목록 값 16개 |
| 파티 크기 | 대기열의 `party_max`, 전체 상한 16 |
| 계정당 | 연결 1, 진행 중 요청 1, 세션 찾기 초당 2 |

- 3.12절의 handshake 방어(쿠키, token bucket)는 그대로다.
- **벌점**: 수락 거절·시한 초과, 배정 뒤 미접속, 중도 이탈에 대기 금지 시간을 준다. 횟수에 따라 늘고(`net.match.penalty.steps`, 기본 1·5·15·60분) 24 h 동안 없으면 한 단계씩 내려간다. 저장소에 둔다. 금지 중인 계정이 든 파티의 `QueueJoin`은 남은 시간과 함께 거절한다.
- 다른 플레이어의 계정 ID는 클라이언트에 보내지 않는다. `PartyState`에는 파티 안 번호와 표시 이름만 든다.
- 운영 명령(12.16절)은 `Admin` flag가 있는 신원의 연결과 로컬 콘솔만 실행한다. 모두 `LogMatchAudit`에 남는다.
- 로그의 계정 ID와 주소는 배포 구성에서 뒷부분을 가린다(10.5절과 같은 규칙).

## 12.14 장애와 재시작

- `NetMatch`의 메모리 상태(연결, 파티, 대기열, host 목록)는 재시작하면 없어진다. 저장소에 있는 것은 평점, 벌점, 매치 기록이다(NWD51).
- **진행 중인 매치는 영향받지 않는다.** 플레이어는 이미 게임 서버에 붙어 있다. `NetMatch`가 없는 동안 끝난 매치의 결과는 host가 붙잡았다가 다시 붙은 뒤 보낸다(상한 `net.match.host.result_hold`, 기본 1 h).
- 클라이언트와 host는 끊기면 1 s부터 30 s까지 늘려 가며(±20% 흩뜨림) 다시 붙는다.
- host는 `HostRegister`에 지금 상태와 진행 중인 매치(매치 ID, 명단)를 실어 보낸다. `NetMatch`는 이것으로 host 목록과 진행 중 매치 표를 다시 만든다.
- 클라이언트는 파티와 대기 의사를 기억했다가 다시 붙으면 다시 낸다. 기다린 시간은 **대기 증명**으로 이어진다: `QueueStatus`마다 `서명(계정 ‖ 대기열 ‖ 들어온 시각 ‖ 발급 시각)`을 주고, 다시 낸 `QueueJoin`에 든 증명이 `net.match.proof_max_age`(기본 120 s) 안의 것이면 들어온 시각을 그대로 쓴다. 클라이언트가 주장하는 시각은 믿지 않는다.
- 파티 복원: 구성원이 다시 붙어 `PartyResume(파티 ID, 파티 비밀)`을 보내면 같은 파티로 모인다(비밀은 `PartyState`에 든 16 byte 난수). 창은 `net.match.party_resume`(기본 60 s)이다.

## 12.15 실행 구조와 규모

- 수신 lane은 `NetRelay`와 같은 `NetTransport` 코드다. 열어 본 메시지는 **서비스 스레드** 하나의 queue로 간다. 파티·대기열·host 목록·진행 중 매치는 이 스레드만 쓴다(잠금 없음). matcher도 이 스레드에서 주기마다 돈다. 저장소와 신원 확인은 worker로 보내고 결과가 queue로 돌아온다.
- 분할별 matcher를 worker로 나누는 것은 측정 뒤의 일이다. 분할 사이에는 공유 상태가 없어 구조를 바꾸지 않고 나눌 수 있다.
- 이 연결은 복제 상태가 없고 주고받는 양이 적다. `NetTransport`에 **가벼운 연결 설정**(송신 기록 ring 64, 제어 흐름 창 32, 수신 queue 16)을 더해 연결당 메모리를 16 KiB 아래로 둔다(3.4·3.6절의 기본 크기는 게임 연결용이다).
- 대기하지 않는 클라이언트는 붙어 있을 필요가 없다. `MatchClient`는 파티가 없고 요청이 없는 상태로 `net.match.idle_disconnect`(기본 120 s)가 지나면 끊고, 필요할 때 다시 붙는다.

**규모 목표**(권장안 — 11.6절 Q4):

| 항목 | 목표 |
| --- | --- |
| 동시 연결 | 20,000 |
| 대기 중 요청 | 10,000 |
| 등록 host | 2,000 |
| matcher 주기 | 500 ms마다, 주기당 50 ms 이하(`match.cycle.overrun` 0) |
| 메시지 처리 | 받은 뒤 응답까지 p99 20 ms |
| 메모리 | 1 GiB 이하 |
| 정상 상태 heap 할당 | matcher 주기 안에서 0 |

## 12.16 진단

원칙은 10.1절과 같다: 통계는 10.2절의 등록부(`NetStats`)를 쓰고 이름은 `net.match.<…>`이다. 아래 표에서는 앞의 `net.match.`를 뺐다. 내보내기는 10.14절과 같다(`--metrics`, JSON lines, 요약 로그).

| 영역 | 통계 |
| --- | --- |
| 연결·신원 | `conns`(gauge), `hello.accepted`·`rejected.<사유>`, `identity_ms`, `superseded` |
| 파티 | `parties`(gauge), `party.size`(히스토그램), `party.resumed` |
| 대기열(대기열·빌드 묶음별) | `queue.requests`·`players`(gauge), `queue.joined`·`cancelled`, `queue.wait_s`(성사된 요청의 히스토그램), `queue.oldest_wait_s`(gauge), `queue.widen`(성사 때의 허용 폭 단계 분포) |
| matcher | `cycle.ms`·`overrun`, `cycle.anchors`·`candidates`, `formed`·`formed.partial`, `filtered.<조건>`(평점·ping·규칙별·역할·팀 차), `quality`·`rating_spread`·`team_gap`·`ping_max`(히스토그램) |
| 수락 | `accept.proposed`·`accepted`·`declined`·`timeout` |
| 배정 | `alloc.requested`·`ms`·`failed.<사유>`, `host.<상태>`(gauge), `host.heartbeat_missed`·`assign_timeout`, `join.no_show` |
| 보충·재참가 | `backfill.open`·`filled`·`expired`·`wait_s`, `rejoin.offered`·`accepted` |
| 평점 | `rating.updates`·`rejected.<사유>`, `rating.mu`(분포 snapshot, 60 s마다) |
| 세션 목록 | `session.listed`(gauge), `session.find`·`find_ms`·`join`, `code.tries`·`rejected` |
| 토큰 | `token.issued`·`ticket.issued`, 게임 서버 쪽 `net.session.auth.match.<사유>` |
| 저장소 | `store.ms`·`errors`·`pending`, 기록 파일 크기 |
| 방어 | `limit.dropped`·`closed`, `penalty.applied`·`blocked` |

명령(`NetMatch` 콘솔, `Admin` 연결의 원격 실행, 프로세스 안 서버의 게임 콘솔):

| 명령 | 내용 |
| --- | --- |
| `net.match.status` | 연결·요청·host·진행 중 매치 수, 최근 주기 시간 |
| `net.match.queues [이름]` | 대기열 목록. 이름을 주면 분할별 인원, 대기 분포, 평점 히스토그램, 최근 성사의 품질 |
| **`net.match.why <요청 ID\|계정>`** | 왜 아직 안 잡히는지: 상태, 기다린 시간과 지금 허용 폭, 같은 분할의 인원, 마지막 평가 요약(후보 수, 조건별로 걸러진 수, 가장 가까웠던 후보와 걸린 조건), 배정 대기 중이면 기다리는 fleet·지역과 `Ready` host 수 |
| `net.match.player <계정>` | 연결, 파티, 요청, 평점, 벌점, 최근 이벤트 |
| `net.match.hosts [ID]` | 상태별 host. ID를 주면 그 host의 이력과 지금 매치 |
| `net.match.matches [ID]` | 진행 중 매치. ID를 주면 그 매치의 구성·품질·배정 경과·명단 접속 상태 |
| `net.match.reload` | 대기열 정의 다시 읽기 |
| `net.match.drain <host\|fleet>`·`net.match.close_queue <이름>` | 운영 조치 |
| `net.match.clear_penalty <계정>` | 벌점 지우기 |

- **이벤트 이력**: 요청·파티·host·매치마다 최근 이벤트 ring(10.13절과 같은 형식)을 둔다. 닫힌 요청과 매치의 이력은 `net.match.history_keep`(기본 10분) 동안 남겨 사후에 조회한다.
- **매치 기록**(`MatchRecord`): 성사마다 저장소에 한 건 남긴다 — 대기열, 지역, 구성원별 (평점, 기다린 시간, ping, 파티 번호, 역할), 팀 평점, 품질 점수, 배정에 걸린 시간, 결과와 평점 변화. 계정 ID는 저장소 안에서만 쓰고 내보낼 때는 가명 번호로 바꾼다.
- **로그**: `LogMatch`(성사마다 한 줄 요약, 배정 실패, 재시작 복구 요약), `LogMatchAudit`(운영 명령, 벌점 변경).
- **Trace**: 주기 구간 `match.cycle`과 그 안의 분할별 구간, 위 통계의 호스트 집계.
- **경보로 삼을 값**: `queue.oldest_wait_s` 상승, `host.ready` 0 지속, `alloc.failed` 증가, `cycle.overrun`, `store.errors`·`pending`, `join.no_show` 급증.

도구:

- **`match-sim`**(Commandlet): 대기열 정의와 인구 모형(도착률, 평점 분포, 파티 크기 분포, 지역 분포와 ping 모형, 취소율) 또는 매치 기록에서 뽑은 요청 열을 가상 시각으로 matcher에 넣는다. 보고: 대기 시간 분포(전체·평점 구간별·파티 크기별), 품질 분포, 성사되지 않은 비율, 허용 폭 단계별 성사 수. 정의를 바꾸기 전에 숫자로 비교하는 용도다. matcher가 순수 함수라 실제 서버와 결과가 같다.
- **봇**: `NetBot --match <주소> --queue <이름> --party-size <분포>`는 신원 확인 → 파티 → 대기 → 배정 → 게임 서버 접속 → 종료를 되풀이한다(10.15절의 `store` 방식). 매치메이킹 부하와 전체 흐름의 장시간 시험에 쓴다.
- **프로세스 안 서버**: `net.match.dev_server 1`은 Strata와 개발 구성의 게임 프로세스 안에 `NetMatchService`를 띄운다(`Dev` 신원, `Memory` 저장소, host는 `LocalProcess` 또는 프로세스 안 서버 World). Tryout의 다중 클라이언트(10.16절)가 파티와 매치 흐름을 한 기기에서 본다.
- **조건 시뮬레이터**(10.9절)와 **패킷 캡처**(10.10절)는 이 연결에도 그대로 걸린다. `net-report`는 매치메이킹 메시지 이름을 안다.
- **게임 쪽**: `MatchClient`의 상태·최근 이벤트·지역 ping을 `net.match.client`가 보여 주고, overlay 1에 한 줄(상태, 기다린 시간, 허용 폭 단계)을 더한다. Strata 네트워크 패널에 매치 탭을 요청한다(11.5절).

## 12.17 게임 쪽 API

```cpp
namespace rocks::net {   // NetMatchClient/MatchClient.h
class MatchClient {      // 클라이언트 GameInstance가 소유한다. 전역 없음
public:
    Result<void> Connect(const MatchConnectInfo& info) noexcept;      // 주소, 서버 공개키, 증명
    void Disconnect() noexcept;
    MatchClientState State() const noexcept;                          // Offline, Connecting, Idle, InParty, Queued, Proposed, Assigned

    Result<void> CreateParty() noexcept;
    Result<void> RequestInviteCode() noexcept;
    Result<void> JoinParty(StringView code) noexcept;
    void LeaveParty() noexcept;
    void SetReady(bool ready) noexcept;
    Result<void> SetAttributes(const MatchAttributes& attributes) noexcept;

    Result<void> JoinQueue(Span<const Name> queues, const MatchAttributes& request) noexcept;
    void LeaveQueue() noexcept;
    void Accept(bool accept) noexcept;

    MatchClientEvents& Events() noexcept;   // StateChanged, PartyChanged, QueueStatus, Proposed, Assigned, Failed
};
}
```

- 호출은 요청을 보내는 것이고 결과는 이벤트로 온다. `Result`의 실패는 지금 상태에서 할 수 없는 호출(연결 없음, 파티장 아님 등)이다.
- `Assigned` 이벤트는 `NetSessionInfo`와 승인 토큰을 준다. `net.match.auto_join 1`(기본)이면 `MatchClient`가 클라이언트 `NetHost`의 접속을 바로 시작한다.
- 게임 서버 쪽 `MatchHostAgent`는 서버 GameInstance가 소유한다(`--match=<주소> --fleet=<이름> --fleet-key=<파일>`). 배정을 받으면 `GameDirector::OnMatchAssigned(const MatchAssignment&)`를 부르고(기본 구현: 배정의 월드를 연다), 매치가 끝나면 게임이 `ReportResult(const MatchResult&)`를 부른다. 보충은 `OpenBackfill`·`CloseBackfill`이다. GameDirector 쪽 hook은 엔진 런타임 19장 개정 요청이다(11.5절).
- Sparks binding(파티·대기 UI를 스크립트로 짜기)은 NW19에서 `ScriptNet`에 더한다. 표기는 Sparks 문서가 정한다.

## 12.18 UE 대조

UE 5.8에는 매치메이킹 서버가 없다. 인터페이스만 있고 구현은 플랫폼 서비스 몫이다.

| 사실 | 근거 |
| --- | --- |
| 세션 인터페이스에 매치메이킹 시작·세션 찾기·참가 함수가 있다 | `EP/Online/OnlineSubsystem/Source/Public/Interfaces/OnlineSessionInterface.h:473`(`StartMatchmaking`), `:527`(`FindSessions`), `:616`(`JoinSession`) |
| 새 온라인 서비스 계층에도 같은 접점이 있다 | `EP/Online/OnlineServices/Source/OnlineServicesInterface/Public/Online/Sessions.h:819`(`ISessions::StartMatchmaking`), 같은 폴더 `Lobbies.h` |
| 플랫폼 없이 쓰는 Null 구현은 매치메이킹을 지원하지 않는다 | `EP/Online/OnlineSubsystemNull/Source/Private/OnlineSessionInterfaceNull.cpp:492–497`(경고를 남기고 실패) |
| 구현은 플랫폼별 plugin에 있다 | `EP/Online/OnlineSubsystemEOS`·`OnlineSubsystemSteam`·`Microsoft/OnlineSubsystemGDK`에 `StartMatchmaking` 구현 |

Rocks는 서버를 직접 갖고, 플랫폼 서비스는 5.9절의 `NetSessionProvider` 자리로 나란히 끼운다. 공개 매치메이킹 틀의 "요청·분할·사용자 매치 함수" 구조(Open Match)와 "host 상태와 배정" 구조(Agones)를 참고했고 코드는 가져오지 않는다.

## 12.19 시험

`NetTestBed`에 프로세스 안 `NetMatchService`와 가상 시각을 붙여서 한다. 실제 시계에 기대는 시험은 없다.

| 종류 | 내용 |
| --- | --- |
| matcher 불변식 | 임의의 요청 집합에서: 한 요청이 두 매치에 들지 않는다, 파티가 나뉘지 않는다, 팀 크기와 역할 자리가 정의와 맞는다, 모든 구성원 쌍이 anchor의 허용 폭·규칙·빌드 묶음을 만족한다, 같은 입력이면 같은 출력이다. seed를 바꿔 대량으로 |
| matcher 진행 | 요청이 충분하면 허용 폭 `max`에 닿은 anchor는 유한한 주기 안에 성사된다. 주기 시간 상한을 넘겨도 같은 요청이 계속 밀리지 않는다 |
| 시나리오 | 대기 → 성사 → 배정 → 접속, 수락 거절과 재대기, host 응답 없음과 재배정, host 없음과 시간 초과, 대기 중 파티 변화, 여러 대기열 동시 대기, 보충, 재참가, 플레이어 호스팅 선정과 실패 |
| 토큰 | 서명·만료·audience·명단·난수 재사용 검사가 각각 거절한다. 키 교체 중 두 키가 모두 통한다 |
| 신뢰 경계 | 배정받지 않은 host의 결과, 같은 매치의 두 번째 결과, 클라이언트가 꾸민 대기 증명, 허용되지 않은 속성이 각각 거절된다 |
| 재시작 | `NetMatch`를 내렸다 올린 뒤 host 목록·진행 중 매치가 복구되고, 대기 증명으로 들어온 시각이 이어지고, 붙잡아 둔 결과가 한 번만 반영된다 |
| 평점 | 갱신식의 기준 값(손으로 계산한 2팀·3팀 경우), 대칭성(`mu`·`sigma`가 같은 두 팀이면 이긴 쪽이 얻는 만큼 진 쪽이 잃는다), 순위가 같으면 변화 없음, 저장소 실패 뒤 재시도로 한 번만 반영 |
| 모의 실행 golden | 고정 인구 모형의 `match-sim` 보고가 golden과 같다(정의나 matcher를 바꿀 때 차이를 본다) |
| 규모 | 요청 10,000의 주기 시간, 연결 20,000의 메모리(가상 소켓), 주기 안 heap 할당 0 |
