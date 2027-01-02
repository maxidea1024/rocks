# 10. 진단·통계

[표지](README.ko.md)

네트워크 문제는 재현이 어렵고 원인이 여러 계층에 걸친다. 그래서 계측 지점과 도구를 기능과 같은 단계에 만든다(11.3절의 단계마다 "진단" 칸이 있다). 이 장이 요구하는 것은 다른 장의 자료 구조에 이미 반영돼 있다: 패킷 송신 기록(3.4절), 필드 변경 순번(6.5절), 연결별 객체 레코드(7.5절), 예측 상태 이력(9.7절)이 그대로 진단 자료다.

## 10.1 원칙과 단계

1. **모든 버림과 거절은 센다.** 조용히 버리는 것은 상대에 대한 응답뿐이다. 사유별 카운터가 있고 연결 이벤트 이력에 남는다.
2. **모든 bit의 주인을 알 수 있다.** 패킷의 어느 구간이 어느 frame·객체·타입·필드·RPC인지 추적할 수 있다(10.8절).
3. **"왜"에 답한다.** "이 객체가 왜 저 클라이언트에 안 보이나", "왜 늦게 가나", "왜 보정이 났나"에 명령 하나로 답한다(10.11·10.12절).
4. **문제가 난 뒤에도 볼 수 있다.** 최근 패킷과 사건을 ring에 두고 문제가 나면 파일로 떨군다(10.10·10.13절).
5. **재현할 수 있다.** 망 조건은 seed로 주입하고 시험은 가상 시각으로 돈다(10.9절, 11.4절).
6. **비용을 단계로 나눈다.**

| 단계 | 내용 | 켜짐 | 비용 목표 |
| --- | --- | --- | --- |
| 0 | 호스트·연결 단위 카운터와 gauge, 사유별 버림, tick 시간, 연결 이벤트 이력 | 항상(배포 포함) | 네트워크 단계 CPU의 0.5% 이하 |
| 1 | 타입·RPC·필터·frame 종류별 byte와 횟수, 히스토그램, 단계별 Trace 구간, 캡처 ring | 개발 빌드 기본. 배포 서버는 `net.stats.detail 1`로 | 3% 이하 |
| 2 | 필드별 bit, 객체 timeline, bit 주석 달린 캡처, 검증 도구(dirty·checksum·경계 표식) | 요청할 때 | 제한 없음(쓰는 동안만) |

비용 목표는 NW9의 규모 시험에서 단계를 켜고 끄며 잰다(11.4절).

## 10.2 통계 등록부

```cpp
namespace rocks::net {   // NetBase/NetStat.h·NetStatBlock.h
enum class NetStatKind : uint8 { Counter, Gauge, Histogram };
enum class NetStatScope : uint8 { Host, Lane, Connection, Schema, Rpc, Filter, Queue, Fleet };   // Queue·Fleet은 매치메이킹(13.5절)

class NetStat {        // 통계 하나의 정적 서술. 등록하면 범위 안의 칸 번호를 받는다
public:
    consteval NetStat(const char* name, NetStatKind kind, NetStatScope scope, uint8 tier, NetStatUnit unit, const char* help);
};
extern constinit NetStat StatPacketSent;   // 정의는 모듈의 .cpp에 하나

class NetStatBlock {   // 한 범위 인스턴스(연결 하나, lane 하나)의 값 묶음. 쓰는 쪽 하나만 건드린다
public:
    void Add(const NetStat& stat, uint64 value = 1) noexcept;
    void Set(const NetStat& stat, double value) noexcept;
    void Record(const NetStat& stat, double value) noexcept;   // 히스토그램
};
}
```

- 통계는 정적 서술 `NetStat`으로 선언하고 모듈이 시작할 때 등록부(`NetStatRegistry`)에서 범위별 칸 번호를 받는다. 등록은 블록을 만들기 전에 끝나야 한다(블록의 크기는 만들 때 정해진다). 등록부는 서술의 표일 뿐이고 값은 갖지 않는다. 이름 문법은 컴파일 때 검사한다. 이름은 소문자 점 경로 `net.<영역>.<이름>`이고 마디는 `[a-z][a-z0-9_]*`다(Config D7의 이름 문법 — CVar·콘솔 명령과 같다. 이 문서의 CVar와 명령 이름도 모두 이 문법이다). 타입·RPC·필터 이름이 들어가는 마디(`schema.<타입>` 등)는 그 이름을 그대로 쓴다. 통계 이름은 CVar 이름과 겹치지 않게 짓는다.
- 값은 범위 인스턴스마다 `NetStatBlock`에 둔다. 뜨거운 경로의 증가는 잠금도 원자적 읽기-쓰기도 없는 덧셈이다(칸은 relaxed로 읽고 써서 집계하는 스레드가 도중에 읽어도 값이 찢어지지 않는다): 수신 lane은 lane 블록에, 연결 작업은 그 연결 블록에 쓴다. `NetSend` 6단계(게임 스레드)가 합친다.
- 연결 범위 값은 호스트 범위로 자동 집계된다(합, 그리고 gauge는 연결 사이 분포 p50·p95·최댓값).
- 히스토그램은 고정 로그 bucket이다. 단위(`NetStatUnit`)가 가장 작은 bucket의 경계를 정하고 2배 구간마다 bucket 넷을 둔다(분위 값의 오차 25% 이하). 기록할 때 할당이 없다.
- 집계와 발행은 `NetStatPublisher`가 한다. host마다 하나를 두고 lane·연결 블록을 붙였다 뗀다. 뗀 블록의 누적값은 host 합계에 남기고 블록은 0으로 돌린다(연결이 끊겼다고 합계가 줄지 않고, 다시 붙여도 두 번 세지 않는다).
- **발행**: `net.stats.interval`(기본 1 s)마다 (a) 호스트 집계를 `TraceCounter`로 내고 (b) 초당 값으로 바꿔 120 s 이력 ring에 넣는다(overlay 그래프, Strata 패널, 콘솔이 읽는다). 연결·타입·RPC 범위 값은 이력 없이 지금 값과 누적값만 둔다(질의로 읽는다).
- `TraceCounter`는 정적 객체라 host마다 따로 둘 수 없다. Trace에는 역할을 붙인 이름(`net.sv.<…>`·`net.cl.<…>`)으로 내고, 한 프로세스에 같은 역할의 host가 여럿이면(봇, 시험, Tryout 다중 클라이언트) 카운터와 host gauge는 합을 낸다. 연결 사이 분포와 히스토그램의 중앙값·p95(`<이름>.p95`)는 더해도 뜻이 없으므로 마지막으로 발행한 host의 값이다. host별 값은 host가 가진 이력 ring과 질의로 본다.
- 세는 단계는 블록이 갖는다(`NetStatPublisher::SetDetail`이 붙은 블록에 넣는다 — host마다 다를 수 있다). 단계 1·2 통계는 꺼져 있으면 `Add`가 분기 하나로 끝난다.
- 범위나 종류가 다른 통계를 블록에 넣는 것은 코드 오류라 Fatal이다. 초기화하지 않은 블록과 등록하지 않은 통계는 세지 않는다. 아직 값을 넣지 않은 gauge는 연결 사이 분포에서 뺀다(재지 않은 RTT 0이 중앙값을 끌어내리지 않게).
- 타입·RPC·필터 범위의 통계는 이름이 실행 중에 정해지므로 `NetStatPublisher`에 붙이지 않는다. 각 표(schema·RPC·필터)가 블록을 갖고 질의로 낸다.
- `net.stats.reset`은 누적값을 0으로 돌린다(시험 구간 측정용).

## 10.3 통계 표

범위: H 호스트, L lane, C 연결, S 타입, R RPC, F 필터. 숫자는 단계다.

| 영역 | 이름(`net.` 생략) | 범위·단계 |
| --- | --- | --- |
| 소켓 | `socket.recv_datagrams`·`recv_bytes`·`sent_datagrams`·`sent_bytes`, `socket.send_blocked`(송신 버퍼 참), `socket.send_failed`(그 datagram만의 실패), `socket.recv_overflow`(OS 버림), `socket.recv_truncated`(buffer보다 김), `socket.batch_size`(히스토그램), `socket.send_dropped`(송신 버퍼가 풀리지 않아 끝점이 버림. 수신 lane이 내지 못한 `Ping`도 든다), `socket.sim_dropped`(조건 시뮬레이터가 버림), `socket.unknown_type`, `socket.unknown_index`, `socket.recv_queue_full`(줄이 차서 수신 lane이 읽기를 멈춘 횟수, 7.52절), `socket.lane_pings`(게임 스레드가 멈춘 동안 수신 lane이 보낸 `Ping`, 7.53절), `socket.lane_busy_ns`(수신 lane이 일한 시간), `socket.sent_wire_bytes`·`recv_wire_bytes`(UDP·IP 머리 포함, 7.56절) | L·0 |
| handshake | `handshake.hello`·`cookie_sent`·`cookie_forced`·`welcome`·`completed`, `handshake.dropped.rate`·`.format`·`.half_open_full`·`.bad_key`·`.full`(연결 수 상한)·`.address`(같은 `Hello`가 다른 주소에서 옴), `handshake.time_ms`(히스토그램) | H·0 |
| 암호 | `crypto.seal_ns`·`open_ns`(표본 측정), `crypto.open_failed`, `crypto.replay_rejected` | 시간은 L·1, 나머지는 L·0 |
| 패킷 | `packet.sent`·`recv`·`sent_bytes`·`recv_bytes`·`lost`·`late`·`duplicate`, `packet.ack_unknown`, `packet.record_pool_full`, `packet.size`(히스토그램), `packet.wasted_bits`(NW5 — bit 단위로 채우는 frame이 생길 때), `packet.per_tick`(히스토그램) | C·0 |
| frame | `frame.<종류>.bytes`·`count`(종류 13개, 3.5절) | C·1 |
| 연결 품질 | `conn.rtt_ms`·`rtt_var_ms`·`rtt_min_ms`, `conn.loss_pct`(1 s)·`conn.loss_long_pct`(10 s), `conn.ack_delay_ms`, `conn.violations`, `conn.open_failed`, `conn.recv_limit_dropped`, `conn.recv_queue_full`, `conn.recv_retried`(지금 받을 수 없어 ACK하지 않은 패킷), `conn.unstable_seconds` | C·0 |
| 대역 | `rate.current`, `rate.adjust_down`·`adjust_up`, `budget.used_bytes`·`budget.deferred_bytes`, `budget.exhausted_ticks` | C·0 |
| 신뢰 | `reliable.sent`·`resent`·`delivered`, `reliable.queued_bytes`, `reliable.window_full`, `reliable.reorder_depth` | C·0 |
| 주소 이동 | `path.migrated`(확인하고 주소를 바꿈), `path.probe_failed`(확인하지 못함) | C·0 |
| 세션 | `session.join.accepted`·`rejected.<사유>`, `session.join.pending`(gauge)·`pending_timeout`, `session.join.auth_ms`·`time_ms`, `session.initial_sync.levels_ms`·`sync_ms`·`bytes`·`objects`·`blocked`·`timeouts`(6.68절), `session.close.<사유>`·`by_peer`, `session.reconnect.ok`·`expired`, `session.players`(gauge — 참가했거나 승인을 기다리는 수), `query.recv`·`answered`·`limited` | H·0 |
| 복제 | `repl.objects`(gauge), `repl.dirty_objects`, `repl.quantized`·`repl.quantized_shared`(그 가운데 worker가 할 수 있던 것 — 7.37절)·`repl.unchanged_after_quantize`, `repl.missed_dirty`(6.4절), `repl.client_writes`(클라이언트의 코드가 받은 필드를 쓴 횟수 — 6.45절, 켰을 때만), `repl.created`·`destroyed`, `repl.create_replaced`·`destroy_unknown`·`destroy_ignored`(떼어 내기를 기다리는 자리에 온 파괴), `repl.stale_block_records`, `repl.epoch_skipped`, `repl.level_blocks`·`repl.level_block_pending`·`repl.untouched_objects`(gauge)·`repl.level_reports`·`repl.level_late_binds`·`repl.level_reloads`(6.57절), `repl.asset_waiting`(gauge), `repl.slots_awaiting_reuse`(gauge), `repl.records_sent`, `repl.large_records`(메시지로 보낸 레코드), `repl.large_waiting`(대기열에 자리가 없어 기다린 횟수), `repl.deferred`(메모리가 없어 뒤로 미룬 필드와 큰 레코드), `repl.oversize`(메시지에도 들어가지 않아 보내지 않은 것), `repl.initial_overwritten`(`OnAwake`가 덮은 받은 값)·`repl.suppressed_notifications`(값을 쓰는 동안 나온 다른 필드의 통지)·`repl.finish_failed`(만들기를 끝내지 못함)·`repl.previous_lost`(이전 값을 복사하지 못함) — 6.19절, `repl.detached`, `repl.detached_unfinished`(마지막 값을 다 쓰기 전에 번호가 다시 쓰이거나 받는 쪽을 비워 놓은 것), `repl.checksum_mismatch`, `repl.apply_retry`·`apply_rejected`·`apply_dropped`·`entries_skipped`, `repl.resent_records`, `repl.tokens`·`token_bytes`·`tokens_full`, `repl.local_replicated_class`, `repl.unresolved_refs`, `repl.waiting_parent`(gauge. 붙을 부모를 기다리느라 끝내거나 옮기지 못한 객체 — 6.32절), `quantize.clamped`·`rejected` | H·0, C·0 |
| 복제(타입) | `schema.<타입>.bytes`·`records`·`creates`·`resent`, `schema.<타입>.field.<필드>.bits`·`count` | S·1, 필드는 2 |
| 관심(7.31절) | 호스트: `interest.cell_moves`·`candidates`(거리를 잰 수)·`instant`·`instant_deferred`·`full`·`full_forced`, `interest.everywhere`(gauge). 연결: `interest.scope_size`(gauge)·`leave_pending`(gauge)·`entered`·`left`. 사용자 필터의 수와 시간은 통계가 아니라 `net.filters`가 보여 준다 | H·0, C·0 |
| 우선순위(7.31절) | `priority.unsent_passes`(gauge)·`pending`(gauge)·`starved`(gauge)·`max_wait_ticks`(gauge), `priority.deferred`, `lod.skipped` | C·0 |
| delta | `delta.partial`·`whole`, `delta.saved_bits`, NW10c에서 `delta.baseline_miss`·`history_bytes`(7.75절) | H·1 |
| RPC | 8.19절의 표와 까닭(`rpc.called`·`local`·`queued`, `enqueued`·`confirmed`·`unreliable_sent`, `received`·`executed`·`empty`·`duplicate`, 쪽마다의 버린 까닭), `rpc.queue_depth`·`waiting`(gauge), `rpc.<이름>.calls`·`bytes`·`drops` | C·0, R·1 |
| 시계 | `clock.margin_ticks`(최소·평균·히스토그램), `clock.scale`, `clock.resets`, `clock.server_lag_ms`, `interp.delay_ms`, `interp.extrapolated`·`starved` | C·0 |
| 입력 | `input.sent`·`redundant`, `input.missed`·`late`·`too_early`·`unknown_slot`·`neutral_new`, `input.queue_depth`(히스토그램), `input.repeat_run` | C·0 |
| 예측 | `predict.matched`·`corrections`·`snaps`·`skipped`, `predict.resim_ticks`(히스토그램), `predict.error_cm`(히스토그램), `predict.resim_ms` | C·0 |
| 되감기 | `rewind.queries`, `rewind.clamped`·`clamped_ms`, `rewind.candidates`, `rewind.ns`, `rewind.history_bytes` | H·0 |
| tick | `tick.measured_hz`, `tick.duration_ms`(히스토그램), `tick.dropped`, `tick.overrun`, `tick.network_ms`, `tick.stage.<단계>.ms`(2.6·7.33절의 단계마다)·`work_ms`, `tick.stage.workers`, `tick.stage.repaired`(부동소수점 환경을 고쳐 돈 횟수) | H·0, 단계별 시간은 1 |
| 메모리 | `mem.total_bytes`, `mem.store_bytes`, `mem.connection_bytes`, `mem.record_pool_bytes`, `mem.history_bytes`, `mem.capture_bytes`, `mem.tick_allocs` | H·1 |

- 표의 이름은 각 장에서 언급한 것과 같다. 새 계측 지점을 더할 때는 이 표에 먼저 올린다.
- 클라이언트도 같은 통계를 가진다(연결이 하나다).

## 10.4 Trace

[Trace](../TraceSystem.ko.md)의 채널과 구간을 쓴다.

| 채널 | 내용 | 기본 |
| --- | --- | --- |
| `net` | 단계 구간: `net.receive`, `net.reconcile`, `net.step.begin`·`end`, `net.interpolate`, `net.send.*`(7.9절 표의 이름) | 켬 |
| `net.detail` | 연결 작업 하나하나의 구간(연결 번호 인자), 양자화 작업의 구간 | 끔 |
| `net.packet` | 패킷 송수신 mark(연결, 번호, 크기, frame 요약) | 끔 |
| `net.object` | 객체 생성·파괴·범위 들어옴·떠남 mark | 끔 |
| `net.rpc` | RPC 송신·실행 mark(이름, 크기) | 끔 |
| `net.predict` | 보정 mark(객체, 크기, 재실행 tick 수), 시계 재설정 | 켬 |
| `net.conn` | 연결 이벤트 이력과 같은 사건 | 켬 |

- 10.2절의 호스트 집계는 `counter` 채널로 나간다. `net.tick` 카운터(서버 tick 번호)를 매 tick 내서 `.rtrace`의 다른 구간과 tick을 맞춰 볼 수 있다.
- `trace-report`에 `--net` 절을 더한다: 단계별 시간 분포, tick 시간 상위 구간, 보정 timeline.

## 10.5 로그

| 카테고리 | 내용 |
| --- | --- |
| `LogNet` | 호스트 시작·종료, 설정 요약 |
| `LogNetSocket` | 소켓 열기·오류, 주소 차단 |
| `LogNetConn` | 연결 상태 변화, 종료 사유와 이벤트 이력 dump |
| `LogNetSession` | 접속 요청·검증·거절 상세, 전환, 재접속 |
| `LogNetRepl` | schema 등록, 한도, 놓친 통지, 경계 표식 오류 |
| `LogNetRpc` | 버림·검증 실패(RPC 이름) |
| `LogNetPredict` | 보정 기록(켰을 때), 시계 재설정 |
| `LogNetMetrics` | 운영 지표 줄(10.14절) |
| `LogNetAudit` | 운영 조치의 감사 기록: `net.server.exec`와 클라이언트가 보낸 치트(8.18절), 추방·차단. 계정, 연결, 문구를 남기고 배포 빌드에서도 `Info`다 |

- 모든 줄은 구조화 인자로 `conn`(연결 번호), `tick`을 싣는다. 예: `Log::Warning(LogNetConn, "Connection {Conn} closed: {Reason} after {Seconds}s (rtt {RttMs}ms, loss {LossPct}%)", …)`.
- 같은 연결의 같은 경고는 1 s에 한 줄로 묶고 묶인 수를 덧붙인다(홍수 방지).
- 주소: `net.log.mask_address`(배포 기본 1)면 IPv4 마지막 octet과 IPv6 뒤 80 bit를 가린다. 승인 토큰·키는 어떤 로그에도 쓰지 않는다.
- 접속 한 건의 요약 줄(handshake·승인·로드·초기 동기화 시간)은 배포 빌드에서도 `Info`로 남긴다.

## 10.6 콘솔 명령과 CVar

명령(`cvar::Command`). 클라이언트에서 서버 쪽 질의를 부르면 개발 빌드 RPC(8.7절)로 서버에서 실행되고 결과가 돌아온다.

| 명령 | 내용 |
| --- | --- |
| `net.status` | 호스트 요약: 형태, tick rate, 연결 수, in/out kbps, tick 시간, 경고 |
| `net.conns` | 연결 목록: 번호, 플레이어, 주소, 상태, RTT, 손실, rate, kbps, 범위 크기, 굶음 |
| `net.conn <번호>` | 연결 상세와 이벤트 이력 |
| `net.stats [영역] [연결]` | 통계 값(초당·누적) |
| `net.stats.reset` | 누적값 초기화 |
| `net.top objects\|schemas\|fields [연결]` | byte 상위 목록(10.8절) |
| `net.object <번호\|이름> [연결]` | 객체 복제 상태(6.42절) |
| `net.dump_state [연결]` | 저장소 전체를 글로 쓴 파일(6.44절) |
| `net.why <객체> [연결]` | 범위·전송 판정의 까닭(7.31절) |
| `net.scope <연결>` | 그 연결이 받는 것과 까닭, 오래 기다린 것, 최근에 들고 난 것(7.31절) |
| `net.schema <타입>`·`net.schemas` | schema 내용·목록 |
| `net.rpcs [이름]` | RPC별 호출·byte·버림과 남아 있는 객체(8.19절) |
| `net.grid` | 관심 격자의 층마다의 수, 몰린 칸, 반경이 큰 타입(7.31절) |
| `net.filters` | 사용자 필터마다 객체 수, 물은 수, 걸린 시간(7.31절) |
| `net.sim …` | 조건 시뮬레이터(10.9절) |
| `net.capture start\|stop\|dump [연결]` | 패킷 캡처(10.10절) |
| `net.kick <연결> [문구]`·`net.server.exec <명령>` | 운영(Admin) |
| `net.open <주소>`·`net.disconnect`·`net.reconnect` | 접속(Config D7에 따라 명령 이름도 마디 둘 이상이다) |

- 명령은 살아 있는 끝점을 알아야 한다. 끝점의 소유자가 `NetDiagnostics` 객체를 두고 이름과 함께 끝점을 넣었다 뺀다. 콘솔 명령의 대상도 소유자가 이 객체로 묶는다(`TryBindCommands`). 전역 목록은 없다. 통신 동작은 이 객체를 보지 않는다.
- 연결을 가리키는 글은 `3`(어느 끝점이든 3번 연결)이나 `server:3`(그 끝점의 3번 연결)이다. 번호만 주면 살아 있는 연결을 먼저 찾는다. 끝점만 가리킬 때는 `server`다. 끝난 연결도 끝점마다 최근 32개까지 이벤트 이력과 함께 볼 수 있다.
- NW2의 명령은 `net.conns`·`net.conn`·`net.stats [영역]`·`net.stats.reset`·`net.sim`·`net.sim.conn`·`net.sim.freeze`·`net.capture`다. NW3은 `net.sim.rebind`·`net.sim.fail_path`를 더한다. 나머지는 그 기능의 단계에서 더한다.
- 진단 CVar는 `net.debug.*`(검증·그리기), `net.stats.*`, `net.capture.*`, `net.sim.*`, `net.log.*`다. 각 절에 적었다. 기능 CVar는 해당 장에 있다. 전체 목록은 `cvar.list net.`로 본다(Help 문구가 있다).
- `net.debug.*`와 `net.sim.*`는 `Cheat` 표시 CVar다(배포 클라이언트에서 바꿀 수 없다).

## 10.7 화면 overlay

`net.overlay 0–3`. 그리기는 UI 쪽 몫이고 `NetDiagnostics`가 값을 준다.

| 단계 | 내용 |
| --- | --- |
| 1 | 한 줄: ping(RTT), 손실 in/out %, in/out kbps, 입력 여유(tick), 보정/s. 경고 표시: 불안정, 굶음, 시계 재설정, 서버 지연 |
| 2 | + 60 s 그래프: RTT·흔들림, 손실, tick별 송수신 byte(frame 종류별 쌓기), 입력 여유, 보간 지연, 보정 크기 |
| 3 | + 타입별 byte 상위, RPC 빈도, 범위 크기·보낼 것·굶음, 서버 tick 시간 |

- NW3은 단계 1의 값과 한 줄 글(`NetDiagnostics::TryMakeOverlay`)을 만든다. 있는 값(RTT, 손실, kbps, `rate`, 불안정)만 싣고 입력 여유·보정은 그 기능의 단계(NW11)에서 더한다. 손실은 보낸 쪽만이다(상대의 손실률은 `Clock` frame이 생기는 NW11에서 받는다). `net.overlay` CVar와 화면에 붙이는 것은 게임이 연결을 갖는 NW4 뒤다.
- 단계 1은 배포 빌드에도 있다(게임의 "네트워크 상태 표시" 옵션용). 2·3은 개발 빌드다.
- 클라이언트 overlay의 서버 쪽 값(서버 tick 시간, 그 연결의 굶음)은 `Clock` frame과 개발 빌드 `Debug` frame으로 온다.

## 10.8 대역 프로파일

"대역을 누가 쓰나"에 답한다.

- **단계 1**: 연결 작업이 레코드를 쓸 때 앞뒤 bit 위치의 차를 타입 블록에 더한다(`schema.<타입>.bytes`). RPC·frame 종류도 같다. 레코드당 뺄셈 두 번이다.
- **단계 2**: `net.stats.fields 1`이면 복제가 필드를 쓸 때마다 타입, 필드, bit 수를 `NetTrafficLog`에 적는다. 필드별 통계가 여기서 나오고, 캡처 주석(7.65절)도 같은 기록에 자리를 더해 만든다.
- `net.top`: 지난 1 s의 bit 순으로 20줄(6.43절). RPC의 수는 `net.rpcs`(8.19절)가 보인다. `schemas`는 단계 1, `objects`·`fields`와 연결별은 단계 2(`net.stats.fields`)다.
- 보고 항목: 타입별 `byte/s`, 레코드당 평균 bit, 헤더 비율(index·mask·tick), 재전송 비율, delta 절약. "필드 값보다 헤더가 큰 타입"을 바로 찾을 수 있다.
- 정적 추정: `net.schema <타입>`은 필드마다 번호·이름·종류·최대 bit·조건·지정자와 줄이지 않은 벡터의 표시, 상태 크기, schema 해시를 보여 준다. 만들 수 없는 타입이면 필드 이름과 이유를 보여 준다. 연결이 없어도 된다(설계 단계에서 본다).

## 10.9 조건 시뮬레이터

`NetSocket` 위의 층(3.1절)이다. 모든 backend에서 같고, 메모리 소켓에서는 가상 시각으로 돈다.

| CVar | 뜻 |
| --- | --- |
| `net.sim.loss` | 손실 % |
| `net.sim.loss_burst` | 손실이 이어지는 평균 길이(2 상태 모델). 손실률은 그대로 두고 몰리는 정도만 바꾼다. 1 이하면 패킷마다 독립이다 |
| `net.sim.delay`·`net.sim.jitter` | 지연 ms와 흔들림 ms. 흔들림만으로는 순서가 바뀌지 않는다(앞 패킷보다 먼저 내보내지 않는다. 그래서 패킷이 촘촘하면 평균 지연이 두 값의 합에 가까워진다). 각각 한 시간까지다 |
| `net.sim.reorder` | 순서가 바뀌는 패킷 %. 뽑힌 패킷은 20–60 ms 더 붙잡고 뒤 패킷을 먼저 보낸다 |
| `net.sim.duplicate` | 중복 % |
| `net.sim.corrupt` | bit를 뒤집는 % (열기 실패 경로 시험) |
| `net.sim.rate_limit` | byte/s 상한(넘치면 버림) |
| `net.sim.direction` | `In`·`Out`·`Both` |
| `net.sim.seed` | 난수 seed. 같은 seed와 같은 송신 순서면 같은 결과 |
| `net.sim.preset` | 묶음: `Good`(20±2 ms, 0%), `Average`(60±10, 1%), `Poor`(120±30, 3%, burst 2), `Mobile`(90±40, 2%, burst 4, reorder 1%), `Terrible`(250±80, 10%, burst 4, dup 1%). 출발값이고 프로젝트 설정으로 바꾼다 |

- 서버에서는 연결별로 건다: `net.sim.conn <번호> <설정…>`. 클라이언트마다 다른 조건을 한 서버에서 시험한다. NW2에서 설정은 묶음 이름 하나다(`net.sim.conn 3 Poor`).
- 그 밖의 주입: `net.sim.freeze <ms>`(그 시간 동안 송수신 멈춤 — hitch·일시 단절), `net.sim.rebind [끝점]`(소켓을 새 port로 다시 연다 — 주소 이동), `net.sim.fail_path <연결>`(그 연결의 지금 주소와 오가는 패킷을 전부 버림 — 주소 이동과 timeout 시험. `net.sim.conn <연결>`에 다른 조건을 걸면 풀린다. 상대가 주소를 옮긴 뒤에는 옛 주소만 막힌 채로 남는다).
- 지연은 한쪽 방향의 값이다. `both`면 왕복 시간이 두 배만큼 는다.
- 붙잡는 패킷은 65,536개까지다(넘치면 버리고 센다). 상태를 따로 갖는 상대는 4,096개까지이고 넘친 상대는 한 상태를 나눠 쓴다(위조한 출발 주소가 메모리를 채우지 못하게).
- 난수는 방향·상대마다 다른 stream이고 패킷마다 같은 수를 뽑는다. 한 항목의 값을 바꿔도 다른 항목의 결과(어느 패킷이 손실되는지)는 그대로다.
- 기다리는 패킷은 다음 송신·수신·대기 호출 때 시각을 보고 내보낸다. 자체 스레드는 없다. 수신 대기(`TryWaitReadable`)는 가장 이른 내보낼 시각에 맞춰 깬다.
- 배포 클라이언트에는 컴파일되지 않는다(`ROCKS_WITH_NET_SIMULATION` 0). 서버는 `--allow-net-sim` 인자가 있을 때만 켤 수 있다.

## 10.10 패킷 캡처와 `net-report`

- **캡처 지점**은 평문이다: 송신은 봉인 직전, 수신은 연 직후의 frame 본문. wire는 암호화돼 있어 외부 도구로 내용을 볼 수 없으므로 자체 캡처가 유일한 내용 분석 수단이다.
- **캡처 ring**(단계 1): 연결마다 최근 패킷을 `net.capture.ring_bytes`(개발 빌드 기본 256 KiB, 배포 빌드 0)만큼 둔다. 본문, 주석, 항목 표를 더한 크기다. `net.capture.notes`(개발 켬, 배포 끔)가 켜져 있으면 보낸 패킷에 무엇을 실었는지를 함께 적는다(7.65절). 시간 상한은 두지 않는다(메모리가 정해져 있으면 충분하고, 조용한 연결은 더 긴 이력이 남는 편이 낫다). 비용은 복사 한 번이다.
- **자동 dump**: 비정상 종료 사유(5.8절의 2, 12–16, 20, 22), 시계 재설정, `net.predict.snaps`, checksum 불일치(10.11절), `net.capture.dump`가 나면 ring과 이벤트 이력을 파일로 쓴다(`net.capture.directory` 아래 `<시각>-<순번>-<끝점>-<연결>-<사유>.rnetcap`, 분당 `net.capture.max_dumps`(기본 6)개까지).
- **연속 캡처**: `net.capture start [끝점|연결]` … `stop`. ring이 꺼져 있으면 캡처하는 동안 켠다. 파일이 64 MiB에 닿으면 저절로 끝낸다. 도중에 끝난 연결의 패킷과 이력도 남는다. tick 사이에 ring에서 밀려나 담지 못한 수는 경고로 알린다. `net.capture.notes`가 켜져 있으면 bit 주석이 함께 들어간다(7.65절).
- 파일 내용: 머리(빌드 ID, 프로토콜 번호, tick rate), 패킷(시각, tick, 연결, 방향, 패킷 번호, datagram 크기, 평문 본문, 주석), 주석이 가리키는 이름 표(7.66절), 이벤트 이력.
- 개인정보: 캡처에는 게임 내용 평문이 든다. 배포 클라이언트는 캡처를 켤 수 없다(ring이 빠진 빌드다 — `ROCKS_WITH_NET_CAPTURE` 0). 배포 서버는 운영자가 켠 때만 쓰고 채팅 같은 표시된 RPC 인자는 가린다(`NetSensitive` 매개변수 지정자. **아직 없다**, 7.64절).
- **제어 흐름 메시지의 가림.** 비밀(승인 토큰, 증명, 재접속 토큰 등 — 5장·12.8절)이 든 종류의 메시지는 캡처를 쓰는 지점이 머리만 남기고 내용을 모두 지운다. 구성과 무관하게 ring, 자동 dump, 연속 캡처 어디에도 남지 않는다. 규칙은 7.64절에 있다.

`net-report` Commandlet(`NetCommandlets`):

| 인자 | 출력 |
| --- | --- |
| (기본) | 요약: 기간, 패킷·byte, frame 종류별·타입별·필드별·RPC별 byte, 상위 객체, 패킷 크기 분포, 손실·RTT timeline, tick별 예산 사용 |
| `--packet <번호>` | 패킷 하나의 구조: frame → 레코드 → 필드(값, bit 수) |
| `--object <번호[.세대]>` | 한 객체의 timeline: 생성, 갱신마다 바뀐 필드와 값, RPC, 파괴, 패킷마다 도착 여부(7.67절) |
| `--conn <번호>` | 그 연결만 본다(다른 인자와 함께 쓴다) |
| `--conn-events` | 이벤트 이력 |
| `--notes` | 타입, 필드, RPC의 표만 쓴다. CSV는 이것으로만 그 표를 낸다(7.67절) |
| `--top <수>` | 글로 쓰는 표의 줄 수(기본 20) |
| `--diff <앞의 것>` | 앞의 캡처나 JSON 보고와 타입·필드·RPC를 견준다(변경 전후 회귀 확인, 7.67절) |
| `--format text\|json\|csv` | 출력 형식 |

- 단계: NW2는 (기본)의 패킷·frame 종류·크기·손실·RTT, `--packet`의 frame 구조, `--conn-events`, `--format`을 만든다. 타입·필드·RPC·객체는 그 기능의 단계(NW5–NW7)에서, `--diff`는 NW6에서 더한다. 캡처 형식의 읽기·쓰기 코드는 `NetTransport`에 있다.
- 캡처 파일은 기록 재생의 source(5.10절)와 사전 학습 압축의 학습 자료(7.8절)로도 쓴다. 형식을 하나로 둔다.
- wire 형식 회귀 시험의 golden도 이 형식이다(11.4절).

`net-query` Commandlet(같은 모듈)은 서버 상태 질의(5.9절)를 보낸다. 운영 감시 스크립트와 LAN 확인에 쓴다.

- `net-query <주소[:port]>`: 서버 하나를 묻는다. 이름이면 푼 주소(최대 4개)를 모두 묻고 첫 답을 쓴다. 답이 없으면 종료 코드 1이다.
- `net-query --lan [--port <port>] [--port-count <수>]`: LAN의 서버를 모두 적는다.
- `--format text|json`. RTT, 인원·정원, 월드, 빌드 ID, 해시, 공개키, 속성을 낸다.

## 10.11 질의와 검증 도구

**`net.object <번호 | 이름> [연결]`** — 등록 여부와 까닭, 부분과 타입, 연결마다의 상태, 필드마다 양자화 값과 변경 순번. 출력은 6.42절이 정한다. 격자 칸·우선순위·송신 주기 단계는 그것이 생기는 NW8f에서 더한다.

**`net.why <객체> [연결]`** — 7.13절의 차례를 그 한 쌍에 대해 다시 돌려 단계마다 판정과 근거를 적고 `=>` 줄에 결론을 적는다. 연결을 주지 않으면 연결마다 결론만 적는다. **`net.scope <연결>`**은 그 연결이 받는 것의 목록, **`net.grid`**는 격자의 분포, **`net.filters`**는 사용자 필터의 표다. 적는 것과 출력의 예는 7.31절([7c장](07c-InterestExtensions.ko.md))에 있다. 저장해 둔 값이 아니라 질의 때 계산한다. 평소에 두는 것은 연결마다 최근에 들고 난 256개뿐이다.

**그리기**(NW13) — 디버그 표시가 있는 빌드에서 `net.debug.draw_grid`: 격자 칸, 시점이 있는 칸, 객체의 반경. `net.debug.draw_scope <연결>`: 객체를 범위 안·떠나는 중·밖으로 색칠. 서버에는 화면이 없으므로 10.12절의 디버그 도형 전달과 함께 만든다.

검증 도구(단계 2)는 아래 CVar로 켠다.

| CVar | 찾는 것 | 방법 |
| --- | --- | --- |
| `net.debug.verify_dirty N` | 놓친 변경 통지 | 6.4절. tick마다 객체의 1/N을 다시 양자화해 비교 |
| `net.debug.record_guards 1` | 직렬화기 쓰기·읽기 비대칭 | 7.9절. 레코드 길이와 표식 |
| `net.debug.checksum N` | 양쪽 상태 불일치(delta 기준 오류, 적용 순서 오류) | 서버가 갱신마다 어느 순번 뒤의 변경인지(from)를 싣고, 레코드 N개마다 하나에 부분마다의 합을 싣는다. 아래 설명 |
| `net.debug.warn_client_write 1` | 클라이언트가 권한 없는 필드를 씀 | 6.45절 |
| `net.debug.log_apply 1` | 적용과 통지의 순서 | 6.46절 |
| `net.debug.log_rpc 1` | RPC의 부름·버림·실행과 인자 | 8.19절 |

`checksum`의 규칙:

- 합은 이 연결에 보이는 필드를 이 연결에 보낼 bit로 써서 이은 CRC32다. 합을 낸 필드의 mask를 함께 싣는다. `InitialOnly` 필드는 처음 뒤의 변경이 가지 않으므로 뺀다.
- 받는 쪽은 from이 자기가 가진 순번 이하일 때만 이어 받은 것으로 보고, 이어 받은 객체만 견준다. 켜 둔 동안 서버는 실을 필드가 없는 갱신도 보낸다. 보이지 않는 필드만 바뀐 패스 뒤에도 순번이 이어지게 하려는 것이다.
- 다르면 `net.repl.checksum_mismatch`로 세고 그 객체의 전체 상태를 서버에 청한다(6.39절). 전체가 오면 전에 갖고 있던 값과 필드마다 견주어 다른 필드의 이름을 로그로 남긴다. 그 뒤로는 다시 견준다.
- 알릴 목록은 정해진 수까지만 담는다. 차면 그사이 없어졌거나 전체를 받은 것을 걷어 낸다. 그래도 자리가 없는 객체는 다음 합에서 다시 알아채므로 차례로 모두 알린다. 목록이 찼다는 오류는 한 번만 남긴다.

wire가 달라지는 `record_guards`와 `checksum`은 서버가 정하고 접속 때 알린다(6.38절).

## 10.12 예측 디버거

- **보정 기록**: 클라이언트는 최근 보정 256건을 둔다: tick, 객체, 다른 필드마다 예측값·권한값·차이, 재실행 tick 수와 시간, 그 tick의 입력, 그때의 여유·RTT. `net.predict.log 1`이면 로그로도 낸다. "어느 필드가 먼저 어긋났나"가 여기서 나온다.
- **그리기** `net.debug.draw_prediction 1`: 권한 위치(마지막 서버 상태), 시뮬레이션 위치(예측), 화면 위치(offset 적용)를 다른 색 도형으로 그린다. 관찰 객체는 받은 표본과 보간 위치를 그린다.
- **입력 timeline**(Strata 패널, `net-report`): tick마다 입력 송신·서버 수신 여유·반복 여부·보정 여부.
- **되감기 그리기** `net.debug.draw_rewind 1`: 서버가 질의마다 되감은 도형·ray·결과를 그리고, 쏜 클라이언트에 `Debug` frame으로 보낸다. 클라이언트는 자기가 쏠 때 보던 도형(보간 tick의 모습)을 함께 그린다. 둘이 어긋난 만큼이 판정 오차다.
- **서버 디버그 도형 전달**: 서버 코드가 `NetDebugRelay` 범위 안에서 낸 디버그 도형은 `Developer` 연결(5.4절)에 `Debug` frame으로 간다. 전용 서버에는 화면이 없으므로 서버 쪽 시각 디버깅의 일반 수단이다. 예산 밖 낮은 우선순위로 보내고 넘치면 버린다.
- 서버에서도 연결별 입력 queue 상태와 `inputAck` 흐름을 `net.conn`으로 본다.

## 10.13 연결 이벤트 이력

- 연결마다 최근 256건의 사건 ring을 항상 둔다(단계 0): `{tick, 시각, 종류, 값 둘}`.
- 종류(위반은 값에 어느 위반인지 남긴다): 상태 변화, handshake 단계, 주소 이동, RTT 급증(평활값의 2배 초과), 연속 손실(3개 이상), rate 조절, 신뢰 대기열 고수위, 위반, RPC 버림·거절, 시계 재설정, 보정 snap, 초기 동기화 시작·끝, timeout 경고, 범위의 큰 변화(1초에 하나, 7.31절), 수신 lane이 살림(`KeptAlive`. 1초 이상 멈췄을 때 멈춘 ms와 보낸 `Ping`의 수, 7.53절), 상대가 멈춘 동안의 손실을 손실률에서 뺌(`LossForgiven`. 뺀 패킷 수와 그 뒤의 속도, 7.54절).
- 연결이 닫히면 이력을 `LogNetConn`에 쓴다(비정상 사유는 `Info`로 전부, 정상 종료는 `Debug`). 닫힌 연결 최근 32개의 이력과 마지막 통계는 메모리에 남겨 `net.conn`으로 나중에 볼 수 있다.
- 캡처 dump와 크래시 보고에 포함된다.

## 10.14 운영 지표

전용 서버와 `NetMatch`가 밖으로 내는 값이다(`NetMatch`의 통계 표와 경보 값은 13.5절).

- `net.metrics.interval_ms`(기본 10,000)마다 한 묶음: 단계 0 호스트 집계, 연결 사이 분포(연결마다 주고받은 양, RTT·손실·rate·굶음의 p50·p95·최댓값), tick 시간 p50·p99·최댓값과 넘침 수, 프로세스 전체와 네트워크 단계별 CPU 시간, 메모리, 송수신 byte(UDP·IP 머리 포함)와 패킷 수, 종료 사유별 수. 칸마다의 뜻과 모으는 법은 7.56절이다. 용량 산정표(11.7절)와 같은 항목·단위다.
- 내보내는 곳: (a) 로그 한 줄 JSON(`LogNetMetrics`) (b) `net.metrics.file <경로>`(줄임 `--net-metrics-file`) JSON lines (c) `net.metrics.statsd <주소:port>` statsd 형식 UDP. 서버가 HTTP endpoint를 열지는 않는다(수집기 쪽에서 변환한다). 쓰는 일은 전용 스레드가 한다(7.57절).
- 60 s마다 사람이 읽는 요약 한 줄을 `LogNet`에 쓴다.
- 경보로 삼을 값: `tick.overrun`·`tick.dropped` 증가, `priority.starved` > 0 지속, `session.close.reliable_overflow`·`timeout` 급증, `handshake.dropped.*` 급증, `socket.recv_queue_full`·`socket.recv_overflow` > 0.

## 10.15 봇 클라이언트

`NetBot` 프로그램. 서버 부하와 장시간 안정성을 잰다.

- 인자: `--connect <주소>`, `--count N`, `--mode store|full`, `--behavior idle|wander|script:<파일>|replay:<캡처>`, `--sim <preset>`, `--duration`, `--report <파일>`.
- `store` 방식: 접속, 복호, ACK, 신뢰 메시지, 레벨 보고까지 실제와 같고, 상태와 RPC의 본문은 풀지 않고 센다(NWD193). 어느 게임의 서버에나 붙으므로 게임의 타입을 모른다. 입력은 NW11 뒤에 입력 타입의 범위 안에서 만든 값이나 캡처의 입력이다. 프로세스 하나에 수백–수천 개를 띄운다.
- `full` 방식: 게임 클라이언트를 화면 없이 돌린다(예측 포함). 게임 프로젝트의 봇 타깃으로 빌드한다. 수는 적다. 클라이언트 타깃이 있는 플랫폼에서만 된다(Linux는 Server·Program 타깃뿐이라 `store` 방식만 쓴다 — BuildTargets 3.7절).
- 프로세스 안 봇: 서버 인자 `--net-bots N`은 같은 프로세스에 `store` 봇 N개를 loopback 소켓으로 붙인다(NWD195, 배포 빌드에는 없다). 메모리 소켓과 가상 시각으로 돌리는 CI의 결정적 규모 시험(11.4절)은 `Programs/NetBench`(7.34절)가 같은 봇으로 한다.
- 용량 측정: `--sweep <파일>`은 파일에 적은 축(연결 수·송신 상한·접속 속도 등)을 차례로 돌리고, 서버의 운영 지표(10.14절)와 합쳐 JSON과 표를 만든다(7.59·11.7절). 봇이 서버와 같은 기계에 있으면 서버의 비용은 프로세스 CPU 시간으로만 세고 결과에 `setup: local`을 적는다(11.7절). `--plan <결과 파일> --inputs <입력 파일>`은 잰 결과로 인프라 산출서를 만든다.
- 매치 방식: `--match <주소> --queue <이름> --party-size <분포>`는 매치메이킹을 거쳐 게임 서버에 붙는다(13.5절).
- 보고: 봇 쪽 수신 byte·RTT·갱신 간격 분포. 서버 쪽 판단은 10.14절 지표로 한다.

## 10.16 Strata

Strata 세션에 요청할 항목이다(11.5절). 이 문서는 자료 API를 준다: `NetDiagnostics`의 snapshot 질의(연결 목록, 통계 이력, 타입·RPC 표, 객체 상태, 보정 기록)와 명령 실행.

- **Tryout 네트워크 설정**: 클라이언트 수, 전용 서버 프로세스로 띄울지 프로세스 안 서버로 띄울지, 클라이언트별 조건 preset(10.9절), tick rate.
- **네트워크 패널**: 연결(목록·그래프·이벤트 이력), 객체(복제 객체 표 — 타입·범위에 든 연결 수·byte/s, 선택하면 `net.object`·`net.why` 결과), 대역(타입·필드·RPC 상위), 예측(보정 기록·입력 timeline), 캡처(시작·정지·dump 열기).
- 실행 중인 원격 서버에 `Developer` 연결로 붙어 같은 패널을 본다(8.7절 디버그 RPC).
- 뷰포트 표시: 격자, 범위 색칠, 예측·되감기 도형을 뷰포트 표시 옵션으로.
