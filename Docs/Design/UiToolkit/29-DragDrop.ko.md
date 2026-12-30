## 29. 끌어 놓기(UW4g — 9.1절)

- 상태: 설계 개정 3(2026-12-02 — 개정 3 구현 리뷰 반영: 버린 연산 통지·이동 시점 감지 검사·다른 버튼 놓음 라우팅·scope 기억·hover 복원 대체·분리 요소 건너뜀·끌기 번호·수정키 OnDragged. 개정 1 초안, 개정 2 교차 검증 반영: 끝 이유(놓음·받지 않음·취소)와 사건, 놓기 재진입·연산 수명, 장식 층(루트 anchor·닫기 제외·접근성 제외), 창 밖 놓기·놓기 버튼, Leave → OnDropped 순서, 감지 순서·capture 구분·터치 팬, 터치 문턱 상수, hover 처리, Over 응답 셋, 수정키, scope 라우팅·실패 로그, 시험 보강, 테마 막대 끌기). 이 장이 UW4g의 기준이다. 3.10절 계약과 15장 1.10절 빈칸("없음")을 채운다.
- 목표: 모든 끌어 놓기의 기반 — 포인터별 끌기 감지(UE `FReply::DetectDrag`), 끌기 연산 객체(UE `FDragDropOperation`), Element 가상 함수 `OnDragDetected`·`OnDragEnter`·`OnDragOver`·`OnDragLeave`·`OnDrop`(UE `SWidget`과 같은 뜻), Application 라우팅(놓기 bubble, Escape·입력 끊김 취소), 커서 옆 장식(UE `FDecoratedDragDropOp`의 창 없는 장식). 갤러리 Drag & Drop 탭(16.2절)이 견본이고, 색 선택기 테마 막대 끌기(25.7절)가 첫 실제 사용처다.
- 후속: 끄는 동안 받을 수 있는 대상의 후보 표시(`RegisterDragCandidate`·`CanAcceptDragCandidate`·`OnDropHintChanged` — 후보·활성·거부)와 OS 파일 끌기(외부 끌기 `BeginExternalDrag`… — 같은 경로로 요소가 받는다, `OsFileDragOperation`)는 36장이다.

### 29.1 UE 대응과 차이

| UE | Rocks | 비고 |
|---|---|---|
| `FReply::DetectDrag(widget, button)` | `PointerReply::detectDrag`(누름 reply) | 감지 대상은 reply를 낸 요소 |
| `FSlateUser::DetectDrag`(`SlateUser.cpp` 1220–1249) | Application 포인터별 감지 상태 | 문턱은 엄격한 `>`(1225행) |
| `SWidget::OnDragDetected` → `FReply::BeginDragDrop(op)` | `Element::OnDragDetected` → `PointerReply::beginDrag` | 시작하면 그 포인터 capture를 푼다(UE와 같다) |
| `FDragDropOperation`·`DRAG_DROP_OPERATOR_TYPE` | `DragOperation`·`ROCKS_UI_DRAG_OPERATION(T, Base)` | 형식 이름·`IsA`·`DragOperationCast` |
| `OnDragEnter`·`OnDragLeave`·`OnDragOver`·`OnDrop` | 같은 이름 Element 가상 함수 | Over는 `DragOverReply`, Drop은 처리 여부(bool) |
| `FDragDropOperation::OnDrop(handled, event)`·`OnDragged`·`OnCursorQuery` | `OnDropped(DragEndReason, const DragEvent*)`·`OnDragged`·`QueryCursor` | 취소는 사건 없음(UE 빈 사건 — `SlateUser.cpp` 553·569) |
| `GetDefaultDecorator`·창 장식·창 없는 장식 | `MakeDecorator` → 팝업 층 장식(창 없음) | OS 창 장식은 두지 않는다(멀티 창 끌기는 후속) |
| Escape 취소(`SlateApplication.cpp` 4992) | 같다 + 입력 끊김·창 비활성·Shutdown·`SetRoot` 취소 | |

UE와 다르게 정한 것:
- 끌기 중 커서는 연산의 `QueryCursor`(없으면 마지막 Over가 `Accept`면 커서 아래 요소의 커서, `Reject`나 아무도 처리하지 않으면 `Unavailable`)다 — UE는 연산 커서만 본다. 놓을 수 없는 곳임을 커서로 알 수 있게 한다.
- 놓은 뒤·취소 때 모두 "그때 경로 요소마다 `OnDragLeave`(안쪽부터) → 연산 `OnDropped`" 순서다. UE 취소(`SlateUser.cpp` 556–569)와 같고, UE 놓기는 놓기 대상에 Leave가 없어 대상이 스스로 강조를 지워야 한다 — Rocks는 놓기에도 Leave를 보낸다.
- `OnDragEnter`는 바깥에서 안쪽 순서(Rocks hover와 같다 — `ApplicationHover.cpp` 120–124)다. UE는 bubble 순서(안쪽부터, `SlateApplication.cpp` 5898)다.
- 놓기는 끌기를 시작한 버튼의 놓음만이다. 다른 버튼의 놓음은 무시한다(UE는 같은 포인터의 어느 버튼 Up이든 OnDrop — 5545·5607행).
- (개정 — 36.10절) 경로에서 빠진 요소는 숨었거나 분리됐어도 살아 있으면 `OnDragLeave`를 받는다(UE와 같다 — 분리된 위젯에도 보낸다, 5791–5796행). 끄는 동안 트리가 바뀌면 경로를 자동으로 다시 구하므로(36.10 DT2) 강조를 지울 자리가 필요하다. Enter·Over·Drop은 지금처럼 입력 경로가 활성인 요소만 받는다.
- 문턱은 입력 종류별 논리 px다: 마우스·펜 `PointerDragThreshold` 5, 터치 `TouchDragThreshold` 10. UE는 1 mm 환산에 플랫폼별 최솟값(데스크톱 5, 그 외 10 — 994–1005행)이다. Windows에서 한 앱이 마우스와 터치를 함께 받으므로 입력 종류로 나눈다.
- 앱 비활성·창 비활성·입력 끊김은 모든 끌기를 취소한다(UE는 외부 연산만 — 7285–7291행). Shutdown은 콜백을 부른다(`OnDropped(Cancelled)` — UE는 내용만 버린다, 3231–3233행). 연산이 자원을 정리할 기회를 준다.
- 한 사용자에 끌기 하나, Application(창 하나) 단위다. 다른 포인터의 누름은 끌기에 영향이 없다(`AffectedByPointerEvent` 대응 — 끌기를 시작한 포인터만).
- 키보드·게임패드로 끌기를 시작하는 길은 없다(UE와 같다). 끌기가 할 일의 키보드 대안은 각 컨트롤이 따로 둔다(갤러리 목록: Alt+위·아래로 순서 바꾸기).

### 29.2 UiCore 형식

- `DragOperation`(UiCore, `SharedPtr`로 넘긴다): `virtual ~DragOperation()`, 형식 정보(`DragOperationType` — 이름·부모, `ROCKS_UI_DRAG_OPERATION(T, Base)` 매크로, `IsA<T>()`·`DragOperationCast<T>`), 가상 함수:
  - `OnDragged(const DragEvent&)`: 끌기 중 이동마다(위치 갱신 — 장식 내용을 바꿀 수 있다. 바꾸면 장식을 다시 측정한다, 29.4).
  - `OnDropped(DragEndReason reason, const DragEvent* event)`: 끝. `DragEndReason`은 `Dropped`(놓을 곳이 `OnDrop`에서 처리), `NotHandled`(놓았지만 아무도 처리하지 않음 — 창 밖 놓기 포함), `Cancelled`(Escape·입력 끊김 등 — `event`는 null). 놓은 끝(`Dropped`·`NotHandled`)의 사건은 놓은 위치·수정키다.
  - `QueryCursor(DragOverReply last) → Optional<input::MouseCursor>`: 끌기 중 커서(없으면 29.1 규칙).
  - `MakeDecorator(Allocator&) → Result<SharedPtr<Element>>`: 커서 옆 장식(빈 포인터 — 장식 없음). 끌기 시작 때 한 번 만든다.
  - `DecoratorOffset() → Vec2`: 커서에서 장식 왼쪽 위까지(기본 {12, 12} — 커서를 가리지 않게).
- `DragEvent`: 포인터 사건(`PointerEvent` — 창 좌표·사용자·포인터) + 수정키(`input::ModifierKeys` — 끌기 중 Ctrl로 복사 전환 같은 판단) + 연산(`SharedPtr<DragOperation>` — 강한 참조라 콜백 안에서 끌기가 끝나도 사건이 가진 연산은 산다).
- `DragOverReply`: `Unhandled`(부모로 bubble), `Accept`(놓을 수 있음 — 멈춤), `Reject`(놓을 수 없음 — 멈춤). 거부를 표시하면서 부모의 수락을 막을 수 있다.
- `PointerReply`에 `detectDrag`(누름 reply에만 뜻 — 이 요소가 그 버튼으로 끌기 감지를 원함), `beginDrag`(`SharedPtr<DragOperation>` — `OnDragDetected` reply에만 뜻)를 더한다. 다른 reply의 `beginDrag`, 처리하지 않은(handled 거짓) reply의 `beginDrag`, 이미 끄는 사용자의 새 연산, 상태 저장 실패는 버린다 — 경고 로그와 함께 그 연산의 `OnDropped(Cancelled, nullptr)`를 불러 원천이 시작 때 한 일(예: 테마 견본 빼기)을 되돌리게 한다(개정 3).
- `Element` 가상 함수(기본은 아무것도 하지 않음·처리 안 함): `OnDragDetected(const PointerEvent&) → PointerReply`, `OnDragEnter(const DragEvent&)`, `OnDragLeave(const DragEvent&)`, `OnDragOver(const DragEvent&) → DragOverReply`, `OnDrop(const DragEvent&) → bool`.
- 상수(`InputMetrics.h`): `TouchDragThreshold = 10`을 더한다.

### 29.3 Application 라우팅

- 범위: 끌기 사건 라우팅도 `RoutePointerWithin`·`RouteKeyWithin`의 scope를 지킨다(scope 밖 요소는 경로에 넣지 않는다). 시작한 scope를 끌기에 기억해 수정키 재평가·놓은 뒤 hover도 그 안에서 구하고, scope가 트리에서 빠지면 끌기를 취소한다(경고 로그). 끌기 버튼이 아닌 버튼의 놓음은 평소대로 라우팅한다(그 버튼으로 잡은 capture가 놓음을 받는다).
- 감지: 누름(Down)을 처리한 reply가 `detectDrag`면 그 (user·pointer)에 감지 상태(요소 약한 참조·시작 위치·버튼)를 둔다. 끌기 중인 사용자에게는 감지를 두지 않고, 이동 때에도 그 사용자가 끌고 있으면 감지를 지운다(UE 5694행 — 이동 시점에 본다). 끌기를 시작하면 그 사용자의 감지를 모두 지운다. 같은 포인터의 이동이 문턱을 엄격히 넘으면(`>`) 라우팅보다 먼저 감지 상태를 지우고 그 요소에 직접 `OnDragDetected`를 부른다(UE 5705–5728행). `beginDrag`가 있으면 그 이동으로 끌기를 시작하고(그 이동은 captor에 가지 않는다), 없으면 그 이동을 평소대로 라우팅한다. 감지 상태는 감지 버튼의 놓음, 입력 끊김(OS capture 상실 → `CancelPointers`, 초점 상실 → `ResetInput`), 감지 요소 분리, 그리고 다른 요소가 그 포인터 capture를 가져갈 때 지운다 — 감지 요소 자신의 UI capture 변화는 지우지 않는다(UE와 같다). 그래서 터치 팬(`TouchPan` 5 px)이 터치 감지(10 px)보다 먼저 capture를 가져가면 팬이 이긴다(목록 터치 끌기는 길게 누름 후속).
- 시작: 그 포인터 capture를 풀고(`OnPointerCaptureLost`), `ClearHover(user)`(hover 경로에 Leave — UE 3455행과 같다)·툴팁 닫기, 지금 포인터 아래 경로에 `OnDragEnter`(안쪽에서 바깥 순 — UE `FBubblePolicy`, 5897행, 47.6절)와 첫 `OnDragOver`를 보낸 뒤 장식을 만들어 붙인다(29.4 — 루트를 감싸면 hit grid가 다음 그리기까지 무효라 경로를 먼저 구한다). 사용자에 이미 끌기가 있으면 새 연산은 버린다(경고 로그 — UE는 check).
- 이동: 끌기 포인터의 이동마다 hit 경로를 새로 구해 전 경로와 비교한다 — 빠진 요소에 `OnDragLeave`(안쪽부터), 새 요소에 `OnDragEnter`(안쪽부터 — UE 5897행). 그다음 경로를 안쪽부터 `OnDragOver`로 bubble해 `Unhandled`가 아닌 요소에서 멈춘다(그 결과가 커서 규칙 29.1). 연산 `OnDragged`, 장식 위치 갱신. 끌기 동안 hover·툴팁은 갱신하지 않는다. 창 hit grid가 무효인 프레임(장식을 막 붙인 프레임 등)에는 경로를 갱신하지 않고 지난 경로로 Over·Drop을 보낸다(빈 경로로 보고 Leave를 보내지 않는다).
- 수정키: 끌기 중 수정키 키 사건(누름·놓음)은 키 라우팅보다 먼저 지금 위치로 `OnDragOver`·커서를 다시 평가한다(Ctrl 복사 전환이 바로 보이게). 연산의 `OnDragged`도 부른다(놓을 곳 밖에서도 장식 글자가 바로 바뀐다). 그 키 사건은 평소대로도 라우팅한다.
- 창 밖: OS가 버튼을 누른 동안 capture를 유지하므로(Win64 — `Win64Window.cpp` 1622–1637) 창 밖 이동·놓음도 온다. 창 밖 위치의 경로는 비고(Leave), 창 MouseLeave(`InputAdapter` → `ClearHover`)는 끌기 중에 취소가 아니라 경로를 비우는 것(Leave)뿐이다. 창 밖 놓음은 `NotHandled`다.
- 놓기: 끌기를 시작한 버튼의 놓음 — 위치로 경로를 갱신(Enter·Leave)한 뒤 재진입 순서로 끝낸다:
  1. 사용자 끌기 상태(연산·경로·장식)를 지역 강한 참조로 옮기고 사용자 상태를 비운다(UE 5616–5619행 — 콜백 안의 `CancelDrag`·새 끌기가 두 번 끝내지 않는다). `dragVersion`을 올린다.
  2. 경로를 안쪽부터 `OnDrop` bubble(처리한 요소에서 멈춤). 콜백이 떼어 낸 요소는 건너뛰고(분리 요소에 사건을 보내지 않는다), 콜백이 그 사용자의 새 끌기를 시작하면 남은 bubble을 멈춘다. 콜백 안의 끝 판정은 끌기마다 번호로 한다(다른 사용자의 끌기가 끝나도 이 끌기의 통지는 이어진다).
  3. 지역 경로의 붙어 있는 요소마다 `OnDragLeave`(안쪽부터) → 연산 `OnDropped(Dropped 또는 NotHandled, &event)` → 장식 떼기.
  4. 그 위치에서 hover를 다시 구한다(루트 감싸기를 막 풀어 hit grid가 없으면 직접 지정한 Geometry로 — 라우팅과 같은 규칙).
- 취소: Escape 키(끌기 중이면 다른 키 처리보다 먼저 — UE 4992행, 그 키는 소비), 끌기 포인터 Cancel, 입력 끊김(OS capture 상실·초점 상실), 창 비활성, Application Shutdown, `SetRoot`(루트 교체 — 툴팁 호스트로 감싸는 것은 취소 사유가 아니다), 장식이 닫힘(29.4) — 놓기와 같은 1·3·4 순서로 `OnDragLeave` → `OnDropped(Cancelled, nullptr)` → 장식 떼기.
- 끌기를 시작한 요소가 끌기 중에 트리에서 빠져도 연산은 계속된다(연산은 요소를 약한 참조로만 가진다 — 갤러리 목록에서 끄는 행을 접어도 끌기가 산다).
- 요소 분리: 끌기 경로의 요소가 트리에서 빠지면 그 요소는 경로에서 빼고 `OnDragLeave`를 보내지 않는다.
- 실패: 경로 할당 실패는 끌기를 취소하고 오류 로그(`Cancelled`). 장식 실패는 29.4.
- 시험 접근: `Application::IsDragging(user)`, `DragOperation* ActiveDrag(user)`, `CancelDrag(user)`.

### 29.4 장식

- 연산의 `MakeDecorator`가 준 Element를 루트 팝업 층에 붙인다: `PopupRequest{layer, anchor = 루트, keepWhileHidden = true}`(anchor 숨김으로 닫히지 않는다), HitTestInvisible, 접근성 `Excluded`. 자리는 커서 + `DecoratorOffset`이고 작업 영역 맞춤·뒤집기는 하지 않는다(창 경계에서 잘린다). 이동마다 자리를 옮긴다 — 장식이 무효화(`OnDragged`가 내용을 바꿈)되었을 때만 다시 측정한다.
- `DismissPopups`(비클라이언트 누름 등)는 장식 층을 닫지 않는다(장식 층은 닫기 대상에서 빠진다). 그 밖의 이유로 장식 층이 닫히면 끌기를 취소하고 경고 로그.
- 기본 장식 도우미 `DragDecorator`(UiFramework — UE `FDecoratedDragDropOp`의 기본 모양: 둥근 바탕 + 아이콘 + 글자, `Accept`·`Reject`에 따라 아이콘을 바꿈)를 둔다.
- 장식 실패(할당)는 장식 없이 끌기를 계속하고 경고 로그.

### 29.5 Widget 층

- UE UMG `UDragDropOperation`·`UUserWidget::OnDragDetected` 등은 Widget 이벤트 결정(9.1절 후속)과 함께 한다 — UW4g는 Element 층·갤러리·테마 막대까지.
- `DockManager` 탭 끌기는 내부 전용 그대로 둔다(독 탭은 창 밖으로 떼어 새 OS 창을 만드는 동작이 있어 창 없는 장식 틀과 다르다 — 멀티 창 끌기와 함께 후속). 9.1절 UW4g 문구와 15장 1.10절을 이 결정으로 고친다.

### 29.6 갤러리·테마 막대·self-test

- Drag & Drop 탭(16.2절):
  1. 색 칩 세 개를 끌어 두 놓을 곳(받는 형식이 다름 — 하나는 색만, 하나는 모두)에 놓기. 놓을 수 없는 곳 위에서는 커서 `Unavailable`·장식 아이콘 바뀜. 장식 글자는 "Move", Ctrl을 누르면 "Copy"(놓으면 칩이 남는다).
  2. 목록 항목 끌어 순서 바꾸기(끼울 자리 선 표시). 키보드 대안 Alt+위·아래.
  3. 문턱(5 px) 전에 놓으면 끌기가 아니라 클릭(항목 선택).
  4. Escape로 취소. 놓을 곳 밖·창 밖에 놓으면 아무것도 바뀌지 않는다(`NotHandled`).
  - 상태 글자가 마지막 결과(놓음·받지 않음·취소와 복사·이동)를 보인다.
- 테마 막대(25.7절): 견본 색을 끌어 막대에 놓으면 그 자리에 끼우고(같은 막대 안은 옮기기), 막대 밖에 놓으면(`NotHandled`) 그 견본을 지운다(UE `SColorThemes` 휴지통 대응 — 끌기 시작 때 그 자리에서 빠진다). 25장 19·113행을 이 절로 고친다.
- self-test(16.8절 표, 236–241): 236 감지 문턱(문턱 안 이동은 끌기 아님 — 클릭), 237 놓을 곳 Enter·Over 강조, 238 놓기 결과(칩 → 받는 곳, Ctrl 복사), 239 받지 않는 곳 놓기(`NotHandled`), 240 Escape 취소(Leave·장식 사라짐), 241 테마 막대 끌어 옮기기·밖에 놓아 지우기.

### 29.7 시험

- 감지: 문턱 안·밖(엄격한 `>`), 마우스·터치 문턱, 다른 포인터 이동 무시, 놓음·입력 끊김에서 감지 지움, 다른 요소의 capture 가져감(터치 팬이 이김), detectDrag 없는 누름은 감지 없음, 끌기 중 새 감지 없음.
- 시작: beginDrag → capture 풀림·hover Leave·장식 붙음·Enter, 이미 끌기 중이면 버림(경고), 잘못된 reply의 beginDrag 버림(경고), 시작 안 하면 문턱 넘은 이동이 captor로.
- 이동: Enter·Leave 순서(바깥·안쪽), Over bubble 멈춤(`Accept`·`Reject`·`Unhandled`), 커서(연산·Accept·Reject·Unavailable), OnDragged, 수정키 바뀜 재평가, 장식 무효화 뒤 측정, hit grid 무효 프레임에 Leave 없음.
- 놓기: Drop bubble 멈춤, `OnDropped(Dropped·NotHandled)` 사건 위치·수정키, Leave → OnDropped 순서, 장식 떼짐, 놓은 뒤 hover 다시, 다른 버튼 놓음 무시, 창 밖 놓음 `NotHandled`.
- 재진입: OnDrop 안 트리 변경(남은 bubble 멈춤), OnDrop·OnDragOver 안 `CancelDrag`(두 번 끝나지 않음), OnDrop 안 새 끌기 시작, 끌기를 시작한 요소 분리 뒤에도 끌기 계속.
- 취소: Escape(키 소비)·Cancel·OS capture 상실·초점 상실 구분, 창 비활성, Shutdown, `SetRoot`, 툴팁 호스트 감싸기는 취소 아님, `DismissPopups`가 장식을 닫지 않음, anchor 숨김에도 장식 유지, 경로 요소 분리.
- 범위·여럿: scope 라우팅(scope 밖 요소 제외), 두 사용자 동시 끌기.
- 실패: 경로 할당 실패 취소(오류 로그), 장식 할당 실패(장식 없이 계속), 접근성 트리에 장식 없음.
- 형식: `DragOperationCast` 성공·실패, 파생 연산.

### 29.8 파일

- UiCore: `DragOperation.h`(+ `DragOperationType.h`·매크로), `DragEvent.h`, `DragOverReply.h`, `DragEndReason.h`, `Element.h` 가상 함수, `PointerReply` 필드, `InputMetrics.h` `TouchDragThreshold`.
- UiFramework: Application 끌기 상태·라우팅(`Private/Application/ApplicationDragDrop.cpp`), `Popups/DragDecorator.h/.cpp`, 시험 `DragDropTests.cpp`. 색 선택기 `ColorThemeBar` 끌기.
- UiDemo: `Gallery/DragDrop/` 탭.

### 29.9 단계

- **UW4g1 틀**: UiCore 형식·Element 가상 함수·PointerReply, Application 감지·시작·이동·놓기·취소·재진입, 장식 층, 시험.
- **UW4g2 견본**: `DragDecorator`, 갤러리 Drag & Drop 탭, 테마 막대 끌기(25.7절), self-test 236–241.
- 진행(2026-12-02): UW4g1(이 커밋 — UiCore `DragOperation`·`DragEvent`·`DragOverReply`·`DragEndReason`·`PointerReply::detectDrag`·`beginDrag`·Element 가상 함수·`PopupRequest::dismissible`·`TouchDragThreshold`, UiFramework `ApplicationDragDrop.cpp`(감지·시작·경로·놓기·취소·재진입·장식 층), 툴팁과 공용 루트 감싸기 `WrapRootForPopup`·`ReleaseIdleRootHost`, 시험 `DragDropTests.cpp` 12개). UW4g2a f4fc97e3d(`DragDecorator`, `ColorDragOperation`, `ColorThemeStore::InsertColor`, 테마 막대 끌어 옮기기 — 시작 때 빠짐·자리 표시·놓기·밖에 놓아 지우기·취소 되돌리기, 시험), UW4g2b(이 커밋 — 갤러리 Drag & Drop 탭: 칩 셋·놓을 곳 둘·순서 바꾸기 목록·자체 견본 테마 막대·상태 글자·Reset, self-test 236–241). UW4g 리뷰 반영(이 커밋 — 개정 3, Overlay 닫기 루프 경계, 테마 막대 원래 테마를 이름으로 찾기·자리 표시 정리·다른 원천 흐림 안 함, 갤러리 실패 로그, 시험 보강).
- 리뷰어 한 명이 UW4g 끝에 교차 검증한다. 사람 확인(끌기 느낌·장식 위치·커서)은 끝에 모아서 묻는다.
