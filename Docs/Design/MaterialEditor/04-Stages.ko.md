# 머티리얼 에디터(MaterialEditor) 설계

## 4. 단계

### 4.1 단계 표

단계마다 이 문서에 세부를 먼저 더하고(스펙 먼저), 리뷰어 하나를 거쳐 구현한다. 화면 단계는 push 전에 캡처를 직접 본다.

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| ME0 | 그래프 화면 시각 정돈(3장 — MEG1–MEG8, 3.3절 새 필드·그리기·배치·노드 hover, 3.4절 NodeGraph 결정 개정) | — | GraphView 시험 통과(기대값을 상수에서 계산), 갤러리 캡처를 레퍼런스와 나란히 직접 확인 |
| ME1 | 편집기 틀: `EditorMaterial` 모듈과 종류 등록(MED1), 공개 에셋 편집기 host(MED1a), GraphEditing 소유(MED1b), 창(MED2)·창 메뉴 막대(MED2a), 독 영역 기본 배치와 탭 줄 숨김(MED3 — 이 단계의 탭은 Viewport·Details·Graph), 창 상태 표시줄(4.4절), 툴바(Save·Browse·Home·Auto Arrange·연결선 모양), Graph 탭(MED5), Details(머티리얼 에셋 객체), Viewport 막힘 글(MED10), 저장과 참조 맞춤(MED11 — `AssetEditing` 저장 전 hook 표), 열기 실패(MED12), 새 머티리얼(MED13), `/Engine` 시험 머티리얼·텍스처 원본과 임포트(편집기 전용 콘텐츠 — 게임 쿠킹 제외) | — (ME0과 나란히 할 수 있다) | Asset Browser에서 머티리얼을 두 번 누르거나 Edit 메뉴로 열면 이 창이 열린다. 새로 만들기로 결과 노드 하나짜리 머티리얼이 생긴다. `/Game`에서 그래프를 고치고 Save → 창 닫기 → 다시 열기에서 같다. undo 하나. Window 메뉴로 닫은 탭을 다시 연다. 2.2절 시험. 캡처 직접 확인 |
| ME2 | 노드 대리 객체(7장 — ME2a–ME2d), Details 고르기 규칙(MED6 — 노드·같은 종류 여럿·섞인 여럿·결과 노드, 고를 때 Details 앞으로)과 노드 속성 고치기(`SetNodeProperties` 명령 하나) | ME1 | Details에서 상수 값을 바꾸면 노드 핀 표시·문서가 바뀌고 undo 하나로 돌아간다. 섞인 선택은 Desc만 보인다 |
| NG6b | 주석(NodeGraph 11.4.9절) — C 키·크기 조절·묶음 이동·이름 바꾸기, Details에서 주석 속성 | ME2 | NodeGraph NG6b 시험, 머티리얼 창에서 주석 만들기·색 바꾸기 캡처 |
| ME3 | [9장](09-Palette.ko.md). 옆줄 탭(UE `SSidebar` — Strata UD4에서 끝), Palette 옆줄 탭(MED7 — 분류 콤보, NodeGraph NG6e를 여기서 한다), 새 노드 초기 배열 원소(MaterialSystem E15), 키 눌러 노드 만들기(1.4절), Paste Here | NG6b | 분류·검색·끌어 놓기·키 누름으로 노드가 생기고 undo 하나. Custom·Operator·Switch 노드의 첫 배열 원소가 UE와 같다 |
| ME4 | Find Results 탭과 Search(Ctrl+F — MED9), 숫자 키 보기 북마크(NodeGraph NG6d 북마크·찾기를 여기서 한다) | ME3 | 제목·주석·값 검색, 결과를 고르면 그 노드로 건너뜀, 북마크 저장·건너뛰기 |
| ME5 | [11장](11-Stats.ko.md). 번역과 진단: 편집 중 그래프를 쿠킹과 같은 함수로 번역, Stats 탭(가운데 아래 자리 — MED3)과 Stats 토글, 진단(E4)을 노드 표지와 Stats 탭 목록에, IR 통계(E9)를 Stats 통계 줄로(MED8), 오류 때 Stats 저절로 열기, 셰이더 컴파일 오류 | ME4 | 오류 그래프에서 표지·목록이 보이고 고르면 그 노드로 감, 고치면 사라짐, 통계 값이 IR 시험 기대값과 같음 |
| ME6 | [12장](12-ApplyAndLiveUpdate.ko.md)(ME6a–ME6e). Apply와 Live Update 콤보, Viewport의 남은 부분(MED10 — "Shaders: N", 툴바의 빠진 묶음, UI 미리보기), Preview Scene Settings 탭, 노드 미리보기(E7) | ME5 | 12.3절 |
| ME7 | [13장](13-GraphToolsAndTabs.ko.md)(ME7a–ME7d3). Parameters·Overview 탭(Overview = 텍스처별 참조 수 표), Hide Unrelated 토글과 옵션 콤보, Clean Graph 콤보(Clean Up·Hide Unconnected Pins·Fixup mismatched samplers), Hide Unrelated로 가린 노드의 선 색(UE `InactivePinColor`), Overview 줄을 누르면 그 노드를 Details에, 노드 변환(Convert to Parameter·Constant·Texture Object·Sample, Promote to Double·Float), Use Current Texture(Asset Browser 선택), Favorites, Named Reroutes 탭 | ME6 | 명령마다 UE와 같은 결과·undo 하나 |
| ME8 | [14장](14-PlatformStats.ko.md)(ME8a–ME8d). Platform Stats 탭과 토글, Preview State 콤보, 생성 원문 보기(E8), 형식별 명령 수 | ME7, ShaderCompiler 결과 | 표 값이 컴파일 결과와 같음 |
| ME9 | [15장](15-InstancesAndFunctions.ko.md)(ME9a–ME9g). Material Function·Material Instance 편집기(같은 모듈), Hierarchy 콤보(이 머티리얼을 쓰는 인스턴스 목록) | ME8 | 함수 열기·편집·저장, 인스턴스 파라미터 override·reset, Hierarchy로 인스턴스 열기 |

- NodeGraph NG6c(연결선 편집 — Break Link 포함)·NG6f(격자 색인·측정)는 ME4 뒤 ME5 앞에 한다.
- NG7(diff·접기 화면 — 머티리얼 Diff 포함)은 ME7 뒤다.
- 이 순서는 NodeGraph 11.4.9절의 NG6b–NG6f 순서를 바꾼다. NodeGraph 문서에 같은 순서로 개정한다(ME0 착수 때 3.4절 개정과 함께).

### 4.1a UE 탭마다 들어가는 단계

UE 머티리얼 에디터의 탭은 모두 구현한다(사용자 확정, 2026-12-24 — 순서는 4.1절 그대로). 아래 단계는 그 탭이 제자리(1.1절)에 있고 Window 메뉴로 여닫을 수 있어야 끝난다.

| UE 탭 | 자리 | 단계 |
|---|---|---|
| Palette | 오른쪽 옆줄 | ME3 |
| Find Results | 가운데 아래 | ME4 |
| Stats | 가운데 아래(열린 채 시작) | ME5 |
| Preview Scene Settings | 왼쪽 아래 | ME6 |
| Parameters·Overview | 왼쪽 아래 | ME7 |
| Custom Primitive Data | 왼쪽 아래 | ME7 |
| Named Reroutes | 오른쪽 옆줄 | ME7 |
| Platform Stats | 가운데 아래 | ME8 |
| Layer Parameters | 왼쪽 아래 | ME9(Layer Stack 편집과 함께) |
| Substrate | 가운데 아래 | LayeredSurface 편집 단계 |

### 4.2 선행·막힘

- **ME1 선행:** 모두 ME1 안에서 먼저 한다.
  - 공개 에셋 편집기 host(MED1a)
  - GraphEditing 소유(MED1b)
  - DockManager 탭 줄 숨김
  - 새 머티리얼(MED13)
  - `/Game` 저장 왕복 self-test(`PrepareSelfTestProject`)
  - 창 메뉴 막대(MED2a)와 창마다 Window 메뉴 탭 목록 채우기
  - `AssetEditing::Save` 타입별 저장 전 hook 표(MED11)
  - 에셋 편집기 창 상태 표시줄(4.4절)
  - `/Engine` 시험 머티리얼 콘텐츠 쿠킹
- **ME2 선행:** 없다. Inspector struct 값 대상 대신 대리 객체를 쓴다(7장 MED19).
- **ME2 요구 사항(지형 14.6.3절):** 배열 원소에 `id`가 있는 노드 속성(`Terrain.LayerBlend` 등)은 원소를 더하거나 복제할 때 새 `id`를 준다. 핀 키가 `id`로 만들어지므로 그대로 복제하면 핀 계산이 실패한다. `Terrain.GrassOutput`은 이름을 유일하게 만든다(UE `ValidateInputName`: 비면 "Input", 겹치면 번호). `Terrain.PhysicalMaterialOutput`의 핀은 물리 재질 에셋의 이름으로 보여 준다. 구현: 7.7절.
- **ME3 선행:** 없다. 옆줄 탭은 Strata UD4에서 끝났고, MaterialSystem E15는 ME3a가 한다.
- **MS5**의 미리보기(E5–E7)는 이 문서의 11·12장이 채운다. `PreviewSession`·`CompileCoordinator`를 따로 만들지 않는다(MED32).
- **Strata ST9b**(`EditorViewport` — 장면 그리기)는 렌더 세션 몫이다(SP-RN1·SP-RN3).
  - ME1에서 Viewport 탭 자리를 만들고 렌더 세션에 요청을 남긴다.
  - 그때까지 탭은 막힌 사유를 보인다.
- **비동기 컴파일 기다림(ME5·ME6):** 컴파일 완료 이벤트나 flush gate로 기다린다. 시간 대기(sleep·몇 프레임 돌리기)는 쓰지 않는다. 시험도 gate로 결정적으로 단언한다.
- ME0–ME4는 바깥 막힘이 없다.

### 4.3 화면 확인

- 단계마다 Strata self-test가 머티리얼 창 캡처를 남긴다(`MaterialEditor*.ppm`).
  - 열기·캡처는 `/Engine` 시험 머티리얼(결과 노드·상수·텍스처 샘플·곱하기 — 시험 콘텐츠로 더한다)이다.
  - 저장 왕복은 `/Game` 사본이다(2.2절).
- 캡처는 PNG로 바꿔 직접 본다(사람 확인 대신 — 사용자 결정). 레이아웃 비율·툴바 순서·그래프 모양·탭 이름을 UE 배치와 대조한다.
- 픽셀 판정은 `ShellPixelChecks`(Strata 16.14절)를 쓴다. 색 표본이 필요하면(선택 테두리 #44C0FF·열 바탕 둘) 색 표본 함수를 그 파일에 더한다.

### 4.4 에셋 편집기 창 상태 표시줄

- UE는 주요 탭(에셋 편집기)마다 상태 표시줄이 있다. Strata 20장 20.10절 10이 이 결정을 ST12 에셋 편집기 창 때로 미뤘다.
- 결정: UE처럼 에셋 편집기 창 아래에 상태 표시줄을 둔다. 구성은 주 창과 같다: 서랍 줄(Content Drawer·Output Log — 창마다 자기 서랍), 상태 글, 진행 영역, 상태 툴바(UE 에셋 편집기도 주 창과 같은 `SStatusBar` — `StatusBarSubsystem::MakeStatusBarWidget`, `SStatusBar.cpp` 607–632행). host(MED1a) 몫이다. 세부는 5.7절이다.
- ME1에서 구현한다(4.1절 ME1 행·4.2절 선행). 착수 때 20장 20.10절 10의 한계 항목을 먼저 개정한다(스펙 먼저). 근거: UE `SStandaloneAssetEditorToolkitHost.cpp` 200행(창마다 상태 표시줄).
