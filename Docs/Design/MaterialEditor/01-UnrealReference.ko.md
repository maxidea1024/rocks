# 머티리얼 에디터(MaterialEditor) 설계

## 1. UE 5.8 Material Editor 구성

### 1.1 탭 배치(v17)

`ED/MaterialEditor/Private/MaterialEditorModes.cpp` 20–83행 `Standalone_MaterialEditor_Layout_v17`이다. 주 영역은 세로 분할이고, 그 안의 가로 분할(비율 0.9)이 기둥 셋이다.

| 자리 | 비율 | 탭(기본 상태) |
|---|---|---|
| 왼쪽 위 | 왼쪽 기둥 0.2 | Viewport(열림, 탭 줄 숨김) |
| 왼쪽 아래 | | Details(열림·앞), Preview Scene Settings(닫힘), Parameter Defaults(열림), Custom Primitive Data(닫힘), Layer Parameters(닫힘), Material Overview(열림) |
| 가운데 위 | 가운데 0.8, 그 안 0.8 | Graph(열림, 탭 줄 숨김) |
| 가운데 아래 | 그 안 0.2 | Stats(닫힘), Old Stats(닫힘), Find Results(닫힘), Substrate(열림) |
| 오른쪽 | 0.2 | Palette·Named Reroutes(옆줄 탭 — 오른쪽, 폭 0.14, 접힌 채) |

탭 생성은 `MaterialEditor.cpp` 510–560행 `RegisterTabSpawners`다. Stats·Platform Stats는 툴바 토글로 연다(같은 파일 52–53행 명령).

### 1.2 툴바

`MaterialEditor.cpp` 2015–2130행 `RegisterToolBar`다. 에셋 묶음(Save·Browse — `AssetEditor.DefaultToolBar`, 모든 에셋 편집기 공통) 뒤에 이 순서로 묶음을 더한다.

| 묶음 | 항목 |
|---|---|
| MaterialTools | Apply, Search(Ctrl+F — FindInMaterial), Home(CameraHome), Hierarchy(콤보 — 이 머티리얼을 쓰는 인스턴스 목록), Live Update(콤보 — Preview Material·Realtime Nodes·All Node Previews) |
| Graph | Clean Up(콤보 — Clean Up Unused·Hide Unconnected Pins·Fixup Mismatched Samplers), Preview State(콤보 — 품질·기능 수준·static switch), Hide Unrelated(토글), Hide Unrelated Nodes Options(콤보) |
| Stats | Stats(토글), Platform Stats(토글) |

### 1.3 명령

`ED/MaterialEditor/Private/MaterialEditorActions.cpp` 31–107행이다. 그래프 공통 명령(정렬·주석 C·곧게 펴기 등)은 GraphEditor 셋이다(NodeGraph 11.4.9절). 머티리얼 전용 명령 가운데 이 문서가 다루는 것:

- Apply, Search(Ctrl+F), Home, Clean Up, Hide Unconnected Pins, Preview Material, Realtime Nodes, All Node Previews, Stats, Platform Stats, Hide Unrelated.
- 미리보기 모양 라디오: Cylinder·Sphere·Plane·Cube·ShaderBall·Mesh(에셋 브라우저 선택), Background 토글.
- 노드: Start/Stop Previewing Node, Preview Hovered Node(Shift+Space), Enable/Disable Realtime Preview, Convert to Parameter·Constant·Texture Object·Texture Sample, Promote to Double·Float, Select Downstream/Upstream Nodes, Add/Remove Favorites, Force Refresh Previews(Space), Create ComponentMask Node(Shift+C).
- 핀: Promote to Parameter, Reset Pin to Default Value, Delete Pin.
- 이름 있는 재경유: Select Declaration·Usages, Create Usage, Convert to·from Named Reroute.

### 1.4 탭별 내용

- **Details.** 선택이 없으면 머티리얼(함수면 함수) 객체, 노드면 그 머티리얼 식(`UMaterialExpression`), 주석이면 주석 식, 결과 노드 등 그 밖은 머티리얼이다. 여럿이면 여러 객체 공통 속성이다(`MaterialEditor.cpp` 8439–8480행 `OnSelectedNodesChanged`). 주석의 색·글자 크기·묶음 이동·말풍선은 여기서 고친다.
- **Viewport.** 미리보기 메시에 이 머티리얼을 입혀 그린다. 모양 단추·배경 토글·실시간 토글이 viewport 툴바에 있다. 노드 미리보기(Start Previewing Node)를 걸면 그 노드 출력을 보인다.
- **Palette.** 머티리얼 식과 함수 목록(분류·검색), 끌어 놓아 노드를 만든다. "New Comment"(선택이 있으면 "Create Comment from Selection")도 있다(`ED/UnrealEd/Private/MaterialGraphSchema.cpp` 1097–1109행).
- **Stats.** 플랫폼·품질별 표(`MaterialStatsGrid.cpp` — Vertex·Pixel·Compute Shader 명령 수, Samplers, Interpolators, Texture Lookups(Est.), VT Lookups·Stacks(Est.), Shader Count, Preshader Count, LWC Usages(Est.))와 컴파일 오류·경고 목록이다.
- **Find Results.** 노드 제목·주석·값 검색 결과, 고르면 그 노드로 간다(Ctrl+F).
- **Parameter Defaults.** 파라미터 노드의 기본값을 묶음별로 모아 고친다.
- **Material Overview.** 함수 호출·파라미터 묶음 등 머티리얼 구조 요약이다.

### 1.5 그래프 노드

- 머티리얼 노드(`SGraphNodeMaterialBase`)는 제목 아래 핀 열 둘과 노드 미리보기 그림(펼침 화살표로 여닫음)이다.
- 결과 노드(`UMaterialGraphNode_Root`)는 머티리얼 속성(Base Color 등) 입력만 있고 지울 수 없다.
- 그래프 공통 동작(선택·끌기·연결·메뉴·정렬·주석)은 NodeGraph 11장이 정한다.
