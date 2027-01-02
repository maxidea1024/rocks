## 42. 레벨 viewport 편집(ST9c 상세 설계)

상태: 개정 29(2027-01-03 — 오른쪽 메뉴 42.13절, STD464·STD465 — 구현, 빌드 전). 개정 27(2027-01-02 — 소켓 스냅의 세부, STD462). 개정 26(2027-01-02 — 정점 스냅의 세부, STD460·STD461). 개정 25(2027-01-02 — 표면·Actor 스냅과 배치의 세부, STD459). 개정 24(2027-01-02 — 값 글을 모든 끌기에, STD457·STD458). 개정 23(2027-01-02 — ST9c5 스냅 상세 42.11절, STD454–STD456). 개정 22(2027-01-01 — 모드에 묻는 것이 맞은 인스턴스의 번호도 줌, 42.9절 4). 개정 21(2026-12-25 — 클릭의 결과를 켜진 모드에 먼저 물음, 42.9절 4). 개정 20(2026-12-25 — `Actor::PickTarget`, 42.9절 4). 개정 19(2026-12-27 — 놓은 에셋을 최근 배치에 넣음, 42.10절 5). 개정 18(2026-12-26 — 42.9절 5 고른 actor의 모든 컴포넌트에 표시). 개정 17(2026-12-26 — ST9c4 self-test가 감쇠 선을 그린 장면 뒤에 캡처함, 42.10절 8). 개정 14–16(2026-12-25 — ST9c4 에셋 끌어 놓기 42.10절, STD349–STD353). 개정 13(2026-12-23 — 지형 picking과 Actor마다의 외곽선, 렌더 TNR1e). 개정 12(2026-12-22 — ST9c2c Parent 좌표계 42.8절 9, STD296·STD297). 개정 11(2026-12-22 — ST9c2b 끌기 가이드 42.8절 8, STD286·STD287). 개정 10(2026-12-22 — ST9c1b·c 구현: 42.9절 3–6 세부, 편집 요소(트리거 볼륨·화살표·billboard) 고르기와 모양 선 선택색, 셸 self-test가 실제 렌더로 클릭·사각형을 봄). 개정 9(2026-12-19 — Select 모드(Q) 42.8절 5·STD277, 사용자 보고 "선택 모드가 없다"). 개정 8(2026-12-19 — 42.9절 2 포인터 좌표는 물리 픽셀로 바로잡음). 개정 7(2026-12-19 — ST9c1 클릭·사각형 선택 상세 42.9절, STD255–STD258. 개정 6: 사각형 선택 STD254·SP-RN2a 사각형 요청. 개정 5: 42.8절 시작 크기 0 축 Offset·변환 불가 actor 시작 때 뺌·최소 크기 부호·창 자리 모르는 누름 삼킴. 개정 4: 42.8절 크기 끌기를 UE FromStart·Directional로 바로잡음, 쓰기는 SceneComponent 변환(절대 성분), 초점 순서·실패 취소·고리 깊이. 개정 3: 42.8절 겹침·여러 actor 크기·대상·Alt 보강. 개정 2: ST9c2 gizmo 상세 42.8절·STD250–STD253. 개정 1 초안: 범위·UE 확인·결정 STD240–STD249·단계 ST9c1–ST9c5·렌더 요청 SP-RN2a·SP-RN2b — 렌더 접수함). 단계마다 구현 전에 세부 절을 덧붙인다.

이 장은 [37장](37-LevelViewport.ko.md)(ST9b — 장면 화면·카메라·툴바)에 이어 레벨 viewport에서 **편집**을 한다. 사용자 보고(2026-12-18·19)가 범위를 정했다: "선택한 오브젝트 아웃라인도 없다", "viewport에서 클릭해도 선택이 안 된다", "기본 프리미티브 액터 만드는 메뉴도 없다"(Add 메뉴는 36장 PA2로 풀림). 범위는 다음과 같다.

- viewport 클릭 선택(picking)과 선택 외곽선
- 이동·회전·크기 gizmo
- viewport 편집 명령(Delete·Duplicate·Copy·Cut·Paste·Select All·선택 해제)과 오른쪽 클릭 문맥 메뉴
- Asset Browser에서 viewport로 끌어 놓기(36장 STD187 (3))
- Transform·Snapping 툴바(37장 STD196 `Left` 묶음)와 격자 맞춤

### 42.1 확인한 사실(UE 5.8)

경로 약어: **UEd/** = `Engine/Source/Editor/UnrealEd/Private`, **UEn/** = `Engine/Source/Runtime/Engine/Private`, **URn/** = `Engine/Source/Runtime/Renderer/Private`.

1. **클릭 선택 규칙**(UE 5.8 기본은 ITF 경로다 — `FEditorModeTools::UsesViewportITF()` 참(EditorModeManager.h 680행 `bViewportITF`), LevelEditor/Private/SLevelEditor.cpp 855–871행 `RegisterViewportInteractions`가 `ULevelViewportClickSelection`·`ULevelViewportClickContextMenu`·`ULevelViewportDoubleClick`을 건다. 처리는 LevelEditor/Private/ViewportInteractions/LevelViewportClickSelection.cpp `ProcessClick` 21–100행 → UEd/ViewportSelectionUtilities.cpp `ClickElement` 101–200행(맞은 요소 — actor hit proxy는 컴포넌트 요소를 주고 선택 집합이 actor로 올린다)·`ClickBackdrop` 866–925행(빈 곳)).
   - 왼쪽 클릭(수정키 없음): 모두 해제하고 그 actor만 고른다.
   - Ctrl+왼쪽 클릭: 그 actor 선택을 뒤집는다(토글). Ctrl이 Shift보다 먼저다.
   - Shift+왼쪽 클릭: 고르지 않은 actor면 더한다(이미 골랐으면 그대로).
   - 왼쪽 더블클릭: Secondary 방식으로 같은 처리다(단독 선택된 actor를 다시 더블클릭하면 컴포넌트를 고른다 — `ComponentElementLevelEditorSelectionCustomization`).
   - 오른쪽 클릭(Ctrl 없음, 왼쪽 버튼 안 누름): 그 actor가 선택에 없으면 모두 해제하고 고른 뒤 문맥 메뉴를 연다(Shift는 보지 않는다). 빈 곳 오른쪽 클릭은 **해제하지 않고** 메뉴만 연다.
   - 빈 곳 왼쪽 클릭: Ctrl이 없으면 모두 해제한다(Shift여도). Ctrl이면 그대로다.
   - 기록: 맞은 요소는 "Clicking on Elements"(왼쪽·오른쪽 모두), 빈 곳은 "Clicking Background"다. 많은 actor 경고 대화상자는 옛 `ClickActor` 몫이라 ITF 경로에는 없다.
2. **hit proxy**(UEn/UnrealClient.cpp `FViewport::GetHitProxy` 2045–2100행, `HitProxySize` 1541행 기본 5).
   - 클릭 자리 ±5 px(11×11, viewport 안으로 자름)의 hit proxy 지도를 읽는다.
   - 가운데 proxy를 먼저 잡고, 영역을 행 순서로 훑어 **우선순위가 더 높은** proxy가 있으면 그것으로 바꾼다(원근 `Priority`, 직교 `OrthoPriority` — gizmo·Foreground가 높다). 가운데가 비면 영역 안 첫 proxy가 잡힌다.
   - 지도는 별도 렌더(hit proxy pass — 각 primitive가 자기 proxy id 색으로 그린다)다. 클릭 때 지도가 낡았으면 그 자리에서 렌더하고 읽는다(동기).
3. **선택 외곽선**(URn/PostProcess/PostProcessSelectionOutline.cpp 452행, Shaders/Private/PostProcessSelectionOutline.usf 337행).
   - 에디터 view에서 선택된 primitive를 따로 깊이·stencil(`EditorPrimitivesStencil`)에 그린다. 전체 화면 pass가 stencil 경계(이웃 4방향 표본)를 찾아 테두리를 칠한다.
   - 보이는 테두리는 선택색 불투명이다. 장면에 가려진 테두리는 점무늬(`LowContrastPatternMask` — 0.2와 1 사이)로 흐리게 칠한다.
   - 안쪽 강조는 `SelectionHighlightIntensity`(기본 0 — BaseEditorPerProjectUserSettings.ini 469행)라 기본은 테두리만이다.
   - 선택색은 `GEngine->GetSelectionOutlineColor()`이고 기본은 에디터 스타일 `SelectionColor` 선형 (0.828, 0.364, 0.003)이다(UEd/Settings/EditorStyleClasses.cpp 39행). 하위 선택(부모가 선택된 자식 등)은 `SubduedSelectionOutlineColor`다.
4. **gizmo**. UE 5.8 기본은 새 TRS gizmo `UEditorTRSGizmo`다(EditorInteractiveToolsFramework — `UTransformGizmoEditorSettings::bUseEditorTRSGizmo = true`, `bUseExperimentalGizmo = true`, ini가 덮지 않는다). 옛 `FWidget`(UEd/UnrealWidgetRender.cpp)은 설정을 끌 때만 쓴다. 치수·색·끌기 값은 42.8절 1에 모았다.
   - 모드: 이동(W)·회전(E)·크기(R), Space로 차례 바꿈(`CycleTransformGizmos`), 좌표계 World·Local(Ctrl+\` — `CycleTransformGizmoCoordSystem`). UEd/EditorViewportCommands.cpp 155–198행.
   - 축 색: X·Y·Z는 축 표시와 같은 색(`AxisDisplayInfo::GetAxisColor`), 평면 손잡이는 그 평면 법선 축 색이다.
   - 크기: 화면 픽셀로 일정하다(요소 단위가 픽셀 × DPI 배율 × `GetSizeCoefficient` 1.5). 자리는 마지막으로 고른 actor의 pivot이다.
   - 잡기: 요소마다 화면 거리 판정(`PixelHitDistanceThreshold` — gizmo 스타일 15 px)이다. hit proxy를 쓰지 않는다.
6. **사각형(marquee) 선택**(ITF — EIT/Private/EditorDragTools/FrustumSelectInteraction.cpp·BoxSelectInteraction.cpp·MarqueeSelectInteraction.cpp, EIT/Private/Behaviors/ViewportClickDragBehavior.cpp. 옛 `FMouseDeltaTracker` 끌기 도구는 ITF면 바로 돌아간다 — MouseDeltaTracker.cpp 349–351행).
   - 시작: 누른 자리에서 곧은 거리 2 px를 넘게 끌 때다(`DragDistanceThreshold` 2). 원근은 **왼쪽+Ctrl+Alt**(Shift 선택 — `UFrustumSelectInteraction` 묶음) — 수정키 없는 왼쪽 끌기는 카메라 이동(37장)이다. 직교는 **왼쪽**(Shift 선택 — `UBoxSelectInteraction`, 직교일 때만 받는다).
   - 그림: 기본 `MarqueeSelectionMode=Crossing`(LevelEditorViewportSettings.h 582행)이라 흰 **점선** 사각형이다(`FCanvasDashedBoxItem` — 점 12·틈 6, 꼭짓점을 왼쪽 위로 맞춤, MarqueeSelectInteraction.cpp 32–66행). 실선은 Window 모드일 때만이다. hover 미리보기는 기본 꺼짐(`bEnableViewportHoverFeedback=False`).
   - 판정(원근): 기본 `bTransparentBoxSelection=False`라 **hit proxy 지도의 사각형**(`GetElementHandlesInRect` — 끝 픽셀 포함, viewport 안으로 자름)에 그려진 요소의 actor를 고른다(가려진 것은 안 골림). Crossing이라 일부만 걸려도 고른다.
   - 판정(직교): 사각형을 world 상자로 바꿔 actor 형상과 겹침을 CPU로 본다(가려진 것도 골림).
   - 적용: 수정키는 뗄 때 값이다(`InputState`). 원근은 Shift면 더하고 아니면 새 선택으로 바꾼다(빈 결과면 모두 해제 — Ctrl은 보지 않는다). 직교는 Ctrl이면 빼고(Shift보다 먼저), Shift면 더하고, 아니면 바꾼다. 기록 하나("Marquee Select").
7. **편집 명령**(GenericCommands — Delete·Duplicate(Ctrl+D)·Copy·Cut·Paste, LevelEditor `SelectAll`(Ctrl+A)·`SelectNone`(Esc)). Copy·Paste는 actor를 T3D 글로 클립보드에 쓴다. Duplicate는 Copy·Paste와 같은 길이다(`edactDuplicateSelected`). Alt+gizmo 끌기는 복제 끌기다.

### 42.2 Rocks 지금 상태

- **카메라 조작**은 37장 ST9b로 끝났다(오른쪽·가운데·Alt 끌기, 휠, F, 직교 끌기). 누른 뒤 끌지 않고 뗀 왼쪽·오른쪽 클릭은 **아무것도 하지 않는다**.
- **선택**은 문서 선택 `SelectionSet`과 편집 명령 `EditCommands::Select(header, SelectionEdit)`(Replace·Add·Toggle — 기록 "Select")이 있다. Outliner가 이것을 쓴다(29장 ST9a).
- **편집 단순 요소**: view 공급자가 view마다 선을 낸다(`SceneViewProvider::DrawSceneViewElements` → `SceneViewElements` — 37.14절 STD222). 렌더러 단순 요소에는 삼각형(`RenderSimpleTriangle` — RS13d1)도 있지만 `SceneViewElements`는 선만 받는다.
- **렌더러**: 장면 인스턴스(`RenderInstanceDesc` — flags·mesh·머티리얼)에 선택 표시도 hit proxy id도 없다. 편집 합성(PC9a)은 단순 요소만 그린다(Renderer 39장 RS13).
- **명령**: Generic 명령 셋에 Delete·Duplicate·Cut·Copy·Paste 정의와 단축키가 있다(셸). 레벨 편집기에는 Outliner의 삭제·이름 바꾸기·부모 바꾸기만 있다. actor Copy·Paste는 어디에도 없다. Duplicate는 [61장](61-DuplicateCommand.ko.md)이 넣는다.

### 42.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD240 | **클릭 규칙은 UE 그대로다**(42.1절 1 — UE 5.8 ITF `ClickElement`·`ClickBackdrop`, 개정 7). 끌기 문턱 안에서 누르고 뗀 왼쪽·오른쪽·더블클릭만 클릭이다. 카메라 끌기가 시작된 누름은 클릭이 아니다. 클릭 선택은 `EditCommands::Select` 기록 하나다(제목 UE "Clicking on Elements"·"Clicking Background") | 누르는 순간 고르기(끌기와 겹친다) | 확정(권장안) |
| STD241 | **picking은 GPU hit proxy다**(UE 방식 — 42.1절 2). 렌더러가 편집 view의 클릭 자리 11×11 영역에 장면 인스턴스 id를 그려 읽어 준다(SP-RN2a). 결과는 비동기다 — 클릭은 결과가 올 때 처리한다(같은 view의 다음 장면 프레임 — 시간에 기대지 않고 결과 도착으로). 그 사이 들어온 다른 클릭은 순서대로 처리한다 | CPU 광선·삼각형 판정(메시 CPU 사본이 필요하고 masked·skinned·지형·foliage가 UE와 달라진다), bounds만 판정(겹친 물체를 잘못 고른다) | 확정(권장안) |
| STD242 | **고르는 단위는 actor다**. 인스턴스 id → 컴포넌트 → 소유 actor로 올린다(UE `HActor`). 컴포넌트 선택·하위 선택은 뒤(UE도 기본은 actor다) | 컴포넌트를 바로 고르기 | 확정(권장안) |
| STD243 | **선택 외곽선은 렌더러 편집 pass다**(SP-RN2b — UE PostProcessSelectionOutline). 호스트가 선택된 actor의 장면 인스턴스에 편집 표시 flag를 단다. 색은 UE 기본 선택색 선형 (0.828, 0.364, 0.003), 가려진 테두리는 흐린 점무늬, 안쪽 강조 0(UE 기본) | 외곽선을 단순 요소 선으로 그리기(실루엣을 CPU에서 구할 수 없다), 강조 색으로 물체 칠하기(UE와 다르다) | 확정(권장안) |
| STD244 | **gizmo는 UE 5.8 TRS gizmo 모양을 편집 단순 요소(Foreground)로 그리고 CPU로 잡는다.** `SceneViewElements`에 삼각형을 더한다(렌더 경계 변경 없음 — RS13d1 삼각형). 잡기는 UE처럼 요소별 화면 거리 판정이다(UE TRS gizmo도 hit proxy를 쓰지 않는다). 우선순위는 gizmo가 actor보다 먼저다(클릭 자리가 gizmo에 닿으면 picking을 기다리지 않는다). 치수·색은 42.8절 | 옛 `FWidget` 모양(UE 5.8 기본이 아니다), gizmo도 hit proxy로 | 확정(권장안, 개정 2) |
| STD245 | **gizmo 끌기는 Transaction 하나다**(`BeginTransaction` → 걸음마다 actor마다 `SetProperty` → 놓을 때 `EndTransaction` — undo 하나, 제목 UE "Move Actors"·"Rotate Actors"·"Scale Actors"). 값이 actor마다 달라 한 값 끌기(`BeginInteractive`)는 맞지 않는다 — Inspector 회전 끌기와 같은 길이다. 움직이지 않고 놓으면 기록 없이 취소한다. Alt+끌기 복제는 [61장](61-DuplicateCommand.ko.md) 61.6절이다 | 한 값 끌기(actor마다 값이 달라 못 쓴다), 걸음마다 따로 기록(undo가 프레임마다 쌓인다) | 확정(권장안, 개정 2) |
| STD246 | **Copy·Paste 형식은 레벨 텍스트 조각이다**(UE T3D 대응 — 레벨 패키지 직렬화의 actor 단위 글, 클립보드 글). Duplicate는 메모리 그래프로 복제하며([59장](59-ActorDuplicate.ko.md), [61장](61-DuplicateCommand.ko.md)) 클립보드를 건드리지 않는다(UE는 클립보드를 쓴다 — 사용자 클립보드를 지우지 않는 쪽으로 다르게). Paste 자리는 UE처럼 원래 자리다 | 메모리 안 복사(다른 창·다른 레벨로 못 옮긴다), 이진 형식(클립보드 글이 아니다) | 확정(권장안) |
| STD247 | **문맥 메뉴는 UE 레벨 viewport 메뉴 순서의 첫 판이다**: actor 위 — Edit(Cut·Copy·Paste·Duplicate·Delete·Rename)·Select(Select All·Unselect All·Invert)·Transform(Snap to Floor는 뒤)·Browse to Asset·Edit Asset. 빈 곳 — Paste·Select All, Add(36장 배치 메뉴 그대로 — 자리는 클릭 광선이 닿은 곳, picking 깊이로) | 자체 순서 | 바뀜(STD464 — 42.13절) |
| STD248 | **Asset Browser 끌어 놓기**: 메시 에셋 → StaticMeshActor, 배치 목록 항목(36장) → 그 actor 타입. 자리는 커서 광선이 장면에 닿은 곳(SP-RN2a 깊이), 안 닿으면 37.7절 10 배치 거리 규칙. 끄는 동안 미리보기 actor는 뒤(UE는 미리보기를 띄운다 — 첫 판은 놓을 때 만든다) | 화면 가운데에 놓기 | 확정(권장안) |
| STD254 | **사각형 선택은 UE 기본 그대로 hit proxy 사각형이다**(42.1절 6, 개정 6). 시작 조건·흰 점선 테두리(UE 기본 Crossing — viewport UI 칠하기, 개정 7 STD255)·Shift 더하기·직교 Ctrl 빼기·기록 "Marquee Select"는 UE 그대로다. 판정은 SP-RN2a 사각형 결과(그려진 인스턴스 id 집합 → actor)다. 직교도 같은 사각형 결과로 판정한다(42.7절 9). 결과는 클릭처럼 비동기 — 뗄 때 요청하고 결과 도착 때 적용한다 | 원근도 CPU 절두체·bounds(UE 기본이 아니고 겹친 물체를 잘못 고른다), 사각형 선택을 미룸(사용자 보고 — 기본 기능) | 확정(권장안, 개정 6) |
| STD249 | **Snapping 툴바·격자 맞춤**은 UE 값이다: 이동 격자 1·5·10·50·100·500·1000·5000·10000 cm(기본 10, 켬), 회전 5·10·15·30·45·60·90·120°(기본 10, 켬), 크기 10·1·0.5·0.25·0.125·0.1·0.0625·0.03125(기본 0.25, 켬) — BaseEditorPerProjectUserSettings.ini 377–452행(`CurrentPosGridSize=2`·`CurrentRotGridSize=1`·`CurrentScalingGridSize=3`, 세 Enabled 모두 True). 2의 거듭제곱 격자·360 나눔 회전은 뒤. 값은 사용자 설정(Editor Preferences 저장 — 31장) | 자체 값 | 확정(권장안) |

### 42.4 렌더 요청(SP-RN2 — Renderer 문서의 새 장으로)

렌더 세션이 Renderer 문서에 설계를 쓰고 구현한다. 이 절은 Strata가 쓰는 계약이다.

1. **SP-RN2a picking.**
   - 요청: 편집 view(`ViewDesc::editorView`) 하나와 픽셀 점 하나, 요청 번호. 프레임 packet에 싣는다(그 프레임 view의 카메라로 판정 — 클릭 때 보던 화면과 같은 프레임).
   - 결과: 11×11 영역(viewport 안으로 자름)의 장면 인스턴스 id 지도와 가운데 픽셀의 장면 깊이(device z 또는 view 거리 cm — 정하는 쪽은 렌더). 결과는 다음 프레임 결과 통지로 돌아온다(요청 번호로 짝짓는다). 영역에서 고르는 규칙(42.1절 2 — 가운데 먼저, 비면 행 순서 첫 칸)은 Strata가 한다. 우선순위(gizmo)는 Strata CPU 몫이라 렌더 결과에는 없다.
   - 그리는 것: 불투명·masked 장면 인스턴스(masked 버림 포함 — UE hit proxy pass와 같다), 지형·skinned 포함. 투명은 UE처럼 그린다(편집에서 고를 수 있다). 숨긴 인스턴스는 그리지 않는다.
   - 사각형 요청(개정 6 — STD254): 점 대신 픽셀 사각형(min·max, viewport 안으로 자름, 크기 제한 없음)을 줄 수 있다. 결과는 사각형 안에 그려진 장면 인스턴스 id 집합(중복 없음, 순서 무관)이다. 클릭과 같은 hit proxy pass를 쓰고 한 프레임에 요청 여러 개(점·사각형 섞임)를 받는다.
   - 에디터 view가 아니거나 요청이 없으면 pass가 frame graph에 없다(비용 0).
2. **SP-RN2b 선택 외곽선.**
   - 호스트가 인스턴스 flag `RenderInstanceEditorSelected`(편집 표시 — 장면 상태, 인스턴스 갱신으로 켜고 끈다)와 `RenderInstanceEditorSubdued`(하위 선택색)를 단다.
   - 편집 view에서만 UE 42.1절 3대로 그린다: 선택 인스턴스의 깊이·stencil, 경계 4방향 표본, 보이는 테두리 선택색 불투명, 가려진 테두리 흐린 점무늬, 안쪽 강조 0. 색은 view 설정(`ViewDesc` 편집 값 — 선택색·하위 선택색, 기본 42.3절 STD243)이다.
   - 합성 자리는 PC9a(편집 합성) 앞이다(UE `EPass::SelectionOutline`이 EditorPrimitive 앞).
3. **시험(렌더 쪽):** 형식 넷에서 인스턴스 둘이 겹친 장면의 picking 결과 id·깊이, 외곽선 테두리 픽셀 색, 가려진 테두리 점무늬, 에디터 view 아님 → pass 없음.

### 42.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| ST9c1 | 클릭 선택(STD240–STD242 — 클릭 판정·picking 요청·결과 처리·id → actor), 사각형 선택(STD254), 선택 외곽선 flag 연결(STD243) | SP-RN2a·SP-RN2b |
| ST9c1d | 메시가 없는 액터(라이트·안개·Player Start·트리거 등)의 아이콘([45장](45-EditorActorIcons.ko.md)) | ST9c1 |
| ST9c2 | gizmo(STD244·STD245·42.8절 — 이동·회전·크기, W·E·R·Space·Ctrl+\`, World·Local, 끌기 Transaction, 툴바 Transform 묶음) | — (편집 단순 요소 삼각형) |
| ST9c2b | gizmo 끌기 가이드(42.8절 8 — 이동 점선·시작 표시·거리, 회전 부채꼴·각도, 크기 점선·배율, arcball 채움) | ST9c2 |
| ST9c2c | gizmo 좌표계 Parent와 좌표계 고르기 메뉴(42.8절 9) | ST9c2 |
| ST9c3 | 편집 명령(Delete·Duplicate(61장 DC1)·Copy·Cut·Paste·Select All·Esc 해제 — STD246), 문맥 메뉴(STD247 — 빈 곳 Add 자리는 SP-RN2a 깊이, 없으면 배치 거리) | ST9c2(Alt 복제 끌기 — 61장 DC3) |
| ST9c4 | Asset Browser 끌어 놓기(STD248 — 42.10절) | SP-RN2a 깊이 |
| ST9c5 | 스냅 전부(STD249, [42.11절](#4211-st9c5-스냅-상세개정-23) — 격자, 표면, Actor, 정점, 소켓, 배치) | ST9c2 |

순서: 렌더 요청(SP-RN2a·b)을 먼저 보내고, 렌더가 하는 동안 ST9c2 → ST9c3 → ST9c5를 한다. ST9c1·ST9c4는 SP-RN2가 오면 한다.

### 42.6 시험

- EditorTests: 클릭 판정(끌기 문턱 안·밖, 카메라 끌기 뒤 뗌), 클릭 규칙 표(수정키 × 맞음·빈 곳 × 왼쪽·오른쪽·더블 — 선택 결과와 기록 수), 영역 고르기 규칙(가운데·비면 첫 칸·자름), id → actor, 사각형 선택(원근 Ctrl+Alt·직교 왼쪽 시작 조건, 수정키 없는 원근 끌기는 카메라, gizmo 위 누름은 사각형 아님, 흰 점선 테두리(42.9절 6), Shift 더하기·직교 Ctrl 빼기·빈 결과 해제, 기록 "Marquee Select" 하나), gizmo 축 잡기(축·평면·고리, 화면 일정 크기), 끌기 명령 undo 하나, Copy → Paste 왕복(같은 속성·새 id·원래 자리), Duplicate가 클립보드를 건드리지 않음, Snapping 값 표.
- 셸 self-test: viewport 클릭 → picking 결과 → 선택(결과 도착 gate — 시간 대기 없음).
- 화면: 실제 에디터에서 Cube 클릭 선택·외곽선·gizmo 끌기·Ctrl+D·Delete를 캡처로 직접 본다.

### 42.7 UE와 다른 점

1. 단독 선택된 actor를 다시 더블클릭할 때 컴포넌트를 고르는 것(UE Secondary 방식)은 컴포넌트 선택(STD242)과 함께 뒤다. 그 전에는 더블클릭도 actor Replace다(개정 7 — 개정 6까지의 "많은 actor 경고 대화상자"는 ITF 경로에 없어 뺐다).
2. picking은 다음 프레임 결과다(UE는 클릭 때 동기 렌더). 결과가 오기 전 화면이 바뀌어도 클릭 때 프레임으로 판정한다.
3. Duplicate가 클립보드를 쓰지 않는다(STD246).
4. 끌어 놓기의 미리보기 Actor는 ST9c4b에서 온다(42.10절 6). 그 전에는 놓은 뒤에만 보인다.
5. 컴포넌트·하위 선택은 뒤다(STD242).

6. gizmo 표면은 UE 머티리얼(`TransformGizmoMaterial_PseudoLitMasked` — 에셋이라 식을 읽을 수 없다) 대신 삼각형마다 CPU 음영이다(42.8절 3). 끌기 가이드(글·점선·부채꼴)는 장면이 아니라 UI 층에 그린다(42.8절 8 STD286).
7. 모드·좌표계는 저장하지 않는다(세션 안에서만 — STD253).
8. gizmo 크기 끌기는 성분 절댓값을 0.0001 아래로 내리지 않는다(42.8절 4). UE는 `MinimumScale` 속성(0.0001)만 있고 쓰지 않아 0 크기가 될 수 있다 — Rocks는 0 크기가 자식 틀 역행렬을 깨므로 자른다. 0을 지나 음수로 가는 거울은 UE처럼 둔다.
9. 직교 사각형 선택도 hit proxy 사각형으로 판정한다(STD254) — UE 직교는 world 상자와 actor 형상의 CPU 겹침이라 가려진 actor도 골린다. 메시 CPU 형상 판정이 생기면 UE대로 바꾼다.
10. 지형은 component마다 고른다(렌더 45.2.13절 TNR1e — 결과의 `terrains`). 구멍을 클릭하면 그 뒤의 물체다.
11. 외곽선은 UE처럼 소유 Actor마다 하나로 묶는다. 컴포넌트를 직접 골랐으면(`EditorSelectionMark::SelectedComponent`) 그 컴포넌트가 따로 한 묶음이다. 묶음이 28개를 넘으면 번호가 겹쳐, 맞닿은 두 묶음 사이의 선이 빠질 수 있다(UE와 같다).
12. 사각형 모드는 UE 기본 Crossing만이다(Window·CrossLeft 등 설정은 뒤). T·L·S·A를 누른 채 왼쪽 클릭(UE 광원·메시 놓기 단축)은 없다.
13. 에셋을 끌어 아이콘이나 모양 선 위에 놓으면 그 요소의 깊이에 놓인다(42.10절 4). UE 광선은 충돌이 없는 아이콘을 지나 뒤의 물체에 닿는다.

### 42.8 ST9c2 gizmo 상세(개정 2, 4)

**1. UE 값(UE 5.8 TRS gizmo).** 경로 약어 **EIT/** = `Engine/Source/Editor/Experimental/EditorInteractiveToolsFramework`.

- 단위: 요소 길이는 화면 픽셀 × DPI 배율 × `GetSizeCoefficient()` 1.5다(EIT/Private/EditorGizmos/TransformGizmo.cpp 3741행 — `PixelToWorldScale`로 거리와 무관하게 일정). 아래 "px"는 이 1.5를 곱한 논리 픽셀이다.
- 이동(EIT/Public/EditorGizmos/GizmoElementTranslate.h 32–160행, GizmoElementTranslateAxis.cpp `ApplyStyle`, GizmoElementTranslateGroup.cpp `ApplyStyle`):
  - 축 화살표: 중심에서 30 px 떨어져 시작(`AxisOffsetFromCenter` 20), 몸통 73.5 px(`AxisLength` 49)·반지름 1.125 px(`LineThickness` 1.5 ÷ 2), 원뿔 머리 길이 30 px(`ArrowHeight` 20)·반지름 7.5 px(`ArrowRadius` 5), 옆면 32조각.
  - 평면 손잡이: 두 축 방향으로 각 75 px 자리(`PlanarAxisOffsetFromOrigin` 50)의 15 px 정사각형(`Size` 10), 두께 1.125 px(`Thickness` 0.75), 색은 평면 법선 축 색(XY → Z 파랑).
  - 화면 이동 손잡이: 카메라를 보는 18 px 정사각형 테두리(`Uniform.Size` 12, 선 2.25 px — `LineThickness` 1.5), 선 색 회색 선형 0.6(`GreyColor`).
  - 원점 점: 반지름 2.25 px 원(`OriginRadius` 1.5), 흰색.
- 회전(GizmoElementRotate.h 30–190행, GizmoElementRotateAxis.cpp 455–495행, EditorTRSGizmo.cpp 3210–3390행):
  - 축 고리: 반지름 105 px(`Radius` 70) 관(torus)·관 반지름 1.125 px, 원 64조각 × 단면 8조각. **카메라 쪽 반원만** 그린다(`PartialViewDependent` 0–π) — 고리 면이 카메라를 마주 보면 전체 원이다.
  - 화면 회전 고리: 반지름 123.9 px(`Radius` + `ScreenSpaceRadiusOffset` 12.6), 선 1 px(`ScreenSpaceLineThickness` 0.625 × 1.5, 최소 1), 색 선형 0.9(`ScreenSpaceCircleColor`).
  - arcball: 고리 안쪽 원(반지름 105 px, 잡기 우선순위 −10 — 다른 것이 없을 때만). 기본 상태는 보이지 않고 hover·끌기 때 채움이 보인다.
- 크기(GizmoElementScale.h 30–200행): 축은 30 px에서 시작해 93 px(`AxisLength` 62)·반지름 1.125 px, 머리 정육면체 한 변 12 px(`HeadSize` 8). 평면 손잡이는 이동과 같다(75 px 자리·15 px). 가운데 균일 크기 정육면체 한 변 15 px(`Uniform.Size` 10). 크기 gizmo는 늘 actor 축(Local)이다.
- 상태 색(TransformGizmo.h `FTransformGizmoStyle`): 기본은 축 색, hover 주황 선형 (1, 0.5526, 0.0245), 끄는 중 노랑 (1, 1, 0). hover 때 선·관 굵기 × 1.5(`HoverLineThicknessMultiplier` — 선 요소인 화면 이동 테두리·화면 고리와 회전 고리 관 `SetHoverInnerRadiusMultiplier`에만 건다. 축 원기둥·평면 상자·머리는 선 요소가 아니라 굵기가 그대로다, 끄는 중 배율은 1 — EditorTRSGizmo.cpp 3284–3287행, GizmoElementRotateAxis.cpp 785–786행). 음영 `bUseShading` 켬·`ShadingAmbient` 0.8.
- 보기 따라 숨김(Runtime/InteractiveToolsFramework/Public/BaseGizmos/GizmoElementBase.h 34–35행): 축이 보는 방향과 거의 나란하면(|cos| ≥ 0.998) 축 요소를 숨기고, 평면이 보는 방향과 거의 나란하면(법선 |cos| ≤ 0.052) 평면 요소를 숨긴다.
- 잡기: 요소마다 화면 거리 문턱 15 px(`PixelHitDistanceThreshold`). 끄는 중 커서는 UE GrabHandClosed다.
- 회전 끌기 기본 방식 `ScreenArc`(GizmoElementRotate.h 200행), 고리 면이 보는 방향과 거의 나란하면(|cos| < 0.2 — EditorTRSGizmo.cpp 7182행 `DotThreshold`) 화면 접선 끌기로 바꾼다. 크기 끌기는 누른 자리에서 화면 방향으로 끈 거리를 고정 나눗수로 나눈 비율이다(기본 `DistanceSource` FromStart·`DistanceType` Directional·`ScaleType` PercentageBased — GizmoElementScale.h, EditorTRSGizmo.cpp 6455–6735행 `OnClickPressScale`·`OnClickDragScale`, 6880–6900행 목표 = 시작 × (1 + 변화)). 화면 방향은 축이면 그 축의 화면 방향(정규화 — TransformGizmo.cpp 3746행 `GetScreenProjectedAxis`), 평면이면 두 축 화면 방향의 합(정규화), 균일이면 오른쪽 위 (1, −1)(`ScaleInteraction.Direction` (1, 1) × (1, −1))이고, 나눗수는 `AxisOffsetFromCenter` 20 + `AxisLength` 62 × 1.5 = 113 픽셀이다(앞 항은 배율 없음, DPI도 곱하지 않는다 — 6553행 그대로).

**2. 구조(Rocks).**

- `EditorViewport` 모듈(UE UnrealEd `FWidget`·EIT gizmo 자리 — 레벨 편집기 밖에서도 쓴다):
  - `EditorViewportProjection` — 카메라·물리 픽셀 크기로 world → 픽셀, 픽셀 → 광선, 한 점의 픽셀당 world 길이(원근: 수평 화각, 직교: `OrthoUnitsPerPixel`). 렌더러 view 채우기(37.11절 4)와 같은 식이다.
  - `EditorViewportGizmo` — 모드(Translate·Rotate·Scale)·좌표계(World·Local)·부위(축 X·Y·Z, 평면 XY·YZ·XZ, 화면 이동, 회전 X·Y·Z·화면·arcball, 크기 X·Y·Z·평면 셋·균일)와 그리기(`AppendEditorViewportGizmo` — 삼각형·선을 Foreground로)·잡기(`HitTestEditorViewportGizmo`)다. 입력은 gizmo 틀(원점·세 축)·카메라·픽셀 크기·DPI 배율·hover 부위·끄는 부위다.
  - `EditorViewportGizmoDrag` — 끌기 수학(아래 4). 시작 틀·부위·시작 픽셀을 쥐고 픽셀마다 변화(이동 cm·회전 quaternion·크기 비)를 낸다.
  - `EditorViewportInteraction` — viewport 입력 hook 인터페이스다(UE `FEditorViewportClient::InputKey`가 모드 도구에 먼저 주는 자리). `EditorViewportView`가 왼쪽 누름·움직임·뗌·포인터 떠남·capture 잃음을 카메라 조작보다 먼저 준다. 받으면(참) 카메라 조작은 그 누름을 모른다.
- `LevelEditor` 모듈 `LevelViewportGizmo`(패널이 쥔다): 선택에서 pivot을 정하고(마지막으로 고른 actor의 루트 world 위치, Local이면 그 회전), hover·끌기 상태를 쥐고, 끌기를 STD245 Transaction으로 쓴다.

**3. 그리기.** 위 1의 치수를 그 점의 픽셀당 world 길이로 바꿔 world 삼각형으로 낸다(직교도 같다).

- 음영은 삼각형마다 `색 × (0.8 + 0.2 × |n · 보는 방향|)`이다(UE `ShadingAmbient` 0.8의 headlight 근사 — UE 머티리얼 식을 읽을 수 없어 Rocks 근사, 42.7절 6).
- 색은 선형 값을 sRGB 8비트로 부호화한다(축 색은 격자 축선과 같은 값 — 37.14절). hover 주황 (255, 196, 43), 끄는 중 노랑 (255, 255, 0).
- 끄는 동안은 잡은 부위만 그린다(UE도 끄는 동안 다른 부위를 흐리게 숨긴다 — `SubdueColor`. 첫 판은 숨김).
- arcball 채움은 UI 층 가이드가 그린다(아래 8 — 장면 단순 요소 삼각형은 불투명이다).
- 겹침: Foreground 단순 요소는 자기들끼리 깊이 시험 없이 낸 순서대로 그려진다(렌더러 PC9a). 그래서 gizmo가 CPU에서 뒷면을 버리고(바깥 법선 · 눈 방향 ≤ 0) 부위를 먼 것부터 낸다(원근은 눈까지 거리², 직교는 앞 방향 내적 — 화가 순서). 이동 원점 점은 맨 끝이다. 부위 깊이 기준점은 축·평면이면 손잡이 자리, 회전 고리면 카메라 쪽 반원의 가운데 점(원점 + 반원 가운데 방향 × 105 px)이다(셋 다 원점이면 순서가 정해지지 않는다 — 개정 4).

**4. 끌기 수학.** 시작 때 틀(pivot·축)을 고정하고 걸음마다 시작 픽셀과 지금 픽셀로 다시 셈한다(걸음 누적 없음).

- 이동 축: 축을 품고 카메라를 가장 마주 보는 평면(법선 = 축 × (보는 방향 × 축))에 두 광선을 맞혀 차이를 축에 사영한다. 평면: 그 평면에 맞힌 차이다. 화면 이동: 원점을 지나 보는 방향에 수직인 평면이다. 광선이 평면과 거의 나란하면(|cos| < 0.0001) 그 걸음은 앞 값을 둔다. 누른 자리의 광선이 평면을 못 맞히면 끌기를 시작하지 않는다(누름은 gizmo가 받지 않는다).
- 회전 축: 고리 평면에 두 광선을 맞혀 원점에서 본 각 차이다(고리 위 잡은 점이 커서를 따라간다 — UE ScreenArc). 고리 면이 보는 방향과 거의 나란하면(|cos| < 0.2) 화면에 그린 고리 접선 방향 끌기 픽셀 ÷ 고리 화면 반지름(라디안)이다(접선은 누른 자리에 가장 가까운 고리 표본의 것 — 화면에서 점으로 줄어든 표본은 건너뛰고, 쓸 표본이 없으면 끌기를 시작하지 않는다). 화면 고리: 보는 방향 축으로, 원점 화면 자리에서 본 커서 각 차이다. arcball: 화면 끌기 벡터에 수직인 화면 축으로, 끌기 픽셀 ÷ 105 px(라디안)다.
- 크기 축·평면·균일(UE FromStart·Directional — 위 1, 개정 4에서 바로잡음): r = 1 + (화면 방향 · (커서 − 누른 자리)) ÷ 113(화면 픽셀 — 위 1의 px 배율 없음)을 잡은 축 성분에 곱한다(평면은 두 성분, 균일은 셋 다). 원점에서 잡아도 같은 거리면 같은 비다. 화면 방향을 정할 수 없으면(축이 보는 방향과 나란해 화면 길이 0) 끌기를 시작하지 않는다. 비는 0을 지나 음수가 될 수 있다(UE처럼 거울). 시작 크기에 0인 성분(|값| ≤ 1e-8 — UE `IsNearlyZero`)이 있는 actor는 곱하면 그 성분이 끝내 0이므로 UE처럼 더하는 Offset 방식이다: 성분 = 시작 + (r − 1) × 부호(시작이 음수면 −1 — UE `ScaleSignModifier`, `Multiplier` 기본 1; EditorTRSGizmo.cpp 6876–6945행). 결과 성분은 아래 쓰기의 최소 크기로 자른다.
- 여러 actor: 이동은 같은 변화를 더한다. 회전은 pivot 둘레로 위치와 회전을 함께 돌린다. 크기는 각 actor의 상대 크기에 곱하고, 위치도 pivot에서 그 actor 회전 틀로 본 차이에 같은 비를 곱해 옮긴다(UE `AActor::EditorApplyScale` — 개정 3에서 바로잡음).
- 대상: 선택에서 조상 actor가 함께 선택된 actor는 뺀다(부모가 옮기면 따라온다 — UE `GetEditorNormalizedSelectionSet`의 `FollowAttachment`). 루트 컴포넌트가 없는 actor도 뺀다. 시작 world 값을 상대 값으로 바꿀 수 없는 actor(부모 틀 역행렬이 없음 — 크기 0 축 부모 등)도 Warning 뒤 시작 때 뺀다(넣어 두면 첫 걸음이 실패해 함께 고른 actor까지 모두 멈춘다).
- 쓰기: 새 world 위치·회전을 `SceneComponent::TryRelativeTransformForWorld`(`SetWorldLocationAndRotation`과 같은 변환 — 부모 틀·socket·절대 위치·회전 성분을 따른다, 바꾸지 않는다)로 상대 값으로 바꿔 루트 컴포넌트 상대 위치·회전·크기 필드(`relativeTransform`의 성분)에 명령으로 쓴다. 크기는 상대 값에 바로 곱한다. 크기 성분의 절댓값이 0.0001보다 작아지면 0.0001로 자른다(부호는 그 값의 것, 정확히 0이면 시작 값의 것 — 42.7절 8).
- 쓰는 성분: 회전 끌기는 회전, 크기 끌기는 크기를 쓰고, 위치는 world 위치가 시작과 달라진 actor만 쓴다(혼자 돌리거나 키운 pivot actor는 위치를 쓰지 않는다 — 상대 변환 되풀이의 반올림이 기록에 들어가지 않는다). 한 번 위치를 쓴 actor는 제자리로 돌아와도 쓴다. 회전이 항등이거나 크기 비가 (1, 1, 1)인 걸음은 world 위치를 셈하지 않고 시작 그대로 둔다(pivot이 아닌 actor도 되풀이 반올림으로 위치가 써지지 않는다).
- 쓰기 실패(명령 거부·변환 실패): Warning을 남기고 그 끌기의 남은 걸음은 버리며, 놓을 때 CancelTransaction으로 이미 쓴 값까지 모두 되돌린다(일부만 바뀐 actor를 남기지 않는다).
- 스냅은 42.11절이다.

**5. 입력·명령.**

- 왼쪽 누름이 gizmo 부위에 닿으면 끌기를 시작한다(STD245 BeginTransaction — 제목 "Move Actors"·"Rotate Actors"·"Scale Actors"). 뗄 때 바뀐 것이 있으면 EndTransaction, 없으면 CancelTransaction이다. capture를 잃으면 뗌과 같다(지금 값으로 끝낸다). viewport는 왼쪽 누름을 hook에 주기 **전에** 초점을 자기에게 옮긴다 — 다른 칸(Inspector 입력 등)이 초점을 잃으며 커밋하는 값이 gizmo Transaction에 섞이지 않는다. 자기 창 자리를 모르는 사건(배치 전)은 hook에 주지 않는다 — 왼쪽 누름은 카메라 끌기로 돌리지 않고 삼키고, 뗌이면 지금 값으로 끝낸다. Alt를 누른 왼쪽 누름은 옮기기 부위에서만 받아 복제 끌기가 된다([61장](61-DuplicateCommand.ko.md) STD440). 그 밖의 부위이거나 복제할 수 없으면 카메라 궤도다.
- 단추 없이 움직이면 hover 부위를 다시 정하고 바뀌면 다시 그린다. 포인터가 떠나면 hover를 지운다.
- 명령(셋 "EditorViewport", 단축키 UE 그대로): Select Mode(Q)·Translate Mode(W)·Rotate Mode(E)·Scale Mode(R)·Cycle Between Translate, Rotate, and Scale(Space)·Cycle Transform Coordinate System(Ctrl+\`). 툴바 왼쪽에 모드 버튼 넷(Select·Translate·Rotate·Scale 순 — 고른 것 강조)과 좌표계 버튼(World 지구·Local 상자 아이콘 — 자체 SVG)을 둔다(UE 새 viewport 툴바 왼쪽 Transform 묶음).
- **Select 모드(개정 9, STD277).** UE 5.8 `SelectMode`(EditorViewportCommands.cpp 154 — "Select Mode"·"Select objects"·Q, RadioButton)는 `SetWidgetMode(WM_None)`이다(SEditorViewport.cpp 485–490). gizmo를 그리지도 잡지도 않고, 클릭·사각형 선택·카메라 끌기는 다른 모드와 같다(UE `FMouseDeltaTracker::ConditionalBeginUsingDragTool`도 모드를 보지 않는다 — Select 모드 왼쪽 끌기는 원근에서 카메라, 직교에서 사각형 선택 그대로). Space 순환은 Select 모드에서 아무것도 하지 않는다(UE `OnCycleWidgetMode` — "Can't cycle the widget mode if we don't currently have a widget"). 순환은 Select로 돌아가지 않는다(Translate → Rotate → Scale → Translate). 시작 모드는 UE처럼 Translate다. 툴바 아이콘은 화살표 커서 자체 SVG(`Viewport/Select`)다.
- 선택이 비었거나 열린 레벨이 없으면 gizmo가 없다. 선택이 바뀌거나 actor가 움직이면(Outliner·Inspector·undo) 다음 그리기 때 pivot을 다시 읽는다.

**6. 결정 추가.**

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD250 | gizmo 계산(투영·그리기·잡기·끌기 수학)은 `EditorViewport` 모듈에, 선택·쓰기는 `LevelEditor`에 둔다(UE FWidget이 UnrealEd에 있는 것과 같은 나눔 — 에셋 viewport도 같은 gizmo를 쓴다) | 모두 LevelEditor에 | 확정(권장안) |
| STD251 | viewport 입력 hook(`EditorViewportInteraction`)을 둔다 — 카메라 조작보다 먼저 받고, 받은 누름은 카메라가 모른다. 그동안 눌린 다른 단추는 `OnOtherButtonDown`으로 알린다(기본은 아무 일도 없음 — MeshEditor 14.8절 1) | gizmo를 EditorViewportView에 직접 넣기(에셋 viewport·클릭 선택이 같은 자리를 또 뚫는다) | 확정(권장안) |
| STD252 | 끄는 중 각도·거리 글(UE DeltaLabel)과 회전 부채꼴, arcball 반투명 채움은 뒤다(글은 HUD 그리기, 채움은 반투명 단순 요소가 필요하다) | 지금 같이 | 개정 11에서 STD286으로 바꿈 |
| STD253 | 모드·좌표계는 viewport 패널마다 세션 안에서만 기억한다(UE는 모드 도구 하나가 모든 viewport에 같다 — Rocks도 레벨 편집기 하나에 하나를 둔다) | 설정 저장 | 확정(권장안) |
| STD277 | Select 모드는 gizmo 모드 열거형의 첫 값 `EditorViewportGizmoMode::Select`다(UE `WM_None`이 같은 열거형에 있는 것과 같다). 그 모드의 부위 목록은 비어 있어 그리기·잡기가 아무것도 하지 않는다. 명령 id는 `EditorViewport` 도메인 22, 명령 수 22 | gizmo 숨김 bool을 따로(툴바 라디오 넷이 한 값이 아니게 된다), 모드 버튼만 두고 Q 없음 | 확정(권장안, 개정 9) |

**7. 시험.** 투영 왕복(원근·직교), 화면 일정 크기(거리 두 배여도 화살표 픽셀 길이 같음), 잡기(축 끝·평면 손잡이·고리 앞 반원만·arcball은 다른 것 없을 때만), 보기 따라 숨김(cos 0.99854는 X 축 삼각형이 빠지고 0.99750은 있음 — 삼각형 수 비교), 끌기 수학(축 이동이 축 위만·평면 이동·회전 각 부호 — 잡은 고리 점이 커서를 따라감·화면 접선 대체·크기 FromStart·Directional — 방향으로 113 화면 픽셀이면 2, 반대 절반이면 0.5, 직각이면 그대로, 축이 눈과 나란하면 시작 거부), 레벨 gizmo(끌기 하나 = undo 하나, 제자리 놓기 기록 없음, 옮기고 돌리고 키운 부모 아래 actor는 world 축으로만 움직임, 절대 위치 actor는 상대 값이 곧 world, 혼자 키운 pivot actor는 위치 안 씀, W·E·R·Space·Ctrl+\` 명령), 화면(Cube 선택 → 세 모드 gizmo 캡처, hover 주황, 끌기 뒤 위치와 undo). Select 모드(개정 9): 요소를 더하지 않음·잡기 None·Q로 들어가고 Space는 그대로·W로 돌아옴·툴바 모드 버튼 넷.

**8. 끌기 가이드(ST9c2b — 개정 11).** 사용자 보고(2026-12-22): "UE에 보면 가이드가 대폭 추가되었는데, 그런 요소가 하나도 없음". 끄는 동안 얼마나 움직였는지를 화면에 보인다. 값은 UE 5.8이다(EIT/Private/EditorGizmos/ `GizmoElementTranslateGroup`·`GizmoElementTranslateAxis`·`GizmoElementRotateAxis`·`GizmoElementScaleAxis`·`GizmoElementValueWidget`, Private/Widgets/SGizmoElementValue.cpp). px는 1.5를 곱한 논리 픽셀이다.

- **이동**(축·평면·화면 모두): 시작 자리에 원점 표시(반지름 4.5 px 원 테두리, 검정 1 px — `OriginRadius` × 2), 시작 자리 → 지금 원점의 점선(굵기 2.25 px, 점 4·틈 4 px, 끄는 색 노랑). 축 하나면 값 글: 그 축으로 움직인 거리(부호는 음수만). 자리는 축 손잡이 몸통 끝(원점에서 93.5 px) 옆이다: 화면에서 가로에 가까운 축은 아래, 세로에 가까운 축은 오른쪽으로, 상자가 축에서 14 px 떨어진다(가로 축이면 UE 값 28 px와 같다. UE는 세로 축에서도 아래로 28 px라 상자가 손잡이를 덮는다). 평면 이동은 두 축, 가운데 손잡이는 세 축의 거리를 한 상자에 보인다("X 120.0 cm   Y -30.0 cm", STD457). 자리는 평면이면 손잡이의 바깥쪽 대각선, 가운데 손잡이면 보이는 축들의 반대쪽이다. arcball은 끄는 동안 돈 각을 원 아래에 보인다.
- **회전**(축 고리·화면 고리): 잡은 방향 → 지금 방향의 부채꼴(반지름은 그 고리, 360°에서 자름, 채움은 축 색 알파 0.4), 부채꼴 테두리(1 px, 축 색의 채도 × 0.5·명도 × 2(최대 1) — 화면 고리는 고리 색 그대로), 원점 표시(반지름 4.5 px, 검정 1 px), 원점 → 커서 점선(검정, 굵기 1.5 px, 점 3·틈 3 px — 화면 접선 끌기에서는 없음), 각도 글(늘 부호). 글 자리는 지금 방향으로 고리 밖이고, 상자가 고리에서 8 px 떨어진다(UE는 가운데가 22.5 px라 상자가 고리를 덮는다). 각의 부호는 Rotator 값의 부호다(Z는 그대로, X·Y는 뒤집음 — UE `GetClockwiseAngleSignForAxis`). 화면 고리는 화면 시계 방향이 양이다.
- **크기**: 잡은 축(평면은 두 축, 균일은 세 축)의 머리가 끈 거리만큼 축을 따라 움직인다. 줄이면 몸통이 짧아지고, 늘리면 원래 머리 자리(123 px) → 지금 머리의 점선(이동과 같은 모양), 원점을 지나 음수로 가면 몸통 없이 원점 → 머리의 점선이다. 축 하나면 배율 글("+1.25x", 소수 둘째 자리, 늘 부호)이 머리 옆(이동 글과 같은 규칙)이다. 평면·균일은 그 축들이 함께 쓰는 비 하나를 보인다(STD457).
- **arcball**: 고리 안 원을 hover·끌기 때 채운다(선형 0.9, 알파 0.1). 원 테두리(반지름 105 px, 1.5 px, 선형 0.225)는 회전 모드에서 끌지 않을 때와 arcball을 끌 때 보인다(고리 뒤 — 장면 단순 요소).
- **값 글 상자**: 높이 28 px, 최소 폭 80 px, 반경 4 px, 바탕 선형 0.141 알파 0.65, 흰 글자, 가운데 맞춤. viewport 가장자리에서 8 px 안으로 둔다(벗어나면 먼저 gizmo 원점 쪽으로 당기고, 그래도 벗어나면 축마다 자른다).
- **거리 단위**: UE `QuantizeUnitsToBestFit`처럼 µm·mm·cm·m·km 중 절댓값이 1 이상인 가장 큰 단위다. 소수는 µm·mm·cm 첫째, m·km 둘째 자리다(UE는 모두 첫째 — m에서 10 cm 단위로만 보여 다르게 한다). 0.00005 cm보다 작으면 "0.0 cm"다(반올림 잡음). 각도는 "+45.0°"다(UE는 숫자와 ° 사이를 띄운다).

구조:

- `EditorViewportGizmoGuide`(EditorViewport 모듈) — 가이드 하나의 화면 도형(물리 픽셀 점선 최대 셋·부채꼴·원점 표시·값 글과 그 자리)이다. `MakeEditorViewportGizmoGuide(투영, gizmo 상태, 끌기)`가 만드는 순수 계산이다. 끌기가 없으면 arcball hover 채움만 낸다.
- `EditorViewportGizmoGuideView` — viewport 요소 위에 같은 크기로 겹치는 UI 요소(포인터 통과, 자기 영역으로 자름)다. 도형을 PaintList로 그리고 값 글 상자를 자식으로 쥔다. 글이 같으면 다시 셰이핑하지 않는다.
- `EditorViewportGizmoDrag::Info()` — 끌기의 시작 틀·잡은 방향·누적 각·이동·축마다 끈 픽셀을 준다. `EditorViewportGizmoState::scaleDrag`(축마다 끈 물리 픽셀)로 장면 쪽 크기 머리를 옮긴다.
- `LevelViewportGizmo`가 끌기 시작·걸음·끝·hover 바뀜과 장면 그리기(카메라가 바뀐 때 — 끄는 중 휠)마다 가이드를 새로 셈해 요소에 준다. 같으면 아무 일도 없다.

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD286 | 가이드는 UI 층(PaintList)에 그린다. 반투명 채움·부드러운 점선·글이 이미 있고 장면 단순 요소 변경이 필요 없다. 그래서 가이드는 gizmo 위에 놓인다(UE는 부채꼴이 고리 뒤 — 채움이 고리 관 안쪽 끝까지만 오게 해 고리를 덮지 않는다) | 장면 단순 요소에 반투명 삼각형·글을 더하기(렌더러 변경, 선이 계단진다) | 확정(권장안) — STD252를 대신한다 |
| STD287 | 끄는 동안 잡지 않은 부위는 지금처럼 숨긴다. 평면·균일 크기 끌기만 움직이는 축을 자기 축 색으로 함께 그린다(무엇이 커지는지 보인다) | UE처럼 어두운 반투명으로 남기기(불투명 단순 요소로는 못 그린다) | 확정(권장안) |
| STD457 | 값 글은 모든 끌기에 보인다(평면·가운데 이동, 평면·균일 크기, arcball도). 사용자 보고(2027-01-02): "플래너 이동시에는 아무것도 안나옴", "우리가 더 좋게 개선해" | UE처럼 축 하나일 때만 보이기(`StartState.bIsSingleAxis`) | 확정(사용자) |

시험: 이동 축 가이드(시작 표시·점선 끝이 지금 원점·값이 이동 거리·글 자리), 평면·화면 이동은 축마다의 거리, 회전 부채꼴(점이 고리 위, 첫 점이 잡은 방향·마지막 점이 커서 방향, 360° 자름, Z·X 부호가 Rotator와 같음, 화면 고리 시계 방향 양), 옆으로 선 고리는 커서 점선 없음, 크기 늘림·줄임·음수의 점선과 머리 자리, 평면 크기 끌기의 축 둘, arcball hover 채움, 거리·각도·배율 글 표, 글 상자 가장자리 당김, 레벨 gizmo 끌기 시작 → 보임·놓기 → 사라짐. self-test: 세 모드 끌기 도중 캡처.

**9. Parent 좌표계(ST9c2c — 개정 12).** 사용자 요청(2026-12-22): "축 모드가 world/local 밖에 없는데 UE 5.8에는 parent 스페이스가 하나 더 추가되었음". 부모에 붙인 것을 부모의 축대로 옮기고 돌린다. 회전한 문틀에 붙인 손잡이를 문틀 방향으로 미는 일처럼, World와 Local 어느 축도 맞지 않을 때 쓴다.

UE 5.8 확인 사실(UnrealEd/Private):

| 동작 | 근거 |
|---|---|
| 축은 마지막으로 고른 원소의 부모 회전이다. 원소의 상대 Transform 역 × world Transform에서 회전만 쓴다. 원점은 그대로 원소 위치다 | `EditorModeManager.cpp` `GetParentSpaceCoordinateSystem`·`GetCustomCoordinateSystem` |
| 부모가 없으면 상대 값이 곧 world 값이라 World와 같은 축이 된다 | 같은 식 |
| 크기 모드는 고른 좌표계와 상관없이 Local이다. 고른 값은 남아 이동·회전으로 돌아오면 다시 쓴다 | 같은 파일 `GetCoordSystem` |
| 순환은 World → Local → Parent → World다 | `SEditorViewport.cpp` `OnCycleCoordinateSystem` |
| 툴바 단추는 누르면 순환하고 옆 화살표가 메뉴를 연다. 메뉴는 World Space·Local Space·Parent Space 라디오다. 아이콘은 지금 좌표계다 | `ViewportToolbar/UnrealEdViewportToolbar.cpp` 1160–1307행 |
| 메뉴 툴팁: "Move and rotate objects relative to the cardinal world axes", "… relative to the object's local axes", "… relative to the parent's axes". 단축키는 없다 | `EditorViewportCommands.cpp` 165–184행 |
| 넷째 Explicit(이동은 부모 축, 회전은 짐벌 축)은 설정으로 켜야 보이고 기본은 꺼짐이다 | `TransformGizmo.h` `bEnableExplicit` |

- `EditorViewportGizmoSpace::Parent`를 셋째 값으로 더한다. `LevelViewportGizmo::Frame`이 Parent이고 크기 모드가 아니면 축을 `WorldQuaternion() × 상대 회전의 역`으로 준다. 이 식은 붙인 socket과 앵커 회전을 포함하고, 절대 회전을 켠 것은 World 축이 된다(UE와 같은 결과).
- 끌기 수학, 가이드, 잡기는 틀의 축만 읽으므로 고치지 않는다. 여러 actor를 고르면 모두 마지막 것의 부모 축을 쓴다(UE와 같다).
- 명령 셋을 더한다: World Space·Local Space·Parent Space(`EditorViewport` 도메인 24–26 — 23은 노출 토글, 라디오, 단축키 없음, 글과 툴팁은 UE). `CycleSpace`는 셋을 돈다.
- 툴바 좌표계는 단추 둘을 붙여 놓는다. 앞 단추는 지금처럼 순환이고, 툴팁에 지금 좌표계 이름과 단축키를 보인다. 뒤에 붙은 좁은 세로 말줄임 단추는 라디오 셋의 메뉴를 연다(UE `SlimToolBarSettingsComboButton`). `ToolBarBuilder::AddSettingsComboButton`과 `ToolBarStyle::settingsComboButton`·`settingsComboButtonPadding`을 더하고(바로 앞 단추는 칸 오른쪽 여백을 버려 둘이 맞닿는다, Slim 툴바 전용), `AddIconCommand`는 툴팁을 덮어쓸 수 있게 한다.
- Parent 아이콘은 자체 SVG(`Viewport/Parent` — 위 상자와 아래 상자를 잇는 계층 모양)다. World·Local과 같은 선 굵기로 그린다.
- 컴포넌트 트리(47장 CT1)에서 컴포넌트를 고르면 그 컴포넌트의 부모 축을 쓴다. 같은 식이라 따로 할 일이 없다.

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD296 | 좌표계는 World·Local·Parent 셋이다. Explicit은 회전 값을 축마다 따로 쓰는 짐벌 고리가 필요하고 UE도 기본이 꺼짐이라 두지 않는다 | 넷 모두 | 확정(권장안) |
| STD297 | 부모가 없는 것을 골라도 Parent를 고를 수 있고 World 축으로 보인다. 고른 값은 바꾸지 않는다 | 부모가 없으면 메뉴에서 끔(여러 개를 오갈 때 값이 흔들린다) | 확정(UE) |

시험: 회전한 부모에 붙인 actor의 이동 축이 부모 축과 같음(자기 회전과 무관), 부모 없음은 World 축, 절대 회전은 World 축, 크기 모드는 Local이고 돌아오면 Parent, 순환 순서 셋, 메뉴 라디오와 아이콘, 화면(회전한 부모와 자식 큐브를 세 좌표계로 캡처).

### 42.9 ST9c1 클릭·사각형 선택 상세(개정 7·10)

렌더 계약은 Renderer 문서 49장(개정 494 — SP-RN2)이다. 이름은 그 장의 것을 그대로 쓴다. `RenderSceneSubsystem::FindComponent`·`SetEditorSelection`은 렌더 세션이 SP-RN2와 함께 더한다(WorldIntegration — push 알림 뒤 구현).

**1. UE 값(5.8 기본 ITF 경로 — 42.1절 1·6).**
- 끌기 문턱: 누른 자리에서 지금 자리까지 곧은 거리가 2 px를 넘으면 끌기다(EIT/Public/Behaviors/ViewportClickDragBehavior.h 153행 `DragDistanceThreshold` 2, .cpp 74·243행). 카메라 끌기·사각형 선택은 모두 이 문턱을 넘어야 시작한다(click-drag behavior). 그래서 문턱 안에서는 카메라가 움직이지 않는다.
- 클릭: 뗄 때 카메라가 움직였으면 클릭이 아니다(EIT/Private/ViewportInteractions/ViewportClickInteraction.cpp 98–104행 `HasCameraMoved`). 수정키는 뗄 때 값이다(같은 파일 126행 — `FViewportClick`을 뗄 때 만든다).
- 더블클릭: 왼쪽 두 번째 누름(`bDoubleClicked`)은 `ULevelViewportDoubleClick`이 받아 `ClickElement`에 Secondary 방식으로 넘긴다(LevelViewportClickSelection.cpp 250–282행).
- hit proxy 영역: `HitProxySize` 5 → 11×11(렌더 `EditorPickRadius` 5). 고르기(UEn/UnrealClient.cpp `FViewport::GetHitProxy` 2045–2096행): **자른 영역의 가운데 칸**(`TestSizeY/2 * TestSizeX + TestSizeX/2`)으로 시작해 행 순서로 돌며 우선순위가 더 큰 것만 바꾼다. actor는 우선순위가 같으므로 가운데가 비지 않으면 그것, 비면 행 순서 첫 비지 않은 칸이다(gizmo 우선순위는 Strata CPU 몫 — 42.4절 1).
- 외곽선 색 선택(URn/SceneHitProxyRendering.cpp `FEditorSelectionMeshProcessor::GetStencilValue`): 선택된 actor의 모든 primitive는 부모 선택(`IsParentSelected`)이라 선택색(색인 0)이다. 하위 선택색은 컴포넌트를 따로 골랐을 때(`bHasSelectedComponents`)만 쓴다. 붙은 자식 actor는 외곽선이 없다.
- hover 강조는 기본 꺼짐이다(`bEnableViewportHoverFeedback=False`). gizmo hover만 있다(42.8절).

**2. 입력(EditorViewport 모듈 — `EditorViewportView`).**
- **누름 추적.** 버튼이 하나도 안 눌린 상태의 누름(왼쪽·오른쪽·가운데)이 누름 하나를 연다. 누름은 끌기 거리(걸음 `delta`의 합 — 커서를 잠가도 `position`이 아니라 delta로 잰다, 물리 픽셀)와 끌기 여부를 쥔다. 거리가 2 px(`EditorViewportDragThreshold`)를 넘으면 끌기가 된다.
- **카메라는 끌기가 된 뒤에 움직인다**(UE 문턱 — 1). 문턱 전 걸음의 delta는 쌓아 두고, 문턱을 넘는 걸음에서 쌓인 delta를 한 번에 카메라에 준다(잃는 움직임 없음). 커서 잠금도 그때 건다. 문턱 전 휠은 카메라를 움직이고 그 누름을 끌기로 만든다(카메라가 움직였다 — 클릭 아님).
- **클릭.** 누름의 버튼을 뗄 때 끌기가 아니고 다른 버튼이 끼지 않았으면 hook `OnClick(EditorViewportClick)`이다. 왼쪽·오른쪽만이고 가운데는 클릭이 아니다(UE 가운데 클릭은 Alt 축 고정만 — 뒤). gizmo가 받은 왼쪽 누름(`OnPress` 참)은 hook 몫이라 클릭이 아니다.
  - `EditorViewportClick`: `pointer`(뗀 자리·뗄 때 수정키), `button`(Left·Right), `doubleClick`(누름 이벤트 `clickCount ≥ 2`, 왼쪽만).
- **사각형 후보.** 왼쪽 누름이 gizmo에 안 닿았고(hook `OnPress` 거짓) 원근이면 누를 때 Ctrl+Alt(Shift 무관 — UE FrustumSelect 묶음 LMB·LeftControl·LeftAlt, Shift 선택), 직교면 수정키 무관(UE BoxSelect 묶음 LMB, Shift 선택)일 때 연다. 이 왼쪽은 카메라에 주지 않는다.
  - 문턱 전에 오른쪽·가운데가 눌리면 후보를 닫고 왼쪽을 카메라에 넘긴 뒤 그 버튼도 넘긴다(직교 왼쪽+오른쪽 확대 — 37장이 그대로 된다). 클릭도 아니다.
  - 문턱을 넘으면 사각형이 켜지고 걸음마다 끝점을 옮긴다(view 밖은 view 안으로 자름). 켜진 뒤에는 다른 버튼을 삼킨다(왼쪽을 뗄 때까지 — UE 끌기 도구가 capture를 쥔다).
  - 뗄 때 켜져 있으면 hook `OnMarquee(EditorViewportMarquee)`, 안 켜졌으면 왼쪽 클릭이다.
  - `EditorViewportMarquee`: `start`·`end`(출력 픽셀 — 아래 좌표, 끝 포함), `modifiers`(뗄 때 값 — UE `EndDrag`가 그때 `InputState`를 본다), `orthographic`.
- **좌표.** `EditorViewportPointer::pixel`은 viewport 물리 픽셀이다(창 좌표 − 요소 창 사각형 왼쪽 위 — 창 좌표가 이미 DPI를 곱한 물리 픽셀이다, 개정 8에서 바로잡음). 요청에 쓰는 출력 픽셀은 `floor(pixel)`을 [0, 출력 크기 − 1]로 자른 값이다(view 출력 사각형 = viewport 타깃). 점선 칠하기는 물리 픽셀을 `dpiScale`로 나눠 요소 로컬 좌표로 바꾼다.
- **사각형 그리기.** `EditorViewportView::OnPaint`가 장면 이미지·축 표시 위에 UE 기본(Crossing — `MarqueeSelectionMode` 기본) 그대로 흰 점선 사각형을 칠한다: 선 1 물리 픽셀, 점 12·틈 6 논리 픽셀(UE `FCanvasDashedBoxItem` `DashLength` 12·`DashGap` 6, canvas는 DPI로 나눈 단위), 꼭짓점은 왼쪽 위로 맞춤, 안쪽 채움 없음. UI 칠하기라 장면 프레임을 기다리지 않는다(STD255).
- **hook.** `EditorViewportInteraction`에 `OnClick`·`OnMarquee`를 더하고 기본은 아무 일도 없게 둔다(에셋 viewport hook은 고치지 않아도 된다). viewport 슬롯은 하나이므로 레벨 viewport는 합성 hook `LevelViewportInteraction`(LevelEditor)을 건다: 누름·끌기·hover는 gizmo로, 클릭·사각형은 picking으로 보낸다.

**3. 요청과 결과(EditorFramework — 공급자·등록부·셸).**
- `SceneViewProvider`에 둘을 더한다. 기본은 아무 일도 없다.
  - `Result<void> CollectEditorPicks(const render::ViewDesc& view, Array<render::EditorPickRequest>& out)`: 이번 프레임 view에 실을 요청을 더한다(`view` 필드는 등록부가 채운다). 실패하면 등록부가 더한 것을 되돌리고 셸이 그 view의 요청 없이 프레임을 보낸다.
  - `OnEditorPickResult(const render::EditorPickResult& result)`: 결과 하나를 받는다.
- `SceneViewRegistry::CollectPicks(view, out)`(이번 프레임에 채운 view의 공급자 — 아니면 NotFound), `DeliverPickResult(result)`(`result.view` 슬롯의 공급자, generation이 다르거나 등록이 없으면 버리고 Debug 한 줄).
- 셸(`ShellSceneRendering`)은 편집 view마다 `AppendViewElements`와 같은 자리에서 요청을 모아 프레임 arena에 두고 packet의 `editorPicks`로 건다. 알림을 거둘 때 `kind == ReadbackReady && value == EditorPickReadbackTag`면 `TakeReadback(notice.frame)`(readback 번호 — 결과마다 하나) → `DecodeEditorPickResult` → `DeliverPickResult`다. 꺼내기·풀기 실패는 Warning 한 번이고 그 결과는 잃는다. 잃은 요청의 번호를 모르므로 모든 공급자에 `OnEditorPickResultLost`를 부르고, 레벨 viewport는 보낸 원소를 모두 버린다(기다림이 끝나 다시 그리기가 멈춘다 — 뒤에 온 결과는 모르는 번호다). 통지 순서에 기대지 않는다(렌더 49장).
- 요청을 실은 packet의 lane 프레임 번호(`LaneSceneRenderer::Frame::FrameNumber`)를 `SceneViewRegistry::NotePickFrame(scene, frame)`이 그 World의 `RenderSceneSubsystem::NoteEditorPickFrame`에 알린다. 결과의 편집 요소 id를 컴포넌트로 되찾는 표다(렌더 49.8절 6 — BuildFrame 뒤, 다음 BuildFrame 전). 실패는 Warning 한 번이고 그 결과의 편집 요소는 빈 곳이다.
- 레벨 viewport 패널의 picking 몫(`LevelViewportPicking`, LevelEditor):
  - 요청 번호는 패널마다 1부터 늘리고 레벨이 바뀌어도 다시 쓰지 않는다(늦게 온 옛 결과가 새 요청과 짝지어지지 않게).
  - 대기열 원소는 번호·종류·자리·클릭/사각형 정보다. 상태: 대기(아직 안 실림) → 실림(`CollectEditorPicks`가 넘김) → 보냄(`OnSceneViewDrawn` — 프레임이 받아들여짐). 실렸는데 다음 `CollectEditorPicks`까지 보냄이 안 되면(프레임 거부·건너뜀) 다시 싣는다.
  - 요청을 넣으면 viewport에 다시 그리기를 청한다(Realtime이 꺼져도 다음 장면 프레임이 view를 싣는다). 대기열이 비지 않은 동안 장면 프레임마다 다시 청한다(결과 통지는 다음 프레임이 거둔다).
  - **결과는 도착 순으로 적용한다.** 이미 적용한 번호보다 앞 번호 결과는 버린다(Debug — 렌더는 요청 순으로 readback을 내므로 드물다). 결과를 적용하면 그보다 앞 번호의 보낸 원소는 대기열에서 뺀다(잃은 결과가 뒤 클릭을 막지 않는다 — 시간 대기 없음). `Rejected`(view 크기 바뀜·안 그려짐 등)는 그 원소를 아무 일 없이 닫는다(Debug).
  - 레벨이 바뀌거나 등록이 풀리면 대기열을 비운다. 모르는 번호의 결과는 버린다.

**4. 결과 → 선택(LevelEditor).**
- id → actor: `RenderSceneSubsystem::FindComponent(id)`(지난 generation이면 없음) → `Component::GetOwner()` → 레벨 문서의 살아 있는 actor. 없으면 빈 곳이다. 인스턴스가 null인 점 결과 칸과 사각형의 `elements`는 편집 요소 id다: `FindVisualizerComponent(result.frame, id)` → 같은 길로 actor(모양 선·화살표·절두체·billboard — 트리거 볼륨·PlayerStart·광원을 고른다, UE HActor hit proxy). 우선순위는 메시와 같다(UE `HPP_World`).
- 다른 Actor가 만든 Actor(개정 14 — 지형 spline의 메시, [Terrain 8.13.5절](../Terrain/08-SplineMeshes.ko.md)): `Actor::PickTarget()`이 자신이 아니면 그 Actor를 고른다. 눌린 컴포넌트는 전하지 않으므로 다시 눌러도 컴포넌트로 들어가지 않는다. 없거나 지워지는 중이면 빈 곳이다. 사각형도 같고, 같은 Actor는 한 번만 든다.
- 켜진 모드(개정 15 — [51.5절](51-EditorModes.ko.md)): 클릭의 결과는 `EditorMode::OnPicked`가 먼저 본다. 받으면 선택을 바꾸지 않는다.
- 점 결과: 1의 고르기 규칙(결과 `origin`·`size`의 가운데 칸 먼저)으로 id 하나 → actor 하나. 사각형 결과: id 집합 → actor 집합(중복 없음, Spawn 순서 — 마지막 actor가 gizmo 자리라 결정적이어야 한다). 부분만 걸려도 고른다(Crossing).
- 클릭 규칙(UEd/ViewportSelectionUtilities.cpp `ClickElement` 101–200행·`ClickBackdrop` 866–925행 → `SelectionEdit`):

  | 경우 | 맞은 actor | 빈 곳 |
  |---|---|---|
  | 왼쪽(수정키 없음·Alt만) | Replace [actor] | Clear |
  | 왼쪽 Ctrl | Toggle [actor] | 그대로 |
  | 왼쪽 Shift(Ctrl 없음) | Add [actor] | Clear |
  | 왼쪽 더블 | Replace [actor](42.7절 1) | Clear |
  | 오른쪽(Ctrl 없음) | 선택에 없으면 Replace [actor], 있으면 그대로(Shift 무관) | 그대로 |
  | 오른쪽 Ctrl | 그대로 | 그대로 |

  - Ctrl이 Shift보다 먼저다(`ClickElement` 148–170행). 제목: 맞은 actor는 "Clicking on Elements"(왼쪽·오른쪽 모두 — 146행), 빈 곳은 "Clicking Background"(924행). 오른쪽 클릭의 문맥 메뉴는 ST9c3이 결과 뒤에 연다.
- 사각형 규칙(42.1절 6): 직교 Ctrl(Shift 무관 — Ctrl 먼저) → Remove, Shift → Add, 둘 다 없음 → Replace(빈 결과면 Clear). 원근 Ctrl은 시작 조건이라 빼기가 아니다(FrustumSelectInteraction.cpp 227·392행은 Shift만 본다). 제목 "Marquee Select".
- 바뀐 것이 없으면 기록이 없다(EditCommands::Select 규칙).
- `EditCommands::Select`에 범위 제목 인자 `title`(비면 "Select")을 더한다(18장 18.6절 개정 23 — 값 명령 제목 인자와 같은 꼴, UE 기록 제목을 부르는 쪽이 준다).

**5. 외곽선 flag(LevelEditor — `LevelSelectionOutline`).**
- 레벨 문서 선택을 구독하고, 선택된 actor의 모든 컴포넌트에 `SetEditorSelection(component, Selected)`, 빠진 것에 `None`을 준다. 지난번에 표시한 컴포넌트 집합을 쥐어 차이만 보낸다. primitive가 아닌 컴포넌트는 외곽선이 없고, 고른 동안 그 컴포넌트의 선(`Component::AppendEditorSelectionLines` — 소리의 감쇠 모양, AudioSystem 3.63.13절)이 그려진다.
- 표시는 subsystem이 컴포넌트 handle 기준으로 기억한다(렌더 상태 다시 만들기·등록 해제 → 재등록에도 유지, 사라진 컴포넌트는 subsystem이 버림 — 렌더 세션 답). 그래서 Strata는 선택된 actor에 컴포넌트가 **더해질 때**만 다시 맞추면 된다: 문서 revision 통지마다 집합을 다시 모아 차이만 보낸다. 표시가 바뀌면 viewport에 다시 그리기를 청한다.
- 외곽선은 primitive에만 생긴다. 표시는 고른 동안 선이나 디버그 그림을 그리는 다른 컴포넌트도 읽는다(예: Smart Object의 모음과 자리).
- 레벨이 바뀌면 집합을 비운다(옛 World는 렌더 장면과 함께 사라진다).
- `Subdued`는 컴포넌트 선택(뒤 — STD242)이 생길 때 쓴다.
- 모양 선(Box·Sphere·Capsule)은 메시 외곽선이 없으므로 선택 표시에 따라 선 색을 바꾼다(렌더 39.5e절 `BuildVisualizerElements`, UE `GetViewSelectionColor` — PrimitiveDrawingUtils.cpp 1534–1576행): Selected는 view의 `editorSelectionColor`, Subdued는 `editorSubduedSelectionColor`, 고르지 않으면 모양 색 × 0.5^2.2(선형, UE `ApplySelectionIntensity`)다. 화살표·절두체는 UE도 바꾸지 않는다. billboard의 선택색은 흰색 + 선택색 × 2.5(1을 넘는 배율)라 sprite 색 8비트로 담지 못한다 — 렌더에 넓은 색을 요청한 뒤 잇는다(남은 일).
- 문서가 바뀔 때마다 맞추므로 두 집합을 handle 순으로 두고 나란히 훑어 차이를 낸다.
- Tryout World에는 표시하지 않는다(편집 World만).

**6. 시험.**
- EditorViewport: 끌기 문턱(2 px 이하 클릭·넘으면 끌기, 커서를 잠근 끌기도 delta 합으로 — 뗀 `position`이 누른 자리와 같아도 끌기), 문턱 전 카메라 그대로·넘는 걸음에서 쌓인 delta를 한 번에, 문턱 전 휠은 클릭 아님, 오른쪽 클릭, 더블클릭(`clickCount` 2), 다른 버튼이 끼면 클릭 아님, gizmo가 받은 누름은 클릭 아님, 클릭·사각형 수정키는 뗄 때 값(끄는 중 수정키 바뀜), 사각형 시작(원근 Ctrl+Alt만 — Alt만은 궤도, 수정키 없음은 카메라, 직교 왼쪽), 사각형 후보 중 오른쪽 누름 → 직교 확대로 넘김, 문턱 전 뗌은 왼쪽 클릭, 끝점 자름, 출력 픽셀 변환(DPI 1.5·가장자리 자름), 칠하기에 점선 조각(12·6)이 있음.
- EditorFramework: 등록부 `CollectPicks`·`DeliverPickResult`(지난 generation 버림), `CollectPicks` 실패 되돌림. 셸 알림 처리는 아래 셸 self-test가 실제 lane으로 본다.
- LevelEditor: 대기열 상태(거부 프레임 뒤 다시 실음), 도착 순 적용·앞 번호 늦은 결과 버림·잃은 결과가 뒤를 막지 않음, 레벨 바뀐 뒤 옛 결과 무시, Rejected 닫음, 고르기 규칙(자른 영역 가운데·첫 칸·모두 빔 — 가장자리 클릭), id → actor(지난 generation은 빈 곳), 클릭 규칙 표 전부(선택 결과·기록 수·제목), 사각형 규칙(Replace·빈 결과 Clear·Shift Add·직교 Ctrl Remove·직교 Ctrl+Shift Remove·원근 Ctrl은 Replace), 외곽선 표시 차이(고름·해제·컴포넌트 추가·레벨 바뀜·삭제와 undo — 문서 통지만으로), 편집 요소(가운데 요소 먼저·모르는 프레임은 빈 곳·사각형은 인스턴스와 합침), 싣기 실패 뒤 다시 싣기, 잃은 결과 뒤 기다림 끝. WorldIntegration: 모양 선 색(표시 없음·Selected·Subdued·None으로 되돌림).
- 셸 self-test: 실제 렌더로 Cube 가운데 클릭 → 결과 도착 gate → 선택이 Cube, 빈 곳 클릭 → 해제, Cube를 덮는 사각형 → 선택(시간 대기 없음 — 결과 도착 수로 gate, 상한은 실패 판정만). 레벨이 열리고 장면 연결이 준비된 때는 New Level 검사 안뿐이라, 셸이 그때 `ShellExtensions::RunSelfCheck(id, context)`로 레벨 viewport 패널 검사를 다시 부른다. 패널은 문맥의 `drawFrames`(셸 프레임 그리기)로 결과를 기다리고, 메시가 아직 안 올라왔으면 다시 누르며, 놓은 Cube와 선택 기록을 undo로 되돌린다. 이어서 TriggerBox를 놓고 세로 모서리 선을 눌러 고른다.
- 화면: 실제 에디터에서 클릭 선택·외곽선·Ctrl 토글·Shift 더하기·사각형 점선과 선택을 캡처로 직접 본다.

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD255 | 사각형 테두리는 viewport 요소의 UI 칠하기다(장면 단순 요소가 아니라 — UE canvas와 같은 자리, 장면 프레임을 기다리지 않아 커서를 바로 따른다). 모양은 UE 기본 Crossing의 흰 점선이다 | 편집 단순 요소 화면 선(개정 6 — 장면 프레임마다 한 박자 늦다), 실선(UE Window 모드 — 기본 아님) | 확정(권장안, 개정 7) |
| STD256 | 클릭·사각형 판정과 끌기 문턱은 `EditorViewportView`가 하고 hook에 `OnClick`·`OnMarquee`로 넘긴다(에셋 viewport도 같은 판정을 쓴다 — STD250 나눔). 카메라는 문턱을 넘은 뒤에 움직인다(UE click-drag) | LevelEditor 패널이 포인터를 따로 보기, 카메라 즉시 이동 + 카메라 움직임을 클릭에서 뺌(작은 손떨림이 클릭을 잃는다) | 확정(권장안) |
| STD257 | picking 요청·결과는 장면 view 공급자 길로 다닌다(`CollectEditorPicks`·`OnEditorPickResult` — 요소 그리기와 같은 길, view id 슬롯으로 짝). 결과는 도착 순으로 적용하고 앞 번호 늦은 결과는 버린다 | 셸에 별도 picking 서비스(view와 공급자를 다시 짝지어야 한다), 번호 순서 엄수(잃은 결과 하나가 뒤 클릭을 영영 막는다) | 확정(권장안) |
| STD258 | 외곽선은 선택된 actor의 모든 primitive 컴포넌트에 Selected다(UE 부모 선택 색인 0). 하위 선택색은 컴포넌트 선택 때 | 루트만 표시(UE와 다르다) | 확정(권장안) |

### 42.10 ST9c4 에셋 끌어 놓기 상세(개정 13–15)

STD248을 푼다. Asset Browser의 에셋을 레벨 viewport에 놓으면 그 에셋을 쓰는 Actor가 놓은 자리에 생긴다. 구현은 오디오 세션이 맡는다(AudioSystem 3.63.13절 — 사운드를 끌어 `AmbientSound`를 놓는 일이 첫 쓰임새다).

**1. UE 값(5.8 — UEd/LevelEditorViewport.cpp, UEd/Editor/ActorPositioning.cpp, LevelEditor/Private/SLevelViewport.cpp).**
- 끌고 들어오면 놓을 수 있는지 보고 미리보기 Actor를 만든다. 움직이면 광선이 닿은 곳으로 옮기고, 나가면 지운다. 놓으면 미리보기를 지우고 새로 만든다. 미리보기는 저장·기록(undo)·선택에 없고, 충돌이 없고, 고를 수 없다.
- 에셋에 맞는 공장이 없으면 거부하고 까닭을 보인다.
- 자리는 커서 광선이 장면에 닿은 점이다. 표면 법선 쪽으로 Actor 크기만큼 미는 식(`BoxPushOut`)이 있지만, 크기는 `ShouldCollideWhenPlacing`이 참인 컴포넌트만 센다. `StaticMeshComponent`는 늘 거짓이고(StaticMeshComponent.h 571행) 스킨 메시와 소리도 기본값 거짓이다. 그래서 메시와 소리는 닿은 점 그대로 놓인다. 회전은 표면에 맞추지 않는다(`SnapToSurface` 기본 꺼짐).
- 닿은 것이 없으면 커서 광선 쪽으로 768 cm다(`BackgroundDropDistance` — ObjectPositioning.cpp 133–145행). 미리보기와 놓기가 같은 식이다. Actor 반경을 더하는 식(`GetActorPositionInFrontOfCamera`)은 메뉴로 놓을 때만 쓴다. 직교는 거리 0이다.
- 여러 에셋은 모두 같은 자리에 놓는다. 기록은 하나("Place Objects")다. 놓은 Actor들이 선택되고 viewport가 지금 viewport가 된다.
- 머티리얼은 맞은 메시의 그 슬롯에 바른다(Shift면 모든 슬롯).

**2. 무엇을 놓는가(EditorFramework `AssetKindDesc::placement`).**
- `struct AssetPlacement { TypeId actor; StringView rootField; bool isActorField = false; }`를 에셋 종류의 등록 내용에 더한다. `actor`는 만들 Actor 타입이고, `rootField`는 그 루트 컴포넌트에서 에셋 참조를 쓸 필드 이름이다(예: `AmbientSound`의 `sound`, `StaticMeshActor`의 `staticMesh`). `isActorField`가 참이면 그 필드는 Actor 자신의 것이다(예: `FoliageVolume`의 `spawner`). 둘 다 비면 그 종류는 놓을 수 없다. 하나만 비면 등록이 InvalidArgument다. 파생 타입은 가장 가까운 종류의 것을 쓴다(`preview`와 같은 규칙 — `AssetKindRegistry::Placement`).
- 등록은 그 에셋을 아는 모듈이 한다. EditorAudio는 Sound Clip과 Sound Graph를, EditorMesh는 Static Mesh와 Skeletal Mesh를 등록한다. LevelEditor는 형식 이름을 모른다. 타입과 필드가 맞는지는 등록하는 모듈의 시험이 실제 World에 놓아 본다.

**3. 판정(LevelEditor `LevelViewportAssetDrop`).**
- `AssetDragOperation`이 아니거나 포인터가 viewport 밖(툴바 줄)이면 Unhandled다.
- 열린 편집 레벨이 없거나 Tryout 중이면 거부하고 까닭을 보인다.
- 항목마다 종류를 찾는다. 폴더이거나 `placement`가 빈 종류가 하나라도 있으면 거부하고 그 이름을 적는다("{Kind} assets cannot be placed in a level"). 일부만 놓지 않는다.
- 판정은 에셋을 열지 않는다. 놓을 때 다시 판정한다(끄는 사이 레벨이 닫혔을 수 있다).

**4. 자리(LevelEditor `LevelViewportDropLocation`).**
- 놓은 픽셀의 점 picking 하나를 다음 장면 프레임에 싣는다. 그 픽셀의 깊이가 닿은 곳이다. 요청을 실은 프레임의 카메라와 크기를 함께 기억해 그 투영으로 푼다. 카메라가 움직이는 중이어도 어긋나지 않는다.
- 원근의 깊이는 앞 방향 거리이므로 광선 방향과 앞 방향의 내적으로 나눈다. 직교는 광선 시작점에서의 거리다(`EditorViewportOrthoDepthHalfRange`만큼 뒤에서 시작한다 — view 채우기와 같다).
- 편집 요소(아이콘·모양 선)에 닿으면 그 요소의 깊이를 쓴다. UE 광선은 아이콘을 지나 뒤의 물체에 닿는다(42.7절 13).
- 닿은 것이 없으면 원근은 커서 광선 쪽으로 `LevelViewportBackgroundDropDistance`(768 cm — 1), 직교는 광선이 카메라 위치를 지나는 view 평면과 만나는 곳이다.

**5. 놓기.**
- 놓으면 대기 놓기(요청 번호·픽셀·항목)가 생기고 결과가 오면 만든다. 시간 대기는 없다. 장면 연결이 없어 그릴 수 없는 viewport면 바로 "닿은 것이 없음" 규칙(4)으로 놓는다.
- 결과를 잃었으면 새 번호로 한 번 더 묻는다. 잃었다는 알림에는 번호가 없어 다른 클릭의 것일 수 있다. 또 잃었거나 렌더러가 요청을 거부했으면 그 놓기를 버리지 않고 "닿은 것이 없음" 규칙으로 놓는다(Warning 한 줄). 싣지 못한 프레임(거부·건너뜀)이면 다음 프레임에 다시 싣는다(42.9절 3과 같다).
- 요청 번호는 클릭 picking과 겹치지 않는 구간(맨 위 bit)을 쓴다. 두 대기열은 서로의 결과를 보지 않는다.
- 그 사이 레벨이 바뀌었거나 viewport 패널이 닫히면 버린다(Warning). 장면 연결은 셸이 끝날 때만 떨어지므로 그 밖에 결과가 영영 오지 않는 경우는 없다. Tryout이 시작됐으면 배치 명령이 거부한다(Warning).
- 만들기는 `OutlinerActions::PlaceAssetActors(target, revision, items, location, tryoutRunning)`다. `PlaceMeshActor`를 대신하며, 메뉴의 도형 배치도 항목 하나로 이것을 쓴다. 여러 항목은 기록 하나이고, 하나라도 실패하면 범위를 취소해 아무것도 남지 않는다. 기록 제목은 메뉴가 "Create Actor", 놓기가 "Place Objects"다.
- label은 에셋 이름에서 고유하게 정한다. 놓은 Actor를 모두 고르고, 지금 폴더에 넣고(46.6절), 그 viewport를 지금 viewport로 하고 초점을 준다.
- 모두 놓이면 그 에셋들을 최근 배치 앞에 넣는다(36.3절 25).

**6. 미리보기 Actor(ST9c4b — 개정 15).** 끄는 동안 놓을 Actor를 실제로 편집 World에 만들어 커서를 따라 옮긴다.

(1) World 표시.
- `SpawnParams::editorPreview`(편집 데이터 빌드만)를 더한다. 편집 World가 아니면 Spawn이 InvalidArgument다. 표시는 Actor가 갖고(`Actor::IsEditorPreview` — UE `bIsEditorPreviewActor`), World는 레코드 사본으로 답한다(`World::IsEditorPreviewActor`). 만든 뒤에는 바꿀 수 없다.
- 미리보기는 Level의 `SpawnedActors`(Transient)에 든다. 그래서 저장과 Tryout 복제의 Actor 목록에 없다. 같은 목록에는 prefab이 펼친 Actor도 있으므로 목록만으로는 구별하지 않는다. 레벨 본문 저장은 미리보기의 Entity ID를 자기 것으로 세지 않고, 편입한 레벨의 "펼친 Actor가 있으면 참조 행이 있어야 한다"는 검사에서도 뺀다. 끄는 동안 자동 저장이 돌아도 결과가 같다.
- `World::ForEachActor`는 미리보기를 건너뛴다. Outliner, 모두 고르기, 숨기기, 폴더, label 정하기, Inspector의 객체 후보, navigation이 모두 이 순회를 쓴다. `FindActorsWithTag`도 건너뛴다. 모두 넘기는 `ForEachActorWithPreviews`는 렌더 장면이 늦게 연결됐을 때의 다시 훑기만 쓴다. `World::Stats`는 실제 객체 수라 미리보기도 센다.
- `Level::SpawnedActors`를 직접 읽는 곳은 스스로 거른다. 레벨 본문 저장, 정적 조명 추출(Ignis `ExtractWorld`), 저장하지 않는 네이티브 편집 데이터 경고(`LevelComponentRows`)가 그렇다. navigation 층과 스트리밍 설명은 미리보기가 갖지 않는 자료만 모으므로 거르지 않는다.
- hot reload가 Actor를 다시 만들면 표시를 잇는다. handle은 바뀌므로 끌기는 Actor를 Entity ID로 기억한다.

(2) 렌더 장면.
- 인스턴스 flag `RenderInstanceEditorUnpickable = 1u << 26`를 더한다(UE `bSelectable` 거짓). 켜진 행은 hit proxy 묶음(불투명·반투명)에서 빠진다(묶음 만들기의 `hiddenFlags`). 장면 깊이와 다른 pass에는 그대로 그린다. picking의 깊이는 hit proxy 깊이라, 이 행 뒤의 물체에 닿는다. 선택 외곽선은 이 flag를 보지 않는다.
- `RenderSceneSubsystem`은 주인 Actor가 미리보기면 이 flag를 켠다. 미리보기의 아이콘과 모양 선은 hit proxy 0으로 낸다.
- 지금 놓을 수 있는 종류는 메시와 소리뿐이라 이 두 길이면 충분하다. ISM, Terrain, Plume처럼 다른 길로 그리는 종류에 `placement`를 등록할 때는 그 길의 hit proxy도 미리보기를 빼야 한다.

(3) 끌기(LevelEditor `LevelViewportDropPreview`).
- 판정(3)이 Accept면 따라다닌다. 처음 받아들인 자리의 picking을 싣고, 결과가 오면 그 자리에 항목마다 Actor 하나를 만든다. 자리를 알기 전에는 만들지 않는다(원점에서 튀지 않는다). 충돌을 끈 뒤(`SetActorEnableCollision(false)`) 등록을 마치고 루트 필드에 에셋을 쓴다. 기록·선택·label·폴더는 건드리지 않아 문서 개정이 오르지 않는다.
- 그 뒤로는 픽셀, 카메라, view 크기 중 하나가 바뀐 때만 새로 묻는다. 물음은 한 번에 하나다. 답이 오기 전에 또 바뀌면 마지막 값만 기억했다가 답이 온 뒤 묻는다. 결과로는 위치만 옮긴다.
- 닿은 것이 없거나 거부됐으면 4의 "닿은 것이 없음" 자리다. 결과를 잃으면 다시 묻는다.
- 요청 번호는 `1ull << 62`부터라 클릭과 놓기의 번호와 겹치지 않는다.
- 놓으면 미리보기를 그 자리에 세워 두고, 놓기가 끝나는 때(만들었거나 실패했거나 버렸거나) 지운다. 놓은 Actor가 나타나기 전에 비는 프레임이 없다. 놓지 않고 나가거나 취소하거나 판정이 거부로 바뀌면 바로 지운다.
- 하나라도 만들지 못하면 만든 것을 모두 지우고 Warning 한 줄을 남긴다. 끌기가 viewport를 나갔다 들어올 때까지 다시 만들지 않는다. 놓기는 그대로 된다.
- 나갔다는 알림 없이 다른 항목의 끌기가 오면 앞의 미리보기를 지우고 새로 시작한다.
- 레벨이 바뀌면 앞 World가 이미 닫혔으므로 handle만 잊는다. viewport 패널이 닫히면 지운다. 장면을 그리지 않는 viewport에서는 미리보기를 만들지 않는다.
- 소리는 내지 않는다(편집 World에서는 원래 재생하지 않는다).

**7. 뒤로 미루는 것.** 머티리얼을 메시에 바르기, 배치 목록 항목 끌기, OS 파일 끌기, 이동 격자 맞춤(STD249가 온 뒤), 꼭짓점 맞춤, 놓은 에셋을 최근 배치 목록에 넣기(목록이 기본 도형만 푼다 — 36.3절 24).

**8. 시험.**
- EditorFramework: `placement` 등록 검사(둘 다 빔·하나만 빔)와 파생 타입 조회.
- LevelEditor: 자리(원근 가운데와 가장자리 픽셀, 직교, 닿은 것 없음), 판정 표(소리·메시·폴더 섞임·배치 없는 종류·레벨 없음·Tryout·viewport 밖), 놓기(결과 도착, 카메라를 움직인 뒤 온 결과, 거부, 잃음, 거부된 프레임 뒤 다시 싣기, 레벨이 바뀐 뒤, 클릭 대기열과 섞인 번호), `PlaceAssetActors`(둘을 놓고 undo 하나, 하나가 실패하면 남는 것 없음, label 겹침, 모두 선택).
- World: 미리보기 Spawn(편집 World가 아니면 거부), `ForEachActor` 두 가지, `SpawnedActors`에 들어감, 다시 만들기 뒤 표시. tag로 찾기에서 빠짐. LevelAssets: 미리보기가 있을 때와 없을 때의 레벨 본문이 같음(편입한 레벨 포함). Ignis: 미리보기 메시는 굽는 장면에 없음.
- 렌더러: flag 행이 hit proxy 묶음에서 빠지고 base 묶음과 선택 묶음에는 남음. WorldIntegration: 미리보기 메시의 flag와 아이콘의 hit proxy 0.
- 미리보기: 첫 결과 전에는 Actor 없음, 따라 옮기기, 물음이 하나씩, 답을 기다리는 동안의 마지막 자리, 잃음·거부, 나감·취소·거부로 바뀜·레벨 바뀜, 놓기가 끝날 때까지 남음, 문서 개정·선택·Outliner가 그대로.
- EditorAudio·EditorMesh: 등록한 종류마다 Actor를 만들고 루트 필드에 에셋을 써 본다.
- 셸 self-test: 실제 렌더로 Cube 위에 에셋을 놓기 → 결과 도착 → Actor가 Cube 앞면의 그 픽셀에 있음. 미리보기가 보인 뒤 커서를 옮겼다 되돌려 다시 물어도 미리보기가 Cube 앞면의 그 픽셀에 있음(자기에게 걸리지 않음). 놓기 전에 끌고만 있는 동안의 미리보기를 `LevelViewportDropPreview.ppm`으로 남긴다. 되돌리기까지 본다. SoundGraph 편집기의 검사가 만든 소리가 있으면 그것도 놓고, 감쇠 선이 생길 때까지 기다린다. 선 자료가 생긴 것과 그 선이 화면에 그려진 것은 다르므로, 놓은 소리가 선택 표시를 받았는지 본 뒤 장면 프레임이 하나 더 그려지기를 기다려(`EditorViewportView::DrawnSceneFrames` — 프레임을 채워 보낸 자리에서 센다) 캡처한다.
- 화면: 놓은 메시(`LevelViewportAssetDrop.ppm`), 놓은 소리의 아이콘과 감쇠 선(`LevelViewportSoundDrop.ppm`)을 캡처로 본다.

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD349 | 놓을 Actor와 필드는 에셋 종류의 등록 내용(`AssetKindDesc::placement`)이다 | 새 등록부(같은 형식을 두 번 등록한다), LevelEditor의 형식 표(모듈 경계를 넘는다) | 확정(권장안) |
| STD350 | 자리는 놓은 뒤의 점 picking 하나로 정한다. 표면 법선은 구하지 않는다(메시와 소리는 UE도 밀지 않는다 — 1) | 물리 광선(충돌이 없는 메시에 닿지 않고 편집 World에는 물리 장면이 없을 수 있다), 이웃 점으로 법선 구하기(쓸 곳이 없다) | 확정(권장안) |
| STD351 | 결과를 두 번 잃은 놓기는 커서 광선 쪽 배치 거리에 놓는다 | 버리기(사용자가 놓은 것이 사라진다) | 확정(권장안) |
| STD352 | 미리보기 표시는 Actor가 갖고 `ForEachActor`가 기본으로 건너뛴다 | 쓰는 곳마다 거르기(새로 생기는 곳이 빠뜨린다), 미리보기 전용 World(지금 장면과 함께 그릴 수 없다) | 확정(권장안) |
| STD353 | 미리보기는 첫 picking 결과 뒤에 만들고 놓기가 끝날 때 지운다 | 바로 만들기(자리를 모르는 프레임이 보인다), 놓는 순간 지우기(UE — 우리 놓기는 결과를 기다려 비는 프레임이 생긴다) | 확정(권장안) |

단계: ST9c4a(1–5·8), ST9c4b(6 — World·렌더러 기반 포함).

### 42.11 ST9c5 스냅 상세(개정 23)

사용자 지시(2027-01-02): "뷰포트에 스냅 관련된 게 하나도 없다. 언리얼을 참고해서 동일하게 구현해야 한다". 범위와 값은 UE 5.8.4 소스에서 확인한 그대로다. 확인한 곳: UEd/ViewportToolbar/UnrealEdViewportToolbar.cpp(메뉴), LevelEditor/Private/ViewportToolbar/LevelEditorSubmenus.cpp(레벨 전용 항목), UEd/Settings/LevelEditorViewportSettings.h와 BaseEditorPerProjectUserSettings.ini(값), EditorInteractiveToolsFramework의 EditorTRSGizmo.cpp(끌기 맞춤)와 ViewportSnapToggleInteraction(누르고 있는 키), UEd/Editor/VertexSnapping.cpp, UEd/LevelEditorViewport.cpp(표면).

**1. 설정.** 스냅 값은 모든 viewport가 함께 쓴다. 공용 모듈 EditorViewport의 `EditorViewportSettings`(Editor branch `LevelViewportControls` 절, Editor Preferences의 Viewports)에 둔다. 이 타입은 LevelEditor에 있던 `LevelViewportControlSettings`를 옮긴 것이고, 절 이름이 그대로라 저장한 값도 그대로다(STD454). 읽고 쓰는 곳은 `EditorViewportSnapping`이다.

| 필드 | 처음 값 |
|---|---|
| `powerOfTwoLocationGrid` | 꺼짐 |
| `locationGridSizes` / `powerOfTwoLocationGridSizes` | 1·5·10·50·100·500·1000·5000·10000 / 1·2·4·…·8192 |
| `rotationGridAngles` / `rotationDivisionAngles` | 5·10·15·30·45·60·90·120 / 2.8125·5.625·11.25·22.5 |
| `scaleGridSizes` | 10·1·0.5·0.25·0.125·0.1·0.0625·0.03125 |
| `snapLocation`·`snapRotation`·`snapScale` | 모두 켬 |
| `locationGridIndex`·`rotationGridIndex`·`scaleGridIndex` | 2(10 cm)·1(10°)·3(0.25) |
| `rotationGridMode` | `Common`(다른 값은 `DivisionsOf360`) |
| `preserveNonUniformScale` | 켬 |
| `snapToSurface`·`surfaceOffset`·`rotateToSurface` | 꺼짐·0·켬 |
| `snapToActors`·`actorSnapScale` | 꺼짐·1(거리 100 픽셀에 곱한다) |
| `snapToVertices` | 꺼짐 |
| `gizmoScale` | 1(0.1–10) |

소켓 스냅은 설정이 아니라 편집기를 켜 둔 동안의 상태다(UE `GEditor->bEnableSocketSnapping`). 격자 크기를 고르면 그 스냅이 켜지고, 표면 띄움 거리나 면 맞춤을 바꾸면 표면 스냅이 켜진다(UE — 값을 고치는 사람은 스냅도 원한다고 본다). 번호가 목록을 벗어나면 가까운 끝 값이고, 목록이 비었거나 값이 양수가 아니면 그 스냅은 맞추지 않는다.

**2. 메뉴와 펼침.** Transform 묶음 바로 뒤에 Snapping 콤보(아이콘만, 차례 900)가 선다. 메뉴 묶음 "Snapping"의 순서는 Surface, Location, Rotation, Scale, Actor, Socket, Vertex다. 앞의 넷은 콤보 뒤에 분할 단추로 펼쳐진다: 왼쪽은 켜고 끄기, 오른쪽은 지금 값(표면 띄움 거리, 격자 크기, 각도에 °, 크기)이고 누르면 값을 고른다. Actor, Socket, Vertex는 레벨 viewport에만 있다. 2D 레이어 스냅은 레이어 기능이 없어 두지 않는다. Transform 메뉴 끝의 "Gizmo" 묶음에는 Gizmo Scale 칸과 Preserve Non-Uniform Scale이 있다. 하위 메뉴 항목은 명령의 단축키를 보인다.

**3. 명령.** 셋 "EditorViewport"에 Grid Snap, Rotation Snap, Scale Snap, Toggle Current TRS Snap(X), Surface Snapping(Z), Rotate to Surface Normal, Hold to Enable Vertex Snapping(V), 격자 크기 줄이기·키우기(`[`·`]`), 회전 각도 줄이기·키우기(Shift+`[`·Shift+`]`), 그리고 레벨 viewport가 묶는 Actor(Ctrl+Shift+K), Socket, Vertex를 더한다.

**4. 누르고 있는 키.** X는 지금 기즈모 모드의 격자(회전이면 회전, 크기면 크기, 그 밖은 이동), Z는 표면 스냅이다. 수정키가 없을 때만 받는다. 꺼져 있으면 누르는 순간 켜고, 0.2초 안에 떼면 켠 채로 두며 그보다 오래 누르면 뗄 때 끈다. 켜져 있으면 누르는 동안 아무 일도 없고 0.2초 안에 뗄 때만 끈다. 초점을 잃으면 누르기 전으로 되돌린다. V는 짧게 눌러도 누르는 동안만 정점 스냅을 켜고, 정점 스냅 명령이 있는 레벨 viewport에서만 받는다. 기즈모를 끄는 중에도 받는다. 시각은 입력을 받은 쪽이 넘겨 시험이 시간을 기다리지 않는다. 누르는 동안의 값은 파일에 쓰지 않고, 뗄 때나 초점을 잃을 때 정해진 값만 쓴다. 편집 모드나 도구가 먼저 받은 키는 스냅 키가 아니다. 단추를 눌러 카메라를 옮기는 중에도 받지 않는다(Z는 그때 화각 키다).

**5. 격자 맞춤.** `SnapToIncrement(v, g)`는 부호를 떼고 `|v|/g`의 정수부를 쓰며 나머지가 g/2보다 클 때만 올린다.

- 이동: 잡은 좌표계 틀의 축마다, 이미 옮긴 자리에서 커서까지 남은 거리를 맞추고 맞춘 만큼 옮긴다. 화면 이동은 화면 틀(앞·오른쪽·위)이다. 그래서 격자 크기를 끄는 중에 바꿔도 지금 자리에서 이어진다. world 격자점이 아니라 시작 자리에서 격자 크기만큼씩 움직인다.
- 회전: 이미 돌린 각에서 남은 각을 맞추고 맞춘 만큼 돌린다(축 고리, 화면 고리, 접선 끌기, arcball).
- 끄는 중에 스냅을 켜면 그때까지 옮기거나 돌린 양을 먼저 격자에 맞춘다. 끄면 커서를 바로 따라간다.
- 크기: 시작 대비 비의 변화(비−1)를 맞춘다. 격자가 1보다 크고 맞춘 값의 크기가 1보다 크면 1을 줄여 결과가 격자 배수가 되게 한다. 대상의 크기는 시작 크기 × 비다(UE 5.8의 새 기즈모는 대상마다의 `ModifyScale`을 부르지 않는다). 그래서 축 사이의 비가 늘 지켜진다. `preserveNonUniformScale`을 끄면 잡은 축마다 결과 크기를 격자점에 맞춘다(UE `SnapScale`의 꺼짐 가지 — UE의 새 기즈모에서는 이 설정이 아무 일도 하지 않는데, 그것은 결함으로 보고 뜻을 살렸다, STD458).
- 모드의 대상과 에셋 편집기의 기즈모도 같은 값을 쓴다.

**6. 정점 스냅.** 이동 끌기에서 켜져 있으면 옮긴 자리를 메시 정점에 맞춘다. 켜져 있는 동안 이동 격자, 표면, Actor 맞춤은 하지 않는다(정점은 격자에 있지 않다 — UE `IsSnapToGridEnabled`).

- 대상: 움직이는 것들의 범위와, 옮길 자리에서 3 m 안의 상자를 합친 곳에 닿고 화면에 보이는 Actor다. 고른 것과 그 자식, 에디터에서 숨긴 Actor는 뺀다.
- 축과 평면 끌기: 옮길 자리보다 앞(이동 방향)에 있는 정점 가운데 그 방향의 거리가 가장 짧은 것을 고르고, 그 정점이 놓인 평면까지만 옮긴다.
- 화면 이동: 커서 아래의 Actor가 있으면 그 Actor만, 없으면 위의 대상 전부에서 화면의 커서에 가장 가까운 정점으로 옮긴다. 카메라를 등진 정점과 카메라에서 50 m보다 먼 정점은 뺀다.
- 기다림: 정점까지 남은 거리가 끈 거리보다 길면 그 걸음은 움직이지 않는다(직교 화면은 픽셀로 잰다). 대상 Actor가 하나도 없으면 커서를 그대로 따라간다.
- 표시: 맞춘 Actor의 정점을 점(RGB 17, 105, 238 — 원근 4, 직교 5)으로 보인다. 놓거나 다른 Actor로 바뀌면 0.15초 동안 줄며 사라진다. 그동안만 프레임 타이머가 돈다.
- 정점: 메모리에 있는 가장 자세한 LOD를 끌기 하나 동안 읽어 둔다. 스킨 메시는 기본 자세다. 휘는 메시는 휜 자리이고 뒷면을 가리지 않는다. 인스턴스는 위의 상자에 닿는 것만 본다. 정점을 읽을 수 없는 컴포넌트는 Actor의 자리 하나다.

**7. 표면 스냅.** 축 하나를 끄는 것이 아닌 이동에서 켜져 있고 정점 스냅이 꺼져 있으면, 옮긴 자리의 화면 점으로 쏜 광선(평면 끌기는 평면 법선을 따라 보는 쪽 선)이 맞은 가장 가까운 면으로 옮긴다. 고른 것, 볼륨, 보이지 않는 것, 시작부터 파고든 것은 뺀다. 자리는 맞은 점에서 법선 쪽으로 `surfaceOffset`이나 대상 범위가 박히지 않을 거리 가운데 큰 쪽만큼 띄운다. `rotateToSurface`면 시작 회전의 위쪽을 법선에 맞춘다. 맞은 것이 없으면 그대로 옮긴다.

- 광선은 1e7 cm(100 km)까지 쏘고, 맞은 점의 앞뒤 1 m를 다시 쏴 긴 광선의 오차를 없앤다. 복합 충돌을 본다. 평면 끌기의 선은 화면 절두체 안의 구간만 쓴다.
- 충돌 도형 컴포넌트와 에디터에서 숨긴 Actor도 지나간다.
- 맞추는 축은 대상마다 다르다. 빛과 데칼은 앞쪽(+X)의 반대, 나머지는 위쪽(+Z)이 법선을 본다.
- 박히지 않을 거리는 루트가 충돌 도형이면 그 크기에서, 빛이면 한 변 50 cm의 상자에서 구한다. 메시는 UE처럼 띄우지 않는다.
- 면을 벗어나거나 끄는 중에 끄면 마지막 회전은 남고 자리만 커서를 따라간다. 값 글은 실제로 옮긴 거리를 보인다.
- 편집 모드의 대상과 에셋 편집기에는 장면 맞춤(7·8)이 없다.

**8. Actor 스냅.** 이동 격자가 꺼져 있을 때만 일한다. 축·평면 이동은 커서 광선, 나머지는 기즈모 자리의 광선에 맞은 Actor 가운데 화면에서 가장 가까운 것의 자리가 `actorSnapScale × 100` 픽셀 안이면 그 자리로 옮긴다(축·평면은 그 성분만).

**9. 소켓 스냅.** 켜져 있으면 에디터에서 숨기지 않은 Actor의 모든 소켓(본은 뺀다)에 선 열둘의 마름모(크기 2에 소켓의 월드 크기를 곱함, RGB 255, 128, 128, 앞에 그림)를 그린다. 마름모를 왼쪽 클릭하면 고른 Actor들을 그 소켓에 붙인다.

- 상태는 설정에 저장하지 않는다. `LevelViewportTracker`가 쥐어 모든 레벨 viewport가 함께 쓰고, 바꾸면 모두 다시 그린다.
- 판정은 마름모의 선에서 5픽셀(DPI 배율을 곱함) 안이다(UE `HitProxySize`). 여럿이면 커서에 가까운 것, 같으면 카메라에 가까운 것이다. 기즈모가 먼저 받고, 소켓이 받은 클릭은 선택을 바꾸지 않는다.
- 붙이기: 루트의 위치와 회전을 소켓에 맞추고 월드 크기는 지킨다(STD462). 기록 하나이고 제목은 "Level Socket Clicked"다. 이미 그 Actor에 붙어 있어도 다른 소켓으로 옮긴다.
- 붙일 수 없는 Actor(자기 자신, 자손, 루트 없음, 움직임이 맞지 않음, prefab 인스턴스)는 빼고 나머지를 붙인다. 까닭은 오류 알림 "Attachments Failed!"로 보인다. 고른 것이 없으면 아무 일도 없다.
- 고유한 기즈모를 쓰는 편집 모드와 구조를 바꿀 수 없는 World(도는 게임)에서는 그리지도 받지도 않는다.
- 정적 메시의 소켓 조회는 [엔진 런타임 30.3.1절](../EngineRuntime/30-MeshComponents.ko.md)이 정한다.

**10. 배치.** 에셋을 끌어 놓거나 메뉴로 놓을 때 이동 격자가 켜져 있으면 자리를 world 격자점에 맞춘다. 표면 스냅이 켜져 있고 `rotateToSurface`면 놓는 면의 법선에 맞춘다. 표면 스냅이 켜져 있으면 놓는 픽셀의 광선이 맞은 점을 쓰고 `surfaceOffset`만큼 띄우며, 맞은 것이 없으면 picking의 자리를 쓴다. 격자를 먼저 맞추고 띄움은 그 뒤에 더한다. 끄는 동안의 미리보기도 같은 자리와 회전이다. 메뉴로 놓을 때는 격자만 맞춘다.

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD454 | 스냅 값은 공용 모듈의 설정 하나다. UE처럼 레벨 viewport와 에셋 편집기가 같은 값을 쓴다 | viewport마다 따로 저장(UE와 다르다) | 확정(권장안) |
| STD455 | 끌기 맞춤은 `EditorViewportGizmoDrag`가 한다. 쓰는 쪽은 지금 스냅 값만 넘긴다. 정점·표면·Actor처럼 장면을 아는 맞춤은 레벨 viewport가 그 결과에 더한다 | 쓰는 쪽마다 맞추기(에셋 편집기가 빠진다) | 확정(권장안) |
| STD456 | 배치에서 쓰는 world 격자점 맞춤과 끌기의 상대 맞춤을 나눈다(UE와 같다) | 끌기도 world 격자점에 맞추기 | 확정(UE) |
| STD458 | Preserve Non-Uniform Scale을 끄면 축마다 결과 크기를 격자에 맞춘다. 켠 기본 상태는 UE와 같다 | UE의 새 기즈모처럼 꺼도 달라지지 않게 두기(켜고 끌 까닭이 없는 메뉴가 된다) | 확정(권장안) |
| STD459 | 끌어 놓은 에셋도 종류와 상관없이 위쪽(데칼은 앞쪽의 반대)을 면의 법선에 맞춘다 | UE의 기본 factory처럼 회전을 지우기(설정을 켜도 대부분의 에셋이 눕지 않는다) | 확정(권장안) |
| STD460 | 정점 스냅은 인스턴스 메시의 인스턴스마다, 휘는 메시의 휜 자리마다 맞춘다 | UE처럼 인스턴스를 무시하고 휘기 전의 정점에 맞추기(보이는 꼭짓점에 붙지 않는다) | 확정(권장안) |
| STD461 | V는 정점 스냅 명령이 있는 viewport에서만 받는다 | 모든 viewport에서 받기(에셋 편집기에서 아무 일도 없이 키만 먹는다) | 확정(권장안) |
| STD462 | 소켓에 붙이면 위치와 회전을 소켓에 맞추고 월드 크기는 지킨다 | UE 5.8처럼 월드 변환을 지키고 붙이기만 하기(이름과 툴팁은 스냅인데 Actor가 움직이지 않는다 — 결함으로 본다) | 확정(권장안) |

단계: ST9c5a(1–5), ST9c5b(7·8·10), ST9c5c(6), ST9c5d(9).

시험: 계산(반올림 경계, 음수, 유한하지 않음, 격자 10의 크기), 끄는 중 켜고 끄기와 격자 바꾸기, 누르고 있는 키의 네 경우와 초점 잃음, 설정을 쓰고 다시 읽기, 번호가 벗어난 목록, 메뉴 항목과 펼친 글, 비 지키기를 끈 크기, 표면·Actor·정점·소켓은 실제 World로 맞음·안 맞음.

### 42.12 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-19 | 초안: 범위, UE 확인(클릭 규칙·hit proxy·외곽선·gizmo·편집 명령), 결정 STD240–STD249, 렌더 요청 SP-RN2a·b, 단계 ST9c1–ST9c5 |
| 2 | 2026-12-19 | ST9c2 상세(42.8절): UE 5.8 기본 gizmo는 TRS gizmo로 바로잡음(42.1절 4), STD244·STD245 고침(끌기는 Transaction — actor마다 값), 결정 STD250–STD253, 툴바 Transform 묶음을 ST9c2로 |
| 3 | 2026-12-19 | 42.8절 3 겹침(뒷면 버림·화가 순서), 4 여러 actor 크기는 위치도 옮김(UE EditorApplyScale)·조상 선택 actor 뺌·부모 틀·최소 크기, 5 Alt 누름은 ST9c3까지 받지 않음 |
| 4 | 2026-12-19 | 구현 리뷰 반영: 42.8절 1·4 크기 끌기를 UE FromStart·Directional(누른 자리 기준 ÷ 113 화면 픽셀)로 바로잡음, 1 hover 굵기는 선 요소·고리 관에만(UE 그대로), 3 고리 깊이 기준점, 4 쓰기는 `SceneComponent::TryRelativeTransformForWorld`(절대 성분)·바뀐 위치만 씀·실패하면 끌기 전체 취소·시작 광선이 못 맞히면 거부, 5 초점을 hook보다 먼저, 7 시험 보강 |
| 5 | 2026-12-19 | 구현 리뷰 2차: 42.8절 4 시작 크기 0 축은 UE Offset 방식, 변환 불가 actor는 시작 때 뺌, 항등 걸음은 위치 셈 안 함, 최소 크기 부호는 값의 것, 5 창 자리 모르는 왼쪽 누름은 삼킴, 42.7절 8(최소 크기는 Rocks 차이) |
| 6 | 2026-12-19 | 사각형 선택(사용자 보고 — 계획에서 빠졌던 기본 조작): 42.1절 6 UE 확인, STD254, SP-RN2a 사각형 요청, ST9c1에 포함, 42.6절 시험, 42.7절 9(직교 판정 차이). 렌더에 SP-RN2a·b 최우선 요청 |
| 7 | 2026-12-19 | ST9c1 상세(42.9절): UE 값(클릭 문턱·더블클릭·hit proxy 고르기·외곽선 색인), 입력 판정(`OnClick`·`OnMarquee`), 요청·결과 길(공급자 `CollectEditorPicks`·`OnEditorPickResult`, readback 번호마다 결과 — 렌더 49장), 클릭·사각형 규칙 표, `Select` 제목 인자(18장 개정 23), 외곽선 flag, 시험. STD255–STD258, STD254 테두리는 UI 칠하기로. 42.1절 4의 낡은 42.9절 참조 정정. 리뷰 반영: UE 5.8 기본은 ITF 경로라 42.1절 1·6을 고쳐 씀(끌기 문턱 2 px·카메라는 문턱 뒤·카메라 움직인 누름은 클릭 아님·수정키는 뗄 때·Crossing 점선·제목 "Clicking on Elements"·직교 Ctrl이 Shift보다 먼저), 커서 잠금 아래 끌기 거리는 delta 합, 사각형 후보 중 다른 버튼, 합성 hook, 출력 픽셀 변환, 자른 영역 가운데, 도착 순 적용, 외곽선 표시 유지(렌더 답), 42.7절 1 바꿈·10–12 |
| 8 | 2026-12-19 | 42.9절 2 좌표: `EditorViewportPointer::pixel`은 viewport 물리 픽셀(창 좌표가 물리 픽셀 — `Geometry` layout이 DPI를 곱한다), 출력 픽셀은 `floor(pixel)`, 점선은 `dpiScale`로 나눠 로컬로 |
| 9 | 2026-12-19 | 사용자 보고("선택 모드가 없다 — 이동·회전·크기만 있다"): 42.8절 5에 Select 모드(UE `SelectMode` Q — `WM_None`, gizmo 없음·순환 안 함), 툴바 모드 버튼 넷, STD277 |
| 10 | 2026-12-22 | ST9c1b 구현 반영(42.9절): `CollectEditorPicks`는 `Result<void>`, 버린 결과 로그는 Debug, 대기 중 다시 그리기, 사각형 집합은 Spawn 순서, 외곽선은 문서 revision마다 차이만 다시 맞춤, self-test 길(`RunSelfCheck`·`drawFrames`). ST9c1c: 편집 요소 고르기(`NotePickFrame`·`FindVisualizerComponent`)와 모양 선 선택색. 리뷰 반영: 잃은 결과 알림(`OnEditorPickResultLost`), 싣기 실패한 프레임이 원소를 보냄으로 적지 않음, 외곽선·사각형 집합을 정렬로 |
| 11 | 2026-12-22 | 사용자 보고("기즈모에 UE 가이드가 하나도 없다"): 42.8절 8 끌기 가이드(ST9c2b) — UE 5.8 값, UI 층 그리기 STD286(STD252를 대신함), 크기 머리 이동·평면·균일의 축 표시 STD287, 거리 단위·소수 규칙 |
| 12 | 2026-12-22 | 사용자 요청("UE 5.8에는 parent 스페이스가 있다"): 42.8절 9 Parent 좌표계(ST9c2c) — UE 5.8 확인, 좌표계 셋 STD296, 부모 없음 STD297, 좌표계 메뉴 |
| 13 | 2026-12-23 | 지형 세션(렌더 45.2.13절 TNR1e): 지형을 클릭하면 component를 고른다, 외곽선을 소유 Actor마다 묶는다, 직접 고른 컴포넌트는 `SelectedComponent` |
| 14 | 2026-12-25 | ST9c4 상세(42.10절): `AssetKindDesc::placement`, `LevelViewportAssetDrop`, 점 picking 하나로 자리 정하기, `PlaceAssetActors`, 미리보기 Actor(ST9c4b), 결정 STD349–STD351. 42.9절 5: 뷰포트 아이콘이 있는 컴포넌트도 선택 표시를 받는다 |
| 15 | 2026-12-25 | 42.10절 리뷰 반영: 패널이 닫힐 때 기다리던 놓기를 버리고 Warning, self-test가 소리도 놓아 감쇠 선을 봄, 패널 시험이 실제 view 등록부의 길(싣기·결과·잃음)을 지남 |
| 16 | 2026-12-25 | ST9c4b 상세(42.10절 6): World 표시 `SpawnParams::editorPreview`와 `ForEachActor` 규칙, 렌더러 `RenderInstanceEditorUnpickable`, `LevelViewportDropPreview`, 결정 STD352·STD353. 정정: 닿은 것이 없을 때의 거리는 768 cm다(반경을 더하는 식은 메뉴 배치만 쓴다) |
| 17 | 2026-12-26 | 42.10절 8: 소리 캡처가 감쇠 선보다 먼저 그린 장면을 담던 것 수정 — 선 자료가 생긴 뒤 그려진 장면 프레임 수로 기다린다 |
| 18 | 2026-12-26 | 42.9절 5: 선택 표시를 primitive만이 아니라 고른 actor의 모든 컴포넌트에 준다. `Component`만 있는 Actor(Smart Object의 모음)도 고른 동안 디버그 그림을 그린다 |
| 19 | 2026-12-27 | 42.10절 5: 놓은 에셋을 최근 배치에 넣는다(36.3절 25, STD369) |
| 20 | 2026-12-25 | 지형 세션(Terrain TN10b2): 다른 Actor가 만든 Actor를 누르면 만든 Actor가 골라진다(`Actor::PickTarget`, 42.9절 4) |
| 21 | 2026-12-25 | 지형 세션(Terrain TN10b3): 클릭의 결과를 켜진 편집 모드에 먼저 묻는다(`EditorMode::OnPicked`, 51장 개정 12) |
| 22 | 2027-01-01 | 식생 세션(Foliage FL3a1): 모드에 묻는 것이 맞은 인스턴스의 번호도 준다. 사라진 인스턴스의 옆 칸은 모드에 주지 않는다(51장 개정 14) |
| 23 | 2027-01-02 | 사용자 지시(스냅을 UE와 같게): 42.11절 스냅 상세. STD249에서 뒤로 미뤘던 2의 거듭제곱 격자와 360 나눔 각도를 넣고, 결정 STD454–STD456을 더함. 개정 이력은 42.12절로 옮김 |
| 24 | 2027-01-02 | 사용자 보고: 평면 이동에 값 글이 없다. 42.8절 8의 값 글을 모든 끌기로 넓힘(STD457). 42.11절 5의 크기 맞춤을 UE 새 기즈모의 실제 경로로 바로잡음(STD458) |
| 25 | 2027-01-02 | ST9c5b 구현: 42.11절 7·10에 광선, 맞추는 축, 띄움, 배치 순서를 적고 STD459를 더함 |
| 26 | 2027-01-02 | ST9c5c 구현: 42.11절 6을 대상, 고르는 규칙, 기다림, 표시, 정점 읽기로 나눠 적고 4의 V와 7의 조건을 바로잡음. STD460·STD461을 더함 |
| 27 | 2027-01-02 | ST9c5d 구현: 42.11절 9에 상태, 판정, 붙이는 규칙, 거부를 적고 STD462를 더함 |
| 28 | 2027-01-03 | 레벨 viewport 메뉴를 UE와 다시 대조: 직교 보기는 Unlit으로 시작, 카메라 속도와 Frame Selected를 "Camera Movement" 하위 메뉴로(에셋 미리 보기는 그대로 Movement 묶음), 시각화는 View Mode 묶음에 이어지고 차례는 Ray Scene·Polyte·Distance Field·Radia·Layered Surface·Virtual Shadow, Settings 메뉴 머리 "Controls", Performance 메뉴 머리 없음, 툴팁 글, 좁아질 때 남는 차례(Transform·Settings 1000, Snapping 900, 나머지 800, 미리 보기 장면 1100). 빌드와 화면 확인 전 |
| 29 | 2027-01-03 | 사용자 보고("뷰포트에서 우클릭시 컨텍스트 메뉴가 언리얼에는 나오는데 우리는 없어"): 42.13절 오른쪽 메뉴. STD247을 UE 5.8의 실제 차례(STD464)로 바꾸고 STD465를 더함 |

### 42.13 오른쪽 메뉴 상세(개정 29)

UE 5.8(`LevelViewportClickHandlers`, `LevelEditorContextMenu.cpp` 285–626행·844행)에서 확인한 것과 같다.

1. **여는 때.** 끌지 않은 오른쪽 클릭의 선택이 끝난 뒤다(`LevelViewportPicking::SetOnMenu`). 누른 것이 골라져 있지 않으면 그것만 고른 뒤 연다. 빈 곳이면 선택을 그대로 두고 연다. Ctrl을 누른 클릭, 편집 모드가 받은 클릭, 거부하거나 잃은 결과는 열지 않는다. 결과는 몇 프레임 뒤에 오므로 그사이에 다시 누르기 시작했으면(비행) 열지 않는다.
2. **메뉴 둘.** 고른 것이 있으면 `LevelEditor.ActorContextMenu`, 없으면 `LevelEditor.EmptySelectionContextMenu`다(`RegisterLevelViewportMenus`). 문맥 객체는 `LevelViewportPanel`과 `LevelEditorMenuContext`다.

   | 메뉴 | 묶음 | 항목 |
   |---|---|---|
   | Actor | Asset Options(`ActorAsset`) | Browse to Asset(s), Edit, Place Actor ▸ |
   | Actor | View Options(`ActorView`) | Focus Selected, Go Here, Move Camera to Object, Move Object to Camera |
   | Actor | Actor Options(`ActorOptions`) | Select Immediate Children, Edit ▸, Visibility ▸, Attach To ▸, Detach |
   | Actor | Preview(`ActorPreview`) | Keep Simulation Changes(도는 게임의 Actor) |
   | 빈 선택 | General(`General`) | Select All, Place Actor ▸ |

3. **Outliner와 같은 묶음.** Asset Options와 Actor Options는 `LevelActorMenu`가 채우고 명령도 잇는다. Outliner와 viewport가 하나씩 갖는다. 레벨 스크립트 항목은 UE처럼 Outliner에만 있다. Rename은 행이 있는 Outliner의 Edit에만 있다.
4. **누른 자리.** 결과의 깊이로 정한다(`LevelViewportDropLocation`). `LevelEditorMenuContext::location`에 담아 Place Actor가 그 자리를 격자에 맞춰 쓴다. 비어 있으면 전처럼 카메라 앞이다.
5. **View Options.** Go Here는 누른 자리를 가운데로 한 반 크기 500cm의 상자에 카메라를 맞춘다. Move Camera to Object는 처음 고른 것의 자리와 회전을 카메라에 준다(원근에서만). Move Object to Camera는 고른 루트를 모두 카메라의 자리와 회전으로 옮긴다. 크기는 그대로이고 기록 하나다("Snap Object to View" — `MoveLevelSelectionTo`). 단축키는 셋 다 없다.

| 번호 | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD464 | 메뉴의 묶음과 차례는 UE 5.8 그대로다. 엔진에 없는 기능의 항목은 두지 않는다 | 눌러도 아무 일이 없는 항목을 꺼진 채 두기 | 확정(UE) |
| STD465 | viewport와 Outliner가 `LevelActorMenu`로 같은 묶음을 채운다 | 패널마다 따로 짓기(글과 차례가 갈라진다) | 확정(권장안) |

아직 없는 항목: Pilot, Play From Here, Transform·Snapping·Pivot·Group·Level 하위 메뉴, 컴포넌트만 골랐을 때의 Component 묶음(Select Owner). Outliner 메뉴의 View Options도 남았다.

시험: `LevelViewportPicking_RightClickOpensMenuAfterSelecting`, `LevelViewportPanel_MovesObjectToCameraAndBack`, `LevelEditorCommands_DefinesSelectionCommands`.
