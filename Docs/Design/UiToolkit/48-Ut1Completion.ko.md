## 48. UT1 마무리: clip 방식·지연 그리기·전처리기 구간(UC)

- 상태: 개정 11(2026-12-15 — UC3 리뷰 반영: 위치 상한 `InputPreprocessorPriorityLimit`로 등록 때 거절, 남은 미룬 등록 뒤에 새 등록, 처리 중 떼기·재진입 라우팅의 UE 차이를 20.12절에, 표시가 켜진 팝업 층 감싸기 거절). 개정 10(2026-12-15 — UC3 구현 push(6b20b2eb9), UC1–UC3 끝으로 9.1절 UT1 판정을 완료로 고침). 개정 9(2026-12-15 — UC3 구현 규칙: 위치 번호는 `usize`(Rocks `IndexNone`), 구간 칸은 한 배열에 구간 순서로 두고 빈 칸은 번호 없는 항목, 미룬 등록은 순회가 끝나면 넣고 넣지 못하면 오류 로그와 함께 다음 사건 앞에 다시 넣음, Text 사건은 `RouteKeyWithin`이 전처리기를 건너뜀). 개정 8(2026-12-15 — UC2a·UC2b 리뷰 반영: 지연에 두 단계(내용·팝업 층)를 두어 Overlay가 받은 팝업 층은 늘 내용 지연 위(호스트가 켜는 별도 표시라 되돌릴 값 없음), 넣은 요소는 같은 그리기 안에서만 유효하고 실패하면 진입 길이로 되돌림, 지연 아닌 요소 넣기 거절, 안쪽 cache 넘김은 그린 자식(`DeferredPaintChildren`)을 따라 걸음, 지역 cache를 가진 지연 요소는 주인이 직접 그림, 시험 항목 보탬). 개정 7(2026-12-15 — UC2 구현 규칙: 지연은 요소 표시로 하위 트리째, 넣을 때 기하·상태를 복사하지 않고 풀 때 조상 사슬로 다시 구함, 풀기 clip은 없음, CacheRoot는 창 cache만 풀고 안쪽 cache의 주인이 지연 요소를 받는 목록에 넣음, UC2를 UC2a 그리기·UC2b hit로 나눔). 개정 6(2026-12-15 — UC1b 리뷰 반영: 겹친 cache의 예를 실제 경로(ShadowBox 마스크)로, 교차 없는 요소 수는 설정이 아니라 실제 clipping을 세고 장벽이면 세지 않음, OffscreenLayer가 늘 장벽인 것을 20.12절 의도한 차이로, 시험 항목 보탬). 개정 5(2026-12-15 — UC1b 설계 정정: "장벽만" 상자를 붙일 때 표시는 받는 쪽 장벽의 바깥 범위 값(장벽이 없으면 그대로), OffscreenLayer 장벽은 요소의 장벽 표시로 `GetEffectiveClipping`이 always를 돌려주게 하고 표면 캡처는 표면 전체 always clip으로 시작). 개정 4(2026-12-15 — UC1a 리뷰 반영: culling 끄기는 앱 전체 수가 아니라 요소마다 하위 트리 단위 교차 없는 요소 수로 판정). 개정 3(2026-12-15 — 재리뷰 반영: ShadowBox는 마스크 캡처에서만 장벽·지연 묶음이고 창 그리기·hit에서는 보통 요소, OffscreenLayer 안 지연은 창 목록으로 옮김(UE retainer), OffscreenLayer 표면 없는 경로도 always clip, hit culling은 교차 없는 요소가 없을 때만(Rocks 그리기에 culling이 없음), 상자 표시는 상태마다 물려주는 바깥 범위 값이고 `PushRecordedClip`은 기록 값을 그대로 옮김, 지연 요소 hit는 그리기와 같은 단계별 대기열, 전처리기 위치는 UE처럼 빈 칸을 허용하고 처리 중 등록을 미룸). 개정 2(2026-12-15 — 설계 리뷰 반영: hit 두 경로(`HitTestVisible` 재귀, `HitGrid` 기록·검사)의 clip 규칙과 자기·자식 비대칭, 기록 그리기 네 경로의 상자 표시, LocalPaintCache 옮김, 지연 그리기의 hit 등록, 전처리기 구간 안 위치 번호와 기존 사용처 구간, OnDemand 비교 단위). 개정 1(2026-12-15 — 47장 UP4c 판정에서 찾은 UT1 빈자리 셋의 설계). UC1–UC3 구현이 끝났고 9.1절 UT1 판정은 완료다.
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
- **OnDemand 비교 단위.** `GetDesiredSize()`(배치 때 캐시한 원하는 크기)와 배치 기하의 `size`를 비교한다. 둘 다 요소 로컬 배치 단위다 — DPI·앱 배율과 render 변환은 `Geometry`의 변환 쪽에 있어 들어가지 않는다. UE도 `GetDesiredSize()`와 `AllottedGeometry.GetLocalSize()`를 같은 로컬 단위로 비교한다(`SWidget.cpp` 1441–1448행). UE는 그릴 때 판정하지만 두 입력은 배치 뒤 바뀌지 않으므로, Rocks는 `Arrange`가 기하를 정할 때(`SetGeometry`) 한 번 판정해 저장한다(hit 두 경로가 그리기 전에도 같은 값을 쓴다).
- **API.**
  - `Element::SetClipping(ElementClipping)`·`GetClipping()`. 바꾸면 그리기 계획을 무효화하고 입력 경로가 바뀌었다고 알린다(hit 판정이 clip을 따른다). `OnDemand`로 바꾸거나 거기서 바꾸면 배치도 무효화한다(판정이 배치 때 정해진다).
  - `GetEffectiveClipping()`: 이 프레임에 실제로 쓰는 방식(`OnDemand`를 `ClipToBounds`·`Inherit` 중 하나로 푼 값). `ClipsToBounds()`는 그 값이 `Inherit`가 아닌지다. 그리기·hit·HitGrid는 이 둘만 쓴다.
  - `SetClipToBounds(bool)`은 줄임 setter로 남긴다(참 = `ClipToBounds`, 거짓 = `Inherit`). EditorFramework Shell 등 기존 호출은 그대로 둔다.
  - 46장 `WidgetClipping`(UiWidget 반사 열거)을 5종으로 넓힌다. 46장 비고의 "Rocks에 없는 기능" 문장을 지운다.

#### 48.2.2 그리기 clip 상태

- `PaintList::PushClip(geometry, ClipOptions{ intersect, always })`. 기본 옵션은 지금 동작(`intersect` 참, `always` 거짓)이다.
- `ClipState`에 셋을 더한다.
  - `always`: 이 상태가 장벽인가.
  - 장벽(`ClipRegion` — 사각형·zone 범위·빈 여부)과 "장벽 있음": 이 상태에서 본 가장 가까운 장벽 상태의 값이다. 상태마다 푼 값을 들고 있으므로 교차 없는 push가 stack을 거슬러 찾지 않는다.
  - 바깥 범위(`outerBarrierOnly`): 이 상태 아래 상자를 다른 목록에 붙일 때 받는 쪽 clip을 다 입힐지, 받는 쪽 장벽만 입힐지다(48.2.3절). 장벽 상태도 자기 바깥 범위 값을 장벽 값과 함께 든다.
- push 규칙: `intersect`가 참이면 지금과 같다(앞 상태와 교차, 축 정렬이 아니면 zone 목록). 거짓이면 앞 상태 대신 앞 상태의 장벽과 교차하고, 장벽이 없으면 자기 clip만 쓴다. 새 상태의 장벽은 `always`가 참이면 자기 결과, 아니면 앞 상태의 장벽을 물려받는다.
- 바깥 범위 규칙(UE `Clipping.cpp` 236–258행 — 교차 없는 clip은 장벽 위의 clip을 모두 건너뛴다): 교차 없는 push는 장벽이 있으면 그 장벽의 바깥 범위 값을, 없으면 "장벽만"을 갖는다. 그 밖의 push는 always여도 앞 상태의 값을 물려받는다(앞 상태가 없으면 "다 입힘").
- `PushRecordedClip(state, zones, barrierZones)`는 CacheRoot가 같은 기록 목록(`scratch_`)에서 꺼내 둔 상태를 같은 목록에 다시 쌓는다. 그래서 장벽·바깥 범위 값을 기록한 그대로 옮긴다. 장벽 zone은 자기 zone처럼 항목에 값으로 복사해 두고(목록 풀은 `Clear`·`Publish`마다 바뀐다) 인자로 넘긴다.
- 축 정렬이 아닌 clip(zone 목록)도 같은 규칙이다. 장벽이 zone 목록이면 교차 없는 상태는 장벽 zone 목록을 물려받거나(축 정렬) 그 뒤에 자기 zone을 붙인다.

#### 48.2.3 기록 그리기 경로의 상자 표시

기록한 상자를 다른 목록에 붙이는 경로는 넷이다: CacheRoot 조립(`CacheRoot.cpp` 기록·`PushRecordedClip`), Element `LocalPaintCache`(`Element.cpp` 548–571행 `TryAppendRecorded`), `OffscreenLayer` 표면 캡처(`OffscreenLayer.cpp` 387행), `ShadowBox` 마스크 캡처(`ShadowBox.cpp` 325·380행). 모두 `PaintList::TryAppendRecorded`·`AppendRecorded`를 거치며, 지금은 붙이는 쪽의 현재 clip과 늘 교차한다. 교차 없는 clip 아래 상자는 그러면 안 된다.

- **표시.** `PaintBox`에 바깥 범위(`outerBarrierOnly`)를 둔다. 상자를 기록할 때 현재 상태의 값을 가져간다(상태가 없으면 "다 입힘"). 예: 기록 안에 교차 없는 W → always K → T가 있으면 T의 값은 K가 W에게서 물려받은 "장벽만"이다. 그래서 받는 쪽의 보통 clip(스크롤 목록 등)은 입히지 않는다(UE 결과 = 바깥 장벽 ∩ W ∩ K).
- **붙이기.** `AppendRecorded`는 "다 입힘" 상자를 지금처럼 받는 쪽 현재 clip과 교차하고, 표시를 받는 쪽 현재 상태의 바깥 범위 값으로 바꾼다. "장벽만" 상자는 받는 쪽 현재 상태의 장벽과만 교차하고, 표시를 그 장벽의 바깥 범위 값으로 바꾼다. 받는 쪽에 장벽이 없으면 자르지 않고 "장벽만" 그대로 둔다(받는 목록이 다시 다른 목록에 붙어도 바깥 보통 clip을 입지 않는다 — 48.2.2절 교차 없는 push의 바깥 범위 규칙과 같다). 받는 쪽에 clip 상태가 없으면 표시도 그대로다. 그래서 겹친 cache(ShadowBox 마스크 — 자식 `contentCache_`의 상자가 clip 없는 `pending_`에 표시 그대로 붙고, 그 목록이 다시 마스크 목록에 붙는 경우)도 같은 규칙으로 이어진다. CacheRoot 기록 중에는 `LocalPaintCache`를 건너뛰므로(`Element.cpp` `!cache` 조건) 둘이 겹치지는 않는다. CacheRoot 조립은 상자를 다시 자르지 않고 옮기므로(`AppendBoxesWithPools`) 기록 때 표시가 그대로 남는다.
- **CacheRoot.** 항목마다 기록 때의 clip 상태(장벽·바깥 범위·장벽 zone 포함)를 저장해 다시 기록할 때 `PushRecordedClip`으로 옮긴다. 조립(`AppendClipped`)은 위 붙이기 규칙을 따른다.
- **OffscreenLayer는 장벽이다.** 내용은 표면(render target) 좌표로 기록되고 표면 밖은 그려지지 않으므로, 내용 기록은 표면 경계의 always clip으로 시작한다. 안의 교차 없는 clip은 표면 밖으로 나갈 수 없다(UE `SRetainerWidget`의 render target과 같다). 표면이 없어 자식을 창 목록에 바로 그리는 경로(`OffscreenLayer::PaintChildren`, `retained_` 없음)도 자기 기하로 always clip을 쌓아 같은 결과를 낸다. hit도 같다(48.2.4절).
  - 구현: `Element`에 장벽 표시(보호된 `SetClipBarrier(bool)`)를 둔다. 켜면 `GetEffectiveClipping()`이 설정(`GetClipping()`)과 관계없이 `ClipToBoundsAlways`다. 그래서 `Element::Paint`의 clip push(직접 경로 — 표면 경로에서는 합성 상자 하나를 자기 기하로 자른다)와 hit 두 경로가 한 값을 따른다. OffscreenLayer는 생성 때 켠다. 설정과 실제가 다를 수 있다: `GetClipping()`(Widget `clipping` 필드·Inspector)은 설정값이고, 교차 없는 요소 수(48.2.4절)는 실제 값을 센다 — 장벽이면 설정이 교차 없음이어도 세지 않는다. UE `SRetainerWidget`은 retained 렌더링이 꺼지면 보통 그리기로 돌아가(`SRetainerWidget.cpp` 640·693행) 경계가 없다. Rocks는 표면 유무와 관계없이 같은 결과를 내려고 늘 장벽이다(20.12절 의도한 차이).
  - 표면 캡처 기록(`RecordContent`)은 표면 전체(표면 좌표 원점에서 ceil(표면 사각형 크기 × 배율) 화소 — UiCore `SurfaceClipGeometry`)의 always clip을 쌓고 붙인다.
- **ShadowBox는 장벽이 아니다.** 자식은 창 목록에 직접 그려지고(`ReplacesContent()` 거짓) 표면은 그림자 마스크일 뿐이다. 마스크 캡처 기록만 표면 경계의 always clip(`SurfaceClipGeometry`)으로 시작한다(마스크 밖은 없다). 창 그리기와 hit에서는 보통 요소다(장벽 표시를 켜지 않는다).

#### 48.2.4 hit 판정

Rocks hit 판정은 그리기와 따로 도는 두 경로다. 둘 다 같은 규칙을 따른다.

- (a) `Element::HitTestVisible` 재귀(`Element.cpp` 1095–1110행). `Element::HitTest`와 Application의 커서 아래 요소 찾기(`Application.cpp` 189·771·907·1920·1958·1972·1985행)가 쓴다.
- (b) `HitGrid::Record`가 트리를 걸으며 항목·후보를 등록하고(`HitGrid.cpp` 99–155행), `HitGrid::Accepts`가 항목의 clip 사슬을 검사한다(198행부터). 포인터 라우팅과 기하 navigation(`FindNextFocusable`)이 쓴다.

규칙(UE와 같다 — `SWidget::Paint`는 자기를 hit grid에 넣은 뒤(1577행) 자기 clip을 push한다(1586행)):

- **자기와 자식의 비대칭.** 요소 자신은 들어온 clip(조상이 만든 clip)으로만 판정한다. 자기 clip은 자식에게만 걸린다. 그래서 교차 없는 요소 자신은 조상 clip 밖에서 맞지 않지만, 그 자식은 조상 clip 밖이어도(장벽 안이면) 맞는다.
- **자식에게 넘기는 clip.** `Inherit`는 들어온 clip과 장벽을 그대로, `ClipToBounds`는 들어온 clip ∩ 자기 clip 기하와 같은 장벽을, `ClipToBoundsAlways`는 들어온 clip ∩ 자기 clip 기하를 clip이자 장벽으로, `ClipToBoundsWithoutIntersecting`은 장벽 ∩ 자기 clip 기하(장벽 없으면 자기 clip 기하만)와 같은 장벽을 넘긴다.
- **clip 기하.** 자식에게 넘기는 clip은 그리기와 같은 `ClipGeometry()`를 쓴다(지금 hit는 `geometry_`를 써 `EditableText`처럼 clip 기하를 좁힌 요소에서 그리기와 어긋난다). 요소 자신의 판정 영역은 지금처럼 `geometry_`다.
- **OffscreenLayer.** 자기 기하를 always clip으로 넘긴다(48.2.3절). ShadowBox는 보통 요소다.
- (a)의 구현: 재귀가 "점이 들어온 clip 안인가"와 "점이 장벽 안인가" 둘을 들고 내려간다. 점이 장벽 밖이면 하위 트리를 버린다. 점이 자식에게 넘길 clip 밖이고 장벽 안이면, 교차 없는 요소가 하나라도 있을 때만 내려간다(없으면 지금처럼 버린다 — 그 아래에 맞을 요소가 없다). 그 사이 요소 자신은 맞지 않는다.
- (b)의 구현: `Record`가 들어온 clip과 장벽을 각각 사슬(머리 항목 번호와 culling용 창 좌표 경계 상자)로 들고 내려간다. 자르는 요소마다 후보 항목과 별개로 `ClipGeometry()` 기하의 clip 항목을 둔다. clip 항목의 사슬 부모는 교차 없는 요소면 장벽 사슬 머리, 그 밖은 들어온 clip 사슬 머리다. 자르는 요소의 clip 항목은 후보 여부와 관계없이 만든다(교차 없는 요소가 들어온 clip 밖·장벽 안이면 후보는 아니어도 자식 사슬이 이어져야 한다). 자식에게 넘기는 경계 상자는 교차 없는 요소면 장벽 상자 ∩ clip 기하 상자다. `Accepts`는 지금처럼 후보 항목의 사슬을 따라 각 clip 항목의 기하를 검사한다. 후보 등록은 지금처럼 들어온 clip과 겹칠 때만 한다.
- **culling.** Rocks 그리기에는 culling이 없다(`Element::PaintContents`는 보이는 자식을 다 그린다). 그래서 hit grid의 115행 culling(자르는 요소가 들어온 clip 밖이면 하위 트리를 등록하지 않음)은 그 요소의 하위 트리(자신 포함)에 교차 없는 요소가 없을 때만 한다. 있으면 자르는 요소가 들어온 clip 밖이어도 내려가서, 그 아래 교차 없는 자손이 그려진 자리(장벽 ∩ 자기)에서 맞게 한다. UE는 그릴 때 culling하지만(`SWidget.cpp` 2368–2391행, 교차 없는 자식 자신은 예외) 전역 무효화 빠른 경로에서는 culling하지 않으며(2350–2353행) 그때 그 손자는 그려지고 맞는다. Rocks는 그리기와 hit를 맞추는 쪽을 따른다(의도한 차이 — 20.12절에 적는다). 교차 없는 요소 수는 요소마다 하위 트리(자신 포함) 단위로 센다(`SetClipping`·자식 붙이기·떼기·감싸기 때 조상 사슬 갱신 — 보이기 묶음 수와 같은 방식). 앱 전체 수 하나로 하면 다른 창·떨어진 트리의 교차 없는 요소 하나가 모든 창의 culling을 끈다(UE culling 예외도 자식 하나 단위다 — `SWidget.cpp` 2386–2391행).

### 48.3 지연 그리기(UC2)

UE `FSlateWindowElementList::QueueDeferredPainting`·`PaintDeferred`(`DrawElements.cpp` 147–170행), `SWindow::PaintWindow`의 `BeginDeferredGroup`·`EndDeferredGroup`(`SWindow.cpp` 2126·2166·2175행), 묶음 경계 `SVirtualWindow`(77행)와 `SWidget::Paint`의 제자리 풀기(1769–1772행), retainer의 지연 옮김(`SRetainerWidget.cpp` 197행 `SetShouldResolveDeferred(false)`, `WidgetRenderer.cpp` 341–346·429–433행), 사용처 `SPopup`(`SPopup.cpp` 33행)과 `SMenuAnchor`의 창 안 메뉴(`ShouldDeferPaintingAfterWindowContent`, 294–297행)를 옮긴다.

- **기록.** `PaintList::QueueDeferredPaint(const Element& element)`. 지금 clip은 옮기지 않는다. 기하 인자는 두지 않는다 — Rocks 요소는 자기 `GetGeometry()`(창 좌표)로 그리고 표면 기록 공간은 목록의 기록 공간이 맡으므로, 다른 목록으로 옮겨도 창 좌표로 풀린다. 상속 그리기 상태(불투명도·전경색·부모 활성)도 넣을 때 복사하지 않고 풀 때 조상 사슬로 다시 구한다(아래 구현) — cache를 재사용하는 프레임에 조상 불투명도가 바뀌어도, 안쪽 cache에서 옮겨 와도 같은 값이다. UE는 넣을 때 `FWidgetStyle`을 복사하지만 매 프레임 다시 넣으므로 결과가 같다.
- **풀기.** 창 그리기가 끝날 때 지연 목록을 넣은 순서대로 그린다. 이때 clip 상태는 없고(창 표면 전체 — UE는 창 culling 사각형), layer는 그때까지 그린 최고 layer 다음이다(항목마다 다시 잰다). 지연 그리기 안에서 다시 지연하면 같은 풀기의 끝에 붙는다(UE는 목록 크기를 매 회 다시 읽는다). 넣은 요소는 같은 그리기 안에서만 유효하다 — 목록은 요소를 소유하지 않으므로 넣고 풀기 전에 트리를 바꾸지 않는다(그리기는 트리를 바꾸지 않는다). 풀기·그리기가 실패하면 지연 목록을 진입 때 길이로 되돌린다(다음 그리기에 옛 항목이 남지 않게).
- **두 단계.** 지연에는 내용 단계와 팝업 층 단계가 있다(`PaintDeferral::Content`·`Popup`). 풀기는 내용 항목을 먼저 다 풀고, 내용이 빌 때만 다음 팝업 층 하나를 푼다. 팝업 층을 풀다 들어온 내용 지연은 그 층 바로 뒤(다음 팝업 층 앞)에 풀린다. 그래서 팝업 층은 늘 창 내용의 지연 항목 위이고, 팝업 안의 지연 장식은 그 팝업 위·뒤 팝업(하위 메뉴) 아래다. UE는 창 안 메뉴(`SMenuAnchor`의 지연)도 넣은 순서 하나로 풀어, 메뉴보다 뒤에 넣은 지연 장식(뒤 형제, 지연 안의 지연)이 메뉴를 덮는다 — 의도한 차이로 20.12절에 적는다(UE 기본인 창 메뉴는 별도 OS 창이라 늘 위다 — Rocks가 이 결과에 맞춘다).
- **OffscreenLayer.** 표면 안에서 푸지 않는다. 내용 기록 중 지연한 항목은 기록 공간(표면 좌표)이 아니라 창 좌표 기하로 받는 목록의 지연 목록에 옮긴다. 캡처를 재사용하는 프레임에도 매 프레임 옮긴다(UE retainer: "지연 그리기는 render target이 아니라 주 renderer가 그린다 — 툴팁·팝업 메뉴").
- **ShadowBox.** 자식은 창 목록에 직접 그리므로 창 그리기의 지연은 보통대로 창 끝에서 풀린다. 마스크 캡처 기록 안의 지연은 마스크에 넣지 않고 버린다(같은 자식의 창 그리기가 이미 지연했다).
- **기록 그리기 경로.** 창 CacheRoot는 지연 요소를 창 끝 항목으로 기록해 재사용 프레임에도 그 항목이 남는다. 안쪽 cache(`LocalPaintCache`·내용 cache)는 지연을 기록에 넣지 않고, 주인이 기록을 붙일 때마다 자기 하위 트리의 지연 요소를 받는 목록에 넣는다(아래 구현). 그래서 cache가 재사용되는 프레임에도 지연 그리기는 매 그리기 창 끝에 남는다(UE도 캐시된 요소 목록과 별개로 `DeferredPaintList`를 창 끝에서 푼다).
- **hit 등록.** 지연한 요소는 그린 자리(창 내용 위)·그린 순서대로 맞아야 한다. 두 경로 모두 지연 요소의 하위 트리를 제자리에서 건너뛰고, 그리기와 같은 단계별 대기열로 다룬다: 루트 걸음에서 만난 지연 요소를 만난 순서대로, 그 걸음에서 만난 지연 요소를 그 뒤에 붙여 … 대기열이 빌 때까지(그리기 순서가 A, B, A 안의 A1이면 대기열도 A, B, A1이다).
  - (a) `Element::HitTest`의 진입(루트)이 먼저 위 대기열을 만들고 뒤에서부터(위부터) 시험한 뒤, 못 맞으면 보통 재귀를 한다. 대기열을 모으는 걸음은 보이지 않거나 `HitTestInvisible`인 조상에서 멈춘다(그 아래 지연 요소는 맞지 않는다 — UE `FPaintArgs`의 상속 hit 가능성). 루트가 붙어 있는 지연 요소 수를 세어(부착·떼기 때 갱신) 0이면 모으지 않는다.
  - (b) `HitGrid::Record`는 지연 요소를 만나면 대기열에 넣고, 루트 걸음이 끝난 뒤 넣은 순서대로 기록한다(그 걸음에서 만난 지연은 대기열 끝에 붙는다). 들어온 clip과 장벽은 창 수준이다. 조상이 `HitTestInvisible`이면 거기서 걸음이 멈춰 넣지 않는다.
  - 비활성 조상의 경로 자름은 지금처럼 부모 사슬을 따르므로(`CutAtDisabled`, `Element::HitTest`) 지연 요소에도 그대로 걸린다.
- **Element.** `DeferredBox`(UE `SPopup`): 자식 하나를 자기 자리에 배치하고 그리기는 지연 목록에 넣는다. 부모 clip·layer를 벗어나 창 맨 위에 그려야 하는 작은 장식(끌기 미리보기의 위치 표시, 잘리는 목록 안의 펼침 표시 등)에 쓴다.
- **구현(UC2a 그리기).**
  - `Element`에 지연 표시(공개 `SetPaintDeferral`·`IsPaintDeferred()` — 아래 리뷰 반영)를 둔다. 켠 요소는 자기 하위 트리째 지연된다(UE `SPopup`은 자식을 지연하고 자신은 그리지 않는다 — Rocks `DeferredBox`는 자기를 지연해 자기 불투명도·clip도 함께 옮긴다). 바꾸면 그리기 계획과 입력 경로를 무효화한다. 요소마다 하위 트리(자신 포함)의 지연 요소 수를 조상 사슬로 센다(교차 없는 요소 수와 같은 방식 — 붙이기·떼기·감싸기·표시 바꾸기).
  - `PaintSubtree`는 지연 요소를 그리지 않고 `QueueDeferredPaint`로 넣는다. 지금 풀고 있는 그 요소만 그린다(목록이 푸는 요소를 기억한다).
  - 상속 상태: 풀 때 그리기 진입 요소(창 루트)부터 지연 요소의 부모까지 조상 사슬을 내려가며 `PaintSubtree`와 같은 규칙으로 쌓는다 — 불투명도 곱, 비활성(부모 비활성 또는 자기 비활성), 전경색(`ResolveForeground`), volatile(조상 중 하나라도). 시작 값은 진입 때 목록의 값이다. 지연 요소가 진입 요소의 하위 트리가 아니면 계약 위반이라 InvalidArgument로 실패한다.
  - `Element::Paint`(창 그리기 진입)가 하위 트리를 그린 뒤 푼다. 진입 때 목록의 지연 수를 기억해 그 뒤에 들어온 항목만 풀고 지운다(UE `BeginDeferredGroup`의 시작 색인 — 다른 그리기 안에서 불려도 바깥 항목을 풀지 않는다). 풀다가 들어온 지연은 같은 순회 끝에 붙어 이어 풀린다.
  - CacheRoot: `SetResolvesDeferred(bool)`(기본 참 — 창 cache). 참이면 Rebuild가 루트 기록 뒤 같은 규칙으로 지연 요소를 기록해 항목 끝에 둔다. 지연 뿌리 항목은 부모 본문이 없고, Refresh·volatile 재계산이 상속 상태를 조상 사슬로 다시 구한다. 그래서 재사용 프레임에도 항목으로 남아 매 그리기에 있다. Refresh의 재기록 중 들어온 지연은 버린다(지연 집합은 그리기 계획이 바뀔 때만 바뀌고 그때는 Rebuild다). 거짓이면 기록 중 들어온 지연을 버린다. 값을 바꾸면 기록을 버린다.
  - 안쪽 cache(Element 지역 cache·CachePanel, OffscreenLayer·ShadowBox 내용 cache)는 거짓이다. 그 주인은 기록을 붙인 뒤(OffscreenLayer는 표면 합성을 그릴 때) 자기 하위 트리의 지연 요소를 받는 목록에 넣는다(보호된 `QueueDeferredDescendants` — 숨거나 접히지 않은 hit 자식을 순서대로 걸어 지연 요소에서 멈추고, 하위 트리 지연 수가 0인 가지는 건너뛴다). 그래서 캡처·지역 cache를 재사용하는 프레임에도 매 그리기에 옮겨진다. 표면이 없는 OffscreenLayer는 자식을 창 목록에 바로 그리므로 보통대로 들어간다. ShadowBox 마스크 캡처의 지연은 버리고, 창 그리기의 자식이 보통대로 넣는다.
  - `DeferredBox`(UiFramework Layout, `SizeBox` 파생)는 생성 때 지연 표시를 켠다.
- **구현(UC2a 리뷰 반영).**
  - 표시는 `enum class PaintDeferral : uint8 { None, Content, Popup }`과 공개 `SetPaintDeferral`·`GetPaintDeferral`(실제 단계)·`SetHostedPopupLayer`(팝업 층 호스트가 다른 요소에 켜므로 공개)다(`IsPaintDeferred`는 실제 단계가 None이 아닌지). `PaintList`는 단계마다 지연 목록을 따로 두고(`DeferredPaints`·`DeferredPopupLayers`) 진입 때 두 길이를 기억해 위 두 단계 순서로 푼다.
  - `PaintList::QueueDeferredPaint`는 지연 표시가 없는 요소를 InvalidArgument로 거절하고 원인을 로그에 남긴다(받으면 제자리와 창 끝에 두 번 그려진다).
  - 안쪽 cache 넘김(`QueueDeferredDescendants`)은 그린 자식을 따라 걷는다: 가상 `DeferredPaintChildren()`(기본 `PaintChildren()`). 표면을 가진 OffscreenLayer는 `PaintChildren()`이 비므로 `ActiveChildren()`을 돌려준다 — 지역 cache 안의 OffscreenLayer 아래 지연 요소도 한 번만 넘어간다(OffscreenLayer가 지역 기록에 넣은 것은 버려지고, 지역 cache 주인이 넣는다).
  - 지연을 풀지 않는 CacheRoot(안쪽 cache)는 Rebuild에서 루트를 "지금 푸는 요소"로 두고 그린다. 지역 cache를 가진 요소나 내용 cache 루트가 자기도 지연이면, 받는 목록에서 지연 여부가 이미 정해졌으므로 기록 안에서는 제자리로 그린다(그렇지 않으면 루트가 자기 기록에 들어가 버려져 내용이 빈다).
  - 팝업 층: `Overlay::AttachPopupLayer`가 붙인 층에 `SetHostedPopupLayer(true)`를 켠다. 실제 단계(`GetPaintDeferral`)는 이 표시가 켜지면 `Popup`, 아니면 자기 값이다 — 자기 값은 건드리지 않으므로 되돌릴 것이 없고(밖에서 쥔 층을 재사용하거나 붙어 있는 동안 자기 값을 바꿔도 낡은 값이 남지 않는다), 표시는 부모에서 떼이면(`RemoveChild`·부모 소멸) Element가 끈다. 표시가 켜진 층은 `WrapAttachedChild`로 감쌀 수 없다(`InvalidArgument` — 호스트 층 기록이 층을 직접 가리킨다). hit 대기열도 두 경로 모두(`Element::HitTestVisible`·`HitGrid::Update`) 같은 두 단계 순서로 만든다(팝업 층이 먼저 맞는다). 층을 범위로 한 hit(`HitGrid::Find(point, 층)`·`층->HitTest`)도 같다.
- **구현(UC2b hit).** 대기열을 모으는 진입은 `Element::HitTestVisible`(`HitTest`가 부른다)과 `HitGrid::Update`다. 지연 요소 자신은 hit clip 상태에 "지금 푸는 요소"를 실어 제자리 건너뛰기에서 뺀다. `HitGrid::Record`의 culling은 하위 트리 지연 수가 0일 때만 한다(그 아래 지연 요소는 clip 밖이어도 창 위에 그려진다). 대기열 요소의 clip과 장벽은 창 수준(없음)이다.
- **팝업 층과의 관계.** 메뉴·툴팁·콤보 목록은 지금처럼 팝업 층이다(창 안 별도 층 — 화면 영역·바깥 누름·초점 규칙이 층에 있다, 9.1절 UW7d). UE `SMenuAnchor`의 창 안 지연 방식은 Rocks `MenuAnchor`에 두지 않는다(같은 목적을 팝업 층이 이미 한다). 지연 그리기는 층 없이 그리기 순서만 바꾸는 가벼운 수단이다. 팝업 층은 호스트 Overlay의 맨 위 칸이지만 창 내용의 일부라, 지연 장식이 그 위를 덮지 않도록 팝업 층 자체를 `Popup` 단계로 지연한다(위 두 단계). 화면(`ScreenContainer`)의 Overlay가 받은 팝업 층도 같다 — 가려진 화면에 남은 닫지 않는 층(끌기 장식·오류 표지)은 위 화면 위에 보인다(UE 팝업이 별도 창인 것과 같은 결과).

### 48.4 전처리기 구간과 문자 입력(UC3)

UE `EInputPreProcessorType`(`SlateApplication.h` 189–208행), `FInputPreprocessorRegistrationKey`(222–236행), `InputPreProcessorsHelper::Add`·`AddInternal`·`Remove`(`SlateApplication.cpp` 7815–7895행)와 `IInputProcessor`(문자 처리기가 없다 — 키 누름·뗌·아날로그·포인터·휠·동작만)를 옮긴다.

- **구간과 위치.** UiFramework `enum class InputPreprocessorStage : uint8 { Overlay, PreEngine, Engine, PreEditor, Editor, PreGame, Game }`와 `struct InputPreprocessorKey { InputPreprocessorStage stage = Game; usize priority = IndexNone; }`(`UiFramework/Application/InputPreprocessorKey.h` — Rocks `IndexNone`은 `usize` 최댓값이라 UE `int32`의 음수 자리가 없다). `AddInputPreprocessor(preprocessor, key = {})`. 앞 구간이 먼저 본다. 구간마다 빈 칸을 허용하는 칸 목록을 두고 UE `AddInternal`과 같게 넣는다: `priority`가 `IndexNone`이면 끝에 붙이고, 칸 수 이상이면 칸 수를 `priority`로 늘린 뒤(빈 칸) 그 자리에 끼운다. 해제는 그 칸만 지우고 뒤를 당긴다(UE `TArray::Remove`). 빈 칸은 순회에서 건너뛴다. 예: 빈 구간에 A를 2로, B를 5로 넣고 C를 2로 넣으면 순서는 C, A, B다.
- **구현(UC3).** 칸은 `Application` 안 배열 하나에 구간 순서로 둔다(항목마다 구간을 든다). 빈 칸은 번호 0인 항목이다(등록 번호는 1부터). 넣기는 구간의 시작·끝을 찾아 위 규칙대로 빈 칸과 항목을 끼우며, 필요한 크기를 먼저 확보해 도중 실패로 반쯤 들어가지 않게 한다. 구간이 `Game` 밖이면 `InvalidArgument`, 위치가 `InputPreprocessorPriorityLimit`(1024) 이상이면 처리 중이든 아니든 등록 때 `InvalidArgument`(큰 위치가 빈 칸 할당을 터뜨리거나 미룬 등록이 할당에서 되풀이 실패하지 않게 — 20.12절 의도한 차이), 할당 실패는 그 오류다. 처리 중 등록은 대기 목록(실행 중인 delegate가 옮겨지지 않게 별도 배열)에 넣고, 순회가 끝나면 뺀 표시 항목을 지운 뒤 대기 목록을 등록 순서로 넣는다. 넣지 못하면(할당) 오류를 로그로 남기고 그 항목부터 대기 목록에 남겨 다음 사건 앞에서 다시 넣는다(돌려준 번호가 조용히 사라지지 않게). 처리 중이 아닌 등록도 대기 목록이 남아 있으면 먼저 넣어 보고, 그래도 남으면 그 뒤에 선다(등록 순서 유지).
- **중복 거절.** UE는 같은 처리기 객체를 두 번 등록하면 거절한다. Rocks는 delegate를 옮겨 받고 등록마다 새 번호를 돌려주므로 같은 등록을 두 번 할 길이 없다. 그래서 중복 검사는 두지 않는다(같은 함수를 두 번 등록하면 두 처리기다 — 의도한 차이로 20.12절에 적는다).
- **처리 중 등록·해제.** 지금 Rocks는 전처리기를 도는 중의 등록을 `Busy`로 거절하고(`ApplicationDiagnostics.cpp` 94–97행) 해제만 미룬다. UE처럼 등록도 미뤄 순회가 끝난 뒤 넣는다(`ProcessorsPendingAddition`, `SlateApplication.cpp` 7829–7836행). 미룬 등록의 번호는 바로 돌려주고, 넣기 전에 해제하면 넣지 않는다.
- **기존 사용처의 구간.**
  - EditorFramework 자동 저장의 입력 관찰(`EditorFrameworkModule.cpp` 876행 — 소비하지 않음): `Overlay`. 모든 입력을 다른 처리기보다 먼저 봐야 한다.
  - Element 트리 고르기(`ElementTreePicker.cpp` 41행 — 고르는 동안 누름을 소비): `Editor`.
  - 진단 강조(44장)와 UeParity 덤프의 `preprocessor`: `Game`(UE 덤프도 `RegisterInputPreProcessor` 기본 구간).
  - 두 EditorFramework 호출은 구간 인자 하나만 바꾼다. Strata 세션 담당 파일이므로 바꾼 뒤 알린다.
- **문자 입력.** 전처리기는 Text 이벤트와 IME 기록을 보지 않는다(UE `IInputProcessor`에 문자 처리기가 없다). `RouteKeyWithin`이 Text 사건이면 전처리기를 건너뛰고, IME 기록(`ProcessTextInput`)은 원래 키 경로를 거치지 않는다. `InputPreview::key`는 KeyDown·KeyUp뿐이다. 그래서 게임 구간 전처리기가 입력란에 치는 글자나 조합 중 글자를 가로챌 수 없다(3.8절 "문자 입력은 게임 구간이 소비하지 않는다"를 UE 방식대로 실현). 키 누름은 지금처럼 본다(UE와 같다 — 조합 중 OS가 보내는 키도 키로 온다).
- **UV3 장면.** 조합 중(`EditableText` 조합 상태) 게임 구간 전처리기가 Text·IME 기록을 받지 않고 키 누름만 받는 시험, 구간 순서·구간 안 위치(위 예의 빈 칸 장면)·처리 중 등록 시험.

### 48.5 시험(UV6 CPU)

- clip 5종(그리기): 같은 트리에서 방식마다 기록된 clip 상태(scissor·zone 목록·always·장벽), 교차 없는 clip이 조상 clip 밖으로 넓어지는지, always 조상 안에서는 막히는지, 회전한 always 장벽 아래 교차 없는 clip(zone), OnDemand의 넘침 판정(1 이하 넘침은 자르지 않음, 배율·render 변환은 판정에 들어가지 않음).
- clip 5종(기록 경로): CacheRoot 재사용 프레임과 부분 재기록(회전한 always 장벽 아래 교차 없는 clip 포함), `LocalPaintCache`, 겹친 cache, 기록 안 W → K → T가 받는 쪽 보통 clip을 입지 않는지, OffscreenLayer(표면 있음·없음) 안 교차 없는 clip이 막히는지, ShadowBox 아래 교차 없는 clip이 창 그리기에서 나가는지, `SurfaceClipGeometry`의 소수 크기·배율≠1, opacity≠1·받는 쪽 clip 없는 붙이기의 표시 보존, 같은 zone 목록을 가진 장벽만·다 입힘 상자가 연달아 올 때 zone이 갈리는지, 표면 있는 OffscreenLayer의 hit, 장벽 요소의 교차 없음 설정이 culling을 끄지 않는지.
- clip 5종(hit): 같은 점들을 `Element::HitTest`와 `HitGrid::Find` 둘로 판정해 결과가 같고 그리기 clip과 같은 영역인지 — 교차 없는 요소 자신은 조상 clip 밖에서 맞지 않고 자식은 맞음, always 장벽 밖은 맞지 않음, `ClipGeometry()`를 좁힌 요소의 자식, 들어온 clip 밖에서 잘린 자르는 요소 아래 교차 없는 손자는 그려진 자리에서 맞음, 기하 navigation(`FindNextFocusable`)이 교차 없는 자식으로 감, OnDemand 요소의 원하는 크기만 바꿔 다시 배치하면 그리기 clip과 두 hit 경로가 함께 바뀜, culling 판정이 하위 트리 단위인지(다른 트리의 교차 없는 요소가 이 트리의 culling을 끄지 않고, 붙이기·떼기·방식 바꾸기에 따라 켜지고 꺼짐).
- 지연 그리기: 부모 clip 밖까지 그려지는지, 창 내용 뒤 layer인지, 넣은 순서, 지연 안의 지연, 사라진 요소, CacheRoot·LocalPaintCache 재사용 프레임에도 그려지는지, OffscreenLayer 안 지연이 창 끝에서 창 좌표로 풀리는지(캡처 재사용 프레임 포함), hit가 두 경로 모두 창 내용 위이고 지연 안의 지연이 뒤 형제와 겹칠 때 그려진 쪽이 맞는지, `HitTestInvisible` 조상 아래 지연 요소는 맞지 않는지. 리뷰 반영: 지연 요소만 다시 기록하는 부분 재기록, 조상 volatile·전경색 바뀜, 최고 layer가 바뀌는 Rebuild, 겹친 지연 뿌리 표시, 루트 자신이 지연, 창 CacheRoot 아래 표면 있는 OffscreenLayer 항목만 다시 기록, 지역 cache 안 OffscreenLayer 안 지연 요소가 한 번만 넘어감, 지역 cache를 가진 지연 요소의 내용, 지연 아닌 요소 넣기 거절, 실패 뒤 지연 목록 되돌림, 팝업 층이 내용 지연 장식(뒤 형제·지연 안의 지연 포함) 위에 그려지고 먼저 맞음, 팝업 안의 지연 장식은 그 팝업 위·하위 메뉴 아래, 층을 떼면 팝업 층 표시가 꺼짐. UC2b 리뷰 반영: 조상 clip 완전히 밖의 지연 요소가 두 경로 모두 맞음(culling 우회), 루트 자신이 지연일 때 hit, 붙은 요소의 지연 표시를 바꾸면 hit grid가 따라감, 층을 범위로 한 hit의 두 경로가 같음, 부모가 사라지면 팝업 층 표시가 꺼짐, 기하 navigation(`FindNextFocusable`)이 조상 clip 밖 지연 요소로 감.
- 회전 render 변환·Overlay layer·batch 수는 지금 시험(UiCore `RotatedClip*`·`DrawBatch*`, UiFramework `HitGridFollowsOverlayPaintOrder`)이 덮는다.

### 48.6 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UC1a | `ElementClipping`·`SetClipping`·`GetEffectiveClipping`·`OnDemand` 판정, `PaintList::PushClip` 옵션·always·장벽·바깥 범위 값, CacheRoot 항목의 장벽 zone 복사, hit 두 경로 규칙과 culling, UP4b 시험 넓힘(아래) | 48.5절 clip 시험 중 그리기·hit 항목 통과 |
| UC1b | 기록 그리기 네 경로의 상자 표시·붙이기, OffscreenLayer 장벽(표면 있음·없음), ShadowBox 마스크 캡처 장벽, 46장 `WidgetClipping` 5종 | 48.5절 clip 시험 전부, UiWidget 반사 시험 |
| UC2a | 지연 그리기 기록·풀기·CacheRoot·안쪽 cache와 OffscreenLayer 옮김, `DeferredBox` | 48.5절 지연 그리기 시험 중 그리기 항목 |
| UC2b | hit 단계별 대기열(두 경로), 갤러리 Layout 탭 견본 | 48.5절 지연 그리기 시험 전부, 스냅샷 확인 |
| UC3 | 전처리기 구간·빈 칸 위치·처리 중 등록 미룸, 기존 사용처 구간, 전처리기가 Text·IME 기록을 보지 않음 | 48.4절 시험, UeParity 통과 |

- **UP4b 시험 넓힘(47장 리뷰).** `UiFramework_ParityRenderTransformRearrangesWithoutMeasure`가 결정 문장(기하·hit·그리기가 새 변환을 따름)을 다 확인하도록 `Element::HitTest`와 `HitGrid::Find`, 그리기 기록 상자 위치를 더한다.

순서는 UC1a → UC1b → UC2a → UC2b → UC3이다. 단계마다 리뷰어 하나가 확인한다. 셋이 끝나면 9.1절 UT1 판정을 완료로 고친다.
