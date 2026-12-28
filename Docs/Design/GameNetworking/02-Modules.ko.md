# 2. 모듈·실행 구조

[표지](README.ko.md)

## 2.1 모듈

모두 `Engine/Source/Runtime/`에 둔다. 아래로 갈수록 위 모듈에 의존한다. `NetBase`–`NetSession`은 Core 계층 모듈에만 의존해서 엔진 없이 도구 프로그램(relay 서버)이 쓸 수 있다.

| 모듈 | 내용 | 의존 |
| --- | --- | --- |
| `NetBase` | `NetAddress`, bit 단위 reader·writer, tick 타입, 통계 등록부 `NetStats`(10.2절), 캡처 레코드 타입 | Base, Core, TraceCapture |
| `NetSocket` | UDP 소켓 backend(Win64·Posix·메모리), 일괄 송수신, 조건 시뮬레이터, 호스트 이름 풀기. CVar를 모른다(설정은 구조체로 받고, `net.socket.*`·`net.sim.*` CVar는 소켓을 여는 `NetTransport`가 등록한다) | NetBase, PlatformBase |
| `NetTransport` | 연결, 패킷 번호·ACK, frame, 신뢰 메시지, 조각, 대역 예산, 경로, rendezvous·relay 프로토콜, 캡처 ring | NetSocket, Crypto, Task, Config |
| `NetSession` | 접속 메시지와 검증·승인, 참가 전 한도, 세션 정보, 상태 질의와 LAN 찾기(5장). 엔진 타입을 모른다(`NetBot`의 `store` 방식과 시험이 엔진 없이 접속한다) | NetTransport, Crypto, Config |
| `NetMatchClient` | 매치메이킹 메시지, 연결을 구동하는 `MatchClient`·`MatchHostAgent`, 승인 토큰 검증 함수(12장). 엔진 타입을 모른다 | NetTransport, Crypto |
| `NetReplication` | 복제 객체 등록부, schema, 상태 저장소, 변경 통지, 필터, 우선순위, delta, RPC 전달 | NetSession, ObjectRuntime, MetaSchema, SpatialIndex |
| `NetPrediction` | tick 시계, 입력 stream, 예측 상태 이력, 보정·재실행, 보간 버퍼, 되감기 이력 | NetReplication, DeterministicMath |
| `NetGame` | `NetHost`, 세션과 GameInstance·GameDirector·Controller 연결, 관심 시점, 월드 스트리밍 연동, 캐릭터 이동 연동, 매치메이킹 연결(`NetAuthMatch`·`NetSessionMatch`·GameInstance hook — 13.6절) | NetPrediction, NetMatchClient, NetDiagnostics, Engine, Gameplay, LevelAssets |
| `NetDiagnostics` | 콘솔 명령, overlay 데이터, 질의 도구, 캡처 dump, 지표 내보내기, 예측 디버거 데이터. `NetGame`이 끝점을 넣고 명령을 묶으므로 거꾸로 의존하지 않는다 | NetTransport |
| `DedicatedServer` | 전용 서버 실행 파일의 frame 박자·루프·부트(2.5절, [BuildTargets](../BuildTargets/03-Design/03.07-DedicatedServer.ko.md) 3.7절 BS7c). 종류 `ServerOnly` | Engine, Gameplay, Launch, HostConfig, LogHost, NetSession(CVar `net.tick.rate`) |
| `ScriptNet` | Sparks `@net`·`@rpc` 실행부 | NetGame, ScriptRuntime |

`Engine/Source/Developer/`:

| 모듈 | 내용 |
| --- | --- |
| `NetTestFixtures` | `NetTestBed`(프로세스 안 서버 + 클라이언트 N, 메모리 소켓, tick 수동 진행 — 11.4절) |
| `NetCommandlets` | `net-report`(캡처 분석, 10.10절), `net-query`(서버 상태 질의와 LAN 찾기, 10.10절), `match-sim`(대기열 정의 모의 실행, 13.5절), `match-cert`(host 인증서 발급, 12.7절) |
| `NetMatchService` | 매치메이킹 서버 로직(12·13장). `NetMatchClient`(메시지)까지만 의존한다. 시험·Tryout·봇이 프로세스 안에 띄울 수 있다 |

`Programs/`:

| 프로그램 | 내용 |
| --- | --- |
| `NetRelay` | rendezvous와 relay 서버(4장). `NetTransport`까지만 링크한다 |
| `NetBot` | 화면 없는 클라이언트 여러 개를 한 프로세스에서 돌리는 부하 도구(10.15절) |
| `NetMatch` | 매치메이킹 서버(12장). `NetMatchService`를 띄운다 |

- 전체 계획 17장 초안의 `NetCore`·`Replication` 두 모듈을 위처럼 나눈다(NWD1).
- `NetDiagnostics`의 화면 그리기는 UI·디버그 그리기 모듈을 쓰는 쪽(게임 overlay, Strata 패널)이 한다. 이 모듈은 데이터와 명령만 낸다.
- 네트워크 모듈의 공개 API는 할당기 인자를 받지 않는다. `NetBase`가 프로세스 수명의 할당기(`NetAllocator`)를 갖고, 시험은 범위 override로 할당 실패를 넣는다. 할당 실패는 `Result`로 돌아온다(서버가 새 연결을 거절하는 식으로 다룬다).
- 클라이언트 전용 모듈(`ClientOnly`)에 의존하는 네트워크 모듈은 없다. 서버 타깃과 `NetBot`이 같은 모듈을 쓴다.

## 2.2 주요 타입과 소유 관계

```text
GameInstance
└─ NetHost                     한 게임 세션의 네트워크 끝점(서버 또는 클라이언트). 전역 상태 없음
   ├─ NetSocket                소켓 하나(서버는 수신 lane 수만큼)
   ├─ NetPathProvider[]        직접·홀펀칭·relay·플랫폼(4.1절)
   ├─ NetConnection[]          서버는 클라이언트마다, 클라이언트는 서버 하나
   │  ├─ ChannelSession        봉인·열기 객체(Crypto)
   │  ├─ NetPath               지금 쓰는 길과 후보
   │  ├─ 신뢰 메시지 상태·대역 예산·RTT
   │  └─ 연결별 복제 상태      범위, 객체 레코드, 기다린 때와 거리
   ├─ NetObjectRegistry        복제 객체와 NetObjectId
   ├─ NetStateStore            schema별 chunk
   ├─ NetInterest(격자·묶음·판정) · NetFilter · NetPrioritizer
   ├─ NetClock                 tick 시계
   └─ NetStats                 이 host의 통계 블록
```

- `NetHost`는 게임 World 하나에 붙는다. 전역 singleton을 쓰지 않으므로 한 프로세스에 `NetHost`를 여럿 둘 수 있다(프로세스 안 서버 + 클라이언트, `NetBot`, 시험). 한 서버 프로세스가 매치 여러 개를 돌리는 운영은 구조상 막지 않지만 첫 구현의 시험 대상은 프로세스당 매치 하나다(NWD2).
- `NetHost`는 `NetGame`의 GameInstance Subsystem이 소유하고 World 열기·닫기 hook으로 World에 붙는다(엔진 런타임 44장). 붙은 World가 없는 동안(접속 승인 전, `OpenWorld` 실패 뒤)에는 GameInstance tick(`OnInstanceTick`)에서 송수신을 돌린다.
- 게임 코드가 직접 쓰는 것은 `NetHost`(접속·종료), 복제 지정자와 setter(6장), RPC 선언(8장), `NetStep` hook(9장), 진단 명령(10장)이다.

## 2.3 타깃별 구성

| 타깃 | 서버 코드 | 클라이언트 코드 | 플랫폼 |
| --- | --- | --- | --- |
| Server(전용 서버) | 있음 | 없음(`ROCKS_WITH_CLIENT_CODE=0`, `ClientOnly` 모듈 제외) | **Windows x64, Linux x64** |
| Game(클라이언트) | 있음(플레이어 호스팅용, 2.7절). 프로젝트 설정으로 뺄 수 있다(`ROCKS_WITH_SERVER_CODE=0`) | 있음 | 클라이언트 플랫폼 전부 |
| Editor(Strata) | 있음 | 있음 | 에디터 플랫폼 |
| `NetRelay`·`NetMatch`·`NetBot` | 해당 없음 | 해당 없음 | Windows x64, Linux x64 |

- 서버 타깃과 서버용 도구는 Windows·Linux만 만든다(사용자 결정 2026-12-22). macOS 서버 타깃은 만들지 않고 시험하지 않는다. BuildTargets 3.7절의 서버 플랫폼 표를 이에 맞춰 고친다(11.5절).
- `ROCKS_WITH_SERVER_CODE`는 새 매크로다. 전용 서버만 쓰는 게임이 클라이언트 실행 파일에서 서버 전용 로직을 빼는 데 쓴다(8.6절). 기본값 1.
- 소켓 backend는 Win64와 Posix 둘이다. Posix backend는 Linux 서버와 Posix 클라이언트 플랫폼이 함께 쓰고, Linux 전용 일괄 호출은 그 안의 분기다(3.1절).

## 2.4 스레드

| 실행 주체 | 하는 일 | 건드리는 상태 |
| --- | --- | --- |
| 수신 lane(`DedicatedLane`, 서버는 `net.recv.lanes` 개) | 일괄 수신 → 종류 분기 → 연결 조회 → 열기(복호) → 연결별 수신 queue에 평문 넣기. handshake 패킷은 쿠키·token bucket 검사 뒤 Task로 넘긴다 | 연결 조회 테이블(읽기 전용 snapshot), 연결의 `DatagramOpener`, 수신 queue(쓰는 쪽), lane 지역 통계 |
| 게임 스레드 | 수신 queue 비우기와 frame 처리, 세션 처리, 상태 적용, RPC 실행, 송신 준비(dirty 병합·범위 밖 전역 단계), 연결 추가·제거 | 게임 객체, 등록부, 상태 저장소(쓰기) |
| 연결 작업(worker, `ParallelFor`) | 연결 하나의 범위 갱신·우선순위·패킷 쓰기·봉인 | 그 연결의 상태만 쓰고, 상태 저장소·격자는 읽기만 |
| 양자화 작업(worker) | dirty 객체를 chunk 단위로 양자화 | 자기 chunk만 쓰고, 게임 객체는 읽기만 |
| 송신 lane | 봉인된 datagram 일괄 송신 | 송신 목록 |

규칙:

- **게임 객체를 worker가 읽는 구간은 `NetSend` 단계뿐이다.** 이 구간에는 게임 스레드가 게임 객체를 바꾸지 않는다. 연결 작업은 게임 객체를 읽지 않고 상태 저장소만 읽는다(1.3절 원칙 4).
- 수신 시각은 수신 lane이 패킷마다 찍는다. 게임 스레드가 늦어도 RTT와 tick 시계 추정이 흐려지지 않는다.
- 연결 조회 테이블은 게임 스레드가 새 판을 만들어 atomic 포인터로 바꾼다. 수신 lane은 잠금 없이 읽고, 옛 판은 lane이 한 바퀴 돈 뒤 해제한다.
- 연결별 수신 queue에는 상한이 있다(`net.conn.recv_queue`, 기본 256 패킷). 게임 스레드가 비우지 못해 차면 새 패킷을 버리고 센다(`net.conn.recv_queue_full`). 버려진 패킷은 ACK되지 않으므로 상대가 손실로 처리한다.
- **연결의 송신 상태(`DatagramSealer`의 counter 포함)는 연결별 송신 잠금 아래에서만 쓴다.** 평소에 잠금을 잡는 것은 그 연결의 연결 작업(병렬 구간 밖에서는 게임 스레드의 즉시 송신) 하나라 경합이 없다. 게임 스레드가 멈춘 동안의 keep-alive(3.9절)만 송신 lane이 같은 잠금을 잡고 쓴다. 두 스레드가 같은 counter로 봉인하면 nonce가 겹쳐 암호가 깨지므로 잠금 밖 봉인은 금지이고 개발 빌드는 잠금 소유 검사로 잡는다. ACK 상태와 송신 기록은 게임 스레드 단계만 건드린다(lane의 keep-alive는 ACK를 싣지 않고 기록을 남기지 않는다).
- 병렬을 끄는 디버그 스위치: `net.send.parallel 0`(연결 작업을 게임 스레드에서 차례로), `net.recv.inline 1`(수신 lane 없이 `NetReceive` 단계에서 직접 수신). 결과는 같아야 하고 시험이 둘을 비교한다(11.4절).
- 클라이언트도 같은 구조다. 연결이 하나라 연결 작업은 게임 스레드에서 바로 돈다.
- 단계 나눔: NW2–NW8의 끝점은 수신과 handshake의 DH를 `NetReceive`를 부른 스레드에서 한다(`net.recv.inline 1`과 같은 구성). 코드는 "소켓 → 연결별 수신 queue"와 "queue → frame 처리"로 나눠 두고, 수신 lane·DH Task·송신 lane의 keep-alive는 NW9에서 앞부분만 옮긴다.

## 2.5 고정 tick

- 네트워크 tick은 엔진의 고정 스텝이다([엔진 런타임](../EngineRuntime/05-Time.ko.md) 5장 `TimeStepPolicy`). 네트워크 세션에 들어가면 `fixedStepSeconds = 1 / net.tick.rate`가 되고 서버와 클라이언트가 같은 값을 쓴다(서버가 접속 승인 때 알려 준다).
- `net.tick.rate` 기본값은 **60**이다. 허용 범위는 10–240이고 세션 중에는 바꾸지 않는다.
- tick 번호 `NetTick`은 서버가 세션을 연 뒤 실행한 고정 스텝 수다. 1부터 세고 0은 "없음"이다. 내부 64 bit, wire 32 bit다(60 Hz로 2년 넘게 돌아야 넘친다). 서버는 wire 범위의 끝에서 1시간분 앞에 닿으면 세션을 `ServerShutdown`으로 닫는다. 넘침을 처리하는 코드 경로는 두지 않는다.
- **복제 순번**(`NetRevision`)은 tick과 따로 센다. 서버 `NetSend`의 송신 패스가 돌 때마다 1씩 오르고(1부터, 0은 "없음") 필드의 변경 도장과 연결별 송신·확정 위치가 이 번호를 쓴다(6.5·7.10절). tick은 시뮬레이션의 시간축이고 순번은 "무엇을 보냈나"의 축이다. 둘을 나눈 이유: 일시정지 중이거나 고정 스텝이 0번인 frame에 바뀐 값은 tick이 그대로라 tick 도장으로는 "이미 보낸 것"과 구분되지 않는다. 32 bit이고 tick과 같은 규칙으로 넘치기 전에 세션을 닫는다.
- **전용 서버의 frame은 tick 하나다.** 전용 서버 루프는 tick 간격으로 frame을 돌리고 frame마다 고정 스텝을 한 번 실행한다. 늦으면 쉬지 않고 다음 frame을 돌려 따라잡되 한 번에 `maxCatchUpTicks`(기본 4)까지만 따라잡고 나머지 시간은 버린다(`net.tick.dropped`). 루프는 `DedicatedServer` 모듈의 `ServerLoop`이고, 시작할 때 `net.tick.rate`를 한 번 읽는다. 세션의 tick rate는 CVar가 아니라 이 루프의 값이다. 그래서 프레임당 한 번 반영되는 물리 결과(물리 3.5절)도 전용 서버에서는 tick마다 반영된다.
- 프로세스 안 서버 World(2.7절)는 호스트 프로세스의 frame 안에서 자기 누적으로 0–N 스텝을 돈다(클라이언트와 같은 규칙). 스텝이 0번인 frame에도 `NetReceive`·`NetSend`는 돈다. 이 World에서는 물리 결과를 고정 스텝마다 반영해야 되감기 이력(9.10절)이 스텝마다 맞는다. 물리 단계에 요청한다(11.5절).
- 클라이언트는 화면 frame과 tick이 다르다. 한 frame에 0–N 스텝이 돌고 상한은 `maxSubsteps`(클라이언트 기본 4)다. 넘친 누적은 버리고 tick 시계가 다시 맞춘다(9.1절).
- 클라이언트의 tick 길이 조절은 스텝 길이(dt)를 바꾸지 않고 **누적 속도**를 바꾼다. `GameClock`의 누적 배율(`SetFixedAccumulationScale`, 기본 1, 범위 0.9–1.1)을 쓴다(엔진 런타임 44장). `PlayerStart` 전에 tick을 돌리지 않는 것은 `SetFixedAccumulationHeld`, 서버 pause는 `SetPaused`다. 시뮬레이션 dt는 늘 `1 / rate`다.
- 송신 주기는 tick과 따로 둔다. 서버 `net.send.rate`(기본 = tick rate)는 tick rate의 약수여야 하고, 클라이언트 입력 송신은 `net.input.send_interval`(기본 1 tick)이다.

## 2.6 tick 순서

엔진 단계(`EngineStage`)에 아래를 더한다(11.5절 개정 요청). 굵은 글씨가 새 단계다.

| 위치 | 단계 | 서버 | 클라이언트 |
| --- | --- | --- | --- |
| frame 시작(`ScriptInput` 앞) | **`NetReceive`** | 수신 queue 비우기(번호 순 정렬, 3.4절) → ACK·신뢰 메시지 → 세션 메시지 처리 → 입력을 입력 queue에, RPC를 실행 대기열에 | 수신 queue 비우기(번호 순 정렬) → ACK·신뢰 메시지 → 상태 frame 적용(생성·파괴·필드) → 필드 통지 호출(7.11절) → 권한 상태를 보정 대기에 |
| 그 직후 | **`NetReconcile`** | 없음 | 예측 상태와 권한 상태 비교 → 다르면 되돌리고 재실행(9.5절) |
| 그 직후(가변 Tick 앞) | **`NetInterpolate`** | 없음 | 관찰 객체를 보간 시각의 값으로 놓음(9.9절) |
| Physics 단계의 고정 스텝마다 맨 앞 | **`NetStepBegin`** | tick 번호 올림 → 이 tick의 입력 꺼냄 → 대기 중인 RPC 실행 | tick 번호 올림 → 이 tick의 입력 표본을 떠서 입력 이력에 저장 |
| 고정 스텝 | `ScriptFixedResume` → 사용자 Fixed hook(`NetStep` hook 포함) → `PhysicsSimulate` | 시뮬레이션 | 예측 시뮬레이션 |
| 고정 스텝마다 맨 뒤 | **`NetStepEnd`** | 예측 필드를 예측 정밀도 값으로 맞춤(6.3절) → 되감기 이력 기록 | 예측 필드를 예측 정밀도 값으로 맞춤 → 예측 상태 이력 저장 |
| frame 끝(`LevelStreaming` 뒤) | **`NetSend`** | 송신 주기가 됐으면 복제 순번 올림 → 복제 파이프라인(7.9절) → 연결 작업 → 일괄 송신 | 입력 frame·ACK·RPC를 담아 송신 |

- 수신에서 송신까지가 한 frame 안이므로 서버는 입력을 받은 tick에 그 결과를 내보낸다(추가 지연 0 tick).
- 엔진의 frame은 가변 Tick(PrePhysics) → Physics 단계의 고정 스텝들 → 나머지 가변 Tick → PreRender 순이다(엔진 런타임 15.4절). `NetInterpolate`는 첫 가변 Tick 앞이라 그 frame의 게임 코드가 보간된 관찰 객체를 본다. `NetSend`는 `LevelStreaming`(레벨 편입) 뒤라 그 frame에 편입된 레벨의 복제 객체가 같은 frame에 등록되고 클라이언트의 셀 보고(7.4절)도 그 frame에 나간다.
- 서버의 `NetReceive`가 끝난 뒤 도착한 패킷은 다음 frame에 처리한다. 수신 lane이 찍은 도착 시각은 통계와 시계 추정에만 쓴다.
- pause: 서버가 세션을 멈추면 고정 스텝이 돌지 않고 tick 번호가 멈춘다. `NetReceive`·`NetSend`는 계속 돈다. 멈춘 동안 바뀐 복제 값도 나간다(변경 도장이 tick이 아니라 복제 순번이다 — 2.5절). 받은 RPC는 고정 스텝을 기다리지 않고 `NetReceive` 끝에서 실행한다(8.4절 — pause를 푸는 RPC가 실행돼야 한다). 서버는 `Clock` frame의 paused 표시로 알리고 클라이언트는 tick 진행을 멈춘다(9.1절). 클라이언트 혼자 멈추는 pause는 네트워크 세션에 없다.

## 2.7 실행 형태

| 형태 | 구성 | `NetMode` |
| --- | --- | --- |
| 단독 | `NetHost` 없음 | `Standalone` |
| 전용 서버 | 서버 `NetHost` | `DedicatedServer` |
| 클라이언트 | 클라이언트 `NetHost` | `Client` |
| 플레이어 호스팅 | 한 프로세스에 서버 GameInstance(서버 World + 서버 `NetHost`)와 클라이언트 GameInstance(클라이언트 World + 클라이언트 `NetHost`). 둘은 메모리 소켓으로 잇는다 | 서버 쪽은 `DedicatedServer`, 클라이언트 쪽은 `Client` |

- **한 World가 서버와 클라이언트를 겸하는 형태(UE listen server)는 만들지 않는다(NWD3).** 플레이어가 호스트가 되는 게임은 프로세스 안에 서버 World를 따로 띄운다. 호스트 플레이어도 다른 플레이어와 같은 클라이언트 경로(예측·보간 포함)를 탄다.
  - 얻는 것: 게임 코드의 경우가 "권한 측"과 "클라이언트" 둘뿐이다. UE에서 listen server에서만 나는 버그 부류(로컬 조종 Pawn이 권한이기도 한 경우의 분기)가 생기지 않는다. 전용 서버로 옮길 때 고칠 것이 없다.
  - 내는 것: 호스트 기기가 World 둘을 메모리에 두고 시뮬레이션을 두 번 한다. 서버 World는 렌더·오디오 없이 돈다(서버 타깃과 같은 구성 — `WorldStreamingMode::AllCellsWithoutClientOnly`).
  - 엔진 런타임 18장의 `NetMode::ListenServer` 값과 월드 스트리밍의 listen server 언급은 지운다(11.5절). 기존 문서의 정의를 바꾸는 결정이라 11.6절 확인 항목에 올린다.
- 프로세스 안 연결은 암호화와 소켓을 건너뛴다(3.11절). 패킷 번호·ACK·frame 코드는 같다.
- 외부 플레이어는 호스트의 서버 `NetHost`에 4장의 경로(직접·홀펀칭·relay)로 붙는다.
- Strata의 Tryout은 같은 방법으로 서버 하나와 클라이언트 여럿을 띄운다(10.16절).
- 엔진 런타임 18장은 지금 한 Engine에 GameInstance 하나와 게임 World 하나를 둔다. 플레이어 호스팅, Tryout 다중 클라이언트, `NetBot`의 `full` 방식은 한 Engine에 GameInstance를 여럿 둬야 하고 인스턴스마다 `NetMode`·World·`NetHost`·CVar 네트워크 역할(8.7절)이 따로다. 18장 개정 요청이다(11.5절).

## 2.8 오류 규칙

- 상대가 보낸 byte는 전부 적대적 입력으로 다룬다. 읽기는 모두 범위 검사를 하고(`NetBitReader`는 넘치면 실패 상태가 되고 이후 읽기는 0을 돌려준다), 실패하면 그 패킷을 버린 뒤 연결의 위반 수를 올린다. 위반이 한도(`net.conn.max_violations`, 기본 8회/10 s)를 넘으면 `ProtocolViolation`으로 닫는다. 신뢰 메시지를 받는 쪽이 거절하면 한도를 기다리지 않고 닫는다. 순서가 있는 흐름이라 건너뛸 수 없고, 다시 받아도 결과가 같다. 틀린 `State` frame도 한도를 기다리지 않고 닫는다. 앞 레코드가 이미 상태 저장소에 섞여 이어 갈 수 없다(6.19절 "거절된 뒤"). 어떤 수신 경로도 assert·abort·Fatal 로그를 내지 않는다.
- 인증된 뒤의 위반(schema에 없는 필드 번호, 소유하지 않은 객체에 대한 서버 RPC, 범위 밖 양자화 값)도 같다. 값은 schema의 범위로 검증한 뒤에만 게임 코드에 넘긴다.
- 자기 쪽 프로그래밍 오류(등록하지 않은 객체 복제, 권한 없는 쪽의 상태 쓰기)는 개발 빌드에서 진단 로그와 assert, 배포 빌드에서 무시와 카운터다.
- API는 엔진의 `Result<T>`를 쓴다. 메시지는 영어다.
- 할당: tick마다의 임시 메모리는 연결 작업별 scratch arena에서 쓰고 tick 끝에 되돌린다. 정상 상태(접속·해제 없음)의 `NetSend`는 heap 할당이 0이어야 하고 통계(`net.mem.tick_allocs`)로 본다.

## 2.9 시간 단위

- 설정 구조체의 시간은 모두 ms다(`uint32 timeoutMs`). CVar는 사람이 읽기 좋은 초나 ms로 받고, 단위를 Help에 적는다.
- 재는 값(시각, 도착 시각, RTT, 암호화 시간)은 ns다. LAN의 RTT처럼 1 ms보다 짧은 값이 있다.
- 둘은 `NetBase/NetTime.h`의 `NetMsToNs`·`NetSecondsToMs`로만 잇는다.
