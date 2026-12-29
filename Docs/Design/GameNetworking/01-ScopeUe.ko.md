# 1. 범위·대조

[표지](README.ko.md)

## 1.1 범위

- **전송.** UDP 소켓, 암호화된 연결, 패킷 번호와 ACK, 신뢰 stream, 조각화, 대역 예산, 주소 이동.
- **세션.** 접속 검증과 승인, 플레이어 생성, 월드 전환, 재접속, 종료.
- **복제.** 복제 객체 등록, schema 생성, 양자화, 변경 통지, 생성·파괴, subobject, 참조, 조건, 휴면.
- **관심과 대역.** 필터, 관심 격자, 우선순위, 송신 주기 단계, delta 압축.
- **RPC.** 서버·소유 클라이언트·전체 클라이언트 세 방향, 신뢰·비신뢰.
- **예측.** tick 시계 맞추기, 입력 stream, 보정과 재실행, 화면 보간, 되감기 판정, 캐릭터 이동 연동.
- **진단.** 통계, Trace, 조건 시뮬레이터, 패킷 캡처, 질의 도구, 예측 디버거, 운영 지표, 봇 클라이언트. 다른 장의 자료 구조는 10장이 요구하는 계측 지점을 처음부터 갖는다.
- **매치메이킹.** 파티, 대기열, 매치 구성, 게임 서버 배정, 보충, 평점, 세션 목록과 그 진단(12·13장). 자체 서버 `NetMatch`.
- **도구 프로그램.** 매치메이킹 서버, 봇 클라이언트, 캡처 분석·매치 모의 실행 Commandlet.

## 1.2 범위 밖

- 온라인 서비스 가운데 계정(가입·로그인)·친구·presence·채팅·음성은 provider adapter 자리와 이 문서가 쓰는 접점(신원 확인, 승인 토큰 확인, 세션 광고·조회)만 정한다. 매치메이킹과 세션 목록은 범위 안이다(12·13장).
- 게임 서버는 전용 서버뿐이다. 플레이어의 기기가 서버를 맡는 방식(UE listen server, P2P 호스트), 클라이언트끼리의 직접 통신, 홀펀칭과 relay는 하지 않는다(NWD146, 4장).
- 한 월드를 여러 서버 프로세스로 나누는 구조(UE MultiServer Replication, 원격 객체)는 하지 않는다. `NetObjectId`에 서버 식별자를 더할 여지만 남긴다(6.1절).
- 일반 물리 body의 예측 재시뮬레이션은 Jolt의 플랫폼 간 결정성을 확인한 뒤의 단계다(9.12절).
- 사전 학습 압축(패킷 캡처로 만든 사전)은 후속이다(7.8절). 캡처 도구(10.10절)가 선행이다.
- 음성 전송은 오디오 문서의 후속이다. 이 문서는 비신뢰 frame 종류 하나를 예약한다.

## 1.3 원칙

1. **맞출 기존 코드가 없다.** 같은 일을 하는 경로를 둘 두지 않는다. UE가 호환 때문에 함께 유지하는 이중 구조(1.5절)는 각각 하나만 만든다. 전체 계획 17장과 Sparks 14장의 초안도 이 문서에 맞춰 고친다(11.5절).
2. **서버 권한.** 게임 상태는 권한 측만 바꾼다. 클라이언트가 보낸 것은 입력과 RPC뿐이고 서버가 전부 검증한다.
3. **변경 통지만 쓴다.** 값 비교로 변경을 찾는 경로(polling)는 만들지 않는다.
4. **복제 상태는 게임 객체 밖에 둔다.** 양자화 사본을 연속 메모리에 두고, 연결별 작업은 그 사본만 읽는다. 이것이 병렬의 전제다.
5. **고정 tick.** 입력·상태·예측·되감기·기록이 모두 tick 번호 하나를 시간축으로 쓴다.
6. **진단이 구조의 일부다.** 계측 지점은 나중에 붙이지 않는다. 모든 계층이 통계 식별자를 갖고, 패킷의 모든 bit가 어느 객체의 어느 필드인지 추적할 수 있어야 한다.
7. **시험은 시간에 기대지 않는다.** loopback 전송과 명시적 tick 진행으로 손실·지연·순서 뒤섞기를 seed로 재현한다.

## 1.4 UE 5.8 구조(소스로 확인한 사실)

| 영역 | UE 5.8.4 | 위치 |
| --- | --- | --- |
| 계층 | 소켓 → 패킷 처리기(handshake·암호화·압축) → NetDriver·NetConnection → 채널(Control 0, Voice 1, DataStream 2, Actor 동적) → 복제 → 게임 프레임워크 | `EC/BaseEngine.ini` `[/Script/Engine.NetDriver]` |
| 접속 | 무상태 handshake(쿠키 20 byte, secret 64 byte) 뒤 Control 메시지 Hello → Challenge → Login → Welcome → Netspeed → Join | `EN/Public/PacketHandlers/StatelessConnectHandlerComponent.h`, `EN/Public/Net/DataChannel.h:173–234` |
| 역할 | `ROLE_Authority`·`ROLE_AutonomousProxy`·`ROLE_SimulatedProxy`·`ROLE_None` | `EN/Classes/Engine/EngineTypes.h:3585–3592` |
| 복제 조건 | 17개. 그중 5개는 replay 연결을 가른다 | `CoreUObject/Public/UObject/CoreNetTypes.h:18–35` |
| 휴면 | Never·Awake·DormantAll·DormantPartial·Initial | `EngineTypes.h:3600–3610` |
| 복제 경로 | legacy(RepLayout), Replication Graph 플러그인, Iris. Iris는 컴파일에 포함되고 실행 기본은 꺼짐(`net.Iris.UseIrisReplication` 0) | `IR/Private/Iris/IrisConfig.cpp:15`, `EC/BaseEngine.ini:346` |
| Iris 한 tick | dirty 목록 → 월드 위치 → 필터 → polling(병렬 task) → 조건 → 양자화 → 범위 갱신 → dirty 전파 → 우선순위 → delta baseline 준비 → 연결별 쓰기 | `IR/Private/Iris/ReplicationSystem/ReplicationSystem.cpp:1035–1142` |
| Iris 기본 크기 | 복제 객체 65,536, delta 압축 객체 2,048, 그룹 2,048(셋 다 생성 인자의 기본값). baseline은 객체·연결당 2(고정) | `IR/Public/Iris/ReplicationSystem/ReplicationSystem.h:98–135`, `IR/Private/Iris/ReplicationSystem/DeltaCompression/DeltaCompressionBaselineManager.h:60` |
| Iris 필터 | 항상 관련, 제외, 연결, 2D 격자, 부모 따라가기 격자, 그룹. 범위 이탈 hysteresis 6 frame | `IR/Public/Iris/ReplicationSystem/Filtering/`, `EC/BaseEngine.ini:1501–1503` |
| Iris 우선순위 | 구, 소유자 가산 구, 시야각, 위치 기반, 개수 제한 | `IR/Public/Iris/ReplicationSystem/Prioritization/` |
| 병렬 | polling task(`net.Iris.NumPollingTasks`), 연결별 tick task. 연결별 tick은 설정 셋이 모두 켜져야 하고 기본은 꺼짐 | `EN/Private/NetDriver.cpp:378–382, 1255–1296`, `EN/Classes/Engine/NetDriver.h:698–705` |
| 기본값 | 서버 net tick 상한 30 Hz, 연결당 100,000 byte/s, 패킷 1,024 byte, 신뢰 버퍼 512, timeout 60 s, keep-alive 0.2 s | `EC/BaseEngine.ini:1852–1871`, `CoreUObject/Public/UObject/CoreNet.h:794`, `EN/Classes/Engine/NetConnection.h:82` |
| 소켓 | 수신 스레드와 일괄 수신(`recvmmsg`, Unix 전용)이 구현돼 있고 기본은 꺼짐 | `EP/Online/OnlineSubsystemUtils/.../IpNetDriver.cpp:59, 74` |
| 이동 | CharacterMovement는 가변 delta + timestamp로 이동을 묶어 보내고 서버가 보정을 보낸다. NetworkPrediction(Beta)과 Mover(Experimental)는 고정 tick 기반 | `EN/Classes/GameFramework/CharacterMovementComponent.h:2405–2608`, `EP/Runtime/NetworkPrediction`, `EP/Experimental/Mover/README.md` |
| 물리 복제 | Default·PredictiveInterpolation·Resimulation(WIP 표기)·None | `EngineTypes.h:3614–3633` |
| 방어 | DDoS 감지(단계별 quota, 기본 꺼짐), RPC DoS 감지(기본 꺼짐) | `EC/BaseEngine.ini:1873–1892`, `:1924–1925` |
| 패킷 순서 | 순서가 어긋난 패킷을 cache(기본 32개)에 모아 순서대로 처리한다(`net.DoPacketOrderCorrection` 기본 1) | `EN/Private/NetConnection.cpp:88–97, 3475–3486` |
| 기록 | 복제 stream을 기록하는 별도 드라이버. 설정상 Iris를 쓰지 못한다 | `EC/BaseEngine.ini:347` |

## 1.5 UE가 겹쳐 가진 것과 Rocks의 선택

| UE가 함께 유지하는 것 | Rocks |
| --- | --- |
| 복제 경로 셋(legacy·Replication Graph·Iris) | Iris 구조 하나 |
| 변경 감지 둘(polling·push)과 완전 push 클래스 예외 목록 | 변경 통지 하나(6.4절) |
| Actor 채널과 DataStream 채널, bunch 계층 | 채널 없음. 패킷 안의 frame과 신뢰 stream(3.5·3.6절) |
| 참조 체계 둘(NetGUID·PackageMap, NetRefHandle·NetToken) | `NetObjectId`와 토큰 테이블 하나(6.9절) |
| 직렬화 둘(손으로 쓴 NetSerialize, reflection 기반)과 허용 목록 | 메타 컴파일러가 생성한 직렬화 하나(6.2절) |
| 이동 시간축 둘(가변 delta, 고정 tick) | 고정 tick 하나(2.5절) |
| 복제 조건 17개 | 소유자 전용·소유자 제외·초기 전용·그룹(6.10절). replay는 연결 종류로 다룬다 |
| 기록 전용 드라이버 | 같은 복제 경로의 기록 연결(5.10절) |
| 병렬 경로와 단일 스레드 경로 | 병렬이 기본(7.9절). 단일 스레드는 디버그용 CVar |
| 옛 기본값(30 Hz, 1,024 byte, 수신 스레드 꺼짐) | 60 Hz, 1,200 byte, 일괄 송수신 기본(2.5·3.1·3.2절) |
| 평문 연결과 선택 암호화 | 항상 암호화(3.3절) |

## 1.6 FishNet에서 가져온 것

FishNet은 규모 구조(객체마다 연결마다 조건을 평가하는 관심 관리, 단일 스레드 복제, byte 단위 직렬화)는 참고하지 않는다. 예측을 쓰는 쪽 틀은 UE보다 정돈돼 있어 아래를 가져온다.

| 항목 | FishNet 위치 | 이 문서 |
| --- | --- | --- |
| 클라이언트 tick 길이를 조금씩 늘리고 줄여 서버에 맞춘다(기본 1%) | `FN/Managing/Timing/TimeManager.cs` | 9.1절 |
| frame당 tick 상한과 넘친 tick 버리기 | 같은 파일 | 2.5절 |
| 입력을 여러 개 겹쳐 보내고 서버 입력 queue에 상한을 둔다 | `FN/Managing/Prediction/PredictionManager.cs` | 9.2·9.3절 |
| 실행 상태 flag(정상 실행·재실행·실제 입력 여부) | `FN/Object/Prediction/ReplicateState.cs` | 9.6절 |
| 클라이언트가 자기 상태를 보관해 보정 기준으로 쓴다 | `PredictionManager.cs`(local states) | 9.7절 |
| 시뮬레이션과 화면을 나눠 화면만 보간한다 | `FN/Object/NetworkObject/NetworkObject.Prediction.cs` | 9.8절 |
| 재실행 중 overlap 이벤트를 tick별 기록으로 판정 | `FN/Generated/Component/Prediction/NetworkCollider.cs` | 9.5절 |
| 되감기 시점을 tick + tick 안 진행률로 지정 | `FN/Managing/Timing/PreciseTick.cs` | 9.10절 |
| 연산만 보내는 timer·stopwatch, 컬렉션 연산 delta | `FN/Object/Synchronizing/` | 6.12절 |
| 주기 조건을 여러 frame에 나눠 검사 | `FN/Managing/Server/Object/ServerObjects.Observers.cs` | 7.3절 |
| 전체 RPC의 소유자 제외 | `FN/Object/NetworkBehaviour/Attributes.cs` | 8.2절 |
| 빌드별 코드 제거(유료판 기능, 문서 설명만 확인) | FishNet 문서 Features | 8.6절 |

## 1.7 Rocks 현재 상태와 빈 곳

있는 것:

- `Crypto/Channel.h`: `NoiseHandshake`(NK), `DatagramSealer`·`DatagramOpener`(64 bit counter, 2048 창), `ChannelServerKey`. 구현과 시험이 끝났다.
- `GameInstance`의 `NetMode`(Standalone·DedicatedServer·ListenServer·Client)와 `GameplayWorldSubsystem::HasAuthority`. 실행 경로는 Standalone·DedicatedServer만 있다(엔진 런타임 18·20장).
- GameDirector·GameState·PlayerState·PlayerController 뼈대(19·20장). 복제는 없다.
- CharacterMovement의 권한 단독 실행 경로(35장, ERD90). 저장 이동·보정·smoothing은 CR28로 미뤄져 있다.
- 월드 스트리밍의 서버 방식 `AllCellsWithoutClientOnly`(4.9절).
- Sparks의 `@net`·`@rpc` 문법과 권한 구역 분석, `@deterministic`의 부수 효과 장부(스펙).
- 진단 기반: `TraceCounter`·`TraceCpuScope`·채널, `Log::*`와 `LogCategory`, `cvar::Var`·`cvar::Command`, `trace-report` Commandlet.
- `Task`의 `WorkerScheduler`·`ParallelFor`, `DeterministicMath`, `ContentHashing`(BLAKE3), `Compression`.
- 변경 통지 CN2의 생성 setter(6.4절이 이 위에 선다).

없는 것: 소켓 계층을 포함한 네트워크 코드 전부, Server 타깃 실행 파일(BS7), 리플렉션의 복제 지정자, Sparks `@net`·`@rpc`의 실행부.

## 1.8 이 기능을 기다리는 문서

| 문서 | 기다리는 것 | 이 문서 |
| --- | --- | --- |
| 엔진 런타임 18.3절 `NetMode::Client` 경로 | 접속과 복제 | 5장 |
| 엔진 런타임 19장 GameState 복제가 BeginPlay를 트리거, 비활성 PlayerState, 월드 전환 이어받기 | 세션 | 5.3·5.5·5.6절 |
| 엔진 런타임 35장 CR28 네트워크 예측 | 캐릭터 이동 예측 | 9.11절 |
| 이벤트 리플렉션 `BlueprintAuthorityOnly` 대응, 권한 발행 | 권한 이벤트 | 8.7절 |
| 리플렉션 확장 "Replicated 계열(네트워크 단계)" | 복제 지정자 | 6.2절 |
| CVar 24장 `Authority` 치트 함수 | 서버 실행 RPC | 8.7절 |
| 월드 스트리밍 5.2절 서버 스트리밍·층 복제·클라이언트별 셀 목록 | 관심과 셀 | 7.4절 |
| BuildTargets BS7 Server 타깃 | 서버 실행 | 2.3절, NW4 |
| Sparks 14장·12장 R4 복제 schema 교체 | 실행부 | 6.2·8.6절 |
