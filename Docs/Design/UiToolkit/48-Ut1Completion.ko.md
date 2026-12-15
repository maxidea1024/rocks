## 48. UT1 마무리: clip 방식·지연 그리기·전처리기 구간(UC)

- 상태: 개정 2(2026-12-15 — 설계 리뷰 반영: hit 두 경로(`HitTestVisible` 재귀, `HitGrid` 기록·검사)의 clip 규칙과 자기·자식 비대칭, 기록 그리기 네 경로의 상자 표시, OffscreenLayer·ShadowBox는 always 장벽이자 지연 그리기 묶음, LocalPaintCache 옮김, 지연 그리기의 hit 등록, 전처리기 구간 안 위치 번호와 기존 사용처 구간, OnDemand 비교 단위). 개정 1(2026-12-15 — 47장 UP4c 판정에서 찾은 UT1 빈자리 셋의 설계). 구현 전이다.
- 근거: 9장 UT1 완료 조건(UV1–UV4, UV6 CPU), 8장 UV3·UV6 장면, 3장 3.4절 지연 그리기·3.7절 clip·3.8절 입력 전처리기. UE 기준은 5.8(`C:\github\UnrealEngine`, 읽기만)이다.

### 48.1 빈자리

47장 UP4c에서 UV별 근거를 맞춰 본 결과(9.1절 UT1 판정), 다음 셋이 3장 설계에는 있으나 구현이 없다.

| 빈자리 | 8장 장면 | 3장 설계 | 지금 Rocks |
|---|---|---|---|
| clip 방식 5종 | UV6 clip 5종 | 3.7절 clip: 상속·경계·교차 없는 경계·항상·필요 시 | `Element::SetClipToBounds(bool)` — 상속과 경계 둘뿐(46장 `WidgetClipping`도 둘) |
| 지연 그리기 | UV6 지연 그리기 | 3.4절 지연 그리기(UE `QueueDeferredPainting`) | 없음. 메뉴·툴팁은 팝업 층(`Overlay::AttachPopupLayer`)이 대신한다 |
| 전처리기 구간과 문자 입력 | UV3 IME 조합 중 게임 전처리기 | 3.8절 입력 전처리기: UE 5.5 등록 구간, 문자 입력은 게임 구간이 소비하지 않음 | `Application::AddInputPreprocessor` 한 목록(등록 순서), Text 이벤트도 전처리기가 본다 |

### 48.2 clip 방식(UC1)

UE `EWidgetClipping`(`Clipping.h` 19–54행)과 `SWidget::CalculateCullingAndClippingRules`(`SWidget.cpp` 1420–1463행), `FSlateClippingManager::GetPreviousClippingState`·`CreateClippingState`(`Clipping.cpp` 235–301행)를 옮긴다.

#### 48.2.1 열거와 API

- **열거.** UiCore `enum class ElementClipping : uint8 { Inherit, ClipToBounds, ClipToBoundsWithoutIntersecting, ClipToBoundsAlways, OnDemand }`. 값의 뜻은 UE와 같다.
  - `Inherit`: 자르지 않는다. 마지막으로 자른 조상의 clip을 따른다.
  - `ClipToBounds`: 자기 clip 기하(`ClipGeometry()`)로 자르고 앞 clip과 교차한다.
  - `ClipToBoundsWithoutIntersecting`: 앞 clip과 교차하지 않고 새 clip을 시작한다. 단, 가장 가까운 "항상" clip(아래 "장벽")과는 교차한다(UE `GetPreviousClippingState(false)` — 항상 clip은 무시할 수 없다). 장벽이 없으면 자기 clip만 쓴다.
  - `ClipToBoundsAlways`: `ClipToBounds`와 같이 자르고(앞 clip과 교차), 그 결과가 자손의 장벽이 된다.
  - `OnDemand`: 원하는 크기가 할당보다 어느 축이든 1 넘게 크면(UE `OverflowEpsilon` 1.0) `ClipToBounds`, 아니면 `Inherit`이다.
- **OnDemand 비교 단위.** `GetDesiredSize()`(배치 때 캐시한 원하는 크기)와 배치 기하의 `size`를 비교한다. 둘 다 요소 로컬 배치 단위다 — DPI·앱 배율과 render 변환은 `Geometry`의 변환 쪽에 있어 들어가지 않는다. UE도 `GetDesiredSize()`와 `AllottedGeometry.GetLocalSize()`를 같은 로컬 단위로 비교한다(`SWidget.cpp` 1441–1448행). UE는 그릴 때 판정하지만 두 입력은 배치 뒤 바뀌지 않으므로, Rocks는 `Arrange`가 기하를 정할 때 한 번 판정해 저장한다(hit 두 경로가 그리기 전에도 같은 값을 쓴다).
- **API.**
  - `Element::SetClipping(ElementClipping)`·`GetClipping()`. 바꾸면 그리기 계획을 무효화하고 입력 경로가 바뀌었다고 알린다(hit 판정이 clip을 따른다). `OnDemand`로 바꾸거나 거기서 바꾸면 배치도 무효화한다(판정이 배치 때 정해진다).
  - `GetEffectiveClipping()`: 이 프레임에 실제로 쓰는 방식(`OnDemand`를 `ClipToBounds`·`Inherit` 중 하나로 푼 값). `ClipsToBounds()`는 그 값이 `Inherit`가 아닌지다. 그리기·hit·HitGrid는 이 둘만 쓴다.
  - `SetClipToBounds(bool)`은 줄임 setter로 남긴다(참 = `ClipToBounds`, 거짓 = `Inherit`). EditorFramework Shell 등 기존 호출은 그대로 둔다.
  - 46장 `WidgetClipping`(UiWidget 반사 열거)을 5종으로 넓힌다. 46장 비고의 "Rocks에 없는 기능" 문장을 지운다.

#### 48.2.2 그리기 clip 상태

- `PaintList::PushClip(geometry, ClipOptions{ intersect, always })`. 기본 옵션은 지금 동작(`intersect` 참, `always` 거짓)이다.
- `ClipState`에 둘을 더한다.
  - `always`: 이 상태가 장벽인가.
  - 장벽: 이 상태에서 본 가장 가까운 장벽 상태의 사각형·zone 범위·빈 여부와 "장벽 있음"(`ClipBarrier`). 상태마다 푼 값을 들고 있으므로 교차 없는 push가 stack을 거슬러 찾지 않는다. 장벽의 출처가 이 목록의 `PushClip`인지(`barrierLocal`)도 둔다.
- push 규칙: `intersect`가 참이면 지금과 같다(앞 상태와 교차, 축 정렬이 아니면 zone 목록). 거짓이면 앞 상태 대신 앞 상태의 장벽과 교차하고, 장벽이 없으면 자기 clip만 쓴다. 새 상태의 장벽은 `always`가 참이면 자기 결과(출처 이 목록), 아니면 앞 상태의 장벽을 물려받는다.
- `PushRecordedClip(state, zones)`는 기록된 상태의 `always`·장벽을 그대로 옮기되 `barrierLocal`을 거짓으로 만든다(받는 목록의 바깥에서 온 장벽이다).
- 축 정렬이 아닌 clip(zone 목록)도 같은 규칙이다. 장벽이 zone 목록이면 교차 없는 상태의 zone 목록은 장벽 zone과 자기 zone을 잇는다.

#### 48.2.3 기록 그리기 경로의 상자 표시

기록한 상자를 다른 목록에 붙이는 경로는 넷이다: CacheRoot 조립(`CacheRoot.cpp` 기록·`PushRecordedClip`), Element `LocalPaintCache`(`Element.cpp` 548–571행 `TryAppendRecorded`), `OffscreenLayer`(`OffscreenLayer.cpp` 387행), `ShadowBox`(`ShadowBox.cpp` 325·380행). 모두 `PaintList::TryAppendRecorded`·`AppendRecorded`를 거치며, 지금은 붙이는 쪽의 현재 clip과 늘 교차한다. 교차 없는 clip 아래 상자는 그러면 안 된다.

- **표시.** `PaintBox`에 "바깥 clip은 장벽만"(`outerBarrierOnly`) 표시를 둔다. 상자를 기록할 때 현재 상태가 교차 없는 상태(또는 그 자손)이고 그 장벽이 이 목록 것이 아니면(`barrierLocal` 거짓, 장벽 없음 포함) 표시한다. 장벽이 이 목록 안에 있으면 상자는 이미 그 장벽에 잘렸고, 장벽 자체가 바깥 clip과 교차했으므로 표시하지 않는다.
- **붙이기.** `AppendRecorded`는 표시 없는 상자를 지금처럼 받는 쪽 현재 clip과 교차한다. 표시한 상자는 받는 쪽 현재 상태의 장벽과만 교차하고(장벽이 없으면 자르지 않는다), 받는 쪽 장벽도 그 목록 것이 아니면 표시를 그대로 둔다(겹친 cache — LocalPaintCache 안의 상자가 CacheRoot를 거쳐 창 목록에 붙는 경우). 받는 쪽 장벽이 그 목록 것이면 표시를 지운다.
- **CacheRoot.** 항목마다 기록 때의 clip 상태(장벽 포함)를 저장해 다시 기록할 때 `PushRecordedClip`으로 옮긴다. 조립(`AppendClipped`)은 위 붙이기 규칙을 따른다.
- **OffscreenLayer·ShadowBox는 장벽이다.** 내용은 표면(render target) 좌표로 기록되고 표면 밖은 그려지지 않으므로, 내용 기록은 표면 경계의 always clip으로 시작한다. 안의 교차 없는 clip은 표면 밖으로 나갈 수 없다(UE `SRetainerWidget`의 render target과 같다). 그래서 이 둘의 내용 목록에는 표시한 상자가 생기지 않는다. hit도 같다(48.2.4절 — 이 둘은 자손에게 장벽이다).

#### 48.2.4 hit 판정

Rocks hit 판정은 그리기와 따로 도는 두 경로다. 둘 다 같은 규칙을 따른다.

- (a) `Element::HitTestVisible` 재귀(`Element.cpp` 1095–1110행). `Element::HitTest`와 Application의 커서 아래 요소 찾기(`Application.cpp` 189·1920·1958·1985행)가 쓴다.
- (b) `HitGrid::Record`가 트리를 걸으며 항목·후보를 등록하고(`HitGrid.cpp` 99–155행), `HitGrid::Accepts`가 항목의 clip 사슬을 검사한다(198행부터). 포인터 라우팅과 기하 navigation(`FindNextFocusable`)이 쓴다.

규칙(UE와 같다 — `SWidget::Paint`는 자기를 hit grid에 넣은 뒤(1577행) 자기 clip을 push한다(1586행)):

- **자기와 자식의 비대칭.** 요소 자신은 들어온 clip(조상이 만든 clip)으로만 판정한다. 자기 clip은 자식에게만 걸린다. 그래서 교차 없는 요소 자신은 조상 clip 밖에서 맞지 않지만, 그 자식은 조상 clip 밖이어도(장벽 안이면) 맞는다.
- **자식에게 넘기는 clip.** `Inherit`는 들어온 clip과 장벽을 그대로, `ClipToBounds`는 들어온 clip ∩ 자기 clip 기하와 같은 장벽을, `ClipToBoundsAlways`는 들어온 clip ∩ 자기 clip 기하를 clip이자 장벽으로, `ClipToBoundsWithoutIntersecting`은 장벽 ∩ 자기 clip 기하(장벽 없으면 자기 clip 기하만)와 같은 장벽을 넘긴다.
- **clip 기하.** 자식에게 넘기는 clip은 그리기와 같은 `ClipGeometry()`를 쓴다(지금 hit는 `geometry_`를 써 `EditableText`처럼 clip 기하를 좁힌 요소에서 그리기와 어긋난다). 요소 자신의 판정 영역은 지금처럼 `geometry_`다.
- **OffscreenLayer·ShadowBox.** 자기 기하를 always clip으로 넘긴다(48.2.3절).
- (a)의 구현: 재귀가 "점이 들어온 clip 안인가"와 "점이 장벽 안인가"를 들고 내려간다. 지금의 1099행(`clipToBounds_`이고 점이 밖이면 하위 트리 전체를 버림)은 "점이 장벽 밖이면 버림"과 "자식에게 넘기는 clip 밖이면 교차 없는 자손만 계속 봄"으로 바뀐다. 자식에게 넘길 clip 밖이고 장벽 안이면 자식 중 교차 없는 하위 트리에 닿을 때까지 내려가되, 그 사이 요소 자신은 맞지 않는다.
- (b)의 구현: `Record`가 들어온 clip(항목 번호·사각형)과 장벽(항목 번호·사각형)을 따로 들고 내려간다. 항목에 `parentClip`(자기 판정에 쓰는 들어온 clip 사슬) 말고 `clipParent`(이 항목을 clip으로 쓰는 자손이 이어 갈 사슬 — 교차 없는 항목은 장벽 항목, 그 밖은 `parentClip`)를 둔다. `Accepts`는 후보 항목의 `parentClip`에서 시작해 각 clip 항목의 `clipParent`로 올라가며 `ClipGeometry()` 기하를 검사한다. 후보 등록은 지금처럼 들어온 clip과 겹칠 때만 한다.
- **culling.** Rocks 그리기에는 culling이 없다. hit grid의 115행 culling(자르는 요소가 들어온 clip 밖이면 하위 트리를 등록하지 않음)은 교차 없는 요소 자신에게는 들어온 clip 대신 장벽으로 판정한다(UE `IsChildWidgetCulled` 2386행 — 그 자식 자신이 교차 없이 자르면 버리지 않는다). UE처럼 요소 자신만 보며, 들어온 clip 밖에서 잘린 자르는 요소 아래의 교차 없는 손자는 등록하지 않는다(UE도 그리지 않는다). (a)도 같은 경우를 버린다.

### 48.3 지연 그리기(UC2)

UE `FSlateWindowElementList::QueueDeferredPainting`·`PaintDeferred`(`DrawElements.cpp` 147–170행), `SWindow::PaintWindow`의 `BeginDeferredGroup`·`EndDeferredGroup`(`SWindow.cpp` 2126·2166·2175행), 묶음 경계 `SVirtualWindow`(77행)와 `SWidget::Paint`의 제자리 풀기(1769–1772행), 사용처 `SPopup`(`SPopup.cpp` 33행)과 `SMenuAnchor`의 창 안 메뉴(`ShouldDeferPaintingAfterWindowContent`, 294–297행)를 옮긴다.

- **기록.** `PaintList::QueueDeferredPaint(const Element& element, const Geometry& geometry)`. 요소를 약하게 쥐고 기하·상속 그리기 상태(불투명도·전경색·부모 활성)를 복사한다. 지금 clip은 옮기지 않는다.
- **풀기.** 묶음(창 그리기, 또는 아래 묶음 경계)이 끝날 때 지연 목록을 넣은 순서대로 그린다. 이때 clip은 묶음 수준(창이면 루트 clip, 묶음 경계면 그 장벽)이고, layer는 묶음 내용의 마지막 layer 다음이다. 지연 그리기 안에서 다시 지연하면 같은 풀기의 끝에 붙는다(UE는 목록 크기를 매 회 다시 읽는다). 요소가 사라졌으면 건너뛴다.
- **묶음 경계.** `OffscreenLayer`·`ShadowBox` 내용은 지연 묶음이다. 안에서 지연한 요소는 내용 기록 끝에서 그 표면 안에 풀린다(UE `SVirtualWindow`·retainer가 자기 안에서 푸는 것과 같다 — 표면 밖 창 끝으로 나가면 효과·그림자에서 빠진다).
- **기록 그리기 경로.** CacheRoot와 `LocalPaintCache` 안에서 지연한 요소는 기록 상자에 넣지 않고 지연 항목으로 따로 저장한다. 조립·붙이기 때마다 받는 목록의 지연 목록으로 옮긴다. 그래서 cache가 재사용되는 프레임에도 지연 그리기는 매 그리기 묶음 끝에 남는다(UE도 캐시된 요소 목록과 별개로 `DeferredPaintList`를 창 끝에서 푼다).
- **hit 등록.** 지연한 요소는 그린 자리(창 내용 위)에서 맞아야 한다. 두 경로 모두 지연 요소의 하위 트리를 제자리에서 건너뛰고 끝에 다룬다.
  - (a) `Element::HitTest`의 진입(루트)이 먼저 트리 순서로 지연 요소 목록을 모아 역순(위부터)으로 시험하고, 못 맞으면 보통 재귀를 한다. 루트가 붙어 있는 지연 요소 수를 세어(부착·떼기 때 갱신) 0이면 모으지 않는다.
  - (b) `HitGrid::Record`는 지연 요소를 만나면 대기열에 넣고, 루트 걸음이 끝난 뒤 넣은 순서대로 기록한다(지연 안의 지연은 대기열 끝에 붙는다). 들어온 clip과 장벽은 묶음 수준이다.
  - 묶음 경계 안의 지연 요소는 그 경계 하위 트리 걸음의 끝에서 같은 방식으로 다룬다.
- **Element.** `DeferredBox`(UE `SPopup`): 자식 하나를 자기 자리에 배치하고 그리기는 지연 목록에 넣는다. 부모 clip·layer를 벗어나 창 맨 위에 그려야 하는 작은 장식(끌기 미리보기의 위치 표시, 잘리는 목록 안의 펼침 표시 등)에 쓴다.
- **팝업 층과의 관계.** 메뉴·툴팁·콤보 목록은 지금처럼 팝업 층이다(창 안 별도 층 — 화면 영역·바깥 누름·초점 규칙이 층에 있다, 9.1절 UW7d). UE `SMenuAnchor`의 창 안 지연 방식은 Rocks `MenuAnchor`에 두지 않는다(같은 목적을 팝업 층이 이미 한다). 지연 그리기는 층 없이 그리기 순서만 바꾸는 가벼운 수단이다.

### 48.4 전처리기 구간과 문자 입력(UC3)

UE `EInputPreProcessorType`(`SlateApplication.h` 189–208행), `FInputPreprocessorRegistrationKey`(222–236행), `InputPreProcessorsHelper::Add`·`AddInternal`(`SlateApplication.cpp` 7815–7860행)과 `IInputProcessor`(문자 처리기가 없다 — 키 누름·뗌·아날로그·포인터·휠·동작만)를 옮긴다.

- **구간과 위치.** UiFramework `enum class InputPreprocessorStage : uint8 { Overlay, PreEngine, Engine, PreEditor, Editor, PreGame, Game }`와 `struct InputPreprocessorKey { InputPreprocessorStage stage = Game; int32 priority = IndexNone; }`. `AddInputPreprocessor(preprocessor, key = {})`. 앞 구간이 먼저 본다. 같은 구간 안에서 `priority`가 `IndexNone`이면 끝에 붙고, 아니면 그 위치에 끼운다(구간 목록보다 크면 끝 — UE는 빈 칸을 채워 늘리지만 Rocks 목록에는 빈 항목이 없으므로 끝에 붙인다. 순서 결과는 같다).
- **중복 거절.** UE는 같은 처리기 객체를 두 번 등록하면 거절한다. Rocks는 delegate를 옮겨 받고 등록마다 새 번호를 돌려주므로 같은 등록을 두 번 할 길이 없다. 그래서 중복 검사는 두지 않는다(같은 함수를 두 번 등록하면 두 처리기다 — 의도한 차이로 20.12절에 적는다).
- **처리 중 등록·해제.** 전처리기를 도는 중의 등록·해제는 지금처럼 순회가 끝난 뒤 반영한다(UE `ProcessorsPendingAddition`·`ProcessorsPendingRemoval`).
- **기존 사용처의 구간.**
  - EditorFramework 자동 저장의 입력 관찰(`EditorFrameworkModule.cpp` 876행 — 소비하지 않음): `Overlay`. 모든 입력을 다른 처리기보다 먼저 봐야 한다.
  - Element 트리 고르기(`ElementTreePicker.cpp` 41행 — 고르는 동안 누름을 소비): `Editor`.
  - 진단 강조(44장)와 UeParity 덤프의 `preprocessor`: `Game`(UE 덤프도 `RegisterInputPreProcessor` 기본 구간).
  - 두 EditorFramework 호출은 구간 인자 하나만 바꾼다. Strata 세션 담당 파일이므로 바꾼 뒤 알린다.
- **문자 입력.** 전처리기는 Text 이벤트와 IME 기록을 보지 않는다(UE `IInputProcessor`에 문자 처리기가 없다). 그래서 게임 구간 전처리기가 입력란에 치는 글자나 조합 중 글자를 가로챌 수 없다(3.8절 "문자 입력은 게임 구간이 소비하지 않는다"를 UE 방식대로 실현). 키 누름은 지금처럼 본다(UE와 같다 — 조합 중 OS가 보내는 키도 키로 온다).
- **UV3 장면.** 조합 중(`EditableText` 조합 상태) 게임 구간 전처리기가 Text·IME 기록을 받지 않고 키 누름만 받는 시험, 구간 순서·구간 안 위치 시험.

### 48.5 시험(UV6 CPU)

- clip 5종(그리기): 같은 트리에서 방식마다 기록된 clip 상태(scissor·zone 목록·always·장벽), 교차 없는 clip이 조상 clip 밖으로 넓어지는지, always 조상 안에서는 막히는지, 회전한 always 장벽 아래 교차 없는 clip(zone), OnDemand의 넘침 판정(1 이하 넘침은 자르지 않음, 배율·render 변환은 판정에 들어가지 않음).
- clip 5종(기록 경로): CacheRoot 재사용 프레임, `LocalPaintCache`, 겹친 cache(LocalPaintCache 안 CacheRoot), OffscreenLayer·ShadowBox 안 교차 없는 clip이 같은 결과(앞 셋)이거나 표면에 막히는지(뒤 둘).
- clip 5종(hit): 같은 점들을 `Element::HitTest`와 `HitGrid::Find` 둘로 판정해 결과가 같고 그리기 clip과 같은 영역인지 — 교차 없는 요소 자신은 조상 clip 밖에서 맞지 않고 자식은 맞음, always 장벽 밖은 맞지 않음, `ClipGeometry()`를 좁힌 요소의 자식, 들어온 clip 밖에서 잘린 자르는 요소 아래 손자는 맞지 않음, 기하 navigation(`FindNextFocusable`)이 교차 없는 자식으로 감.
- 지연 그리기: 부모 clip 밖까지 그려지는지, 창 내용 뒤 layer인지, 넣은 순서, 지연 안의 지연, 사라진 요소, CacheRoot·LocalPaintCache 재사용 프레임에도 그려지는지, OffscreenLayer 안 지연은 표면 안에서 풀리는지, hit가 두 경로 모두 창 내용 위인지.
- 회전 render 변환·Overlay layer·batch 수는 지금 시험(UiCore `RotatedClip*`·`DrawBatch*`, UiFramework `HitGridFollowsOverlayPaintOrder`)이 덮는다.

### 48.6 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UC1a | `ElementClipping`·`SetClipping`·`GetEffectiveClipping`·`OnDemand` 판정, `PaintList::PushClip` 옵션·always·장벽, hit 두 경로 규칙, UP4b 시험 넓힘(아래) | 48.5절 clip 시험 중 그리기·hit 항목 통과 |
| UC1b | 기록 그리기 네 경로의 상자 표시·`PushRecordedClip` 장벽, OffscreenLayer·ShadowBox 장벽, 46장 `WidgetClipping` 5종 | 48.5절 clip 시험 전부, UiWidget 반사 시험 |
| UC2 | 지연 그리기 기록·풀기·묶음 경계·기록 경로 옮김·hit 등록, `DeferredBox`, 갤러리 Layout 탭 견본 | 48.5절 지연 그리기 시험, 스냅샷 확인 |
| UC3 | 전처리기 구간·위치, 기존 사용처 구간, 전처리기가 Text·IME 기록을 보지 않음 | 48.4절 시험, UeParity 통과 |

- **UP4b 시험 넓힘(47장 리뷰).** `UiFramework_ParityRenderTransformRearrangesWithoutMeasure`가 결정 문장(기하·hit·그리기가 새 변환을 따름)을 다 확인하도록 `Application` 커서 판정(`Element::HitTest`)과 `HitGrid::Find`, 그리기 기록 상자 위치를 더한다.

순서는 UC1a → UC1b → UC2 → UC3이다. 단계마다 리뷰어 하나가 확인한다. 셋이 끝나면 9.1절 UT1 판정을 완료로 고친다.
