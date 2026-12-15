## 48. UT1 마무리: clip 방식·지연 그리기·전처리기 구간(UC)

- 상태: 개정 1(2026-12-15 — 47장 UP4c 판정에서 찾은 UT1 빈자리 셋의 설계). 구현 전이다.
- 근거: 9장 UT1 완료 조건(UV1–UV4, UV6 CPU), 8장 UV3·UV6 장면, 3장 3.4절 지연 그리기·3.7절 clip·3.8절 입력 전처리기. UE 기준은 5.8(`C:\github\UnrealEngine`, 읽기만)이다.

### 48.1 빈자리

47장 UP4c에서 UV별 근거를 맞춰 본 결과(9.1절 UT1 판정), 다음 셋이 3장 설계에는 있으나 구현이 없다.

| 빈자리 | 8장 장면 | 3장 설계 | 지금 Rocks |
|---|---|---|---|
| clip 방식 5종 | UV6 clip 5종 | 3.7절 clip: 상속·경계·교차 없는 경계·항상·필요 시 | `Element::SetClipToBounds(bool)` — 상속과 경계 둘뿐(46장 `WidgetClipping`도 둘) |
| 지연 그리기 | UV6 지연 그리기 | 3.4절 지연 그리기(UE `QueueDeferredPainting`) | 없음. 메뉴·툴팁은 팝업 층(`Overlay::AttachPopupLayer`)이 대신한다 |
| 전처리기 구간과 문자 입력 | UV3 IME 조합 중 게임 전처리기 | 3.8절 입력 전처리기: UE 5.5 등록 구간, 문자 입력은 게임 구간이 소비하지 않음 | `Application::AddInputPreprocessor` 한 목록(등록 순서), Text 이벤트도 전처리기가 본다 |

### 48.2 clip 방식(UC1)

UE `EWidgetClipping`(`Clipping.h` 19–54행)과 `SWidget::CalculateCullingAndClippingRules`(`SWidget.cpp` 1420–1463행), `FSlateClippingManager::CreateClippingState`(`Clipping.cpp` 235–301행)를 옮긴다.

- **열거.** UiCore `enum class ElementClipping : uint8 { Inherit, ClipToBounds, ClipToBoundsWithoutIntersecting, ClipToBoundsAlways, OnDemand }`. 값의 뜻은 UE와 같다.
  - `Inherit`: 자르지 않는다. 마지막으로 자른 조상의 clip을 따른다.
  - `ClipToBounds`: 자기 clip 기하(`ClipGeometry()`)로 자르고 앞 clip과 교차한다.
  - `ClipToBoundsWithoutIntersecting`: 앞 clip과 교차하지 않고 새 clip을 시작한다. 단, clip stack에서 가장 가까운 "항상" clip 상태와는 교차한다(UE `GetPreviousClippingState(false)` — 항상 clip은 무시할 수 없다).
  - `ClipToBoundsAlways`: `ClipToBounds`와 같이 자르고, 그 clip 상태에 "항상" 표시를 단다.
  - `OnDemand`: 원하는 크기가 할당보다 어느 축이든 1 넘게 크면(UE `OverflowEpsilon` 1.0) `ClipToBounds`, 아니면 `Inherit`이다. 원하는 크기는 배치 때 캐시한 값이다.
- **API.**
  - `Element::SetClipping(ElementClipping)`·`GetClipping()`. 바꾸면 그리기 계획을 무효화하고 입력 경로가 바뀌었다고 알린다(hit 판정이 clip을 따른다).
  - `SetClipToBounds(bool)`은 줄임 setter로 남긴다(참 = `ClipToBounds`, 거짓 = `Inherit`). `ClipsToBounds()`는 이 프레임에 실제로 자르는지다(`OnDemand`의 판정 포함).
  - 46장 `WidgetClipping`(UiWidget 반사 열거)을 5종으로 넓힌다. 46장 비고의 "Rocks에 없는 기능" 문장을 지운다.
- **그리기.** `PaintList::PushClip(geometry, ClipOptions{ intersect, always })`. clip 상태(`ClipState`)에 `always`를 둔다.
  - `intersect`가 거짓이면 stack을 위에서부터 보며 처음 만나는 `always` 상태를 앞 상태로 쓰고, 없으면 앞 상태 없이 시작한다. 그 밖의 축 정렬·zone 규칙(scissor끼리 교차, 축 정렬이 아니면 zone 목록)은 지금과 같다.
  - CacheRoot 기록: 교차하지 않는 clip 아래 기록은 cache root의 바깥 clip과 다시 교차하면 안 된다. 기록에 "앞 clip 무시(가장 가까운 always까지)" 구간 표시를 남기고, 조립(`AppendClipped`)이 그 구간에는 바깥 clip 대신 바깥 stack의 가장 가까운 always 상태만 입힌다.
- **판정(hit).** Rocks clip은 입력도 자른다(지금 `HitTest`의 `clipToBounds_` 검사). 같은 규칙으로 판정 영역을 계산한다: 교차하지 않는 clip 아래 요소는 조상 clip 밖이어도 맞을 수 있고(가장 가까운 always 조상 clip 안에서), always clip 밖은 절대 맞지 않는다. hit grid가 요소를 등록할 때의 clip 사각형을 그리기 clip과 같은 상태에서 얻는다(UE도 그리기 때 `CullingBounds`로 hit grid에 넣는다).
- **culling.** 그리기 culling이 있으면, 교차하지 않는 clip을 가진 자식은 부모 culling 사각형으로 버리지 않는다(UE `IsChildWidgetCulled` 2386행).
- **UE와 다르게 정할 것 없음.** UE에서 clip은 그리기 효과지만 hit grid도 같은 사각형을 쓰므로 Rocks의 "입력도 자름"과 결과가 같다.

### 48.3 지연 그리기(UC2)

UE `FSlateWindowElementList::QueueDeferredPainting`·`PaintDeferred`(`DrawElements.cpp` 102–178행), `SWindow::PaintWindow`의 `BeginDeferredGroup`·`EndDeferredGroup`(`SWindow.cpp` 2126·2166·2175행), 사용처 `SPopup`(`SPopup.cpp` 33행)과 `SMenuAnchor`의 창 안 메뉴(`ShouldDeferPaintingAfterWindowContent`, 294–297행)를 옮긴다.

- **기록.** `PaintList::QueueDeferredPaint(const Element& element, const Geometry& geometry)`. 요소를 약하게 쥐고 기하·상속 그리기 상태(불투명도·전경색·부모 활성)를 복사한다. 지금 clip은 옮기지 않는다.
- **풀기.** 창 그리기(Application의 루트 그리기)가 끝날 때 지연 목록을 넣은 순서대로 그린다. 이때 clip stack은 창 수준(루트 clip)이고, layer는 창 내용의 마지막 layer 다음이다. 지연 그리기 안에서 다시 지연하면 같은 풀기의 끝에 붙는다(UE 목록 순회와 같다). 요소가 사라졌으면 건너뛴다.
- **hit.** 지연 그리기도 그리는 순간 hit grid에 등록되므로 창 내용 위에서 맞는다(UE와 같다).
- **CacheRoot.** cache root 안에서 지연한 요소는 cache 기록에 넣지 않고, 조립 때 창의 지연 목록으로 옮긴다(UE도 캐시된 요소 목록과 별개로 `DeferredPaintList`를 창 끝에서 푼다). 그래서 cache root가 재사용되어도 지연 그리기는 매 그리기 창 끝에 남는다.
- **Element.** `DeferredBox`(UE `SPopup`): 자식 하나를 자기 자리에 배치하고 그리기는 지연 목록에 넣는다. 부모 clip·layer를 벗어나 창 맨 위에 그려야 하는 작은 장식(끌기 미리보기의 위치 표시, 잘리는 목록 안의 펼침 표시 등)에 쓴다.
- **팝업 층과의 관계.** 메뉴·툴팁·콤보 목록은 지금처럼 팝업 층이다(창 안 별도 층 — 화면 영역·바깥 누름·초점 규칙이 층에 있다, 9.1절 UW7d). UE `SMenuAnchor`의 창 안 지연 방식은 Rocks `MenuAnchor`에 두지 않는다(같은 목적을 팝업 층이 이미 한다). 지연 그리기는 층 없이 그리기 순서만 바꾸는 가벼운 수단이다.

### 48.4 전처리기 구간과 문자 입력(UC3)

UE `EInputPreProcessorType`(`SlateApplication.h` 189–208행)과 `IInputProcessor`(문자 처리기가 없다 — 키 누름·뗌·아날로그·포인터·휠·동작만)를 옮긴다.

- **구간.** UiFramework `enum class InputPreprocessorStage : uint8 { Overlay, PreEngine, Engine, PreEditor, Editor, PreGame, Game }`. `AddInputPreprocessor(stage, preprocessor)`의 기본은 `Game`(UE 기본과 같다). 앞 구간이 먼저 보고, 같은 구간 안에서는 등록 순서다. 진단 강조(44장)와 UeParity 덤프의 `preprocessor`는 `Game`을 쓴다(UE 덤프도 `RegisterInputPreProcessor` 기본 구간).
- **문자 입력.** 전처리기는 Text 이벤트와 IME 기록을 보지 않는다(UE `IInputProcessor`에 문자 처리기가 없다). 그래서 게임 구간 전처리기가 입력란에 치는 글자나 조합 중 글자를 가로챌 수 없다(3.8절 "문자 입력은 게임 구간이 소비하지 않는다"를 UE 방식대로 실현). 키 누름은 지금처럼 본다(UE와 같다 — 조합 중 OS가 보내는 키도 키로 온다).
- **UV3 장면.** 조합 중(`EditableText` 조합 상태) 게임 구간 전처리기가 Text·IME 기록을 받지 않고 키 누름만 받는 시험, 구간 순서 시험.

### 48.5 시험(UV6 CPU)

- clip 5종: 같은 트리에서 방식마다 기록된 clip 상태(scissor·zone 목록·always), 교차 없는 clip이 조상 clip 밖으로 넓어지는지, always 조상 안에서는 막히는지, OnDemand의 넘침 판정(1 이하 넘침은 자르지 않음), CacheRoot 조립 뒤 같은 결과, hit 판정이 그리기 clip과 같은 영역인지.
- 지연 그리기: 부모 clip 밖까지 그려지는지, 창 내용 뒤 layer인지, 넣은 순서, 지연 안의 지연, 사라진 요소, CacheRoot 재사용 프레임에도 그려지는지, hit가 창 내용 위인지.
- 회전 render 변환·Overlay layer·batch 수는 지금 시험(UiCore `RotatedClip*`·`DrawBatch*`, UiFramework `HitGridFollowsOverlayPaintOrder`)이 덮는다.

### 48.6 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UC1a | `ElementClipping`·`SetClipping`·`OnDemand` 판정, `PaintList::PushClip` 옵션과 always 상태, 판정(hit) 영역 | 48.5절 clip 시험 중 CacheRoot 밖 항목 통과 |
| UC1b | CacheRoot 기록·조립의 교차 없는 구간, culling 예외, 46장 `WidgetClipping` 5종 | 48.5절 clip 시험 전부, UiWidget 반사 시험 |
| UC2 | 지연 그리기 기록·풀기·CacheRoot 옮김, `DeferredBox`, 갤러리 Layout 탭 견본 | 48.5절 지연 그리기 시험, 스냅샷 확인 |
| UC3 | 전처리기 구간, 전처리기가 Text·IME 기록을 보지 않음 | 48.4절 시험, UeParity 통과 |

순서는 UC1a → UC1b → UC2 → UC3이다. 단계마다 리뷰어 하나가 확인한다. 셋이 끝나면 9.1절 UT1 판정을 완료로 고친다.
