## 20. Element 동작 정렬(UW8 상세 설계)

9.1절 UW8의 상세다. 2026-11-25 리뷰가 찾은 Element 동작 차이를 UE 5.8과 같게 맞추고, 완료 판정인 UV2(무효화)·UV3(입력 라우팅) 시험과 UV4 일부를 채운다. 근거 행은 UE 5.8.4 소스(`C:\github\UnrealEngine`) 기준이다. 설계 리뷰 20건을 반영했다(12장 초안 2.13).

### 20.1 지금 상태와 UE 차이

| 항목 | 지금(Rocks) | UE 5.8 | 결과 차이 |
|---|---|---|---|
| 시계 | 툴팁·타이머만 함수 포인터로 주입(`SetToolTipClock`·`SetTimerClock`). `ActivityIndicator`(자기 `Clock`)·`ProgressBar`·`Carousel`·`ViewportWorld`는 `platform::MonotonicNanoseconds`를 직접 읽는다. Carousel·ProgressBar는 그리기 밖(`Show`·`SetMarquee`·속성 갱신·Arrange)에서도 읽는다 | `FSlateApplication::TickTime`이 프레임마다 `CurrentTime`을 실제 시계로 정하고, 간격이 1/8초를 넘으면 `LastTickTime`만 당긴다(SlateApplication.cpp 1675–1686행). 위젯은 `FPaintArgs::GetCurrentTime`·`GetDeltaTime`(PaintArgs.h 71–79행)과 `GetCurrentTime()`(active timer 등록 — SWidget.cpp 1896–1898행)으로 읽는다 | 같은 프레임 안에서 부품마다 시각이 다르다. 시험·snapshot이 실제 시간에 묶인다(18장 Widgets 탭 기준 불일치) |
| hit grid 생성 | 그리기가 끝난 뒤 `HitGrid::Update`가 `ActiveChildren` 순서로 트리를 따로 돈다. clip과 겹치지 않는 Element는 뺀다 | 그리기 중 `SWidget::Paint`가 `AddWidget(this, 0, LayerId, 정렬 순서)`로 등록한다(SWidget.cpp 1577행). cache 패널·retainer는 자기 grid를 `AddGrid`로 끼운다(SInvalidationPanel.cpp 385행, SRetainerWidget.cpp 685행, HittestGrid.cpp 766행) | `PaintChildren`을 바꾼 Element(`OffscreenLayer`·`Carousel`)는 hit 대상과 그리기 대상이 어긋난다. 그리기 정렬(DrawBatch의 layer·순번)과 hit 순서도 다를 수 있다 |
| 비활성 hit | 비활성 Element와 그 하위 트리를 grid에서 뺀다. `Accepts`·`CandidateFromTop`·대체 `Element::HitTest`가 `IsInputPathActive`로 조상 비활성도 거른다(Element.cpp 159행) | 비활성도 등록하고, 경로를 루트부터 내려가 첫 비활성 위젯에서 자른다(HittestGrid.cpp 235–246행). 툴팁은 `bIgnoreEnabledStatus = true`로 찾는다(SlateUser.cpp 1351행) | 비활성 버튼을 누르면 그 뒤 형제가 맞는다(UE는 비활성 버튼의 부모가 받는다). 비활성 위젯의 툴팁이 안 뜬다 |
| 속성 갱신 | `UpdateBoundAttributes`가 Hidden·Collapsed 하위 트리를 통째로 건너뛴다. 보이기는 묶을 수 없다 | 자식마다 보이기 속성을 먼저 갱신하고, Collapsed가 아니면(Hidden 포함) 나머지 속성을 갱신한다(SWidget.cpp 1846–1859행) | Hidden(공간 유지) Element의 원하는 크기가 낡는다. 보이기를 묶을 수 없다 |
| navigation 변환 | 아무 Element도 키를 처리하지 않으면 `InputAdapter`가 방향키·Tab을 navigation으로 바꾼다(InputAdapter.cpp 84–106행). `ScreenInputRouter`도 D-pad를 바로 `Navigate`하고 East를 뒤로, South를 Enter로 합성한다(UiScreens ScreenInputRouter.cpp 120–190행). 초점이 없으면 첫 후보에 초점을 준다(Navigation.cpp 66행) | 초점 가능한 위젯의 기본 `OnKeyDown`이 bubble 중에 `FNavigationConfig`로 키를 방향으로 바꿔 `FReply::SetNavigation`을 돌려준다(SWidget.cpp 415–427행, NavigationConfig.cpp 13–38·59–81행). 그 뒤 초점 경로의 `OnNavigation`이 경계 규칙을 정한다. 처리 안 된 키에 대체 경로는 없다(SlateApplication.cpp 5045–5072행) | 초점 Element의 조상이 방향키를 먼저 받는다(UE는 `OnNavigation`으로만 본다). 키 대응을 사용자별로 바꿀 수 없다 |
| 방향 탐색 | 초점 가능한 후보 전체에서 중심 거리 비교 | hit grid 셀을 진행 방향으로 훑어, 후보가 있는 첫 줄에서 고른다(`FindFocusableWidget`, HittestGrid.cpp 366–570행, 쓸어 넓힌 사각형 598–640행) | 겹친 후보·멀리 떨어진 후보의 선택이 다르다 |
| 단일 자식 slot | 패널 slot은 이미 여백·정렬(`StackSlot`, `SlotPlacement` — Grid·UniformGrid·Wrap)을 가진다. 그러나 Widget 층 단일 자식 slot(`AlignedWidgetSlot` — Border·Button·SizeBox·ScaleBox·SafeZone·BackgroundBlur·Switcher·WindowTitleBarArea·Overlay·ScrollBox)은 `SlotPresenter` wrapper Element를 끼운다 | 단일 자식 위젯이 slot 여백·정렬을 직접 든다(`FSimpleSlot`·`TSingleWidgetChildrenWithBasicLayoutSlot`, BasicLayoutWidgetSlot.h) | 트리에 보이지 않는 Element가 끼어 hit·초점·접근성 경로가 길어진다 |
| 형 변환(CB2) | Element 계열 하향 `static_cast` 약 186곳, 검사 없음 | `SLATE_DECLARE_WIDGET`의 형식 정보와 `StaticCastSharedRef` | 잘못된 변환이 조용히 정의되지 않은 동작이 된다 |
| 스타일 | `StyleSet`·`AddCoreStyles`(버튼·텍스트 8개)는 있으나 아무도 쓰지 않는다. 부품은 `DefaultButtonStyle()` 같은 함수 기본값을 직접 쓴다 | 전역 `FSlateStyleRegistry`에 집합을 등록하고, 위젯이 생성 때 `FAppStyle::Get().GetWidgetStyle<T>("이름")`으로 받는다 | 에디터·게임 스타일 교체가 안 된다. 4.2절 세 집합이 없다 |

### 20.2 host 서비스 묶음

시계·스타일·텍스트 입력·팝업 허용 영역은 모두 "창 호스트가 주고 Element가 루트로 올라가 찾는" 값이다. 지금은 Element semantics에 하나씩 들어 있다. 이것을 `UiHostServices`(UiCore, 공유 레코드) 하나로 묶는다.
- `Application::ApplyHostServices`가 루트(툴팁 임시 호스트 포함)에 단다. `Element::FindUiHostServices()`는 한 번 올라가서 찾는다.
- 트리에 아직 붙지 않은 Element는 못 찾는다. 이때 시각은 0, 스타일은 내장 기본값이다. 붙으면 `TryAddChild`의 Layout 무효화로 다시 측정한다.
- 묶음은 Application마다 하나다. 프레임 시각이 Application마다 다르기 때문이다(월드 위젯은 World 시간). 여러 Application이 나눠 쓰는 자원(스타일 등록부)은 묶음 안의 공유 포인터로, 호스트가 한 번 만들어 모든 Application에 준다.

### 20.3 시계(UW8a)

- **시계 소스.** `ClockFunction`(UiCore `FrameTime.h`)은 초 단위 시각 공급 delegate다. 기본은 단조 시계다. 시험·snapshot은 `ManualClock`을 준다. 이 시계는 읽어도 전진하지 않고, 호스트가 `Advance(초)`로 올린다. 읽는 횟수가 결과를 바꾸지 않게 하려는 것이다.
- **프레임 시각(UE `TickTime`).**
  - `Application::BeginFrame()`이 프레임마다 한 번 시계를 읽는다. `currentTime`은 읽은 값 그대로다.
  - 간격이 1/8초(`MaxFrameDeltaSeconds`)를 넘으면 이전 시각(`lastTime`)만 당겨 `deltaTime`을 자른다. 누적 시각을 따로 두지 않으므로 타이머 마감과 시간 기준이 갈라지지 않는다.
  - 호스트는 입력 처리 전에 `BeginFrame`을 부른다. 측정·배치(`PrepareLayout`)와는 따로다.
  - 한 번도 `BeginFrame`을 부르지 않은 호스트(시험·단순 호스트)는 암묵 시작이다. 프레임이 열려 있지 않으면 입력 처리(`RoutePointer`·`RouteKey` 등), 예약(`StartTimer`·`StartFrameTimer`·`SetFocus`의 키보드 툴팁)이나 `PrepareLayout`이 먼저 연다. 입력이 연 프레임은 그 `PrepareLayout`까지 이어지므로, 입력과 배치 사이에 흐른 시간은 다음 프레임에 반영된다(UE 틱 순서와 같다). `PrepareLayout`이 그 프레임을 닫는다. 호스트가 `BeginFrame`을 한 번이라도 부르면 그 뒤로는 암묵 시작을 하지 않는다. 한 틱 안의 여러 `PrepareLayout`(월드 위젯 입력마다 배치)이 프레임을 여러 번 여는 일과, 바깥 시각과 앱 시계가 한 틱 안에서 섞이는 일을 막는다.
  - 요소 하나의 한 번짜리 애니메이션은 `ElementAnimation`(UiFramework `Application/ElementAnimation.h`)이 `StartFrameTimer` 위에서 센다(UE `FCurveSequence::Play`). 요소가 멤버로 가지고, 프레임마다 0–1 비율을 받는다. `Play`를 부른 프레임과 그 다음 프레임의 시간은 세지 않는다. 앞선 긴 작업의 시간이 다음 프레임 간격으로 와서 앞부분이 보이지 않는 것을 막는다.
  - 프레임 타이머는 프레임마다 한 번, 자른 `deltaTime` 이하만 진행한다(UE active timer에 앱 DeltaTime). interval 타이머 마감은 시각 그대로 본다.
  - 월드 위젯(UiWorld)은 `BeginFrame(FrameTime{world current, world delta})`로 World 시간을 준다(UE `WidgetComponent`의 widget tick). 지금 World에는 시각을 읽는 공개 접근자가 없다(`lastRealDeltaSeconds_`가 private). 그래서 그 접근자가 생길 때까지(World 모듈 요청, 엔진 런타임 세션) `WorldWidgetPresenter::Prepare`가 그리기 프레임마다 앱 시계로 `BeginFrame()`을 부른다.
- **읽는 곳.**
  - `UiHostServices`가 그 프레임의 `FrameTime`을 든다. Element는 그리기 밖(속성 갱신·Arrange·`Show`·`SetMarquee`)에서도 `FindUiHostServices()->Time()`으로 같은 값을 읽는다.
  - `PaintList`도 같은 값을 든다(UE `FPaintArgs`). cache root·표면 기록(`SurfaceRecorder`)의 목록도 같은 값을 받는다. `ViewportSource::Advance`는 프레임 번호와 함께 이 값을 받는다. 애니메이션 부품(`ActivityIndicator`·`ProgressBar` marquee·`Carousel`)은 이 값으로 위상을 계산하고 자기 시계 멤버를 지운다.
  - 툴팁 지연·타이머 등록·마감은 프레임 시각을 쓴다(UE `RegisterActiveTimer`가 `GetCurrentTime()` — SWidget.cpp 1898행). `SetToolTipClock`·`SetTimerClock`은 `SetClock` 하나로 합친다.
  - 호스트 대기 시간(`SecondsUntilNextTimer`)은 시계를 다시 읽어 마감까지 남은 시간을 계산한다(대기 계산만 — 상태는 바꾸지 않는다). 진행해도 실행되지 않을 타이머 — owner가 사라졌거나 루트 트리 밖(닫힌 탭 내용을 페이지가 쥐고 있을 때), 루트가 없음 — 는 앱을 깨우지 않는다(2026-12-08, 41.15절 4항 후속). 트리에 다시 붙으면 다음 계산부터 다시 본다. 바깥 시각으로 연 프레임 뒤에는 시계 대신 그 프레임 시각을 기준으로 한다(마감이 바깥 시각 기준이다).
  - **타이머는 owner를 따라간다(2026-12-24).** 창마다 `Application`이 따로라서, 탭을 떼어 새 창으로 옮기면 owner는 새 창에 있고 타이머는 옛 창에 남아 돌지 않았다. 인스펙터·아웃라이너·뷰포트·곡선 편집기가 뗀 창에서 갱신을 멈췄다. UE는 앱이 하나이고 active timer가 위젯에 붙어(`SWidget::RegisterActiveTimer`) 창을 옮겨도 돈다.
    - 타이머를 `Application`별 배열이 아니라 할당 없는 공용 목록에 건 순서로 잇는다. 타이머마다 지금 돌리는 `Application`을 적는다.
    - 타이머를 걸면 owner에 `Element::WatchHostAttachment`를 켠다. 그 요소가 호스트 있는 트리에 붙으면 `UiHostServices::NotifyAttached`로 알리고, 그 `Application`이 이어받는다. `OnUiHostServicesChanged`보다 먼저다.
    - 옮긴 타이머는 남은 시간만 들고 있다가, 새 창에서 처음 진행할 때 그 프레임 시각으로 마감을 정한다. 옮기는 순간에 정하지 않는 까닭은 새 창이 아직 첫 프레임을 열지 않아 시각이 0일 수 있어서다(그러면 첫 프레임에 바로 울린다). 그래서 간격 타이머는 남은 시간을 지키고, 프레임 타이머는 옮긴 뒤 첫 진행이 0이다. 두 창의 시계가 달라도 된다. 마감을 정할 때까지 `SecondsUntilNextTimer`는 0이다(새 창의 프레임을 바로 연다).
    - 콜백이 도는 타이머는 다시 부르지 않는다. 콜백이 owner를 다른 창으로 옮기고 그 창의 프레임을 안에서 돌려도 같은 콜백에 겹쳐 들어가지 않는다.
    - 재생 중인 위젯 애니메이션도 따라간다. 일괄 평가기의 타이머는 앱 루트가 소유해 저절로 옮겨지지 않으므로 평가기가 재생을 새 창의 평가기에 넘긴다(53.6.1절 1항).
    - 건 `Application`이 먼저 사라지면 남은 시간만 남기고 쉰다. owner가 다시 붙으면 이어진다.
    - `RescheduleTimer`는 지금 돌리는 `Application`에서만 된다.
    - 버린 대안: 부품마다 `OnUiHostServicesChanged`에서 다시 걸기(부품이 스무 곳이 넘고 빠뜨리면 조용히 멈춘다).
  - **시계 교체.** 프레임을 연 뒤 `SetClock`으로 시계를 바꾸면 UI 시각이 끊기지 않게 이어 붙인다(새 시계 값 + 차이). 걸린 타이머 마감·부품 원점이 옛 기준 그대로 맞는다. 첫 프레임 전에 바꾸면 새 시계 값 그대로다.
  - 바깥 시각(`BeginFrame(FrameTime)`)은 유한하지 않으면 무시하고, 간격은 0과 `MaxFrameDeltaSeconds` 사이로 자른다.
- **결정성.** UiDemo `--snapshot`·`--self-test`의 갤러리 확인은 `ManualClock`을 0초에서 시작해 프레임마다 1/60초 올린다. 그러면 Widgets 탭도 실행마다 byte가 같다.
- **묶음 수명.** `Application`은 루트를 받을 때(`SetRoot`) 묶음을 만든다. 루트를 바꾸거나 소멸할 때 옛 루트가 이 묶음을 들고 있으면 뗀다(가장 가까운 묶음이 이기므로, 옛 묶음이 남으면 다른 Application에 붙은 뒤에도 그것을 본다).
- **버린 대안.**
  - Element에 `Application*`를 주는 방식은 UiCore가 UiFramework를 알게 되어 버렸다.
  - 전역 시계는 창이 여럿인 호스트와 시험을 섞는다.
  - 읽을 때마다 전진하는 고정 시계는 읽는 횟수에 결과가 묶여 버렸다.

### 20.4 그리기 순서 hit grid(UW8b)

- **방식(구현 때 개정).** 처음 안은 그리기 중 등록(UE `AddWidget`)이었다. 하지만 Rocks는 cache root가 그리기를 부분 재사용한다(바뀌지 않은 하위 트리는 다시 그리지 않는다). 그래서 그리기 중에 등록하면 캐시된 하위 트리가 grid에서 빠진다. UE는 무효화 root가 grid를 들고 있다가 바뀐 위젯만 고치는 방식으로 이를 푸는데(`FHittestGrid::UpdateWidget`·`AddGrid`), Rocks에는 그 구조가 없다.
  - 대신 grid를 **그리기와 같은 순서로 걷는** 방식으로 만든다. 걷기는 plan revision이 바뀐 프레임의 그리기 직후에 한다(지금 규칙).
  - 결과는 UE와 같다. Rocks의 layer는 그리기 순서를 따라 줄지 않기 때문이다: Element의 layer는 부모가 지금까지 쓴 가장 높은 layer에서 시작하고(Element.cpp `PaintContents`), 형제는 그보다 낮아지지 않는다. 그래서 `DrawBatch`의 (layer, 순번) 정렬(DrawBatch.cpp 104–111행)은 그리기 순서와 같고, 그리기 순서로 걸은 grid의 위·아래가 화면의 위·아래와 같다.
- **걷는 자식.** `Element::HitTestChildren()`이다. 기본값은 `PaintChildren()`(그리기 자식)이다. 지금 `ActiveChildren` 대신 이것을 쓰므로, Carousel이 슬라이드 중 그리는 두 쪽만 맞는다(UE와 같이 보이는 것만).
  - `OffscreenLayer`는 보관 텍스처로 그리는 동안 `PaintChildren`이 비지만(OffscreenLayer.cpp 103–104행), 자식은 같은 자리에 보인다. 그래서 `HitTestChildren`을 활성 자식으로 재정의한다(UE `SRetainerWidget`이 자기 grid를 `AddGrid`로 붙이는 것과 같은 효과).
  - 그리기 자식을 바꾸는 Element(재정의하는 곳)는 바뀔 때 plan revision을 올려야 한다(grid를 다시 걷게).
- **등록 조건(지금 `Record`와 같다).**
  - Hidden·Collapsed는 하위 트리까지 뺀다.
  - clip과 겹치지 않는 clip Element도 하위 트리까지 뺀다.
  - `HitTestInvisible`은 자신과 자식을 후보에서 뺀다. `SelfHitTestInvisible`은 자신만 뺀다(clip 항목으로는 남는다).
  - 비활성은 빼지 않는다(UW8c, 20.5절).
  - 셀 색인·넓은 항목 목록은 지금 구조 그대로다(셀 128 px — UE HittestGrid.cpp 109행).
- **스냅샷 없는 판정.** grid가 없을 때 쓰는 `Element::HitTest`(Element.cpp 782행)도 `HitTestChildren` 역순·같은 규칙으로 맞춘다. 둘이 다르면 첫 프레임 입력이 다르게 간다.
- **한계.** grid는 plan revision이 바뀐 그리기 뒤에만 다시 만든다. 그리지 않은 프레임(최소화)에는 지난 것이 남는다(UE와 같다).

### 20.5 비활성 Element 경로 자름(UW8c — UW8b 뒤)

- `IsInputPathActive(scope, requireEnabled)`로 활성 검사를 인자로 뗀다. hit 판정은 보이기·scope만 보고, 활성은 아래 자름으로만 다룬다.
- `HitGrid::Find(point, scope, ignoreEnabled)`가 맨 위 후보를 찾은 뒤, 루트에서 그 후보까지의 경로를 내려가며 첫 비활성 Element 앞에서 자른다. 결과는 남은 경로의 가장 깊은 Element다(UE `GetBubblePath`). 경로가 비면(루트가 비활성) 없음이다. 자른 결과를 버리고 뒤 후보로 가지 않는다.
- `ignoreEnabled`의 쓰임은 다음과 같다.
  - 포인터 라우팅·커서 모양은 false다.
  - 툴팁 대상 찾기는 true다(UE SlateUser.cpp 1351행 — 비활성 위젯도 툴팁을 띄운다).
  - 영역 지도(UW7f)는 구조 판정이라 true다. 비활성 최대화 버튼도 그 자리는 버튼 영역이다.
- 키 라우팅은 지금처럼 초점 경로에서 비활성 Element를 건너뛴다(UE `RouteAlongFocusPath`의 `IsEnabled` 검사, SlateApplication.cpp 5049행).
- **초점은 비활성 하위 트리에 주지 않는다(UE와 다르게 정함, 47장 UP2a).** `SetFocus`는 대상과 조상이 모두 활성이어야 받는다(`IsFocusablePath`). UE `SetUserFocus`는 활성을 보지 않아(SlateApplication.cpp 2984–3032행) 비활성 부모 아래의 활성 자식에 초점을 줄 수 있고, 그 뒤 키는 비활성 부모만 건너뛰고 그 자식에 간다. UE도 포인터 경로(위 자름)와 그리기 효과(9장 UW3c `bParentEnabled`)는 조상의 비활성을 물려받는다. 키만 자기 활성을 보는 것은 UE 안의 불일치로 보고, Rocks는 비활성 하위 트리를 포인터·키·초점 모두에서 막는다. 47.6절 차이 테이블 `DisabledPath`가 이 차이를 고정한다.
  - 초점이나 capture를 가진 요소(또는 그 조상)가 비활성이 되면 Rocks는 capture를 놓는다(입력 경로 바뀜 통지). UE는 capture도 그대로 두어 비활성 위젯이 이동·뗌을 계속 받는다. Rocks는 비활성 하위 트리를 포인터에서 막는 규칙을 지킨다(47장 UP2b 장면 DisableHolder의 capture 항목).
  - **초점은 쥔다(47장 UP3b에서 UE에 맞춤).** UP2b까지 Rocks는 초점도 놓았다. 그러면 초점이 없어져 활성 조상(대화상자의 Esc 처리 같은 위젯 키 처리기)도 키를 받지 못하고, 누르면 스스로 비활성이 되는 버튼(적용 등) 뒤 Tab도 갈 곳을 잃었다. UE처럼 다음과 같이 바꾼다.
    - 초점 보유자는 그대로다. `FocusLost`를 보내지 않는다. 보유자가 트리에서 떨어지거나 접히고 숨으면 지금처럼 초점을 지운다(보이기·scope는 `IsInputPathActive(root, false, false)`로 본다).
    - 키는 초점 경로에서 막힌 부분을 건너뛴다. 막힌 부분은 루트에서 내려가 처음 만나는 비활성 Element와 그 아래 전부다(포인터 경로 자름과 같은 기준 — 위 `DisabledPath` 차이는 그대로). 그 위의 활성 조상이 preview·bubble로 키를 받는다.
    - navigation의 `OnNavigation` 걸음도 막힌 부분을 건너뛴다(UE는 비활성 위젯만 건너뛴다 — `SlateApplication.cpp` 3686행). 탐색은 보유자 자리에서 시작한다. Tab은 보유자 다음 Element로, 방향은 보유자 기하에서 훑는다.
    - 활성 조상 중 아무도 키를 처리하지 않으면 창 단계(20.7절)가 navigation으로 바꾼다. UE에서는 초점 경로 맨 위의 `SWindow`가 같은 일을 한다.
    - `SetFocus`가 비활성 하위 트리를 거절하는 규칙은 그대로다. 쥐는 것은 이미 가진 초점뿐이다. UE `SetUserFocus`는 비활성 위젯에도 초점을 준다(47.6절 차이 테이블 `FocusDisabledDirect`).
    - 비활성 Element의 초점 외곽선은 그리지 않는다(활성이 돌아오면 원인대로 다시 그린다). Application이 배치 전 정리(`ReleaseInactiveTargets`)에서 끄고 켠다.
    - 보유자에게 활성 변화를 알린다(UP3b 리뷰 M1). 키는 막힌 부분을 건너뛰지만 키 밖에서 오는 입력(IME 기록 — 19.2절)은 문맥으로 바로 간다. 그래서 같은 정리에서 바뀔 때마다 사용자별로 한 번 `Element::OnFocusHolderEnabledChanged(user, enabled)`를 부른다(같은 대상에 `SetFocus`를 다시 해 활성으로 돌아와도 부른다). IME 기록을 적용하는 `ProcessTextInput`은 적용 전에 이 정리를 앞당겨, 같은 메시지 펌프에서 비활성이 된 보유자가 기록보다 먼저 멈춘다(UP3b 재리뷰 L2). 활성을 속성 묶음(`BindEnabled`)으로 정한 요소는 프레임의 묶음 평가에서 값이 바뀌므로, 그 전까지는 아직 활성이고 그 사이의 IME 기록을 받는다(값이 바뀌는 시점이 프레임이라는 묶음의 뜻 그대로다 — 즉시 막으려면 `SetEnabled`를 쓴다). 알림 안의 `SetFocus`는 Busy다. `EditableText`는 비활성이 되면 조합을 버리고(값을 바꾸지 않는다 — 확정하지 않는다) IME를 끄며, 다시 활성이 되면 켠다. UE는 비활성 편집 상자에도 IME 문맥이 남는다 — 비활성 입력란이 값을 바꾸지 않게 하는 Rocks 결정이다.
    - Tab 순서 목록에 없는 초점(비활성 보유자, Tab 멈춤이 아닌 초점 요소)은 Tab 순서 자리(활성 자식 앞 순회)에 끼워 거기서 출발한다. UE `ToNextFocusedPath`도 초점 위젯 자리에서 출발한다.

### 20.6 속성 갱신과 보이기 묶기(UW8d)

- 보이기를 `Bindable<Visibility>`로 묶을 수 있게 한다(`Element::BindVisibility`). 사유는 Layout이다(UE `Visibility` 속성 — 부모 Layout).
- `UpdateBoundAttributes` 순서는 UE와 같다. 자식마다 보이기 묶음을 먼저 평가하고, Collapsed가 아니면(Hidden 포함) 나머지 묶음을 평가한 뒤 그 자식으로 내려간다. 루트도 같다.
- Collapsed 하위 트리의 묶음은 평가하지 않는다(그 Element의 보이기 묶음만 평가한다). 보이기가 Collapsed에서 바뀌면 Layout 무효화로 다음 원하는 크기 계산에 들어간다.

### 20.7 키 응답과 navigation 이벤트(UW8e1)

- **키 응답.** `Element::OnKeyEvent`는 `KeyReply`를 돌려준다: 처리 안 함 · 처리함 · 방향 navigation. 인자는 `KeyEvent`(사용자, 입력 이벤트, 조합 키, 이 키의 navigation 방향·동작)다. UE의 원인 구분(`ENavigationGenesis` Keyboard·Controller)은 쓰는 곳이 생길 때 더한다(지금 초점 원인은 모두 Navigation).
  - `NavigationConfig`는 입력 대응 규칙이라 그래픽·플랫폼과 무관해 UiCore에 둔다. Element 기본 처리와 시험용 `Element::SendKey`(사용자·입력으로 `KeyEvent`를 만들어 보냄)가 기본 대응을 쓴다.
  - 처리했다는 `OnNavigation` 응답은 대상 없는 Explicit(`NavigationBoundary::Handled()`)다. 초점은 그 Element가 이미 옮겼다.
- **기본 처리(UE `SWidget::OnKeyDown`).** 기본 구현은 Element가 초점을 받을 수 있고 KeyDown이며 `KeyEvent::navigation`이 있으면 navigation 응답이다. 키를 쓰고 싶은 override는 처리함을, 아니면 `Super::OnKeyEvent`를 돌려준다(UE 관례). override 13곳을 옮긴다.
- **navigation 이벤트(UE `OnNavigation`).**
  - navigation 응답이 나오면 키 라우팅을 멈춘다(조상은 키를 받지 않는다).
  - 그 뒤 초점 경로를 초점 Element부터 루트로 올라가며 `OnNavigation(사용자, 방향)`을 부른다. 결과 `NavigationBoundary`가 Escape가 아니면 거기서 멈추고 그 규칙(Explicit·Custom·CustomBoundary·Stop·Wrap)과 경계 Element로 탐색한다(UE `FSlateApplication::AttemptNavigation`). 스스로 처리했다는 응답(`handled` 마커)이면 탐색하지 않는다.
  - 기본 `OnNavigation`은 Element의 navigation 규칙(`SetNavigationRule`)을 돌려준다.
  - 조상이 키로 하던 방향 처리를 `OnNavigation`으로 옮긴다:
    - `MenuPanel`: Up·Down의 구분선 건너뛰기, Left의 하위 메뉴 닫기, Tab
    - `ListView`·`TreeView`: 선택 이동
    - `ScrollView`: 끝에서 경계 탈출
    - `Slider`: 값 변경
  - UE 근거: SListView.h 61–73행, SScrollBox.cpp 1285행, SSlider.cpp 193행.
- **`NavigationConfig`(UiCore, `Application`이 사용자별로 든다 — UE `FNavigationConfig`).**
  - 키 대응 테이블 기본값은 UE와 같다: 방향키·게임패드 D-pad → 상하좌우(NavigationConfig.cpp 19–29행). 왼쪽 스틱은 아날로그 경로다(축 16–17행, 임계값 0.5 — 13–14행).
  - Tab → Next, Shift+Tab → Previous다. Ctrl·Alt·Command가 눌려 있으면 바꾸지 않는다(59–81행). Next·Previous는 지금처럼 tree 순서(`MoveFocus`)로 찾는다.
  - 동작 키: 확인은 Enter·Space·패드 확인, 뒤로는 Escape·패드 뒤로다(31–38행). 버튼류는 키 대신 동작으로 누름을 판정한다(UE `GetNavigationActionFromKey`).
  - `Application`이 키마다 방향·동작을 계산해 `KeyEvent`에 넣는다(Element는 Application을 모른다).
- `InputAdapter`의 대체 변환을 지운다. Ctrl+F1 툴팁(UW4t, UE에 없음)은 처리 안 된 키 단계에 남긴다.
- **창 초점과 창 단계 navigation(47장 UP3b).** UE 초점 경로 맨 위에는 늘 `SWindow`가 있고 창은 초점을 받을 수 있다(`SWindow.cpp` 1783행). 그래서 경로의 어떤 위젯도 처리하지 않은 Tab·방향키는 마지막에 창의 기본 `OnKeyDown`이 navigation으로 바꾼다. 빈 곳을 눌러 창이 초점을 가진 뒤의 Tab도 이 길로 안쪽 첫 위젯에 간다. Rocks에는 창 Element가 없으므로 `Application`에 다음을 넣는다.
  - **창 초점.** 사용자별로 "요소 초점 없음"과 "창 초점"을 나눈다. 누름이 초점 가능한 Element를 찾지 못했고 그 사용자에게 요소 초점이 없으면 창 초점(원인 Pointer)이 된다. 요소 초점이 있으면 지금처럼 그 초점을 쥔다(9장 UW4f1 — 빈 곳을 누르면 초점은 두고 외곽선만 끈다. 편집 중인 값의 확정을 피하는 Rocks 결정이고, UE는 창이 초점을 가져간다. UP3b 장면에서 의도한 차이로 고정한다). 그렇게 쥔 초점이 같은 누름의 관찰자(바깥 누름으로 닫히는 메뉴 — 20.15절)로 경로를 잃었거나 이미 만료됐으면 누름 처리 끝에서 지우고 창 초점을 준다(UE에서는 창이 초점을 가져가 메뉴가 닫힌다). 창 초점은 scope 없는 라우팅(`RoutePointer`)의 누름만 만든다. scope 라우팅(`RoutePointerWithin` — 활성 화면·팝업)의 누름은 요소 초점을 지울 수는 있어도 창 초점을 만들지 않는다(UP3b 리뷰 H1·H2 — 아래 창 단계). 초점을 비우는 알림(`OnFocusLost`) 안에서 다른 요소에 초점을 주었으면 창 초점은 주지 않는다(요소 초점과 창 초점은 함께 있지 않다). `SetFocus(user, element)`는 창 초점을 요소 초점으로 바꾸고, `SetFocus(user, {})`(`ClearFocus`)는 둘 다 지운다. `GetFocus`는 창 초점에서 없음을 돌려주고, `HasWindowFocus(user)`가 창 초점을 알려 준다(`GetFocusCause`는 Pointer). 창 초점은 Application(창 하나)마다다. 입력 초기화(`ResetInput` — 창이 OS 초점을 잃음)는 요소 초점과 함께 창 초점도 지운다.
  - **창 단계.** 키 라우팅은 초점 경로 bubble → 전역 명령(`ProcessCommands(nullptr)`) → 창 단계 순서다. 창 단계는 처리되지 않은 KeyDown에 `KeyEvent::navigation`이 있고 사용자에게 요소 초점(비활성이 된 보유자 포함 — 20.5절)이나 창 초점이 있으면 그 방향으로 탐색한다. 찾지 못해도 키는 처리된 것이다(UE 창 응답과 같다). 요소 초점의 창 단계는 scope 라우팅(`RouteKeyWithin` — 팝업·modal·활성 화면)에서도 돌고 scope가 그 창이다. 창 초점의 창 단계는 scope 없는 라우팅에서만 돈다. scope 라우팅이면 처리 안 됨으로 돌려 범위의 주인이 정한다 — UiScreens 화면의 원하는 초점 대상(20.8절 초기 초점)과 GameAndMenu의 게임 입력(Tab·방향키·D-pad)이 창 초점에 삼켜지지 않는다(UP3b 리뷰 H1·H2). 전역 명령을 창 단계보다 먼저 보는 까닭: Rocks 전역 명령은 UE에서 창 아래 최상위 위젯의 명령 목록에 해당한다.
  - **창에서 시작하는 탐색(UP3b 덤프로 정함).** 창 초점의 Next는 Tab 순서 첫 Element로 간다(UE와 같다 — `ToNextFocusedPath`가 창에서 첫 초점 가능 자손으로 넓힌다). Previous는 마지막 Element로 간다. UE는 잎(창)에서 Previous면 `MoveFocus`가 false라 창에 머문다(`WidgetPath.cpp` 172–181행). Rocks는 Shift+Tab도 Tab의 정확한 역이 되게 한다(UP3a `TabNested`와 같은 결정 — 47.6절 차이 테이블 `WindowFocusShiftTab`). 방향키는 출발 기하가 없어 옮기지 않고 처리된 것으로 끝난다(UE와 같다 — 덤프 `WindowFocusArrows`). 창 초점은 scope 없는 라우팅만 쓰므로 첫·마지막은 Application 루트 안에서 고른다.
  - **창 키 대상(53장 개정 92).** UE 대화상자(`SCustomDialog`)는 `SWindow` 자신이라, 요소 초점이 없고 창만 초점을 가져도 `OnKeyDown`으로 Enter·Escape를 받는다. Rocks 대화상자는 창 안의 내용이라 그 키를 받지 못했다. 처음 초점 단추가 꺼져 있을 때, 초점을 가진 요소가 사라진 뒤, 창이 OS 초점을 잃었다가 돌아온 뒤에 그렇다. 그래서 창마다 키를 대신 받을 요소 하나를 `Application::SetWindowKeyTarget`으로 정할 수 있다.
    - 요소 초점이 없는 사용자의 키(누름·반복·뗌, 패드 단추)는 대상에서 루트까지의 경로로 간다. 순서는 요소 초점이 있을 때와 같다: preview → 요소 명령 → `OnKeyEvent` → 전역 명령 → 창 단계. 초점 요소가 트리에서 빠졌거나 숨은 뒤의 첫 키도 초점을 지우고 이 길로 간다.
    - 창 단계는 창 초점이 있을 때와 같다. Tab은 첫 대상, Shift+Tab은 마지막 대상으로 가고 방향키는 옮기지 않고 처리된 것으로 끝난다. 대상이 navigation으로 답해도 같다. `HasWindowFocus`는 바꾸지 않는다.
    - 대상은 약한 참조다. 지금 루트 아래에 있고, 보이고, 활성일 때만 쓴다. 아니면 정하지 않은 것과 같다. 루트를 바꾸어도 지우지 않으므로 다시 그 루트 아래로 들어오면 이어 쓴다.
    - scope 라우팅(`RouteKeyWithin` — 메뉴·팝업·활성 화면)에서는 쓰지 않는다. 열린 메뉴가 받을 Escape를 대화상자가 가져가지 않는다.
    - 대상은 초점을 갖지 않는다. 초점 외곽선, 글자 입력, 접근성 초점은 그대로다. 대화상자를 초점 받을 수 있게 만드는 방법은 쓰지 않는다. 빈 곳을 누를 때 편집 중인 값이 확정되어 위 창 초점의 결정과 어긋난다.
    - 모달 창은 `UiWindowSet`이 그 내용을 대상으로 정한다. 모달이 아닌 창은 여는 쪽이 정한다(에디터의 Open Project·New Project 창).
  - 초점이 아예 없고(입력 전, `ClearFocus` 뒤) 창 키 대상도 없으면 키는 지금처럼 위젯 경로·창 단계 없이 전역 명령만 본다. UE도 사용자 초점 경로가 비면 아무 위젯도 키를 받지 않는다.
  - 창 활성화로 생기는 UE 창 초점(`EFocusCause::WindowActivate`)은 후속으로 둔다(UP3b 결정). Rocks 입력(`InputEventType`)에는 OS 초점을 잃는 `FocusLost`만 있고 얻는 사건이 없다. Input에 창 활성화 사건이 생기면 InputAdapter가 그때 요소 초점이 없는 사용자에게 창 초점을 준다. 그 전까지 창 초점은 누름으로만 생긴다. Application에는 사용자를 지우는 API가 없어 사용자별 창 초점은 `ResetInput`·`SetFocus`로만 끝난다. 사용자 제거(패드 끊김의 사용자 반납 등)가 생기면 그때 요소 초점과 함께 지운다(UP3b 리뷰 L3 — 후속).
- **회귀 시험.** 메뉴(구분선·하위 메뉴·Tab)·목록 선택·스크롤·슬라이더의 키보드 동작을 이 단계 전 시험과 같은 결과로 확인한다.

### 20.8 게임패드·초기 초점(UW8e2 — UW8a·UW8e1 뒤)

- 버튼 누름·뗌(`GamepadState`)을 같은 키 경로의 KeyDown·KeyUp으로 보낸다. `input::Key`(Input 모듈 — 다른 시스템과 공유)에 가상 키를 더하지 않고, `KeyEvent::chord.gamepad`에 버튼을 싣는다. 방향(D-pad)·동작(South 확인, East 뒤로)은 `NavigationConfig`가 정한다. `OnGamepadButtonDown`은 지우고, 패드를 직접 다루던 Slider(조종 잠금)·InputKeySelector(버튼 고르기)는 `OnKeyEvent`의 패드 분기로 옮긴다.
- 패드 상태(지난 버튼·스틱 반복)는 `Application`이 패드 자리마다 든다(`RouteGamepadState`). UI가 받지 않는 입력(Game 모드, 초기 초점으로 소비)도 `SyncGamepadState`로 상태를 맞춘다. 그래야 누르고 있던 버튼이 다음에 새 누름으로 보이지 않는다.
- 왼쪽 스틱은 임계값을 넘는 순간과 반복 간격(프레임 시각)으로 방향 navigation을 만든다(UE `GetNavigationDirectionFromAnalog` 83–105행 — 첫 반복 0.5초, 다음 0.25초, 0.9보다 세면 절반). 두 축이 모두 넘으면 더 크게 민 축이다. 스틱 navigation은 키 없는 navigation 이벤트로 초점 경로에 보낸다.
- `ScreenInputRouter`의 직접 `Navigate`·Enter 합성을 지운다. 확인·뒤로는 `NavigationConfig` 동작으로 처리한다(South = 확인, East = 뒤로 — UE `Virtual_Gamepad_Accept`·`Back`). 키를 보던 분기(메뉴 닫기 Escape, 콤보 고르기 Enter, 메뉴 팝업 preview)는 동작이나 패드 버튼으로 판정한다. 순서는 키보드와 같이 화면 action 매핑이 먼저다.
- 끊긴 패드와 UI가 받지 않는 입력(Game 모드, 매핑·초기 초점이 소비)의 뗌은 초점 경로에 누름 취소(`OnKeyCancelled`)로 보낸다. 뗌으로 보내면 버튼이 눌린다.
- 스틱을 민 채 이벤트가 오지 않아도(backend는 상태가 바뀔 때만 보낸다) `PrepareLayout`이 프레임마다 반복을 잇는다(UE는 analog를 매 tick 보낸다).
- **초기 초점.** UE Slate는 초점이 없으면 아무것도 하지 않고, 게임 UI는 화면 활성화 때 원하는 초점 대상에 초점을 준다(UE `UUserWidget::DesiredFocusWidget`, CommonUI `GetDesiredFocusTarget`). Rocks도 `Application`은 초점 없는 navigation을 하지 않는다(창 초점의 창 단계 — 20.7절 — 는 scope 없는 라우팅만이라 화면 라우팅에는 닿지 않는다). 대신 UiScreens 화면이 활성화될 때와 초점이 사라진 채 navigation·확인 입력이 올 때 화면의 원하는 초점 대상에 초점을 준다. 지금 Navigation.cpp 66행의 "첫 후보" 동작은 이 정책으로 옮긴다.

### 20.9 방향 탐색 UE 규칙(UW8f — UW8b·UW8c·UW8e1 뒤)

`HitGrid::FindNextFocusable(start, direction, reply, user, scope)`가 UE `FindFocusableWidget`(HittestGrid.cpp 366–570행)과 호출부(598–640행)를 옮긴다.
- **사각형.**
  - 시작 사각형은 초점 Element의 그리기 경계(회전·배율 포함)다.
  - 진행 축으로 경계 규칙 Element의 사각형 끝까지 쓸어 넓히고, 수직 축은 양쪽을 0.5씩 줄인다(598–640행).
- **훑기.** 셀을 진행 방향으로 한 줄씩 훑는다.
  - 후보가 있는 첫 줄에서 고른다. 진행 축 비교는 허용오차 0.1로 한다(`A ± 0.1 < B`).
  - 같은 줄 안에서는 진행 축 거리가 가까운 것, 같으면 중심 거리 제곱이 작은 것이다.
- **후보.**
  - hit grid에 등록되고 초점 받을 수 있고 활성이며, 그 사용자가 볼 수 있는 Element다(UE `IsCompatibleUserIndex`·`SupportsKeyboardFocus`·`IsEnabled`).
  - `HitTestInvisible` 아래 Element는 등록 후보가 아니므로 탐색 후보도 아니다(UE와 같다).
  - 경계 Element의 자손이어야 한다(`NotADescendant` 검사 454–460행).
  - 고른 후보의 조상이 비활성이면 그 후보를 비활성 목적지에 넣고 다시 찾는다(`IsParentsEnabled`, 528–533행).
- **경계 규칙.** 찾은 것이 경계를 넘으면 규칙을 적용한다(495–523행). Explicit는 지정 대상, Custom·CustomBoundary는 delegate, Stop은 없음이다. Wrap은 반대쪽 변에서 한 번 더 훑는다(516–523·543–560행).
- **scope.** Rocks 팝업은 같은 창 grid 안에 있다. 그래서 지금의 `scope` 인자(팝업·modal 범위)를 유지한다. Escape 규칙이어도 scope 밖으로는 나가지 않는다. UE는 팝업이 별도 창이라 이 문제가 없다.
- **셀 범위(리뷰 반영).**
  - 셀 수는 창 크기 / 128 + 1이다(UE `SetHittestArea`). 축마다 2^16개를 넘지 않는다.
  - 등록과 점 찾기 모두 셀 좌표를 이 범위로 자른다(UE `GetCellCoordinate` 891행). 창 밖에 있는 요소(창보다 넓은 내용 안의 후보)는 가장자리 셀에 들어가므로 탐색에서 빠지지 않는다.
  - 셀 64개를 넘는 넓은 요소는 셀 대신 따로 보관한다. 탐색에서는 그 요소가 덮는 셀 줄과 띠 범위에서만 만난다. UE는 이런 요소도 모든 셀에 넣으므로 결과가 같다.
  - 비활성 조상 재시작의 상한은 1024회다(재시작마다 후보가 하나씩 빠진다). UE에는 상한이 없다. 상한을 넘으면 찾지 못한 것으로 끝낸다.
- **스크롤에 가려진 후보.** 완전히 잘린 요소는 grid에 없다. 초점이 스크롤 영역 안에 있고 방향이 스크롤 축이면, grid보다 그 영역 안을 먼저 찾는다(53.20절).
- **시험.** `NavigationSearchTests`는 Application 경로를 본다. `FocusSearchTests`는 거르기 없이 grid에 직접 묻는다: 비활성 조상 재시작, 자손 검사와 Escape, 경계 밖 후보의 Stop·CustomBoundary·Wrap, ReachedEdge, 넓은 후보, 창 밖 후보.
- **확장점.** UE 1179행은 하위 트리 메타데이터 확장점으로, `GEnableNavigationExperimental`(기본 false, 35행)일 때만 쓴다. Rocks는 탐색 방식을 교체 가능한 계약으로 두되 기본값은 위 규칙 하나다.

### 20.10 단일 자식 slot·CB2(UW8g)

- **단일 자식 slot(UE `FSimpleSlot`).**
  - UiFramework 단일 자식 Element(`Frame`·`Button`·`SizeBox`·`ScaleLayer`·`SafeArea`·`BackgroundBlur`·`Switcher` slot·`WindowTitleBarArea`·`Overlay` slot·`ScrollView` 내용)가 `SlotPlacement`(여백·정렬)를 직접 든다.
  - 배치는 지금 `SlotPlacement::ArrangeChild`를 쓴다(UE `ArrangeSingleChild`).
  - 가운데 정렬은 UE `AlignChild`와 같다: 여백을 포함한 칸 기준 `(칸 - 자식) / 2 + 앞 여백 - 뒤 여백`(`LayoutUtils.h` 664행). 여백이 비대칭이면 여백 안쪽의 가운데에서 여백 차이의 절반만큼 더 민다. `Frame`과 stack slot(주축·가로지르는 축)도 같은 공식이다(47.6절 — UP1a 덤프가 찾음).
  - 흐름 방향이 오른쪽→왼쪽이면 여백 좌우와 가로 `Start`·`End`를 바꾼다(47.3.2절).
  - Widget 층 `AlignedWidgetSlot`은 wrapper 대신 그 값을 Element에 넘긴다. `SlotPresenter` Element는 지운다. `SlotPlacement`는 mixin으로 남긴다.
  - `ScrollBoxWidget`은 이미 `StackSlot` 여백으로 대체할 수 있다.
- **형식 정보(CB2).**
  - `ElementType`(이름, 부모 `ElementType*`)을 둔다. 클래스 선언에 `ROCKS_UI_ELEMENT(Class, Super)`를 쓴다(UE `SLATE_DECLARE_WIDGET` — `using Super`, `using ThisClass`, 정적 `StaticType()`, 가상 `GetType()`). 3.2절의 `ROCKS_UI_` 접두 규칙에 맞는다.
  - `IsA<T>()`는 부모 사슬을 따라간다. `ElementCast<T>(ptr)`는 아니면 빈 포인터, `StaticElementCast<T>(ptr)`는 Release 밖에서 assert한다.
  - 두 함수 모두 `static_assert(IsSameV<typename T::ThisClass, T>)`로 매크로를 빠뜨린 파생 클래스를 막는다(부모 `StaticType`이 상속되어 잘못된 변환이 통과하는 일).
  - policy는 변환 대상 형식이 Element 계열인지로 판정한다(형식 이름이 아니라). UI 모듈의 Element 하향 `static_cast`를 0으로 만든다.
  - 약 186곳 변환 교체는 동작 불변 기계 변경이라 따로 커밋한다.
- **리뷰 반영.**
  - 접힌 자식은 slot 여백도 차지하지 않는다. `SlotDesiredSize`·`MeasureInSlot`이 `{}`를 돌려준다(옛 `SlotPresenter`와 같다).
  - 형식 같음 판정은 주소가 같거나, 부모 사슬 전체의 이름이 같은지로 한다. 이름 비교로 물러나는 경우는 Modular 링크에서 inline 정적 사본이 모듈마다 생길 때다.
  - 이름은 이름공간 없는 클래스 이름이다. 그래서 policy `ui-element-name`이 UI 모듈(시험 포함) 안의 `ROCKS_UI_ELEMENT` 이름 중복을 거부한다.
  - policy `ui-element-cast`는 class·struct, 모든 기반(둘째 기반, protected·private 상속), 이름공간 한정, 뒤쪽 const(`<T const&>`)까지 본다.
- **버린 대안.** CRTP 기반 클래스(`ElementBase<Self, Super>`)는 매크로 없이 되지만, 모든 Element의 상속 줄을 바꾸고 다중 상속(`TextInputContext`)과 섞기 어렵다.

### 20.11 스타일 등록부(UW8h1·UW8h2)

- **`StyleRegistry`(UiCore, 공유 — UE `FSlateStyleRegistry`).** 이름 있는 `StyleSet`을 등록한다. 집합은 부모 집합 이름을 가질 수 있고, 찾지 못한 이름은 부모로 올라간다(UE `FSlateStyleSet::ParentStyleName`). 호스트가 한 번 만들어 `UiHostServices`로 모든 Application에 준다. 전역은 아니다.
- **앱 스타일(UE `FAppStyle`).**
  - `UiHostServices`가 활성 집합 이름과 집합 revision을 든다. 기본은 `CoreStyle`이다.
  - 에디터 호스트는 `EditorStyle`(부모 `CoreStyle`)로 바꾼다. 게임 Widget 기본은 `GameWidgetStyle`(UMGCoreStyle)이다.
- **조회 시점.** 측정·배치·그리기 모두 같은 값을 써야 한다. 크기를 정하는 여백·글꼴이 측정과 그리기에서 달라지면 안 되기 때문이다.
  - 부품의 `Args::style`(`Optional`)이 비었으면 부품은 처음 측정될 때 `FindUiHostServices()`의 활성 집합에서 UE 키로 스타일을 찾아 값을 복사해 든다. UE가 생성 때 `FAppStyle`에서 받는 것과 같은 효과다. 키가 없으면(등록부 없음 포함) 내장 기본값으로 돌린다.
  - 집합 revision이 바뀌면(집합 교체·값 변경) `Application`이 테마 revision처럼 전체 Layout·그리기 cache를 무효화한다. 부품은 다음 측정 때 다시 찾는다.
- **형식별 테이블.** 지금 있는 스타일 구조체 전부를 테이블로 둔다: 버튼, 체크, 텍스트, 편집 텍스트, 스크롤 막대, 진행 막대, 슬라이더, 콤보, 테이블 머리, 독 탭, 창, 메뉴, 툴팁. 색·brush·실수·여백 표도 둔다.
- **구현(UW8h1).**
  - 스타일을 값으로 드는 부품(Button·ProgressBar·Slider·ScrollBar)은 `SetStyle`(Button은 `Args::style` — 이제 `Optional`)로 명시하지 않았으면 `ApplyStyles`에서 활성 집합의 UE 키 값을 받는다. `Element::Prepass`가 스타일 revision이 바뀐 요소에서 `ApplyStyles`를 부른다. 새로 붙은 하위 트리는 처음 측정 때 받는다.
  - 기본 함수를 그 자리에서 부르던 곳(독 탭 크기, 스크롤 막대, 메뉴·제목 막대 툴팁 글꼴)은 `Element::FindStyle(키, 기본값)`으로 그 자리에서 찾는다.
  - revision이 바뀌면 `Application`이 테마 revision을 올리고 트리 전체 측정을 다시 하게 한다(`SyncStyleRevision`).
  - 한계: `ToolTip`은 생성 때(트리에 붙기 전) 스타일로 부분을 짜므로 아직 활성 집합을 쓰지 않는다(툴팁 factory가 명시 스타일을 넘긴다). Widget 층(`ButtonWidget` 등)은 늘 명시 스타일을 넘긴다 — 게임 Widget 기본 집합(`GameWidgetStyle`)은 UW8h2에서 Widget 기본값의 출처로 맞춘다.
- **리뷰 반영(UW8h).**
  - 이름은 UE `FName`처럼 ASCII 대소문자를 가리지 않는다. UE도 "Scrollbar"로 등록하고 "ScrollBar"로 찾는다(StarshipCoreStyle.cpp 194행, StarshipStyle.cpp 170행). Rocks 등록 철자는 UE 철자 "Scrollbar"다.
  - `UiHostServices`는 활성 집합을 포인터가 아니라 이름으로 들고, 찾을 때마다 등록부에서 푼다. 같은 이름으로 다시 등록한 집합을 본다.
  - revision은 늘어나기만 한다. 집합을 바꾸거나 빼거나 등록부를 바꾸면, 빠지는 쪽의 revision을 기준값에 접어 넣는다. 합이 같아져 무효화를 놓치는 일을 막는다.
  - `Element::Prepass`는 측정이 깨끗해도 스타일 revision을 먼저 본다. 깨끗한 하위 트리가 다른 앱으로 옮겨지거나 루트로 다시 붙는 경우 때문이다. 다르면 다시 받고 자기와 자식을 다시 측정한다.
  - 그리기 때 즉석 조회하던 독 탭·스크롤 막대 스타일은 `ApplyStyles`에서 받아 둔다(측정·그리기 같은 값).
  - `Slider`는 막대 두께·손잡이 크기가 바뀌면 Layout을 무효화한다.
  - 857ad29dc는 `CoreStyles.h` include가 빠져 그 커밋만으로는 빌드되지 않는다(a4cb3110d에서 해결 — bisect 주의).
- **두 단계.**
  - UW8h1은 등록부·앱 스타일·조회·무효화와 `CoreStyle`의 지금 값(함수 기본값 옮김)이다.
  - UW8h2는 세 집합 값을 4.2절 출처(StarshipCoreStyle.cpp, StarshipStyle.cpp, UMGCoreStyle.cpp)에서 옮기고 출처 행 대조 시험을 단다(UV8 일부). Rocks 구조체가 없는 항목은 15장 빈칸 목록에 남긴다.

- **구현(UW8h2) — 세 집합 값.** 줄 번호는 UE 5.8 로컬 클론 기준이다. `CreateStandardStyleRegistry`가 세 집합을 한 등록부에 넣는다.
  - **`CoreStyle`(StarshipCoreStyle.cpp).** UW3 이후 함수 기본값이 이미 출처 행 대조 시험(`StyleTests`)을 갖고 있다. 집합은 그 값을 이름으로 낸다(UW8h1).
  - **`EditorStyle`(StarshipStyle.cpp, 부모 `CoreStyle` — 205행 `SetParentStyleName`).**
    - UE 에디터 스타일은 Rocks 형식이 있는 키를 하나도 다시 정하지 않는다. `SyncParentStyles`(170–174행)는 부모 값을 읽기만 한다. 그래서 그 키들은 부모로 올라가 코어 값을 받는다.
    - 에디터에만 있는 키 `Menu.Label.Padding`(0)·`Menu.Label.ContentPadding`(10, 2)(3394–3395행)을 여백 테이블에 둔다.
    - `Brushes.Title` tint(155–160행, 사용자 설정 색)는 Rocks에 소비처가 없어 빈칸이다.
  - **`GameWidgetStyle`(UMGCoreStyle.cpp, 부모 없음 — UE와 같다).**
    - 색은 테마 슬롯이 아니라 `FUMGColor` 고정 선형 색이다(42–91행). 원문 값을 그대로 옮긴다. `White`·`White25`·`ForegroundHover`가 (0, 1, 1)인 것도 그대로다 — 의도는 확인할 수 없고, 룩은 UE를 따른다.
    - `Button`(407–427행): 둥근 상자(Secondary·Hover·Header, 반경 4, 외곽선 InputOutline·Hover·Hover, 두께 1, `Icon32x32`), 비활성 brush 없음, 두 여백 `ButtonMargins`(12, 1.5)(CoreStyle.cpp 54행), 전경 ForegroundHover(비활성 Foreground). `bUseBrushTransparency`(412–414행)는 외곽선 알파에 brush 알파를 곱하는 것인데 세 색이 모두 불투명이라 결과가 같다 — Rocks에 이 마커는 두지 않는다.
    - `NoBorder`(307–323행): brush 없음, 여백 (0,0,0,1)·(0,1,0,0), 전경은 상속(UseForeground).
    - `NormalText`(238–243행) Regular 10, `SmallText`(266–267행) Regular 8, 색은 상속이다. 그림자·강조색·강조 모양은 Rocks `TextStyle`에 칸이 없어 빈칸이다(코어도 같다).
    - `Slider`(722–731행): 막대는 단색 흰색(비활성 회색 0.5 — Color.cpp 18행), 두께 2, 손잡이 크기 8×14. 손잡이 그림("Common/Button" PNG)은 옮기지 않고 코어 손잡이 brush를 쓴다.
    - UE PNG 자원(`Common/*`·`Old/*`)으로만 정의된 키(`Checkbox`·`ProgressBar`·`Scrollbar`·`ToolTip.Background`·`Window`·`Docking.*`·`Menu.*`·`WindowMenuBar.*`)는 넣지 않는다. UE 콘텐츠는 재배포할 수 없어서다. 이 키들은 부품 기본값(코어 값)으로 떨어진다. 15장 2절 빈칸 목록에 남긴다.
  - **Widget 기본값(UE `DefaultStyleCache` — SlateCore DefaultStyleCache.cpp 25–75행).** 게임 UMG 위젯은 생성 때 `FUMGCoreStyle`의 값을 받는다. 그래서 `ButtonWidget`의 기본 스타일은 `GameWidgetStyle`의 `Button`이고, `SliderWidget`은 `Slider`를 넘긴다. 나머지 Widget(`CheckBox`·`ProgressBar`·`ScrollBar`)은 위 PNG 빈칸 때문에 코어 값이다.
    - 에디터 위젯(UE `IsEditorWidget` → 코어 `EditorUtilityButton`, 80행)의 구분은 Strata 단계에서 한다.
    - `UTextBlock`은 캐시를 쓰지 않고 생성자에서 글꼴을 정한다(TextBlock.cpp 36행) — `TextLabelWidget`은 UW9에서 맞춘다.
  - **호스트.** UiDemo 창(편집기 룩)은 표준 등록부를 받고 앱 스타일을 `EditorStyle`로 둔다(UE 에디터 `FAppStyle`). 게임 화면 Application은 `CoreStyle`이다(UE 게임의 Slate 위젯도 코어 스타일을 받는다).
  - **시험.** `StyleTests`가 두 집합 값을 출처 행과 대조하고, 등록부 시험이 부모 사슬(에디터 → 코어)과 부모 없는 게임 집합을 본다.

### 20.12 UV2·UV3·UV4 시험(UW8i)

8장의 장면 구성 중 이 단계까지 구현된 것을 모두 시험으로 만든다. 기대값마다 UE 근거 행을 단다.
- **UV2 무효화.**
  - 같은 값 설정은 무효화 0회다.
  - 사유 정규화: RenderTransform·Visibility 변경은 부모 Layout이다.
  - 크기 불변 Layout은 부모로 전파하지 않는다.
  - cache root 빠른 경로를 다시 쓰고, volatile Element만 다시 그린다.
  - volatile 여부 변경(`SetVolatile`·`SetForceVolatile`)은 그 Element만 Paint로 무효화한다(UE `SWidget::Invalidate`가 Volatility를 PaintAndVolatility로 넓히고 fast path는 그 위젯의 `UpdateFastPathVolatility`만 한다 — SWidget.cpp 1317–1359행). 그리기 계획 revision은 올리지 않는다. 대신 자신과 조상의 volatility revision을 올린다. cache root는 계획이 같고 volatility revision만 다르면 다시 기록하지 않고 항목의 `everyFrame`(자기 volatile 또는 부모 본문 항목의 `everyFrame`)과 volatile 목록만 트리 순서로 다시 계산한다. 형제는 다시 그리지 않는다. 다시 비volatile이 된 Element는 Paint 무효화로 한 번 더 기록되어 캐시에 최신 모양이 남는다.
  - 기본 경로(창 전체 cache 꺼짐)의 다시 그린 Element 수를 센다.
  - **RenderTransform 변경(47장 UP4b에서 정함).** UE는 그 위젯에 `Layout | RenderTransform`을 걸고(`SWidget.cpp` 191행) fast path가 원하는 크기와 상관없이 부모에 Layout을 건다(`WidgetProxy.cpp` 164행 — 자식 기하는 부모 ArrangeChildren으로만 다시 얻는다). Rocks는 원하는 크기를 다시 재지 않고 배치만 다시 한다(`InvalidateArrangement` — 조상 사슬이 다시 배치하고 할당이 같은 형제는 건너뛴다). render 변환은 원하는 크기를 바꾸지 않으므로 결과 기하는 같고 처리 횟수만 다르다(의도한 차이 — 시험 `UiFramework_ParityRenderTransformRearrangesWithoutMeasure`).
  - **교차 없는 clip 아래 hit culling(48장 UC1a에서 정함).** UE는 그릴 때 들어온 culling 사각형 밖 자식을 버리고 hit grid에도 넣지 않는다(`SWidget.cpp` 2368–2391행, 교차 없이 자르는 자식 자신만 예외). 그래서 clip 밖으로 잘린 자르는 요소 아래의 교차 없는 손자는 그려지지도 맞지도 않는다. 단 전역 무효화 빠른 경로는 culling하지 않아(2350–2353행) 그 손자가 그려지고 맞는다. Rocks 그리기에는 culling이 없으므로, hit 두 경로는 자르는 요소의 하위 트리(자신 포함)에 교차 없는 요소가 있으면 culling하지 않고 그 손자를 그려진 자리(장벽 ∩ 자기)에서 맞힌다(의도한 차이 — 그리기와 hit를 맞춤, 48.2.4절, 시험 `UiCore_ClipWithoutIntersectingUnderAClippedOutParentHitsWherePainted`).
  - **OffscreenLayer는 늘 clip 장벽(48장 UC1b에서 정함).** UE `SRetainerWidget::OnPaint`는 retained 렌더링이 꺼지면 `SCompoundWidget::OnPaint`로 보통 그려(`SRetainerWidget.cpp` 640·693행) 경계가 없고 교차 없는 자손이 밖으로 나가며, retained일 때는 retainer 자신의 Clipping 값을 쓴다. Rocks OffscreenLayer는 표면 유무와 관계없이 `GetEffectiveClipping()`이 `ClipToBoundsAlways`라 같은 화면을 낸다(의도한 차이 — 표면 있음·없음을 맞춤, 48.2.3절). `GetClipping()`·Widget `clipping`은 설정값 그대로라 Inspector는 설정을 보여 준다. 시험 `UiFramework_OffscreenLayerIsAClipBarrierWithoutASurface`·`UiFramework_OffscreenLayerSurfaceHitStopsAtItsBounds`.
  - **팝업 층은 늘 지연 장식 위(48장 UC2a 리뷰에서 정함).** UE `FSlateWindowElementList::PaintDeferred`는 지연 항목을 넣은 순서 하나로 풀어, 창 안 메뉴(`SMenuAnchor`의 지연)보다 뒤에 넣은 지연(뒤 형제, 지연 안의 지연)이 메뉴를 덮는다. UE 기본 메뉴는 별도 OS 창이라 늘 위다. Rocks는 지연에 내용·팝업 층 두 단계를 두어 팝업 층이 늘 창 내용의 지연 위이고, 팝업 안의 지연은 그 팝업 바로 뒤에 풀린다(48.3절 두 단계). 팝업 층 자체가 지연이므로 호스트 조상의 clip과 OffscreenLayer 표면을 벗어난다(UE 별도 창 메뉴·retainer가 지연을 주 renderer로 넘기는 것과 같은 결과). 화면(`ScreenContainer`)의 Overlay가 호스트이면 분할 화면 영역 clip도 벗어난다 — 팝업 자리는 모니터 작업 영역 기준이라 경계 가까운 메뉴는 옆 화면 위에 걸쳐 그려지고 맞는다. UE 창 안 메뉴(`SMenuAnchor`의 지연 방식)도 같은 결과다. 시험 `UiFramework_PopupLayerPaintsAboveDeferredDecorations`.
  - **전처리기 중복 등록을 거절하지 않음(48장 UC3에서 정함).** UE `InputPreProcessorsHelper::Add`는 같은 `IInputProcessor` 객체가 이미 어느 구간에 있으면 거절한다. Rocks 전처리기는 delegate를 옮겨 받고 등록마다 새 번호를 돌려주므로 같은 등록을 두 번 할 길이 없다. 같은 함수를 두 번 등록하면 서로 다른 두 처리기이고 각자 번호로 뗀다(48.4절). 시험 `UiFramework_InputPreprocessorStagesAndSlots`.
  - **전처리기 위치 상한(48장 UC3 리뷰에서 정함).** UE `FInputPreprocessorRegistrationKey::Priority`는 `int32` 전체를 받아 `AddInternal`이 그만큼 빈 칸을 만든다. Rocks는 `InputPreprocessorPriorityLimit`(1024) 이상을 등록 때 `InvalidArgument`로 거절한다 — 큰 위치가 빈 칸 할당을 터뜨리거나, 처리 중 미룬 등록이 할당에서 사건마다 다시 실패하지 않게. 시험 `UiFramework_InputPreprocessorStagesAndSlots`·`UiFramework_InputPreprocessorAddedWhilePreviewingWaits`.
  - **줄바꿈은 표시 언어의 줄 규칙(49장 UO2에서 정함).** UE `FBreakIterator::CreateLineBreakIterator`는 OS 기본 culture(`GetDefaultCulture` — `Internationalization.h` 117–123행)의 ICU 반복자를 복제하고(`ICUBreakIterator.cpp` 60행), `FTextLayout`이 처음 줄을 나눌 때 한 번 만들어 계속 쓴다(`TextLayout.cpp` 1173–1177행) — 앱 언어를 바꿔도 줄 규칙은 OS 언어다. Rocks는 앱 TextContext의 culture로 줄을 나누고 culture가 바뀌면 다시 나눈다(개선). 단어 경계(UE `CreateWordBreakIterator` — 같은 OS 기본 culture)도 같은 culture로 구한다. 예: ICU 79의 `ko`·`ja`는 작은 가나 앞에서도 나누고(`line_normal`) root는 나누지 않는다(`line`). 시험은 49.3절 UO2a culture 장면.
  - **한글은 단어 단위로 줄을 나눈다(53.8절 6항 c).** UE 줄 반복자는 CVar `Localization.HangulTextWrappingMethod`(기본 1 PerWord, 0 PerSyllable — `ICULineBreakIterator.cpp` 15–39행)가 PerWord면 이어진 한글(U+AC00–U+D7A3)의 끝까지 걸어간 뒤 ICU 경계를 찾는다(`MoveToNextImpl`). 그래서 앞뒤 글자가 모두 한글 음절인 줄 경계만 없어지고, 공백 뒤와 한글·비한글 사이의 경계와 금칙은 ICU 그대로다. Rocks도 같다: CVar `ui.text.hangul_wrapping`(1 단어 — 기본, 0 음절, 다른 값은 1)이 1이면 줄 경계(`TextBoundaryKind::Line`)에서 양쪽이 한글 음절인 자리를 뺀다. 범위는 UE처럼 완성형 음절만이고 자모는 넣지 않는다. 자소·단어·문장 경계는 그대로다. 구현: TextLayout `FindLineBreaks`(backend의 ICU 경계는 그대로 두고 거른다)를 문단 셰이퍼(`ParagraphShapingOptions::hangulWrapping`)와 `FontText`가 쓴다. CVar는 설정 문맥이 묶인 스레드에서만 읽을 수 있으므로 거리장 정책처럼 창 묶음이 그리기 앞에서 공급자(`UiWindowSet::SetHangulWrappingSource`)로 읽어 `FontText::SetHangulWrapping`에 넘기고, 바뀌면 다시 셰이핑한다(UE는 줄을 나눌 때 읽는다 — 바꾼 값은 둘 다 다음 배치부터 보인다). 예: `방앗간에 닿아야 해`는 `방앗간에 `·`닿아야 `·`해`로만 나뉜다. 줄보다 긴 한글 단어는 줄바꿈 정책을 따른다(Word면 넘치고, WordOrCluster면 자소 단위로 나눈다).
  - **식별자의 줄바꿈(Rocks Strata 52.4절 11).** 공백이 없는 이름(`SM_MountainRock`)을 좁은 칸에 보일 때 단어 경계에서도 줄을 나눈다. `TextLabel::EnableIdentifierBreaks`를 부른 레이블만 그렇다. 규칙은 UE `FCamelCaseBreakIterator`와 같다: 소문자 뒤의 대문자 앞, 새 단어를 여는 대문자 앞, 숫자와 글자가 아닌 ASCII 글자의 앞뒤다(`text::IsIdentifierBreak`). 다른 점은 둘이다. 보통 줄 경계를 없애지 않고 더하며(UE는 반복자를 바꿔 끼운다), 밑줄 앞에서도 나눌 수 있지만 들어가는 만큼 채우므로 밑줄은 대개 앞 줄 끝에 남는다. 시험 `TextLayout_IdentifierBreaks*`·`UiFramework_TextLabelIdentifierBreaks`.
  - **IME 후보 경계의 세로 범위(49장 UO2에서 정함).** UE `FTextInputMethodContext::GetTextBounds`(`SlateEditableTextLayout.cpp` 4198–4211행)는 `Position.Y = BeginPosition.Y - BeginLineHeight`, `Size.Y = EndPosition.Y - Position.Y`인데, `GetLocationAt`이 줄 위쪽을 돌려주므로(`TextLayout.cpp` 1632–1664행) 상자가 시작 줄 한 줄 위부터 끝 줄 위까지가 된다. Rocks는 시작 줄 위부터 끝 줄 아래까지(조합 글자를 덮는 범위)를 돌려줘 후보 창이 글자를 가리지 않게 한다. 가로(한 줄은 caret 사이, 여러 줄은 x 0부터 글의 그린 폭 — UE `GetDrawSize().X`)는 UE와 같다. 단 UE는 끝 caret을 `GetLocationAt(End, false)`로 재 soft line 끝에서 끝나는 범위의 끝이 다음 줄 첫머리로 가 한 줄 조합도 여러 줄 상자(글 영역 전체 폭)가 된다. Rocks는 비지 않은 범위의 끝 caret을 끝 앞 글자 쪽(trailing)으로 재 그 줄 안의 상자를 돌려준다(49장 UO2b). 시험은 49.3절 IME 조합 중 줄바꿈 장면(`UiWindowHost_CompositionAcrossSoftWrapUnderlinesEachLine`). 주의: 여러 줄 상자의 가로는 정렬 이동을 더하지 않으므로(UE도 x 0부터 `GetDrawSize().X`다) 오른쪽·가운데 정렬 글에서는 상자가 글보다 왼쪽에 놓여 줄의 오른쪽 부분을 덮지 못한다. 후보 창 위치가 조금 어긋날 뿐 입력은 그대로라 UE와 같게 둔다(36cc5f5ad 리뷰 L3).
  - **정렬 범위와 넘치는 줄 폭(49장 2d0e4f3c7 리뷰에서 정함).** UE `FTextLayout::JustifyLayout`(`TextLayout.cpp` 495–527행)은 `max(그린 폭, view 폭)`을 정렬 범위로 써, 넘치는 줄이 있으면 다른 줄도 그 폭에 맞춰 오른쪽·가운데로 간다. 또 공백을 빼고도 넘치는 줄의 폭을 줄바꿈 폭으로 자른다(759–764행). Rocks는 정렬 범위를 줄바꿈 폭(없으면 레이블 폭)으로 두고 넘치는 줄의 실제 폭을 둔다 — 줄마다 정렬 자리가 다른 줄의 넘침에 흔들리지 않고, 말줄임·넘침 판정이 실제 폭을 본다. 걸친 공백·정렬 폭(soft line은 줄 끝 공백 뺌)은 UE와 같다. 오른쪽에서 왼쪽 문단의 가운데 정렬은 UE가 정렬 폭으로 자리만 옮겨 시각 앞의 걸친 공백만큼 글자가 오른쪽으로 치우치지만(`TextLayout.cpp` 516–521행) Rocks는 보이는 글자를 정확히 가운데에 둔다(시험 `TextLayout_RightToLeftSoftLinePushesHangingWhitespaceOut`). 시험 `TextLayout_AlignmentIgnoresWhitespaceHangingOffSoftLines`.
  - **UAX #9 L1 공백 집합(49장 2d0e4f3c7 리뷰에서 정함).** UAX #9 L1은 줄 끝 공백과 함께 isolate 표시(U+2066–2069)·BN 분류 글자도 문단 수준으로 되돌리지만, Rocks는 걸침 판정과 같은 `text::IsWhitespace`(ICU `u_isWhitespace` — UE `FText::IsWhitespace`) 집합만 되돌린다. 줄 끝에 isolate 표시만 남는 드문 경우 그 글자의 수준이 L1과 다를 수 있다(보이는 폭이 없는 글자다). 시험 `TextLayout_TrailingWhitespaceResetsToTheParagraphLevel`.
  - **거리장을 만들 수 없는 글리프는 비트맵(49장 UO1에서 정함).** UE는 거리장 모드에서 `bSupportsSdf`가 거짓인 글리프를 그리지 않는다(`FontCache.cpp` 1480–1484행, `ElementBatcher.cpp` 3438–3439행). Rocks는 그 글리프를 비트맵으로 그려 글자가 사라지지 않게 한다. 시험은 49.2절 CPU 시험.
  - **거리장 모드 CVar는 enum(49장 UO1b1 리뷰에서 정함).** UE `UI.SlateSDFText.RasterizationMode`는 문자열 변수라 모르는 값이면 Warning을 남기고 Bitmap으로 그린다(`FontFace.cpp` 36–57행). Rocks `ui.font.distance_field_mode`는 `FontRasterMode` enum 변수라 이름(ASCII 대소문자 무시)만 받고, 모르는 이름은 쓰기가 거절되어 앞 값이 그대로다(설정 진단에 남는다). 오타가 조용히 모드를 바꾸지 않게 하려는 것이다. 시험은 `UiWindowHost_FontSettingsReadThePolicy`.
  - **거리장 정책 변경은 다음 그리기부터(49장 UO1b1 리뷰에서 정함).** UE는 모드·해상도 CVar를 FontFace `PostLoad`·`PostEditChangeProperty` 때만 face에 반영하고(`FontFace.cpp` 384–425행), 켜기 CVar가 바뀔 때만 cache flush를 요청한다. 실행 중 모드를 바꿔도 이미 불러온 face는 그대로다. Rocks는 `UiWindowSet`이 창마다 그리기 앞에서 정책을 `FontText`에 넘기고, 바뀌면 모든 창을 다시 셰이핑해 세 값 모두 다음 그리기부터 반영한다. 옛 모드·ppem의 cache 항목은 flush까지 남는다(49.6절). 시험은 `UiWindowHost_FontRasterPolicyFollowsTheSource`.
  - **거리장 spread는 그리는 배율로(49장 UO1b2 리뷰에서 정함).** UE는 거리장 목표 ppem을 layout 변환 배율(`FontScale` = `LayoutTransform.GetScale()`, `ElementBatcher.cpp` 1259·1601행)로 정해, render 변환으로 키운 글자는 spread가 화면 화소와 맞지 않는다(가장자리가 너무 부드럽거나 거칠다). Rocks는 비트맵 글자처럼 그리는 변환의 배율(`GlyphRasterScale`)로 resolve한다. 회전·기울임 변환은 비트맵 글자와 같이 다시 resolve하지 않는다. 시험은 `UiCore_DistanceFieldGlyphRunResolvesAtTheDrawScale`.
  - **처리 중 뗀 전처리기는 그 사건부터 부르지 않음, 재진입 라우팅은 전처리기를 건너뜀(48장 UC3 리뷰에서 정함).** UE는 순회 중 뗀 처리기를 `ProcessorsPendingRemoval`에만 넣고 반복 목록을 그대로 돌아 같은 사건에서 여전히 부른다(`SlateApplication.cpp` 7944–7964행). Rocks는 뗀 표시를 보고 그 사건의 남은 순회에서 건너뛴다 — delegate가 잡은 대상이 곧 사라질 수 있어서다. 또 UE는 `TGuardValue`만 두고 처리기 안에서 다시 들어온 입력의 중첩 순회를 막지 않지만(7940행), Rocks는 알림 중 다시 들어온 라우팅이 전처리기를 부르지 않는다(44장 44.2절). 시험 `UiFramework_InputPreprocessorConsumesBeforeRouting`.
   - **UI 예산 수치 목표(50장 개정 2에서 정함).** UE는 Slate 비용을 `stat slate`(`STAT_SlateTickTime` — `SlateApplication.cpp` 595행, `STAT_SlateDrawWindowTime` 596행)와 GPU `SlateUI`(`SlateRHIRenderer.cpp` 75행)로 보여 주기만 하고 넘어야 할 수치를 정하지 않는다. Rocks는 `UiDemo --budget` 장면마다 게임 lane·렌더 lane CPU p95와 GPU p95 목표를 두고 넘으면 실패로 끝낸다(50.2절 — `Editor`는 CPU 4 ms·렌더 lane 2 ms·GPU 1.5 ms, 1080p 한 창에 60 Hz 프레임의 1/4 이하).
  - 보이기 묶음 평가 순서(20.6절)와 Hidden 하위 트리 갱신을 본다.
- **UV3 입력 라우팅.**
  - 전처리기 구간과 capture를 본다.
  - preview tunnel·bubble 순서를 본다.
  - 보이기 5종과 겹친 layer를 본다.
  - 비활성 경로 자름(20.5절)과 툴팁의 비활성 무시를 본다.
  - 팝업 바깥 클릭과 IME 조합 중 게임 전처리기를 본다.
  - modal 창은 41.3절 모달 창 시험이 본다.
  - UE와 다르게 정한 것(47장 UP2a 덤프에서 확인, 47.6절 차이 테이블):
    - **capture는 잡은 버튼의 뗌에서 풀린다.** UE는 위젯이 `FReply::ReleaseMouseCapture`를 돌려줄 때까지 capture를 쥔다(뗌을 처리해도 풀지 않는다). 풀기를 잊은 위젯이 다음 입력을 모두 가두는 일을 막으려고 Rocks는 잡은 버튼의 뗌에서 푼다(`PointerReply::capture` 계약). 뗌 reply가 capture를 다시 요청하면 쥔 채 둔다(25.8절 스포이드). 그래서 뗌 뒤에도 쥐는 UE 동작이 필요한 요소는 뗌 reply에서 capture를 요청한다.
    - **이미 초점을 가진 요소에 다시 `SetFocus`하면 원인·외곽선을 새 원인으로 바꾼다.** UE `SetUserFocus`는 같은 위젯이면 아무것도 바꾸지 않는다(SlateApplication.cpp 3026–3032행). Rocks 외곽선은 마지막 입력을 따르기로 정했다(9장 UW4f1 — 빈 곳·초점 요소를 누르면 외곽선을 끄고, 키보드로 연 메뉴는 복원에 외곽선을 잇는다).
    - **이동 없이 온 누름에서도 hover를 갱신한다.** UE는 누름에서 hover를 바꾸지 않고 다음 프레임의 합성 이동에서 바꾼다(47.3절). 실제 마우스는 누르기 전에 늘 이동을 보내므로 차이는 전처리기가 이동을 삼킨 경우 같은 때만 드러난다.
    - **capture가 풀린 뒤 captor에 나감을 두 번 보내지 않는다(들어옴·나감이 늘 짝을 이룬다).** UE는 capture 중 커서가 captor를 떠날 때 captor에 나감을 보내고, 풀린 뒤 첫 이동에서 같은 captor에 나감을 또 보낸다(47장 덤프 장면 CaptureReleaseOver). 원인은 UE `FSlateUser::ReleaseCapture`가 지난 hover 경로를 captor 경로로 덮어쓰는 것이다(SlateUser.cpp 299–303행). 같은 원인으로, capture 중 captor 위로 돌아온 뒤 풀리면 UE captor는 들어옴 없이 이동만 받는다(47장 장면 DisableHolder `records.frame`). Rocks는 두 경우 모두 들어옴·나감 짝을 지킨다. Rocks hover 경로에는 들어옴을 받고 아직 나감을 받지 않은 요소만 있다.
    - **초점을 받을 수 없는 요소에 `SetFocus`하면 거절한다(`InvalidArgument`).** UE `SetUserFocus`는 경로를 잎에서 루트로 올라가 처음 만나는 초점 가능한 위젯(없으면 창)에 초점을 준다(SlateApplication.cpp 3017–3037행). Rocks는 그 요소와 `FocusDelegate`로 정한 안쪽 대상만 보고, 없으면 다른 요소에 조용히 주지 않고 실패를 돌려준다(조용한 대체 금지 — 받을 요소는 호출자가 고른다, 47장 장면 FocusNonFocusable).
  - UE에 맞춘 것(47장 UP2a와 그 리뷰):
    - capture 중에는 captor와 그 조상만 들어옴·나감을 받는다(UE `RoutePointerMoveEvent` 5800–5832행 — 맞은 요소와 captor의 가장 깊은 공통 조상까지가 hover 경로다).
    - capture를 잡는 순간 hover 경로에서 captor 조상이 아닌 요소(captor의 자손 등)가 나감을 받는다(UE `ProcessReply` 3497–3535행 — 지난 경로를 잎에서 captor 앞까지 돈다). 풀린 뒤 그 위에서 움직이면 다시 들어옴을 받는다(장면 CaptureChild).
- **UV4 focus·navigation.**
  - tab 순서와 bubble 중 navigation 변환(20.7절)을 본다.
  - `OnNavigation` 경계와 기하 navigation(20.9절)을 본다.
  - 규칙 6종, 사용자 2명, 비활성·접힘 Element 포함 장면을 본다.
- **구현(UW8i) — 남은 항목.** 시험은 `BehaviorParityTests`(UV2 같은 값·보이기·크기 불변·cache root·volatile·기본 경로, UV3 tunnel·bubble·보이기 5종, UV4 Explicit·Custom·사용자 둘·tab 순서)와 단계별 시험(`FrameClockTests`·`HitOrderTests`·`DisabledHitTests`·`VisibilityBindingTests`·`KeyNavigationTests`·`NavigationSearchTests`·`StyleRegistryTests`)이다. 다음은 이 단계에서 시험하지 못했다.
  - 전처리기: 44장 `Application::AddInputPreprocessor`의 처리·미처리는 47장 UP2 UE 실행 기준값으로 시험했다. UE 등록 구간과 "전처리기는 문자 입력을 보지 않음"은 48장 UC3이다(IME 조합 중 게임 전처리기 — UE 화면 없는 실행에서 조합을 만들 수 없어 Rocks 시험만 둔다, 47.7절).
  - modal 창: 41.3절 모달 창이 들어왔다. 소유 창 입력 막기·쌓기는 `UiWindowHost_ModalWindowBlocksOwnerInputAndStacks` 등이 본다.
- **UE 실행 기준값(UD6).** 47장 UP0–UP4에서 UE 5.8.4 덤프 기준값을 받았다(10장 UR9 해소). 다른 항목은 47.6절 테이블이 의도한 차이로 받는다. UT1 판정은 9.1절이다.

### 20.13 단계

순서 의존: a → e1·e2(시계), b → c → f, e1 → e2·f. 나머지(d·g·h1·h2)는 독립이고 테이블 순서로 한다.

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UW8a | `UiHostServices` 묶음(20.2절), `ui::Clock`·`ManualClock`, `BeginFrame`(delta 자름), 프레임 시각을 그리기 안팎에서 읽기, 애니메이션 부품·툴팁·타이머·`ViewportWorld` 이관, 월드 위젯 World 시간, UiDemo 수동 시계 | 시계 전진 시험(툴팁·타이머·throbber 위상, 긴 간격 자름 뒤 타이머 마감), snapshot 7탭 모두 실행마다 byte 동일 |
| UW8b | 그리기 순서 걷기(`HitTestChildren` — 기본 그리기 자식, `OffscreenLayer`는 활성 자식), 대체 `HitTest` 맞춤 | 그리기 순서 = hit 순서(Overlay layer·Carousel 슬라이드), CachePanel·OffscreenLayer 보관 중 hit 동일, UiWorld 월드 위젯 hit, 영역 지도 동치 시험 유지 |
| UW8c | `IsInputPathActive` 활성 인자 분리, 비활성 경로 자름, 툴팁·영역 지도 비활성 무시 | 비활성 버튼 클릭 → 부모, 비활성 위젯 툴팁 표시 |
| UW8d | `BindVisibility`, 보이기 먼저 평가, Hidden 갱신 | 접힌 Element가 묶음으로 다시 보임, Hidden Element 원하는 크기 갱신 |
| UW8e1 | `KeyReply`·`KeyEvent`, 기본 navigation 변환, `OnNavigation`·`NavigationReply`, `NavigationConfig`(키·동작), 메뉴·목록·스크롤·슬라이더 이관, `InputAdapter` 대체 변환 제거 | 조상이 방향키를 받지 않음, 초점 없음 → navigation 없음, 키 대응 교체, 메뉴·목록 키보드 회귀 없음 |
| UW8e2 | 게임패드 가상 키·아날로그 반복, `ScreenInputRouter` 정리, 화면 원하는 초점 대상 | 패드 D-pad·스틱·확인·뒤로 시험, 화면 활성화 초기 초점 |
| UW8f | UE `FindFocusableWidget` 이식, 경계 규칙, scope | UE 규칙 장면(겹친 후보·먼 후보·회전·비활성 조상·팝업 scope) 기준값 |
| UW8g | 단일 자식 slot, `SlotPresenter` 제거, `ElementType`·`ROCKS_UI_ELEMENT`·`ElementCast`, policy(변환 교체는 별도 커밋) | wrapper 0, Element 하향 `static_cast` 0(policy) |
| UW8h1 | `StyleRegistry`·앱 스타일·조회 시점·집합 revision 무효화, `CoreStyle` 지금 값 | 집합 교체 시험(측정·그리기 같은 값), snapshot 회귀 없음 |
| UW8h2 | 세 집합 값(UE 출처) | UE 출처 대조 시험 |
| UW8i | UV2·UV3·UV4 시험 묶음(20.12절) | 8장 장면 구성 중 구현된 항목 전부가 시험으로 있음 |

### 20.14 합성 포인터 이동(47장 UP2b)

커서가 가만히 있어도 UI가 바뀌면(보이기·배치·활성 변경, 스크롤, 요소 추가·제거) 커서 아래 요소가 달라진다. OS는 이동 사건을 보내지 않는다. 그래서 UE는 합성 이동으로 hover를 고친다(47.3.3절). Rocks도 같은 사건을 만든다. 없으면 hover·툴팁이 다음 실제 이동까지 낡은 채 남는다.

- **기억.** `Application`은 사용자마다 마지막 실제 마우스 사건(이동·누름·뗌·휠)의 자리·포인터 번호·범위(`RoutePointerWithin`의 scope, 약한 참조)를 기억한다. 전처리기가 삼킨 사건도 기억한다(UE에서도 OS 커서는 그 자리로 간다).
  - 터치는 기억하지 않는다(UE도 커서 사용자만 합성한다). 닿은 손가락의 hover는 그 손가락의 다음 사건이 고친다(20.18절).
  - 취소(`Cancel` — 입력 끊김)는 그 사용자의 기억을 지운다. 다음 실제 사건까지 합성하지 않는다.
  - 창이 커서를 잃으면 기억을 지운다(`Application::ForgetPointer`). 입력 어댑터가 `MouseLeave`에서 hover를 지우고 기억도 지운다. `PointerCaptureLost`에서는 capture만 풀고 기억은 "다시 구함"으로 남는다(아래 "capture가 풀린 뒤" — capture 동안은 창 밖 이동도 와서 기억이 실제 커서 자리다. 그 자리가 창 밖이면 합성 이동이 아무것도 맞히지 않아 hover만 지운다). Win32는 capture가 없으면 창 밖 이동을 보내지 않고 `MouseLeave`만 보낸다. 기억이 남으면 UI가 바뀔 때 창 밖 커서로 창 가장자리 요소가 들어옴·툴팁을 받는다(UE는 합성 이동이 실제 커서 자리로 창을 찾고, 툴팁도 커서가 Slate 창 바로 위일 때만 띄운다 — SlateUser.cpp 1345행 부근). 월드 위젯은 광선이 빗나가면 `Cancel`을 보내 같은 결과다.
  - 범위 요소가 사라졌으면 그 기억을 지운다.
- **언제 보내나.** hit grid나 범위 루트의 그리기 판이 바뀐 뒤에만 보낸다.
  - `HitGrid::Revision()`은 grid를 다시 걸을 때(`Update`가 plan revision이 바뀌어 다시 만들 때)와 `Reset`마다 1 오른다.
  - 그리기 판은 범위 루트(scope, 없으면 `Application` 루트)의 `SubtreePaintRevision()`이다. 자기 Move 처리기에서 안쪽 hit test로 hover를 정하는 요소(FlameChart의 사건 강조·툴팁)는 휠 확대나 실시간 데이터 추가 뒤 geometry가 그대로라 grid 판이 오르지 않고 그리기만 바뀐다. grid 판만 보면 다음 실제 이동까지 강조가 엉뚱한 자리에 남는다(UE는 깨어 있는 다음 프레임의 합성 이동으로 고친다 — SlateApplication.cpp 1799–1803행).
  - 기억마다 마지막으로 hover를 구한 grid 판과 그리기 판을 둔다. 실제 사건은 기억에 "다시 구함"으로 적고, hover를 구한 직후(들어옴·나감 통지 뒤) 지금 두 판을 적는다. 경로로 보내기 전에 끝난 사건(전처리기가 삼킴, 범위가 비활성, 끌어 놓기 라우팅, 잠근 capture)은 "다시 구함"으로 남는다.
  - 합성 이동은 보낸 뒤의 그리기 판을 적는다. 합성 이동이 부른 Move 처리기의 다시 그리기로는 다시 합성하지 않는다(이동마다 다시 그리는 요소가 프레임마다 합성을 되풀이하지 않게 한다).
  - 호스트는 프레임마다 입력 묶음을 보낸 뒤, 배치 전에 `Application::SynthesizePointerMoves()`를 부른다(UE `SynthesizeCursorMoveIfNeeded`도 입력 처리 뒤·위젯 갱신 전이다 — SlateApplication.cpp 1727–1731행). 판이 다르거나 "다시 구함"인 기억에만 합성 이동을 보내고 판을 맞춘다. 콜백이 기억을 바꿀 수 있어 매번 앞에서부터 남은 항목을 찾고, 처음 항목 수를 상한으로 둔다(콜백이 같은 사용자를 다시 "다시 구함"으로 만들면 다른 사용자는 다음 프레임으로 밀리지만, 그동안 `SecondsUntilNextTimer`가 0이라 곧 처리된다). 그 프레임의 바뀐 grid는 그리기 뒤에 만들어지므로 다음 프레임에 반영된다(UE도 앞 프레임 grid로 합성한다).
  - `UiWindowSet`은 `RouteBatch` 뒤에, 월드 위젯 `WorldWidgetPresenter::Prepare`는 `BeginFrame` 뒤에 부른다.
  - `SecondsUntilNextTimer`는 보낼 합성 이동이 남았으면 0이다(UE도 합성 이동이 있으면 Slate를 깨워 둔다 — 1799–1803행). 바뀐 grid를 그린 뒤 앱이 잠들어 hover가 낡는 일을 막는다.
- **사건.** `PointerEventType::Move`, 기억한 자리·포인터 번호·사용자, `PointerSource::Mouse`다. 누른 버튼 상태는 `Application`의 버튼 추적이 그대로 든다. 실제 이동과 다른 점은 UE와 같다.
  - 전처리기를 부르지 않는다(UE `ProcessMouseMoveEvent` 6399행).
  - 끌기 감지를 하지 않는다(UE 5705행).
  - capture 중이면 hover만 captor 경로로 갱신하고(20.12절) captor에 `OnPointerEvent`를 보내지 않는다(UE 5873–5878행).
  - capture가 없으면 hover 갱신, 툴팁 관찰, `OnPointerEvent(Move)` bubble을 실제 이동과 같이 한다. 툴팁은 같은 소유자 위면 지연을 다시 시작하지 않는다(지금 `ObserveToolTip` 규칙).
  - 끌어 놓기 중인 사용자와 잠근 capture(23.5절)는 건너뛴다. 끌어 놓기는 바뀐 grid로 경로를 다시 구하는 `RefreshStaleDragPaths`(36.10절 DT2)가 이미 맡고, 잠근 capture는 커서가 숨고 hover가 멈춘 상태다.
  - Element는 합성 여부를 모른다(UE `FPointerEvent`에도 표시가 없다). 합성은 `Application` 안쪽 경로 인자다.
- **capture가 풀린 뒤.** capture 중 hover는 captor 경로로 줄였으므로(20.12절), 마우스 capture가 풀리면 그 사용자의 기억을 "다시 구함"으로 표시한다. 다음 프레임 합성 이동이 커서 아래 경로를 다시 구한다(UE도 다음 합성 이동에서 고친다 — 47장 장면 FrameDuringCapture). 창이 포인터를 잃어(`PointerCaptureLost`) 풀린 capture도 같다 — 기억을 지우면 커서가 창 안에 남았을 때 hover가 다음 실제 이동까지 captor 경로로 줄어든 채 남는다(UP2c 리뷰 L5).
- **UE와 다르게 정한 것.**
  - UE는 입력이 있었던 뒤 두 프레임과 Slate가 깨어 있는 프레임마다 합성 이동을 보낸다(`QueueSyntheticCursorMove` — 판을 보지 않는다). 그래서 UI가 바뀌지 않아도 커서 아래 위젯이 `OnMouseMove`를 한 번 더 받는다. Rocks는 grid나 그리기 판이 바뀐 때만 보낸다. 그리기 판까지 보므로 그리기만 바뀐 요소의 hover도 고친다. 아무것도 바뀌지 않은 프레임에서 빠지는 것은 중복 `OnPointerEvent(Move)`뿐이다(47장 장면 FrameUnchanged).
  - 이동 없이 온 누름의 hover 갱신(20.12절)은 그대로 둔다. UE는 그 hover를 다음 프레임 합성 이동으로 고치는데, Rocks는 누름에서 바로 고쳐 한 프레임 앞선다. 누름 처리기가 낡은 hover를 보는 일이 없어 남긴다.

### 20.15 메뉴 바깥 누름(47장 UP2c)

열린 메뉴 밖을 누르면 메뉴가 닫히고, **그 누름은 아래 요소에 평소대로 간다**. 다른 노드 위 오른쪽 클릭은 한 번에 그 노드의 문맥 메뉴를 열고, 열린 콤보 밖의 버튼은 한 번에 눌린다. 지금까지 Rocks 메뉴 층은 창 전체를 덮고 바깥 누름을 삼켜(닫기만 함) 한 번 더 눌러야 했다(NodeGraph 11.4.7절 주의).

- **UE 규칙(5.8).**
  - 같은 창 메뉴(`EPopupMethod::UseCurrentWindow` — `SMenuAnchor`가 `PushHostedMenu`로 연다, SMenuAnchor.cpp 476–508행)는 메뉴 영역만 창 위에 그린다. 메뉴 밖은 아래 위젯이 그대로 hit되어 hover·누름을 받는다.
  - 바깥 누름은 아래 위젯 경로로 간다(`RoutePointerDownEvent`). 그 뒤 누름 처리기가 초점을 바꾸지 않았으면 누른 경로의 가장 안쪽 초점 가능 위젯(없으면 창)이 초점을 받는다(SlateApplication.cpp 5485–5505행).
  - 메뉴 내용 감싸개(`SMenuContentWrapper::OnFocusChanging`, MenuStack.cpp 165–171행)가 초점이 메뉴를 떠난 것을 알리고, `FMenuStack::OnMenuContentLostFocus`(752–790행)가 새 초점이 모든 메뉴 밖이면 메뉴 stack 전부를 닫는다(`DismissAll`). 새 초점이 어떤 메뉴 안이면 그 메뉴 아래의 하위 메뉴만 닫는다.
  - 콤보 버튼은 누를 때 연다(`SComboButton` `ClickMethod(MouseDown)`, 54행). 열린 동안 콤보를 누르면 `ShouldOpenDueToClick`(SMenuAnchor.cpp 660–663행)이 거짓이라 닫고 다시 열지 않는다.
  - 메뉴 항목은 뗄 때 실행한다. 고른 뒤 닫히는 메뉴(기본)의 항목 버튼은 `EButtonClickMethod::MouseUp`, 닫히지 않는 메뉴는 `DownAndUp`이다(`SMenuEntryBlock.cpp` 485–495·788–796행). `MouseDown` 버튼(여는 버튼)은 capture하지 않고(`SButton.cpp` 361–367행 — 그 밖의 방식만 capture, 374–375행) 커서가 떠나면 눌림을 푼다(`OnMouseLeave` 551–556행). 그래서 메뉴 막대·콤보에서 누른 채 끌어 항목 위에서 떼면 뗌이 그 항목에 가고, `MouseUp` 항목은 누름 없이도 hover 중이면 실행한다(403–445행). 같은 메뉴 안에서 항목 A를 누르고 B에서 떼면 A가 capture를 쥐어 뗌이 A로 가고, A 위가 아니라 실행하지 않는다.
- **Rocks 규칙.**
  - 메뉴 층(`MenuPopupLayer`)은 창을 덮지만 자신은 hit되지 않는다(`SelfHitTestInvisible`). 메뉴 내용만 hit되고, 메뉴 밖은 아래 요소가 hover·누름을 받는다.
  - 바깥 누름 닫기는 anchor 설정 `MenuAnchor::SetCloseOnOutsidePress(bool)`다(기본 켬, 옛 `SetCatchOutsidePresses`). 켠 anchor는 메뉴가 열린 동안 `Application` 누름 관찰자를 붙이고, 닫히면 뗀다. 메뉴 막대 버튼·초점을 받지 않는 팝업(편집 상자 오류 마커, 제안 목록)은 끈다 — 메뉴 막대 메뉴는 막대 관찰자가 닫는다. 하위 메뉴 행은 켠다 — 부모 메뉴 안의 다른 곳(하위 메뉴 행과 하위 메뉴 밖)을 누르면 하위 메뉴만 닫힌다(UE `OnMenuContentLostFocus`가 새 초점이 든 메뉴 아래 하위 메뉴만 닫는 것과 같다).
  - **누름 관찰자(`Application::AddPressObserver`)는 누름을 경로로 보낸 뒤 부른다.** capture가 없는 실제 누름(`Down`)마다, 경로 라우팅과 누름 초점(20.12절)을 마친 뒤 부른다. 소비하지 않는다(누름은 이미 갔다). 인자는 **누름 경로**다 — 라우팅 **전에** 잡은 맞은 요소와 그 부모들(창 루트까지)이고, 팝업 층(메뉴·툴팁 — `Overlay`가 품은 팝업)에 닿으면 그 층을 연 요소로 건너가 이어 간다. 라우팅 중 처리기가 메뉴를 닫거나 요소를 떼어도 경로는 바뀌지 않는다(항목을 누르는 순간 메뉴가 닫혀 층이 해제되면 그 뒤 부모 사슬로는 판정할 수 없다 — 리뷰 M1). 맞은 요소가 없으면 빈 경로로 부른다. 경로를 만들지 못하면(메모리) 오류를 남기고 이번 누름은 알리지 않는다(바깥 닫기가 빠질 뿐 잘못 닫지 않는다). 라우팅 중에 붙인 관찰자는 이번 누름을 받지 않는다 — 그 누름이 연 메뉴(다른 노드 위 오른쪽 클릭의 문맥 메뉴)를 바로 닫지 않게 한다. 같은 anchor가 닫고 다시 열면(`OpenAt`) 새 관찰자라 이번 누름을 받지 않는다. 알림 중에 붙인 관찰자(관찰자 안 닫기가 초점을 되돌려 연 팝업)도 거절하지 않고 알림이 끝난 뒤 붙는다 — 이번 누름은 받지 않는다.
  - **메뉴 stack 안 판정.** 누름 경로에 anchor 자신이나 그 메뉴 층이 있으면 안이다. 경로가 팝업 층에서 그 층을 연 요소로 건너가므로 하위 메뉴·메뉴 안 콤보가 연 메뉴 안 누름도 부모 메뉴 안이다(UE `FindMenuInWidgetPath`). 그 밖은 밖이다.
  - **anchor 누름.** anchor를 누른 것은 안으로 보고 anchor 활성이 열고 닫는다. **여는 버튼**(`ComboButton`·`ToolBarComboButton`·`ActionButton` 콤보·`ColorPaletteCombo`·`MenuBarButton`)의 마우스 활성은 누를 때다(`ButtonClickMethod::Down` — UE `SComboButton` `ClickMethod(MouseDown)`). `Down` 활성은 capture하지 않고 커서가 버튼을 떠나면 눌림을 푼다(UE와 같다 — UP2c 리뷰 M1). 터치 누름은 활성 방식과 상관없이 capture한다(까닭은 20.18절). 터치로 누른 채 끌어 메뉴 항목에서 떼는 조작은 메뉴 막대만 받는다(`MenuBar::ReleaseOverMenu`). 그 밖의 여는 버튼은 터치 활성이 뗄 때라 그 조작이 없다. 열린 동안 누르면 닫고 다시 열지 않는다(UE `ShouldOpenDueToClick`과 같은 결과). 터치는 뗄 때 활성이다(끌어 스크롤과 겹치지 않게) — 누름은 안이라 닫지 않고, 뗄 때 닫는다. `MenuAnchor` 기본과 그 밖의 하위 클래스(`ActionButton` 누름 모드·`ColorPickerButton`·`ChordEditBox`)는 `Button` 기본(누르고 뗌)이다 — 누른 채 벗어나 취소할 수 있다.
  - **메뉴 항목.** `MenuRow`의 마우스 활성은 뗄 때다(`ButtonClickMethod::Up` — UE 고른 뒤 닫히는 메뉴 항목의 `MouseUp`). 누름에서 실행해 메뉴를 닫으면 이어지는 뗌이 메뉴가 있던 자리 아래 요소로 가서(짝 없는 뗌 — `Up` 활성 버튼은 눌림) 뚫고 클릭이 된다. 여는 버튼에서 누른 채 끌어 항목 위에서 떼면 그 항목이 실행된다. 누름 없는 뗌은 마우스면 뗀 사용자의 hover 중일 때만(UE `IsHovered` — `Application::IsHovered(element, user)`, UP3b 리뷰 L4), 터치면 기하 안일 때 실행한다(UP2c 리뷰 L1 — 커서 아래에 열린 메뉴의 뗌이 이동 없이 항목을 실행하지 않는다). 같은 메뉴 안에서 다른 항목을 누르고 끌어 떼면 누른 항목이 capture해 아무것도 실행하지 않는다(UE와 같다). 터치는 뗄 때다(누르고 뗌).
  - 메뉴 막대(`MenuBar`)·서랍 막대(`DrawerBar`) 관찰자도 같은 순서다. 바깥 누름은 닫기만 하고 누름은 아래 요소에 간다. 막대 위 누름은 막대 버튼이 처리한다(지금과 같음). 메뉴 막대는 누름 경로에 막대나 열린 메뉴 안 요소가 있으면 안이다. 서랍은 누름 경로에 서랍이나 막대가 있으면 안이다(서랍 안에서 연 문맥 메뉴의 누름 — 항목이 그 누름에서 메뉴를 닫아도 안이다). 전에는 "열린 메뉴가 있으면 메뉴 몫"으로 건너뛰었는데, 누름 뒤 순서에서는 서랍 밖 누름이 메뉴만 닫고 서랍을 남기므로 바꾼다(UE는 초점이 서랍과 메뉴 밖으로 가 둘 다 닫힌다).
  - **초점.** 누른 요소가 누름 초점(20.12절)으로 초점을 받은 뒤 메뉴가 닫히므로, 닫힘의 초점 되돌림(초점이 메뉴·막대 안이거나 트리에서 떨어졌을 때만 — UW7c R1)은 일어나지 않는다. 초점을 받지 않는 곳을 누르면 Rocks는 초점을 그대로 두므로(UE는 창이 받는다 — 47.6절 `WindowFocusReason`) 메뉴 안에 남은 초점을 되돌림이 메뉴를 열기 전 초점으로 돌린다.
- **UE와 다르게 정한 것.**
  - 닫는 기준이 초점이 아니라 누른 자리다. UE는 초점을 메뉴에 넣지 않고 연 메뉴(`SetIsOpen(true, false)`)를 바깥 누름으로 닫지 않고, 누름 처리기가 초점을 어떤 메뉴 안으로 옮기면 닫지 않는다. Rocks는 `SetCloseOnOutsidePress`를 켠 anchor면 초점과 관계없이 닫는다. Rocks 콤보는 마우스로 열 때 초점을 메뉴에 넣지 않으므로(`SetFocusMenuOnOpen` 기본 끔 — UE 콤보는 넣는다) 초점 기준이면 콤보가 바깥 누름으로 닫히지 않는다. 초점을 넣지 않는 팝업은 anchor 설정으로 끈다(47장 장면 MenuOpenUnfocused).
- **초점 밖 Esc(2026-12-19 Strata STD239 — 레벨 viewport 툴바의 Lit 콤보를 마우스로 연 뒤 Esc를 눌러도 메뉴가 남음).**
  - UE: 메뉴를 열면 초점이 메뉴 내용으로 간다(`SMenuAnchor::SetIsOpen(true, bFocusMenu = true)` 기본 — `FSlateApplication::PushMenu`의 bFocusImmediately). 그래서 Esc는 메뉴가 받아 닫는다.
  - Rocks: 마우스로 연 콤보·툴바 콤보는 초점을 메뉴에 넣지 않는다(위 "UE와 다르게 정한 것"). 초점이 viewport·입력란 등 메뉴 밖에 남으면 Esc가 메뉴 층(`MenuPopupLayer::OnPreviewKeyChord`)에도 anchor(`MenuAnchor::OnKeyEvent`)에도 가지 않았다.
  - 규칙: 바깥 누름 닫기를 켠 anchor(`SetCloseOnOutsidePress(true)` — 기본)는 열린 동안 누름 관찰자와 함께 입력 전처리기(44.2절, `Overlay` 구간)를 붙인다. Esc 누름(KeyDown)이 오면 그 사용자의 초점에서 위로 — 팝업 층에서는 그 층을 연 요소로 건너가며(누름 경로와 같다) — anchor나 그 메뉴 층을 지나는지 본다. 지나면(초점이 이 메뉴 stack 안 — 하위 메뉴 포함) 아무것도 하지 않고 평소 길이 처리한다(한 단계씩 닫힘). 지나지 않으면 메뉴를 닫고 Esc를 소비한다(초점 밖 요소에 Esc가 가지 않는다 — UE에서 초점이 메뉴에 있어 밖으로 가지 않는 것과 같다). 메뉴가 닫히면 전처리기를 뗀다.
  - 바깥 누름 닫기를 끈 팝업(편집 상자 오류 표지·제안 목록·메뉴 막대 버튼)은 대상이 아니다 — 메뉴 막대는 막대가, 입력란 팝업은 입력란이 Esc를 처리한다.
  - 시험 `UiFramework_MenuClosesOnEscapeWithFocusOutside` — 초점을 다른 버튼에 둔 채 연 메뉴가 Esc로 닫히고 그 Esc는 초점 요소에 가지 않음, 초점이 메뉴 안이면 평소 길(메뉴 층)이 닫음, 닫힌 뒤 Esc는 초점 요소에 감.
- **창이 초점을 잃을 때(2026-12-18 사용자 보고 — Strata 주 메뉴를 연 채 다른 창의 제목 막대나 안쪽 컨트롤을 눌러도 메뉴가 남음).**
  - UE: 메뉴가 아닌 창이 활성화되면 메뉴 stack 전부를 닫는다(`FMenuStack::OnWindowActivated` — `MenuStack.cpp` 846–880행 `DismissAll`). 다른 앱으로 바뀌어도 닫고 툴팁도 닫는다(`SlateApplication.cpp` 7262–7285행).
  - Rocks: 메뉴·콤보·툴팁은 그 창 안 팝업 층이라, 메뉴로 초점이 옮겨 가서 창이 초점을 잃는 일은 없다. 그래서 `InputAdapter`가 `FocusLost`(Win32 `WM_KILLFOCUS` — 다른 창이나 다른 앱이 초점을 가져감)를 받으면 `Application::DismissPopups`로 모두 닫은 뒤 입력을 초기화한다. 창 테두리 누름(`NonClientPressed`)은 지금처럼 닫는다. 시험 `UiFramework_MenuClosesWhenWindowLosesFocus`.

### 20.16 열린 메뉴를 연 버튼의 툴팁(Strata STD237)

2026-12-19 Strata 화면 확인에서 찾았다 — 레벨 viewport 툴바의 "Lit" 콤보를 눌러 메뉴를 연 뒤 커서를 조금 움직이면 "View mode options" 툴팁이 열린 메뉴의 머리 위에 겹쳐 그려진다(Settings·Add 콤보도 같다). 누름은 툴팁을 닫지만(`ObserveToolTip` — 이동이 아닌 사건) 다음 이동에서 같은 콤보가 다시 소유자가 되어 지연 뒤 툴팁을 연다.

- **UE 규칙(5.8).** `SComboButton`은 툴팁 글자를 `GetFilteredToolTipText`로 주고, 메뉴가 열려 있으면 빈 글자를 돌려준다(SComboButton.cpp 128–136행). `FSlateUser::UpdateTooltip`은 빈 툴팁을 고르지 않고 부모 위젯으로 계속 찾는다(SlateUser.cpp 1378–1390행). 그래서 열린 콤보 위에는 그 콤보의 툴팁이 뜨지 않는다. 콤보는 툴팁 force field도 켜서(열린 메뉴 사각형까지 넓힘, 109–120행) 경로 안 다른 툴팁을 메뉴 밖으로 민다.
- **Rocks 규칙.** 메뉴가 열린 `MenuAnchor`(콤보·툴바 콤보·메뉴 막대 버튼·`ActionButton` 콤보 등 모든 여는 버튼 — 모두 `MenuAnchor` 파생)는 툴팁 소유자가 되지 않는다. 툴팁 소유자 찾기는 그 anchor를 건너뛰고 부모로 계속 간다(UE 빈 툴팁과 같다).
  - 포인터 hover 소유자 찾기(`ObserveToolTip`), 키보드 초점 툴팁 소유자 찾기(`FindToolTipOwner`)가 같은 판정(`IsToolTipSuppressed` — 파일 안 함수)을 쓴다.
  - 열려 있는 툴팁·지연 중인 툴팁의 소유자가 그 뒤 메뉴를 열면(키보드로 연 경우 포함) 다음 `AdvanceToolTips`에서 닫는다(소유자가 툴팁을 잃은 것과 같다). 자리에 연 툴팁(`ShowToolTipAt`)은 소유자 확인을 하지 않으므로 대상이 아니다.
  - 메뉴가 닫히면 다음 이동부터 다시 소유자가 된다(지연은 처음부터).
- **UE와 다르게 정한 것.** force field(다른 위젯 툴팁을 열린 메뉴 밖으로 밀기)는 두지 않는다. 보고된 겹침은 모두 메뉴를 연 버튼 자신의 툴팁이었다. 다른 요소의 툴팁이 열린 메뉴와 겹치는 것이 화면에서 보이면 그때 force field를 더한다.
- **개정(2026-12-31).** 다른 요소의 툴팁이 열린 메뉴를 가리는 것이 Assistant 창에서 보였다. 메뉴를 연 버튼 안의 이름 레이블(말줄임 툴팁)과 버튼이 놓인 줄(전체 제목 툴팁)이다. 이제 열린 `MenuAnchor`를 지나는 경로에는 그 안팎의 요소 모두 툴팁이 없다: 소유자 찾기는 잎에서 뿌리까지 보고, 열린 anchor를 만나면 소유자가 없다. 이미 열린 툴팁도 소유자가 열린 anchor 안에 있으면 닫는다. UE는 부모의 툴팁을 메뉴 옆으로 밀어 보인다. 자기 메뉴를 고르는 중에 부모의 설명은 필요하지 않으므로 이쪽이 단순하다. 메뉴 안의 항목은 anchor의 자식이 아니라 팝업 층에 있어 툴팁이 그대로 뜬다.
- **시험.** `UiFramework_ToolTipSkipsOpenMenuAnchor` — 툴팁 있는 anchor를 열고 그 위로 이동하면 지연이 지나도 툴팁이 없고, 부모의 툴팁도 없다; 툴팁이 열린 뒤 anchor를 (키보드로) 열면 다음 진행에서 닫힌다; 닫은 뒤 이동하면 지연 뒤 다시 뜬다.

### 20.17 커서를 따라가는 툴팁(MaterialEditor ME6d4)

- **UE 규칙(5.8).** 상호작용하지 않는 툴팁은 프레임마다 자리를 다시 잡아 커서를 따라다닌다. 상호작용하는 툴팁은 처음 자리에 남는다(`FSlateUser::UpdateTooltip` SlateUser.cpp 1491–1502행).
- **Rocks 규칙.** 지금까지는 연 자리에 남았다. 노드 그림의 값 툴팁처럼 커서 아래를 보면서 읽는 툴팁은 커서를 가린다. 같은 소유자 위에서 포인터가 움직이면 열린 툴팁의 자리를 그 점으로 옮긴다.
  - 상호작용하는 툴팁, 키보드 초점으로 연 툴팁, 자리에 연 툴팁(`ShowToolTipAt`)은 옮기지 않는다.
  - 배치만 다시 한다. 내용을 다시 만들지 않고 서서히 나타나기도 이어진다.
- **시험.** `UiFramework_ToolTipFollowsCursor` — 같은 소유자 위의 이동은 툴팁을 같은 만큼 옮기고 요소를 다시 만들지 않는다. 상호작용하는 툴팁은 제자리다.

### 20.18 터치의 들어옴·나감(TouchInput 5.4절 요청)

손가락이 닿은 동안 그 아래 요소가 hover 상태가 된다. 지금까지 Rocks는 마우스만 들어옴·나감을 보내서, 터치로 누른 버튼의 hover 모양·`OnHovered`·목록 행 강조가 UE와 달랐다.

- **UE 규칙(5.8).**
  - 누름: 처리기(`OnTouchStarted`·`OnMouseButtonDown`)를 **먼저** 부르고, 그 뒤 누른 경로에 들어옴을 보낸다(`RoutePointerDownEvent`, SlateApplication.cpp 5466–5481행). 미리 보기 누름이 소비하면 보내지 않는다.
  - 이동: 마우스와 같은 길이다. 포인터 번호마다 직전 경로를 두고 나감·들어옴을 보낸다(5739행). capture 중에는 captor 경로 안만 보낸다.
  - 뗌: 처리기를 부른 뒤 나감을 보낸다. capture가 있으면 captor에(5584–5592행), 없으면 손가락 아래 경로에(`FSlateUser::NotifyPointerReleased`, SlateUser.cpp 1259–1267행) 보낸다.
- **Rocks 규칙.**
  - hover 경로를 (종류·사용자·포인터 번호)마다 둔다. 마우스는 사용자마다 하나다(포인터 번호를 보지 않는다 — 지금과 같다).
  - **요소가 받는 통지는 사용자마다 한 쌍이다.** 그 사용자의 첫 포인터가 들어올 때 들어옴, 마지막 포인터가 나갈 때 나감을 받는다. 두 손가락이 한 버튼 위에 있다가 하나를 떼어도 버튼은 hover로 남는다.
  - **누름은 처리기 → 들어옴 순서다.** 메뉴 막대처럼 들어옴에서 메뉴를 바꾸는 버튼이 있어 순서가 뒤집히면 들어옴이 연 메뉴를 같은 누름이 닫는다. 미리 보기 누름이 소비했거나 그 사용자가 끌어 놓기 중이면 보내지 않는다. 처리기가 트리를 바꿨으면 누른 경로에서 아직 살아 있는 가장 안쪽 요소부터 보낸다. 조상이 누름을 capture했어도 경로 전부에 보낸다(UE와 같다).
  - **이동은 마우스와 같은 길이다.** capture 중이면 맞은 요소와 captor의 공통 조상까지다. 다만 터치 팬을 기다리는 capture(`allowTouchPan` — `ListView`·`ScrollView`가 자손 대신 잡는다)는 UE에 없으므로, 팬이 시작될 때까지 captor 안에서는 맞은 요소까지 보낸다. 그래서 목록 행이 닿은 동안 강조된다. 팬이 capture를 가져가면 눌렸던 요소가 그 자리에서 나감을 받는다.
  - **뗌·취소는 처리기 → 나감 순서다.** 그 포인터의 경로 전부가 나감을 받는다. 전처리기가 삼킨 뗌, 처리 중 오류로 끝난 뗌도 같다(손가락이 사라지면 hover도 없다). `CancelPointers(Touch)`·`CancelAllPointers`도 모든 터치 hover를 지운다.
  - **통지 기록.** 경로 항목마다 들어옴을 보냈는지 적는다. 받은 요소에만 나감을 보내고, 같은 사용자의 다른 포인터가 아직 위에 있으면 기록을 그 포인터에 넘긴다. 통지 콜백이 hover를 다시 바꿔도 들어옴과 나감의 짝이 맞는다. 나감은 끝까지 보내고, 들어옴은 요소가 아직 경로에 있을 때만 보낸다.
  - 끌어 놓기를 시작한 손가락의 경로는 나감을 받는다(마우스와 같다). 놓은 뒤 hover는 다시 구하지 않는다(손가락이 떨어졌다).
  - 터치는 툴팁·커서 모양·합성 이동과 관계없다(지금과 같다).
- **조회.** `Application::IsHovered`·`IsHoveredByAnyUser`는 모든 포인터를 본다. `ClearHover(user)`는 그 사용자의 모든 포인터를 지우고(플레이어 제거), 새 `ClearHover(source, user, pointerId)`는 포인터 하나만 지운다. 입력 어댑터의 `MouseLeave`는 마우스만 지운다 — 커서가 창을 떠나도 닿아 있는 손가락은 그대로다.
- **월드 위젯.** 포인터가 다른 위젯으로 옮겨 가면 앞 위젯에서 그 포인터의 hover를 지운다. 터치도 같다 — 이어지는 뗌은 새 위젯에 가므로 지우지 않으면 앞 위젯에 남는다. 가리키지 않는 채 잡고 있던 위젯이 누름을 놓으면 그때 지운다(뗌이 가지 않는다).
- **버튼.**
  - 터치 누름은 활성 방식과 상관없이 capture한다(지금과 같다 — 20.15절의 후속은 하지 않기로 했다). UE는 `Down`·`Precise` 활성에서 capture하지 않는다(`SButton.cpp` 361–367행). Rocks의 터치 팬(`OnTouchPan`)은 capture한 요소의 경로에서 시작하므로, capture를 없애면 그 버튼 위에서 시작한 스크롤이 되지 않는다(UE는 `SScrollBox`가 올라온 이동을 받는다). 메뉴 막대도 잡은 손가락으로 끌어 떼기를 처리한다. 뗌이 늘 버튼에 오므로 떠날 때 눌림을 풀 필요가 없다.
- **UE와 다르게 정한 것.**
  - 요소마다 사용자당 한 쌍만 알린다. UE는 손가락마다 보내서, 두 손가락 가운데 하나를 떼면 다른 손가락이 아직 있어도 hover가 꺼진다.
  - capture 중에 뗀 손가락은 경로 전부가 나감을 받는다. UE는 captor에만 보내 captor의 조상과 자손이 hover로 남을 수 있다.
  - 버튼의 터치 capture(위 항목).
- **이름 바꾸기 글자(`InlineEditableText`).**
  - 터치 누름도 마우스 왼쪽 누름과 같다. UE는 처리하지 않은 터치를 마우스 처리기로 보내고 그 사건의 단추가 왼쪽이다. 이미 선택된 항목의 글자를 두드리면 지연 뒤 편집을 시작한다.
  - 지연 중 끌기 판정을 바꾼다. 지금은 글자가 받은 이동만 보는데, 행이 누름을 capture하면(끌 수 있는 목록, 터치) 이동이 행으로만 가서 끄는 중이나 손가락으로 목록을 넘기는 중에 편집이 시작될 수 있다. 예약이 있는 동안만 입력 전처리기(44.2절, `Overlay` 구간)로 그 포인터를 본다. 단추를 누른 채 5 px(`PointerDragThreshold`)를 넘게 움직이면 예약을 버리고, 떼면 전처리기를 뗀다(그 뒤 지나가는 이동은 예약을 그대로 둔다). 취소(`Cancel`)는 예약을 버린다. 사건을 소비하지는 않는다. 터치의 끌어 놓기 문턱(10 px)을 쓰지 않는 까닭은 터치 팬이 5 px에서 시작하기 때문이다. 팬은 요소 좌표로 재므로 화면과 요소 좌표 가운데 큰 쪽으로 잰다.
- **시험.**
  - `UiFramework_TouchHover…` — 누름 처리기 다음 들어옴, 뗌 처리기 다음 나감과 순서; 이동으로 요소가 바뀔 때 나감·들어옴; capture 중 captor 밖 요소는 통지 없음; 목록이 누름을 잡아도 행이 들어옴을 받고 팬에서 나감; 팬이 capture를 가져가면 버튼이 나감; 두 손가락과 마우스가 겹칠 때 한 쌍만; 누름 처리기가 맞은 요소를 뗌; 미리 보기가 소비한 누름; 전처리기가 삼킨 뗌; 취소와 `CancelPointers`; 다른 사용자의 손가락; 나감 통지가 다른 포인터를 끊어도 짝이 맞음; 끌어 놓기를 시작한 손가락의 나감; 커서 떠남이 터치 hover를 지우지 않음.
  - `ToolElements_MenuDragReleaseExecutesItem` — 메뉴 막대를 손가락으로 누른 채 끌어 항목에서 떼면 실행한다.
  - `UiWorld_…` — 손가락이 한 위젯에서 다른 위젯으로 가면 앞 위젯의 hover가 없다. 잡고 있던 위젯이 가려진 뒤 누름을 놓아도 남지 않는다.
  - `ToolElements_InlineEditableText…` — 터치로 두드리면 예약, 문턱 안 움직임은 유지, 넘으면 취소; 이동을 capture한 행 안에서도 끌면 취소(마우스·터치).

### 20.19 쌓기가 자식을 놓을 폭에서 높이를 잰다(2027-01-01)

`StackPanel::MeasureForWidth`는 자식마다 그 폭에서 잰 높이를 더한다. 그런데 `Arrange`는 앞 측정의 원하는 크기(`SlotDesiredSize`)로 칸을 나눴다. 줄을 바꾸는 글이나 칩 줄처럼 폭을 알아야 높이가 정해지는 자식은 두 값이 다르다. 그래서 처음 놓이는 프레임과 폭이 바뀐 프레임에 칸이 너무 높거나 낮고, 뒤의 자식이 밀리거나 잘렸다. 다음 프레임에는 맞는다(UE `SBoxPanel`도 원하는 크기만 써서 같다).

1. **재는 함수의 계약.** `Element::MeasureForWidth(폭)`의 x는 그 폭 안에서 내용이 원하는 폭이고, y는 그 x로 놓을 때의 높이다. 재기만 하고 지금 배치를 바꾸지 않는다. 전에는 `TextLabel::MeasureForWidth`가 줄을 실제로 다시 나누고 측정을 요청했다. 잰 폭과 놓는 폭이 다르면 한 배치에서 줄이 두 번 바뀌고 요청이 끝나지 않았다. 지금은 크기만 계산한다. 줄까지 필요한 편집 칸은 `ArrangeForWidth`를 부른다. `Splitter::MeasureForWidth`도 잰 뒤 손잡이 자리를 지금 배치의 것으로 되돌린다.
2. **늘려 놓기와 정렬해 놓기.** 부모가 폭을 모두 주면 `MeasureFillingWidth`로, 정렬해 놓으면 `MeasureForWidth`로 잰다. 둘이 다른 요소는 스스로 정한 폭이 있는 `SizeBox`뿐이다. 늘려 놓으면 내용도 그 폭을 받으므로 정한 폭이 아니라 받은 폭에서 잰다. 부모는 `MeasureInSlot(폭, 모두 주는지)`을 부르고, 자식 slot의 가로 정렬도 함께 본다.
3. **세로 쌓기.** 내용의 높이를 쓰는 칸은 이렇게 잰 크기로 칸을 나누고 정렬한다. 늘리지 않는 칸의 폭도 잰 x다. 앞 배치의 원하는 폭을 쓰지 않으므로 좁은 폭에 놓였던 글이 폭이 넓어지면 다시 넓어진다(UE는 좁은 폭에 머문다 — 의도한 차이).
4. **재지 않는 칸.** 남는 공간만 받는 칸(`Fill`이고 줄이기를 허용하며 주축 정렬도 `Fill`)은 내용의 높이를 쓰지 않는다. 큰 스크롤 내용을 배치마다 재지 않는다.
5. **가로 쌓기.** 늘어나는 칸(`Fill`·`FillContent`)을 세로로 `Start`·`Center`·`End`에 놓을 때는 나눠 받은 폭에서 잰 높이를 쓴다. 늘어나지 않는 칸은 원하는 폭을 그대로 받으므로 원하는 크기와 같다.
6. **다른 부모.** `Frame`과 `SlotPlacement::ArrangeChild`(`Overlay`·`Grid`·`UniformGrid`·`WrapStack`의 칸)는 늘리지 않는 축이 있을 때 칸의 폭에서 잰 크기로 놓는다. `RolloutBox`, `ExpandableArea`, `Switcher`도 `MeasureForWidth`를 재정의한다. `RolloutBox`는 잰 높이에 배율을 곱하고, 자식은 배율을 곱하지 않은 높이로 놓는다. `ExpandableArea`는 머리와 본문을 따로 재서 더하고 최대 높이를 적용한다. `Switcher`는 선택한 페이지만 잰다.
   `ScrollView`, `ListView`의 재는 행, `Splitter`의 칸은 자식에게 폭을 모두 주므로 `MeasureToPlace(폭, true)`로 잰다. 정한 폭으로 재면 좁은 `SizeBox`의 글이 실제보다 높게 재어져 헛 스크롤 막대와 빈 자리가 생긴다.
7. **다시 재지 않기.** `Element::MeasureToPlace`가 최근에 잰 두 폭의 값을 기억하고(넘치는 `ScrollView`는 막대 칸이 없는 폭과 있는 폭을 함께 잰다), `MeasureInSlot`도 이것을 쓴다. 그 하위 트리에 측정이나 배치 요청이 생기면 지운다. 형제 하나가 바뀌면 손대지 않은 형제는 층이 겹쳐도 다시 재지 않는다.
8. **부모가 준 높이가 앞 측정의 것일 때.** 그 프레임에는 내용이 칸보다 높거나 낮을 수 있다. 자식은 저마다 맞는 높이로 놓이고 끝이 넘치거나 남는다. 글이 다시 나뉘면 측정을 다시 요청하므로 다음 프레임에 부모도 맞는다.
9. **줄 나누기의 허용 오차.** 글자 폭의 합은 double이고 원하는 폭은 float이다. 부모가 여백을 더하고 빼면서 생긴 반올림 때문에 자기 원하는 폭에 놓인 글이 한 번 더 나뉘지 않게, 1/64까지는 넘치지 않은 것으로 본다.
10. **남은 것.** 칩 줄(`WrapStack`)과 `Overlay`의 `MeasureForWidth`, 넘치지 않는 가로 쌓기를 다시 재는 것은 다른 브랜치에 있다(38.7절). 둘이 합쳐지기 전에는 그 요소를 담은 칸이 한 프레임 늦게 맞는다.
11. **시험.** EngineTests `UiFramework_VerticalStackPlacesChildrenByTheirHeightAtItsWidth`, `UiFramework_VerticalStackMeasuresTheWidthItGives`, `UiFramework_HorizontalStackCentersFillChildrenByTheirHeightAtTheirShare`, `UiFramework_StackDoesNotMeasureUnchangedChildrenAgain`, `UiFramework_RolloutScalesTheHeightAtItsWidth`, `UiFramework_SwitcherMeasuresTheActivePageAtItsWidth`, `UiFramework_ExpandableAreaMeasuresItsBodyAtItsWidth`, `UiFramework_VerticalStackSettlesWithWrappingText`, `UiFramework_NestedStackSettlesWithTextThatIsNotStretched`, `UiFramework_SizeBoxIsAsTallAsItsTextAtTheWidthItGets`, `UiFramework_StackForgetsAMeasurementWhenTheContentChanges`, `UiFramework_NestedStackDoesNotMeasureUnchangedChildrenAgain`, `UiFramework_MeasuringDoesNotMoveCenteredText`, `UiFramework_TextFitsInItsOwnDesiredWidth`, `UiFramework_ScrollViewMeasuresAFixedWidthChildAtTheWidthItGets`, `UiFramework_ListRowsAreAsTallAsTheirContentAtTheRowWidth`, `UiFramework_SplitterMeasuresAFixedWidthChildAtItsSlot`, `UiFramework_ScrollViewForgetsTheBarWhenItsContentFitsAgain`, `UiFramework_ScrollingDoesNotMeasureTheContentAgain`.
