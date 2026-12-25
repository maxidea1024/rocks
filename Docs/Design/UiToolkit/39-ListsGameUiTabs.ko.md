## 39. 갤러리 Lists·Game UI 탭과 창 깜박임(GL1 — 15장 G10·G15)

- 상태: 개정 7(2026-12-25 — 갤러리를 닫을 때의 명시 해제, 39.3.1). 개정 6(2026-12-04 — GL1d 리뷰 반영, 39.8). 개정 5는 GL1d 구현 완료(39.7). 개정 4는 GL1d 설계, 개정 3은 리뷰 반영(39.6). 개정 2는 GL1a–GL1c 구현 완료(구현 중 정한 것 39.5, 남은 GL1d 39.4), 개정 1은 설계. 이 장이 GL1의 기준이다.
- 문제
  - 15장 G10: 갤러리에 UE "List Widgets" 탭 대응이 없다. Widget 층 전용 부품(UiWidget·UiScreens)을 보는 탭도 없다(16.2절 표의 Lists·Game UI 행은 예약만 있다).
  - 15장 G15: 창 주의 끌기(UE `SWindow::FlashWindow`·`DrawAttention`)가 없다.
- 순서: GL1a 창 깜박임 → GL1b Lists 탭 → GL1c Game UI 탭(Widget 호스트 포함) → 리뷰 → GL1d(남은 Game UI 견본 넷).

### 39.1 창 깜박임(GL1a — G15)

UE에는 둘이 있다.
- `SWindow::FlashWindow` → `SWindowTitleBar::Flash`: 직접 그린 제목 막대가 1초 동안 반짝인다. 깜박임 값 = 0.5(sin(2π·1·5.5·t)+1)·(1−t)이다(t는 0–1, `WindowFlashFrequency` 5.5·`WindowFlashDuration` 1). 제목 영역에 흰색(알파 = 값 × 0.4)을 덮고, 제목 글자·창 버튼 색을 흰색 → 검정으로 값만큼 섞는다(SWindowTitleBar.h 141–181행, .cpp 607–622행).
- `SWindow::DrawAttention` → `FGenericWindow::DrawAttention`: OS 작업 표시줄 주의다. Windows는 `FlashWindowEx`로 `UntilActivated`면 FLASHW_TRAY | FLASHW_TIMERNOFG, `Stop`이면 FLASHW_STOP이다(WindowsWindow.cpp 1170–1191행).

Rocks:
- `WindowTitleBar::Flash()`·`IsFlashing()`: 위 식 그대로다. 프레임 타이머로 1초 돌고 끝나면 타이머를 놓는다. 트리 밖이거나 Application이 없으면 NotReady를 돌려준다(부르는 쪽이 로그). 반짝이는 도중 트리에서 떨어지면 프레임 타이머가 멈춰 그 자리에 머물다가 다시 붙으면 이어서 끝난다(떨어진 동안은 그려지지 않는다). 덮는 색은 흰색 채움(UE `FlashTitleBrush`는 흰 그림 — 같은 결과)이다. 흰색 → 검정 곱하기는 UE처럼 창 버튼 아이콘·앱 아이콘에 건다(`WindowControlButton`·`WindowAppIcon::SetIconTint` — 버튼 판 바탕과 제목 글자는 그대로).
- `platform::WindowAttention{UntilActivated, Stop}`와 `Window::DrawAttention(WindowAttention)`(기본 Unsupported).
  - Win64는 `FlashWindowEx`이다(UE와 같은 플래그).
  - Mac(`requestUserAttention`)·Android는 각 backend 단계로 둔다. 기본 Unsupported를 돌려 쓰는 쪽이 로그를 남긴다.
- 찾기: UI 요소에서 창까지 가는 길은 UiCore `WindowAttentionService`(UiHostServices 서비스 — 링크·커서 서비스와 같은 방식)다.
  - `Flash()`는 제목 막대를 반짝인다(직접 그린 테두리가 없으면 NotFound).
  - `DrawAttention(WindowAttention)`은 OS 창에 넘긴다.
  - UiWindowHost `UiWindow`가 창마다 단다(제목 막대는 WindowChrome의 것).
  - UiFramework 자유 함수 `FlashWindow(const Element&)`·`DrawWindowAttention(const Element&, WindowAttention)`은 요소가 붙은 창의 서비스를 찾아 부르고, 서비스가 없으면 NotReady다.
- 갤러리: Widgets 탭에 "Window Flash"(UE 갤러리 1438–1444행 — 제목 막대 반짝임)와 "Request Attention"(3초 뒤 `UntilActivated` — 다른 창을 앞으로 둔 사이 작업 표시줄이 깜박이는지 사람이 본다) 단추를 둔다. 실패는 Warning이다.
- 시험
  - `UiFramework_WindowTitleBarFlashCurve`: 깜박임 값 곡선과 끝, 트리 밖 Flash, 반짝이는 동안 버튼 아이콘 곱하기 색·제목 색 그대로, 끝난 뒤 색 복원, 떼어 냄 동안 멈춤·다시 붙여 끝남.
  - `UiFramework_WindowAttentionServiceRoutes`: 서비스 없음 NotReady, 있으면 전달.
  - `UiWindowHost_NativeWindowAttentionRoutesAndDetaches`: OS 창 요청 전달, 제목 막대 없으면 NotFound, 있으면 반짝임, Detach 뒤 NotReady.
  - self-test 286은 기록 서비스로 Window Flash·Request Attention(지연 뒤 UntilActivated) 경로를 본다.

### 39.2 Lists 탭(GL1b — UE "List Widgets", SStarshipGallery.cpp 1499–1620행)

UE는 정수 15개를 목록·타일·트리에 나란히 두고 Add(끝에 더함)·Remove(아무 자리 하나 뺌) 단추를 둔다. 트리는 항목마다 자식 99 하나다. Rocks는 이것을 그대로 두고 16.5절 목록을 더한다.

- 왼쪽: Add·Remove(UE와 같음 — Remove는 결정적으로 가운데 자리다. 갤러리 self-test가 재현할 수 있게 하는 것으로, UE의 난수 자리 대신이다).
- 가운데 세 칸: 목록·타일·트리(같은 원본 — 정수 0–14, 트리 자식 99), 행은 숫자 글자다.
- 오른쪽 설정 칸(세 보기에 함께 적용)
  - 선택 방식 콤보(None·Single·Single Toggle·Multi).
  - Select On Navigation 체크.
  - 막대 보임(Auto·Always)·배치(Reserve·Overlay)·막대 끔 체크(38장).
  - Scroll Into View 정렬 콤보 넷과 "Scroll To Last"(마지막 항목 요청).
  - Scroll To End·Scroll To Start.
  - 휠 배수 콤보(1x·2x·4x).
  - 상태 글자(세 보기의 고른 수·항목 수 — 어느 보기에서 골라도 맞춘다).
- 왼쪽 단추에 트리 Expand All·Collapse All(16.5절)을 더한다. 행 끌어 놓기 표시는 Drag & Drop 탭 견본이 보인다.
- UE 차이(기록): UE 탭은 `TArray`·`TObservableArray`·공유 Observable 원본을 함께 보이고 Observable은 보기가 스스로 갱신된다. Rocks 목록은 원본 바뀜을 `Refresh`로 알린다(관찰 원본 대응은 없다 — 변경 통지 CN5 단계에서 다시 본다). UE 트리는 자식 99에도 99를 붙여 끝없이 펼쳐지지만 갤러리는 한 단계다.
- 아래: 열 머리 목록(`HeaderRow` + 다열 행 — Name·Value·Kind, 정렬·열 숨기기·막대 칸 맞춤 `SetHeaderRow`). 행 문맥 메뉴는 Outliner 견본이 이미 보인다(여기서는 두지 않는다 — Content Browser 견본은 Rocks Strata ST8a6에서 지웠다).
- 행 상태 색은 목록 기본(선택 바탕·hover)이다. 비활성 창의 선택색은 창을 옮겨 사람이 본다.
- self-test(번호는 16.8절 표 다음 번호): Add·Remove 뒤 세 보기 항목 수, 선택 방식 Multi에서 SelectAll, 정렬 머리 누름 뒤 첫 행, 막대 Always 보임.

### 39.3 Game UI 탭(GL1c — Rocks 추가, 16.2·16.10절)

#### 39.3.1 Widget 호스트

- UiDemo `GalleryWidgetHost`가 TypeRegistry·ModuleRegistration(`RegisterWidgetTypes`·`RegisterScreenTypes`)·ObjectRegistry를 소유한다(갤러리 창보다 오래 산다 — GalleryWindow 멤버).
- 글꼴은 `FontTextShaper`를 WidgetTree에 준다.
- Widget 객체 접근은 호출마다 `ObjectAccessScope(objects.OwnerAccess())`를 연다(입력 콜백 포함 — 핸들로 다시 찾는다, GameHud와 같은 규칙).
- 행 내용은 `Widget::TakeElement` 결과 Element이다. 해체는 탭이 떨어질 때 21.4절 미룬 해체를 따른다.
- 갤러리 견본은 자신을 그린 `Application`(캡처·self-test·창)보다 오래 산다. 그래서 `GalleryWindow` 소멸자가 먼저 화면 컨테이너를 비우고(`OnDeactivated`), 호스트가 붙잡은 위젯을 명시로 놓는다(`GameUiSample::ReleaseWidgets` → `GalleryWidgetHost::ReleaseElements` — `OnDestruct`). 화면 Element의 강한 참조는 컨테이너뿐이므로 비우기 전에 모아 쥐었다가 다 놓은 뒤 버린다. 탭을 만들다 실패하면 만들던 함수가 같은 일을 한다. 닫힌 대기열에 통지를 넣다 건너뛰는 일이 없다.

#### 39.3.2 견본 행

1. **화면 스택**(`ScreenStack`, UE CommonUI `UCommonActivatableWidgetStack`)
   - Push는 "Screen N" 제목 화면(WidgetAsset — controller `Screen`)을 쌓는다. 행의 Back 단추가 맨 위를 뺀다. Escape·게임패드 뒤로는 게임 입력 앞단 `ScreenInputRouter` 경로라 갤러리에 없다(39.7 1번).
   - 상태 글자는 화면 수다. 빠진 화면의 붙잡음(RootRef)은 놓는다.
2. **화면 대기열**(`ScreenQueue`)
   - Enqueue는 알림 화면을 넣고, Dismiss는 지금 화면을 닫아 다음을 보인다.
3. **탭 목록**(`ScreenTabListWidget` + `WidgetSwitcherWidget` — UE CommonTabListWidgetBase + WidgetSwitcher)
   - 탭 셋이 일반 페이지 셋을 바꾼다(화면 전환 `ScreenSwitcherWidget`은 화면 객체 전용이라 페이지 견본에는 WidgetSwitcher다).
4. **입력 장치별 보이기**(`HardwareVisibilityWidget`)
   - 장치 단추 셋(Keyboard & Mouse·Gamepad·Touch)으로 바꾸면 그 장치 안내만 보인다(39.7 1번).
   - 장치 상태는 `ScreenDeviceState::SetDevice`로 갤러리가 바꾼다(실제 패드 없이 보이기 위함).
5. **Safe zone**(`SafeZoneWidget`)
   - 흉내 inset 슬라이더(0–48)로 안쪽 내용이 비켜나는 것을 보인다.
6. **캐러셀·점 막대**(`CarouselWidget`·`CarouselNavBarWidget`)
   - 페이지 넷, 점 누름과 이전·다음, 자동 넘김 켬·끔.
7. **동적 항목 상자**(`DynamicEntryBoxWidget`)
   - 배치 콤보(세로·가로·줄바꿈·원형 — 처음은 원형). Add·Clear.
8. **객체 목록**(`ListViewWidget` — Object 항목)
   - 항목 추가·고름·ScrollObjectIntoView.
   - 목록 막대 속성(38.6 11번)을 체크로 바꾼다.
9. **값 바인딩**(`WidgetFieldBindings` — MVVM)
   - 견본 모델 값(슬라이더 위젯 `value`)이 진행 막대에 묶여 바뀐다(39.7 3번).
10. **UserWidget 애니메이션**(`UserWidgetAnimation`)
    - Play·Reverse로 불투명도·이동 트랙을 돌린다.

- 월드 위젯은 3D 장면이 필요해 행 설명이 WorldWidgetSelfTest를 가리킨다(16.2절).
- 각 행의 사람 확인(느낌·모양)은 마지막 사람 확인 목록에 넣는다.

#### 39.3.3 확인

self-test는 행마다 핵심 동작 하나를 본다.
- Push 둘·Back 하나 뒤 화면 수.
- Enqueue 둘·Dismiss 뒤 활성.
- 탭 바꿈 뒤 페이지.
- 장치 바꿈 뒤 보임.
- inset 뒤 내용 위치.
- 캐러셀 다음 뒤 페이지.
- 항목 상자 Add 뒤 수.
- 객체 목록 추가·고름.
- 모델 값 → 진행 막대 값(같음).
- 애니메이션 끝 상태.

### 39.4 남은 것

- ~~GL1d~~: 39.7절에서 끝냈다.
- Mac·Android `DrawAttention`(각 플랫폼 backend 단계).
- Game UI 탭의 월드 위젯 견본(3D 뷰포트 탭이 생길 때 — 지금은 `--surface-test`의 `VerifyWorldWidgetPlane`).

### 39.5 구현 중 정한 것(개정 2)

1. **창 주의 서비스 찾기**는 `FindUiHostServices`(조상까지)다. 요소 자기 묶음만 보면 루트가 아닌 요소에서 서비스가 없다.
2. **제목 막대 반짝임의 색 섞기**는 제목 글자만이다. 창 버튼·앱 아이콘은 누름·올림 상태 색을 둔다(상태 색과 섞이지 않게). 섞는 기준 색은 Application 테마로 푼 제목 색이다.
3. **Request Attention**은 3초 뒤 한 번 부른다(`WindowAttentionDelaySeconds` — 그 사이 다른 창을 앞으로 둔다). self-test는 기록 서비스로 Window Flash·Request Attention 경로를 본다(실제 제목 막대 곡선은 단위 시험).
4. **Lists 탭 Remove**는 가운데 자리다(UE 난수 대신 — self-test 재현). 빈 목록이면 아무것도 하지 않는다. 키는 더할 때마다 늘어나는 번호라 같은 값이 다시 들어와도 겹치지 않는다(값은 UE처럼 지금 개수).
5. **설정 부품 델리게이트**는 (견본 포인터, 함수 포인터)만 잡는다(델리게이트 안 델리게이트는 인라인 크기를 넘는다).
6. **Widget 호스트**: 위젯 이름은 트리 안에서 고유한 식별자여야 한다(공백·`#` 금지 — "Page1"·"Entry1"). 클래스로 만든 항목 UserWidget은 트리가 없어 처음에 `Initialize`한다. 항목 트리 레이블은 회수·재사용되는 동안 RootRef로 붙잡는다.
7. **배치 판**: 탭이 둘 늘어 UiDemo 배치 판을 5로 올렸다(옛 배치는 버린다).
8. **월드 위젯 행**은 `--surface-test`를 가리킨다(UiDemo에 따로 world widget self-test 인자가 없다).

### 39.6 리뷰 반영(개정 3)

1. **항목 이름 번호**: 레이블 이름 번호(`entrySerial`)는 Clear 뒤에도 늘기만 한다(회수된 항목 트리에 예전 레이블이 남아 같은 이름이면 만들기가 실패했다). 보이는 번호(`entries`)는 성공한 뒤에만 오른다.
2. **반짝임 색**은 UE처럼 창 버튼·앱 아이콘 그림에 곱한다(39.1 — 제목 글자가 아니다).
3. **Request Attention 타이머**는 토큰 칸을 약하게 잡는다(강하게 잡으면 콜백이 돌기 전에 단추가 사라질 때 토큰·콜백이 서로 붙잡아 새었다).
4. **붙잡음 정리**: 화면은 붙잡은 뒤 컨테이너에 넣고(넣기 실패면 놓는다), Back·Dismiss로 빠지면 놓는다. 항목 레이블은 트리 루트 간선이 살리므로 따로 붙잡지 않는다.
5. **해체 순서**: `ListsPage`·`GameUiPage`는 견본 상태를 root보다 먼저 선언한다(원본·델리게이트가 견본을 가리킨다 — 나중에 부서진다).
6. **self-test 보강**: Lists Remove 뒤 세 보기에서 그 항목이 사라짐, Game UI 탭은 둘째 탭 단추를 눌러 페이지 확인, 대기열은 Dismiss 전후 활성 화면, 항목 상자 수는 성공한 Add만, Widgets 표 되올리기 실패는 로그와 LayoutFailed.
7. **파일 나눔·상수**: `NumberItem`·`ListsSample`을 자기 파일로, 이름 없는 수(위 칸 비율·보기 수·줄 묶음 수·플레이어 번호·시험 프레임 한도)를 상수로, 공개 사용 예에서 `(void)`를 뺐다.
8. **반짝임 중 떼어 냄**: 떨어진 요소는 프레임 타이머가 돌지 않아 값이 그 자리에 머문다 — 떨어진 동안 그려지지 않고 다시 붙으면 이어서 끝나므로 그대로 둔다(요소 떼어 냄 알림은 엔진에 없다 — 붙음 알림만 있다). 시험이 멈춤·이어 끝남을 본다.

### 39.7 GL1d — 남은 Game UI 견본 넷(개정 4)

1. **입력 장치별 보이기**(39.3.2-4): 행에 장치 단추 셋(Keyboard & Mouse·Gamepad·Touch)과 `HardwareVisibilityWidget` 셋(장치마다 안내 글 — "Click to continue"·"Press A to continue"·"Tap to continue", mask 1·2·4)을 둔다. 장치 상태는 갤러리가 만든 `ScreenDeviceState` 하나를 셋이 함께 본다.
   - 엔진 변경: `ScreenDeviceState::SetDevice`를 공개한다(UE `UCommonInputSubsystem::SetCurrentInputType`도 공개 — 도구·시험·설정 화면이 장치를 정할 수 있다). 같은 장치면 알리지 않게 바꾼다(전에는 늘 알렸고 중복 거름은 라우터에만 있었다). 범위 밖 값은 계약 위반(Fatal)이다. `ScreenInputRouter`는 상태를 구독해 바깥에서 정한 장치도 따른다(39.8 1번).
   - Escape·게임패드 뒤로(39.3.2-1)는 게임 입력 앞단 `ScreenInputRouter` 경로라 에디터 갤러리 창 입력에는 없다 — UiScreens 시험 `UiScreens_StackQueuePoolAndBackArePlayerScoped`가 본다. 갤러리 스택은 Back 단추다.
2. **객체 목록**(39.3.2-8): `ListViewWidget` + Object 항목(항목은 글자 위젯 객체 — 행은 그 글자를 보인다). Add Item(더한 항목을 고르고 보이게)·Remove Last, 목록 막대 보이기 체크(38.6 11번 속성). 처음 채우는 항목은 고르지 않는다(목록 Element 전 고르기·스크롤은 NotReady).
3. **값 바인딩**(39.3.2-9): 모델은 슬라이더 위젯 객체의 "value" 필드(Notify 필드면 모델이 된다 — `WidgetFieldBindings`, 40장). 행의 Element 슬라이더가 모델의 setter(`SliderWidget::SetValue`)로 쓰면 setter가 Notify 통지를 내고, 묶인 진행 막대(`ProgressBarWidget::SetValue`)가 따라온다.
4. **UserWidget 애니메이션**(39.3.2-10): 글자 하나를 가진 UserWidget과 WidgetAnimation(1초 — 자기 불투명도 0.2 → 1, 글자 TranslationX 0 → 60). Play(Forward)·Reverse·Ping Pong 단추.
- self-test 289 GameUiMoreFailed: 장치 Gamepad 뒤 게임패드 안내만 보임, 객체 목록 Add 뒤 항목 수·Remove, 모델 쓰기 뒤 진행 막대 값, 애니메이션 끝 뒤 글자 이동 60.

### 39.8 GL1d 리뷰 반영(개정 6)

1. **라우터와 장치 상태 하나로**: 라우터가 `ObserveDevice`로 준 상태를 구독해 `device_`·`OnDeviceChanged`를 맞추고, 입력 관찰은 상태의 `SetDevice`로 간다(전에는 바깥 `SetDevice` 뒤 라우터가 옛 장치를 기준으로 삼아 마우스 입력이 와도 상태가 Gamepad로 남았다). 라우터 소멸자가 구독을 끊는다. 시험 `UiScreens_RouterFollowsExternalDeviceState`.
2. **선택 항목 조회**: `ListViewWidget::SelectedItem()`(UE `UListView::GetSelectedItem`)을 더했다(행 key ↔ 항목 handle 규칙은 `ObjectListRowKey` 한 곳). 시험 `UiWidget_ObjectListKeepsSelectedObjectWhenInsertingBeforeIt`에 단언을 더했다.
3. **목록 항목은 붙잡지 않는다**: 항목 글자 위젯은 붙잡지 않는 RootRef(`GalleryWidgetHost::ConstructRoot`)로 만들고 목록에 넣은 뒤 놓는다(목록이 강한 참조 — 지운 항목은 회수된다).
4. **Text 계약**: 고정 문구는 `Loc`(장치 안내·"Animated"·"Safe content"), 실행 중 값은 `Text::FromValue`다. 목록 행은 항목 Text를 그대로 shaping한다(원문을 꺼내지 않는다).
5. **self-test 289 보강**: 장치 안내 셋 모두(고른 장치만 보임), Add 뒤 새 항목이 고른 항목, 진행 막대 값 = 모델 값, 애니메이션 끝의 불투명도 끝 값·글자 이동 끝 값·재생 Ended, 단계마다 Error 로그. 애니메이션 값은 `GameUiMoreRows.h` 공개 상수를 시험과 함께 쓴다.
6. **그 밖**: 커브 키 오류를 그대로 넘김, PlayAnimation 주석(끝내기는 `StopAllAnimations`), 이름 없는 수 상수화, self-test 주석 자리·include 순서.
