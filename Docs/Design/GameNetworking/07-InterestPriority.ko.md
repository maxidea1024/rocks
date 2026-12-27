# 7. 관심·우선순위·압축

[표지](README.ko.md)

서버가 연결마다 무엇을(범위), 어떤 순서로(우선순위), 얼마나 작게(delta) 보내는지와 그 실행 순서를 정한다. 자료 구조는 "연결 수 × 객체 수"의 작업과 메모리를 피하도록 고른다: 범위는 bitmap 연산, 보낼 것은 변경 순번 비교, 직렬화는 객체당 한 번을 기본으로 한다.

## 7.1 필터 단계

연결의 범위는 객체 index의 bitmap이다(`net.repl.max_objects` bit — 기본 16 KiB). 연결 작업이 아래 순서로 만든다.

| 순서 | 단계 | 방법 |
| --- | --- | --- |
| 1 | 연결 상태 | "게임 중"이 아니면 범위는 비어 있다(승인 대기, 월드 로드 중) |
| 2 | 필터 종류 | `Always`: 전역 bitmap을 그대로 OR. `OwnerOnly`: 그 연결이 소유한 객체 목록. `Spatial`: 관심 격자(7.2절). `Custom`: 사용자 필터(7.3절) |
| 3 | 객체 그룹 | 그룹에 든 객체는 그 그룹에 든 연결에만 남긴다(그룹 bitmap AND-NOT) |
| 4 | 스트리밍 셀 | 클라이언트가 로드하지 않은 셀의 레벨 배치 객체를 뺀다(7.4절) |
| 5 | 필수·의존 | 그 연결의 PlayerController·PlayerState·조종 객체·시점 대상, GameState, 모든 PlayerState를 넣는다. 범위에 든 객체가 선언한 의존(`AddNetDependency(객체, 딸린 객체)` — 든 무기, 탄 탈것)을 넣는다. 복제하는 Actor에 붙은 딸린 Actor(6.59절)는 그 Actor와 함께 들고 함께 나간다. 거리는 따로 재지 않는다 |
| 6 | 떠남 지연 | 7.5절 |

- `NetFilterKind`는 객체 설정(`ActorReplication::filter`)이다. 실행 중 바꿀 수 있다.
- 사용자 필터는 `NetFilter`를 구현해 이름으로 등록한다. 내장 필터도 같은 인터페이스다.

```cpp
class NetFilter {   // NetReplication/NetFilter.h
public:
    // 이 연결에 대해 candidates 중 통과시킬 객체의 bit를 out에 세운다. 연결 작업(worker)에서 불린다: 게임 객체를 읽지 않는다
    virtual void Evaluate(const NetFilterContext& context, NetBitSpan candidates, NetBitSpan out) noexcept = 0;
    virtual uint32 SliceTicks() const noexcept { return 1; }   // 7.3절
};
```

- 필터가 볼 수 있는 것은 `NetFilterContext`가 주는 읽기 전용 자료다: 연결의 시점 목록, 공간 배열(위치·반경), 객체별 필터 데이터(등록 때 넣은 32 bit 값 — 팀 번호 등), 그룹 구성.

## 7.2 관심 격자

`Spatial` 객체의 범위를 정하는 2D 격자다(XY 평면, Z는 보지 않는다).

- 칸 크기 `net.interest.cell_size` 기본 10,000 cm. 객체는 자기 위치를 중심으로 `cullDistance × 1.1` 반경(아래 정밀 검사의 유지 반경과 같다)의 원이 닿는 모든 칸에 등록된다(기본값이면 20칸 안팎). 칸은 객체 index 목록과 version을 갖는다.
- 객체가 움직여 닿는 칸이 달라지면 빠진 칸과 새 칸의 목록을 고치고 version을 올린다. `NetSend` 1단계(게임 스레드)에서 공간 dirty 객체만 처리한다.
- 연결의 시점(`NetViewer`): 위치와 방향. 기본은 PlayerController의 시점 대상(카메라) 위치와 Pawn 위치 둘이다. 게임이 더할 수 있다(관전 카메라, 원격 조종 드론).
- **후보**: 시점이 있는 칸의 목록을 합친 것. 시점의 칸이 바뀌었거나 그 칸의 version이 바뀐 tick에만 다시 만든다.
- **정밀 검사**: 후보마다 `거리²(시점, 객체) ≤ cullDistance²`. 이미 범위에 든 객체는 `(cullDistance × 1.1)²`까지 남긴다(경계에서 들락거리지 않게). 정밀 검사는 `net.interest.refine_interval`(기본 4 tick)마다 하고 연결마다 엇갈리게 돈다.
- 닿는 칸이 `net.interest.max_cells`(기본 64)를 넘는 객체는 칸에 넣지 않고 **넓은 객체 목록**에 둔다. 모든 연결이 이 목록을 후보에 더해 정밀 검사만 한다(칸 수백 개에 등록하고 옮기는 비용을 피한다). `cullDistance`가 `net.interest.max_cull_distance`(기본 100,000 cm)를 넘는 객체는 `Always`로 취급하고 개발 빌드에서 한 번 알린다.
- 붙은 Actor(6.7절)는 부모의 등록을 따라간다(자기 위치로 등록하지 않는다).
- 격자는 무한하다(칸은 hash map). 월드 경계를 미리 알 필요가 없다.
- 전체 계획 1.13절의 "관심 격자는 공용 공간 색인과 따로 둔다"를 따른다. 일반 공간 질의용 구조(`SpatialIndex`)와 목적이 다르다.

## 7.3 주기 검사와 시간 분할

- 비싼 사용자 필터(시야 차단, 안개)는 `SliceTicks() = N`을 돌려준다. 연결은 그 필터의 후보를 N등분해 tick마다 한 조각씩 검사하고 결과를 유지한다. 한 객체의 판정이 바뀌는 데 최대 N tick이 걸린다.
- 판정에 게임 객체가 필요하면 필터는 `NetSend` 1단계에서 게임 스레드가 채워 주는 필터 데이터(객체별 32 bit)나 자기 snapshot을 써야 한다.
- 검사 수와 걸린 시간은 필터 이름별로 센다(`net.filter.<이름>.*`).

## 7.4 월드 스트리밍 연동

- 클라이언트는 셀을 포함한 레벨을 로드·언로드할 때 제어 흐름으로 `LevelReport`를 보낸다(6.51절). PlayerController를 받아 스트리밍 소스가 생기고 그 둘레의 셀을 다 올리면 `ready`를 세운다(5.6절).
- 서버는 연결마다 로드한 레벨의 상태를 둔다(6.52절). 로드했다고 들으면 그 레벨의 `LevelBlock`을 보내고, 그 메시지가 확정되면 그 블록의 객체를 범위 후보로 푼다. 언로드했다고 들으면 그 블록의 객체를 범위에서 빼고(파괴 레코드 없이 — 클라이언트가 이미 버렸다) 연결의 객체 레코드를 지운 뒤 `LevelBlockClosed`(제어 흐름)를 보낸다.
- 클라이언트는 `LevelBlockClosed`를 받을 때까지 내린 block의 index → schema 표를 남겨 둔다. 그 사이에 도착한 그 block의 레코드(서버가 언로드 소식을 듣기 전에 보낸 것)는 schema로 읽어서 버린다(`net.repl.stale_block_records`). 표를 바로 지우면 이 레코드가 "모르는 index"가 돼 정상 클라이언트가 위반으로 집계된다.
- 동적 객체는 기본적으로 클라이언트의 셀 로드와 무관하게 복제한다(관찰 객체는 서버 위치를 보간할 뿐이라 바닥이 없어도 된다). 클라이언트에서 물리로 움직이는 객체는 `ActorReplication`의 `requireLoadedCell`을 켜서 그 위치의 셀이 로드된 연결에만 보낸다.
- 서버의 셀 로드는 월드 스트리밍 4.9절의 `AllCellsWithoutClientOnly`다. 연결의 시점을 스트리밍 source로 쓰는 서버 쪽 거리 스트리밍과 층 상태 복제는 월드 스트리밍 문서의 후속이고(5.2절), 층 상태는 표준 복제 객체 하나로 싣는다(이 문서의 새 기능이 필요 없다).

## 7.5 범위 변화

- **들어옴**: 즉시. 연결의 객체 레코드를 만들고 `sentRev = 0`으로 둔다. 동적 객체는 생성 레코드 대상이 된다.
- **떠남**: 필터가 뺀 뒤 `net.interest.leave_delay`(기본 0.2 s) 동안은 범위에 남겨 갱신을 계속 보낸다. 그 안에 다시 들면 아무 일도 없다. 지나면 동적 객체는 파괴 레코드(`OutOfScope`) 대상이 되고 `keepWhenOutOfScope` 객체는 멈춤 상태가 된다(6.6절).
- 객체가 권한 측에서 파괴되면 지연 없이 파괴 레코드 대상이다.
- 연결별 객체 레코드는 범위에 든 객체와 멈춤 상태 객체에 있다(두 단계 page table로 index → 레코드). 내용: `sentRev`, `ackedRev`, 마지막 송신 순번, 상태(6.6절), 날아가는 중인 레코드 수(7.10절), 객체 흐름 순번. 24 byte 안팎이다.

## 7.6 보낼 것 목록과 우선순위

- 연결은 **보낼 것 bitmap**을 갖는다. 패스마다 `보낼 것 |= (이번 패스에 바뀐 객체 bitmap & 범위)`를 word 단위로 하고, 새로 든 객체·손실로 되돌린 객체·RPC(신뢰·비신뢰)가 걸린 객체를 더한다. 객체의 모든 변경이 실려 나가면(`sentRev ≥ 상태 변경 순번`) 뺀다.
- 송신 주기 단계(7.7절)로 아직 차례가 아닌 객체는 건너뛴다. 비신뢰 RPC가 걸린 객체는 그 패스에 단계를 적용하지 않는다(8.3절).
- 나머지의 우선순위:

```text
priority = base × distanceFactor × viewFactor × ownerFactor × staleness

base           ActorReplication::priority
distanceFactor 1.0(가까움) → 0.25(cullDistance 경계)로 선형. Always 객체는 1.0
viewFactor     시점 방향 ±45° 안이면 1.0, 밖이면 net.priority.off_view(기본 0.7)
ownerFactor    그 연결이 소유하면 2.0
staleness      마지막 송신 뒤 지난 패스 수(1–255). 생성 대기는 × net.priority.create_boost(기본 2)
```

- 누적값을 따로 두지 않는다. `staleness`가 기다린 만큼 커지므로 굶지 않는다.
- 선별: 예산으로 실을 수 있는 수의 2배(추정)까지 부분 정렬로 고른다.
- **평가 상한**: 한 패스에 우선순위를 계산하는 후보는 `net.priority.max_candidates`(기본 512)까지다. 보낼 것이 그보다 많으면 bitmap을 지난번에 멈춘 자리부터 훑어 상한만큼만 평가하고 다음 패스에 이어서 훑는다(`net.priority.eval_capped`). 예산이 크게 모자란 상태에서도 연결 작업의 비용이 대기 수가 아니라 상한에 묶인다.
- **굶음**: 보낼 것이 있는데 `net.priority.starve_ticks`(기본 30 tick) 넘게 못 보낸 객체 수를 연결마다 센다(`net.priority.starved`). 이 값이 0이 아니면 예산이 모자라거나 우선순위 설정이 잘못된 것이다. `net.why`(10.11절)가 객체별로 보여 준다.
- 우선순위 식은 `NetPrioritizer` 인터페이스 뒤에 있다. 게임이 바꿔 끼울 수 있다(필터와 같은 제약: worker에서 불리고 게임 객체를 읽지 않는다).

## 7.7 예산 배분과 송신 주기 단계

한 tick에 한 연결로 쓰는 순서다. 예산(3.8절)이 다하면 멈추고 나머지는 다음 tick이다.

| 순서 | 내용 | 비고 |
| --- | --- | --- |
| 1 | `Ack`, `Open`(확정 전), `Clock` | 작다. 항상 실린다 |
| 2 | 제어 흐름 신뢰 메시지(큰 RPC의 본문 포함) | tick 예산의 `net.reliable.tick_share`까지 |
| 3 | 파괴 레코드 | |
| 5 | 필수 객체: 그 연결의 PlayerController·PlayerState·조종 객체, GameState | 우선순위 정렬 밖 |
| 6 | 나머지 객체 레코드(생성·갱신)와 그에 붙은 RPC | 우선순위 순 |
| 7 | `Datagram` frame | |

- 객체 레코드 하나는 패킷을 넘지 않는다. 남은 공간에 안 들어가면 그 패킷을 닫고 새 패킷에 쓴다(tick당 패킷 수 상한 안에서). 남은 공간에 맞는 더 작은 레코드를 찾아 채우는 일은 하지 않는다(우선순위 역전과 탐색 비용을 피한다. 버려진 공간은 `net.packet.wasted_bits`로 본다).
- **송신 주기 단계**: 객체가 한 연결에 실리는 간격이다. `간격 = max(ActorReplication::minInterval, 거리 단계)`. **위상은 객체가 정한다**: 간격이 k인 객체는 `(복제 순번 + 객체 index) mod k = 0`인 패스에만 그 단계의 연결에 실린다. 같은 단계에 있는 연결들이 같은 패스에 같은 구간의 변경을 받으므로 공통 레코드(7.9절)를 함께 쓸 수 있다.

| 거리 / cullDistance | 기본 간격 | 60 Hz에서 |
| --- | --- | --- |
| 40% 미만 | 1 tick | 60 Hz |
| 40–70% | 2 tick | 30 Hz |
| 70% 이상 | 4 tick | 15 Hz |

- 단계 경계와 간격은 `net.lod.near`·`net.lod.mid`·`net.lod.intervals`로 바꾸고, 타입 지정자 `NetLod`로 타입마다 따로 줄 수 있다(예: 발사체는 단계 없음). 간격의 상한은 255 tick이다. 조종 객체와 필수 객체는 단계를 적용하지 않는다.
- 단계가 낮아 건너뛴 객체는 그동안의 변경이 변경 순번에 쌓여 있다가 차례가 오면 한 번에 실린다(중간 값은 보내지 않는다).

## 7.8 delta 압축

두 겹이다.

**(1) 바뀐 필드만 보낸다.** 모든 schema에 적용된다. 6.5절의 변경 순번 비교로 필드 mask를 정한다.

**(2) 값을 기준 상태와의 차이로 쓴다.** 타입 지정자 `NetDelta`가 붙은 schema에만 적용한다(위치·회전처럼 조금씩 변하는 필드가 있는 타입).

- 서버는 `NetDelta` 객체마다 **상태 이력**을 둔다: 객체가 바뀐 순번의 양자화 상태 사본. 이력은 객체당 하나이고 모든 연결이 함께 쓴다. UE Iris는 기준 상태를 (객체, 연결)마다 2개씩 두고 대상 객체 수의 기본값이 2,048이다. 여기서는 메모리가 연결 수와 무관하다.
- 이력의 깊이는 시간으로 정한다: `net.delta.history_ms`(기본 400 ms — 60 Hz에서 최대 24항목). 연결의 기준은 `ackedRev` 시점의 항목인데 `ackedRev`는 RTT와 ACK 지연만큼 뒤처진다. 깊이가 지원하려는 RTT보다 짧으면 기준이 늘 밀려나 있어 delta가 동작하지 않는다(항목 8개로 고정하면 RTT 100 ms에서 그렇게 된다). 메모리는 `net.delta.history_bytes`로 본다.
- 연결의 기준은 그 연결의 `ackedRev` 시점의 이력 항목이다. 이력에서 밀려났으면 기준 없이 절대값으로 쓴다(`net.delta.baseline_miss`).
- 레코드는 `sinceRevs`(이 레코드가 덮는 구간의 길이 = to − from, 복제 순번 단위)와 기준 지정(없음 / to에서 몇 순번 전)을 싣는다.
- 클라이언트는 `NetDelta` 객체마다 자기 쪽 이력을 둔다. 받은 레코드의 from이 자기가 빠짐없이 받은 마지막 순번 이하면 그 레코드를 적용한 뒤 상태 사본을 to 순번으로 저장한다(서버의 그 순번 상태와 같다). 중간에 빠진 것이 있으면 적용만 하고 저장하지 않는다. 기준 지정은 저장된 사본만 가리킨다(서버는 확정된 것만 기준으로 쓰므로). 서버가 지정한 기준보다 오래된 사본은 버린다(서버의 `ackedRev`는 뒤로 가지 않고, 6.10절처럼 되돌릴 때는 기준 없음으로 온다). 상한은 서버와 같은 시간이다.
- 필드의 delta 쓰기는 직렬화기 몫이다: 정수·위치·속도는 차이의 zigzag 가변 길이, 회전은 같으면 1 bit·다르면 전체, 그 밖은 절대값과 같다.
- 절약량은 `net.delta.saved_bits`(기준 없이 썼다면 들었을 bit와의 차, 개발 빌드 표본 측정)로 본다. 이득이 없는 타입에서는 `NetDelta`를 뗀다.

**하지 않는 것(후속).** 패킷 전체의 엔트로피 부호화와 사전 학습 압축은 NW17 뒤의 과제다. 넣을 자리는 "frame 조립 뒤, 봉인 앞"으로 정해 두고, 학습 자료는 패킷 캡처(10.10절)에서 얻는다. 공개된 제품 수치는 제조사 발표뿐이라 실측 전에는 효과를 가정하지 않는다.

## 7.9 송신 파이프라인

서버의 `NetSend` 단계, 송신 주기가 된 tick에 돈다.

| 순서 | 실행 | 내용 | Trace 구간 |
| --- | --- | --- | --- |
| 1 | 게임 스레드 | `NetDirtyBatch` 병합, 등록·해제 반영, 공간 dirty 객체의 위치를 공간 배열로 복사, 격자 칸 갱신, 필터 데이터 갱신, 시점 갱신 | `net.send.prepare` |
| 2 | 병렬(chunk) | 양자화 패스(6.5절) → "이번 패스에 바뀐 객체" bitmap | `net.send.quantize` |
| 3 | 병렬(객체) | 바뀐 객체마다 **공통 레코드**를 직렬화하고(간격 단계마다 하나 — 아래), `NetDelta` 객체는 이력에 사본을 넣는다 | `net.send.preserialize` |
| 4 | 병렬(연결) | 연결 작업: 범위 갱신(7.1–7.5절) → 보낼 것 갱신 → 우선순위 선별 → 패킷 쓰기 → 봉인 → 송신 목록 | `net.send.connection`(하위: `scope`·`prioritize`·`write`·`seal`) |
| 5 | 송신 lane | 일괄 송신 | `net.send.flush` |
| 6 | 게임 스레드 | 통계 병합, scratch 반환 | `net.send.finish` |

- **공통 레코드**: "그 구간에 바뀐 필드만, 비소유자 mask와 정밀도로, 그룹 필드 없이, 기준 없이" 쓴 bit열이다. 간격 단계(1·2·4 패스)마다 하나씩, 그 객체의 그 단계 위상이 맞는 패스에 만든다(1단계는 이번 패스에 바뀐 필드, k단계는 최근 k패스에 바뀐 필드). 그 단계에 있고 직전 차례까지 다 받았으며(`sentRev`가 구간의 시작 이상) 소유자가 아니고 그 타입에 그룹 필드가 없는 연결은 이 bit열을 패킷에 그대로 복사한다(bit 단위 복사). 나머지(소유자, 뒤처진 연결, delta 기준을 쓰는 연결)는 연결 작업이 직접 직렬화한다.
- 공통 레코드가 얼마나 쓰이는지는 미리 가정하지 않는다. `net.repl.shared_hits`·`shared_misses`로 재고, NW9 규모 시험의 목표(11.4절)에 못 미치면 구조를 고친다.
- 연결 작업 사이에 공유 쓰기가 없다. 4단계의 읽기 대상(상태 저장소, 공통 레코드, 격자, 그룹)은 3단계까지 확정된다.
- `net.send.parallel 0`이면 2–4단계를 게임 스레드에서 차례로 돈다. 출력 byte가 병렬 실행과 같아야 한다(시험이 비교한다).

`State` frame 형식:

```text
State    := worldEpoch(4) rev(32) serverTick(32) indexBits(5) inputAck? record* (End 또는 frame 끝)
record   := kind(2: End 0·Destroy 1·Create 2·Update 3) index body
Destroy  := reason(2: Destroyed 0·OutOfScope 1·Detached 2) hasRpcs(1) [length(14) stream(8) rpcs]
Create   := generation(8) role partCount schema* spawnInfo hasStructure(1) structure? inputLayout? fields(전체, 부분마다) rpcs tail
role     := stream(8) owned(1) controlling(1)          (stream은 신뢰 RPC의 회차 — 8.14절)
structure:= hasRemoved(1) removedMask? count (serial(16) schema hasType(1) typeId(128)?)*   (실행 중에 더하고 뺀 부분 — 6.7절. typeId는 필드가 없어 물려받은 타입의 schema로 보내는 것만 — 6.35절)
inputLayout := count (slot(8) memberIndex)*            (조종 객체만: 예측 묶음의 입력 구성 — 9.2절)
Update   := extra(1) [hasRole(1) role? inputLayout? hasStructure(1) structure?] [NetDelta: sinceRevs baselineRef]
            [부분이 둘 이상이면 partMask] (fieldMask fields)* rpcs tail
tail     := net.debug.checksum을 켰을 때만: from(32, Update만) hasSums(1) [(fieldMask sum(32))*]   (10.11절)
rpcs     := (1 rpc)* 0                                     (rpc의 형식은 8.15절)
fieldMask:= 필드 8개 이하면 bit 그대로, 아니면 2 bit로 번호 목록·bitmap·전부 중 가장 짧은 것
inputAck := 그 연결의 조종 객체가 마지막으로 쓴 입력 tick(9.4절)
```

- 파괴를 따로 모으지 않고 레코드의 한 종류로 싣는다. 개수를 앞에 적을 필요가 없어 패킷이 차는 자리에서 그냥 멈추면 된다. End가 0이라 byte 끝을 채우는 0이 곧 끝이다. 보내는 쪽은 파괴를 가장 먼저 쓴다.
- 부분은 루트와 기본 subobject다(루트가 0번). 생성이 부분의 수와 부분마다의 schema 번호를 싣는다. 받는 쪽이 그 객체를 만들지 못해도 레코드를 끝까지 읽을 수 있다. 갱신은 생성이나 마지막으로 받은 구성의 수를 쓴다. 구성이 바뀐 갱신은 그 구성을 앞에 싣는다.
- 역할과 구성은 레코드의 종류로 두지 않는다. 따로 보내면 둘 중 하나만 도착한 때의 순서를 다뤄야 한다. 바뀌지 않은 평소의 갱신은 `extra` 1 bit만 쓴다.
- 레코드에 길이를 싣지 않는다. 받는 쪽은 그 객체의 schema로 끝을 안다. schema를 모르는 레코드가 오지 않도록 보내는 순서를 보장한다: 동적 객체의 갱신은 생성이 확정된 뒤에만 가고, 레벨 배치 객체의 레코드는 `LevelBlock`이 확정된 뒤에만 가며(6.1절), 클라이언트는 내린 block의 표를 서버 확인까지 남긴다(7.4절). 파괴 레코드는 길이가 고정이거나(RPC가 붙으면) 길이를 싣고 있어 모르는 index여도 건너뛴다. 이 규칙 아래에서 모르는 index의 생성·갱신 레코드는 구현 오류이거나 변조다.
- **레코드 경계 표식**(개발): `net.debug.record_guards 1`(접속 때 합의)이면 레코드마다 bit 길이 24 bit와 표식 8 bit를 더한다. 읽은 길이가 다르면 타입 이름과 함께 오류를 낸다. 직렬화기의 쓰기·읽기 비대칭을 잡는 도구다(10.11절).

## 7.10 확정과 손실

패킷의 송신 기록(3.4절)은 객체 레코드마다 `(객체, from, to)`를 든다. from은 쓸 때의 `sentRev`, to는 그 송신 패스의 복제 순번이다. 쓴 직후 `sentRev = to`이고 그 객체의 날아가는 중인 레코드 수를 1 올린다.

- **확정**: 기록은 패킷 번호 오름차순으로 처리한다(3.4절). `from ≤ ackedRev`이면 `ackedRev = max(ackedRev, to)`. 아니면(앞 구간이 아직 확정되지 않았다) 아무것도 하지 않는다. 어느 쪽이든 날아가는 중인 수를 1 내린다.
- **손실**: `sentRev = ackedRev`로 되돌리고 객체를 보낼 것에 다시 넣는다. 날아가는 중인 수를 1 내린다. 다음 레코드는 확정된 지점 뒤의 모든 변경을 싣는다.
- 손실 뒤에 나간 레코드가 먼저 확정돼도 `ackedRev`은 앞지르지 않는다(위 규칙). 그 구간의 필드는 한 번 더 실린다. 손실 때만 생기는 중복이다.
- 소유·그룹이 바뀌어 처음부터 다시 보낼 때는 `sentRev`·`ackedRev`을 0으로 되돌리고 **회차를 올린다**(6.17절). 옛 mask로 쓴 레코드의 확정을 받아들이면, 싣지 않은 필드까지 받은 것으로 치게 된다.
- **막힘 풀기**: 날아가는 중인 레코드가 0인데 `ackedRev < sentRev`면 `sentRev = ackedRev`로 되돌리고 보낼 것에 넣는다. 앞 구간보다 뒤 구간의 확정이 먼저 처리되면 뒤 구간은 "아무것도 하지 않는다"로 소비되고, 앞 구간이 나중에 확정돼도 `ackedRev`가 `sentRev`에 못 미친 채 남는다. 이 규칙이 없으면 그 객체의 `ackedRev`가 다음 손실 때까지 멈춘다(delta 기준 없음, 초기 동기화 미완).
- 받는 쪽은 패킷을 번호 순으로만 처리하므로(3.4절) 옛 값이 새 값을 덮지 않는다.
- 생성·파괴 레코드: 손실되면 다시 대상이 되고, 확정되면 상태가 넘어간다(6.6절).
- 객체 흐름의 신뢰 RPC: 손실되면 그 RPC를 객체의 대기열 앞에 되돌린다(8.3절).
- 연결별 mask 사본이나 패킷별 mask 저장이 없다. 송신 기록은 객체당 12 byte다.

## 7.11 수신 쪽 적용

클라이언트의 `NetReceive` 단계에서 `State` frame 하나를 이렇게 처리한다.

1. `State` frame의 월드 번호가 지금 월드와 다르면 frame을 건너뛴다(3.5절). 파괴 레코드를 먼저 적용한다(모르는 index는 무시).
2. 레코드를 차례로 읽는다: 생성이면 지연 spawn하고 초기 상태를 저장소와 객체에 쓴다(같은 generation이 이미 있으면 갱신으로, 에셋이 없으면 에셋 대기로 — 6.6절). 갱신이면 필드를 저장소에 쓰고(`NetDelta`면 기준에서 복원) 객체로 역양자화한다. 내린 block의 레코드는 읽어서 버린다(7.4절). `Observing` 객체의 transform은 객체에 바로 쓰지 않고 보간 버퍼에 넣는다(9.9절). `Controlling` 객체의 `Predicted` 필드는 보정 대기에 넣는다(9.5절).
3. frame을 다 읽은 뒤, 다음 순서로 한다. 정확한 규칙(실패, 묶음을 끊는 때, 끝내지 못한 것)은 6.19절이다.
   1. 파괴와 부분 빼기를 host에 넘기고, 이 frame에서 생긴 객체와 에셋 대기가 끝난 객체를 지연 spawn한다.
   2. 바뀐 값과 해소된 참조를 객체에 쓴다. 역할과 소유자도 여기서 값만 바꾼다. 통지는 아직 내지 않는다.
   3. 새 객체 전부의 spawn 완료와 **초기 통지**: 만든 직후와 다른 필드의 `OnReplicated`만(6.6절).
   4. 이미 있던 객체의 **필드 통지**(2에서 채운 참조 필드 포함): 객체가 실린 순서, 객체 안에서는 부분·필드 순서로, 필드마다 반영 hook → 변경 통지 구독자 → `OnReplicated`.
   5. 역할이 바뀐 객체의 `OnRoleChanged`.
   6. 붙은 RPC(8.4절). 대상이 시작 전이면 루트의 대기열에서 기다린다.
   7. 떼어 내기(`Detached`).
   - 새 객체의 BeginPlay는 이 순서에 들지 않는다. 같은 frame의 `ScriptInput` 뒤에 World가 시작 대기 목록을 처리할 때 온다. 이 frame에 GameState가 와서 World BeginPlay의 조건이 찼으면 다음 `OnEngineTick`에서 시작하고(5.3절) 이 객체들은 그때 함께 BeginPlay한다.

- 한 frame 안의 객체들은 서로를 참조할 수 있으므로 통지는 모든 값이 들어간 뒤에 한다.
- **적용 종류.** 통지가 도는 동안 `NetApplyContext::Current().kind`가 이유를 알려 준다: `Initial`(생성 레코드와 에셋 대기 뒤의 첫 적용, 실행 중에 더해진 부분의 첫 값 — 3단계의 3), `Update`(3단계의 4), `Reconcile`(보정 뒤 묶음 통지 — 9.5절). 레벨 배치 객체는 생성 레코드가 없으므로 처음 받은 값도 `Update`다. 그 객체가 아직 BeginPlay 전이면(클라이언트 World가 BeginPlay를 기다리는 동안 — 5.3절) 통지는 그대로 돌고 문맥의 `beforeBeginPlay`가 참이다. Sparks 실행부는 그 instance의 `on Enable`이 끝나기 전의 통지를 `Changed`로 바꾸지 않는다(6.19절 — `Initial`이라는 까닭만으로 버리지 않는다).
- **값을 쓰는 경로.** 받은 값은 setter를 거치지 않고 필드에 직접 쓴다. 검증·ReadOnly 검사·복제 dirty 표시가 없다(권한 측이 정한 값이다). setter가 하던 뒷일은 3단계의 필드 통지에서 한다: 필드에 setter가 있으면 그 반영 hook(변경 통지 3.2절의 "반영")을 부르고, 통지 대상 필드면 변경 통지를 낸다. Sparks의 `Changed`는 이 변경 통지를 받는다. 생성 setter의 "대입 뒤" 부분만 부르는 입구를 변경 통지 문서에 요청한다(11.5절).
- 읽기 실패(범위 밖 값, 모르는 index의 생성·갱신 레코드, bit 부족)는 연결을 닫는다(2.8절). 그 frame의 앞 레코드도 객체에 쓰지 않는다(6.19절 "거절된 뒤"). 메모리가 없어 읽지 못한 것(`Retry`)은 오류가 아니다. 그 패킷을 ACK하지 않고, 이미 읽은 레코드는 적용한다(서버는 그 패킷을 손실로 보고 다시 보낸다).
- 클라이언트 → 서버 방향에는 `State` frame이 없다. 클라이언트가 보내는 것은 입력(9.2절)과 RPC(8장)뿐이다.
