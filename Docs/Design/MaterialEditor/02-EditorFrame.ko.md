# 머티리얼 에디터(MaterialEditor) 설계

## 2. 편집기 틀

결정은 모두 권장안이다. UE와 다른 점은 2.3절에 모은다.

### 2.1 결정

- **MED1 모듈.** `Engine/Source/Editor/EditorMaterial`(Strata 9장 묶음 F 이름). 의존은 EditorFramework·EditorBackend·GraphView·Inspector·ToolElements·Material·MaterialSchema·MaterialCompiler다. 모듈 시작에서 머티리얼 종류의 여는 함수를 건다.
  - 셸 `ShellAssetKinds`가 이미 `Material` 종류를 여는 함수 없이 등록한다. `AssetKindRegistry`에 등록된 종류에 여는 함수를 다는 `SetOpener(TypeId, AssetOpener&&, ModuleLease)`를 더한다(이미 있으면 AlreadyExists, 모듈을 내리면 토큰이 뗀다). 지금 대체 여는 쪽(일반 Details 창)은 머티리얼에서 물러난다.
  - Material Function·Material Instance 편집기는 같은 모듈의 뒤 단계다(4장 ME9).
- **MED2 창.** 에셋마다 창 하나다. 주 창을 owner로 하는 비모달 창이고 최소화·최대화할 수 있다. 같은 에셋을 다시 열면 그 창을 앞으로 가져온다.
  - 첫 크기는 1600×900 논리 픽셀이고 주 창 가운데에 둔다. UE는 에셋 편집기를 주 창 탭이나 새 창으로 연다(`EAssetEditorOpenLocation`). 새 창 기본 크기는 UE `FTabManager::FallbackWindowSize` 1000×600(`TabManager.cpp` 27행)인데, 네 구역이 들어가지 않아 크게 잡는다(다른 점 — 기록).
  - 제목은 에셋 이름이고, dirty면 "*"를 붙인다(일반 에셋 창과 같음 — Strata 33장).
  - 창을 닫아도 패키지는 dirty 그대로 남는다(UE·Strata 33장과 같음). 나가기·프로젝트 바꾸기의 Save Content 물음이 다룬다.
- **MED3 탭 배치.** 창 내용은 툴바 한 줄 아래 독 영역(`ui::DockManager`) 하나다. 기본 배치는 UE v17(1.1절)과 같은 비율·같은 탭 순서다.
  - 왼쪽 기둥(0.2): 위 Viewport(탭 줄 숨김), 아래 Details(앞)·Parameter Defaults·Material Overview.
  - 가운데(0.8): 위 Graph(0.8, 탭 줄 숨김), 아래(0.2) Stats·Find Results.
  - 오른쪽: Palette 옆줄 탭.
  - UE의 Preview Scene Settings·Custom Primitive Data·Layer Parameters·Old Stats·Substrate·Named Reroutes 탭은 그 기능 단계에서 더한다(4장).
  - UE는 Stats 탭이 닫힌 채 시작하고 아래 자리에 Substrate가 열려 있다. 여기서는 Stats가 열린 채 시작한다(사용자 지시 "하단 통계" — 다른 점, 기록). Substrate 탭은 LayeredSurface 편집 단계다.
  - 배치는 에셋 편집기 배치 파일(Strata 20장 `LayoutFile` — ST12 자리)로 저장·복원한다. 배치 판이 다르거나 읽지 못하면 기본 배치이고, 그 원인은 Warning이다.
- **MED4 툴바.** 아이콘 툴바(`ui::ToolBarBuilder`, 글자 보임)다. 묶음과 순서는 UE와 같다(1.2절). 아이콘은 `Engine/Content/Editor/Icons/MaterialEditor/`에 새로 그린 SVG다.
  - 에셋: Save(Ctrl+S — `Strata.AssetEditor` Save), Browse(Asset Browser에서 이 에셋 보이기).
  - 머티리얼: Apply(4장 ME5), Search(Ctrl+F — Find Results 탭을 열고 검색 칸에 초점), Home(그래프 전체 보기 — GraphCanvas `FitAll`), Live Update 콤보(ME6).
  - 그래프: Clean Up 콤보(Clean Up Unused·Hide Unconnected Pins), Auto Arrange(Shift+Q — 다른 점, NodeGraph GD-V85), 연결선 모양 콤보(Curve·Line — 사용자 요구, NG5b4), Hide Unrelated(ME7).
  - 통계: Stats 토글(Stats 탭 여닫기).
  - 아직 기능이 없는 항목은 툴바에 넣지 않는다(꺼진 단추를 미리 두지 않는다 — 단계가 넣는다).
- **MED5 그래프 탭.** GraphView `GraphCanvas` 하나다. 모델은 `GraphSessionModel`(EditorBackend 그래프 세션 — 에셋 `graph`·`layout` 필드)이다.
  - 편집 명령은 캔버스 범위 명령 목록(Generic·GraphEditor 셋)이고, 창마다 Undo·Redo가 에셋 편집 기록부를 쓴다(Strata 33장 일반 에셋 창과 같음).
  - 시각 등록표는 MaterialSchema가 내는 도메인 시각(제목색 — 분류별)이다.
  - 진단 표지는 MaterialCompiler 진단(E4)이다(ME5).
- **MED6 Details.** Inspector 하나다(UE와 같은 고르기 규칙 — 1.4절).
  - 선택 없음·결과 노드: 머티리얼 에셋 객체(`graph`·`layout`처럼 그래프 화면이 고치는 필드는 숨긴다).
  - 노드: 그 노드 속성 struct(MaterialSchema 노드 정의의 리플렉션 struct — Record 바이트를 풀어 보이고, 고치면 `SetNodeProperties` 명령 하나로 다시 쓴다). 여럿이면 같은 종류끼리 공통 속성이고, 종류가 섞이면 공통 속성이 없어 비어 있다(UE 여러 객체 Details와 같음).
  - 주석: 주석 상자 속성(문구·색·글자 크기·묶음 이동·말풍선 — NodeGraph NG6b).
  - 고친 값은 그래프 명령 하나(undo 하나)다. 그래프 밖 머티리얼 속성은 에셋 편집 명령이다.
- **MED7 Palette.** NodeGraph NG6e의 palette Element(분류 나무·검색·끌어 놓기)다. 항목은 노드 생성 메뉴와 같은 질의(`CollectGraphActions`)이고, 맨 위에 New Comment다.
- **MED8 Stats.** 위 줄은 IR 통계(MaterialSystem E9 — 텍스처·샘플러·보간·상수 크기·값 수), 아래는 진단 목록(E4 — 심각도·문구·노드, 고르면 그 노드로 건너뜀)이다. 형식별 셰이더 명령 수(UE Vertex·Pixel Shader Instruction Count)는 컴파일 결과가 오면 채운다(ME5).
- **MED9 Find Results.** NodeGraph NG6d 찾기(제목·주석·핀 값)다. 결과를 고르면 그 노드로 건너뛰고 고른다(`JumpToNode`).
- **MED10 Viewport.** MaterialSystem MS5 PreviewSession(E6)과 Strata ST9b `EditorViewport`가 그리는 미리보기다. 모양 단추 Sphere·Cube·Plane·Cylinder(UE와 같은 순서), Background 토글, Realtime 토글이다. 둘이 없는 동안 탭은 막힌 사유 글("Preview needs the editor viewport (ST9b) and the material preview session (MS5).")을 보이고, 열 때 Info 로그를 남긴다(조용한 빈 칸 아님).
- **MED11 저장.** Save는 에셋 편집 세션 저장이다(Strata 33장). 그래프 화면 편집(위치·주석)도 에셋 `layout`에 들어가 dirty가 된다(UE와 같음). 저장은 번역을 기다리지 않는다(번역은 Apply·쿠킹 몫 — ME5).
- **MED12 열기 실패.** 패키지를 열지 못하거나 그래프 세션·모델을 만들지 못하면 창을 만들지 않고 Error 로그와 오류 대화상자다(여는 쪽 몫 — `AssetOpener` 계약). 그래프가 비면(결과 노드 없음) 그대로 연다. 결과 노드를 몰래 만들지 않는다. 진단(결과 노드 없음)이 Stats에 보인다.

### 2.2 시험

- EditorTests `MaterialEditor_*`: 여는 함수 등록·같은 에셋 다시 열기·창 제목 dirty 표시·기본 배치 탭 목록과 자리·툴바 항목 순서·Save로 패키지가 깨끗해짐·그래프 편집 undo 하나·Details 고르기 규칙(없음·노드·여럿·주석·결과 노드)·Details에서 고친 노드 속성이 그래프 명령 하나·열기 실패의 로그와 창 없음·배치 저장·복원.
- Strata self-test: `/Engine` 시험 머티리얼을 열어 캡처(`MaterialEditor.ppm`), 노드 하나를 옮기고 Save·닫기·다시 열기에서 자리가 같음, 캡처를 직접 본다.

### 2.3 UE와 다른 점(기록)

- 새 창 기본 크기 1600×900(UE 1000×600).
- Stats 탭이 열린 채 시작한다(UE는 닫힘, 아래 자리는 Substrate).
- 툴바에 Auto Arrange·연결선 모양이 있다(UE에 없는 기능).
- 기능이 없는 항목은 단계가 생길 때까지 툴바·탭에 없다.
