## 8. 선행 작업

Strata가 기대는 다른 영역의 작업이다. 각 항목은 소유 문서의 단계 코드로 가리키고, 상태는 2026-12-02에 문서와 코드로 확인한 값이다(교차 검증에서 코드로 다시 확인한 것 포함 — 14.1절). "미확인"은 확인하지 못한 것이고 ST0에서 소유 세션에 물어 채운다.

상태 표기: **완료** · **진행 중** · **미착수** · **없음**(코드도 스펙도 없음) · **미확인**.

### 8.1 빌드·모듈 적재

| ID | 항목 | 소유 문서·단계 | 상태 | 막는 단계 |
|---|---|---|---|---|
| SP-B0 | Modular 링크 기반, 엔진 플러그인 Modular 적재 | 빌드 타깃 BS8, 모듈 로더 ML0–ML5a | 완료 | — |
| SP-B1 | 엔진 저장소 Editor 타깃(첫 실행 파일) | 빌드 타깃 BS5 → BS5a(6.2절) | 미착수. 선행은 모두 완료 | ST3 |
| SP-B2 | 그래픽 모듈을 포함한 Modular 링크 | 빌드 타깃 3.8절 | 일부 검증. `EngineModular`가 UiRender·VulkanGraphics·Renderer·Graphics를 Modular로 링크한다. D3D11·D3D12와 장치 생성·present는 Modular에서 돌려 보지 않았다 | ST3(검증하며 진행) |
| SP-B3 | 설치 SDK Editor 변형, 게임 Editor 타깃, 공유 빌드 환경 검사 | 빌드 타깃 BS5 → BS5b | 미착수 | ST7 |
| SP-B4 | Strata의 프로젝트·플러그인 모듈 적재, 빌드 목록 대조 | 모듈 로더 ML5b(MD19) | 미착수 | ST7 |
| SP-B5 | 실행 중 모듈 해제(플러그인 끄기) | 모듈 로더 ML6 | 미착수 | ST7 뒤(플러그인 관리 화면) |
| SP-B6 | macOS 빌드와 창·입력. 자체 제목줄 창(`WindowFrame::Custom`)은 macOS에서 Unsupported다 | [Mac 플랫폼](../MacPlatform.ko.md), `PlatformWindow/Window.h` | 미빌드(사람 확인 대기) | ST11 |

### 8.2 UI 툴킷(UI 세션)

| ID | 항목 | 소유 문서·단계 | 상태 | 막는 단계 |
|---|---|---|---|---|
| SP-UI0 | 도구 부품 이동 시점 합의(같은 파일을 UI 세션이 고치는 중) | UI 툴킷 9.1절 UW 단계 경계 | 조율 필요 | ST2 |
| SP-UI1 | 독·탭·분할, 지점 메뉴, 목록·트리, 편집 텍스트, 숫자 입력, 색 선택, 끌어 놓기, 차트 | UW3·UW4(a·b·f·g·h·n·p·w), 26장 | 완료(갤러리 수준) | — |
| SP-UI2 | 렌더 경계와 viewport 합성 계약(`UiRenderer`·`ViewportSource`) | UW6(18장) | 완료(UiDemo·Sandbox 연결) | — |
| SP-UI3 | 창·입력 계약(스레드, 영역 판정, DPI, 텍스트 입력 문맥) | UW7(19장) | 완료로 적혀 있음(UW7h). 남은 것: IME 누름 확정·TSF(UW4f3a·b) | ST5(IME 품질) |
| SP-UI4 | 에디터 기본 부품(구분선·알림 상자·`ActionButton`·`SegmentedControl`·펼침 영역·콤보 가족) | UW4c(31장) | 완료(UI 세션 공지 2026-12-02, `0ab817fae`). 이 문서의 코드 기준 커밋 뒤라 새 부품 13개의 분류는 ST2a에서 더한다 | — |
| SP-UI5 | 메뉴·툴바 빌더와 메뉴 스택 | UW4d1 | 있음(2026-12-09 확인 — UiFramework `MenuBuilder`·`MenuAnchor`, ToolElements `MenuBar`·`ToolBarBuilder`) | ST5 |
| SP-UI6 | 디테일 패널 부품(이름·값 행, 범주 접기, 열 나눔) | UW4d3 | 있음(2026-12-09 확인 — ToolElements `PropertyGrid`, UI 툴킷 35장) | ST6 |
| SP-UI7 | 알림(토스트)·modal 대화상자 | UI 툴킷 15장 1.7절 빈칸 | 있음(2026-12-09 확인 — UiFramework `Notifications/NotificationList`, UiCore `SystemModalService`, 셸 저장 물음 모달) | ST5 |
| SP-UI8 | OS 파일 대화상자 | PlatformWindow | 있음(2026-12-09 확인 — Developer `DesktopDialogs` `OpenFileDialog`, Asset Browser 임포트가 씀) | ST5(열기·저장) |
| SP-UI9 | 창 소유 관계·종류(떠 있는 독 창, 팝업 창), OS 끌어 놓기, 접근성 provider | UI 툴킷 7.2절 PW1·PW6·PW8 | 독립 OS 창 여럿은 동작한다(UiDemo `DockWindows`). `WindowDesc`에 소유·종류 칸이 없고, OS 끌어 놓기와 접근성 provider는 없음 | ST5(떠 있는 창), ST8(OS 끌어 놓기) |
| SP-UI10 | Element 동작 정렬과 Widget 층 정렬, UT1 완료 판정 | UW8·UW9(20·21장) | 산출물이 코드에 있다(`StyleSet`, 형 변환 정책, `EditableText`, UD12 이름). UT1 완료 판정은 미확인 | ST12(Widget Designer) |
| SP-UI11 | `StyleSet`의 형식 확장 장치(다른 모듈이 스타일 형식을 더한다) | UI 툴킷 4장 | 없음. 지금은 형식마다 칸이 박힌 닫힌 구조다 | 도구 스타일 형식의 이동(ST2 뒤 후속). ST2 자체는 막지 않는다 |

### 8.3 리플렉션·Core

| ID | 항목 | 소유 문서·단계 | 상태 | 막는 단계 |
|---|---|---|---|---|
| SP-RF1 | 속성 경로 | UI 툴킷 7장 CU4 | 구현 있음(`PropertyPath*`). 범위는 미확인 | ST4 |
| SP-RF2 | 편집 통지(변경 전·후·종류) | UI 툴킷 CU5, [변경 통지](../ChangeNotification.ko.md) CN1a–CN4 | 완료 | — |
| SP-RF3 | 편집 메타데이터(범위·단위·편집 조건·도움말·편집 위치) | UI 툴킷 CU1·7.3절, [편집 메타데이터](../EditorMetadata/README.ko.md) | 풀림(2026-12-11 확인): CU1a–CU1f 끝(EditorMetadata 개정 14 — 소비 API 4.2절, 엔진 필드 이관) | ST6(CU1a–CU1c) |
| SP-RF4 | 함수 리플렉션(Inspector 버튼, 에디터 명령) | UI 툴킷 CU2, [함수 리플렉션](../FunctionReflection.ko.md) FR1–FR4 | FR1 구현(`FunctionBinding`). FR2(표시 메타)는 SP-RF3 대기, FR3은 Sparks 대기 | ST6 일부 |
| SP-RF5 | 동적 속성(스크립트 정의 속성, 머티리얼 parameter) | UI 툴킷 CU6 | 미확인 | ST6 일부, ST12 |
| SP-RF6 | 에디터 전용 데이터 조건 블록과 생성 규칙 | 빌드 타깃 BS2, [타입 개정](../TypeRevision.ko.md) | 완료 | — |
| SP-RF7 | 편집 일련번호 `EditBatch::serial`(관찰자가 Interactive·재진입 편집의 짝을 가른다 — 15.4절) | [변경 통지](../ChangeNotification.ko.md) 개정, ObjectRuntime | 구현 있음(a90628ab1 — `ObjectRegistry::NextEditSerial`, 시험 `EditBatch_SerialPairsEntryCalls`, 변경 통지 개정 16) | ST4b |
| SP-RF8 | 상자 값 트리의 바이트 추정(바이트 단위 undo 예산 — 15.5절) | ObjectRuntime | 없음(그 전에는 상자 수 예산) | 없음(열린 항목) |
| SP-RF9 | 객체 노드 기준·노드 기준 다름·노드 기준 되돌리기 편집(`AcquireObjectBaseline`·`FindChangedFields` 기준판·`ChangedFieldsTouch`·`EditRevertToNodeBaseline` — 29장 STD114·ST6c2 세부 2) | ObjectSerialization(이 세션) | 더함(ST6c2) | ST6c2 |
| SP-AP1 | 선언형 명령줄, 실행 종류 | [앱 정보·명령줄](../AppInfoCommandLine/README.ko.md) AP·CL | 미구현(`ProcessCommandLine`과 `ApplicationKind`만 있다). 착수 시점은 사용자 결정으로 적혀 있다 | 없음(있으면 ST7의 인자 처리가 그것을 쓴다) |
| SP-AP2 | 설정 사용자 층 저장 | [설정 시스템](../ConfigSystem.ko.md) CF3 | 완료 | — |
| SP-AP3 | 진행 보고의 화면 소비자 | [진행 보고](../ProgressReporting/13-Stages.ko.md) PG5·PG6 | Strata 쪽 끝 — ST5f(28장 — 상태 표시줄 진행·진행 창·UI 펌프), ST8c5(23.9절 — 임포트·재임포트 진행 창·취소). PG5의 명령 쪽 쿠킹·임포트는 에셋 세션 몫 | ST5·ST8 |
| SP-AP4 | 에디터 문자열의 지역화 규칙(원문 영어, 테이블·키 위치) | [문자열과 텍스트](../../Implementation/StringAndText.ko.md), Localization | 미확인 | ST3(셸 문자열부터 규칙을 따른다) |

### 8.4 렌더(렌더 세션)

| ID | 항목 | 소유 문서·단계 | 상태 | 막는 단계 |
|---|---|---|---|---|
| SP-RN1 | 장면을 render target에 그리는 경로(화면 마일스톤과 정식 렌더러) | [렌더러](../Renderer/README.ko.md) 41장 RS14 | 풀림(RS14 끝 — `ViewDesc::outputTarget`·`SceneLaneRenderer`, 2026-12-14). 사용 설계는 [37장](37-LevelViewport.ko.md) | — |
| SP-RN2 | 편집용 그리기(격자·선택 외곽선·gizmo)와 picking 방식 | 렌더러(요청 — [42장](42-LevelViewportEditing.ko.md) 42.4절 SP-RN2a picking·SP-RN2b 선택 외곽선). 격자·gizmo는 편집 단순 요소(RS13 — 37.14절·42장 STD244) | 요청함(2026-12-19) | ST9c1·ST9c4 |
| SP-RN3 | 한 프레임에 여러 view(viewport 여러 개, 에셋 편집기 미리보기) | [렌더러](../Renderer/README.ko.md) 41장 RS14 | 풀림(World당 view 목록 — `RenderSceneMaxViewsPerWorld` 8) | — |
| SP-RN6 | 편집 보기 모드(Unlit·Wireframe·Detail Lighting·Lighting Only·Reflections — UE `EViewModeIndex`)를 `ViewDesc`에 | 렌더러(요청 — [37장](37-LevelViewport.ko.md) 37.8절) | 요청함 | ST9b3 뒤 View Modes |
| SP-RN4 | 에셋 thumbnail 렌더와 캐시 | [52장](52-AssetThumbnails.ko.md) — 새 렌더 요청 없음, 미리보기 바탕을 쓴다 | 없음 | ST8b |

### 8.5 에셋·World·그 밖

| ID | 항목 | 소유 문서·단계 | 상태 | 막는 단계 |
|---|---|---|---|---|
| SP-AS1 | 에셋 색인 조회·변경 감시, 에셋 조작(Import·Reimport·Move·Delete·Duplicate), 에디터 패키지 만들기·저장 | [에셋 시스템](../AssetSystem/07-AssetIndex.ko.md), `AssetDatabase`(`AssetService`·`AssetIndexWatch`·`EditorPackageSet`) | 구현 있음 | — |
| SP-AS2 | 레벨 패키지: World·Level을 에디터 패키지로 저장하고 다시 연다 | [레벨 패키지](../LevelPackage/README.ko.md)(에셋 몫 1–5장 rocks-73, World 몫 6장 — **이 문서 세션 담당**, [World 편집 기반](../WorldEditing.ko.md) WE4) | 설계 확정(LP1–LP9·LP1w–LP7w). 저장·열기(`SaveLevel`·`OpenLevel`)·사본 저장(`SaveLevelCopy`)이 있고 World 문서가 추적·저장·자동 저장한다(ST4e5 — 19장 19.5절). 남은 것: LP8(EI3)·LP7 프리팹(PF5) | ST4e(World 문서 — 끝), ST9a |
| SP-AS4 | `/Engine` 마운트에서 `Editor` 하위를 게임 쿠킹에서 빼는 규칙 | [에셋 시스템](../AssetSystem/README.ko.md) 10.5절 EE1(에셋 세션 rocks-73) | 구현 있음(8e29b767c — `engine/editor/` 비교 키 패키지는 늘 쿠킹 제외, 게임 콘텐츠의 Hard·bundle 참조는 쿠킹 오류 NeverCookReferenced, Soft는 제외. 원시 파일의 Release 배포 제외는 패키징 후속) | — |
| SP-WD1 | World 객체의 영속 안정 ID(편집 명령·Transaction·저장이 객체를 가리키는 수단) | 전체 계획 22.1절(`actorGuid`·`componentGuid`), 엔진 런타임 — **이 문서 세션 담당**(2026-12-02 사용자 결정), 설계 [World 편집 기반](../WorldEditing.ko.md) WE1·WE2 | 풀림(2026-12-08 확인): `Actor::GetEntityGuid`·`World::FindActorByEntityId`·`EntityRef`(WE1a·WE2). 명령 대상은 handle이고 영속 ID는 전달 계층이 바꾼다([18장](18-SelectionAndCommands/README.ko.md) STD25) | ST4c·ST4d, ST9 |
| SP-WD2 | World 필드의 편집 경로. 예: `SceneComponent` 변환 필드가 `ReadOnly`이고 엔진 런타임 헤더에 `ROCKS_SETTER`가 없다 | [컴포넌트 도입](../ComponentCatalog/README.ko.md), 엔진 런타임 — **이 문서 세션 담당**, 설계 [World 편집 기반](../WorldEditing.ko.md) WE3 | 풀림(2026-12-09 확인): WE3a `relativeTransform` setter·WE3b 공통 필드 setter·`Apply`·통지([World 편집 기반](../WorldEditing.ko.md) 개정 8). 파생 컴포넌트 필드는 카탈로그 순서대로 | ST6(실제 컴포넌트), ST9 |
| SP-WD3 | 편집 World 복제와 session 격리(입력 scope·clock) | 전체 계획 22.6절, [35장](35-Tryout.ko.md) 35.4절 — **이 문서 세션 담당**(레벨 패키지 6장 World 몫과 같이) | 설계(35장 STD175·STD176): 메모리 본문 왕복 → Strip → Tryout World `AdoptLevel`, 세션 = Engine 하나 | ST10b1·ST10b2 |
| SP-GM1 | 게임 시작 설명: 프로젝트 설정의 Director·GameInstance 타입·기본 맵과 게임 모듈의 Subsystem 목록에서 `GameInstanceConfig`를 만드는 공용 함수(게임 실행 파일과 Tryout이 같이 씀 — UE `UGameMapsSettings`) | 엔진 런타임(런타임 세션), [35장](35-Tryout.ko.md) STD178 | 없음(지금은 Sandbox가 손으로 만든다) | ST10b2 |
| SP-AS5 | `AssetManager`의 에디터 패키지 소스(프로젝트·`/Engine` 에디터 패키지를 읽어 EditorOnly를 빼고 에셋 객체 Registry에 둠) | [에셋 시스템](../AssetSystem/README.ko.md)(에셋 세션), [35장](35-Tryout.ko.md) STD177 | 완료(런타임 세션 AS5a–AS5f, 셸 소스는 39장 ES4 `ShellAssetSource`) | ST10b2 에셋, ST9b 메시 표시 |
| SP-IN1 | 세션별 입력 소비 scope. 세션마다 `input::InputState`를 하나 두어 해결한다([53장](53-TryoutViewport.ko.md) 53.1절 — 새 형식 없음) | Strata | 없음 | ST10e2 |
| SP-NG1 | 노드 그래프의 Transaction 연결과 그래프 화면 | [노드 그래프](../NodeGraph/14-Stages.ko.md) NG4–NG7 | NG4 설계(8.7절, ST4f와 같은 단계), NG0–NG3 완료 | ST12 |
| SP-SK1 | 스크립트 재적재, 언어 서버 연결, 레벨 스크립트 명령 | [Sparks 재적재](../SparksReload.ko.md), [언어 서버](../SparksLanguage/13-LanguageServer.ko.md), [레벨 스크립트](../LevelScript/README.ko.md) | 미확인 | ST12 |

### 8.6 막힘 요약

- **선행 없이 시작할 수 있다:** ST0, ST1, ST3(SP-B1은 ST3 자체가 수행), ST4a·ST4b(값 변경 Transaction — 시험 객체로), ST4e 중 에셋 문서, ST8a·ST8c.
- **조율만 필요하다:** ST2(SP-UI0).
- **UI 세션 작업을 기다린다:** ST5의 메뉴·툴바(SP-UI5)·알림(SP-UI7), ST6(SP-UI6).
- **Core 작업을 기다린다:** ST6(SP-RF3 편집 메타데이터).
- **World 쪽 작업을 기다린다:** ST4c·ST4d(SP-WD1 안정 ID), ST4e 중 World 문서와 ST9a(SP-AS2 레벨 패키지), ST6·ST9의 실제 컴포넌트 편집(SP-WD2).
- **빌드·모듈 로더 후속이 먼저다:** ST7(SP-B3·SP-B4).
- **렌더 세션을 기다린다:** ST9b·ST9c(SP-RN1·SP-RN2).
- **스펙이 아예 없어 새로 써야 한다:** SP-UI7(알림·modal), SP-UI8(파일 대화상자), SP-UI11(`StyleSet` 확장), SP-RN2(편집용 그리기·picking), SP-AS4(에디터 콘텐츠 쿠킹 제외), SP-WD1(객체 안정 ID), SP-WD2(World 필드 편집 경로).
