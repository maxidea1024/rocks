# 13. 매치메이킹 운영

[표지](README.ko.md)

[12장](12-Matchmaking.ko.md) 매치메이킹 서버 `NetMatch`의 운영 쪽이다: 지역, 방어, 장애 복구, 실행 구조와 규모, 진단, 게임 쪽 API, UE·유니티·구글 대조, 시험.

## 13.1 지역과 ping

- 지역은 `NetMatch` 설정(`--regions`)의 목록이다: 이름, ping 대상 주소. ping 대상은 그 지역에 띄운 **응답기**(`NetMatch --ping-responder`)다. 상태 질의(5.9절)에 빈 정보로 답하는 일만 하고, 질의 한도는 그 인구에 맞게 올린다(`--ping-rate`). 게임 서버는 매치가 끝나면 내려갈 수 있고 서버 전체 질의 한도(초당 200)도 작아 쓰지 않는다.
- 클라이언트는 `MatchWelcome`을 받으면 지역마다 상태 질의를 5번 보내 중앙값을 잰다. 대기 중에는 60 s마다 다시 잰다. 결과를 `QueueJoin`·`RegionPing`에 싣는다.
- ping은 클라이언트가 주장하는 값이다. 높게 속이면 자기가 먼 지역에 배정될 뿐이지만, 낮게 속이면 후보가 넓어져 대기가 줄고 지연이 큰 접속은 되감기 판정(9.10절)에서 남에게 비용이 된다. 그래서 실측으로 누른다: 게임 서버가 잰 RTT를 `HostPlayerJoined`로 받아 저장소에 지역별로 두고, 주장한 값이 실측보다 `net.match.ping_trust_margin`(기본 30 ms) 넘게 낮으면 실측을 쓴다. 차이는 센다(`ping.mismatch` — 지역 설정이 틀렸을 때도 드러난다).

## 13.2 방어와 한도

| 항목 | 기본값 |
| --- | --- |
| 연결당 메시지 | 초당 10, burst 30. 넘치면 버리고 세며, 4배를 1 s 넘게 지속하면 닫는다 |
| 메시지 크기 | 클라이언트 → 4 KiB(`MatchHello`는 8 KiB), → 클라이언트 16 KiB, host 방향 256 KiB(명단) |
| 요청 속성 | 16개, 키 32 byte, 값 64 byte, 목록 값 16개 |
| 파티 크기 | 대기열의 `party_max`, 전체 상한 16 |
| 계정당 | 연결 1, 진행 중 요청 1, 세션 찾기 초당 2, 열어 둔 방 1, 방 만들기 분당 2, 참가 코드 분당 5 |
| 신원 확인 전 연결 | `net.match.max_pending`(12.2절) |
| fleet당 host 수 | fleet 설정의 상한(12.7절) |

- 3.12절의 handshake 방어(쿠키, token bucket)는 그대로다.
- **벌점**: 수락 거절·시한 초과, 배정 뒤 미접속(12.7절의 조건), 중도 이탈에 대기 금지 시간을 준다. 횟수에 따라 늘고(`net.match.penalty.steps`, 기본 1·5·15·60분) 24 h 동안 없으면 한 단계씩 내려간다. 저장소에 둔다. 금지 중인 계정이 든 파티의 `QueueJoin`은 남은 시간과 함께 거절한다.
- 다른 플레이어의 계정 ID는 클라이언트에 보내지 않는다. `PartyState`에는 파티 안 번호와 표시 이름만 든다.
- 운영 명령(13.5절)은 `Admin` flag가 있는 신원의 연결과 로컬 콘솔만 실행한다. 모두 `LogMatchAudit`에 남는다.
- 로그의 계정 ID와 주소는 배포 구성에서 뒷부분을 가린다(10.5절과 같은 규칙). 토큰, 증명, 증서, 참가 코드는 로그에 남기지 않고, 든 메시지의 종류를 비밀로 적어 캡처에서 지운다(12.8·7.64절).

## 13.3 장애와 재시작

- `NetMatch`의 메모리 상태(연결, 파티, 대기열, host 목록)는 재시작하면 없어진다. 저장소에 있는 것은 평점, 벌점, 매치 기록, 반영한 매치 ID, 서버 상태(저장 비밀, 부팅 번호, 살아 있음 시각)다(NWD51).
- **부팅 번호와 살아 있음 시각.** 시작할 때 부팅 번호를 1 올려 저장한다. 도는 동안 5 s마다 살아 있음 시각을 저장한다. 다시 시작한 `NetMatch`는 직전 부팅이 언제까지 살아 있었는지 안다.
- **진행 중인 매치는 영향받지 않는다.** 플레이어는 이미 게임 서버에 붙어 있다. `NetMatch`가 없는 동안 끝난 매치의 결과는 host가 붙잡았다가 다시 붙은 뒤 보낸다(12.10절 — 답을 받을 때까지).
- 클라이언트와 host는 끊기면 1 s부터 30 s까지 늘려 가며(±20% 흩뜨림) 다시 붙는다. 클라이언트는 재개 토큰을 낸다(12.2절).
- **host 복구.** host는 `HostRegister`에 지금 상태와 진행 중인 매치(배정 증서, 접속한 계정, 열린 보충)를 실어 보낸다. `NetMatch`는 증서가 맞는 것만으로 host 목록과 진행 중 매치 표를 다시 만든다(12.7절).
- **유령 매치와 중복 대기 막기.** 복구한 매치의 명단에 있으면서 아직 접속하지 않은 계정이 다시 붙으면, 대기열에 다시 넣지 않고 그 매치의 `MatchAssigned`를 새 토큰으로 다시 보낸다(`join_timeout`은 그때부터 센다). 그 계정의 `QueueJoin`은 거절한다(12.4절). 복구한 뒤에도 `join_timeout` 안에 아무도 접속하지 않은 매치는 `HostAssignCancel`로 접는다. 방에는 이 규칙을 쓰지 않는다. 방의 시한은 host가 센다(12.12절).
- **복구 유예.** 시작한 뒤 `net.match.recover_hold`(기본 20 s) 동안 matcher를 돌리지 않고 새 방을 배정하지 않는다(요청은 받아 둔다). 인구의 일부만 돌아온 상태에서 넓은 폭으로 성사시키지 않는다.
- **대기 증명(NWD56).** `QueueStatus`마다 `HMAC(저장 비밀, 부팅 번호 ‖ 요청 ID ‖ 구성원 집합 해시 ‖ 대기열 집합 해시 ‖ 들어온 시각 ‖ 발급 시각)`과 그 내용을 준다. 클라이언트는 파티와 대기 의사를 기억했다가 재시작 뒤에 다시 낸다. `NetMatch`는 다음을 모두 만족하는 증명만 받아 들어온 시각을 잇는다: 직전 부팅 번호의 것이다, 지금이 시작 뒤 `net.match.recover_window`(기본 120 s) 안이다, 발급 시각이 직전 부팅의 마지막 살아 있음 시각에서 15 s 안이다, 다시 낸 파티의 구성원과 대기열이 증명과 같다, 그 요청 ID를 이번 부팅에서 처음 본다. 재시작이 없었거나 조건이 하나라도 어긋나면 증명을 무시하고 지금 시각으로 넣는다(`proof.rejected.<사유>`). 대기열에서 나갔다가 옛 증명으로 대기 시간을 가져오거나, 혼자 기다린 시간을 새 파티에 옮길 수 없다. 서명이 아니라 HMAC이라 발급 비용이 작다(검증자가 자신뿐이다).
- **파티 복원.** `PartyState`는 **파티 증서** `HMAC(저장 비밀, 부팅 번호 ‖ 파티 ID ‖ 구성 순번 ‖ 파티장 ‖ 구성원 집합)`과 그 내용을 싣는다. 구성이 바뀔 때마다 순번이 오르고 증서가 새로 나간다. 재시작 뒤 `recover_window` 안에 구성원이 `PartyResume(증서)`를 내면: 직전 부팅 번호의 증서이고 낸 계정이 그 구성원 집합에 있으면 받는다. 같은 파티 ID에서는 가장 높은 구성 순번의 증서가 기준이다. 그 집합에 없는 계정(내보내진 뒤 옛 증서를 낸 경우)은 뺀다. 파티장과 정원도 증서대로다.
- **계획된 종료.** `net.match.shutdown [초]`: 새 성사를 멈추고 방 만들기를 거절한다 → 진행 중인 수락·배정을 마친다(시한까지) → 저장소를 내린다 → 클라이언트와 host에 `MatchGoodbye`(다시 붙을 시각)를 보낸다 → 끝낸다. 받은 쪽은 그 시각까지 재시도를 미룬다.

## 13.4 실행 구조와 규모

- 수신 lane은 게임 서버와 같은 `NetTransport` 코드다(2.4절). 받은 datagram은 **서비스 스레드** 하나의 줄로 간다. 게임 서버에서 게임 스레드가 하던 복호와 연결 처리(ACK, 재전송, 신뢰 흐름, timeout)도 이 스레드가 한다.
- **서비스 loop**: `net.match.service_ms`(기본 5 ms)마다 한 번 돈다 — 수신 queue 비우기 → 메시지 처리 → 시한 timer → matcher 조각 하나 → 송신. 파티·대기열·host 목록·진행 중 매치는 이 스레드만 쓴다(잠금 없음). 저장소와 신원 확인은 worker로 보내고 결과가 queue로 돌아온다.
- **matcher는 조각으로 돈다.** 한 loop에서 후보 검사 `net.match.slice_work`(기본 20,000)회까지만 하고 돌아온다. 주기 하나가 loop 여러 번에 걸친다. 주기의 입력은 시작 때의 요청 집합으로 고정이고 그사이의 변화는 주기 끝에 반영한다(12.5절). matcher가 도는 동안에도 메시지 처리와 ACK가 밀리지 않는다.
- 분할별 matcher를 worker로 나누는 것은 측정 뒤의 일이다. 나눌 수 있는 것은 **요청을 함께 가진 분할이 없는 묶음끼리**다(한 요청이 여러 대기열에 들면 그 대기열들의 분할은 한 묶음이고 12.5절 1의 순서로 돈다).
- **가벼운 연결 설정**(3.4절): 이 연결은 복제 상태가 없고 주고받는 양이 적다.

| 항목 | 게임 연결 | 가벼운 설정 |
| --- | --- | --- |
| keep-alive | 250 ms | 5 s |
| 수신 없음 timeout | 3.9절 | 20 s |
| ACK 지연 | 다음 송신 | 최대 50 ms |
| 초당 수신 패킷 상한 | tick rate × 4 | 60 |
| 송신 기록 ring | 3.4절 | 64 |
| 제어 흐름 창 | 256 | 32 |
| 신뢰 대기 상한 | 1 MiB | 64 KiB(host 연결 512 KiB) |
| 연결 이벤트 이력 | 256건 | 32건 |
| 수신·송신 buffer | 연결 소유 | 공용 pool에서 빌린다 |

- 연결당 고정 메모리 내역: 봉인·열기 상태와 연결 구조체 약 2 KiB, 송신 기록 64 × 24 byte = 1.5 KiB, 제어 흐름 창 0.5 KiB, 이벤트 이력 32 × 24 byte = 0.8 KiB, 계정·파티 연결 정보 1 KiB. 합쳐 6 KiB 안팎이고 목표는 **연결당 16 KiB 이하**다(pool 몫 포함). keep-alive 5 s면 연결 20,000의 유휴 부하는 양방향 초당 8,000 datagram이다.
- 요청·파티·host·매치의 이벤트 이력은 16건 ring이다. 닫힌 것의 이력은 `net.match.history_keep`(기본 10분)과 `net.match.history_max`(기본 50,000건) 가운데 먼저 닿는 쪽까지 남긴다(약 20 MiB).
- 대기하지 않는 클라이언트는 붙어 있을 필요가 없다. `MatchClient`는 파티가 없고 요청이 없는 상태로 `net.match.idle_disconnect`(기본 120 s)가 지나면 끊고, 필요할 때 재개 토큰으로 다시 붙는다.

**규모 목표**(권장안 — 11.6절 Q4):

| 항목 | 목표 |
| --- | --- |
| 동시 연결 | 20,000 |
| 대기 중 요청 | 10,000 |
| 등록 host | 2,000 |
| matcher | 500 ms 주기, 주기당 작업 상한 안(`cycle.overrun` 0), 시간 50 ms 이하 |
| 메시지 처리 | 받은 뒤 응답까지 p99 20 ms(`service.latency_ms`) |
| 메모리 | 1 GiB 이하 |
| 정상 상태 heap 할당 | matcher 주기 안에서 0 |

- 근거: 폭이 5 s 계단이라 요청 10,000이면 한 주기에 다시 볼 anchor는 1,000개 안팎이다(폭 단계가 오른 것 + 새 요청). anchor마다 후보 256개를 검사하면 약 26만 회이고 `cycle_work` 기본값 근처다. 이 수치는 NW18의 규모 시험에서 재고, 맞지 않으면 `cycle_work`·`widen_step_seconds` 기본값을 고친다.

## 13.5 진단

원칙은 10.1절과 같다: 통계는 10.2절의 등록부(`NetStats`)를 쓰고 이름은 `net.match.<…>`이다. 아래 표에서는 앞의 `net.match.`를 뺐다. 범위는 `Host`(프로세스 전체)와 새 범위 `Queue`(대기열·빌드 묶음)·`Fleet`(fleet·지역)이다(10.2절). lane 통계는 서비스 loop 끝에서 합친다. 내보내기는 10.14절과 같다(`--metrics`, JSON lines, 요약 로그).

| 영역 | 통계 |
| --- | --- |
| 연결·신원 | `conns`·`pending`(gauge), `hello.accepted`·`resumed`·`rejected.<사유>`, `identity_ms`·`identity_queue`, `superseded`, `stale_message` |
| 서비스 | `service.loop_ms`, `service.queue`(gauge), `service.latency_ms`(받은 뒤 응답까지), `msg.<종류>` |
| 파티 | `parties`(gauge), `party.size`(히스토그램), `party.resumed`·`resume_rejected` |
| 대기열(`Queue`) | `queue.requests`·`players`(gauge), `queue.joined`·`cancelled`·`timeout`·`no_region`, `queue.wait_s`(성사된 요청), `queue.age_s`(**지금 기다리는 요청**의 분포), `queue.cancel_wait_s`(취소 때까지 기다린 시간), `queue.at_max`(폭이 `max`에 닿은 채 남은 수, gauge), `queue.oldest_wait_s`(gauge), `queue.widen`(성사 때의 허용 폭 단계 분포), `queue.region.<지역>`(지역별 성사 수) |
| matcher | `cycle.ms`·`work`·`overrun`, `cycle.anchors`·`candidates`·`backtracks`·`deficit_fills`, `formed`·`formed.partial`·`undone`(주기 중 취소로 푼 것), `filtered.<조건>`(평점·끌림·지역·규칙별·역할·자리·팀 차), `quality`·`rating_spread`·`team_gap`·`ping_max`(히스토그램) |
| 수락 | `accept.proposed`·`accepted`·`declined`·`timeout` |
| 배정(`Fleet`) | `alloc.requested`·`ms`·`retries`·`failed.<사유>`, `host.<상태>`(gauge), `host.heartbeat_missed`·`assign_timeout`·`claim_rejected`·`cert_rejected.<사유>`, `join.no_show`·`no_show_excused` |
| 플레이어가 연 방 | `session.created`·`create_failed.<사유>`, `session.active`, `session.closed.<사유>`(12.12절의 까닭마다) |
| 보충·재참가 | `backfill.open`·`filled`·`expired`·`wait_s`, `rejoin.offered`·`accepted`·`expired` |
| 평점 | `rating.updates`·`already_applied`·`rejected.<사유>`, `rating.queue`(처리 대기, gauge), `rating.mu`(분포 snapshot, 60 s마다) |
| 세션 목록 | `session.listed`(gauge), `session.find`·`find_ms`·`join`, `code.tries`·`rejected` |
| 토큰 | `token.issued`, `proof.accepted`·`rejected.<사유>`, 게임 서버 쪽 `net.session.auth.match.<사유>`(만료·시각 어긋남·audience·명단·재사용) |
| 지역 | `ping.mismatch`, `ping.overridden` |
| 저장소 | `store.ms`·`errors`·`pending`, 기록 파일 크기 |
| 방어 | `limit.dropped`·`closed`, `penalty.applied`·`blocked` |
| 복구 | `recover.hosts`·`matches`·`sessions`·`reissued`·`cancelled`, `boot`(부팅 번호) |

명령(`NetMatch` 콘솔, `Admin` 연결의 원격 실행, 프로세스 안 서버의 게임 콘솔):

| 명령 | 내용 |
| --- | --- |
| `net.match.status` | 연결·요청·host·진행 중 매치 수, 최근 주기 시간과 작업량, 서비스 지연 |
| `net.match.queues [이름]` | 대기열 목록. 이름을 주면 분할별 인원, 기다리는 요청의 나이 분포, 평점 히스토그램, 최근 성사의 품질 |
| **`net.match.why <요청 ID\|계정>`** | 왜 아직 안 잡히는지: 상태, 기다린 시간과 지금 허용 폭, 같은 분할의 인원, 마지막 평가 요약(후보 수, 조건별로 걸러진 수, 가장 가까웠던 후보와 걸린 조건), 배정 대기 중이면 기다리는 fleet·지역과 `Ready` host 수 |
| `net.match.player <계정>` | 연결, 파티, 요청, 평점, 벌점, 지역별 주장·실측 ping, 최근 이벤트 |
| `net.match.hosts [ID]` | 상태별 host(fleet·지역·빌드 묶음별 수). ID를 주면 그 host의 이력과 지금 매치 |
| `net.match.matches [ID]` | 진행 중 매치. ID를 주면 그 매치의 구성·품질·배정 경과·명단 접속 상태 |
| `net.match.reload` | 대기열 정의 다시 읽기 |
| `net.match.drain <host\|fleet>`·`net.match.close_queue <이름>`·`net.match.revoke_host <이름>` | 운영 조치 |
| `net.match.clear_penalty <계정>` | 벌점 지우기 |
| `net.match.shutdown [초]` | 계획된 종료(13.3절) |

- **이벤트 이력**: 요청·파티·host·매치마다 최근 이벤트 ring(13.4절의 크기)을 둔다. 닫힌 요청과 매치의 이력은 남겨 사후에 조회한다.
- **매치 기록**(`MatchRecord`): 성사 때 저장소에 한 건 남기고(`AppendFormed`) 결과가 오면 결과 기록을 잇는다(`ApplyMatchResult`) — 대기열, 지역, 구성원별 (평점, 기다린 시간, ping, 파티 번호, 역할), 팀 평점, 품질 점수, 배정에 걸린 시간, 결과와 평점 변화. 계정 ID는 저장소 안에서만 쓰고 내보낼 때는 가명 번호로 바꾼다.
- **로그**: `LogMatch`(성사마다 한 줄 요약, 배정 실패, 재시작 복구 요약), `LogMatchAudit`(운영 명령, 벌점 변경, host 폐기).
- **Trace**: 주기 구간 `match.cycle`과 그 안의 분할별 구간, 서비스 loop 구간, 위 통계의 호스트 집계.
- **경보로 삼을 값**: `queue.oldest_wait_s`·`queue.at_max` 상승, `host.ready` 0 지속(fleet·지역별), `alloc.failed` 증가, `cycle.overrun`, `service.latency_ms`, `store.errors`·`pending`, `rating.queue` 누적, `join.no_show` 급증, `host.claim_rejected`·`cert_rejected`(공격이거나 설정 오류).

도구:

- **`match-sim`**(Commandlet): 대기열 정의와 인구 모형(도착률, 평점 분포, 파티 크기 분포, 지역 분포와 ping 모형, 취소율) 또는 매치 기록에서 뽑은 요청 열을 가상 시각으로 matcher에 넣는다. 보고: 대기 시간 분포(전체·평점 구간별·파티 크기별), 품질 분포, 성사되지 않은 비율, 허용 폭 단계별 성사 수. 정의를 바꾸기 전에 숫자로 비교하는 용도다. matcher가 순수 함수이고 예산이 작업 단위라 실제 서버와 결과가 같다. 인구 모형의 난수와 분포 변환은 정수 난수기와 `DeterministicMath`로 만든다(플랫폼의 수학 라이브러리에 기대지 않아 golden이 Windows와 Linux에서 같다).
- **`match-cert`**(Commandlet): host 인증서 발급과 확인(12.7절).
- **봇**: `NetBot --match <주소> --queue <이름> --party-size <분포>`는 신원 확인 → 파티 → 대기 → 배정 → 게임 서버 접속 → 종료를 되풀이한다(10.15절의 `store` 방식). 매치메이킹 부하와 전체 흐름의 장시간 시험에 쓴다.
- **프로세스 안 서버**: `net.match.dev_server 1`은 Strata와 개발 구성의 프로세스 안에 `NetMatchService`를 띄운다(`Dev` 신원, `Memory` 저장소, host는 `LocalProcess` 또는 프로세스 안 서버 World). 이 CVar와 기동 코드는 `NetMatchService` 모듈의 것이다(모듈이 로드되면 등록한다). 게임 쪽은 접속할 주소(`net.match.address`)만 보므로 Runtime 모듈이 Developer 모듈에 기대지 않는다. Tryout의 다중 클라이언트(10.16절)가 파티와 매치 흐름을 한 기기에서 본다.
- **조건 시뮬레이터**(10.9절)와 **패킷 캡처**(10.10절)는 이 연결에도 그대로 걸린다. `net-report`는 매치메이킹 메시지 이름을 안다.
- **게임 쪽**: `MatchClient`의 상태·최근 이벤트·지역 ping을 `net.match.client`가 보여 주고, overlay 1에 한 줄(상태, 기다린 시간, 허용 폭 단계)을 더한다. Strata 네트워크 패널에 매치 탭을 요청한다(11.5절).

## 13.6 게임 쪽 API

```cpp
namespace rocks::net {   // NetMatchClient/MatchClient.h
class MatchClient {      // 클라이언트 GameInstance가 소유한다. 전역 없음
public:
    Result<void> Connect(const MatchConnectInfo& info) noexcept;      // 주소, 서버 공개키, 증명을 주는 MatchCredentialSource
    void Disconnect() noexcept;
    MatchClientState State() const noexcept;                          // Offline, Connecting, Idle, InParty, Queued, Proposed, Assigned, InMatch, CreatingSession, InSession

    Result<void> CreateParty() noexcept;
    Result<void> RequestInviteCode() noexcept;
    Result<void> JoinParty(StringView code) noexcept;
    void LeaveParty() noexcept;
    void SetReady(bool ready) noexcept;
    Result<void> SetAttributes(const MatchAttributes& attributes) noexcept;

    Result<void> JoinQueue(Span<const Name> queues, const MatchAttributes& request) noexcept;
    void LeaveQueue() noexcept;
    void Accept(bool accept) noexcept;
    void AcceptRejoin(bool accept) noexcept;

    Result<void> CreateSession(const MatchSessionDesc& desc) noexcept;       // 12.12절
    void CloseSession() noexcept;                                            // 만드는 중이거나 자기가 연 방
    Result<void> FindSessions(const NetSessionQuery& query) noexcept;
    Result<void> JoinSession(NetSessionId session) noexcept;
    Result<void> JoinSessionByCode(StringView code) noexcept;

    MatchClientEvents& Events() noexcept;   // StateChanged, PartyChanged, QueueStatus, Proposed, Assigned, RejoinOffered, Failed, SessionCreated, SessionCreateFailed, SessionsFound, SessionJoined, SessionJoinFailed
};
}
```

- 호출은 요청을 보내는 것이고 결과는 이벤트로 온다. `Result`의 실패는 지금 상태에서 할 수 없는 호출(연결 없음, 파티장 아님 등)이다. 요청 ID·제안 ID는 `MatchClient`가 채운다.
- `MatchClient`와 `MatchHostAgent`는 `NetMatchClient` 모듈의 것이고 엔진 타입을 모른다. 엔진에 잇는 일은 `NetGame`이 한다:
  - `Assigned`·`SessionCreated`·`SessionJoined` 이벤트는 `NetSessionInfo`와 승인 토큰을 준다. `net.match.auto_join 1`(기본)이면 `NetGame`이 클라이언트 `NetHost`의 접속을 바로 시작한다.
  - 게임 서버 쪽 `MatchHostAgent`는 서버 GameInstance가 소유한다(`--match=<주소> --host-cert=<파일> --host-key=<파일>`). 배정을 받으면 `NetGame`이 **`GameInstance::OnMatchAssigned(const MatchAssignment&)`**를 부른다(기본 구현: 배정의 월드를 연다). World가 열리기 전에 오는 일이라 GameDirector가 아니라 GameInstance의 hook이다. 열린 World의 GameDirector는 `GameInstance`에서 배정 내용을 읽는다. 매치가 끝나면 게임이 `ReportResult(const MatchResult&)`를 부른다. 보충은 `OpenBackfill`·`CloseBackfill`이다. 이 hook들은 엔진 런타임 개정 요청이다(11.5절).
- Sparks binding(파티·대기 UI를 스크립트로 짜기)은 NW19에서 `ScriptNet`에 더한다. 표기는 Sparks 문서가 정한다.

## 13.7 UE 대조

UE 5.8에는 매치메이킹 서버가 없다. 인터페이스만 있고 구현은 플랫폼 서비스 몫이다.

| 사실 | 근거 |
| --- | --- |
| 세션 인터페이스에 매치메이킹 시작·세션 찾기·참가 함수가 있다 | `EP/Online/OnlineSubsystem/Source/Public/Interfaces/OnlineSessionInterface.h:473`(`StartMatchmaking`), `:527`(`FindSessions`), `:616`(`JoinSession`) |
| 새 온라인 서비스 계층에도 같은 접점이 있다 | `EP/Online/OnlineServices/Source/OnlineServicesInterface/Public/Online/Sessions.h:819`(`ISessions::StartMatchmaking`). 공통 구현은 `NotImplemented`를 돌려준다(`EP/Online/OnlineServices/Source/OnlineServicesCommon/Private/Online/SessionsCommon.cpp:620–622`) |
| 플랫폼 없이 쓰는 Null 구현은 매치메이킹을 지원하지 않는다 | `EP/Online/OnlineSubsystemNull/Source/Private/OnlineSessionInterfaceNull.cpp:492–497`(경고를 남기고 실패) |
| EOS와 Steam 구현도 지원하지 않는다. 구현이 있는 것은 GDK뿐이다 | `EP/Online/OnlineSubsystemEOS/Source/OnlineSubsystemEOS/Private/OnlineSessionEOS.cpp:2237–2243`, `EP/Online/OnlineSubsystemSteam/Source/Private/OnlineSessionInterfaceSteam.cpp:695–700`(둘 다 "not supported" 경고 뒤 실패), `EP/Online/Microsoft/OnlineSubsystemGDK/Source/Private/OnlineSessionGDK.cpp:266` |

Rocks는 서버를 직접 갖고, 플랫폼 서비스는 5.9절의 `NetSessionProvider` 자리로 나란히 끼운다. 공개 매치메이킹 틀의 "요청·분할·사용자 매치 함수" 구조(Open Match)와 "host 상태와 배정" 구조(Agones)를 참고했고 코드는 가져오지 않는다.

## 13.8 시험

`NetTestBed`에 프로세스 안 `NetMatchService`와 가상 시각을 붙여서 한다. 실제 시계에 기대는 시험은 없다.

| 종류 | 내용 |
| --- | --- |
| matcher 불변식 | 임의의 요청 집합에서: 한 요청이 두 매치에 들지 않는다(여러 대기열에 든 요청 포함), 파티가 나뉘지 않는다, 팀 크기와 역할 자리가 정의와 맞는다, 모든 구성원이 anchor 평점에서 `W` 안이고 끌림 한계 안이다, 공통 지역과 규칙이 구성원 전체에 성립한다, 같은 입력이면 같은 출력이다. seed를 바꿔 대량으로 |
| matcher 진행 | 폭 안에 빈 자리 수만큼의 맞는 1인 요청이 있으면 그 주기에 성사된다. 필요한 역할·파티 크기가 가까운 256개 밖에 있어도 결핍 채우기가 찾는다. 4·4·2 같은 파티 조합이 되돌림으로 풀린다. 작업 상한을 넘겨도 같은 요청이 계속 밀리지 않는다. 대기 상한에서 `Timeout`으로 끝난다 |
| 결정성 | 조각 크기와 loop 간격을 바꿔도 주기의 출력이 같다. 주기 중 들어온 요청·취소가 주기 끝에 반영된다 |
| 시나리오 | 대기 → 성사 → 배정 → 접속, 수락 거절과 재대기, host 응답 없음과 재배정(`Suspect`), host `Lost`와 재등록, host 없음과 시간 초과, 상태별 파티 조작(12.4절의 표 전부), 여러 대기열 동시 대기, 보충(가상 anchor), 재참가와 자리 예약, 보충과 재참가가 같은 자리를 다투는 경우, 플레이어가 여는 방(12.12절의 닫는 까닭 전부, host 없음, 준비 실패와 다시 하기, 준비 중 취소와 `QueueJoin`, 만든 사람보다 먼저 온 코드, 시한 직전에 붙은 만든 사람, 방보다 작은 정원의 적용, 만든 사람이 나간 뒤 남은 방과 그 사람의 새 방·`SessionClose`, 혼자 있던 사람의 재접속, 매치와 host를 다툼) |
| 재접속 | 각 상태(`Queued`·`Proposed`·`Assigning`·`Assigned`, 방의 `Creating`·`WaitingCreator`)에서 끊겼다 붙으면 그 상태의 메시지를 다시 받는다. 옛 제안 ID의 `MatchAccept`가 버려진다. 재개 토큰으로 붙고, 만료되면 새 증명을 요청한다 |
| 토큰 | 서명·만료·audience·명단·난수 재사용·종류(`Match`·`Session`) 검사가 각각 거절한다. 받는 쪽 벽시계가 ±10분 틀려도 판정이 같다. 키 교체 중 두 키가 모두 통한다. 용도가 다른 서명이 통하지 않는다 |
| 신뢰 경계 | 증서 없는 host의 매치 신고와 결과, 남의 증서를 든 host, 폐기한 host, `Listing` 권한 host의 결과 보고, fleet 상한을 넘는 등록, 방 증서로 낸 결과와 보충, 남의 세션 ID를 실은 광고, 클라이언트가 꾸민 대기 증명·파티 증서, 허용되지 않은 속성, `source: "server"` 속성을 클라이언트가 넣은 경우가 각각 거절된다 |
| 대기 증명 | 재시작 없이 낸 증명, 나갔다 다시 들며 낸 옛 증명, 구성원이 바뀐 파티가 낸 증명, 같은 요청 ID를 두 번, 창이 지난 뒤가 모두 지금 시각으로 들어간다. 정상 재시작만 들어온 시각을 잇는다 |
| 재시작 | `NetMatch`를 내렸다 올린 뒤 증서로 host 목록·진행 중 매치·방이 복구된다. 같은 참가 코드가 그대로 통한다. 배정 도중에 죽은 경우 못 받은 구성원이 다시 붙으면 그 매치의 `MatchAssigned`를 받고 대기열에 중복으로 들지 않는다. 복구 유예 동안 성사가 없다. 파티가 가장 높은 구성 순번으로 복원된다 |
| 결과 한 번만 | 답을 보내기 전에 죽은 경우(디스크 반영 전·후)와 host의 재전송, 재시작 뒤 여러 host가 한꺼번에 보내는 결과에 같은 계정이 겹친 경우 모두 결과가 한 번씩 반영된다 |
| 평점 | 갱신식의 기준 값(손으로 계산한 2팀·3팀 경우), 대칭성(`mu`·`sigma`가 같은 두 팀이면 이긴 쪽이 얻는 만큼 진 쪽이 잃는다), 평점이 같은 두 팀이 비기면 `mu`가 그대로다, 중도 이탈 규칙, Windows와 Linux의 결과가 bit까지 같다 |
| 모의 실행 golden | 고정 인구 모형의 `match-sim` 보고가 golden과 같다(정의나 matcher를 바꿀 때 차이를 본다). 두 플랫폼에서 같다 |
| 규모 | 요청 10,000의 주기 작업량과 시간, 연결 20,000의 메모리(가상 소켓)와 유휴 datagram 수, 재시작 뒤 20,000 연결의 재접속 폭주에서 검증 중인 연결이 쫓겨나지 않는다, 주기 안 heap 할당 0 |

## 13.9 유니티·구글 대조(NWD200)

**사용자 결정(2027-01-01): 매치메이킹은 유니티(Unity Matchmaker)와 구글(Open Match)의 시스템을 기준으로 만든다.** 12장은 Open Match의 구조만 참고했고 유니티와는 견주지 않았다. 아래는 공개 문서로 확인한 것과 12장의 차이다. 더할 것의 형식과 규칙은 NW18의 첫 일로 확정하고 교차 검증을 받은 뒤에 구현한다. 그때까지 12장의 본문은 그대로 둔다.

더할 것:

| 더할 것 | 본뜬 것 | 12장의 지금 |
| --- | --- | --- |
| **풀**: 대기열 하나를 조건으로 나눈다. 앞의 풀에 맞지 않은 요청은 다음 풀로, 어디에도 맞지 않으면 기본 풀로 간다. 풀마다 팀·규칙·호스팅이 다를 수 있다 | 유니티의 queue와 pool | 대기열마다 정의가 하나다(12.3절) |
| **단계 완화**: 규칙마다 "몇 초 뒤에 기준값을 바꾸거나 켜거나 끈다"를 여러 단계로 적는다. 기다린 시간은 가장 오래된 것·평균·가장 새 것 가운데 고른다 | 유니티의 relaxation(`AtSeconds`, `AgeType`) | 평점·팀 차·ping은 초당 일정하게 넓어지고, 규칙은 한 번에 풀리기만 한다(12.5절) |
| **팀의 모양**: 팀마다 정의를 따로 두고(5 대 1 같은 비대칭), 팀 수와 인원에 최소·최대를 둔다. 최소를 시간에 따라 낮춘다 | 유니티의 team 정의 | 모든 팀이 `count × size`로 같고 `partial`이 한 번만 낮춘다 |
| **규칙의 종류**: 크기 비교, 목록에 든 값인지, 부정, 구성원 값의 합·평균·최소·최대·중앙값·수, 팀 안에서만 보는 규칙 | 유니티의 rule과 data operation | `equal`·`difference`·`overlap`·`distinct`, 매치 전체에만 |
| **매치 함수**: 대기열의 매치 구성을 통째로 게임의 C++ 함수로 바꾼다. 풀의 요청을 받아 매치의 목록을 돌려준다. 한 요청이 두 매치에 들었는지는 `NetMatch`가 검사한다 | Open Match의 match making function | `MatchRule`로 조건만 더할 수 있고 구성 방법은 바꿀 수 없다 |
| **손실률**: 지역을 고를 때 ping과 함께 본다 | 유니티의 QoS | ping만 본다(13.1절) |
| **나눠 시험하기**: 풀의 변형을 둘 이상 두고 비율대로 요청을 보내, 대기 시간과 품질을 변형마다 잰다 | 유니티의 A/B 시험 | 없다. 급하지 않아 NW19에서 한다 |

이미 같은 것: 요청과 속성, 지역 측정, 대기열끼리 섞지 않기, 서버 배정을 바깥 접점으로 두기(유니티의 allocate·poll 함수, 12장의 `MatchHostAllocator`), 도는 매치의 보충과 기한.

따르지 않는 것:

| 그쪽 방식 | 까닭 |
| --- | --- |
| 클라이언트가 1초마다 상태를 묻고, 게임 서버가 1초마다 보충 요청을 승인한다 | `NetMatch`는 양쪽과 이어져 있어 바뀔 때 바로 알리고, 끊기면 안다(NWD46) |
| 겹친 매치를 평가 단계에서 가린다(Open Match 1) | 모아서 기다리는 시간이 지연이 된다. Open Match 2도 같은 까닭으로 없앴다. `NetMatch`는 분할을 차례로 처리해 겹치지 않고, 매치 함수의 결과만 검사한다 |
| 상태를 Redis로 복제하고 서버를 여러 대로 늘린다(Open Match 2) | 첫 구현은 한 프로세스다(12.1절). 11.6절 Q4의 규모를 넘을 때 다시 본다 |
| 파티, 수락 확인, 평점, 재참가, 승인 토큰이 없거나 다른 서비스의 몫이다 | 12장에 이미 있고 그대로 둔다 |

근거(2027-01-01에 읽음):

- 유니티: [queue와 pool](https://docs.unity.com/en-us/matchmaker/advanced-topics-queues-pools), [rule](https://docs.unity.com/en-us/mps-sdk/matchmaking/mm-rules), [relaxation](https://docs.unity.com/en-us/mps-sdk/matchmaking/rule-relaxations), [QoS](https://docs.unity.com/en-us/mps-sdk/matchmaking/mm-qos), [보충](https://docs.unity.com/en-us/mps-sdk/matchmaking/mm-backfill), [요청의 흐름](https://docs.unity.com/en-us/mps-sdk/matchmaking/mm-ticket-flow), [호스팅](https://docs.unity.com/en-us/mps-sdk/matchmaking/mm-hosting-providers), [A/B 시험](https://docs.unity.com/en-us/mps-sdk/matchmaking/ab-testing), [상한](https://docs.unity.com/en-us/matchmaker/matchmaker-rate-limits)
- 구글: [Open Match 2](https://github.com/googleforgames/open-match2)와 그 `docs/ADVANCED.md`·`docs/MIGRATION.md`, [evaluator](https://open-match.dev/site/docs/guides/evaluator/), [매치 함수](https://open-match.dev/site/docs/guides/matchmaker/matchfunction/), [보충](https://open-match.dev/site/docs/guides/backfill/)
- 아직 확인하지 못한 것: Open Match 2의 풀 조건의 종류와 보충, 유니티의 요청 상태 이름과 시한. NW18에서 소스와 문서로 확인한다.
