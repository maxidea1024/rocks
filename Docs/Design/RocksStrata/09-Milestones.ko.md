## 9. 마일스톤

각 단계는 Debug 빌드, format, policy, 바뀐 부분의 시험으로 검증한다. 선행 ID(SP-*)는 8장이다.

분류: **가능**(선행이 모두 끝나 지금 착수할 수 있다) · **조율**(착수할 수 있으나 다른 세션이 고치는 코드를 건드린다) · **대기**(선행이 남았다) · **일부 가능**(하위 단계 중 일부만 가능).

### 9.1 한눈에

| 단계 | 내용 | 분류 | 지금 가능한 부분 | 남은 선행 |
|---|---|---|---|---|
| ST0 | 스펙 확정: 사용자 확인 결정, 다른 문서 개정, 미확인 선행 채우기 | 가능 | 전부 | — |
| ST1 | 빌드·정책 준비: Editor 그룹 정책 목록, `EditorTests` 타깃 | 가능 | 전부 | — |
| ST2 | 도구 부품 분리: `ToolElements` 신설과 이동 | 조율 | 전부(시점 합의 뒤) | SP-UI0 |
| ST3 | Strata 뼈대: Editor 타깃, 호스트, `EditorFramework` 셸, 부트·종료 | 가능 | 전부 | SP-B2(D3D backend는 검증하며 진행), SP-AS4·SP-AP4(이 단계에서 정함) |
| ST4 | 편집 기반: `EditorBackend` Transaction·선택·명령·문서 | 일부 가능 | ST4a 스펙, ST4b 값 변경 Transaction, ST4e 중 에셋 문서 | SP-WD1(c·d), SP-AS2(e의 World 문서), SP-NG1(f) |
| ST5 | 셸 기능: 메뉴 등록, 단축키, 배치 저장, 알림, 로그, 설정 | 일부 가능 | ST5a 배치 저장(끝 — 20장), ST5b 로그 패널(끝 — 21장), ST5c 메뉴 등록(끝 — 25장), ST5d 명령·단축키(끝 — 26장), ST5e 알림·대화상자(끝 — 27장), ST5f 진행 표시·Element Tree(ST5f1–ST5f6 끝 — 28장, 설정 화면 ST5g — 31장 설계, 자동 저장 복구 ST5h) | SP-AP3(ST5f 진행 표시) |
| ST6 | Inspector | 끝 | 설계 29장(ST6b1–ST6e), ST6b1·ST6b2a·ST6b2b·ST6b2c·ST6b3a·ST6b3b1·ST6b3b2·ST6b3b3·ST6b3c1·ST6b3c2·ST6b3c3·ST6b3d1·ST6b3d2·ST6b3d3·ST6b3d4·ST6c1·ST6c2·ST6d1·ST6d2a·ST6d2b·ST6d2c1·ST6d2c2·ST6d3a·ST6d3b·ST6d3c·ST6e1·ST6e2·ST6e3·ST6b3b4 끝(2026-12-12 — ST6b3b4는 Core PathDuplicateElement 포함) | SP-UI6·SP-RF3·SP-WD2·ST4b 풀림(2026-12-11 확인), SP-RF9 풀림(ST6c2에서 더함) |
| ST7 | 프로젝트 열기: 게임·플러그인 모듈 적재, 홈 창 | 일부 가능 | 설계 30장(ST7a1–ST7e 끝, 2026-12-11), 홈 창 43장(ST7f1·ST7f2 구현, ST7f3 New Project·ST7f4 Home 탭·ST7f5 썸네일 코드 끝 — 2026-12-27, 빌드 전) | SP-B3·SP-B4(ST7a·ST7b가 그 일이다) |
| ST8 | Asset Browser | 일부 가능 | ST8a 탐색·조작(설계 22장 — ST8a1–ST8a6, 끝), ST8c 임포트(설계 23장, ST8c1–ST8c4 끝, ST8c5 진행 창·취소), ST8d 종류 등록·선택기·참조 보기(설계 33장 — ST8d1–ST8d6, 끝) | AP3b·TE1(b — 52장), SP-AP3(c의 진행 표시) |
| ST9 | Level 편집: Outliner, viewport, gizmo | 일부 가능 | ST9a Outliner·Level 열기·저장(끝 — 24장), PA 폴더 트리 메뉴·Actor 배치·Outliner 메뉴(36장 — PA1–PA4 막힘 없음, PA5–PA7 뒤) | SP-AS2·SP-WD1·SP-WD2(a), SP-RN1·SP-RN2·SP-RN3(b·c) |
| ST10 | Tryout | 일부 가능 | ST10a 설계(35장) 끝, ST10b1 레벨 복제·ST10b2 세션·ST10b3 셸 Play·Stop·ST10c Pause·Skip 끝, ST10e 게임 화면(53장) 끝, ST10d(54장)는 d1a·d1b·d2a·d2b·d3 구현, 다음 ST10d4 바뀐 것 가져오기 | SP-WD3(이 세션), SP-GM1·SP-AS5(ST10b2), SP-IN1·SP-RN1(화면·입력) |
| ST11 | 통합 gate: import → edit → save → cook → run | 대기 | — | SP-B6, ST5–ST10 |
| ST12 | 에셋 편집기(머티리얼·Widget·곡선·스크립트 등) | 대기 | — | 종류별(묶음 F) |
| ST13 | 스크립트 도구 연결(Sparks 리터럴 사전 내보내기) | 끝 | ST13a(34장, 끝) | — |

### 9.2 의존 관계

```text
ST0 ─┬─ ST1 ─┬─ ST3 ─┬─ ST5 ─────────────┐
     │       │       ├─ ST7 ──────────────┤
     ├─ ST2 ─┘       │                    │
     │               │                    ├─ ST11 ── ST12
     └─ ST4 ─────────┼─ ST6 ─┐            │
                     ├─ ST8 ─┤            │
                     └─ ST9a ┴─ ST9b·c ── ST10
```

- ST2와 ST3은 순서를 바꿀 수 있다. ST2가 먼저면 셸이 처음부터 `ToolElements` 경로를 쓴다. UI 세션 조율이 늦어지면 ST3을 먼저 하고, 이동 커밋에서 include 경로만 바꾼다.
- ST4a·ST4b는 화면이 없어 ST1만 끝나면 ST2·ST3과 나란히 갈 수 있다. 다만 메인 트리 구현자는 한 번에 하나이므로 실제로는 차례로 한다.
- World 쪽 선행 셋(SP-AS2 레벨 패키지, SP-WD1 객체 안정 ID, SP-WD2 필드 편집 경로)이 ST4 후반·ST6·ST9를 함께 막는다. 화면보다 먼저 풀어야 할 가장 큰 매듭이다.

### 9.3 단계 상세

#### 묶음 A — 구조(지금 착수)

| 단계 | 하위 단계와 산출물 | 완료 기준 |
|---|---|---|
| ST0 스펙 확정 | **ST0a** 사용자 확인: STD1(폴더 위치)·STD3·STD5(도구 부품을 Developer로)·STD9(타깃 위치). **ST0b** 8장의 "미확인" 항목을 소유 세션에 물어 채우고, World 쪽 선행(SP-AS2·SP-WD1·SP-WD2)을 맡을 세션과 순서를 정한다. **ST0c** 12장의 다른 문서 개정 반영 | 결정 상태가 "확정"이고 8장에 미확인이 없다 |
| ST1 빌드·정책 준비 | **ST1a** 정책 목록에 `Engine/Source/Editor` 추가(1.3절 1–3). **ST1b** `EditorTests` Program 타깃(`CompileWithEditor`, Core 층 시험과 Editor 그룹 모듈 시험을 모음 — 6.4절)과 빌드 시험(Editor 모듈이 Game·일반 Program에 닿으면 거부, `CompileWithEditor` Program에는 들어감). **ST1c** scaffold 템플릿에 Editor 그룹, Editor 그룹 모듈의 시작 단계 규칙(6.3절). 첫 Editor 모듈이 생기기 전이라 **ST1b의 실제 모듈 연결은 ST3·ST4의 첫 모듈과 같은 커밋**이다 | `Rocks.Build.Tests`·`Rocks.ToolTests` 통과, 정책 음성 시험(Editor 모듈의 한국어 메시지·금지 수 변환을 잡는다) |
| ST2 도구 부품 분리 | **ST2a** 분류 감사: 5.3절 감사 항목을 의존 그래프로 확정하고 표를 고친다. **ST2b** `Engine/Source/Developer/ToolElements` 모듈 생성과 범주별 이동 커밋(독 → 색 → 차트 → 메뉴 막대 → 나머지), 경로가 박힌 정책·시험 include 루트 갱신(5.4절). **ST2c** 시험 이동, 도구 스타일 집합의 등록을 `ToolElements` Startup으로 옮김(스타일 형식은 `UiCore`에 남는다). **ST2d** UiDemo 의존 갱신, [UI 툴킷](../UiToolkit/README.ko.md) 2·6장 개정 | 동작 불변: UiDemo `--self-test` 캡처가 이동 전과 같다. `EngineTests`의 옮긴 시험 통과. `UiFramework` 공개 헤더에 5.3절 "옮긴다" 항목이 없다. Release Game 타깃 도달 집합에 `ToolElements`가 없다(기존 Release 배제 정책) |
| ST3 Strata 뼈대 | **ST3a** `Engine/Source/RocksStrata.Target.cs`(Editor·Modular)와 `Programs/RocksStrata` 호스트(진입점·모듈 소스, 에디터 모듈을 `DynamicModules`로), 선행 타깃 ShaderCompileWorker, 정책의 플랫폼 폴더 등록. **ST3b** `Engine/Source/Editor/EditorFramework` 첫 모듈: 주 창, 메뉴 막대(고정 항목), 주 독 영역, 상태 표시줄, 패널 등록, 빈 패널 둘(로그 자리·부품 갤러리 자리). **ST3c** Strata 전용 스타일 추가분(`EditorFramework/Style`), 셸 문자열의 지역화 규칙(SP-AP4). **ST3d** 부트·종료 순서(6.3절), 시작 화면 `SplashKind::Strata` 연결([시작 화면](../SplashScreen/15-Stages.ko.md) SP4), `--self-test` 캡처. **ST3e** `Engine/Content/Editor/`와 쿠킹 제외 규칙(SP-AS4), CI에 Editor Development 빌드 추가 | `RocksStrata`가 프로젝트 없이 부트해 빈 셸을 그리고 정상 종료한다(Windows, Debug·Development). 종료 때 남은 객체·GPU 자원 0. self-test 캡처 기준 그림 일치. Game·Program 타깃 빌드 결과가 바뀌지 않는다 |

#### 묶음 B — 편집 기반(화면 없음)

| 단계 | 하위 단계와 산출물 | 분류 | 완료 기준 |
|---|---|---|---|
| ST4 편집 기반 | **ST4a** 상세 스펙(이 폴더에 장 추가, 교차 검증): Transaction 기록 형식, 묶음, 메모리 예산, 문서·revision, 저장과 자동 저장·journal 복구 — 가능. **ST4b** `Engine/Source/Editor/EditorBackend` 모듈과 값 변경 Transaction(속성 경로 + 이전·새 값, undo/redo, drag 묶음), 정책 `editor-backend-headless` — 가능(리플렉션 시험 객체와 에셋 객체로 검증). **ST4c** 구조 변경 patch(생성·삭제·부모 바꾸기·컴포넌트 추가·프리팹 구조 override) — 대기(SP-WD1). **ST4d** 선택 집합, typed 명령과 검증기(revision 충돌 응답) — 가능(SP-WD1 풀림, 상세 설계 18장). **ST4e** 편집 문서(열기·수정 표시·원자 저장·외부 변경 감지·자동 저장) — 에셋 문서는 가능, World 문서는 대기(SP-AS2). **ST4f** 노드 그래프 patch 연결 — 완료([노드 그래프](../NodeGraph/08-ChangesUndo.ko.md) 8.7절 NG4와 같은 단계) | 일부 가능 | `EditorTests`에서 창·장치 없이: 값·구조 변경의 undo/redo 왕복 뒤 객체 그래프가 원래와 같다(직렬화 비교), 묶음은 undo 하나, 예산 초과 때 오래된 기록부터 버린다, 삭제 객체가 예산 밖에서 root로 남지 않는다, revision 충돌이 `Conflict`로 돌아온다 |

#### 묶음 C — 셸과 속성 편집

| 단계 | 하위 단계와 산출물 | 분류 | 완료 기준 |
|---|---|---|---|
| ST5 셸 기능 | **ST5a** 배치 저장·복원(이름 + 버전, 사용자 층)과 패널 메뉴 — 가능(ST3 뒤). **ST5b** 로그 패널(로그 sink 연결, 필터·검색) — 가능(ST3 뒤). **ST5c** `MenuRegistry`와 툴바(확장 지점·소유자 해제) — 완료(25장 — ST5c1–ST5c3). **ST5d** 에디터 명령 집합, 단축키 재지정 저장, 전역 명령 — 완료(26장 — ST5d1–ST5d3). **ST5e** 알림·modal·파일 대화상자 — 완료(27장 — ST5e1–ST5e3). **ST5f** 진행 표시(SP-AP3 — 상태 표시줄·진행 창·실패 알림)와 UI 트리 검사기 Element Tree는 28장(ST5f1–ST5f6), 설정 화면은 ST5g(31장 — ST5g1–ST5g4 끝), 자동 저장 셸 연결·복구 화면은 ST5h(32장 — ST5h1–ST5h4) | 일부 가능 | 배치가 재시작 뒤 복원되고 버전을 올리면 기본 배치로 돌아간다. 모듈이 내려가면 그 모듈이 등록한 메뉴·패널이 사라진다. 단축키 충돌을 알린다 |
| ST6 Inspector | **ST6a** 상세 스펙(행 생성, `FieldHandle`, 다중 객체, 형식별 편집기 등록). **ST6b** `Engine/Source/Editor/Inspector` 모듈: 기본 형식(bool·수·문자열·enum·벡터·색·객체 참조·배열·구조체). **ST6c** 범주·고급 표시·편집 조건·검색·기본값 복원. **ST6d** 클래스별 배치 사용자 정의, 단일 속성 view. **ST6e** 부품 갤러리 패널에 노출 | 대기 | 리플렉션 fixture 객체의 모든 필드 형식을 편집하고 각 편집이 Transaction 하나다. 여러 객체의 다른 값 표시. 편집 메타데이터(범위·단위·조건)가 화면에 반영된다. 실제 컴포넌트(변환 등)를 편집한다(SP-WD2) |

#### 묶음 D — 프로젝트와 콘텐츠

| 단계 | 하위 단계와 산출물 | 분류 | 완료 기준 |
|---|---|---|---|
| ST7 프로젝트 열기 | **ST7a** 빌드 타깃 BS5b: SDK Editor 변형, `Templates/Game`의 `<게임>Editor.Target.cs`, 공유 빌드 환경 검사. **ST7b** 모듈 로더 ML5b: 프로젝트·플러그인 모듈 적재, 빌드 목록 대조. **ST7c** 프로젝트 인자와 프로젝트 선택 화면, 최근 프로젝트. **ST7d** 적재 실패 때 "다시 빌드" 안내. **ST7e** 프로젝트 콘텐츠 마운트 | 끝(ST7a–ST7e, 2026-12-11 — 템플릿 게임 Component는 SDK Game 변형 World 후속, 30.7절) | 템플릿으로 만든 게임 프로젝트를 Strata가 열고 닫는다. 게임 모듈의 리플렉션 타입이 Inspector에 보인다. 빌드 목록이 다르면 `Incompatible`로 멈추고 안내한다 |
| ST8 Asset Browser | **ST8a** `Engine/Source/Editor/AssetBrowser` 모듈: 폴더 트리·목록·타일·검색·필터를 실제 색인에 연결(UiDemo 견본 이전), 이름 바꾸기·이동·삭제·복제를 backend 명령으로 — 가능(ST3·ST4b 뒤). **ST8b** thumbnail — 설계 [52장](52-AssetThumbnails.ko.md), ST8b1–ST8b5. **ST8c** 임포트·재임포트 화면 — 가능(`AssetService`에 연산이 있다). 진행 표시만 대기(SP-AP3). **ST8d** 에셋 선택기, 종류별 동작 등록, 참조 찾기 | 일부 가능 | 프로젝트 콘텐츠와 `/Engine` 콘텐츠를 탐색한다. 외부에서 파일이 바뀌면 목록이 갱신된다. 에셋 조작이 undo된다 |

#### 묶음 E — 장면과 실행

| 단계 | 하위 단계와 산출물 | 분류 | 완료 기준 |
|---|---|---|---|
| ST9 Level 편집 | **ST9a** `Engine/Source/Editor/LevelEditor` 모듈의 Outliner(실제 World 연결, 선택·이름 바꾸기·부모 바꾸기·삭제를 backend 명령으로, UiDemo 견본 이전)와 Level 열기·저장 — 완료(ST9a5까지 — SP-AS2·SP-WD1·SP-WD2·ST4c·d 끝 — ST4c4 프리팹 구조 명령만 PF3 대기, 설계 24장 — ST9a1–ST9a5). **ST9b** `Engine/Source/Editor/EditorViewport` 모듈: viewport Element, 편집 카메라, 장면 그리기 — 설계 37장(ST9b1–ST9b4 막힘 없음 — SP-AS5·39장 ES4 끝, SP-RN1·SP-RN3은 RS14로 풀림. ST9b1·ST9b2 끝(로컬), ST9b3 진행 중). **ST9c** picking, gizmo, 격자, 선택 외곽선, 끌어서 배치 — 대기(SP-RN2 스펙부터) | 대기 | Level을 열어 객체를 고르고 옮기고 저장한 뒤 다시 열면 같다. viewport와 Outliner·Inspector의 선택이 같다. gizmo drag는 undo 하나다 |
| ST10 Tryout | **ST10a** 상세 스펙(전체 계획 22.6절 배정). **ST10b** World 복제와 session, Play·Stop. **ST10c** Pause·Resume·SingleStep, 입력 초점 전환. **ST10d** 복수 session 격리, 변경 반영 | 대기 | 전체 계획 PI01–PI06 |
| ST11 통합 gate | Windows·macOS에서 import → edit → save → cook → run 한 줄 흐름. 쿠킹은 Strata가 쿠커 프로그램(Commandlet)을 별도 프로세스로 띄운다([빌드 타깃](../BuildTargets/03-Design/03.10-CookerModuleSet.ko.md) 3.10절). macOS 창·IME·DPI 확인 | 대기 | 전체 계획 M3 gate, UI 툴킷 UT4 완료 판정 |

#### 묶음 F — 에셋 편집기

ST12는 종류마다 따로 착수한다. 순서와 범위는 각 도메인 문서가 정하고, 이 문서는 모듈 자리와 선행만 적는다. 모듈 이름은 기존 문서의 `EditorMaterial`을 따라 `Editor<종류>`다(4.3절).

| 편집기 | 모듈 | 선행 |
|---|---|---|
| 그래프 화면(공용) | `GraphView` | 노드 그래프 NG4–NG6, ST4f |
| 머티리얼 | `EditorMaterial` | `GraphView`, [머티리얼](../MaterialSystem/README.ko.md) 단계, 미리보기 viewport(ST9b) |
| UI Designer | `WidgetDesigner` | UI 툴킷 UT5, SP-UI10, ST6 |
| 곡선 | `EditorCurve` | [곡선 데이터](../CurveData/README.ko.md), 차트 primitive. Plume이 쓰는 것도 담는다(Plume PUR6 — 2026-12-14 접수): 여러 커브 원천을 한 편집기에 모으는 어댑터 interface, 그라데이션(색 커브) 편집기(UI 툴킷 15장 "없음" — UI 세션과 함께), 분포(상수·범위·커브) 값 위젯 |
| 스크립트·레벨 스크립트 명령 | `EditorScript` | SP-SK1, 코드 편집 Element(UI 툴킷 UT6) |
| 메시·애니메이션 | `EditorMesh`·`EditorAnimation` | 미리보기 viewport(ST9b), [메시·애니메이션 에셋](../MeshAnimationAssets/README.ko.md). `EditorMesh` 설계는 [메시 편집기](../MeshEditor/README.ko.md)(개정 4 — 단계 MX1–MX9, 요청 MXR1–MXR6, 2026-12-18 물리 세션) |
| 오디오 | `EditorAudio` | `GraphView`(SoundGraph), [오디오](../AudioSystem/README.ko.md) |
| 컷씬 | `EditorSequence` | 전체 계획 25절, `EditorCurve` |
| 효과(Plume) | `EditorPlume` | `GraphView`, [노드 그래프](../NodeGraph/README.ko.md) NG7, 미리보기 viewport(ST9b), `EditorCurve` — 범위는 [Plume](../Plume/README.ko.md) PU16–PU23(Plume PUR14 — 2026-12-14 접수) |
| 입력 액션 | `EditorInputActions` | ST6. 설계는 [입력 액션 9장](../InputActions/09-Editor.ko.md)(IA6c, Game Play 세션) |
| Rocks Lens(별도 프로그램) | `Programs/RocksLens` | `ToolElements`(차트·독), [계측](../TraceSystem.ko.md) |

### 9.4 전체 계획 M 단계와의 대응

| 전체 계획 | 요구 | 이 문서 단계 |
|---|---|---|
| M3(22.2절) | Outliner, Inspector, Asset Browser, 3D viewport, gizmo, log, save/load, undo/redo, Tryout 기본 실행 | ST3–ST9, ST10b, ST11 |
| M3·M4(22.2절) | 머티리얼 에디터 MAT0–MAT2 | ST12(`GraphView`·`EditorMaterial`) |
| M4·M5(22.2·22.6절) | 컴포넌트 트리, 프리팹 계층·override, 다중 편집, 참조 찾기, Tryout 전체 | ST9 확장, ST8d, ST10c·d |
| M5·M6(21.5절) | UI Designer 완성 | ST12(`WidgetDesigner`) |

### 9.5 권하는 착수 순서

1. ST0(스펙 확정) — 사용자 확인 네 가지, 미확인 선행 채우기, World 쪽 선행 셋의 담당과 순서.
2. ST1 + ST3(빌드·정책과 Strata 뼈대) — 폴더가 실제로 생기고 빈 셸이 뜬다.
3. ST2(도구 부품 분리) — UI 세션의 단계 경계에 맞춘다. 조율이 빠르면 2번보다 먼저 한다.
4. ST4a·ST4b(편집 기반 스펙과 값 변경 Transaction) — 화면 선행이 없어 다른 세션을 기다리지 않는다.
5. ST5a·ST5b(배치 저장, 로그 패널), ST8a·ST8c(Asset Browser 탐색·임포트) — 선행이 끝난 화면부터.
6. 나머지는 8.6절의 막힘이 풀리는 순서대로다. World 쪽 선행 셋이 풀리면 ST4c–e → ST9a, 편집 메타데이터가 생기면 ST6, 렌더 세션의 장면 그리기가 나오면 ST9b·c 순이다.
7. 2026-12-22 사용자 확정 순서: ST9c1b·ST9c1c(뷰포트 선택·외곽선) → ST9c1d(액터 아이콘 — 45장, 아이콘이 없으면 라이트를 클릭으로 고를 수 없어 선택에 이어서 한다) → ST7f2(시작 시 로드) → UD2·UD3(아웃라이너 눈 열·툴바와 상태바) → UD4(사이드바 탭) → ST8b(에셋 썸네일 — SP-RN4 스펙부터) → ME2(머티리얼 에디터 Details).

### 9.6 진행 기록

| 단계 | 상태 | 근거 |
|---|---|---|
| ST0 | STD1·3·5·9 권장안 확정(2026-12-02) | 10장 |
| ST1a | 완료 — 정책 목록에 `Engine/Source/Editor` | 4e782fed7 |
| ST2 | 완료 — `ToolElements` 이동, 창 호스트 `UiWindowHost`(UI 툴킷 33장 WH1·WH2) | 4e782fed7, c95bc3cdc, 4e5bbe394 |
| ST1b | 완료 — `EditorTests` 타깃(6.4절), 첫 Editor 모듈 `EditorBackend`와 같은 묶음 | ST4b 커밋 |
| ST4a | 완료 — 15장 개정 2 | 15장 |
| ST4b | 완료 — `EditorBackend` Transaction(15.12절 구현 기록), 선행 SP-RF7 | ST4b 커밋, a90628ab1 |
| ST3a | 완료 — Editor 타깃 `RocksStrata`(Modular), 호스트, `EditorShellApi`, `EditorFramework` 첫 셸(빈 주 창·독), self-test(프레임 3) — 16장 | ST3a 커밋 |
| ST3b | 완료 — 셸 화면(주 메뉴 File·Edit·Window·Help, 주 독 영역, 상태 표시줄, 패널 둘), `PanelRegistry`, Developer `ToolFontSet`(UiDemo도 사용), self-test 구조 검사 — 16장 | ST3b 커밋 |
| World 선행 | SP-WD1·SP-WD2 구현(WE1a·WE2·WE3a·WE3b — [World 편집 기반](../WorldEditing.ko.md) 개정 5), SP-AS4 구현(에셋 세션) | 79dbfa0e5 |
| ST4c 설계 | 17장 개정 2(교차 검증 반영) — 결정 STD17–STD20, 단계 ST4c1–ST4c4 | 17장 |
| ST4c1–ST4c3 | 완료 — 구조 단계 기록부·Spawn·Destroy·AddComponent·Attach·Detach 기록 진입점(17장 개정 8까지), ST4c4는 PF3 대기 | 17장, a3b699742 |
| ST4d 설계 | 18장 개정 2(교차 검증 반영) — 결정 STD21–STD25, 단계 ST4d1–ST4d5 | 18장, e6c63e57f |
| ST4d | 완료 — 편집 문서·revision, 선택 집합, 편집 명령·검증기·Conflict, 끌기 명령, `WorldCommands`(18장 개정 9, 단계마다 리뷰 반영) | 18장, dadb6951b–31eb9d488와 ST4d5 리뷰 커밋 |
| ST4e 설계 | 19장 개정 2(교차 검증 반영) — 결정 STD26–STD31, 단계 ST4e1–ST4e5(World 문서 포함 — 레벨 패키지 `OpenLevel`·`SaveLevel` 있음) | 19장 |
| ST4e1 | 완료 — 기록부 패키지 dirty(패키지 기록·fence·적용 3단계·빈 Transaction 되돌림·기록 밖 표시·추적기 콜백 Busy), `TransactionEvent::packages`·`ConcernsPackages`, `EditorPackageSet` `saves`·`SetDirty`·`FindByPackage`(19장 개정 3, 리뷰 반영) | 19장 |
| ST4e2a | 완료 — `AssetEditing`·`AssetDocument`(문서 하나·레벨·읽기 전용 거부), override 기록, 저장 앞검사(`CheckIdle`·끌기), 문서 닫기(`DetachSelection` — 효과 없는 기록 빼기·장벽 보정), `ClosePackage`, 집합 닫기 guard `EditorPackageCloseGuard`(19장 개정 4) | 19장 |
| ST4e2b1 | 완료 — `Reload`(참조자 함께 닫고 다시 엶), `EditCommands::CancelDocumentDrags`, `EditorPackageSet::Referencers`(요청 9), ST4e2a 리뷰 반영(패키지 기록 넘기기·효과 없는 End 버림·읽기 전용 동적·통지 재진입)(19장 개정 5) | 19장 |
| ST4e2b2 | 완료 — 18장 미룬 시험(부분 실패 `Failed`·경로 모양·파생 다중 대상·WrongThread·선택 무변경 통지), `SelectionSet::WouldChange`(바뀌지 않는 `Select`는 범위 없음), ST4e2b1 리뷰 반영(끌기 취소 앞검사·포인터 지우기·되살린 효과 없는 기록 빼기). staged external `ReadOnly` 음성은 EI 단계로(19장 개정 7) | 19장 |
| ST4e3 | 완료 — `EditorPackageSet::CheckFile`(저장 판정과 같은 내부 `ProbeFile`)·`MarkMissing`(`missing` 표지 — 늘 dirty, 같은 이름으로 다시 저장, Reload 거부)·`EditorSaveOptions::overwriteExternal`(요청 5·8), ST4e2b2 리뷰 반영(const `WouldChange`, 확정 경로 `DropNoEffect`, 읽기 전용 끌기 취소). 시험 EngineTests `EditorPackageSet_CheckFile`·`_MarkMissing`·`EditorPackageSave_OverwriteExternal`, EditorTests `AssetEditing_ReloadAfterExternalChange`(19장 개정 8) | 19장 |
| ST4e4a | 완료 — `EditorPackageSet::WriteCopy`(저장과 같은 쓰기·재검증 길, 집합 불변, `EditorCopyFields`로 저장 필드를 사본에만)·`OpenFromCopy`(원래 파일 대조 `StaleAutosave`, 루트 bulk를 사본에서 뗌, 새 패키지 복구)(요청 6·7), ST4e3 리뷰 반영(`LostBulk` 결정적 거부, `missing` 경로 점유·부모 디렉터리). 시험 EngineTests `EditorPackageSet_WriteCopy`·`_WriteCopyRejects`·`_OpenFromCopy`·`_OpenFromCopyStale`·`_OpenFromCopyNewPackage`(19장 개정 10) | 19장 |
| ST4e4b | 완료 — `AutosaveService`(EditorBackend `Documents/` — 시각 주입 `Tick(now)` 4단계: 정리 → 꺼짐·마감 → 미룸 → 쓰기, dirty·새 세대 패키지만 `WriteCopy` 사본, 복구 표 `PackageRestoreData.json` 원자 교체, `ForgetPackage`, `Shutdown(clean)`), `AutosaveSettings`, `AutosaveParticipant`(`AssetEditing::Autosave()` — 기록부·문서 끌기 미룸), ST4e4a 리뷰 반영(저장 byte CRC 틀림 raw 재부호화, 새 패키지 사본 경로 상한). 시험 EditorTests `AutosaveService_WritesDirtyCopies`·`_Defers`·`_CleanupAndTable`·`_FailureRetries`, EngineTests `EditorPackageSet_CopyAfterInPlaceRewrite`·`_OpenFromCopyPathLimit`(19장 개정 11) | 19장 |
| ST4e4c | 완료 — `AutosaveService::LoadRestoreTable`(검증·4 MiB 상한·`CorruptData`, 정상 종료 표는 사본 정리)·`Restore`(원래 파일 있던 항목 먼저, 미해결 import 대상이 같이 복구된 항목이면 다시 열기, 성공 항목은 열린 패키지의 자동 저장 항목이 됨, 낡은 사본 `StaleAutosave` 유지)·`Discard`, ST4e4b 리뷰 반영(사본 이름에 id, handle·경로 비교, 참여자 없는 레벨 제외, 이어받은 항목은 결정 전 덮지 않음, 지우기 실패 시 항목 유지, missing 패키지는 새 패키지로 복구), `Duplicate` LostBulk. 시험 EditorTests `AutosaveService_Restore`·`_RestoreStaleAndDiscard`·`_LoadRestoreTableRules`·`_LevelsTableAndDeleteFailure`, EngineTests `EditorPackageSet_DuplicateLostBulk`(19장 개정 12) | 19장 |
| ST4e4c 리뷰 | 완료 — 복구 다시 열기는 연 항목을 모두 닫고 묶음 안 의존 순서(대상 먼저)로, `ForgetPackage`는 이어받은 항목을 지우지 않음, 표 항목 `pending`(고르지 않은 항목은 정상 종료 뒤에도 남음), 같은 사본 경로·제어 문자 `CorruptData`, `Discard`가 남은 수. 시험 `AutosaveService_RestoreReopensChain`·`_RestoreReopensReferencedChain`·`_PendingSurvivesCleanShutdown`(19장 개정 14) | 19장 |
| ST4e5a | 완료 — `WorldDocument::TrackLevels`(기록부 패키지 dirty 추적 — 편입한 Level의 레벨 패키지, Actor는 소속 Level·그 밖은 Outer)·`SaveLevel`(앞검사 `NotReady`·`Busy`·`NotFound`, LevelAssetsEditor `SaveLevel`), EditorBackend → LevelAssetsEditor 공개 의존. 시험 EditorTests `WorldDocument_TrackAndSaveLevel`(19장 개정 14) | 19장 |
| ST4e5b | 완료 — AssetRuntime `FilePackageBulkStore::RemoveUnsaved`, `EditorPackageSet::UnstageBulk`(19.9절 8), LevelAssetsEditor `SaveLevelCopy`(저장 1–5단계 공용 `PrepareLevelSave`, 저장 필드는 `EditorCopyFields`로 사본 쓰기 동안만, 본문 bulk는 뒤에 뗌), `WorldDocument` 자동 저장 참여자(`Autosave()` — 막힘·`OwnsLevel`·`WriteLevelCopy`). 시험 EngineTests `FilePackageBulkStore_RemoveUnsaved`·`EditorPackageSave_StageBulkAndSaveFields`(UnstageBulk)·`LevelEditing_SaveLevelCopy`, EditorTests `WorldDocument_AutosavesLevelCopies`(19장 개정 14) | 19장 |
| ST4e5b 리뷰 | 완료 — 자동 저장 쓰기 후보를 먼저 떠 두고 다시 찾음(레벨 사본이 의존 패키지를 열 수 있음 — 닫기만 Fatal), 시험 `WorldDocument_AutosavesLevelCopies`에 열리지 않은 에셋 참조(19장 개정 15) | 19장 |
| ST4e5c | 완료 — 18장이 미룬 시험: `WorldCommand_SelectInsideStructuralHookIsBusy`(Component `OnRegister` 안 Select `Busy`), `_SpawnSelectUndoFailsAfterSelection`(실패 allocator로 쓴 뒤 실패 — 명령 `Undo`·`Redo`가 쓴 뒤 실패를 Failed로 알리게 고침), `_BatchDestroyThenComponentFailure`(19장 개정 15) — ST4e 끝 | 19장 |
| ST5a | 완료 — 설계 20장(STD32–STD37), EditorFramework 공개 `LayoutFile`(이름 + 판, `<UserData>/RocksStrata/Config/Layouts`, 거부 원본 `.rejected.json`, 읽지 못한 파일 덮어쓰지 않음), 셸 `ShellLayout`(기본 배치 사본·종료 저장 `LayoutSaveFailed`), Window 메뉴 패널 체크·Save Layout·Reset Layout, `PanelRegistry::IsOpen`. EditorTests `LayoutFile_*` 9, self-test 배치 왕복. 리뷰 반영(권장 2·참고 2 — 20장 개정 2): 그 밖의 복원 실패도 `Rejected`, 읽지 못한 파일은 종료 저장 건너뜀·Save Layout 끔 | 20장 |
| ST5b | 완료 — 설계 21장(STD38–STD40), 호스트가 `Run` 맨 앞에 Core `RingLogSink`(10000건)를 도구 로그에 달아 `EditorShellArgs` `logs`·`logSink`로 넘김(부트 로그 포함), 셸 Output Log 패널 = ToolElements `OutputLog`(검색·Filters, 콘솔 입력 없음), 고리가 없으면 안내 패널, 기본 배치 Output Log 아래(판 2), `PanelRegistry::Dock`. self-test 표지 로그 검사(Flush·Refresh). 리뷰 반영(권장 1·참고 1 — 21장 개정 2) | 21장 |
| ST8a1 | 완료 — AssetDatabase `AssetIndex::Revision`(게시 세대 공개, Rebuild 비우기도 오름)·`AssetService::DeleteToTrash`·`Restore`(경로·id 점유 — 색인·별칭·집합·디스크), `AssetTypeSession`·`AssetTypeModules`를 AssetCommandlets에서 AssetDatabase로, 제품 hook 묶음 `RegisterProductTypeHooks`를 새 Developer 모듈 `ProductAssetHooks`로(에셋 시스템 7.1절 24 A2i). 시험 EngineTests `AssetIndex_Revision`·`AssetDelete_ToTrashAndRestore`, 명령 시험 그대로 통과. 리뷰 반영(534b8080d): `Restore`·`Move` 대상에 missing 패키지 점유 | 22장 |
| ST8a2 | 완료 — EditorBackend `EditorAssetSession`(배치·서비스·마운트별 감시 Tick·쓰기 구간 `AssetWriteScope`·조작 넷·열린 패키지 닫기 `AssetPackageCloser`·복제 이름 UE 규칙·실행별 휴지통 `Session.lock`), `AssetTypeModules`에 LevelAssets·Prefab. 시험 EditorTests `EditorAssetSession_*` 9개. 리뷰 반영(필수 1·권장 6 — missing 삭제, 엔진 휴지통 실패 Warning, 정리 경쟁, 닫기 전 거부 넓힘·`closedPackage`, 결과 문자열 할당 없이, 감시 전 캐시 쓰기, 시험 보강 — 22장 개정 6) | 22장 |
| ST8a3 | 완료 — 호스트 위치 인자(HostConfig `ResolveProjectArgument` — 파일·폴더, 위로 올라가지 않음, 실패 `ProjectOpenFailed` 12, 인자 둘 24)·`EditorShellArgs::projectDirectory`, 기능 모듈 `StrataFeatureModules`(셸 뒤·`Freeze` 앞, 실패 25), 셸 `ShellAssets`(타입 세션·hook 표·에셋 세션·`ShellAssetEvents` — 독 영역보다 먼저, 사람 없는 실행은 엔진 전용), 창 집합 background update의 Tick·revision 알림, `ShellExtensions`·`ShellExtensionToken`·`PanelContext`·`PanelServices`·spawner 중계, 새 모듈 `AssetBrowser`(폴더 트리 + 고른 폴더 목록, 읽기만 — Output Log 탭 묶음), 기본 배치 판 3. self-test(세션·타입 세션 레벨·프리팹·확장 검사 — 폴더마다 `ListUnder` 수), snapshot 확인, FoundationTests `HostSettings_ProjectDirectoryAndUserData`. 리뷰 반영: 폴더 키 `viewKey`, 확장 `published` 표지, self-test 선택 경로, EditorTests 셸 알림·확장·모델 시험 | 22장 개정 7·9 |
| ST8a4 | 완료 — 견본 보기 이전: 본체 `AssetBrowserView`(뒤로·앞으로·경로·Settings, 가상 뿌리 All 아래 마운트 뿌리 트리, Filters·검색, 타일·목록 + 열 정렬, 바닥 줄 복수 서식), 행 `AssetBrowserAssetRow`·`AssetBrowserFolderRow`, 원본 둘, `AssetBrowserScrollPanel`, 모델 `Collect(AssetBrowserQuery)`(폴더 목록·검색·형식 필터 OR·Name/Type/Path 정렬·두 키 공간)·형식 칸(`TypeRegistry` 도구 이름, `AssetTypeIcons`), `PanelContext::types`, 에디터 아이콘 `Engine/Content/Editor/Icons`·`RegisterEditorImages`, Show Engine Content, revision 뒤 키로 폴더·이력·선택·스크롤 되찾기, UiFramework `ListView::ItemsPerLine`, 문구 `Loc("AssetBrowser.*")`. self-test(트리·보기 검사, 처음 상태 복원), snapshot 확인, EditorTests 모델 시험 셋 | 22장 개정 8·10·11 |
| ST8a5a | 완료 — EditorBackend 되돌리기 기록부: `AssetOperationHistory`(사용자 동작 하나 = 기록 하나 — 단계 목록·적용 수, 상한 100, 반대 목록 자리 먼저)·`AssetOperationGroup`(RAII 묶음)·세션 공개 조작 = Core + 기록, `Undo`·`Redo`(mode, 단계 전 id 검사 `StaleHandle`, 영구 실패는 그 단계만 뺌 `droppedStep`·빈 기록 `droppedRecord`), `Delete` peers(디스크 참조자가 모두 고른 것이면 같은 쓰기 구간에서 force), 보고 `recorded`·`staleRecord`. 시험 EditorTests `AssetOperationHistory_*` 6개. 리뷰 반영(cb769a14c·5fa042137) | 22장 개정 12·14·15 |
| ST8a5b | 완료 — AssetBrowser 조작 화면: 흐름 `AssetBrowserActions`(이름 검사 `ValidateName`·실패 갈래 `Classify`·메뉴 문구 `HistoryLabel`, 여러 항목은 묶음 하나 안에서 하나씩·실패에서 멈춤, 삭제는 참조자 먼저·편집 버리기 한 번, 수명 표지)·interface `AssetBrowserPrompter`·화면 쪽 `AssetBrowserDialogPrompter`(CustomDialog 삭제 확인, MessageDialog 편집 버리기·오류), 본체 단축키(F2·Delete·Ctrl+D·Ctrl+Z·Ctrl+Y·Ctrl+Shift+Z)·문맥 메뉴(항목·빈 자리)·행 이름 편집·조작 뒤 즉시 갱신(같은 revision 알림 건너뜀)·Arrange 끝 대기 동작, 모델 `FindViewKeyByPath`·`Revision`. 시험 EditorTests `AssetBrowserActions_*` 4개, self-test 조작 검사(메뉴 켜짐·F2·Escape), snapshot 확인 | 22장 개정 16 |
| ST8a5c | 완료 — Asset Browser 끌어 옮기기: UiFramework `ListView::SetOnRowDragDetected`(행 누름 끌기 감지, 여럿 고른 중 고른 항목 누름은 놓을 때 선택 — UE `STableRow`), 흐름 `AssetBrowserActions::CanMoveTo`·`MoveTo`(묶음 하나·실패에서 멈춤), 연산 `AssetDragOperation`(장식 확인·금지 아이콘), 폴더 트리 행·폴더 카드 놓을 곳(`AssetBrowserDropHint`), 22장 개정 17·19 — EngineTests `UiFramework_ListRowDragKeepsMultiSelection`, EditorTests `AssetBrowserActions_MoveTo`, self-test 끌기 판정, snapshot. 끌기 화면은 사람 확인 |
| ST8a6 | 완료 — UiDemo 견본 Content Browser 삭제(`Programs/UiDemo/Private/Gallery/ContentBrowser/` 약 5.7천 줄·견본 아이콘, 갤러리 탭·배치 파일·self-test Browser 검사 — UI 세션 합의, 옮길 확인 없음: EngineTests·다른 갤러리 검사가 덮음), UI 툴킷 15·16·26장 정리, 22장 개정 21 — UiDemo 빌드·self-test. ST8a 끝 |
| ST8c | 완료 — 임포트·재임포트 화면(23장 개정 9): ST8c1 공용 `ProductAssetImporters`·Core `AppendCleanNameComponent`·세션 `Import`·`Reimport`·`ImportStatus`·되돌리기 단계 Import, ST8c2 `DesktopDialogs`(Windows `IFileOpenDialog`), ST8c3 `AssetBrowserActions` 임포트 흐름(충돌 갈래·실패 목록), ST8c4a 시스템 모달 서비스(STD59), ST8c4b Import 단추·파일 열기·재임포트 메뉴, ST8c4c OS 끌어 놓기(Win64 DragEnter 경로·자산 판 놓을 곳·바닥줄 "Import N files"), ST8c4d self-test 프로젝트(STD58)와 놓기·undo·redo·reimport self-test. 진행 표시는 SP-AP3 대기. ST8c4b·c·d 리뷰는 리뷰어 한도로 대기 | 23장, 340d1a52a–cd1f11b2d |
| ST9a1 | 완료 — EditorBackend 편집 레벨 세션 `EditorLevelSession`(편집 World·`OpenLevel`·World 문서 등록·`EditCommands`·`WorldCommands`·세대·관찰자, 저장은 에셋 세션 쓰기 구간, dirty 닫기 Busy, `AssetPackageCloser` 겸함)·Actor 부착 판정 `CheckAttachActor`·`CheckDetachActor`·에셋 세션 `CreateLevel`(되돌리기 단계 Create) — EditorTests(24장 개정 2) |
| ST9a2a | 완료 — 창 호스트 `UiWindowSet::SetTitle`·`SetCloseGuard`(UI 툴킷 33.15절), 셸 `AssetOpenRegistry`(TypeId 키·토큰, `EditorShell::AssetOpeners`·`PanelContext::openers`)·`ShellLevels`(편집 레벨 세션 소유·closer, LevelAsset 여는 쪽, 창 제목 `Rocks Strata - <이름>*`, 저장 물음 Save·Don't Save·Cancel, 주 창 닫기 guard, File Save Current Level·Edit Undo·Redo — Ctrl+S·Z·Y 창 단위 명령, `PanelContext::levels`) — EditorTests(등록부 3)·UiWindowHost 창 시험 2·셸 self-test(레벨 없는 메뉴 상태·제목)·snapshot |
| ST9a2b | 완료 — Asset Browser 에셋 두 번 누르기 → 셸 여는 쪽(`PanelContext::openers`, 없으면 Info), 빈 자리·폴더 카드 문맥 메뉴 "New Level"(켜짐 = 임포트) → 흐름 `AssetBrowserActions::CreateLevel`(종류 `CreateLevel`, `<폴더>/NewLevel`) → 고르고 이름 편집 — EditorTests `AssetBrowserActions_CreateLevel`·Asset Browser self-check New Level(켜짐·만들기·여는 쪽·undo) |
| ST9a3 | 완료 — 새 기능 모듈 `LevelEditor`(`Engine/Source/Editor/LevelEditor`, 호스트 `StrataFeatureModules`·`DynamicModules`): 모델 `OutlinerModel`(열린 레벨 Actor, 루트 부착 계층, 키 = entityGuid 해시, Item Label·Type 정렬, 거르기 조상 보임), 행 `OutlinerRow`·원본 `OutlinerRowSource`, 본체 `OutlinerView`(검색·열 머리·트리·바닥 줄, 레벨 없으면 "No level is open", 레벨 세션·문서 관찰 → 프레임 타이머로 한 번 미룬 다시 만들기), 패널 `Outliner`(Tool Parts 오른쪽 0.22), 셸 배치 판 4, 셸이 레벨 재료를 독 영역보다 먼저 만듦 — EditorTests `OutlinerModel_*` 6개·self-test·snapshot |
| ST9a4a | 완료 — 공용 끌기 부품을 EditorFramework 공개 `DragDrop/`로 옮김(`EditorDragOperation` — 장식 글자·판정 아이콘·이유 글, `EditorDropHint`; Asset Browser가 씀), 흐름 `OutlinerActions`(이름 검사·Rename "Rename Actor"·Delete·Select·CheckAttach·CheckDetach·Attach "Attach actors"·Detach "Detach actors"), Actor `label` Edit + `WorldDocument::CheckEdit` 상한 — EditorTests `OutlinerActions_*` 6개·self-test |
| ST9a4b | 완료 — Outliner 화면 동작: 트리 선택 ↔ 문서 선택 집합 동기(되부름 막는 표지·거부면 되돌림·보이지 않는 선택 생략), 행 이름 `InlineEditableText`(다시 누름·F2·메뉴 — 검사 글·확정 Rename·실패면 되돌림), Delete 키·메뉴, `OutlinerDragOperation` 끌기(행 놓기 Attach·트리 빈 자리 Detach, UE `ValidateDrop` 판정 글), 문맥 메뉴 Rename·Delete·Undo·Redo, 본체 파일 셋(`OutlinerView`·`OutlinerViewEdit`·`OutlinerViewDrag`) — self-test·snapshot·EditorTests `Outliner*` 12개 |
| ST9a5 | 완료 — Outliner self-test(STD70 `OutlinerView::CheckLevelFlow`: 레벨 만들기·열기 → 빈 Actor 둘 + SceneComponent 루트 → 부착·이름·선택 양방향·지우기·Undo·저장·다시 열기·닫기), 루트 없는 Actor의 SceneComponent 추가가 루트를 둔다(17장 개정 20 `RootRecord` — UE `AddNewSubobject`), UiDemo 견본 Outliner 삭제(코드 190–193·204·255·283 은퇴) — EditorTests 전체·self-test·UiDemo self-test·snapshot |
| ST5c1 | 완료 — EditorFramework 공개 `Menus/` `MenuRegistry`(소유자 토큰 `MenuOwnerToken`·메뉴 등록·묶음·항목·동적 묶음, UE `FindInsertIndex` 자리 규칙·늦은 대상 기다림·없는 대상 Warning, 부모 합치기·고리 멈춤, 등록 전 확장, 다른 소유자 같은 이름 거부, `Fill`·`FillToolBar`·`CollectBarMenus`·`Outline`, revision·관찰자, 채우기 중 Busy·놓기 미룸) — EditorTests `MenuRegistry_*` 9 | 25장 |
| ST5c2 | 완료 — 셸 주 메뉴를 등록부로: `ShellMenus`가 셸 소유자로 `Shell.MainMenu`와 File(`FileLevel` 동적·`Exit`)·Edit(`EditHistory` 동적)·Window(`WindowPanels` 동적·`WindowLayout`)·Help(`HelpAbout`) 등록, `ShellMenuBar`가 Overlay host 안 `MenuBar`를 등록부에서 짓고 최상위 목록이 바뀌면 다음 프레임에 바꿔 넣음(가속키 다시 붙임), `EditorShell::Menus()`·`PanelContext::menus`, `BuildShellMenu` 없앰 — self-test STD83(막대 = 등록부, File 열기, Before `Exit` 항목 자리·놓기, 최상위 메뉴 더하기·놓기 다시 짓기), snapshot 같음 | 25장 |
| ST5c3 | 완료 — Outliner 문맥 메뉴 `LevelEditor.Outliner.ContextMenu`(`ActorEdit`·`History`)와 Asset Browser `AssetBrowser.ItemContextMenu`(`AssetFolder`·`AssetEdit`·`AssetReimport`·`AssetExplore`)·`AssetBrowser.AreaContextMenu`(`AssetHistory`·`AssetCreate`)를 모듈 소유자 동적 묶음으로 등록, 뷰가 문맥 객체(`MenuContextName`)로 `FillMenuSection`, Asset Browser 메뉴 코드를 `AssetBrowserViewMenus.cpp`로 — self-check 묶음 순서·메뉴 만들기, Outliner self-check가 채우는 중 Busy·놓기 미룸·명령 없음 Warning 확인 — ST5c 끝 | 25장 |
| ST5d1 | 완료 — 에디터 명령 등록부 `EditorCommands`(이름 붙은 셋 등록·`CommandSetToken`·관찰자, 바인딩 관리자 하나, 사용자 파일 `EditorKeyBindings.json` — 바뀜마다 원자 교체, 읽지 못하면 덮어쓰지 않음, 깨지면 rejected로 남김)와 `EditorShell::Commands()`, 셸 셋 `Strata.Generic`(Undo·Redo·Rename·Delete·Duplicate)·`Strata.MainFrame`(Save Current Level), `MenuFillContext::AddCommands` 여러 목록, `ShellLevels`가 셸 셋으로 창 명령 목록을 만듦, File Save Current Level 명령 항목 — EditorTests `EditorCommands_*` 6, self-test 명령 검사, snapshot 같음 | 26장 |
| ST5d2 | 완료 — Outliner·Asset Browser 범위 명령 목록(셸 Generic 셋을 매핑하고 본체 `OnKeyEvent`가 `Process` — 키 직접 비교 없앰, 재지정이 먹음), UiFramework `Application::LastInputUser`, `CommandMenuItems.h`(`CommandShortcut`·`CommandMenuAction`), `PanelContext::commands`, Outliner 문맥 메뉴 Rename·Delete 명령 항목, Asset Browser 메뉴 단축키를 바인딩에서, Redo 보조 Ctrl+Shift+Z 정정 — EngineTests `UiFramework_Commands*` 3, self-test 범위 목록 검사(Outliner Delete·Asset Browser Rename을 `Process`), snapshot 같음 | 26장 |
| ST5d3 | 완료 — 셸 패널 `KeyboardShortcuts`(Window 메뉴, 기본 배치 없음): `KeyboardShortcutsView`가 등록부 관찰자로 셋 전부의 `CommandBindingTable`을 짓고(이름 칸 300) 셋이 바뀌면 새 표로 바꿈(짓기 실패는 Error와 빈 패널), `ShellModuleName` 공유 — self-test(표 행·패널 글자·캡처 `KeyboardShortcuts.ppm`·시험 셋 등록/놓기 다시 짓기·Save 덮어쓰기를 표 칸·메뉴 단축키·`FindByChord`가 따름·`Serialize`→Reset All→`Deserialize` 왕복·Undo 충돌 조회·닫으면 본체 사라짐), snapshot 같음 | 26장 |
| ST5e1 | 완료 — 셸 주 창 알림 목록(루트 Overlay 맨 위, `Application::SetNotificationList`), EditorFramework 공개 `EditorNotifications`(목록 없으면 NotReady + Warning, Show Log 링크는 Output Log 패널 열기), `EditorShell::Notifications()`·`PanelContext::notifications` — EditorTests `EditorNotifications_*` 2, self-test(목록이 주 창에 달림·Add로 하나 늘어남·Show Log가 닫힌 Output Log를 엶), snapshot 같음 | 27장 |
| ST5e2 | 완료 — 사용자 파일 저장 실패 알림: `EditorCommandsListener::OnKeyBindingsSaved`(파일 쓰기 결과), 셸 `ShellFileNotices`(파일마다 `UserFileFailureNotice` — 처음 실패만 Fail 알림·오류 이름·Show Log, 성공이 막음을 풂), Window › Save Layout 결과 연결 — EditorTests(`EditorCommands_SaveResultReachesListeners`·`EditorNotifications_UserFileFailureNoticeOncePerFailureRun`), self-test(실패 둘에 알림 하나·성공 뒤 다시·배치 실패·Fail 상태), snapshot 같음 | 27장 |
| ST5e3 | 완료 — DesktopDialogs `ShowSaveFileDialog`·`ShowOpenDirectoryDialog`(Windows IFileSaveDialog·FOS_PICKFOLDERS, 그 밖 Unsupported + Warning), 열기 대화상자와 공용 Windows 도우미로 정리, 인자 검사 공용 — EngineTests `SaveFileDialog_*` 2(잘못된 필터·폴더 든 이름은 열지 않고 InvalidArgument), 대화상자는 사람 확인 | 27장 |
| ST5f1 | 완료 — Strata 호스트가 진행 hub를 켬(시작 화면 앞·셸 뒤 끔), 셸 `ShellProgress`가 프레임마다 스냅샷을 당겨 상태 표시줄 진행 영역(최상위 Background 작업이 3초를 넘기면 글 "+N more"·평균 막대, 모두 불확정이면 marquee)과 실패 알림(Failed·Abandoned — 남는 Fail 알림, Show Log·Dismiss)을 맞춤 — EditorTests `ProgressDisplayModel_*` 6, self-test(진짜 hub 작업 추적·실패 알림 하나·영역 글·막대, StatusBarProgress.ppm 캡처), snapshot 같음 | 28장 |
| ST5f2 | 완료 — 상태 표시줄 진행 영역을 누르면 위쪽에 펼침 목록(메뉴 바탕, 최상위 Background 작업마다 제목·문구·막대·Cancel)이 열리고, Cancel은 hub 취소 요청 뒤 꺼짐, 작업이 없으면 닫힘 — EditorTests `ProgressDisplayModel_*` 7, self-test(목록 줄·Cancel → token 취소·단추 꺼짐·Cancelled 뒤 닫힘·알림 없음, StatusBarProgressList.ppm 캡처) | 28장 |
| ST5f3 | 완료 — 최상위 Blocking 작업이 자기 modal 지연을 넘기면 주 창 위 모달 진행 창(UE SSlowTaskWidget — 폭 600, 주 글·백분율·주 막대, 첫 하위 작업 보조 글·막대, Cancel)이 열리고 작업이 끝나면 닫힘, 창 여닫기는 UiToolkit 프레임 갱신 hook(33.16절)에서 — EditorTests `ProgressDisplayModel_*` 9, UiWindowHost 시험(프레임 갱신), self-test(진행 창 열림·Cancel → token 취소·단추 꺼짐·Cancelled 뒤 닫힘·알림 없음, ProgressWindow.ppm 캡처) | 28장 |
| ST5f4 | 완료 — UI 스레드에서 도는 막는 작업도 진행 hub UI 펌프가 진행 창을 열고 그리며 Cancel을 받음(UiToolkit 33.17절 `UiWindowSet::PumpModalFrame` — 맨 위 모달만 입력·그리기, 막힌 창 입력 버림) — UiWindowHost 시험 2, self-test(Step 없이 펌프만으로 창 열림·Cancel·닫힘) | 28장 |
| ST5f5 | 완료 — Element Tree 패널(창 콤보·Refresh, 열 머리 Element·Visibility·Desired Size·Position·Size 트리, 고른 행 세부 — UE Widget Reflector 계층 탭)과 Open Element Tree 명령(Ctrl+Shift+W), UiToolkit 33.18절 `UiWindowSet::CollectWindows` — UiWindowHost 시험 1, self-test(명령으로 열기·주 창 루트·상태 표시줄 행·자기 본체 행·세부), ElementTree.ppm 캡처 | 28장 |
| ST5f6 | 완료 — Element Tree 고르기(Pick 단추 — 셸 창마다 입력 전처리기, Move는 강조·Down은 그 행을 골라 조상 펼침·스크롤, 고름 Up 소비, Esc 멈춤)와 고른 행 강조(UiToolkit 44장 `SetDebugHighlight`), UiToolkit 33.18절 3 소멸 중인 창은 창 목록에 없음 — UiWindowHost 시험 1, self-test(Move 강조·Down 고름·Up 소비·Esc·탭 닫기 강조 지움), ElementTreePick.ppm 캡처 | 28장 |
