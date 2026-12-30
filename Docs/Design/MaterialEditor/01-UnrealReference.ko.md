# 머티리얼 에디터(MaterialEditor) 설계

## 1. UE 5.8 Material Editor 구성

### 1.1 탭 배치(v17)

`ED/MaterialEditor/Private/MaterialEditorModes.cpp` 20–83행 `Standalone_MaterialEditor_Layout_v17`이다. 주 영역은 세로 분할이고, 그 안의 가로 분할(비율 0.9)이 기둥 셋이다.

| 자리 | 비율 | 탭(기본 상태) |
|---|---|---|
| 왼쪽 위 | 왼쪽 기둥 0.2 | Viewport(열림, 탭 줄 숨김) |
| 왼쪽 아래 | | Details(열림·앞), Preview Scene Settings(닫힘), Parameters(열림), Custom Primitive Data(닫힘), Layer Parameters(닫힘), Overview(열림) |
| 가운데 위 | 가운데 0.8, 그 안 0.8 | Graph(열림, 탭 줄 숨김) |
| 가운데 아래 | 그 안 0.2 | Platform Stats(닫힘), Stats(닫힘), Find Results(닫힘), Substrate(열림) |
| 오른쪽 | 0.2 | Palette·Named Reroutes(옆줄 탭 — 오른쪽, 폭 0.14, 접힌 채) |

- 탭 생성은 `MaterialEditor.cpp` 503–568행 `RegisterToolbarTab`이다(570행 `RegisterTabSpawners`는 이것과 문서 탭 관리자를 부른다). Window 메뉴 표시 이름은 Parameter Defaults 탭이 "Parameters"(541행), Material Overview 탭이 "Overview"(561행)다. 탭 머리 글자는 각각 "Parameters"(5742행), "Nodes Overview"(5803행)다.
- 아래 자리 둘째·첫째 탭은 `MaterialStats.cpp`가 만든다. 첫 탭(`GetGridStatsTabName`)은 표시 이름 "Platform Stats"(1473행)이고 플랫폼별 표(`MaterialStatsGrid`)다. 둘째 탭(`GetGridOldStatsTabName`)은 표시 이름 "Stats"(1484행)이고 메시지 목록(통계 줄·컴파일 오류·경고)이다.

### 1.2 툴바

`MaterialEditor.cpp` 2015–2130행 `RegisterToolBar`다. 에셋 묶음(Save·Browse — `AssetEditor.DefaultToolBar`, 모든 에셋 편집기 공통 — `AssetEditorToolkit.cpp` 1332행) 뒤에 이 순서로 묶음을 더한다.

| 묶음 | 항목 |
|---|---|
| MaterialTools | Apply, Search(Ctrl+F — FindInMaterial), Home(CameraHome), Hierarchy(콤보 — 이 머티리얼을 쓰는 인스턴스 목록), Live Update(콤보 — Preview Material·Realtime Nodes·All Node Previews) |
| Graph | Clean Graph(콤보 2075행 — Clean Up·Hide Unconnected Pins·Fixup mismatched samplers, 명령 이름 `MaterialEditorActions.cpp` 46–47행), Preview State(콤보 — 품질·기능 수준·static switch), Hide Unrelated(토글), Hide Unrelated Nodes Options(콤보) |
| Stats | Stats(토글 — `ToggleMaterialStats`, Stats 탭), Platform Stats(토글 — `TogglePlatformStats`, Platform Stats 탭)(2124–2125행) |

- 명령 정의는 `MaterialEditorActions.cpp`(52–53행)다. Stats 토글은 `FMaterialStats::ToggleOldStats`, Platform Stats 토글은 `ToggleStats`다(`MaterialStats.cpp` 520–530행, 열기·닫기 615–645행).
- 컴파일 오류가 생기면 Stats 탭이 저절로 열린다(`MaterialEditor.cpp` 3148·3183행 `bForceDisplay`).

### 1.3 창 메뉴 막대

에셋 편집기 창(따로 뜬 창)의 메뉴 막대와 상태 표시줄은 `ED/UnrealEd/Private/Toolkits/SStandaloneAssetEditorToolkitHost.cpp`가 만든다. 메뉴 막대는 MainFrame 메뉴(File·Edit·Window·Tools·Help)에 Asset 메뉴를 Edit 뒤에 끼운 것이다(155–171행). 상태 표시줄도 창마다 만든다(200행 — Content Drawer·Output Log 서랍). `AssetEditorToolkit.cpp` 1346행 `MainMenuSubmenus`는 읽기 전용 모드의 허용 목록이고 순서는 같다.

- File: Save(1225행)·Save As(1226행)
- Asset: Find in Content Browser(1252행)·Reimport
- Window: 닫은 탭을 다시 여는 탭 목록(탭 생성기 묶음)
- Help: 문서(1294행)

### 1.4 명령

`ED/MaterialEditor/Private/MaterialEditorActions.cpp` 31–107행이다. 그래프 공통 명령(정렬·주석 C·곧게 펴기 등)은 GraphEditor 셋이다(NodeGraph 11.4.9절). 이 문서가 다루는 머티리얼 전용 명령은 아래와 같다.

- **편집기:** Apply, Search(Ctrl+F), Home, Clean Up, Hide Unconnected Pins, Preview Material, Realtime Nodes, All Node Previews, Stats, Platform Stats, Hide Unrelated.
- **Home(`RecenterEditor`, 2501–2553행):**
  - 머티리얼이면 결과 노드로 `JumpToNode`한다.
  - 함수면 마지막으로 미리 본 출력으로, 그런 출력이 없으면 첫 출력으로 간다.
  - 갈 노드가 없으면 보기 중심을 원점에 두고 배율은 그대로 둔다.
- **미리보기 모양:** 1.6절 viewport 툴바에 있다.
- **노드:**
  - 미리보기: Start/Stop Previewing Node, Preview Hovered Node(Shift+Space), Enable/Disable Realtime Preview, Force Refresh Previews(Space)
  - 변환: Convert to Parameter·Constant·Texture Object·Texture Sample, Promote to Double·Float
  - 그 밖: Select Downstream/Upstream Nodes, Add/Remove Favorites, Create ComponentMask Node(Shift+C)
- **핀:** Promote to Parameter, Reset Pin to Default Value, Delete Pin.
- **이름 있는 재경유:** Select Declaration·Usages, Create Usage, Convert to·from Named Reroute.
- **키 눌러 노드 만들기:** 키를 누른 채 그래프를 누르면 그 자리에 노드가 생긴다(`BaseEditorPerProjectUserSettings.ini` `[MaterialEditorSpawnNodes]` — 예: 1 상수, 2 Constant2Vector, T 텍스처 샘플, M 곱하기).

### 1.5 탭별 내용

- **Details(`OnSelectedNodesChanged`, 8439–8481행):**
  - 선택이 없으면 편집 객체(머티리얼, 함수면 함수)다.
  - 노드는 그 식(`UMaterialExpression`), 주석은 주석 식이다. 결과 노드 등 그 밖은 편집 객체다.
  - 여럿이면 고른 객체들을 모두 넘긴다(`SetObjects`). 식 종류가 섞이면 공통 기반 `UMaterialExpression`의 보이는 속성만 남는다. 그것은 `Desc`(노드 설명 — 말풍선 글) 하나다(`MaterialExpression.h` 194행). 말풍선 보임 `bCommentBubbleVisible`(211행)은 편집 속성이 아니라 보이지 않는다.
  - 고를 때마다 Details 탭을 앞으로 가져온다(`FocusDetailsPanel`).
  - 주석의 색·글자 크기·묶음 이동·말풍선도 여기서 고친다.
- **Viewport:** 1.6절.
- **Palette:**
  - 머티리얼 식과 함수 목록(분류 콤보·검색)이다. 끌어 놓아 노드를 만든다.
  - 주석 항목은 늘 "New Comment"다. Palette는 그래프 없이 질의하므로 "Create Comment from Selection"이 되지 않는다(`ED/UnrealEd/Private/MaterialGraphSchema.cpp` 1097–1109행 — 선택이 있는 그래프 메뉴에서만 그 이름).
- **Platform Stats:** 플랫폼·품질별 표다(`MaterialStatsGrid.cpp`). 행은 Vertex·Pixel·Compute Shader 명령 수, Samplers, Interpolators, Texture Lookups(Est.), VT Lookups·Stacks(Est.), Shader Count, Preshader Count, "Large World Coordinate Usages (Est.)"(465행)다.
- **Stats:** 메시지 목록(`MessageLog` listing)이다. 통계 줄(명령 수 등)과 컴파일 오류·경고가 들고, 오류 줄을 고르면 그 노드로 간다.
- **Find Results:** 노드 제목·주석·값 검색 결과다. 고르면 그 노드로 간다(Ctrl+F).
- **Parameters:** 파라미터 노드의 기본값을 묶음별로 모아 고친다.
- **Overview(`SMaterialExpressionsOverviewPanel`):** 텍스처(공유 샘플러)별 참조 수 표다(열 Name·Reference Count, 중복 표시). 줄을 누르면 그 텍스처 샘플 노드가 Details에 뜬다(`SMaterialExpressionsOverviewWidget.cpp` 163–194행).

### 1.6 Viewport

Viewport 탭은 그림 셋을 겹친다(`MaterialEditor.cpp` 5607–5640행 `SpawnTab_Preview`).

- 3D 미리보기(`SMaterialEditor3DPreviewViewport`)
- UI 미리보기: 머티리얼 도메인이 UI면 3D 대신 보인다.
- 오른쪽 아래 "Shaders: N" 알림 상자(`SNotificationBackground`, 여백 8 — 5622–5636행): 활성 플랫폼에서 이 머티리얼의 셰이더 총수다(`FShaderPlatformSettings::GetShaderCountText` — `MaterialStats.cpp` 155–205행). 머티리얼 함수면 숨긴다(5640행).

viewport 툴바(`SMaterialEditorViewport.cpp` 1153–1171행)는 오른쪽에 Camera·View Modes·Performance and Scalability(Realtime 포함)·Preview Scene을 둔다.

미리보기 모양 묶음(`MaterialEditorViewportToolbarSections.cpp` 108–133행):

- 순서: Sphere·Cylinder·Plane·Cube·ShaderBall
- 뒤에 "Static Mesh in Content Browser"(선택한 메시)와 "Mesh material slots to use when previewing material"이 붙는다.
- 배경(Background) 토글은 툴바에 없다(명령만 있다).

노드 미리보기(Start Previewing Node)를 걸면 그 노드 출력을 보인다.

### 1.7 그래프 노드

- 머티리얼 노드(`SGraphNodeMaterialBase`)는 제목 아래 핀 열 둘과 노드 미리보기 그림(펼침 화살표로 여닫음)이다.
- 결과 노드(`UMaterialGraphNode_Root`)는 머티리얼 속성(Base Color 등) 입력만 있고 지울 수 없다.
- 연결선 색(`MaterialGraphConnectionDrawingPolicy.cpp` 128–205행 `DetermineWiringStyle`):
  - 기본은 핀 종류와 상관없이 흰색이다(`ActivePinColor` — `MaterialGraphSchema.cpp` 292행 `FLinearColor::White`).
  - 비활성 입력·끈 노드·Hide Unrelated로 가린 노드에 닿은 선은 `InactivePinColor`(0.05 회색)다.
  - exec 핀 선은 exec 색·exec 두께, Substrate 핀 선은 Substrate 색이다.
  - 새 번역기 표시(MaterialInsights)가 켜지면 값 타입 색이다(Rocks는 쓰지 않는다).
- 그래프 공통 동작(선택·끌기·연결·메뉴·정렬·주석)은 NodeGraph 11장이 정한다.

### 1.8 편집 대상과 Apply

- UE는 원본 머티리얼의 미리보기 사본(transient `Material`)을 편집한다.
- Apply는 사본을 원본에 옮기고 다시 컴파일한다.
- 고친 뒤 Apply 없이 창을 닫으면 원본에 적용할지 묻는다.
- Rocks의 차이는 2.3절에 적는다.
