## 42. 레벨 viewport 편집(ST9c 상세 설계)

상태: 개정 1(2026-12-19 — 초안: 범위·UE 확인·결정 STD240–STD249·단계 ST9c1–ST9c5·렌더 요청 SP-RN2a·SP-RN2b). 단계마다 구현 전에 세부 절을 덧붙인다.

이 장은 [37장](37-LevelViewport.ko.md)(ST9b — 장면 화면·카메라·툴바)에 이어 레벨 viewport에서 **편집**을 한다. 사용자 보고(2026-12-18·19)가 범위를 정했다: "선택한 오브젝트 아웃라인도 없다", "viewport에서 클릭해도 선택이 안 된다", "기본 프리미티브 액터 만드는 메뉴도 없다"(Add 메뉴는 36장 PA2로 풀림). 범위는 다음과 같다.

- viewport 클릭 선택(picking)과 선택 외곽선
- 이동·회전·크기 gizmo
- viewport 편집 명령(Delete·Duplicate·Copy·Cut·Paste·Select All·선택 해제)과 오른쪽 클릭 문맥 메뉴
- Asset Browser에서 viewport로 끌어 놓기(36장 STD187 (3))
- Transform·Snapping 툴바(37장 STD196 `Left` 묶음)와 격자 맞춤

### 42.1 확인한 사실(UE 5.8)

경로 약어: **UEd/** = `Engine/Source/Editor/UnrealEd/Private`, **UEn/** = `Engine/Source/Runtime/Engine/Private`, **URn/** = `Engine/Source/Runtime/Renderer/Private`.

1. **클릭 선택 규칙**(UEd/ViewportSelectionUtilities.cpp `ClickActor` 209–380행, `ClickBackdrop` 866–925행).
   - 왼쪽 클릭(수정키 없음): 모두 해제하고 그 actor만 고른다(`SelectNone` → `SelectActor`). 고른 수가 경고 한도 이상이면 확인 대화상자를 띄운다.
   - Ctrl+왼쪽 클릭: 그 actor 선택을 뒤집는다(토글).
   - Shift+왼쪽 클릭: 고르지 않은 actor면 더한다(이미 골랐으면 그대로).
   - 왼쪽 더블클릭(Ctrl·Shift 없음): 모두 해제하고 그 actor를 고른다.
   - 오른쪽 클릭(Ctrl 없음, 왼쪽 버튼 안 누름): 그 actor가 선택에 없으면 모두 해제하고 고른 뒤 문맥 메뉴를 연다. 빈 곳 오른쪽 클릭은 **해제하지 않고** 메뉴만 연다(주석 — wireframe에서 메뉴를 쉽게 부르려고).
   - 빈 곳 왼쪽 클릭: Ctrl이 없으면 모두 해제한다. Ctrl이면 그대로다.
   - 기록: 클릭 선택은 undo 기록 하나다("Clicking on Actors", "Clicking Background").
   - 끌기와 클릭: 카메라 끌기(37장)가 시작되면 클릭이 아니다(UE `FEditorViewportClient::InputKey`가 끌기 문턱 안의 누름·뗌만 `ProcessClick`으로 보낸다).
2. **hit proxy**(UEn/UnrealClient.cpp `FViewport::GetHitProxy` 2045–2100행, `HitProxySize` 1541행 기본 5).
   - 클릭 자리 ±5 px(11×11, viewport 안으로 자름)의 hit proxy 지도를 읽는다.
   - 가운데 proxy를 먼저 잡고, 영역을 행 순서로 훑어 **우선순위가 더 높은** proxy가 있으면 그것으로 바꾼다(원근 `Priority`, 직교 `OrthoPriority` — gizmo·Foreground가 높다). 가운데가 비면 영역 안 첫 proxy가 잡힌다.
   - 지도는 별도 렌더(hit proxy pass — 각 primitive가 자기 proxy id 색으로 그린다)다. 클릭 때 지도가 낡았으면 그 자리에서 렌더하고 읽는다(동기).
3. **선택 외곽선**(URn/PostProcess/PostProcessSelectionOutline.cpp 452행, Shaders/Private/PostProcessSelectionOutline.usf 337행).
   - 에디터 view에서 선택된 primitive를 따로 깊이·stencil(`EditorPrimitivesStencil`)에 그린다. 전체 화면 pass가 stencil 경계(이웃 4방향 표본)를 찾아 테두리를 칠한다.
   - 보이는 테두리는 선택색 불투명이다. 장면에 가려진 테두리는 점무늬(`LowContrastPatternMask` — 0.2와 1 사이)로 흐리게 칠한다.
   - 안쪽 강조는 `SelectionHighlightIntensity`(기본 0 — BaseEditorPerProjectUserSettings.ini 469행)라 기본은 테두리만이다.
   - 선택색은 `GEngine->GetSelectionOutlineColor()`이고 기본은 에디터 스타일 `SelectionColor` 선형 (0.828, 0.364, 0.003)이다(UEd/Settings/EditorStyleClasses.cpp 39행). 하위 선택(부모가 선택된 자식 등)은 `SubduedSelectionOutlineColor`다.
4. **gizmo**(UEd/UnrealWidget.cpp·UnrealWidgetRender.cpp — `FWidget`).
   - 모드: 이동(W)·회전(E)·크기(R), Space로 차례 바꿈, 좌표계 World·Local(Ctrl+\`).
   - 축 색: X·Y·Z는 축 표시와 같은 색(`AxisDisplayInfo::GetAxisColor`), 화면 축 (0.76, 0.72, 0.14), 잡은 축은 노랑(`FColor::Yellow`).
   - 크기: 화면에서 일정하다(거리 비례 — `AXIS_LENGTH` + `TransformGizmoSize`). 자리는 마지막으로 고른 actor의 pivot이다.
   - gizmo 축도 hit proxy로 잡는다(우선순위가 actor보다 높다 — 위 2).
5. **편집 명령**(GenericCommands — Delete·Duplicate(Ctrl+D)·Copy·Cut·Paste, LevelEditor `SelectAll`(Ctrl+A)·`SelectNone`(Esc)). Copy·Paste는 actor를 T3D 글로 클립보드에 쓴다. Duplicate는 Copy·Paste와 같은 길이다(`edactDuplicateSelected`). Alt+gizmo 끌기는 복제 끌기다.

### 42.2 Rocks 지금 상태

- **카메라 조작**은 37장 ST9b로 끝났다(오른쪽·가운데·Alt 끌기, 휠, F, 직교 끌기). 누른 뒤 끌지 않고 뗀 왼쪽·오른쪽 클릭은 **아무것도 하지 않는다**.
- **선택**은 문서 선택 `SelectionSet`과 편집 명령 `EditCommands::Select(header, SelectionEdit)`(Replace·Add·Toggle — 기록 "Select")이 있다. Outliner가 이것을 쓴다(29장 ST9a).
- **편집 단순 요소**: view 공급자가 view마다 선을 낸다(`SceneViewProvider::DrawSceneViewElements` → `SceneViewElements` — 37.14절 STD222). 렌더러 단순 요소에는 삼각형(`RenderSimpleTriangle` — RS13d1)도 있지만 `SceneViewElements`는 선만 받는다.
- **렌더러**: 장면 인스턴스(`RenderInstanceDesc` — flags·mesh·머티리얼)에 선택 표시도 hit proxy id도 없다. 편집 합성(PC9a)은 단순 요소만 그린다(Renderer 39장 RS13).
- **명령**: Generic 명령 셋에 Delete·Duplicate·Cut·Copy·Paste 정의와 단축키가 있다(셸). 레벨 편집기에는 Outliner의 삭제·이름 바꾸기·부모 바꾸기만 있다. actor Duplicate·Copy·Paste는 어디에도 없다.

### 42.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD240 | **클릭 규칙은 UE 그대로다**(42.1절 1 — 단, 많은 actor 해제 경고 대화상자는 뒤). 끌기 문턱 안에서 누르고 뗀 왼쪽·오른쪽·더블클릭만 클릭이다. 카메라 끌기가 시작된 누름은 클릭이 아니다. 클릭 선택은 `EditCommands::Select` 기록 하나다(제목 UE "Clicking on Actors"·"Clicking Background") | 누르는 순간 고르기(끌기와 겹친다) | 확정(권장안) |
| STD241 | **picking은 GPU hit proxy다**(UE 방식 — 42.1절 2). 렌더러가 편집 view의 클릭 자리 11×11 영역에 장면 인스턴스 id를 그려 읽어 준다(SP-RN2a). 결과는 비동기다 — 클릭은 결과가 올 때 처리한다(같은 view의 다음 장면 프레임 — 시간에 기대지 않고 결과 도착으로). 그 사이 들어온 다른 클릭은 순서대로 처리한다 | CPU 광선·삼각형 판정(메시 CPU 사본이 필요하고 masked·skinned·지형·foliage가 UE와 달라진다), bounds만 판정(겹친 물체를 잘못 고른다) | 확정(권장안) |
| STD242 | **고르는 단위는 actor다**. 인스턴스 id → 컴포넌트 → 소유 actor로 올린다(UE `HActor`). 컴포넌트 선택·하위 선택은 뒤(UE도 기본은 actor다) | 컴포넌트를 바로 고르기 | 확정(권장안) |
| STD243 | **선택 외곽선은 렌더러 편집 pass다**(SP-RN2b — UE PostProcessSelectionOutline). 호스트가 선택된 actor의 장면 인스턴스에 편집 표시 flag를 단다. 색은 UE 기본 선택색 선형 (0.828, 0.364, 0.003), 가려진 테두리는 흐린 점무늬, 안쪽 강조 0(UE 기본) | 외곽선을 단순 요소 선으로 그리기(실루엣을 CPU에서 구할 수 없다), 강조 색으로 물체 칠하기(UE와 다르다) | 확정(권장안) |
| STD244 | **gizmo는 편집 단순 요소(Foreground)로 그리고 CPU로 잡는다.** `SceneViewElements`에 삼각형을 더한다(렌더 경계 변경 없음 — RS13d1 삼각형). 축 잡기는 화면 공간 판정(축 선분 거리·평면 사각형·회전 고리)이다. 우선순위는 UE처럼 gizmo가 actor보다 먼저다(클릭 자리가 gizmo에 닿으면 picking을 기다리지 않는다) | gizmo도 hit proxy로(렌더 왕복이 끌기 시작을 한 프레임 늦춘다 — 결과는 같다) | 확정(권장안) |
| STD245 | **gizmo 끌기는 편집 명령 끌기다**(`BeginInteractive`·`UpdateInteractive`·`CommitInteractive` — undo 하나, 제목 UE "Move Actors"·"Rotate Actors"·"Scale Actors"). 여러 actor는 같은 변화량을 각자 적용한다. Alt+끌기 복제는 ST9c3 Duplicate 뒤 | 끌기마다 SetProperty 기록(undo가 프레임마다 쌓인다) | 확정(권장안) |
| STD246 | **Copy·Paste 형식은 레벨 텍스트 조각이다**(UE T3D 대응 — 레벨 패키지 직렬화의 actor 단위 글, 클립보드 글). Duplicate는 Copy·Paste와 같은 길이되 클립보드를 건드리지 않는다(UE는 클립보드를 쓴다 — 사용자 클립보드를 지우지 않는 쪽으로 다르게). Paste 자리는 UE처럼 원래 자리다 | 메모리 안 복사(다른 창·다른 레벨로 못 옮긴다), 이진 형식(클립보드 글이 아니다) | 확정(권장안) |
| STD247 | **문맥 메뉴는 UE 레벨 viewport 메뉴 순서의 첫 판이다**: actor 위 — Edit(Cut·Copy·Paste·Duplicate·Delete·Rename)·Select(Select All·Unselect All·Invert)·Transform(Snap to Floor는 뒤)·Browse to Asset·Edit Asset. 빈 곳 — Paste·Select All, Add(36장 배치 메뉴 그대로 — 자리는 클릭 광선이 닿은 곳, picking 깊이로) | 자체 순서 | 확정(권장안) |
| STD248 | **Asset Browser 끌어 놓기**: 메시 에셋 → StaticMeshActor, 배치 목록 항목(36장) → 그 actor 타입. 자리는 커서 광선이 장면에 닿은 곳(SP-RN2a 깊이), 안 닿으면 37.7절 10 배치 거리 규칙. 끄는 동안 미리보기 actor는 뒤(UE는 미리보기를 띄운다 — 첫 판은 놓을 때 만든다) | 화면 가운데에 놓기 | 확정(권장안) |
| STD249 | **Snapping 툴바·격자 맞춤**은 UE 값이다: 이동 격자 1·5·10·50·100·500·1000·5000·10000 cm(기본 10, 켬), 회전 5·10·15·30·45·60·90·120°(기본 10, 켬), 크기 10·1·0.5·0.25·0.125·0.1·0.0625·0.03125(기본 0.25, 켬) — BaseEditorPerProjectUserSettings.ini 377–452행(`CurrentPosGridSize=2`·`CurrentRotGridSize=1`·`CurrentScalingGridSize=3`, 세 Enabled 모두 True). 2의 거듭제곱 격자·360 나눔 회전은 뒤. 값은 사용자 설정(Editor Preferences 저장 — 31장) | 자체 값 | 확정(권장안) |

### 42.4 렌더 요청(SP-RN2 — Renderer 문서의 새 장으로)

렌더 세션이 Renderer 문서에 설계를 쓰고 구현한다. 이 절은 Strata가 쓰는 계약이다.

1. **SP-RN2a picking.**
   - 요청: 편집 view(`ViewDesc::editorView`) 하나와 픽셀 점 하나, 요청 번호. 프레임 packet에 싣는다(그 프레임 view의 카메라로 판정 — 클릭 때 보던 화면과 같은 프레임).
   - 결과: 11×11 영역(viewport 안으로 자름)의 장면 인스턴스 id 지도와 가운데 픽셀의 장면 깊이(device z 또는 view 거리 cm — 정하는 쪽은 렌더). 결과는 다음 프레임 결과 통지로 돌아온다(요청 번호로 짝짓는다). 영역에서 고르는 규칙(42.1절 2 — 가운데 먼저, 비면 행 순서 첫 칸)은 Strata가 한다. 우선순위(gizmo)는 Strata CPU 몫이라 렌더 결과에는 없다.
   - 그리는 것: 불투명·masked 장면 인스턴스(masked 버림 포함 — UE hit proxy pass와 같다), 지형·skinned 포함. 투명은 UE처럼 그린다(편집에서 고를 수 있다). 숨긴 인스턴스는 그리지 않는다.
   - 에디터 view가 아니거나 요청이 없으면 pass가 frame graph에 없다(비용 0).
2. **SP-RN2b 선택 외곽선.**
   - 호스트가 인스턴스 flag `RenderInstanceEditorSelected`(편집 표시 — 장면 상태, 인스턴스 갱신으로 켜고 끈다)와 `RenderInstanceEditorSubdued`(하위 선택색)를 단다.
   - 편집 view에서만 UE 42.1절 3대로 그린다: 선택 인스턴스의 깊이·stencil, 경계 4방향 표본, 보이는 테두리 선택색 불투명, 가려진 테두리 흐린 점무늬, 안쪽 강조 0. 색은 view 설정(`ViewDesc` 편집 값 — 선택색·하위 선택색, 기본 42.3절 STD243)이다.
   - 합성 자리는 PC9a(편집 합성) 앞이다(UE `EPass::SelectionOutline`이 EditorPrimitive 앞).
3. **시험(렌더 쪽):** 형식 넷에서 인스턴스 둘이 겹친 장면의 picking 결과 id·깊이, 외곽선 테두리 픽셀 색, 가려진 테두리 점무늬, 에디터 view 아님 → pass 없음.

### 42.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| ST9c1 | 클릭 선택(STD240–STD242 — 클릭 판정·picking 요청·결과 처리·id → actor), 선택 외곽선 flag 연결(STD243) | SP-RN2a·SP-RN2b |
| ST9c2 | gizmo(STD244·STD245 — 이동·회전·크기, W·E·R·Space·Ctrl+\`, World·Local, 끌기 명령) | — (편집 단순 요소 삼각형) |
| ST9c3 | 편집 명령(Delete·Duplicate·Copy·Cut·Paste·Select All·Esc 해제 — STD246), 문맥 메뉴(STD247 — 빈 곳 Add 자리는 SP-RN2a 깊이, 없으면 배치 거리) | ST9c2(Alt 복제 끌기) |
| ST9c4 | Asset Browser 끌어 놓기(STD248) | SP-RN2a 깊이 |
| ST9c5 | Transform·Snapping 툴바·격자 맞춤(STD249) | ST9c2 |

순서: 렌더 요청(SP-RN2a·b)을 먼저 보내고, 렌더가 하는 동안 ST9c2 → ST9c3 → ST9c5를 한다. ST9c1·ST9c4는 SP-RN2가 오면 한다.

### 42.6 시험

- EditorTests: 클릭 판정(끌기 문턱 안·밖, 카메라 끌기 뒤 뗌), 클릭 규칙 표(수정키 × 맞음·빈 곳 × 왼쪽·오른쪽·더블 — 선택 결과와 기록 수), 영역 고르기 규칙(가운데·비면 첫 칸·자름), id → actor, gizmo 축 잡기(축·평면·고리, 화면 일정 크기), 끌기 명령 undo 하나, Copy → Paste 왕복(같은 속성·새 id·원래 자리), Duplicate가 클립보드를 건드리지 않음, Snapping 값 표.
- 셸 self-test: viewport 클릭 → picking 결과 → 선택(결과 도착 gate — 시간 대기 없음).
- 화면: 실제 에디터에서 Cube 클릭 선택·외곽선·gizmo 끌기·Ctrl+D·Delete를 캡처로 직접 본다.

### 42.7 UE와 다른 점

1. 많은 actor 해제 경고 대화상자는 뒤다(STD240).
2. picking은 다음 프레임 결과다(UE는 클릭 때 동기 렌더). 결과가 오기 전 화면이 바뀌어도 클릭 때 프레임으로 판정한다.
3. Duplicate가 클립보드를 쓰지 않는다(STD246).
4. 끌어 놓기 미리보기 actor는 뒤다(STD248).
5. 컴포넌트·하위 선택은 뒤다(STD242).

### 42.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-19 | 초안: 범위, UE 확인(클릭 규칙·hit proxy·외곽선·gizmo·편집 명령), 결정 STD240–STD249, 렌더 요청 SP-RN2a·b, 단계 ST9c1–ST9c5 |
