# 5. 결정·단계

## 5.1 결정

권장안으로 정했다(사용자 규칙 — 스펙 결정은 권장안으로 확정하고 보고한다).

| ID | 결정 | 버린 대안과 까닭 |
| --- | --- | --- |
| WSD1 | 이름은 월드 스트리밍·셀·월드 층이다. UE 이름은 대응표에만 둔다 | World Partition·data layer 그대로 — Rocks 이름 규칙 |
| WSD2 | 켜는 자리는 맵의 `WorldSettings::streaming.enabled`다(2.1절) | 별도 레벨 형식 — 켜고 끌 때 에셋이 바뀐다. UE도 맵 설정이다 |
| WSD3 | 쿠킹 결과는 패키지 하나다. 셀 본문은 bulk로, 셀 의존은 Soft 목록으로 담는다(3.6절) | 셀마다 생성 패키지(UE) — Rocks 쿠킹은 에셋 하나에 패키지 하나다. 생성 패키지를 넣으려면 매니페스트·서명·증분 키·너겟이 모두 바뀐다. 얻는 것(셀만 상주)은 bulk 범위 읽기로 이미 된다. 잃는 것: 셀 하나만 바뀌어도 레벨 패키지를 다시 쓴다 |
| WSD4 | 격자는 느슨한 계층 격자이고 기본값은 UE와 같다(셀 12800 cm, 로드 범위 25600 cm, 2D) | EIP 10.2절 초기값 25,600 cm 셀 — 근거 측정이 없다. 애매하면 UE를 따른다 |
| WSD5 | hysteresis와 최소 머무는 시간을 두지 않는다 | EIP 10.2절의 진동 방지 — UE에 없고, 소스 양자화(400 cm)와 로드 범위보다 작은 셀이 실제 진동을 줄인다. WS5 측정(경계 왕복)에서 문제가 보이면 새 결정으로 연다 |
| WSD6 | Activated → Loaded는 내리고 다시 준비한다(4.4.3절) | 편입 되돌리기 — 수명 계약(EndPlay 뒤 재사용 없음)을 깬다 |
| WSD7 | bounds와 참조는 편집기 저장 때 기술자 표로 적는다(2.5절) | 쿠킹이 계산 — 쿠킹에는 등록된 Component가 없어 bounds가 틀린다 |
| WSD8 | 소스 데이터 형과 제공자 목록은 World에 둔다(4.2절) | `WorldStreaming` 모듈 — Gameplay와 컴포넌트가 이 모듈에 의존하게 된다 |
| WSD9 | 정책은 `StreamingCellSource` 창으로만 셀을 읽는다(4.1.1절) | `LevelLoader` 직접 사용 — Tryout 길이 갈라지고, 시험이 실제 IO 완료 시점에 기댄다 |
| WSD10 | 판정·요청·편입을 모두 `EngineStage::LevelStreaming` 자리에서 한다(4.3.2절) | World Tick 안 판정(UE) — 자리가 하나 더 필요하고 얻는 것이 없다 |
| WSD11 | 로드 시간 분할의 단위는 셀이고, 셀 하나는 준비와 편입 두 조각이다(4.6절). LP-D12를 이것으로 닫는다 | 편입 안 분할(UE `AddToWorld`) — 편입은 전부 아니면 전무 계약이다. 측정으로 필요가 보이면 연다 |
| WSD12 | Engine에 명시 동기 구간을 두고 맵 열기와 막고 기다리기의 **기다리는 부분만** 감싼다. `IsInFrame()`은 바꾸지 않는다(4.7.2절) | 프레임 안 `LoadBlocking` 금지 풀기 — 게임 코드의 숨은 동기 로드를 막는 규칙이 사라진다. 구간 동안 `IsInFrame()` 거짓 — 편입 hook의 `OpenWorld`가 편입 중인 World를 닫는다 |
| WSD13 | 층 여럿인 셀은 기본 `Or`다. `And`는 맵 설정으로 고른다 | UE와 같다(UE는 프로젝트 설정 — Rocks는 맵이 층 목록을 가지므로 맵에 둔다) |
| WSD14 | 실패한 셀은 다시 원해질 때만 다시 시도한다(4.6절) | 매 프레임 재시도 — 손상된 셀이 로그와 IO를 계속 쓴다 |
| WSD15 | 서버는 거리 스트리밍을 하지 않는다(4.9절) | 서버 스트리밍 — UE도 기본 끔이고 네트워크 단계가 먼저다 |
| WSD16 | Tryout도 셀을 스트리밍한다(4.12절) | 모두 편입 — 편집기에서 본 동작이 쿠킹 게임과 갈라진다. UE PIE도 스트리밍한다 |
| WSD17 | 레벨 인스턴스 기본 동작은 `Embedded`다(3.8절) | `Standalone` 기본 — UE 기본은 Partitioned다. 바깥이 스트리밍 레벨이 아니면 두 값의 동작이 같아 기존 레벨에 영향이 없다 |
| WSD18 | 기술자 표는 스트리밍을 켜지 않은 레벨에도 적는다(2.5절) | 켠 레벨만 — 보통 레벨을 셀에 구울 수 없다. 표가 없으면 `Standalone`으로 바꾸기 — 같은 설정이 저장 시점에 따라 다르게 동작한다 |
| WSD19 | 소스 교차와 정렬은 셀 내용 bounds로 한다(3.3절) | 셀 칸과의 교집합 — UE의 옛 자료 호환용 방식이다 |
| WSD20 | 구운 레벨 인스턴스의 Entity ID는 쿠킹이 유도한 값으로 바꾸고, prefab 배치는 레벨 인스턴스 Guid를 함께 적어 펼칠 때 유도한다(3.8절 8·9) | 셀 `Level`에 인스턴스 Guid 두기 — 셀 하나에 여러 인스턴스와 바깥 Actor가 섞인다. 배치 instanceGuid 바꾸기 — 펼친 값이 `Standalone`과 달라진다 |
| WSD21 | 저장은 아직 읽지 않은 메시의 bounds를 에셋에서 읽는다(2.5.1절) | 로드를 기다림 — 프레임을 돌려야 하고 로더 없는 World에서 되지 않는다. 저장 거부 — 자동 저장이 막힌다. 경고만 — 셀이 틀린 채 남는다. 에셋 색인 태그에 bounds를 적기 — 모든 메시를 다시 저장해야 하고, 열어서 고치는 중인 메시의 크기와 다르다 |
| WSD22 | 플레이어 소스를 대신하는 것은 제공자가 스스로 답한다(2.6.2절) | World에 켜고 끄는 값 — 켠 쪽이 맵을 옮길 때마다 다시 켜고 빠짐없이 꺼야 한다. PlayerController마다 `streamingSourceEnabled`를 끄기 — 게임이 정한 값을 덮어쓰고, 뒤에 들어온 플레이어를 놓친다 |

## 5.2 빼는 것

| 항목 | 까닭 | 자리 |
| --- | --- | --- |
| HLOD 생성·표시 | 메시 합치기·대리 머티리얼이 먼저다 | CR36·CM19 |
| Actor당 파일 저장(one actor per file) | 레벨 패키지 형식의 변경이고 런타임과 독립이다 | EIP 10.2절 P2 |
| 편집기 부분 로드·셀 미리보기·층 창 | Strata 화면 작업이다. 데이터와 계산 함수는 WS1·WS2가 준다 | Strata |
| External data layer·content bundle | 플러그인 콘텐츠 단위가 없다 | — |
| 서버 스트리밍·층 복제·클라이언트별 셀 목록 | 게임 네트워킹이 복제와 함께 만든다 | [게임 네트워킹](../GameNetworking/07-InterestPriority.ko.md) 7.4절, NW6 |
| 월드 원점 이동 | 물리 10장과 렌더 문서가 정한다 | PH11b |
| 셀 의존 최대 크기 검사(EIP 10.2절) | 묶음 크기는 쿠킹 보고(셀별 Actor 수·byte)로 먼저 본다 | WS3 보고 |

## 5.3 단계

각 단계는 구현 → 단계 끝 리뷰(서브에이전트 하나) → 반영 순이다. 빌드는 push 직전에 묶어서 한 번 한다.

| 단계 | 내용 | 선행 |
| --- | --- | --- |
| WS1 | 데이터: `WorldStreamingSettings`·`StreamingGrid`·`WorldLayerAsset`·`WorldLayerEntry`·열거형, Actor 칸 셋과 `CanBeSpatiallyLoaded`, `StreamingActorDescriptor` 표와 저장 때 계산, 저장 검사, 클래스별 공간 로드 기본값, `LevelAsset::streaming` 칸과 스트리밍 레벨을 주 아닌 Level로 요청하면 `Unsupported` | 없음 |
| WS2 | `WorldStreamingEditor` 모듈: 묶음·어긋남 고침·격자 배치·층 조합 셀(순수 함수) | WS1 |
| WS3 | 쿠킹 출력: `StreamingCellRecord`, `Level` 나누기 World API, 셀 본문·의존·행 나누기, 셀 본문 검증, 진단, 쿠킹 보고. 런타임(WS5)이 오기 전에는 `LevelLoader`가 셀 있는 레벨을 `Unsupported`로 거절한다(셀 Actor가 조용히 빠지지 않게) | WS2 |
| WS4 | 기반: `EngineBlockingSection`과 실행 중 맵 이동 고침, `RequestPreparedLevel`·`FinishRequest`·셀 요청, 우선순위 바꾸기 API, 준비 시간 한도, `LevelStreamingDriver`, `LevelAdoptOptions::streamingCell` | WS3 |
| WS5 | 런타임: World 제공자 목록, `StreamingSource`, `PlayerController` 제공자, `WorldStreamingSubsystem`(판정·정렬·예산·편입·내림·실패·재생성·끝), 측정 | WS4 |
| WS6 | 층 상태 API·완료 질의·막고 기다리기·느린 스트리밍 판정·서버 방식·진단·Tryout | WS5 |
| WS7 | 레벨 인스턴스 굽기(Prefab PF9d). WS7a: `runtimeBehavior`, 배치의 `levelInstanceGuid`와 spawn 유도(3.8절 1·9). WS7b: 색인 태그·쿠킹 대상·쿠킹 키(7). WS7c: 안쪽 레벨 합치기(2–6·8·10). WS7d: Tryout 셀(11). WS7e: `Standalone` 인스턴스의 레벨도 쿠킹 대상에 넣기(지금은 Soft 참조라 기본 설정에서 빠지고 실행 때 `NotFound`다 — PF9b부터 있던 결함)와, 그 인스턴스 행의 상자를 안쪽 레벨 행의 합으로 바꾸기(2.5절) | WS3, WS6d(나누기 코드를 함께 쓴다) |
| WS8 | 소비자 맞춤: 셀별 navigation·조명 자료, 지형 region, `StreamingSourceComponent`, Sparks EI4e. 각 문서의 세션이 구현하고 이 문서는 셀 쪽 자리를 준다 | WS5·WS6 |
| WS9 | 셀 표의 저장 모양: 셀 수만큼 늘던 저장 필드를 평평한 배열로 바꿔 16 km 맵(약 20,800셀)이 패키지 한도 안에 든다(3.12절) | WS3, 숫자 struct 배열 |

## 5.4 다른 문서 개정과 요청

이 스펙과 함께 고치는 문서:

| 문서 | 고칠 곳 |
| --- | --- |
| 엔진 구현 계획 10.2절 | 이 문서를 가리키고 다른 점(WSD4·WSD5·상태 이름) 표기 |
| 컴포넌트 카탈로그 4장 CR22 행 | 상태와 링크 |
| WorldSettings 3장 World Partition 행 | `streaming` 칸(2.1절) |
| LevelPackage 5장 LP-D12·LP-D24 | WSD11로 닫음, 3.1절 4번 |
| Prefab 34장 PF9d·I1 | WS7, `runtimeBehavior` |
| SparksEngineIntegration SE-W7 | 이 문서 링크와 단계 |
| 엔진 런타임 31.5절 | 거르기가 필요 없음(4.10절) |

다른 세션에 보내는 요청:

| 대상 | 요청 | 급한가 |
| --- | --- | --- |
| Components | CM11 `StreamingSourceComponent`를 2.6.4절 모양으로(WS5 뒤) | 아니오 |
| Terrain | TN12b region을 공간 로드 Actor로, 지형 격자 이름을 `runtimeGrid`에(WS3 뒤). 공유 속성을 가진 `Terrain`은 `CanBeSpatiallyLoaded()` 거짓 | 아니오 |
| Navigation | 셀별 tile 자료를 셀 표에 둔다. 설계는 [내비게이션](../Navigation/08-StreamingCells.ko.md) 8장(NV9a–e), 셀 쪽 자리는 3.11절이다. 셀의 tile은 편입 뒤 여러 Tick에 나눠 붙으므로, 길까지 기다리려면 `NavigationSystem::HasPendingLevelTiles()`도 본다. 나눠 싣는 쿠킹과 셀 읽기는 NV9b에서 함께 켠다. 그 전에는 주 Level 자료를 한꺼번에 붙인다 | 아니오 |
| Ignis·렌더 | 셀 Level의 구움 조회가 주 Level 자료를 보게(4.10절 — `GetLevelStreamingCell`), 셀별 자료 나누기(WS8). 조회는 끝났다(Ignis IG7d1 — `LevelLightingRegistry`, 볼륨 조회 포함). 셀별 나누기도 끝났다(Ignis 14.17절 IG13a–c). 셀별 볼륨은 IG13e에 남는다 | WS5 전에 필요 |
| Physics | region 격자가 `World::WithWorldSettings`로 `streaming.mainGrid`·`additionalGrids`의 셀 크기를 읽기(2.2절) | 아니오 |
| Sparks | reload 대상을 모으기 앞에 `World::NotifyRegenerationPrepare()`와 회수(4.6절)는 WS5에서 이 세션이 `ScriptSession::ApplyPendingReload`에 넣는다(자리는 Sparks와 정함). EI4e: `Teleport` prefetch(4.7.1절), 층 API(4.4.4절), 셀 사이 참조(4.8절) — WS6 뒤 | 아니오 |
| Strata | `streaming` 설정·Actor 칸은 Inspector에 그대로 나온다. 층 창·셀 보기는 후속 | 아니오 |

다른 세션에서 받은 요청:

| 보낸 곳 | 요청 | 받을 때 |
| --- | --- | --- |
| 게임 네트워킹 11.5절 | 셀이 들어오고 나가는 통지(서버와 클라이언트가 `LevelBlock`에 쓴다). 레벨 listener의 `AdoptionFinished`(새로 더함)와 `Removing`이다(4.10절). 셀마다 복제되는 배치 객체 목록은 거두었다 — 양쪽이 `GetEntityId` 순으로 정렬한다(게임 네트워킹 6.17절) | NW6e 앞 |
| 게임 네트워킹 NWD3·NWD146 | listen server 언급과 `WorldStreamingMode::AllCells` 삭제 | 반영함(2026-12-29) |

## 5.5 시험

타이밍에 기대지 않는다. 정책 시험은 가짜 `StreamingCellSource`와 가짜 시계를 쓰고, 통합 시험은 World Tick과 로더 진행을 정해진 횟수로 돌린다.

| 단계 | 시험 |
| --- | --- |
| WS1 | 설정·칸 저장 왕복, 저장 검사 위반마다(빈 격자 이름·중복·0 크기·층 중복·부모 순환·앞 원소 아님), 기술자 표(bounds 합집합·bounds 없는 Actor·root 없는 Actor·강한/weak/EditorOnly 참조·펼친 노드 참조·EditorOnly Actor 빠짐·`Placement` 행의 합·스트리밍을 끈 레벨에도 적힘·옮겨 편입한 레벨), 사본 저장 되돌리기, 복제의 다시 매기기(평범한 복제·층과 함께 묶음), 층 에셋 타입 검사, 공간 로드 편집 잠금, 클래스별 공간 로드 기본값(`PlayerStart` 포함), `LevelAsset::streaming`이 설정을 따름, 쿠킹 패키지에 기술자가 남지 않음, 주 아닌 요청 `Unsupported` |
| WS2 | 묶음(무향·사슬·자기 참조·없는 대상), 어긋남 셋과 Warning, 단계 계산 경계값(크기 = 셀·바로 위·1/4 넘침 규칙 양쪽), 음수 좌표, 원점 이동, 3D 격자, 층 조합, 단계 상한, 입력 순서를 섞어도 같은 결과 |
| WS3 | 모든 Actor가 주 본문이나 셀 하나에 정확히 한 번, 셀 의존이 주 Hard 의존에 없음, 행 나누기, 낡은 기술자 `CorruptData`(Actor·배치·참조·`streaming` 칸마다), 셀 밖 Actor가 본문에 딸려 들어가면 실패, 셀 본문 검증(WorldSettings·레벨 스크립트가 있으면 거절), 셀 `assets`가 쿠킹 대상 밖이면 실패, 모르는 격자·층 Warning, 두 번 쿠킹 byte 동일, sidecar·패키지 안 bulk 두 프로필, 의존 에셋이 쿠킹 대상에 듦 |
| WS4 | 맵 이동 재현(프레임 안 `OpenWorld` + 레벨 패키지 맵), 동기 구간 겹침·World Tick 안 거절, 구간 안 `IsInFrame()` 그대로, 편입 hook의 `OpenWorld`(미뤄짐)·`LoadBlocking`(`WrongContext`), 셀 본문이 WorldSettings 없이 준비됨, 우선순위 바꾸기(단계마다·끝난 요청), 준비 시간 한도(한 프레임에 여러 셀이 끝남·적어도 하나·`main` 제외), 준비만 하기·취소(단계마다)·동기로 끝내기, 셀 의존 하나 실패, 번호 밖, 함께 쓸 수 없는 옵션, lease가 셀 Level과 함께 놓임 |
| WS5 | 구·부채꼴·상대 위치·2D/3D 교차, 격자 고르기(Include·Exclude·빈 목록), 여러 소스 합치기, 정렬 규칙 하나마다(공간 밖 셀 포함), 셀 칸 밖으로 나간 내용의 선택, 예산(걸린 수·활성 먼저), 상태 이동 표 행마다, 내리는 중 다시 원함(prefab 배치가 든 셀 포함 — `AlreadyExists` 없음), 실패와 재시도, 시간 예산(가짜 시계 — 준비와 편입 나눠 쓰기), 스크립트 Actor가 든 준비된 셀이 있을 때 reload 성공과 셀 다시 준비, 거부된 reload 뒤 셀 다시 준비, pause, 건너뛰기(양자화 안·밖), 모으기 실패, 할당 실패, 주 Level 제거, World 종료(상태마다) |
| WS6 | 층 상태·부모 사슬·재귀·알림 중 변경, `Or`·`And`, 완료 질의(공간 밖·Loaded 목표·실패 셀), 막고 기다리기(편입이 소스를 더함·되풀이 상한·요청 표시·블록 안에서 내리는 중인 셀을 다시 원함), 느린 판정 경계값(막지 않는 소스가 더 가까움 포함), 서버 방식 셋, BeginPlay 앞 편입, Tryout과 쿠킹 게임의 셀 표 일치, Tryout의 층 읽기·native 데이터·시작한 뒤의 편집·reload·끄기·쿠킹과 같은 거절, 덤프 |
| WS7 | 안쪽 Actor와 안쪽 prefab 노드의 Entity ID가 `Standalone`과 같음, 같은 레벨 인스턴스 둘 + 안쪽 prefab 배치, 다시 쓰는 자리마다(`SoftEntityId`·배치 payload·componentData 행·참조 행), Transform·층·공간 여부 합치기, 격자 상속(인스턴스 격자 있음·없음·중첩), 스트리밍을 켜지 않은 안쪽 레벨을 기본값으로 놓기, 안쪽 레벨만 쓰는 에셋이 쿠킹 대상에 듦, 색인 태그와 본문이 다름, 중첩, 순환, 낡거나 없는 안쪽 기술자, 안쪽 레벨 변경이 바깥 재쿠킹을 부름, 스트리밍 아닌 바깥 레벨은 그대로 |
| WSD21 | LOD 0을 줄이지 않는 메시는 로더 없는 World에서 저장한 행 = 쿠킹한 메시 정보를 넣고 저장한 행(static, instanced, skeletal, leader를 따르는 skinned, `boundsScale`, 회전·비균등 크기, 옮긴 레벨, `Placement`의 펼친 Actor). 로드 대기 중 저장, 자동 저장·Tryout 사본. 읽지 못한 메시(없음·손상·확장 없는 타입)는 점 행과 Warning 한 줄, 저장 성공. 같은 메시를 쓰는 Component 여럿은 에셋을 한 번만 열고, 새로 연 패키지는 닫힘. 열어서 고치는 중인 메시는 고친 크기. LOD 0을 줄이는 메시는 원본 상자. bounds 확장과 빌드 크기 적용. 할당 실패를 모든 자리에 주입 |

측정(WS5): 셀 하나의 준비·편입 시간, 경계 왕복 때 셀 이동 수, 셀 1만 개 판정 시간. 결과는 이 장에 적는다.

### 5.5.1 WS5 측정 결과

2026-12-23에 `StreamingBench`(Development)를 세 번 돌렸다. CPU는 i5-13600KF다. **다른 빌드가 돌아 CPU 부하가 100%인 상태**에서 재어, 평균은 실제보다 길고 가장 긴 시간에는 스레드가 밀려난 시간이 들어 있다. 표는 세 번의 평균값 범위다.

| 셀 고르기 | 색인 만들기 | 소스 1개 | 소스 4개 |
|---|---|---|---|
| 셀 1,024개 | 0.8–1.9 ms | 5–9 us | 8–10 us |
| 셀 10,000개 | 14–15 ms | 13–16 us | 29–33 us |
| 셀 65,536개 | 163–213 ms | 82–162 us | 88–104 us |

| 셀 하나 | 본문 크기 | 준비 | 편입 | 다음 프레임 | 내리기 |
|---|---|---|---|---|---|
| Actor 10개 | 3.9 KB | 0.11–0.13 ms | 0.06–0.07 ms | 0.03–0.04 ms | 0.03–0.04 ms |
| Actor 100개 | 37 KB | 1.1–2.0 ms | 0.6–1.1 ms | 0.3–0.5 ms | 0.3–0.5 ms |
| Actor 1,000개 | 367 KB | 13–14 ms | 7–10 ms | 3.8–4.4 ms | 4.3–5.8 ms |

Actor마다 `SceneComponent`가 둘이다. 메시·물리처럼 편입할 때 등록할 것이 있는 컴포넌트는 들어 있지 않으므로, 실제 셀은 이보다 오래 걸린다.

| 경계 왕복의 진폭 | 왕복마다 판정 | 왕복마다 목표가 바뀐 셀 |
|---|---|---|
| ±1·2·4 m | 0번 | 0개 |
| ±8 m | 4번 | 16개 |
| ±16 m | 12번 | 16개 |
| ±64 m | 60번 | 24개 |

셀 한 변과 로드 범위는 기본값이고, 로드 범위 끝이 셀 경계에 걸리는 가장 나쁜 자리에서 왕복했다.

판단:

- **셀 고르기**: 셀 1만 개에 소스가 넷이어도 평균 0.04 ms 아래다. 더 줄일 필요가 없다.
- **WSD5(hysteresis 없음)를 유지한다**: ±4 m 안의 움직임은 양자화가 모두 막는다. ±8 m부터는 왕복마다 셀 8개가 들어왔다 나간다(목표 바뀜 16번). 왕복에 5초쯤 걸리는 거리(6 m/s)라 프레임마다 떨리는 진동은 아니다.
- **WSD11(편입을 나누지 않음)을 유지하되 한계를 적는다**: Actor 1,000개 셀은 편입 하나가 `world_streaming.adopt_budget_ms` 기본값 5 ms를 넘는다. 한 프레임에 적어도 하나는 편입하므로 그 프레임이 그만큼 길어진다. 이런 셀이 나오는 레벨은 셀 크기를 줄인다. 실제 게임 레벨에서 줄이기 어려운 셀이 보이면 편입 안 분할을 새 결정으로 연다.

## 5.6 개정 기록

- 개정 1(2026-12-22): 첫 설계.
- 개정 2(2026-12-22): 설계 리뷰 반영. 셀 본문 검증 지점(3.6절), 기술자 표를 모든 레벨에(WSD18)·행 종류 둘, 굽는 레벨의 색인 태그·의존·키(3.8절 7), 구운 Entity ID와 prefab 배치(WSD20), 동기 구간이 `IsInFrame()`을 바꾸지 않음(WSD12), 셀 본문 나누기를 `Level` 객체에서, `LevelAsset::streaming` 칸, 준비 시간 한도와 우선순위 API, 막고 기다리기의 `Settle`, 격자 상속·내용 bounds(WSD19)·느린 판정 비율 둘·클래스별 공간 로드 기본값을 UE와 맞춤, 재생성 준비 알림.
- 개정 3(2026-12-22): WS1 구현에 맞춤. `grids`를 `mainGrid` + `additionalGrids`로(2.1절), 설정 검사를 저장·쿠킹 검증에(`InvalidStreamingSettings`)·층 에셋 타입 검사, 클래스 기본값 표를 Rocks 클래스로 채우고 편집 잠금(2.3절), 기술자 bounds를 `Bounds()` 크기로 고르고 두 모서리로 저장·격자 이름은 문자열·위치 없는 행을 한 줄로 알림·옮겨 편입한 레벨(2.5절), 사본 저장과 복제의 행 규칙.
- 개정 4(2026-12-22): WS2 구현에 맞춤. 묶음·셀 배치 함수 이름과 issue 목록(3.2절), 셀 칸 상자의 2D Z 범위·셀 표 순서·칸 번호 2^53 상한·잘못된 행의 오류(3.3절)를 적었다. 단계는 로그 대신 두 배씩 늘려 정하고 넘침 한도는 정수 나눗셈 `cellSize / 4`다(부동소수점 log 반올림에 기대지 않는다).
- 개정 5(2026-12-22): WS3 구현에 맞춤. 대조 규칙을 쿠킹이 볼 수 있는 것으로 정함(3.1절 2 — 펼친 노드 참조는 배치 행이 있는지만), 셀 표 칸을 저장할 수 있는 형으로(3.6절 — 칸 번호 셋·상자 모서리 넷), 나누는 순서와 셀에 넣지 않는 Actor, 셀 본문 검증 지점 `CookedCell`, componentData 행을 쿠킹 뒤에 나눔(3.7절).
- 개정 6(2026-12-22): WS4 구현에 맞춤. `FinishRequest`가 거절하는 자리와 결과, `AssetManager::CheckBlocking`, 우선순위가 닿는 곳(셀 에셋·본문 읽기·쿠킹 준비), `budgetStops`, 정책을 달고 떼는 규칙(4.3절). 실패 결과도 편입할 수 있는 자리에서 오고, 준비 중 hook의 재진입을 막으며, 준비·편입 중에 놓은 티켓의 레벨을 남기지 않는다(4.3.1절). 동기 구간 안에서는 `Engine::Run`도 `Busy`다(4.7.2절).
- 개정 7(2026-12-22): WS5 구현에 맞춤. 공급자가 셀 표를 만들어 넘기고 순서 대신 `LoadPriority`를 받음(4.1.1절), 쓸 수 없는 소스와 모양·건너뛰기의 비교 상대·2D와 부채꼴의 교차 규칙(4.4.2절), 낮출 때의 다시 준비는 상한 밖(4.5절), 재생성 준비 알림에서 회수까지 끝냄(4.6절), 공급자 없는 Tryout(4.1.2절).
- 개정 8(2026-12-22): WS6 구현에 맞춤. 층 종류를 쿠킹 레벨에 적음(3.6절 `streamingLayerTypes`), 시작 대기 중 층 API는 `NotReady`(4.4.4절), 완료 질의가 `Result<bool>`(4.7.1절), 막고 기다리기의 범위 `StreamingBlockScope`(4.7.3절), 실패한 셀은 느린 판정에서 뺌(4.7.4절), Tryout의 뜨기·나누기·읽기·reload 규칙(4.12절), 계수 이름과 그리기 단계(4.13절 — 정렬 값 글자는 글자 그리기가 생길 때).
- 개정 9(2026-12-23): WS7 구현에 맞춤(3.8절 세부, 3.10절 따로 읽는 레벨 인스턴스). 층 칸은 `LazyLoad`라 레벨의 Soft 의존이다(2.4.2절 — 전에는 구현이 Hard로 저장해 런타임이 쓰지 않는 층 에셋을 레벨과 함께 읽었다). 레벨 복제는 안쪽 레벨 태그를 사본 값으로 만든다([Prefab](../Prefab/26-Pf7fDuplicate.ko.md) 16.34.2절 D7 정정).
- 개정 10(2026-12-23): 조명 등록부의 셀 조회가 끝남(Ignis IG7d1), `LevelChange::LightingDataChanged`에 스트리밍이 반응하지 않음(4.10절).
- 개정 11(2026-12-23): 서버의 시작을 기다리는 클라이언트 World는 셀 기다리기도 시작할 때 한다(4.7.3절 — 엔진 런타임 44.12절과 맞춤).
- 개정 12(2026-12-23): WS8 가운데 셀별 navigation 자료의 셀 쪽 자리를 정함 — 공간 자료(3.11절). 나머지는 내비게이션 8장이다.
- 개정 13(2026-12-23): 공간 자료 issue의 번호 칸 `region`(3.11절 5), 셀의 navigation 자료를 읽는 때(4.3.1·4.10절 — NV9b).
- 개정 14(2026-12-23): 스트리밍 설정의 navigation 칸 `navigationChunkSize`·`baseNavigationLayers`와 검사를 2.1절에 적음(NV9b·NV9d).
- 개정 15(2026-12-23): 배치를 펼친 뒤의 레벨 통지 `LevelChange::AdoptionFinished`(4.10절), 게임 네트워킹 요청의 셀별 배치 목록을 거둠(5.4절).
- 개정 16(2026-12-24): 막고 기다리기의 끝에 navigation tile을 마저 붙임(4.7.3절), 셀 tile을 나눠 붙이는 NV9e(5.4절).
- 개정 17(2026-12-24): 셀의 조명 칸과 규칙 5(3.6절 — Ignis IG13b). 읽고 편입하는 일은 IG13c에 남는다.
- 개정 18(2026-12-24): 셀이 자기 조명 몫을 읽고 편입함(4.4·4.10절 — Ignis IG13c).
- 개정 19(2026-12-23): CM11 `StreamingSourceComponent` 구현에 맞춤. 모듈 자리, 자리·등록 규칙, 편집, 뒤에 하는 것(2.6.4절).
- 개정 20(2026-12-24): `StreamingSourceComponent::IsStreamingCompleted`를 더함(2.6.4절).
- 개정 21(2026-12-24): 완료 질의의 남은 셀 수(4.7.1절)와 셀 사이 느슨한 참조(4.8절), Sparks의 층·기다리기 연동([52장](../ScriptRuntime/52-EI4e.ko.md)).
- 개정 22(2026-12-27): 저장이 아직 읽지 않은 메시의 bounds를 에셋에서 읽음(2.5.1절, WSD21 — Ignis 세션이 찾음).
- 개정 23(2026-12-24): 셀 본문이 선언한 파생 에셋은 그 셀의 `assets`에 둔다(3.6절 규칙 1 — 지형 TN12b2). 구운 안쪽 레벨의 선언도 나누고, 저장 태그에 없는 선언은 `StaleIndexTags` 경고다. NeverCook 레벨을 굽는 인스턴스는 `NeverCookReferenced` 오류다.
- 개정 24(2026-12-28): 편집기 카메라가 플레이어 소스를 대신함(2.6.2절, WSD22 — RocksStrata ST10d6).
- 개정 25(2026-12-28): 에셋의 크기를 읽는 `AssetBoundsReader`를 공개함(2.5.1절 — 가상 텍스처 VT7a).
- 개정 26(2026-12-30): 전용 서버만 남기는 결정에 맞춰 `WorldStreamingMode::AllCells`를 지움(4.9절, 게임 네트워킹 NWD3·NWD146). 자리에서 셀을 찾는 질의 `IStreamingCellLocator`를 더함(4장, 게임 네트워킹 NW8e3). Pawn이 없는 플레이어는 `StreamingOrigin`의 둘레를 읽음(2.6.3절).
- 개정 27(2026-12-30): 고른 `StreamingSourceComponent`의 범위를 편집기 화면에 그린다(2.6.4절). 고른 컴포넌트의 선을 그리는 가상 함수를 `SceneComponent`에서 `Component`로 올렸다.
- 개정 28(2027-01-01): 저장할 때 찾지 못한 prefab 노드를 가리키는 참조가 있는 레벨도 쿠킹한다. `StreamingDescriptorsStale` 오류였던 것이 `UnresolvedEntityReference` Warning이다(3.1절 2).
- 개정 29(2027-01-01): 저장이 아직 읽지 않은 글꼴의 크기도 셈함(2.5.1절 `AssetBoundsData`·`FindData`). 옮겨 놓은 레벨을 저장할 때 지역 bounds만 답하는 Component가 점으로 셈해져 행의 상자에서 빠지던 결함을 고침(규칙 4, `SceneComponent::CalcBounds`의 기본 구현).
- 개정 30(2027-01-01): 셀 표를 평평한 배열과 구간(`StreamingCellTable`)으로 저장함(3.12절, WS9 — HLOD의 요청 R11). `StreamingCellRecord`는 저장하지 않는 쿠킹 값이 된다.
- 개정 31(2027-01-01): 셀 내리기를 미루는 자리 `IStreamingCellHold`를 더하고, 완료 질의에서 읽지 못한 HLOD 셀과 쥔 셀을 뺌(4.4.3·4.7.1·4.13절, HLOD 6.4절).
- 개정 32(2027-01-02): `ListLevelStreamingOwners`의 결과에 셀 표와 맵 층 종류를 더함(2.5절, HLOD의 요청 R4).
