## 44. 진단 기반 — 입력 전처리기·진단 강조(RocksStrata ST5f6)

- 상태: 개정 2(2026-12-10 — DH1 구현: 콜백 안 붙이기는 Busy, 강조 제거는 배치 전·움직임 확인은 그리기 전, `ApplicationDiagnostics.cpp`, UiFramework 시험 2). 개정 1(2026-12-10 — 설계, Rocks Strata ST5f6 선행).
- 목표: 개발용 UI 트리 검사기(Rocks Strata Element Tree — RocksStrata 28장 STD105, UE Widget Reflector)가 창의 요소를 포인터로 고르고 고른 요소를 화면에 표시할 수 있게 `Application`에 일반 기반 둘을 더한다. 검사기 전용 분기를 Application에 넣지 않는다(UE는 `FSlateApplication`이 `IWidgetReflector`를 직접 안다 — Esc 처리·커서 아래 시각화·그리기 뒤 Visualize).
- 범위 밖: 그린 요소 기준 고르기(UE Painted picking — 시각 스냅샷), 이벤트 기록, 무효화 시각화.

### 44.1 확인한 사실(UE 5.8)

- `FSlateApplication::RegisterInputPreProcessor(TSharedPtr<IInputProcessor>, int32 Index)`: 전처리기는 위젯 경로보다 먼저 키·포인터 사건을 받고(`HandleKeyDownEvent`·`HandleMouseMoveEvent`·`HandleMouseButtonDownEvent` …) 참을 돌려주면 사건을 소비한다. 여러 개를 등록 순서(또는 Index)로 부른다.
- 반사기 고르기: `SWidgetReflector::SetPickingMode` → `FSlateApplication`이 Esc를 먼저 보고 `OnWidgetPicked`(SlateApplication.cpp 5004–5014행), 그리기는 `DrawWindows`가 커서 아래 경로(`GetLastWidgetsUnderCursor`)를 `IWidgetReflector::Visualize`에 넘겨 창 그리기 뒤 사각형을 그린다(1453–1458·1296–1300행, SWidgetReflector.cpp 1440행 `VisualizePickAsRectangles`). 고른 노드는 고르기가 끝난 뒤에도 사각형으로 남는다(`VisualizeSelectedNodesAsRectangles`).

### 44.2 입력 전처리기

1. **`Result<uint64> Application::AddInputPreprocessor(InputPreprocessor&& preprocessor)`**, **`void RemoveInputPreprocessor(uint64 id)`**. `using InputPreprocessor = Delegate<bool(const InputPreview&)>`. `InputPreview{const PointerEvent* pointer; const input::InputEvent* key; uint32 user;}` — 둘 중 하나만 있다.
2. 부르는 자리: `RoutePointer`·`RoutePointerWithin`(프레임 시작·버튼 추적 뒤, 끌기 라우팅·끌기 감지 전), `RouteKey`·`RouteKeyWithin`(프레임 시작 뒤, 끌기 중 Esc 취소 전 — KeyDown·KeyUp·Text). 등록 순서로 부르고 하나라도 참이면 사건을 소비한다: 라우팅이 참(처리됨)을 돌려주고 hover·툴팁·수정키 상태·명령·포커스 경로 어느 것도 바뀌지 않는다.
3. 콜백 안에서 자신이나 다른 전처리기를 빼도 된다(뺀 것은 이 사건부터 부르지 않는다). 콜백 안 붙이기는 Busy다(실행 중 delegate 배열을 늘리지 않는다 — 누름 관찰자와 같다). 콜백 안 다시 라우팅(재진입)은 전처리기를 다시 부르지 않는다.
4. 오류: 빈 delegate InvalidArgument, 할당 실패. 모르는 id 빼기는 아무 일도 없다.

### 44.3 진단 강조

1. **`Result<void> Application::SetDebugHighlight(const WeakPtr<Element>& target)`**, **`void ClearDebugHighlight()`**, **`SharedPtr<Element> DebugHighlightTarget() const`**. 대상 요소의 창 geometry에 테두리 한 겹(`DebugHighlightThickness` 2, 테마 `Select` 색)을 내용 위에 그린다. 입력은 받지 않는다(HitTestInvisible).
2. 구현(`ApplicationDiagnostics.cpp`): 대상을 anchor로 한 팝업 층(`DebugHighlightLayer` — 닫히지 않는 층 `dismissible = false`·`keepWhileHidden = true`, 크기는 호스트가 준 전체)을 붙인다. 층은 그리기 때 대상의 지금 geometry로 테두리를 그린다. `PrepareLayout` 맨 앞(배치 전 — 층을 떼면 배치가 바뀐다)이 대상이 사라졌거나 루트 아래가 아니거나 층이 닫혔으면 강조를 지우고, `UpdateArrangedPaintCache`·`BuildPaintList`가 그리기 직전에 대상 geometry가 앞 그리기와 다르면 층 그리기를 무효화한다. 같은 대상을 다시 주면 아무 일도 없고, 다른 대상이면 앞 층을 떼고 새로 붙인다. 빈 대상은 지우기와 같다.
3. 팝업 호스트가 층을 닫으면(anchor 하위 트리 제거 등) 강조가 지워진다(`DebugHighlightTarget`이 빈다). 오류: 대상이 이 앱 루트 아래가 아님 NotFound, 팝업 붙이기 오류(강조 없음).
4. UE와 다른 점: 커서 아래 경로 전체가 아니라 요소 하나, 그리기는 팝업 층(창 그리기 뒤 별도 패스 아님 — 같은 프레임 같은 목록).

### 44.4 시험

- UiFramework 시험: 전처리기가 누름·이동·키를 소비하면 요소가 받지 않고 hover가 바뀌지 않는다, 거짓이면 평소대로 간다, 콜백 안에서 빼기, 여러 개는 등록 순서로 첫 참에서 멈춘다.
- UiFramework 시험: 강조를 걸면 팝업 층이 생겨 그리기 목록에 대상 geometry의 테두리가 있고, 대상을 옮기면 다음 그리기에서 테두리가 따라가며, 대상을 트리에서 빼면 강조가 지워진다. `DismissPopups`에도 남는다.

### 44.5 단계

| 단계 | 내용 | 검증 |
|---|---|---|
| DH1 | 입력 전처리기(44.2)·진단 강조(44.3) | UiFramework 시험 |
