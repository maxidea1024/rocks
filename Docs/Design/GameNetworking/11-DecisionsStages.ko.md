# 11. 결정·단계

[표지](README.ko.md)

## 11.1 결정

모두 권장안으로 확정한 것이다. 사용자가 직접 정한 것은 표시했다. 기존 문서의 정의를 바꾸는 것은 11.6절에 다시 올렸다.

| 번호 | 결정 | 근거 |
| --- | --- | --- |
| NWD1 | 모듈은 `NetBase`·`NetSocket`·`NetTransport`·`NetReplication`·`NetPrediction`·`NetGame`·`NetDiagnostics`·`ScriptNet`. 앞의 셋은 Core 계층에만 의존한다 | relay 서버가 엔진 없이 전송 코드를 쓴다. 17장 초안의 두 모듈로는 경계가 모자란다 |
| NWD2 | 네트워크 상태는 전부 `NetHost`에 달린다. 전역 없음. 프로세스당 매치 하나만 첫 시험 대상 | 프로세스 안 서버 + 클라이언트, 봇, 시험이 같은 구조를 쓴다 |
| NWD3 | 한 World가 서버와 클라이언트를 겸하는 형태를 만들지 않는다. 플레이어 호스팅은 프로세스 안 서버 World + 클라이언트 World | 2.7절. 게임 코드의 경우가 둘로 준다 |
| NWD4 | 변경은 통지로만 안다. polling 경로 없음. 놓친 통지는 검증 도구로 찾는다 | UE가 push model과 polling을 함께 유지하는 비용을 피한다 |
| NWD5 | 고정 tick 하나가 시간축. 기본 60 Hz. 서버 frame = tick 하나 | 입력·상태·예측·되감기·기록이 같은 번호를 쓴다 |
| NWD6 | 서버 타깃과 서버용 도구는 Windows x64·Linux x64만 | **사용자 결정(2026-12-22)** |
| NWD7 | 채널 계층 없음. 패킷 = frame 나열, 신뢰 전달은 메시지 흐름(제어 흐름 하나 + 루트 객체별 객체 흐름) | UE의 채널·bunch 이중 구조를 하나로 |
| NWD8 | 패킷 번호 = 봉인 counter. 한 frame에 받은 묶음은 번호 순으로 정렬해 처리하고, frame을 넘긴 늦은 패킷은 버린다 | 상태를 옛 값으로 되돌리지 않는 가장 단순한 규칙. UE는 재정렬 cache로 순서를 맞춘다(3.4절). 늦어서 버린 수는 상대에게 알려 손실 통계와 가른다 |
| NWD9 | 명시적 휴면 상태 없음 | 6.11절. 바뀌지 않는 객체의 비용이 구조상 0이다 |
| NWD10 | datagram 상한 1,200 byte 고정. 경로 MTU 탐색 없음 | 조각 없는 안전값. 탐색은 필요가 측정될 때 |
| NWD11 | 모든 연결 암호화. 예외는 프로세스 안 연결뿐 | 평문 경로를 따로 유지하지 않는다 |
| NWD12 | 플랫폼 경로 위에서도 자체 연결(암호화 포함)을 그대로 쓴다 | 코드 경로와 서버 키 확인을 하나로 |
| NWD13 | 경로는 연결과 독립. 직접·홀펀칭·relay·플랫폼. 홀펀칭과 relay 준비를 겹쳐 진행하고 연결 중 전환한다. port 예측은 하지 않는다 | **사용자 요구(홀펀칭·릴레이 고려)**. 4장 |
| NWD14 | rendezvous·relay는 backend 조회 없이 서명 ticket과 peer 서명만 검증한다(메모리에 두는 것은 등록·slot 표뿐). 자체 프로그램 `NetRelay` | backend 의존 없이 지역별로 늘린다 |
| NWD15 | 직렬화 실행부는 descriptor를 읽는 것 하나. 타입별 생성 코드는 측정 뒤의 최적화 | Sparks hot reload가 실행 중 schema 교체를 요구한다. 경로를 둘 두지 않는다 |
| NWD16 | 상태 저장소 + 필드별 변경 순번 + 연결별 `sentRev`·`ackedRev`. 연결별 변경 mask 사본 없음 | 메모리가 연결 수와 무관. 손실 처리가 순번 하나를 되돌리는 것으로 끝난다 |
| NWD17 | 레벨 배치 객체는 `LevelBlock`으로 묶고 생성 레코드를 보내지 않는다 | 초기 동기화 비용이 바뀐 필드에만 든다 |
| NWD18 | 필드 조건은 `OwnerOnly`·`SkipOwner`·`InitialOnly`·그룹 + 필드 문 | UE 17개 중 replay용과 역할 중복을 뺀 것 |
| NWD19 | 신뢰 RPC의 순서 단위는 루트 객체 | 무관한 객체끼리 막지 않는다 |
| NWD20 | 관심 격자는 2D, 떠남은 0.2 s 지연 + 거리 10% 여유 | Iris와 같은 지연 값(6 frame @ 30 Hz), FishNet의 거리 여유 |
| NWD21 | 우선순위 = 정적 인자 × 기다린 tick 수. 누적값 저장 없음 | 굶지 않고 상태가 없다 |
| NWD22 | 거리 단계별 송신 주기(1·2·4 tick) | 먼 객체의 대역과 CPU를 함께 줄인다 |
| NWD23 | 값 delta의 기준은 객체별 공유 이력(깊이는 시간으로). `NetDelta` 타입에만 | Iris의 (객체, 연결)별 기준과 객체 수 한도(기본 2,048)가 필요 없다 |
| NWD24 | 연결 작업 병렬이 기본. 바뀐 객체는 공통 레코드를 한 번 직렬화 | 병렬을 옵션으로 두면 시험되지 않는다 |
| NWD25 | 연결 대역 상한 기본 64,000 byte/s, 손실·RTT로 조절 | UE 기본(100,000)보다 낮게 시작하고 측정으로 올린다 |
| NWD26 | 수신 없음 timeout 10 s(로드 중 60 s), 재접속 창 30 s | UE 기본 60 s는 끊긴 플레이어가 너무 오래 남는다 |
| NWD27 | 시계: 서버가 입력 여유를 보고하고 클라이언트가 누적 속도를 ±2% 안에서 조절 | FishNet의 틀. 기준 신호는 RTT 추정이 아니라 실제 여유 |
| NWD28 | 조종 객체는 입력 stream + 상태 비교 + 재실행. 이동 전용 RPC 쌍 없음. 양쪽이 예측 정밀도 값으로 이어 가고, 조종 연결에는 예측 상태 전체를 매번 보낸다 | 이동 말고도 같은 틀을 쓴다. 손실 구간에서도 비교가 멈추지 않는다 |
| NWD29 | 관찰 객체는 버퍼 보간. 남의 입력 전달은 하지 않는다 | 단순하고 대역이 작다. 후속으로 더할 수 있다 |
| NWD30 | 되감기는 이력의 도형으로 직접 계산(물리 body를 옮기지 않는다). 상한 250 ms | 다른 시뮬레이션에 영향이 없다 |
| NWD31 | 캐릭터 이동은 단독 실행에서도 고정 스텝 `NetStep` 경로 | 이동 경로를 둘 두지 않는다 |
| NWD32 | 통계는 3단계. 뜨거운 경로는 잠금·atomic 없는 블록별 덧셈 | 10.1·10.2절 |
| NWD33 | 캡처는 평문 지점에서 뜨고 형식은 하나(분석·기록 재생·golden·압축 학습 공용) | wire가 암호화돼 외부 도구로 볼 수 없다 |
| NWD34 | 운영 지표는 로그·파일·statsd로 내보낸다. 서버가 HTTP endpoint를 열지 않는다 | 공격면과 의존을 늘리지 않는다 |
| NWD35 | 수신 경로는 어떤 입력에도 assert·abort하지 않는다. 위반은 세고, 누적되면 닫는다 | 서버 안정성 |
| NWD36 | RPC는 `Send<이름>`으로 보내고, 선언한 함수는 본문이다 | UE의 `_Implementation` 접미사 규칙을 쓰지 않는다 |
| NWD37 | 하지 않는 것: 호스트 이전, TCP 터널 relay, 다중 서버 월드, 패킷 엔트로피 부호화(후속) | 1.2·4.9·7.8절 |
| NWD38 | 변경 도장과 연결별 송신·확정 위치는 tick이 아니라 복제 순번(송신 패스마다 1 오른다) | 일시정지 중이거나 고정 스텝이 없는 frame의 변경도 빠지지 않는다(2.5절) |
| NWD39 | 객체 참조와 클라이언트 → 서버 RPC의 대상은 generation을 싣는다. `State`·`Input`·`Rpc` frame은 월드 번호를 싣는다 | slot 재사용·월드 전환과 엇갈린 참조를 위반이 아니라 "대상 없음"으로 가른다 |
| NWD40 | 주소 prefix 차단을 하지 않는다. 남용에는 쿠키를 강제한다 | 출발 주소 위조로 남의 주소를 차단시키는 수단을 주지 않는다(3.12절) |
| NWD41 | ticket에 peer 공개키를 넣고, 묶을 때 서버 쿠키에 서명하게 한다 | 평문으로 오가는 ticket의 재생으로 등록·slot을 가로채지 못한다(4.2절) |
| NWD42 | 조각·재전송을 하는 운반로는 제어 흐름 하나. 객체 흐름은 순서 영역이다 | 방향마다 운반 자리가 하나다(3.5·3.6절) |
| NWD43 | 받은 값은 필드에 직접 쓰고 frame 끝에 반영 hook → 변경 통지 → `OnReplicated` 순으로 부른다 | setter의 검증은 권한 측 몫이고, 통지는 모든 값이 들어간 뒤여야 한다(7.11절) |
| NWD44 | CVar·명령·통계 이름의 마디는 snake_case | Config D7의 이름 문법 |
| NWD45 | 매치메이킹 서버를 자체 프로그램 `NetMatch`로 만든다(사용자 지시). 4장 ticket과 5.4절 승인 토큰의 발급자를 겸한다 | 플랫폼 SDK 없이 대기열·배정·NAT 뒤 호스팅까지 한 벌로 시험하고 운영한다(12.1절) |
| NWD46 | 클라이언트·게임 서버와 `NetMatch`의 통신은 `NetTransport` 연결이다. HTTP를 쓰지 않는다 | 암호·방어·캡처·조건 시뮬레이터가 한 경로다. 서버가 먼저 보내는 알림이 많다 |
| NWD47 | matcher는 데이터 정의(JSON5)로 움직이는 순수 함수다. 사용자 규칙은 C++ `MatchRule` | 모의 실행과 시험이 실제 서버와 같은 결과를 낸다(12.5절) |
| NWD48 | 후보 판정은 가장 오래 기다린 요청(anchor)의 허용 폭으로 한다. 끌려가는 쪽의 한계는 정의의 `pull_max`(기본은 `max`) | 양쪽 폭을 요구하면 평점이 외진 요청이 끝없이 밀린다(12.5절) |
| NWD49 | 평점은 Weng–Lin 근사(Plackett–Luce)를 직접 구현하고, 전용 서버가 보고한 결과로만 갱신한다 | 다팀 순위를 다루고 닫힌 수식이다. 클라이언트와 플레이어 호스트의 보고는 믿을 근거가 없다(12.10절) |
| NWD50 | 서버 프로세스를 띄우는 일은 `MatchHostAllocator` 접점이다. 내장은 등록 대기와 한 기기 실행기 | fleet 운영 도구는 배포 환경마다 다르다(12.7절) |
| NWD51 | `NetMatch`의 대기 상태는 메모리에만 둔다. 재시작은 클라이언트·host의 재등록과 대기 증명·증서로 잇는다(NWD53·NWD56). 영속은 평점·벌점·매치 기록·서버 상태 | 대기 상태는 수십 초짜리다. 저장소에 쓰면 주기마다 I/O가 든다(13.3절) |
| NWD52 | 대기열에 든 단위는 "매치 요청"이라 부른다. ticket은 4장의 것만 가리킨다 | 같은 말이 둘을 가리키지 않게 |
| NWD53 | host마다 인증서와 키를 준다(fleet 키는 인증서 서명용). 재등록의 매치 신고와 결과 보고는 `NetMatch`가 서명한 배정 증서가 있어야 받는다 | fleet 공용 키 하나면 서버 한 대의 탈취가 fleet 전체다. 재시작 뒤 host의 자기 신고만으로 매치와 평점이 생기면 안 된다(12.7절) |
| NWD54 | 매치 결과는 저장소가 매치 ID와 함께 원자적·멱등으로 반영하고, 그 뒤에 host에 답한다. 평점 갱신은 한 줄로 순서대로 처리한다 | 답 앞뒤 어느 시점에 죽어도 결과가 없어지거나 두 번 들어가지 않는다(12.10절) |
| NWD55 | matcher의 예산은 시간이 아니라 작업 단위다. 주기의 입력은 시작 때의 요청 집합으로 고정하고 조각으로 나눠 돈다 | 기기 속도와 무관하게 출력이 같아야 순수 함수(NWD47)다. 서비스 스레드의 응답이 밀리지 않는다(12.5·13.4절) |
| NWD56 | 재접속은 재개 토큰, 대기 시간과 파티의 복원은 `NetMatch`만 검증하는 HMAC 증명으로 한다. 직전 부팅의 것을 복구 창 안에서 한 번만 받는다 | 일회용 증명을 재접속에 다시 쓸 수 없다. 증명이 요청·구성원·재시작에 묶이지 않으면 대기 시간을 꾸밀 수 있다(12.2·13.3절) |
| NWD57 | 클라이언트 World에서 `HasAuthority()`는 로컬 묶음(복제로 받지 않았고 루트 Actor와 그 component에 복제 클래스가 없는 묶음)만 참이다. 복제 클래스의 instance는 언제나 거짓이다(복제가 끊겨 남은 객체 포함). UE `TearOff`와 다르다 | 권한 구역을 클래스 단위로 뺀 빌드와 빼지 않은 빌드의 동작이 같아야 한다(6.14·8.6절) |
| NWD58 | 예측 입력은 구성원 자리 번호가 붙은 조각의 목록이다. 묶음 구성이 바뀌어도 남은 구성원의 입력은 그대로 쓰인다 | 구성 전체를 번호 하나로 묶으면 무기를 바꿀 때마다 이동 입력까지 버려진다(9.2절) |
| NWD59 | 접속 검증에 빌드 ID를 쓰지 않는다. 빈도 제한 값은 schema 해시에 넣지 않는다. schema 묶음은 안정 타입 ID 순으로 모은다 | 서버만 고친 빌드와 플랫폼별 빌드가 붙어야 한다. 호환은 해시가 정한다(5.2·6.2절) |
| NWD60 | 접속·검증·승인은 엔진을 모르는 `NetSession`에 두고 `NetHost`가 World와 잇는다 | 봇과 시험이 엔진 없이 접속한다. 접속 규칙이 World 수명과 섞이지 않는다 |
| NWD61 | 상태 질의 하나가 운영 감시·서버 목록·LAN 찾기·개발용 키 받기를 겸하고 서버는 게임 소켓으로 답한다 | 형식과 한도가 하나다. 찾기 전용 port를 여러 서버가 나눠 받는 문제가 없다(5.9절) |
| NWD62 | 애니메이션은 재생 기록(기준 tick·위치·배율)을 상태로 복제하고 각자 재생한다. pose·이벤트·상태 기계는 보내지 않는다. 표준 컴포넌트 `NetAnimation` | 재생 중 대역이 없고 늦게 들어온 클라이언트도 맞는 위치에서 본다. RPC로 시작을 알리면 늦은 접속자가 놓친다(9.15절) |
| NWD63 | 지정자가 없는 `Vec3`는 줄이지 않고 그대로 보낸다. 줄이려면 `NetPrecision`을 단다 | 기본을 1 cm로 두면 크기·방향·색이 조용히 망가진다. UE `FVector` 필드도 그대로 보낸다. 대역은 `net.schema`의 표시로 찾는다(6.3절) |
| NWD64 | 컨테이너의 delta는 연산 기록이 아니라 원소마다의 변경 순번과 지운 키의 묘비로 만든다 | 연결마다 기록을 두지 않고 잃은 레코드도 보통 규칙으로 다시 보낸다. 순번 공백과 전체 재요청이 없다. 중간 삽입이 비싼 것은 받아들인다(6.16절) |
| NWD65 | 객체 참조의 양자화 상태는 handle이 아니라 `NetObjectId`다 | 서버와 클라이언트의 상태가 같은 값이라 수렴 시험과 `checksum`이 바로 비교한다. 받는 쪽은 대상이 늦게 와도 번호를 잃지 않는다(6.17절) |

## 11.2 UE와 다른 점

1.5절(겹친 구조를 하나로)에 더해 게임 코드를 쓰는 사람이 알아야 할 차이다.

| UE 5.8 | Rocks |
| --- | --- |
| listen server | 없음. 프로세스 안 서버 World(2.7절) |
| `GetLocalRole`·`GetRemoteRole` | `GetNetRole()` 하나. 조종 연결은 등록부에 묻는다 |
| `DOREPLIFETIME` 등록 함수 | 지정자만 쓴다. 등록 코드 없음 |
| `ReplicatedUsing`의 OnRep | `OnReplicated = 함수` |
| 필드를 그냥 쓰면 다음 polling에 잡힌다(push model이 아닐 때) | setter 또는 `MarkNetDirty`가 필요하다. 놓치면 `net.debug.verify_dirty`가 잡는다 |
| dormancy와 `FlushNetDormancy` | 없음 |
| `IsNetRelevantFor` 가상 함수(게임 스레드, 객체 접근 가능) | `NetFilter`(worker에서 실행, 게임 객체를 읽지 않는다) |
| `NetUpdateFrequency`(Hz) | `minInterval`(tick 수)과 거리 단계 |
| RPC 본문 `Foo_Implementation`, 호출 `Foo()` | 본문 `Foo`, 호출 `SendFoo()` |
| 신뢰 RPC 순서: Actor 채널 안 | 루트 객체 안(같다) |
| `ServerMove`·`ClientAdjustPosition` | 입력 stream과 보정(9장) |
| CharacterMovement가 가변 delta | 고정 tick |
| seamless travel의 중간 월드 | 없음. 연결을 유지한 채 월드를 바꾼다 |
| replay 전용 조건·드라이버 | 기록 연결 |
| 연결 timeout 60 s | 10 s |
| 순서가 어긋난 패킷을 cache에 모아 순서대로 처리(`net.DoPacketOrderCorrection`) | 한 frame 안에서만 정렬하고 frame을 넘긴 것은 버린다 |
| 기본 암호화 없음(패킷 처리기 선택) | 항상 암호화 |
| NAT 통과는 OnlineSubsystem·플랫폼 몫 | 내장 rendezvous·홀펀칭·relay + 플랫폼 provider 자리 |
| Network Profiler·Networking Insights(별도 도구) | 통계·캡처·`net-report`·질의 명령(10장) |

## 11.3 단계

순서대로 한다. 각 단계는 기능과 그 진단을 함께 끝낸다. 경로 추상화(`receiverIndex` 조회, `NetPath`)는 NW2부터 들어가 있고 NW14는 provider를 더한다. NW18·NW19(매치메이킹)의 핵심 기능이 기대는 것은 NW2–NW4와 NW14(ticket, 플레이어 호스팅)다. 다만 진단 칸의 `NetBot` 매치 방식은 NW9, 프로세스 안 서버와 Tryout은 NW17, Sparks binding은 NW15, 재참가와 재접속의 맞물림은 NW16이 있어야 끝난다.

| 단계 | 기능 | 진단(같은 단계에 끝낸다) |
| --- | --- | --- |
| NW1 | `NetBase`(bit reader·writer, tick 타입), `NetSocket`(Win64·Posix·메모리) | 통계 등록부, `socket.*`, 조건 시뮬레이터, `NetTestBed` 뼈대(가상 시각) |
| NW2 | 연결: handshake(보안 채널 4절), 패킷 번호·ACK·RTT, frame, keep-alive·timeout·`Close`, 방어(3.12절) | `handshake.*`·`packet.*`·`conn.*`, 연결 이벤트 이력, 캡처 ring과 `net-report` 기본, `net.conns` |
| NW3 | 신뢰 메시지·조각, 대역 예산과 적응, 주소 이동·경로 확인 | `reliable.*`·`rate.*`·`budget.*`, overlay 1 |
| NW4 | 세션: `NetHost`, 접속 검증·승인, `NetMode::Client` 경로, `open`·`disconnect`, LAN 찾기, 상태 질의, Server 타깃 실행(BuildTargets BS7). 넷으로 나눈다: NW4a 세션 핵심(`NetSession`), NW4b 상태 질의·LAN 찾기, NW4c 엔진 연결(`NetGame`, 엔진 런타임 44.2·44.4·44.5절), NW4d Server 타깃 | `session.*`, 종료 사유, `net.status`, 접속 요약 로그 |
| NW5 | schema(메타 컴파일러 지정자), 직렬화기, 양자화, 변경 통지, 상태 저장소 | `net.schema`, `verify_dirty`, `quantize.clamped` |
| NW6 | 복제 핵심: 등록부, `LevelBlock`, 생성·파괴, subobject, 참조·토큰, 조건·그룹, 역할, `State` frame, 확정·손실, 프레임워크 객체 복제, 초기 동기화. 필터는 `Always`·`OwnerOnly`. 여섯으로 나눈다: NW6a 레코드와 확정, NW6b 그룹·필드 문·큰 레코드, NW6c 참조·토큰, NW6d World 연결, NW6e `LevelBlock`, NW6f 프레임워크 객체와 초기 동기화(6.17절) | `net.object`, `record_guards`, `checksum`, 타입별 byte, `net.top` |
| NW7 | RPC(8장), 치트 전달 | `rpc.*`, `net.rpcs` |
| NW8 | 관심 격자, 필터 단계, 떠남 지연, 스트리밍 연동, 우선순위, 예산 배분, 송신 주기 단계 | `net.why`, `net.grid`, `draw_scope`, `interest.*`·`priority.*` |
| NW9 | 병렬과 규모: 수신 lane, 양자화·선직렬화·연결 작업 병렬, 공통 레코드, `NetBot`(store), 규모 시험(11.4절), 게임 서버의 용량 산정표(11.7절). 측정에 따라 Registered I/O·GSO | `tick.stage.*`, 필드별 bit(주석 sink), 운영 지표, 단계별 비용 측정 |
| NW10 | delta 압축(`NetDelta`) | `delta.*` |
| NW11 | tick 시계, 입력 stream, 예측 틀(`NetStep`·보정·재실행·`Once`), 화면 표현, 관찰 객체 보간 | `clock.*`·`input.*`·`predict.*`·`interp.*`, overlay 2·3, 보정 기록, `draw_prediction` |
| NW12 | 캐릭터 이동 예측(엔진 런타임 35장 CR28), 이동 애니메이션과 클립 하나의 `NetAnimation`(9.15절), 용량 산정표 다시 재기(11.7절) | 입력 timeline |
| NW13 | 되감기 판정 | `rewind.*`, `draw_rewind`, 서버 디버그 도형 전달 |
| NW14 | rendezvous·홀펀칭·relay(`NetRelay`), 경로 전환, 플레이어 호스팅(프로세스 안 서버), 주소 숨김 모드, relay 용량 측정(11.7절) | `nat.*`·`path.*`·`relay.*`, relay 지표, NAT 모형 시험 |
| NW15 | Sparks 실행부(`ScriptNet`), 빌드별 본문 제거 | Sparks 쪽 진단 문구 |
| NW16 | 재접속, 월드 전환, 기록 연결과 재생 | `session.reconnect.*`, 캡처를 재생 source로 |
| NW17 | Strata 패널과 Tryout 다중 클라이언트, `NetBot`(full), 장시간 시험, 용량 산정표 완성과 권장 구성의 24시간 확인(11.7절) | 패널 전체 |
| NW18 | 매치메이킹 핵심(12·13장): `NetMatchClient`·`NetMatchService`·`NetMatch`, 신원(`Dev`·`SignedToken`), 파티, 대기열 정의, matcher(평점 폭·팀 균형·ping·규칙·역할), host 인증서·등록·배정(`Registered`·`LocalProcess`)과 배정 증서, 승인 토큰(`NetAuthMatch`)과 ticket 발급, 재개 토큰, `MatchClient`·`MatchHostAgent`, 서비스 loop와 matcher 조각 실행, 가벼운 연결 설정. 평점 값은 저장소에서 읽기만 한다. 용량 측정(11.7절) | `net.match.*` 통계(연결·대기열·matcher·배정·토큰·방어), `net.match.status`·`queues`·`why`·`player`·`hosts`·`matches`, 이벤트 이력, `match-sim`·`match-cert`, `NetBot` 매치 방식, 프로세스 안 서버 |
| NW19 | 매치메이킹 나머지: 수락 확인, 보충과 재참가, 평점 갱신과 `File` 저장소, 벌점, 세션 목록과 참가 코드(`NetSessionMatch`), 플레이어 호스팅 매치, 재시작 복구(대기 증명·파티 증서·증서로 host 복구·결과 한 번만 반영), 계획된 종료, 키 교체, 운영 명령, Sparks binding | 나머지 통계(수락·보충·평점·세션 목록·저장소), 매치 기록, 운영 지표와 경보 값, Strata 매치 탭 |
| NW20 | `AnimationComposition`(UE montage) 동기화(9.15절): 슬롯·섹션, 예측 재생, root motion 이동, ragdoll 시작 상태. `AnimationComposition` 재생이 먼저 있어야 한다. 그것이 들어오면 순서와 무관하게 NW13 뒤 언제든 한다 | `net.anim.*`, `net.anim` |

후속(단계 번호 없음, 필요가 확인되면 스펙부터): 물리 body 예측·재시뮬레이션(9.12절), 예측 생성(9.13절), 패킷 엔트로피 부호화·사전 학습(7.8절), 플랫폼 경로 provider(4.8절), 서버 거리 스트리밍(7.4절), 남의 입력 전달(9.9절).

## 11.4 시험과 완료 기준

시험은 실제 시계에 기대지 않는다. `NetTestBed`가 메모리 소켓과 가상 시각으로 tick을 한 칸씩 진행하고, 망 조건은 seed로 정한다.

| 종류 | 내용 |
| --- | --- |
| 단위 | bit reader·writer 경계, 직렬화기마다 round-trip·범위·잘린 입력, ACK·손실 판정, 신뢰 메시지 순서와 창, token bucket, 격자 등록·이동 |
| 시나리오 | 접속과 사유별 거절, 참가 전 시한·상한, 재접속(복제 상태 비우기 포함), 월드 전환과 엇갈린 frame, 범위 들어옴·떠남과 지연, 멈춤 상태에서의 파괴, RPC 순서·소유 검사·빈도 제한, 파괴·소유 변경과 엇갈린 RPC, pause 중 RPC와 복제, 주소 이동, 경로 전환(올리기·내리기), 초기 동기화 순서와 완료, 생성·파괴 레코드의 중복 도착, `LevelBlock`과 상태의 도착 순서, slot 재사용 뒤의 옛 참조, ACK 손실 뒤의 번호 복원, 위조 주소 패킷 속에서 연결 유지 |
| **수렴 불변식** | 임의 연산 열(필드 쓰기, spawn·destroy, 범위 변화, 소유 변경, 그룹 가입·탈퇴, 필드 문, pause 중 쓰기)과 임의 망 조건(손실·순서 바뀜·중복·지연) 뒤에 연산을 멈추고 충분히 진행하면 **클라이언트 저장소가 서버 저장소의 그 연결 몫과 같다**. seed를 바꿔 가며 대량으로 돌린다. 실패하면 seed와 연산 열을 남긴다 |
| 병렬 동등성 | `net.send.parallel` 0과 1, `net.recv.inline` 0과 1의 출력 byte가 같다 |
| wire golden | 정해진 시나리오의 캡처 파일을 golden과 비교한다. 프로토콜 번호를 올릴 때만 갱신한다 |
| 적대적 입력 | 복호 뒤 평문을 변형한 패킷(bit 뒤집기, 절단, 범위 밖 값, 모르는 index)을 수신 경로에 넣는다. crash·assert 없음, 위반 수만 오른다. 고정 seed |
| NAT 모형 | 메모리 소켓 위에 NAT 층(mapping: 목적지 무관·대칭, filtering: 주소·port 제한, hairpin 여부)을 얹어 조합마다 기대 경로(홀펀칭 성공 / relay)가 나오는지 본다 |
| 예측 | 손실·지연 조합에서 보정 뒤 상태가 서버와 같아진다. 시계 조절이 목표 여유로 수렴한다. `Once` 효과가 재실행에서 한 번만 난다. 되감기 질의가 기록한 시점의 도형으로 판정한다 |
| 플랫폼 교차 | Windows 클라이언트 ↔ Linux 서버, 그 반대. wire와 schema 해시가 같다 |
| 장시간 | 봇으로 24 h. 메모리 증가 없음. tick과 복제 순번을 wire 범위의 끝 근처에서 시작시켜 세션 닫기 규칙(2.5절)을 본다 |
| 매치메이킹 | 13.8절의 표(matcher 불변식·진행·결정성, 시나리오, 재접속, 토큰, 신뢰 경계, 대기 증명, 재시작, 결과 한 번만, 평점, 모의 실행 golden, 규모) |

완료 기준(단계 공통): 그 단계의 진단 칸이 끝났다, 위 표에서 해당하는 시험이 통과한다, 서버 타깃이 Windows·Linux에서 빌드되고 돈다.

**규모 목표(NW9)** — 권장안이다(11.6절). 정원의 상한이 아니라 합격선이다. 합격선 밖의 비용은 11.7절 용량 산정표로 잰다.

| 항목 | 목표 |
| --- | --- |
| 연결 | 100 |
| 등록 객체 | 100,000(그중 매 tick 움직이는 것 10,000) |
| tick rate | 60 Hz, `tick.overrun` 0 |
| 서버 네트워크 단계 합(`NetReceive` + `NetSend`) | tick당 4 ms 이하(기준 장비와 worker 수는 NW9에서 기록한다) |
| 연결당 범위 안에서 매 패스 바뀌는 객체 | 150(이동 객체 10,000개가 맵에 퍼진 상태). 이보다 빽빽한 장면은 `rate` 상한을 올려서 다룬다 |
| 연결당 송신 | 위 조건과 64,000 byte/s에서 `priority.starved` 0 |
| 공통 레코드 사용률 | 위 조건에서 `shared_hits` 비율 70% 이상 |
| 서버 네트워크 메모리 | 150 MiB 이하(상태 저장소 15, 연결 100개 × 약 0.5, delta 이력, 격자. 캡처 ring 제외) |
| 정상 상태 heap 할당 | 0(`mem.tick_allocs`) |
| 진단 비용 | 단계 0 ≤ 0.5%, 단계 1 ≤ 3%(10.1절) |

연결당 64,000 byte/s는 60 Hz에서 패스당 약 1,060 byte, 객체 레코드로 70–100개다. 범위 안에서 바뀌는 객체 150개가 거리 단계(7.7절)에 면적 비율 16%·33%·51%로 나뉘면 패스당 수요가 `150 × (0.16 + 0.33 / 2 + 0.51 / 4) ≈ 68`개라 예산 안에 든다. 범위 안의 바뀌는 객체가 수백 개를 넘는 장면은 이 예산으로 굶지 않을 수 없다. 그때는 `staleness` 순서로 고르게 늦어지고 연결 작업의 비용은 평가 상한(7.6절)에 묶인다.

목표에 못 미치면 구간별 숫자(`tick.stage.*`)로 원인을 적고 구조를 고친다. 객체 수를 줄이라는 권고로 끝내지 않는다.

**예측 품질(NW11–NW12).** 손실 없는 조건·같은 플랫폼에서 걷는 캐릭터의 보정이 10 s에 1회 이하. `Average` preset에서 `predict.snaps` 0.

## 11.5 다른 문서 개정 요청

이 문서는 아래 문서를 직접 고치지 않는다. 담당 세션에 알리고 각 문서의 개정으로 반영한다.

| 문서 | 요청 |
| --- | --- |
| [엔진 구현 계획](../EngineImplementationPlan.ko.md) 17장 | 이 문서를 정본으로 가리키게 줄인다. 모듈 이름(NWD1), 초기 목표(11.4절 — 17.1절의 "dedicated server와 16 client"를 대체), "listen server는 후속"·"P2P·NAT 통과 범위 밖" 문구 삭제(NWD3, 4장), 매치메이킹 서버를 범위에 추가(NWD45, 12·13장) |
| [보안 채널](../SecureChannel.ko.md) 4절 | datagram 종류 3·5와 16–33 예약(3.2절), `Open` frame으로 클라이언트 index 전달, 프로세스 안 연결의 무봉인 예외, Hello 길이를 "고정 1,200 byte"에서 "경로의 datagram 상한"으로(relay 1,189 — 3.2절), relay 캡슐, `DatagramSealer`를 연결별 송신 잠금 아래에서만 쓰는 규칙(2.4절) |
| [BuildTargets](../BuildTargets/03-Design/03.07-DedicatedServer.ko.md) 3.7·BS7 | 서버 플랫폼을 Windows·Linux로(macOS 삭제, NWD6). `ROCKS_WITH_SERVER_CODE` 매크로. `Programs/NetRelay`·`NetMatch`·`NetBot` 타깃(Linux의 `NetBot`은 Program 타깃 — `store` 방식). 게임 프로젝트가 자기 규칙 모듈을 링크한 `NetMatch` 변형을 Program 타깃으로 만들 수 있어야 한다(12.5절) |
| [엔진 런타임](../EngineRuntime/README.ko.md) 5장 | 누적 배율(2.5절). 엔진 런타임 44장이 `GameClock`의 `SetFixedAccumulationScale`·`SetFixedAccumulationHeld`로 설계했다 |
| 엔진 런타임 15장 | `EngineStage`에 `NetReceive`·`NetReconcile`·`NetInterpolate`·`NetStepBegin`·`NetStepEnd`·`NetSend`(2.6절). `NetSend`는 `LevelStreaming` 뒤, `NetInterpolate`는 첫 가변 Tick 앞. 네트워크 권한 World에서는 물리 결과 반영을 고정 스텝마다(2.5절) |
| 엔진 런타임 18장 | `NetMode::ListenServer` 삭제(NWD3), `Client` 경로(5.3절), `NetHost` 소유. 한 Engine에 GameInstance 여럿(인스턴스마다 `NetMode`·World·`NetHost`) — 플레이어 호스팅, Tryout 다중 클라이언트, `NetBot`의 `full` 방식(2.7절) |
| 엔진 런타임 19–21장 | `ApproveJoin(const PlayerJoinInfo&)`, `NetPlayer`를 받는 `Login`, `OnPlayerDisconnected`·`OnPlayerReconnected`, `Player` 공통 기반(Sparks 이름 `SessionPlayer` — `ScriptName` 지정), 클라이언트 World의 BeginPlay 시점, 월드 전환 이어받기(`SaveForTravel`·`RestoreFromTravel`), 월드 전환의 `OpenWorld` 정리에서 `Logout` 대신 `OnTravelDetach`(21.3절), 정원 설정(5.2–5.7절). 엔진 런타임 44장(네트워크 World, 2026-12-22 설계)이 받았고 그 장이 다르게 정한 것 여덟 가지는 이 문서 개정 5에 맞췄다. **추가 요청**: `GameInstance::OnMatchAssigned`와 결과 보고·보충 요청 입구(13.6절 — World가 열리기 전의 일이라 GameDirector가 아니라 GameInstance) |
| 엔진 런타임 35장 | CR28: 이동을 `NetStep` 고정 스텝 경로 하나로(9.11절) |
| [애니메이션 컴포지션](../AnimationComposition/README.ko.md)(그 문서 8.5절이 받았다) | 재생 위치를 밖에서 정할 수 있는 재생, 상태 없이 시간으로 구간·위치 구하기, 화면 pose 없이 시간 구간만으로 이벤트와 root motion 뽑기, 필요한 뼈만 계산하는 서버 pose(9.15절) |
| ObjectRuntime | hot 레코드의 "복제 등록됨" bit(6.4절) |
| [변경 통지](../ChangeNotification.ko.md) 3.2절·CN-D10 | 생성 setter 끝과 중앙 쓰기 지점(Registry 참조 API, 리플렉션·경로 쓰기)에 복제 dirty hook(6.4절), `ROCKS_NET_DIRTY`, 생성 setter의 "대입 뒤" 부분(반영·통지)만 부르는 복제 적용 입구(7.11절), 재실행 중 통지를 미뤘다가 한 번 내는 입구(9.5절) |
| 리플렉션 확장·[함수 리플렉션](../FunctionReflection.ko.md) FD12 | 필드 지정자(6.2절 표), 타입 지정자 `NetDelta`·`NetLod`·`NetInput`, 함수 지정자 `Rpc`·`Reliable`·`Unreliable`·`SkipOwner`·`NetRateLimit`·`NetBurst`·`Validate`(FD12가 예약해 둔 `Server`·`Client`·`NetMulticast`를 대체), 매개변수에 지정자를 다는 기구와 `NetRange`·`NetPrecision`·`NetMaxCount`·`NetSensitive`, 선언 매크로 `ROCKS_RPC_SENDER`. 메타 컴파일러의 schema·보내는 함수 생성 |
| [Sparks 14장](../SparksLanguage/14-Network.ko.md)·6장·12장 | 8.8절 목록, 6.2절의 schema 생성과 hot reload 규칙. 반영됨(Sparks 14장 2026-12-22 개정). 14.10절의 질문 Q1–Q11은 8.8절의 표로 답했다. 개정 5에서 바뀐 것(복제 클래스 instance의 `HasAuthority`, 문맥의 `fromNetwork`, 입력 조각의 자리 번호)은 Sparks 14.7·14.4·14.6절에 영향이 있다 |
| [월드 스트리밍](../WorldStreaming/04-Runtime.ko.md) 4.9·5.2절 | 클라이언트 셀 보고와 `LevelBlock`(7.4절), listen server 언급 삭제, 레벨이 다 들어온 뒤의 통지 `LevelChange::AdoptionFinished`(6.17절) |
| 레벨 패키지·쿠킹 | 복제 배치 객체의 안정 순서 목록, 정적 토큰 표, 콘텐츠 manifest 해시(5.2·6.1·6.9절). 표와 해시는 쿠킹 대상(클라이언트·서버)과 무관한 입력으로 만들고, 그 패키지에 실리지 않는 에셋은 경로 해시만 싣는다(6.9절). 추가 콘텐츠별로 표를 나눌지는 쿠킹 쪽이 정한다 |
| 물리 | 판정 도형의 tick별 transform 읽기(9.10절), 관찰 객체의 kinematic 전환(9.12절), 네트워크 권한 World에서 고정 스텝마다 결과 반영(2.5절) |
| [Trace](../TraceSystem.ko.md) | `net.*` 채널, 역할을 붙인 counter 이름 `net.sv.*`·`net.cl.*`(10.2절), `trace-report --net`(10.4절) |
| CVar 13.2절·24장 | `Authority` 치트의 전달 경로(8.7절). `ConfigContext::SetNetworkRole`을 `NetHost`가 부른다. 문맥의 네트워크 역할을 GameInstance 단위로(한 프로세스에 서버와 클라이언트가 함께 있을 때) |
| Strata | Tryout 네트워크 설정과 네트워크 패널(10.16절). 패널의 매치 탭과 Tryout의 프로세스 안 매치메이킹 서버(13.5절) |
| 오디오 | 음성용 `Datagram` frame 예약(3.5절) |
| Localization 4.9절 | 네트워크 수신용으로 "빠진 키"를 기록하지 않는 `Text` 읽기(잎 코드 문구와 `ReadTextHistory` 모두). NW5의 속성 codec이 쓴다(6.3절) |

## 11.6 확인 필요

권장안으로 진행하되 사용자의 확인을 받아 둘 항목이다.

| 번호 | 항목 | 권장안 | 다른 선택 |
| --- | --- | --- | --- |
| Q1 | 규모 목표 | 연결 100·객체 10만(11.4절). 자료 구조의 기본 크기와 NW9의 합격선이 여기서 나온다. 사용자 방향(2026-12-23): 목표를 올리기보다 서비스 때 인프라를 산출할 수치가 있으면 되고, 그 수치는 추정이 아니라 잰 지표에 근거해야 한다(11.7절) | 더 큰 목표(수백 연결)면 수신 lane 수와 연결 작업 배분을 NW9에서 더 다룬다. 구조는 같다 |
| Q2 | listen server 제거(NWD3) | 프로세스 안 서버 World. 엔진 런타임 18장과 월드 스트리밍의 기존 정의를 바꾼다 | UE처럼 한 World가 겸하게 하면 호스트의 메모리·CPU가 줄지만 게임 코드의 경우가 하나 늘고 예측·보간 분기가 생긴다 |
| Q3 | rendezvous·relay 운영 | 자체 `NetRelay`를 NW14에 만든다(개발·LAN·자체 호스팅용으로도 필요). 플랫폼 relay는 provider 자리만 둔다 | 플랫폼 relay만 쓰면 NW14가 줄지만 플랫폼 SDK 없이는 NAT 뒤 호스팅을 시험할 수 없다 |
| Q4 | 매치메이킹의 범위와 규모(NWD45) | 12.1절의 범위, 한 프로세스에 연결 20,000·대기 요청 10,000(13.4절). 계정 시스템과 여러 기기의 fleet 운영은 접점만 둔다 | 계정 서버나 fleet 운영 도구까지 직접 만들면 별도 스펙이 필요하다. 더 큰 인구는 `NetMatch` 수평 확장 설계가 추가로 든다 |
| Q5 | 평점과 벌점의 영속 저장 | 내장 `File` 저장소(한 프로세스용)와 `MatchStore` 접점 | 처음부터 외부 DB에 맞추면 운영 환경이 정해져야 한다 |

정해진 것(다시 묻지 않는다): 서버 플랫폼은 Windows·Linux(NWD6), 기존 초안과의 호환은 고려하지 않는다(1.3절 원칙 1), 매치메이킹 서버를 함께 만든다(NWD45).

## 11.7 용량 산정표

서비스를 준비할 때 서버 대수·회선·메모리를 계산할 수 있도록 단계마다 재서 남기는 수치다(사용자 요구 2026-12-23). 11.4절의 규모 목표는 합격선이고, 이 표는 합격선을 넘는 구간까지 재서 비용이 어떻게 늘어나는지 보인다. 장비 가격은 다루지 않는다.

**재는 것**

| 대상 | 단계 | 바꾸는 축(기준값에서 한 축씩) | 남기는 값 |
| --- | --- | --- | --- |
| 게임 서버 | NW9. 예측과 캐릭터가 들어간 NW12 뒤, 전체 봇이 생기는 NW17에서 다시 잰다 | 연결 1·25·50·**100**·200·500·1,000 / 등록 객체 1만·**10만** / tick rate 20·30·**60** / 범위 안에서 바뀌는 객체 50·**150**·300 / 연결당 송신 상한 16,000·32,000·**64,000** byte/s / worker 1·4·8 | CPU 시간(초당 core·초, 네트워크 단계와 나머지를 나눔), tick 시간 p50·p99, 메모리(고정분과 연결당), 연결당 송수신 byte와 패킷 수(평균·p95) |
| 접속 폭주 | NW9 | 1초에 들어오는 연결 10·50·100 | 연결 하나의 handshake·초기 동기화 CPU와 byte, 걸린 시간, 그동안의 tick p99 |
| 한 기계에 서버 여럿 | NW9 | 연결 100인 서버 프로세스 1·2·4·8개 | `tick.overrun` 0을 지키는 최대 프로세스 수, 그때의 CPU·메모리 |
| `NetRelay` | NW14 | 중계하는 연결 100·1,000·5,000 | 연결당 CPU·메모리, 초당 패킷 1만 개당 CPU, 들어오고 나가는 byte |
| `NetMatch` | NW18 | 연결 1,000·5,000·20,000, 대기 요청 1,000·10,000 | 연결당 메모리, matcher와 메시지 처리의 CPU, 유휴 datagram 수 |

굵은 값이 기준값이다. 연결을 늘리다 `tick.overrun`이 생기면 그 지점과 원인 단계(`tick.stage.*`)를 적고 그 위는 재지 않는다.

**결과의 모양.** `NetBot --sweep <파일>`(10.15절)이 축을 차례로 돌려 JSON과 표를 만든다. 결과는 이 폴더의 용량 산정 문서에 싣고 단계마다 갱신한다. 문서에는 다음이 있다.

- 측정 조건: commit, 빌드 구성(최적화한 배포 구성), CPU 모델과 core 수, OS, worker 수, 봇이 같은 기계에 있었는지. 조건이 다른 결과를 한 표에 섞지 않는다. Windows와 Linux는 따로 잰다(Linux는 BuildTargets BS6 뒤).
- 비용 식: `고정분 + 연결당 × 연결 수 + 객체당 × 객체 수`의 계수와 오차. 선형에서 벗어나는 구간은 식 대신 잰 값을 싣는다. 잰 범위 밖의 값을 식으로 늘려 적지 않는다.
- byte는 UDP·IP 머리를 더한 값이다(회선 비용은 이 값으로 매겨진다).

**근거 규칙.** 회사가 필요한 인프라를 산출해 제출할 때 근거로 쓸 수 있어야 한다(사용자 요구 2026-12-23). 산출서의 숫자는 **잰 값**, **잰 값에서 계산한 값**, **서비스가 넣은 입력** 셋 가운데 하나이고 어느 쪽인지 적는다. 그 밖의 숫자는 싣지 않는다.

- 잰 값마다 측정 번호가 있고, 번호로 측정 조건과 10 s 묶음의 원본 기록(JSON lines)을 찾을 수 있다. 문서의 표는 원본에서 도구가 만든다. 손으로 옮겨 적지 않는다.
- 측정점 하나는 준비 구간 2분을 버린 뒤 10분을 재고 세 번 되풀이한다. 가운데 값과 최소·최대를 함께 싣는다. 다른 부하가 있는 기계에서 잰 결과는 쓰지 않는다(측정 중 다른 프로세스의 CPU 사용을 기록해 확인한다).
- 회선과 CPU의 근거는 봇을 **다른 기계**에 두고 실제 회선으로 잰 값만 쓴다. 한 기계나 메모리 소켓으로 잰 값은 개발 중 비교에만 쓰고 그렇게 표시한다.
- 비용 식은 계수를 구할 때 쓰지 않은 측정점으로 검증하고 오차를 싣는다. 오차가 10%를 넘는 항목은 식을 쓰지 않고 잰 표만 쓴다.
- 산출서가 권하는 구성(기계당 프로세스 수, 서버당 정원)은 그 구성 그대로 1시간 돌려 `tick.overrun` 0과 `priority.starved` 0을 확인한 기록이 있어야 한다. NW17에서는 24시간으로 확인한다.
- 봇의 행동도 근거의 일부다. 가만히 있는 봇의 결과는 하한으로만 싣고, 기준은 실제 플레이의 캡처를 재생하는 봇(`--behavior replay`)으로 잰다.

**산출서.** `NetBot --plan <결과 파일> --inputs <입력 파일>`이 산출서를 만든다. 입력은 최대·평균 동시 접속, 게임 중인 비율, 정원, 채움 비율, relay 비율, 여유 비율이다. 출력은 게임 서버·`NetRelay`·`NetMatch`의 프로세스 수, 기계 수, core, 메모리, 최대 회선, 월 전송량이고 줄마다 쓴 식·입력·측정 번호가 붙는다. 입력이 잰 범위를 벗어나거나 필요한 측정이 없으면 그 줄은 숫자 대신 `not measured`로 나오고 종료 코드가 0이 아니다.

**계산 식.** 문서는 계수를 채운 다음 식과 예 하나를 싣는다.

| 구할 것 | 식 |
| --- | --- |
| 게임 서버 프로세스 수 | 최대 동시 접속 × 게임 중인 비율 ÷ (서버당 정원 × 평균 채움 비율) |
| 기계 수 | CPU·메모리·회선 각각으로 구한 `프로세스 수 ÷ 기계당 프로세스 수` 가운데 가장 큰 값 ÷ (1 − 여유 비율) |
| 최대 회선 | 게임 중인 접속 × 연결당 p95 송신 |
| 월 전송량 | 평균 게임 중인 접속 × 연결당 평균 송신 × 시간 |
| relay 회선 | relay를 쓰는 연결 × 연결당 송수신 × 2(받아서 다시 보냄) |

동시 접속, 게임 중인 비율, 채움 비율, relay를 쓰는 비율은 서비스가 정하거나 운영하며 얻는 값이라 입력으로 남긴다.

**게임마다 다른 몫.** 게임 로직(이동·물리·AI)의 CPU는 게임이 정한다. 엔진의 표는 네트워크 몫과 표본 게임의 몫을 나눠 싣고, 게임 프로젝트는 같은 `--sweep`을 자기 서버에 돌려 자기 계수를 얻는다. 서비스가 시작되면 10.14절의 운영 지표가 같은 항목을 내므로 산출서를 실제 서비스의 값으로 다시 만들 수 있다(운영 지표의 JSON lines를 `--plan`이 그대로 읽는다).
