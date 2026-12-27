# 게임 네트워킹

기준일: 2026-12-28 · 개정 99 · 상태: **구현 중(NW1–NW5·NW6a–NW6d 끝, NW6e 구현 중)**

서버 권한 멀티플레이를 위한 전송·복제·RPC·예측·매치메이킹과 그 진단 도구의 구현 스펙이다. 모델은 UE 5.8의 네트워킹(서버 권한, 역할, 복제 필드, RPC, 휴면, 관련성)을 따르고, 내부 구조는 UE Iris 방식 하나만 만든다. 전체 계획 17장의 구체안이며 17장과 다른 곳은 11장 결정 표에 적었다. HTTP 문서 묶음인 [Networking](../Networking/HttpRequest.ko.md)과는 다른 기능이다.

| 장 | 내용 |
| --- | --- |
| [1. 범위·대조](01-ScopeUe.ko.md) | 범위, 원칙, UE 5.8 구조(소스로 확인한 사실), UE가 겹쳐 가진 것과 Rocks의 선택, FishNet에서 가져온 것, Rocks 현재 상태, 이 기능을 기다리는 문서 |
| [2. 모듈·실행 구조](02-Modules.ko.md) | 모듈과 의존, 타깃별 구성, 스레드, tick 순서, 고정 tick, 호스팅 형태, 오류 규칙 |
| [3. 전송](03-Transport.ko.md) | 소켓, datagram 형식, 연결 수립, 패킷 번호·ACK, frame, 신뢰 stream, 조각, 대역 예산, timeout, 주소 이동, loopback |
| [4. NAT 통과·릴레이](04-NatTraversal.ko.md) | 경로 추상화, rendezvous, 홀펀칭 절차, relay 프로토콜과 서버, 경로 선택·전환, 플랫폼 relay |
| [5. 세션](05-Session.ko.md) | 접속 메시지, 검증, 승인, 플레이어 생성, 월드 전환, 재접속, 종료 사유, 세션 찾기, 기록 연결 |
| [6. 복제](06-Replication.ko.md) | 복제 객체와 ID, schema, 양자화, 변경 통지, 상태 저장소, 생성·파괴, subobject, 참조, 조건, 휴면, 표준 타입, 역할 |
| [6. 복제 — 구현 규칙](06b-ReplicationRules.ko.md) | 6.16절(NW5: 지정자, schema 생성, 변경 표시, 키 단위 상태)과 6.17절(NW6: 번호, 상태 기계, 레코드 쓰기, 받는 쪽, World 연결) |
| [6. 복제 — World 연결](06c-ReplicationWorld.ko.md) | 6.18–6.27절(NW6d: 받은 값의 적용과 통지, 원소별 변경, `NetApplyContext`, World의 자리, 서버, 클라이언트, 진단, 시험) |
| [6. 복제 — 위치와 붙이기](06d-ReplicationTransform.ko.md) | 6.28–6.36절(NW6d5: `NetTransform`, 바뀐 Actor 찾기, 붙은 Actor를 받는 연결과 순서, 처음 위치, 옮기기, 서버만 옮기는 루트, 부모의 파괴, 루트가 아닌 component) |
| [6. 복제 — 진단](06e-ReplicationDiagnostics.ko.md) | 6.37–6.48절(NW6d6: 검증 설정의 합의, 불일치의 재요청, 상한 CVar, `net.object`·`net.top`·`net.schemas`·`net.dump_state`, 클라이언트 쓰기 경고, 적용 기록) |
| [6. 복제 — 레벨에 놓인 객체](06f-ReplicationLevels.ko.md) | 6.49–6.60절(NW6e: 명단과 레벨 key, `LevelReport`·`LevelBlock`, 연결마다의 상태 기계, 실행 중에 켜고 끄기, 손대지 않은 객체, 진단, 레벨 객체를 가리키는 참조) |
| [6. 복제 — 플레이어와 게임 상태](06g-ReplicationFramework.ko.md) | 6.61–6.71절(NW6f: GameState·PlayerState·PlayerController·Pawn의 필드, 받은 연결 잇기와 알리기, 클라이언트의 시작, 초기 동기화, 접속 해시) |
| [7. 관심·우선순위·압축](07-InterestPriority.ko.md) | 필터 단계, 관심 격자, 월드 스트리밍 연동, 우선순위와 예산, 송신 주기 단계, delta, 패킷 쓰기, 손실 처리 |
| [8. RPC](08-Rpc.ko.md) | 선언, 방향, 전달 종류, 순서, 검증·빈도 제한, Sparks 개정 |
| [9. 예측](09-Prediction.ko.md) | tick 시계, 입력 stream, 보정·재실행, 실행 문맥, 화면 보간, lag compensation, 캐릭터 이동, 결정성, 애니메이션 동기화 |
| [10. 진단·통계](10-Diagnostics.ko.md) | 통계 체계와 카운터 표, Trace·로그, 콘솔, overlay, 조건 시뮬레이터, 패킷 캡처, 질의 도구, 예측 디버거, 운영 지표, 봇, Strata |
| [11. 결정·단계](11-DecisionsStages.ko.md) | 결정 NWD1–NWD92, UE와 다른 점, 단계 NW1–NW21, 시험·완료 기준, 다른 문서 개정 요청, 확인 필요 항목 |
| [12. 매치메이킹](12-Matchmaking.ko.md) | 매치메이킹 서버 `NetMatch`: 신원, 대기열 정의, 파티와 매치 요청, 매치 구성, 수락 확인, 게임 서버 배정과 플레이어 호스팅, 승인 토큰·ticket 발급, 보충과 재참가, 평점과 저장소, 세션 목록 |
| [13. 매치메이킹 운영](13-MatchmakingOperations.ko.md) | 지역과 ping, 방어와 한도, 장애와 재시작, 실행 구조와 규모, 진단, 게임 쪽 API, UE 대조, 시험 |

## 용어

| Rocks | UE 5.8 | 뜻 |
| --- | --- | --- |
| 연결(`NetConnection`) | `UNetConnection` | 두 끝점 사이의 암호화된 통신 하나 |
| 경로(`NetPath`) | 없음(소켓 주소) | 연결이 지금 쓰는 길: 직접·홀펀칭·relay(4장) |
| frame | bunch | 패킷 본문 안의 한 단위(3.5절). 채널 계층은 없다 |
| 신뢰 stream | reliable bunch 순서 | 순서와 도착을 보장하는 메시지 흐름(3.6절) |
| 복제 객체(`NetObject`) | replicated actor·subobject | 복제에 등록된 객체 |
| `NetObjectId` | `FNetworkGUID`·`FNetRefHandle` | 복제 객체의 wire 식별자(slot + generation) |
| 복제 schema(`NetSchema`) | replication protocol·state descriptor | 한 타입의 복제 필드 배치와 직렬화 규칙 |
| 상태 저장소(`NetStateStore`) | Iris 양자화 상태 버퍼 | 게임 객체 밖에 둔 양자화 상태 사본(6.5절) |
| 변경 통지 | push model·dirty tracker | 필드를 쓰는 쪽이 dirty를 세우는 것(6.4절) |
| 범위(scope) | relevancy·scope | 한 연결이 지금 받는 복제 객체 집합 |
| 필터(`NetFilter`) | `UNetObjectFilter`·relevancy | 범위를 정하는 단계(7.1절) |
| 관심 격자(`InterestGrid`) | `UNetObjectGridFilter`·GridSpatialization2D | 2D 공간 필터(7.2절) |
| 복제 그룹(`NetGroup`) | net object group·`COND_NetGroup` | 연결별로 허용·차단하는 객체 무리 |
| 우선순위기(`NetPrioritizer`) | `UNetObjectPrioritizer` | 예산 안에서 보낼 순서를 정한다(7.6절) |
| 역할(`NetRole`) | `ENetRole` | `Authority`·`Controlling`·`Observing`(6.14절) |
| 휴면 | dormancy | 변경이 없을 객체를 갱신 대상에서 빼는 상태 |
| 토큰 테이블 | NetToken store | 이름·태그·문자열을 번호로 바꾸는 표(6.9절) |
| tick 시계(`NetClock`) | 없음(NetworkPrediction tick 정책) | 서버 tick 추정과 클라이언트 tick 길이 조절(9.1절) |
| 복제 순번(`NetRevision`) | 없음 | 서버 송신 패스마다 1씩 오르는 번호. 변경 도장과 연결별 송신·확정 위치의 축(2.5절) |
| 입력 stream | saved moves·input cmd | tick별 입력 기록과 전송(9.2절) |
| 보정 | correction·`ClientAdjustPosition` | 서버 상태로 되돌리기 |
| 재실행 | resimulation·replay moves | 보정 뒤 미확인 입력을 다시 실행 |
| 되감기 판정 | lag compensation·rewind | 서버가 과거 시점 hit 기록으로 판정(9.10절) |
| 기록 연결 | demo net driver·replay connection | 복제 stream을 파일로 받는 연결(5.10절) |
| 조건 시뮬레이터 | packet simulation settings | 손실·지연·순서 뒤섞기 주입(10.9절) |
| 매치 요청(`MatchRequest`) | 없음(플랫폼 서비스의 matchmaking ticket) | 대기열에 든 파티 하나(12.4절). ticket은 4장의 rendezvous·relay ticket만 가리킨다 |
| host(`MatchHost`) | 없음 | 매치메이킹 서버에 등록한 게임 서버(12.7절) |
| host 인증서·배정 증서 | 없음 | 게임 서버의 신원(fleet 키가 서명)과, 그 서버가 그 매치를 배정받았다는 `NetMatch`의 서명(12.7절) |
| 승인 토큰 | 없음(`PreLogin` 옵션 문자열) | 게임 서버에 들어갈 자격을 증명하는 서명된 값(5.4·12.8절) |
| 게임 규칙·상태 | GameMode·GameState·PlayerState | [엔진 런타임](../EngineRuntime/README.ko.md) 19·20장의 GameDirector·GameState·PlayerState |

UE 이름은 위 표와 1장 대조에만 쓴다. 다른 장과 코드는 Rocks 이름을 쓴다.

## 경로 약어

- `EN/` = UE `Engine/Source/Runtime/Engine/`, `IR/` = UE `Engine/Source/Runtime/Net/Iris/`, `NC/` = UE `Engine/Source/Runtime/Net/Core/`, `EC/` = UE `Engine/Config/`, `EP/` = UE `Engine/Plugins/`.
- 확인한 클론: `D:\github\UnrealEngine`(UE 5.8.4). 소스 읽기로 얻은 사실이고 실행 확인은 아니다.
- FishNet: 공개 저장소 `FirstGearGames/FishNet` 커밋 `0b89e8b`(2026-12-17, Apache 2.0), `FN/` = `Assets/FishNet/Runtime/`. 설계만 참고했고 코드는 가져오지 않는다.

## 다른 문서와의 관계

- 전체 계획: [엔진 구현 계획](../EngineImplementationPlan.ko.md) 17장(이 문서가 구체안), 1.13절(관심 격자), 20장(게임 프레임워크).
- 암호: [보안 채널](../SecureChannel.ko.md) 3–5절(Noise NK와 datagram 봉인은 구현됨, 4절이 3장의 요구사항).
- 빌드: [전용 서버](../BuildTargets/03-Design/03.07-DedicatedServer.ko.md) 3.7절, BS7.
- 게임 프레임워크: [엔진 런타임](../EngineRuntime/README.ko.md) 18장(`NetMode`), 19장(GameDirector), 20장(Controller·Pawn), 35장(캐릭터 이동, CR28).
- 스크립트: [Sparks 14장](../SparksLanguage/14-Network.ko.md)(`@net`·`@rpc`), 6장(`@deterministic`과 부수 효과 장부).
- 월드: [월드 스트리밍](../WorldStreaming/04-Runtime.ko.md) 4.9절(서버 방식), [레벨 패키지](../LevelPackage/README.ko.md).
- 진단 기반: [Trace](../TraceSystem.ko.md) 6장(카운터·구간), [로깅](../LoggingSystem.ko.md), [CVar](../CVarSystem/01-Overview.ko.md).
- 리플렉션: [변경 통지](../ChangeNotification.ko.md) 3.1·3.2절(생성 setter), [함수 리플렉션](../FunctionReflection.ko.md)(지정자).

## 개정 기록

| 개정 | 날짜 | 내용 |
| --- | --- | --- |
| 1 | 2026-12-22 | 첫 스펙. 조사(UE 5.8.4 소스, FishNet 소스, 공개 자료) 결과와 사용자 지시(호환 대상 없음, 진단 도구를 설계에 포함, 서버 플랫폼 Windows·Linux, 홀펀칭·릴레이 고려)를 반영 |
| 2 | 2026-12-22 | 설계 리뷰 반영. 프로토콜: ACK 번호 부호화, 복제 순번(변경 도장을 tick에서 분리), 객체 참조의 generation과 월드 번호, `LevelBlock` 순서 보장, 생성·파괴 멱등, 보이는 필드가 바뀔 때의 재전송, 확정 막힘 풀기, 운반 자리 통일(제어 흐름 하나), pause 중 RPC, 재접속 때 복제 상태 비우기. 보안: 주소 차단 제거, 송신 잠금, ticket의 peer 서명, punch 후보 제한, 참가 전 한도. 예측: 예측 정밀도, 조종 연결에 예측 상태 전체 전송, 시계 조절. 규모: 범위 안 객체 수 목표, 평가 상한, 송신 기록 pool, delta 이력 깊이. 그 밖에 이름 문법(snake_case), UE 인용 정정, 다른 문서 개정 요청 보강, 진단 항목 추가(결정 NWD38–NWD44) |
| 3 | 2026-12-22 | Sparks 14.10절의 질문 Q1–Q11 반영(8.8절의 표). 빈도 제한을 `NetRateLimit`·`NetBurst` 둘로, RPC 문맥의 `caller`를 `Player`로(소유 플레이어 없는 자기 호출은 null)·`NetRpcTime`, RPC 객체 인자의 범위 검사, 초기 통지 순서(BeginPlay 앞, `OnReplicated`만)와 적용 종류, 보통 컨테이너 필드의 직렬화, schema 해시를 안정 ID로, 정적 토큰 표를 쿠킹 대상과 무관하게, 보정 뒤 묶음 통지, 예측 묶음의 입력 조각과 배치 번호 |
| 4 | 2026-12-22 | 매치메이킹 서버 추가(사용자 지시): 12장, 모듈 `NetMatchClient`·`NetMatchService`와 프로그램 `NetMatch`, 4장 ticket과 5.4절 승인 토큰의 내장 발급자, 가벼운 연결 설정(3.4절), 결정 NWD45–NWD52, 단계 NW18·NW19, 확인 항목 Q4·Q5 |
| 5 | 2026-12-22 | 설계 리뷰 반영과 엔진 런타임 44장 맞춤. 매치메이킹: 12장을 12·13장으로 나눔, host 인증서와 배정 증서, 결과의 원자적·멱등 반영과 확인 응답, host 상태(`Suspect`·`Lost`)와 배정 취소, 재접속 때 상태 다시 보내기와 메시지의 ID, 재개 토큰, HMAC 대기 증명·파티 증서(직전 부팅·한 번), 복구 유예, 신원 확인 전 한도, `NetMatch` 시각 기준 만료, 자리 예약(보충·재참가), matcher의 집합 상태·결핍 채우기·되돌림·끌림 한계·대기 상한·작업 단위 예산·조각 실행, 분할 순서, 가벼운 연결 설정의 내역, 세션 토큰과 `NetSessionProvider` 개정, 모듈 의존 정리, 플레이어 호스팅의 판별 ticket·가명 명단, 진단 보강, UE 대조 정정(EOS·Steam은 매치메이킹 미지원). 그 밖: 입력 조각을 자리 번호로(배치 번호 삭제), 클라이언트의 복제 클래스 instance는 권한 없음, 큰 갱신 레코드의 길과 보통 컨테이너 상한, 통지 순서 보완, 정적 토큰 표의 경로 해시, 빌드 ID 미검증·빈도 제한을 해시에서 뺌, `fromNetwork`와 `caller` 수명, 제어 흐름 메시지의 가림. Sparks 답신 반영(`Caller`의 Sparks 타입 `SessionPlayer?`, `FromNetwork`, `HasAuthority`의 판정 단위를 루트 Actor 묶음으로). 엔진 런타임 44장이 다르게 정한 여덟 가지(누적 배율의 자리, `Player`·`PlayerJoinInfo`, 월드 전환 이어받기, `WorldReady` 범위와 초기 집합, BeginPlay 한 frame 뒤, 이동 스텝 연결, `NetHost` 소유, 비활성 PlayerState). 결정 NWD53–NWD59 |
| 6 | 2026-12-22 | NW1 구현에서 정한 것: 소켓 API(받는 칸과 보내는 datagram의 형을 나눔, 통계 블록을 호출마다 받음, 처리한 개수, `Wake`·`TryRebind`), 네트워크 모듈의 할당기, `NetStat` 등록과 `NetStatPublisher`, 소켓 통계 세 개 추가, 조건 시뮬레이터의 손실·흔들림·순서 규칙과 난수 stream |
| 7 | 2026-12-22 | NW2를 구현하기 전에 정한 것: ACK를 부르는 패킷의 구분, ACK frame 배치, 손실 시한의 여유, 난수 0인 `Ping`, 끝점과 연결 상태, Reject 처리, 쿠키 계산, `NetConnectionClient`, 수신 lane을 NW9로 나눔, `NetDiagnostics`와 `net-report`의 NW2 범위 |
| 8 | 2026-12-22 | NW2 구현을 반영: 종류 6 이상은 모두 길이를 실음, prefix 한도와 handshake CVar, 정원 초과는 봉인한 `Close`, 수신 한도는 받아들인 연결에만, 진단 목록은 소유자가 두는 객체, 연결 지정 글, 캡처 ring·dump·연속 캡처의 한도, NW3·NW14로 미룬 것의 자리. 리뷰 반영: 키 합의만 세는 handshake 예산(위조로 막히지 않게), 손실 시한이 상대의 tick을 따름, 배포 클라이언트에서 캡처를 뺌 |
| 9 | 2026-12-22 | NW3을 구현하기 전에 정한 것: 연결이 `Message`를 직접 처리, `Message` 배치와 1,024 byte 고정 조각, 512 KiB 크기 창과 위반 조건, 빚을 허용하는 예산, 손실률을 믿는 최소 표본, 경로 후보의 조건과 `Ping` 횟수, `net.sim.rebind`·`fail_path`, overlay 1의 범위. 8.6절을 Sparks SD89에 맞춤(타깃 종류로 본문 제거, `StrippedCode`). 구현 리뷰 반영: 옮기기 전 패킷은 새 경로의 손실·RTT에서 뺌, 경로 확인 1 s 시한, 빚의 한도, 참가 전 수신 제한, `CloseAfterMessages` |
| 10 | 2026-12-22 | NW4를 구현하기 전에 정한 것: 엔진을 모르는 `NetSession` 모듈(NWD60), NW4를 a–d로 나눔, 접속 메시지의 종류 번호와 길이 상한, 겹친 것 제거(`JoinRequest`의 프로토콜 번호, `JoinAccepted`의 토큰 테이블 해시, `Goodbye`), `JoinTimeout`, 승인을 기다리는 연결도 정원에 셈, 서버 비밀번호의 증명 방식, 상태 질의 하나로 LAN 찾기와 개발용 키까지(NWD61) |
| 11 | 2026-12-23 | NW4b를 구현하기 전에 정한 것: 상태 응답의 칸과 상한, 질의를 다시 보내는 때, LAN 찾기가 보내는 주소(망마다 directed broadcast·multicast·이 기계)와 instance 번호로 합치기, `NetServerBrowser`, 끝점의 `NetRawDatagramHandler`, `net-query`. 리뷰 반영: link-local의 한도 단위, 휴대 기기의 LAN 찾기 제약, 이름이 푼 주소를 모두 묻기 |
| 12 | 2026-12-23 | 설정 구조체의 시간을 ms로(사용자 결정, 2.9절). 재는 값은 ns 그대로 |
| 13 | 2026-12-23 | NW4d: 전용 서버 루프와 부트를 `DedicatedServer` 모듈로(2.1·2.5절, BuildTargets 3.7절 BS7). NW4c는 엔진 런타임의 World 변경을 기다려 NW4d를 먼저 한다 |
| 14 | 2026-12-23 | NW4c2·c3을 구현하기 전에 정한 것(5.11절): `NetInstanceSubsystem`·`NetHost`·`NetPlayer`의 몫, 서버가 듣기 시작하고 끝내는 때, 나간 접속자의 정리 시점, 클라이언트 상태와 월드 열기, 끝난 뒤 돌아가는 곳, 확인하지 않는 승인과 모르는 키의 허용 설정, 명령과 CVar |
| 15 | 2026-12-23 | NW4c 구현: `--connect=` 대신 설정 `net.connect`(실행 파일마다 인자를 읽지 않게), `DedicatedServer`가 `NetGame`을 링크해 `net.tick.*`를 채움, 세션 World를 열지 못했을 때 바로 `Standalone`으로 돌아가기, 한 frame 안에 끝난 접속도 알리기, 로그인 hook의 추방은 `Kicked` |
| 16 | 2026-12-23 | `Text` 필드는 푼 글자 대신 이력째 보냄(6.3절, Localization LZ7). 네트워크에서 온 키는 "빠진 키" 기록에 남기지 않음 |
| 17 | 2026-12-23 | 용량 산정표(11.7절, 사용자 요구): 서비스 때 서버 대수·회선·메모리를 산출할 근거를 NW9·NW12·NW14·NW17·NW18에서 잼. 숫자마다 측정 번호와 원본 기록, 식의 검증, 권장 구성의 실제 확인. `NetBot --sweep`·`--plan`, 운영 지표에 프로세스 CPU·머리를 더한 byte |
| 18 | 2026-12-23 | 애니메이션 동기화(9.15절, NWD62): 재생 기록을 상태로 복제하는 `NetAnimation`, 예측 재생, root motion, 서버의 판정 시점, 단계 NW12·NW20 |
| 19 | 2026-12-23 | NW5를 구현하기 전에 정한 것(6.16절): 네 단계 NW5a–d, 지정자는 데이터로만 싣고 `NetReplication`이 schema를 만드는 의존 방향, 해시의 정규 표현, 지정자 규칙, hot 레코드 bit와 dirty sink, 받은 `Text` 읽기 |
| 20 | 2026-12-23 | UE montage 대응 이름이 `AnimationComposition`으로 바뀜. 9.15절: 상한은 활성 재생 4개, 바꾼 섹션 연결을 모두 싣는 `sectionLinks`, root motion은 늘 한 tick 단위로 뽑음 |
| 21 | 2026-12-23 | 9.15절 재생 기록: `stopTick` 대신 마지막 섞기 `blend`(종류·시작 tick·가중·시간·곡선), root motion 재생은 하나만 활성 |
| 22 | 2026-12-23 | 지정하지 않은 벡터는 줄이지 않는다(NWD63), `NetBits`, 상한을 넘은 값은 거절, 컨테이너 필드의 최대 크기 2 KiB, 값 모양 `NetValueShape`와 컨테이너 연산, 참조의 wire 변환은 NW6 |
| 23 | 2026-12-23 | NW5b를 구현하기 전에 정한 것(6.16절): 이름 값은 따옴표로 적음, 필드 순서 `FieldNetMeta::order`, 컨테이너 연산을 함수표에 싣기, `NetTypeSchema`·`NetSchemaCache`, 메타 컴파일러 오류 RMC3500–3505, `net.schema`의 내용 |
| 24 | 2026-12-23 | NW5a 리뷰 반영(6.3·6.16절): 되돌린 값을 다시 양자화하면 같은 상태, 회전은 항상 단위, `Predicted`에서도 범위 유지, `InitializeState`, 참조 최대 48 bit, 등록이 계산하는 복제 번호 |
| 25 | 2026-12-23 | NW5c를 구현하기 전에 정한 것(6.4·6.16절): `NetDirtySink`와 hot 레코드 bit `netWatched`, 표시를 세우는 자리, `NetStateStore`(값)와 `NetStateCapture`(권한 쪽)의 나눔, 배치 객체의 순번 0, 실패한 양자화의 재시도 규칙 |
| 26 | 2026-12-23 | NW5b 리뷰 반영(6.2·6.15·6.16절): 문자열 컨테이너의 원소 상한 `NetMaxElementBytes`, 수학 타입의 `NetSplit` 거부, 값으로 받는 `OnReplicated`는 복사할 수 있는 타입만, `NetSchemaCache`가 실패한 타입의 lease도 쥠 |
| 27 | 2026-12-23 | NW5d를 구현하기 전에 정한 것(6.4·6.12·6.16절): `VerifyDirty`는 진단만, 원소 단위 컨테이너는 ObjectRuntime에 두고 기존 codec을 그대로 씀, 연산 기록 대신 원소마다 변경 순번과 묘비를 두는 키 단위 상태(NWD64), RMC3506 |
| 28 | 2026-12-23 | NW5c 리뷰 반영과 NW5d 구현(6.4·6.16절): 묘비 정리는 상한의 절반만 남김, delta는 실을 키의 수가 전체 원소 수보다 적을 때만, 쿠킹된 값은 이력이 없음, 통째 대입도 표시, 레코드를 잃은 연결이 상한을 넘는 것은 위반이 아님 |
| 29 | 2026-12-23 | NW6을 구현하기 전에 정한 것(6.17절): 여섯 단계, `NetServerReplication`·`NetClientReplication`과 `NetObjectHost`의 나눔, 송신 기록의 회차, 객체 참조의 상태는 `NetObjectId`(NWD65), 필드 문을 열 때 컨테이너는 전체, 등록 시점과 배치 객체의 순서 |
| 30 | 2026-12-23 | 9.15절을 확정된 애니메이션 컴포지션 설계(8.5절)와 맞춤: 문서 링크, `Custom` 커브를 에셋에서도 찾지 못하면 오류. 객체 안 필드의 복제 지정자가 다른 판으로는 타입을 바꿀 수 없음(6.16절) |
| 31 | 2026-12-23 | NW6a를 구현하며 정한 것(6.17·7.9·7.10절): 파괴를 레코드의 한 종류로, 생성에 부분의 수와 schema 번호, 처음부터 다시 보낼 때도 회차를 올림, 회차를 다 쓰면 기다림, 파괴 확인 전의 재진입, 빈 자리를 다시 쓰는 순서, 받는 쪽의 만들기·쓰기·끝내기 순서 |
| 32 | 2026-12-23 | NW6a 리뷰 반영(3.5·6.17·10.3절): `OnFrame`의 결과 셋(`Retry`는 위반이 아님), 너무 큰 레코드의 판정 기준 `NetGuaranteedContentBytes`, 항목 한도와 장부 한도를 구별, 파괴·필수·나머지마다 따로 이어 싣기, 받는 쪽의 index 상한과 폭 고정, 만들 메모리가 없는 객체의 재시도, 받지 않는 값은 버림. 레벨 배치 객체의 목록은 쿠킹하지 않고 양쪽이 만들며, 셀 통지는 `World::AddLevelListener`를 씀(6.1·6.17·11.5절) |
| 33 | 2026-12-24 | NW6b를 구현하며 정한 것(3.5·3.7·6.6·6.7·6.10·6.17·7.9·10.11절): 큰 레코드의 메시지 형식과 연결마다의 상한, `OnMessage`의 결과 셋, 역할과 구성을 확정될 때까지 갱신에 실음(NWD66), 메시지가 처리될 때까지 그 객체의 다른 레코드는 없음(NWD67), 파괴 사유 `Detached`, 연결의 상태마다 복제를 끝내는 길, 필드 문이 열리는 순번, `checksum`의 규칙. 6장의 구현 규칙을 파일로 나눔 |
| 34 | 2026-12-24 | NW6c를 구현하기 전에 정한 것(3.5·5.2·6.9·6.17·7.9·7.11·11.5절): 정적 토큰 표를 두지 않음(NWD68), 정의는 처음 쓰는 자리에(NWD69), 객체 참조의 상태에 부분 번호, 사용 기록 `NetReferenceIndex`, 대상의 복제가 끝나면 참조는 null, 토큰의 wire 형식과 위반 |
| 35 | 2026-12-24 | 강한 참조와 Registry 컨테이너를 구현하기 전에 정한 것(6.17절): 소유 객체를 함께 받는 쓰기 연산(`RuntimeReferenceOwner`, `assignReference`, `replaceOwned`), 실패했을 때 남는 것, 기대 타입이 맞지 않는 대상은 null, 에셋은 `SoftObjectRef` |
| 36 | 2026-12-24 | NW6c를 구현하고 리뷰하며 정한 것(6.17절): 받은 새 이름의 상한과 `CapacityExceeded`는 연결을 닫음, 거절된 필드에서 없어진 대상만 null, 에셋·클래스 참조는 정의 크기로 셈, 이름 정렬의 비용, `checksum` 꼬리의 회차, NW9에서 잴 것 둘 |
| 37 | 2026-12-24 | NW6b·NW6c 구현 리뷰 반영(3.1·3.5·3.6·3.7·5.5·6.17·10.3·10.11절): 큰 레코드는 대기열의 절반까지만 쓰고 자리가 날 때까지 기다림, 받는 메시지의 상한은 설정과 무관, 복제는 World마다 하나이고 앞선 패킷의 결말은 버림, 회수된 객체와 그 Registry 자리의 재사용, 끝내는 중인 객체의 필드 그룹 변경, 다 쓰지 못한 객체의 `Detached`, 고정된 객체의 쓰기 미룸, 받은 클래스의 검사, 불일치 목록이 찼을 때. 수렴 시험에 연결 재시작, 할당 실패, 자리 부족, 회수, 고정을 더함 |
| 38 | 2026-12-24 | 재리뷰와 강화한 수렴 시험의 반영(3.7·6.17·10·11장): 떼어 내기를 기다리는 자리의 파괴 레코드 무시(번호가 다시 쓰이면 남길 객체를 없애던 결함), 잃은 객체를 정리하는 때, 폐기된 클래스 허용, 거절된 클래스 키는 원소만 뺌, 재진입은 Fatal, `NetObjectHost`의 고정된 객체 규칙, 계속 밀리는 객체의 경고, 거절 로그의 상한, `net.repl.detached_unfinished`·`destroy_ignored`, 한 번도 담지 못한 부분은 끝낼 때 보내지 않음, 기다릴 수 없게 된 떼어 내기는 한 번 더 써 봄, 권한 쪽 재진입도 Fatal, 떼어 낸 객체의 번호는 다시 쓰일 때까지 받는 쪽에서 풀림(남는 참조가 패킷 시점에 달리던 결함). 수렴 시험이 놓은 객체의 마지막 값을 견줌 |
| 39 | 2026-12-24 | NW6d의 World 연결 규칙(06c 6.18–6.27절), NWD70–NWD72, 관련 절 정정 |
| 40 | 2026-12-24 | NW6d1을 구현하며 정한 것(6.19–6.21절): 적용·통지 순서, 첫 값 되돌리기, 원소별 변경, 실패 상태 |
| 41 | 2026-12-24 | NW6d1 리뷰 반영(6.19절): 되돌리지 못한 값의 통지 보류, 시작 실패 격리, 복사할 수 없는 이전 값, 다른 이름 표의 키 |
| 42 | 2026-12-25 | NW6d2의 계약(6.22절, 엔진 런타임 44.13절): Actor 관찰자, 복제 필드, ERD203–ERD205 |
| 43 | 2026-12-25 | NW6d3 서버의 계약(6.23절): Actor의 복제 함수, 빈 자리, 등록 실패, 소유 연결, World 끝. 엔진 런타임 44.13절의 새 알림, ERD206 |
| 44 | 2026-12-25 | NW6d3a·b 리뷰 반영과 NW6d3c 결정(6.22–6.24절, 엔진 런타임 44.13절): 실행 중에 거르기를 바꾸는 `SetFilter`, 알림을 받는 규칙, 버린 객체의 `SubobjectRemoved`, 재생성이 정리 hook 뒤의 복제 상태를 옮김, 다시 할 등록은 목록 없이 훑기 하나, 소유 트리, component는 `enabled` 밖의 복제 필드가 있을 때만 부분, World가 끝나면 복제를 바로 없앰 |
| 45 | 2026-12-25 | NW6d4 클라이언트의 세부(6.24절, 엔진 런타임 44.14절·ERD213·ERD208): 콘텐츠가 다르면 `ContentMismatch`, 시작 실패와 게임이 없앤 것의 구분, 받은 Actor의 수명, 이쪽에서 없애거나 만든 것의 경고, 필드 쓰기 경고는 NW6d6 |
| 46 | 2026-12-25 | NW6d5를 구현하기 전에 정한 것(새 6d장, NWD73–NWD76): 위치·부모·순간이동 횟수를 나눌 수 없는 필드 하나로, 부모를 받는 쪽이 기다림, 필드 통지보다 먼저 옮김, 위치를 받는 루트는 서버만 옮김, 붙은 Actor는 부모가 보이는 연결에만. 엔진 런타임 44.15절·ERD210·ERD211. NW6d4 재리뷰 반영: 할 일을 마친 component도 서버의 것이면 남김(6.24절) |
| 47 | 2026-12-25 | 개정 46의 규칙을 리뷰하고 다시 썼다(6d장, NWD74·NWD76–NWD79). 크기도 배치와 한 필드로, 붙을 대상의 종류를 함께 보냄, `NetTransform`은 언제나 있는 기본 부분, `replicateTransform`을 끄면 처음 자리만, 이동 통지가 아니라 값을 쓰는 자리에서 표시, 부모를 받지 않는 연결이 있으면 월드 값으로, 끝내기와 옮기기를 부모부터 되풀이, 5 s 진단이 256번 세기를 대신함, 서버만 옮기는 루트를 직접 옮기던 엔진 코드(root motion, controller 회전, 용접). 새로 정함: 루트가 아닌 복제 component의 배치(6.35절, NW6d5d) |
| 48 | 2026-12-25 | 개정 47의 규칙을 다시 리뷰하고 고쳤다(6d장, NWD74–NWD76). 따르는지를 배치와 한 필드로 하고 바꿀 때 처음부터 다시 보냄, 옮기는 문마다 막기, 막힌 조상에 대한 두 바퀴, 기다리는 것은 대기열에 남김, 고리에서 누구도 떼지 않음, 용접은 설정값으로 판단하고 용접 여부를 보냄, 끝낼 때 월드 자리를 함께 보냄, 배치는 소유를 맞춘 뒤에 만듦, 먼 이동은 순간이동으로 침 |
| 49 | 2026-12-25 | 개정 48의 바뀐 규칙을 다시 리뷰하고 고쳤다(6d장). 따르기를 끄는 mask는 새 배치를 담은 다음에 바꿈, 판정의 차례를 정하고 고리는 지나치지 않음, 막힌 조상을 위에서부터 한꺼번에 지나침, 받은 용접을 기억해 늦은 body에도 합침, 기다리는 동안에도 서버가 옮기는 것으로 바꿈, 없앤 객체의 표시를 지움, 순간이동 판정에 받은 자리로 어림한 속도를 넣음 |
| 50 | 2026-12-26 | NW6d5a 리뷰와 NW6d5b를 구현하며 정한 것(6d장, 엔진 런타임 44.15절): 받는 연결은 부분집합이면 됨, `UseFinalPlace`와 위에서부터 억지로 놓기, 배치를 다 쓰지 못한 객체에는 묻지 않음, 없는 부모의 번호는 참조 기록에서 찾음, 고리에 막힌 것은 고리부터 품, 같은 값을 받아도 옮길 표시를 세움, 기다린 시간은 이쪽 사정과 부모를 따로 셈, `net.repl.waiting_parent`, 어림한 속도는 서버 tick으로, 놓인 이동 component와 용접의 세부 |
| 51 | 2026-12-26 | NW6d5b 받는 쪽 리뷰(6.32절): 포기한 객체에 다시 표시하지 않아 억지로 놓기가 반드시 끝남, `Ready`는 언제나 다시 묻고 끝낸 직후에도 물은 뒤에 옮김, 놓을 것 사이에 끝나지 않은 객체가 있으면 아래의 것은 다음에 놓음, 없앤 객체를 가리키던 필드를 고쳐 쓴 뒤에 놓음, 끝낸 것끼리의 고리가 생기는 까닭 |
| 52 | 2026-12-26 | NW6d5c를 구현하며 정한 것(6d장): 유한하지 않은 자리에서 붙은 곳도 바뀌면 중립값, 자기 Actor에 붙은 루트와 보낼 수 없는 socket 이름은 월드 값으로, 이쪽 게임이 없앤 부분도 부모의 루트로, 어림한 속도의 기록을 비우는 때와 100 ms 상한, 고리에서 떼는 것의 범위, 새 부모를 기다리기 직전의 한계 |
| 53 | 2026-12-26 | NW6d5d를 구현하기 전에 정한 것(6.35절을 다시 씀, NWD79 바꿈): component의 배치는 `SceneComponent`의 필드와 `NetBundle`이 아니라 `NetComponentTransform` 객체로. 표지 `Component::SetReplicated`와 `SceneComponent::SetReplicateTransform`, component 추적, 가리킬 수 없는 부모는 루트 기준으로, `PlaceParts`는 루트의 되풀이와 따로, 단계를 d1–d3으로 나눔 |
| 54 | 2026-12-26 | NW6d5c 구현 리뷰와 6.35절 설계 리뷰 반영(6d장). 붙은 component를 직접 가리키는 것이 먼저, 서로의 component에 붙은 Actor는 하나를 월드 값으로, 보낼 수 없는 socket 이름을 거름, 부모의 루트가 바뀌면 붙은 것도 다시 정함. 6.35절: 상태 객체가 `enabled`도 실음, 필드 없는 타입은 표에 넣지 않고 구성에 `TypeId`를 실음, 가리킬 수 없는 부모는 가까운 조상 기준으로, 새 component의 기다림과 놓기, 서버만 옮기는 까닭 둘 |
| 55 | 2026-12-26 | NW6d5c 시험 리뷰 반영(6d장). 용접된 것의 속도는 부모에서 읽고 따로 보내지 않음, 이쪽 게임이 없앤 부분의 판정, `keepWhenOutOfScope`를 `filter`보다 먼저 쓰기, 이쪽만 루트를 바꿨을 때와 받는 쪽을 닫을 때의 한계. 물리 World를 켠 끝에서 끝까지의 시험을 더함 |
| 56 | 2026-12-26 | NW6d5d1을 구현하며 정한 것(6.35절, 엔진 런타임 44.13–44.15절): 배치를 서버에서 받는 mesh의 ragdoll은 돌되 component를 옮기지 않음, 표지 알림이 오는 때, component의 속도는 적지 않음, component 재생성이 이어받는 것 |
| 57 | 2026-12-26 | NW6d5d2를 구현하며 정한 것(6.35절, 7.9절): 옮길 표시를 부분마다 두고 host가 다 한 것을 돌려줌, `PlaceParts`·`PartPlacementOf`·`HoldParts`, 부분은 바퀴마다 먼저, 필드 없는 타입은 물려받은 타입의 schema와 `typeId`로, 억지로 놓을 때의 차례 |
| 58 | 2026-12-26 | NW6d5d2 리뷰 반영(6.35·6.36절): `blockerPart`의 뜻, 자기를 기다리는 새 객체, `placeFirst`의 예외, 억지로 없앤 뒤의 기다림 |
| 59 | 2026-12-26 | NW6d6을 구현하기 전에 정한 것(새 6e장, NWD80·NWD81): 검증 설정은 서버가 정해 접속 때 알림, 불일치의 재요청 메시지, `net.top`의 구간과 객체·필드별 계산, 두 쪽을 diff하는 `net.dump_state`, 클라이언트 쓰기 경고는 변경 표시로 |
| 60 | 2026-12-26 | NW6d5d 리뷰 반영(6.32·6.35절): 새 것은 위의 부분이 옮겨지기를 기다림, 얽힌 고리는 하나씩 먼저 시작, 보임은 끝낸 뒤 한 번 더 씀, 덜 받은 부분은 떼어 낼 때 기다리지 않음, 서로 미루는 것은 하나를 먼저 놓음 |
| 61 | 2026-12-26 | NW6d6b를 구현하며 정한 출력의 확정 형식(6.41–6.44절): 값의 글, `net.object`의 표시와 대상 쓰는 법, `net.top`은 켠 다음 구간부터, `net.dump_state`의 머리 세 줄과 클라이언트에만 있을 수 있는 줄 |
| 62 | 2026-12-26 | NW6d6c 구현에서 정한 것: 로그와 콘솔의 이름은 도구 이름(6.41절), 쓰기 경고가 Registry의 sink를 잡고 놓는 규칙(6.45절), 적용 기록의 단계 이름(6.46절), 참조 경고에서 빼는 필드와 재는 방법(6.47절), 통계 `repl.client_writes` |
| 63 | 2026-12-26 | NW6d5·d6 리뷰 반영: 서로 기다리는 것 가운데 고리 안의 것을 고르는 법(6.32절), 막힌 부분의 승객을 보내는 차례·고리 여럿을 이어서 풀기·`HasPlace`(6.35절), 전체를 받아도 다르면 다시 청하지 않음(6.39절), 보이지 않는 문자의 escape(6.41절), 묶은 수는 이름(6.42절), 보내지 못한 큰 레코드는 세지 않음(6.43절) |
| 64 | 2026-12-26 | NW6e를 구현하기 전에 정한 것(새 6f장, NWD82–NWD86, 엔진 런타임 44.16절): 배치 객체의 명단과 해시, 레벨 보고와 `LevelBlock`의 형식, 연결마다의 상태, 서버가 닫은 레벨은 다시 열지 않음, 바뀌지 않음은 객체 단위, 셀에 놓인 부모 |
| 65 | 2026-12-26 | 기다림 재리뷰 반영(6.32·6.35절): 고리에서 고를 때 객체가 아니라 (객체, 부분)을 세고 함께 놓을 객체는 통째로 따라감, 무관한 고리는 한꺼번에, 위의 막힌 부분을 모두 찾아 다 따라가 본 다음에 승객을 보냄, 한계 둘 |
| 66 | 2026-12-26 | NW6e 설계 리뷰 반영(6f장, NWD84·NWD87, 엔진 런타임 44.16절): `LevelBlockClosed`는 하나이고 기록은 둘을 다 본 뒤 지움, 서버가 다시 올린 레벨은 `LevelReload`로 회복, 클라이언트에는 저장 관리자가 없음, 값이 아닌 변화도 손댄 것, 버리는 레코드의 토큰 정의는 배움, 묶기 전의 정리와 놓은 Actor를 되돌리기, 온전하지 않은 명단, 끝난 추가 block의 자리, 레벨 인스턴스는 에셋과 Transform도 보냄 |
| 67 | 2026-12-26 | NW6e 설계 재확인 리뷰 반영(6f장, NWD88, 엔진 런타임 44.13·44.16절): block마다의 도착과 `Binding` 기록, 닫을 때 회차를 새로 엶, 떼어 낸 구성원도 끝낸 순서의 대기열에 듦, 메시지를 상태에서 만들어 냄, 손대지 않음 판정에 보임·숨김·`absolute`, 자리 번호를 10 bit로 통일, 명단의 component도 편입 때부터 받음, 저장에서 없어진 복제 Actor의 끝 |
| 68 | 2026-12-26 | NW6d4–d6의 시험을 마치며: 받는 쪽은 `Actor`를 부분으로 만들지 않음(6.24절, 엔진 런타임 44.14절). 다른 세션의 요청을 적음: 필드 밖의 예측 상태를 위한 hook(9.7절, NW11), 받은 PlayerController의 참가 통지(6b장, NW6f) |
| 69 | 2026-12-26 | NW6e1을 구현하며 정함(엔진 런타임 44.16절, 6f장): 명단을 켜는 곳, 항목에 넣을 때 읽어 두는 것, 온전함은 명단에 든 묶음의 수로 가름, key가 없는 Level에는 명단이 없음, `Placed`는 명단의 Actor에만, 놓은 Actor를 되돌릴 때 객체를 다시 쥐지 않음 |
| 70 | 2026-12-26 | NW6e2 구현에 앞서 6f장 보충: `LevelBlock`의 번호는 24 bit 고정, 추가 block에 기본 부분의 schema 목록, 등록은 남은 것부터 이음, 닫는 중인 연결이 추가 block의 자리를 쥠, 떼어 냄만 들은 연결에 가는 끝난 추가 block, `IsSettled`가 block의 도착을 봄, host의 `Bind`·`Unbind` |
| 71 | 2026-12-26 | NW6e1 리뷰 반영(6f장, 엔진 런타임 44.16절): 건너뛴 객체의 수를 적고 견줌, 복제를 끊은 뒤 없앤 Actor는 떼어 냄, 시작 앞의 알림, key 없는 레벨의 인스턴스 |
| 72 | 2026-12-26 | NW6e2 리뷰 반영(6f장): 아무것도 넣지 않은 레벨은 서버가 내릴 때 기다림으로 되돌림, 닫음 앞에 떼어 내는 중인 구성원을 한 번 더 씀, 배치를 받기 전에는 다시 맞추지 않음, 위반 둘을 더함, 시험 목록 보충 |
| 73 | 2026-12-26 | NW6e3 구현에 앞서 보충(6f장, 엔진 런타임 44.16절): 꺼진 채 놓인 Actor의 저장된 구성, 자리 번호는 명단이 있는 Level의 Actor면 배치 번호, 구성원의 `NetTransform`은 언제나 있음 |
| 74 | 2026-12-27 | 용량 측정의 때와 자리(11.7절, 새 단계 NW21, 사용자 결정): 개발 중에는 한 기계에서 재고, 봇을 다른 기계에 두는 측정과 인프라 산출서는 맨 마지막에 함. 산출서는 로컬 결과를 근거로 받지 않음 |
| 75 | 2026-12-27 | NW6e3의 손대지 않은 객체 리뷰 반영(6.55절): 번호로 가리키지 못하는 대상은 손댄 것, `Placed`는 레벨 listener보다 앞, 자리를 복제하지 않도록 저장된 component. NW6e4의 설계를 채우고 리뷰를 반영(6.58절, NWD89·NWD90): 배치 참조, 판 번호, 구성의 해시, 번호만 받는 부모 필드, 셀 사이 연결에서는 서버의 값이 이김 |
| 77 | 2026-12-27 | NW6e3의 진단 리뷰 반영(6.51·6.55·6.57절): 저장된 그대로인지를 명단과 함께 보내 이쪽만 바뀐 값을 묶는 때에 모두 찾음(5초 기다림을 없앰), 상대가 늘릴 수 있는 로그와 명단 파일의 상한, 자기 복제 필드만 있는 component도 자리를 복제하는 것으로 적음 |
| 78 | 2026-12-27 | 배치 객체 참조를 구현에 맞춤(6.58절, 엔진 런타임 44.16절): 편입을 끝낸 Level의 것만 답함, null로 보낸 필드의 다시 묻기, 이쪽에 배치 번호가 없으면 오류가 아니라 없는 것, 끝내지 못한 연결은 다음 Tick에 이음 |
| 79 | 2026-12-27 | 실행 중에 prefab으로 만든 Actor의 설계(6.59절, NWD91·NWD92): 생성 레코드의 출처, Actor마다 따로 만들기, 에셋 기다리기, 딸린 Actor, 인스턴스 안의 참조. 단계 NW6e5a–c |
| 80 | 2026-12-27 | NW6e4 리뷰 반영(6.58절, 엔진 런타임 44.16절): 연결이 채운 자리와 게임의 쓰기를 (객체, 필드)로 가림, 놓을 때 남길 연결, 늦게 올라온 다른 구성, 판 번호는 레벨에 놓인 것만. NW6e5 설계 리뷰 반영(6.59절, NWD92): 딸린 Actor의 목록은 서버가 정함, 루트마다 따로 편입, 인스턴스의 신원에 레벨 인스턴스 Guid, 고르지 않은 노드와 지운 노드의 구별, 자리마다의 상태, 원형에 없는 component의 번호 |
| 81 | 2026-12-27 | NW6e5 설계 재리뷰 반영(6.59절, NWD92 다시 씀): 딸린 Actor를 받는 쪽이 따로 만들지 않고 서버가 번호를 주어 만들기·처음 상태·붙은 곳·없애기만 보냄. 인스턴스 표·임자·딸린 목록을 없애고 Entity ID로 World에 물음. 배치 번호를 쓰는 Actor의 물음 하나, 부분의 목록을 편입에 넘김, `ActorReplication::createOnClients`, 에셋 수의 상한. 단계 NW6e5d(인스턴스 안의 참조)를 나눔 |
| 82 | 2026-12-27 | NW6e5 설계의 세 번째 리뷰 반영(6.59절): 보통의 Actor는 딸린 것에 붙은 것으로 보내지 않음, 붙은 곳을 부모의 번호까지 견줌, 붙을 곳은 component의 규칙으로 정함, 등록을 지키는 곳, 부모를 남기며 끝낼 때와 부모가 이쪽에서 없어질 때, 지운 component의 번호를 출처에 적음. 6.58절: 저장된 연결이 채운 Actor는 손댄 것이고, 없어진 대상은 경고하지 않음 |
| 83 | 2026-12-27 | NW6e5a 구현에서 정한 것(6.59절, 엔진 런타임 44장, Prefab 9장): 배치 번호는 출처를 적는 World와 서버에서 받은 Actor에만 매김, 65,535를 넘는 번호는 수에만 셈, 부분 spawn(`PrefabPartialSpawn`)은 언제나 미루고 저장 접점에 알리지 않음 |
| 84 | 2026-12-27 | NW6e5a 리뷰 반영(6.59절): override가 지운 루트의 번호도 출처에 실음(`hasRemovedRoots`), 루트 component를 뺄 수 있음, 출처를 적기 전에 만든 prefab Actor는 장부 칸으로 가려 거절, 레벨 인스턴스인 Level의 `ownEntityId`는 `InvalidArgument` |
| 85 | 2026-12-27 | NW6e5b 구현과 리뷰 반영(6.59절): 자식의 5 s에 에셋을 읽은 시간을 넣지 않음, 출처 없는 `NotReady`는 오류, `NotFound`의 뜻과 진단, 딸린 것에 더한 부분은 위반, 레벨에 놓인 객체는 출처를 갖지 않음, 위반 뒤 비울 때도 끝내지 못한 것을 알림, 기다리는 동안 번호가 다시 쓰인 참조의 한계 |
| 86 | 2026-12-27 | NW6e5c를 둘로 나눔(6.59절): c1은 스스로 복제하는 것, c2는 딸린 것. 등록하지 않는 것에 에셋에서 읽지 않은 원형과 override가 다른 prefab을 더한 인스턴스를 더함, 같은 Entity ID를 기다리는 까닭을 진단에 적음 |
| 87 | 2026-12-27 | NW6e5c2를 구현하기 전에 정한 것(6.59절): 등록될 길이 없는 복제 Actor는 켜지 않은 것으로 침, 번호가 모자라거나 등록할 수 없는 딸린 것의 처리, 부모를 남기며 끝낼 때 후보까지 아래부터 끝냄, 받는 연결은 등록할 때 먼저 맞추고 새로 표시된 것이 없을 때까지 돎, 딸린 것에는 조종 연결이 없음, 받는 쪽은 붙은 곳을 이쪽 객체로 기억함. 코드 리뷰 반영: 배치는 받는 연결을 맞춘 것만 씀, 붙었는지는 루트로 가림, 같은 프레임에 붙이고 끝내기, 게임이 쓰는 그룹 API(`NetHost::SetActorGroup`·`RemoveGroup`), 기다리던 부모의 거절, 늦게 생기는 루트. 시험이 드러낸 것: 그룹은 등록이 아니라 Actor에 딸림(딸린 것에도 정할 수 있음), 클라이언트에 없는 것에 붙이고 떼면 자리를 다시 보냄, 복제하는 것이 위에 없으면 맨 위의 딸린 것을 따름, 없애기로 한 루트는 없는 것으로 봄. 세 번째 리뷰 반영: 부모가 바뀐 component의 아래를 언제나 표시, 맨 위의 딸린 것부터 등록, 번호가 없을 때 켠 딸린 것은 기다림, 거절된 레벨의 끈 채 놓인 것도 표시 |
| 88 | 2026-12-27 | NW6e5d를 구현하기 전에 정한 것(6.59절): 끊긴 자리를 돌려주지 않고 편입에 넘김, 그래프 복원의 `droppedReference`, 서버가 지운 것은 연결하지 않음, 채우는 때와 지우는 때, Map·Set과 강한 참조는 null로 두고 한 번 경고, 빈 `Required`는 비운 자리의 경로와 견줌 |
| 89 | 2026-12-27 | NW6e5d의 리뷰를 반영(6.59절): 놓은 Actor의 서버 값은 뒤에 온 대상이 덮지 않음, 옛 Actor가 Entity ID를 쥐고 있으면 연결이 새 Actor를 찾음(`ActorAdoptOptions::standsFor`), 깨어나는 동안 채운 것도 알림, 루트 사이의 이벤트 바인딩은 되살리지 않고 알림, 경고에 세지 않는 필드의 기준 |
| 90 | 2026-12-27 | 재생 기록에 `autoBlendOut`을 더함(9.15절): 끝의 자세로 머무는 재생의 위치·가중·끝나는 때와 늦은 접속 |
| 91 | 2026-12-27 | NW6f의 스펙(새 6g장)과 설계 리뷰 반영: 프레임워크 클래스의 필드와 기본값, 잇기와 알리기, 클라이언트의 시작과 시작 자리, 서버의 초기 집합, schema와 콘텐츠 해시, 불일치 진단, 결정 NWD93–NWD97 |
| 92 | 2026-12-27 | NW6f 스펙의 두 번째 리뷰 반영: PlayerController가 둘일 때 고르는 번호, 서버와 같은 알리기 순서(새 hook 없음), 초기 집합에서 빠지는 길의 표, 로딩이 끝났는지 묻는 `World::IsLoadSettled`, 저장의 기준을 덮는 기본값 지문, 에셋마다의 `contentHash`, 결정 NWD98·NWD99 |
| 93 | 2026-12-27 | NW6f1을 구현하며 정한 것(6.63·6.65절): 재생성 때 옮기는 값, 이름과 계정 ID의 상한, 작은 번호의 PlayerController로 돌아가지 않음, 놓기가 정하는 `ControllerState`, 같은 Pawn을 다시 조종할 때의 hook |
| 94 | 2026-12-28 | NW6f1 코드 리뷰 반영(6.63·6.65절): 같은 번호로 다시 온 PlayerController, 옛 PlayerController에서 `Player`를 떼기, 알리는 중에 없어진 Pawn과 PlayerController, 쓰던 GameState가 없어졌을 때 고르는 것, `directorType`의 클래스 조건, `net.player` |
| 95 | 2026-12-28 | NW6f2를 구현하며 정한 것(6.63·6.66·6.67절, 5장): 다시 이을 때 새 PlayerController의 컴포넌트가 받는 `OnReceivedPlayer`, 클라이언트의 `LogoutPlayer`는 `PermissionDenied`, `World::AddLoadQuery`, `streamingOrigin`을 정하는 때와 `SetStreamingOrigin`, `ready`에 World의 시작을 더함, `PlayerStart`의 형식, `StartTimeout`과 `Started` |
| 96 | 2026-12-28 | NW6f2 리뷰 반영(6.66절): `OnPlayerJoined`는 World에서 Subsystem마다 한 번이고 끊긴 알림은 다음 PlayerController로 잇는다, 시작한 뒤 PlayerController가 없어진 것을 알린다, 셀은 `PlayerStart` 전에만 까닭으로 적는다 |
| 97 | 2026-12-28 | NW6f3을 구현하며 정한 것(6.68절, 5·10장): 보낸 번호의 도착은 기다리지 않고 센다, 레벨이 정해졌는지 보는 `IsRegisteringLevelOf`, PlayerController는 기다리는 동안 수신마다 본다, `PlayerStart`를 보내지 못할 때, `OnPlayerStarted`를 부르는 때와 `NotifyPlayerStarted`, 통계의 뜻 |
| 98 | 2026-12-28 | NW6f4를 셋(schema 해시, 콘텐츠 해시, 불일치 진단)으로 나누고 첫째를 구현하며 정한 것(6.69절): `NetSchemaDigest`, 서버는 World를 열 때마다 `SetSchemaHash`, 클라이언트는 `TryConnect`에서 구하고 World를 열 때 다시 견줌, `NetHostDesc::schemaHash`를 없앰, 복제 필드의 처음 값(`Transient` 포함)을 해시에 더함, `EditorOnly` 클래스를 표에서 뺌, schema 해시가 덮지 않는 것. 콘텐츠 해시에 레벨과 prefab의 기본값 지문 표를 더함 |
| 99 | 2026-12-28 | NW6f4의 첫째 리뷰 반영과 둘째(콘텐츠 해시)를 구현하며 정한 것(6.69·6.70절, 5.2·5.11절): 해시는 신원 확인이 끝났을 때 다시 견줌, 거절한 hook이 준 값도 해시에 듦, World를 열지 못한 서버는 계속 들음. `HasContentHash`와 `InvalidContentHash`로 빠뜨린 해시를 쿠킹·게시·읽기에서 드러냄, 레벨과 prefab의 해시가 보는 칸과 보지 않는 칸, `cookedRevision` 때문에 생기는 거짓 불일치, 실행 중에 값을 읽는 길, `net.dev.skip_content_check`의 뜻과 경고 |
