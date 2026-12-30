## 52. 꼭짓점 픽셀 맞춤(PS)

- 상태: 개정 6(2026-12-17) — 6887bbd0d 리뷰 반영: 맞춘 점이 겹쳐 생긴 길이 0 선분은 정사각 이음 판정 전에 지운다(남겨 두면 영 벡터가 가로로 판정돼 모서리가 두 번 칠해지거나 빈다), 맞춤이 꺼진 차트의 1px 비AA 선은 픽셀 경계에 걸려 래스터 규칙에 따라 한 줄이 칠해진다(UE Disabled와 같다). 개정 5(2026-12-17) — c54961791 리뷰 반영: 축 정렬 꺾은선이 수직으로 꺾이는 안쪽 점은 정사각 이음(들어오는 선분은 반 두께 늘이고 나가는 선분은 반 두께 줄여 모서리 픽셀을 한 번만 덮음), 차트·sparkline의 +0.5 px 오프셋을 지움(끝점 규칙이 그 오프셋을 1 px 밀었다 — 중심은 홀수 폭 규칙이 이미 맞춘다). 개정 4(2026-12-17) — 342952dd5 리뷰 반영: 맞춘 비AA 실선 폭은 정수 픽셀(최소 1, 홀수 폭은 픽셀 가운데 중심 — 개정 3의 "두께 1 LineList와 같음"은 배율 1에서만 맞았다), 비트맵 글리프 펜 맞춤도 Disabled를 따름, 배경 복사(CopyBackdrop)도 맞추지 않음을 적음, 비균등 배율에서 맞춤을 켜고 끌 때 선 폭이 다를 수 있음을 적음. 개정 3(2026-12-17) — 2ea8614c1 리뷰 반영: AA·대시 선은 맞추지 않음(UE `MakeLines`·`MakeDashedLines`), 그래서 곡선 Disabled 의무를 없앰, 텍스처 보관 표면은 뿌리 맞춤으로 시작(UE `FWidgetRenderer`), 벡터 래스터 크기 근거 정정(UE `IntPoint()`도 반올림), 의도한 차이를 47.6절 목록에 적음, 비AA 실선은 중심선 점을 맞춘 뒤 넓힘(UE 두께 1 LineList와 같은 결과, 그 밖의 두께는 의도한 차이). 개정 2 — PS1 세부(Push·Pop을 RAII 범위 `PixelSnappingScope`로, 바꾸면 그리기 계획 무효화, Strata 톱니 사례). 개정 1 — 설계. UG1(51장) 다음, UG2 전에 구현한다(Strata 요청 순서 — 51.4절 단계 표는 그대로).
- 배경:
  - Strata 요청(2026-12-16): 갤러리 그래프(배율 약 0.73)에서 11px 데이터 핀 SVG가 약 8px로 그려진다. 세로가 반 픽셀 어긋나 위아래 한 줄씩 흐리고 고리가 한쪽으로 찌그러져 보인다(사용자 지적 "좌측·우측 한 픽셀이 날아간 느낌").
  - Strata 실험: 창 좌표에서 최소 모서리를 반올림하고 크기를 래스터 크기로 맞추면 상하좌우 대칭이고 또렷하다. 원인은 벡터 brush를 `round(그릴 크기)`로 래스터한 뒤 소수 위치에 놓아 쌍선형 표본으로 흐려지는 것이다.
  - 같은 원인으로 벡터 입력 칸 축 막대(폭 2 UI)가 빨강은 2px, 초록·파랑은 1px로 보인다.
  - Strata 추가 사례(2026-12-17): Tool Parts 인스펙터 데모 PropertyGrid 톱니(16×16 벡터)가 검색 줄 Center 정렬로 y가 소수(약 0.45)라 세로로만 흐리다. 래스터 크기는 맞고 원점만 어긋난다 — 4항 벡터 이미지 상자 맞춤이 그대로 고친다.
  - 사용자 확인(2026-12-16): Inspector x·y·z 칸에서 "좌측 색상바랑 숫자랑 딱 붙어있네" — 막대와 글자 사이를 3에서 5로 넓힌다(52.4절).
- 근거: UE 5.8 `SlateCore` — `RenderingCommon.h` 170행(`ESlateVertexRounding`)·360–372행(`FSlateVertex::InitCommon` — 변환 뒤 `RoundToFloat`), `ElementBatcher.cpp`(아래 표), `Widgets/WidgetPixelSnapping.h` 14–24행, `SWidget.cpp` 1297·1589–1593행, UMG `Widget.h` 445·613행.

### 52.1 UE 규칙

- 그리기 요소마다 픽셀 맞춤 여부가 있다(`FSlateDrawElement::IsPixelSnapped` — `ESlateDrawEffect::NoPixelSnapping`이 없으면 참).
- 맞춤은 꼭짓점마다 렌더 변환(창 픽셀) 뒤 x·y를 따로 `RoundToFloat`(가장 가까운 정수, .5는 올림)하는 것이다. 크기를 따로 맞추지 않는다 — 폭이 소수면 위치에 따라 1px 차이가 날 수 있다.
- Widget마다 `EWidgetPixelSnapping`(Inherit·Disabled·SnapToPixel)을 둔다. 그리는 동안 목록에 쌓고(`PushPixelSnappingMethod`) 자손이 받는다. 기본은 Inherit이고, 쌓인 값이 없으면 Inherit이며 Inherit은 맞춤이다(`DrawElements.cpp` 334행, `DrawElementTypes.cpp` 171–185행 — 결과적으로 창 뿌리는 맞춤). Disabled는 "애니메이션·움직이는 표시"용이다. UMG `UWidget::PixelSnapping`이 같은 값을 노출한다.
- 요소별 예외는 요소 단위 표지(`NoPixelSnapping`)라 바깥 SnapToPixel 범위가 다시 켜지 못한다(`DrawElementTypes.cpp` 178–182행).
- 요소별 처리(`ElementBatcher.cpp`·`DrawElementTypes.cpp`):

| 요소 | 맞춤 | UE 위치 |
| --- | --- | --- |
| 상자·둥근 상자 | 맞춤(맞출 때 feathering 끔 — `GSlateFeathering` 기본 0이라 기본 상태에서는 차이 없음, 36행) | `AddBoxElements` 697·962·1065행 |
| 테두리 | 맞춤 | 399행 |
| 비트맵 글리프 | 맞춤 | 1473–1476행, `BuildShapedTextSequence` 3814–3817행 |
| 거리장 글리프 | 맞추지 않음("rounding has no benefit for distance field rendering but makes positioning worse") | 3806–3810행 |
| 비AA 단색 선 | 맞춤 | `AddLineElements` 2498·2543–2583행 |
| AA 선 | 맞추지 않음("If the line is to be anti-aliased, we cannot reliably snap the generated vertices") | `DrawElementTypes.cpp` 648–653행(`MakeLines`가 `NoPixelSnapping`을 넣음) |
| 대시 선 | 맞추지 않음 | `DrawElementTypes.cpp` 676·735행(`MakeDashedLines` 두 오버로드) |
| 점별 색 선 | AA여도 맞춤(UE 안의 불일치) | `DrawElementTypes.cpp` 712–714행 |
| 스플라인 | 맞추지 않음("Pixel snapping with splines does not make sense") | 2102행 |
| 그라데이션·viewport·디버그 사각형 | 맞춤 | 464·475·440행 |
| custom verts | 맞추지 않음(정점이 이미 최종 좌표) | `AddCustomVerts` |

### 52.2 Rocks 설계

1. **맞춤 방식(UiCore `PixelSnapping.h`, UE `EWidgetPixelSnapping`).** `enum class PixelSnapping : uint8 { Inherit, Disabled, SnapToPixel }`.
   - `Element::SetPixelSnapping(PixelSnapping)`·`GetPixelSnapping()`. 기본 Inherit. 바뀌면 그리기 계획 무효화다(활성 상태와 같다 — `CacheRoot` 항목이 기록 때 값을 들고, 계획이 바뀌면 다시 만든다).
   - `PaintList`가 그리는 동안 현재 맞춤을 든다(뿌리 SnapToPixel — 전경색 상속과 같은 방식). `Element::PaintSubtree`가 Inherit가 아니면 들어갈 때 바꾸고 나올 때 되돌린다.
   - `PaintBox::pixelSnap`(bool)을 기록 때 현재 값으로 채우고, 아래 3항 요소별 예외는 기록 때 거짓으로 둔다(UE처럼 요소 단위 — 범위가 다시 켜지 못한다). `DrawBatch`는 이 값만 본다. 기록하는 쪽이 일부 기록만 끄려면 범위 객체 `PaintList::PixelSnappingScope{list, PixelSnapping::Disabled}`를 쓴다(UE `PushPixelSnappingMethod`·`PopPixelSnappingMethod` — Rocks는 할당 없는 RAII 범위로 짝을 보장한다, `DisabledEffectExemption`과 같은 방식). Inherit 범위는 값을 바꾸지 않는다. `Clear`는 참으로 되돌린다.
   - 상속 경로: `Element::PaintSubtree`(자기 OnPaint부터), 지연 그리기(`InheritedPaint::pixelSnap` — 조상 사슬로 다시 구한다), 창 좌표로 다시 붙이는 지역 cache(`CacheRoot::Update`의 `inheritedPixelSnap`). 텍스처 보관 표면은 물려받지 않는다(5항).
2. **꼭짓점 맞춤(`DrawBatch::Build`·`Update`의 `AppendVertices`).** `pixelSnap`이면 렌더 변환 뒤 꼭짓점 x·y를 `Floor(v + 0.5)`로 맞춘다(UE `RoundToFloat`). 위치만 바꾸고 uv·지역 상자·머티리얼 칸(지역 uv·픽셀 크기)은 그대로다 — 둥근 상자·선 셰이더는 uv로 모양을 그리므로 맞춘 사각형에 늘어난다(UE와 같다).
3. **요소별 처리.**
   - 상자·둥근 상자·테두리·9분할·그라데이션·이미지·비트맵 글리프·비AA 실선: 맞춘다.
   - 비AA 실선은 사각형 꼭짓점이 아니라 중심선 점을 창 픽셀에 맞춘 뒤 창 좌표에서 넓힌다(`LineBuilder`). 폭은 두께 × 변환 배율(√|det| — `LineStyle`의 균등 배율)을 반올림한 정수 픽셀이고 최소 1이다. 홀수 폭은 중심을 픽셀 가운데(`Floor(c) + 0.5`)에, 짝수 폭은 픽셀 경계(`Floor(c + 0.5)`)에 둔다. 꺾은선의 처음·끝 점은 그 선분이 축 정렬이면 길이 방향 좌표를 픽셀 경계에 둔다(끝이 픽셀 가운데에 걸리지 않게). 축 정렬 선분이 수직으로 꺾이는 안쪽 점은 정사각 이음이다: 들어오는 선분은 길이 방향으로 반 두께 늘여 모서리 픽셀을 끝까지 덮고, 나가는 선분은 같은 방향으로 반 두께 밀어 그 픽셀 바깥 경계에서 시작한다(모서리를 한 번만 덮어 반투명 선도 겹쳐 진해지지 않는다). 맞춘 뒤 같은 자리에 겹친 연속 점은 먼저 하나로 줄인다(색은 첫 점 것 — 개정 6). 그래서 축 정렬 선의 가장자리가 늘 정수에 온다: 두께 1은 배율 0.73·1·1.25 모두 정확히 1px이고(배율이 1보다 작아도 사라지지 않고, 1과 2 사이에서 2px이 되지 않으며, 가장자리가 픽셀 중심에 놓여 래스터 규칙에 기대지 않는다), 이미 픽셀 가운데(+0.5)에 놓은 1px 선은 제자리에 남는다. 차트·sparkline은 +0.5 px 오프셋 없이 그림 영역 좌표 그대로 넘긴다(개정 5 — 오프셋을 두면 끝점이 픽셀 경계로 반올림되며 1px 밀려 첫 열이 빠지고 그림 영역 밖 한 열을 덮었다).
   - UE와 다른 점(47.6절 목록): UE는 두께 1이면 하드웨어 LineList(늘 1px), 그 밖의 두께는 사각형 꼭짓점을 하나씩 맞춘다(`ElementBatcher.cpp` `AddLineElements`). 꼭짓점마다 맞추면 얇은 대각선 조각이 폭 0으로 접힐 수 있어 두께와 관계없이 중심선 방식으로 통일한다. UE 두께는 화면 픽셀이지만(`LocalHalfThickness = Thickness × 0.5 / Scale`) Rocks 두께는 지역 단위라 배율을 곱한다(`LineStyle`). 맞춘 선은 균등 배율 √|det|로 넓히고 맞추지 않은 선은 지역 공간에서 넓히므로, 비균등 배율·기울임에서는 맞춤을 켜고 끌 때 폭이 다를 수 있다(가로 2·세로 1 배율의 가로선: 맞춤 1.41 → 1px, 끔 1px). 그래서 `DrawBatch`는 선 정점을 다시 맞추지 않는다.
   - 비트맵 글리프의 펜 위치 맞춤(`RecordGlyphRun`·`RecordGlyphOutlineRun` — 축 정렬이면 왼쪽 위를 창 픽셀에, 다시 래스터한 배율이면 펜을 맞추고 정수 bearing)도 목록의 맞춤 값을 따른다. Disabled면 소수 위치 그대로다(UE는 글리프를 따로 반올림하지 않고 정점 Rounding만 쓴다 — `ElementBatcher.cpp` 1473–1476·3814–3817행). 채움과 외곽선이 같은 규칙이라 어긋나지 않는다(45.2절 6항).
   - 거리장 글리프(`PaintDistanceField` mode가 None이 아님): 맞추지 않는다(UE와 같다).
   - 삼각형(`PaintBoxKind::Mesh` — 영역 채움): 맞추지 않는다(UE custom verts와 같다).
   - 흐림·유리·배경 복사(`operation`이 Draw가 아닌 기록 — BlurBackdrop·BlurToBuffer·CopyBackdrop — 과 Glass): 맞추지 않는다. 맞춘 테두리 상자 옆에서 최대 0.5px 틈이 보일 수 있다(UiDemo 유리 장면에서 확인). 정점 색 칸에 지역 상자를 싣고 AA 여유로 넓히는 합성이라 맞추면 덮음 계산이 어긋난다. UE에 없는 요소다.
   - AA 선(`LineStyle::antialias`, 기본 참)·대시 선(`dashLength` ≥ `LineMinDashLength`): 맞추지 않는다(UE `MakeLines`·`MakeDashedLines`). 점별 색 AA 선도 맞추지 않는다 — UE는 점별 색 `MakeLines`만 AA여도 맞추지만(712–714행) 대각선·곡선 AA 가장자리가 찌그러지므로 "AA면 맞추지 않음"으로 통일한다(47.6절 목록).
   - 곡선: Rocks에는 스플라인 기록이 따로 없고 곡선은 AA 꺾은선이라 위 규칙으로 맞추지 않는다(UE 스플라인과 같은 결과). 그래서 곡선을 그리는 부품(그래프 연결선, 차트 곡선)은 따로 끌 필요가 없다. AA를 끈 곡선을 그리는 부품만 `PixelSnappingScope`(Disabled)로 감싼다.
4. **벡터 이미지 상자(Rocks 차이).** `Brush.vectorImage`를 래스터한 자리로 바꾼 Image 상자는 렌더 변환이 회전·기울기 없는 축 정렬이면 왼쪽 위 꼭짓점을 맞추고 크기를 래스터 화소 크기 그대로 둔다(텍셀 1:1). 회전·기울기가 있으면 다른 상자처럼 꼭짓점마다 맞춘다.
   - 이유: 래스터 크기는 그릴 크기를 반올림한 것이다(UE `FVectorCacheKey`도 `IntPoint()` — `Vector2D.h` 1216–1222행 `RoundToInt32` — 로 반올림해 크기가 같다). 꼭짓점마다 맞추면 사각형 폭이 래스터보다 1px 크거나 작을 수 있고, 그만큼 다시 표본해 흐려진다. UE에도 같은 흐림이 생긴다. Strata·사용자 지적으로 고치는 의도한 차이이고(47.6절 목록), Strata 실험이 이 방식으로 대칭·또렷함을 확인했다.
   - `PaintBox`에 래스터 화소 크기(`snapSize`, 0이면 없음)를 싣는다. 기록 때 이미 계산한 값이다(`PaintList` 벡터 brush 경로).
5. **보관 표면(`RecordToTexture`·`OffscreenLayer`·`ShadowBox`).** 표면 안 기록은 뿌리 맞춤(SnapToPixel)으로 시작해 표면 픽셀로 맞춘다 — 조상 값을 물려받지 않는다(UE `SRetainerWidget`이 `FWidgetRenderer::DrawInvalidationRoot`로 새 `FSlateWindowElementList`를 만들어 맞춤 스택이 빈다 — `SRetainerWidget.cpp` 574행, `WidgetRenderer.cpp` 약 312·392행). 표면 안 내용은 표면 좌표에서 움직이지 않고 애니메이션은 합성 상자가 받기 때문이다. 표면을 창에 합성하는 상자는 그 요소가 받은 값을 따른다. 캡처 열쇠에는 맞춤 값이 없다(바꿔도 다시 캡처하지 않는다).
6. **바뀌지 않는 것.** Geometry·배치·hit test·clip·scissor는 그대로다(GPU 정점만 바뀐다). 증분 갱신(`Update`의 변경 범위 교체)은 같은 `AppendVertices`를 쓰므로 맞춤이 같다.
7. **Widget 층.** `Widget.pixelSnapping`(`WidgetPixelSnapping` 리플렉션 enum, 범주 Rendering, 표시 이름 "Pixel Snapping" — UE `UWidget::PixelSnapping`). Element를 만들 때와 바뀔 때 `SetPixelSnapping`으로 넘긴다.

### 52.3 시험

- UiCore `DrawBatch`:
  - 맞춤 켬: 위치 10.4·10.6이 10·11이 되고, 폭 2인 상자는 어디서나 2px이다. 폭 1.46(2 × 0.73)이면 위치에 따라 1px·2px(UE와 같음을 문서로 확인한다).
  - Disabled 문맥(`PixelSnappingScope`와 Element 상속): 소수 위치 그대로.
  - 거리장 글리프·삼각형·흐림·유리·배경 복사·AA 선·대시 선: 소수 위치 그대로이고 SnapToPixel 범위도 다시 켜지 못한다. 비트맵 글리프·비AA 실선: 맞춤.
  - 비AA 실선 폭(개정 4): 두께 1은 배율 0.73·1·1.25의 가로·세로 모두 1px이고 가장자리가 정수다. 두께 2는 배율 0.73이면 1px, 1.25면 3px다. 픽셀 가운데에 놓은 1px 선은 제자리다(`UiCore_PixelSnappedLinesKeepWholePixelWidths`). 계단선은 선분 사각형이 정수 경계이고 서로 겹치지 않으며 넓이 합이 덮을 픽셀 수와 같다(정방향·역방향 — `UiCore_PixelSnappedStaircaseCoversCornersOnce`, 개정 5).
  - 비트맵 글리프(개정 4): Disabled 범위면 배율 1·다시 래스터한 배율 모두 소수 위치 그대로다(`UiCore_GlyphRunKeepsSubpixelPositionWhenSnappingIsDisabled`).
  - 벡터 이미지 상자: 축 정렬이면 왼쪽 위가 정수이고 크기가 래스터 크기(배율 0.73, 11 UI → 8px, 위치 x.5에서도 8px). 회전이면 꼭짓점마다 맞춤.
  - 맞춤해도 uv·머티리얼 칸이 같다. `Update` 부분 교체 결과가 `Build`와 같다.
- UiCore `Element`: `SetPixelSnapping`이 cache를 다시 만들게 하고, 자손이 Inherit로 받으며, 가까운 조상의 값이 이긴다. 지연 그리기도 조상 값을 받는다.
- UiFramework: Disabled 조상 아래 `OffscreenLayer` 표면 안 기록은 맞춤이다(5항).
- UiWidget: `pixelSnapping` 저장·다시 읽기와 Element 전달.
- 화면: UiDemo 갤러리 스냅샷 기준을 다시 잡고(모든 장이 바뀐다) 직접 본다 — 벡터 아이콘 대칭, 축 막대 폭 셋이 같음, 글자 흐림 없음. 그래프 연결 곡선·차트 곡선이 각지지 않음(AA 선 — 손대지 않아도).
- Sandbox: world screen·쇼케이스 기준 영상은 UI 없이 찍어 그대로다. HUD self-test 통과.

### 52.4 벡터 입력 칸 축 막대 간격(사용자 확인)

- 지금: 막대가 칸 왼쪽 여백 3(`VectorInputBox.LabelPadding`)에서 폭 2로 그려져 5에서 끝나고, 글자는 테마 글자 여백 8에서 시작해 사이가 3이다. UE(`SVectorInputBox` LabelPadding 3 + NarrowDecorator 2, `SSpinBox` Inset 1 + TextPadding 7)도 3이다.
- 바꿈: 테마 metric `VectorInputBox.AxisBarTextGap`(기본 5)를 두고, `colorAxisLabels`일 때 성분 칸 글자 왼쪽 여백 = 막대 여백 + 막대 폭 + 간격으로 계산한다. 그래서 Inspector Vector·Rotator·Scale·Quat 값 편집기와 `TransformInputBox`가 함께 맞춰진다.
- UE와 다른 점이다(사용자 확인으로 넓힘). 42장 metric 표(PS2 기록)와 47.6절 차이 표에 적는다.
- 구현: 글자 왼쪽 시작의 최소값을 받는 `SpinBox::SetLeadingInset`·`EditableTextBox::SetLeadingInset`과 둘에 함께 넘기는 `NumericEntryBox::SetFieldLeadingInset`을 둔다. 막대 폭은 공개 상수 `NumericNarrowColorLabelWidth`(2)다.
- 시험: 막대 끝과 글자 시작 사이가 metric 값이고, 밀도 단계를 바꿔도 공식이 유지된다.

### 52.5 단계

| 단계 | 내용 | 확인 |
| --- | --- | --- |
| PS1 | UiCore `PixelSnapping`·`PaintList` 상속·`PaintBox::pixelSnap`·`snapSize`, `DrawBatch` 맞춤과 요소별 예외, `Element::SetPixelSnapping` | UiCore·UiFramework 시험, UiDemo 스냅샷 다시 잡기·직접 확인 |
| PS2 | Widget `pixelSnapping`, `VectorInputBox.AxisBarTextGap` | UiWidget·UiFramework 시험, 갤러리 확인 |

- PS1·PS2는 한 커밋으로 해도 된다(스냅샷 기준을 한 번만 바꾼다).

### 52.6 다른 세션

- Strata: 해시를 받으면 핀·벡터 칸 캡처를 다시 본다. GraphView 연결 곡선은 AA 선이라 손대지 않는다(AA를 끈 곡선이 있을 때만 `PixelSnappingScope`(Disabled)). 핀 값 칸의 글자 여백 직접 값(`pinValueAxisTextPadding` 10·1·3·1)을 테마 계산(52.4절)으로 바꾼다.
- 렌더: 새 hook 없음(정점 좌표만 바뀐다). 알림 불필요.
