## 52. 꼭짓점 픽셀 맞춤(PS)

- 상태: 개정 2(2026-12-17) — PS1 구현(Push·Pop을 RAII 범위 `PixelSnappingScope`로, 바꾸면 그리기 계획 무효화, 보관 표면·지역 cache 상속, Strata 톱니 사례). 개정 1 — 설계. UG1(51장) 다음, UG2 전에 구현한다(Strata 요청 순서 — 51.4절 단계 표는 그대로).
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
- Widget마다 `EWidgetPixelSnapping`(Inherit·Disabled·SnapToPixel)을 둔다. 그리는 동안 목록에 쌓고(`PushPixelSnappingMethod`) 자손이 받는다. 기본은 Inherit이고 창 뿌리는 SnapToPixel이다. Disabled는 "애니메이션·움직이는 표시"용이다. UMG `UWidget::PixelSnapping`이 같은 값을 노출한다.
- 요소별 처리(`ElementBatcher.cpp`):

| 요소 | 맞춤 | UE 위치 |
| --- | --- | --- |
| 상자·둥근 상자 | 맞춤(맞출 때 feathering 끔) | `AddBoxElements` 697·962·1065행 |
| 테두리 | 맞춤 | 399행 |
| 비트맵 글리프 | 맞춤 | 1473–1476행, `BuildShapedTextSequence` 3814–3817행 |
| 거리장 글리프 | 맞추지 않음("rounding has no benefit for distance field rendering but makes positioning worse") | 3806–3810행 |
| 선(AA·비AA) | 맞춤 | `AddLineElements` 2498·2543–2583행 |
| 스플라인 | 맞추지 않음("Pixel snapping with splines does not make sense") | 2102행 |
| 그라데이션·viewport·디버그 사각형 | 맞춤 | 464·475·440행 |
| custom verts | 맞추지 않음(정점이 이미 최종 좌표) | `AddCustomVerts` |

### 52.2 Rocks 설계

1. **맞춤 방식(UiCore `PixelSnapping.h`, UE `EWidgetPixelSnapping`).** `enum class PixelSnapping : uint8 { Inherit, Disabled, SnapToPixel }`.
   - `Element::SetPixelSnapping(PixelSnapping)`·`GetPixelSnapping()`. 기본 Inherit. 바뀌면 그리기 계획 무효화다(활성 상태와 같다 — `CacheRoot` 항목이 기록 때 값을 들고, 계획이 바뀌면 다시 만든다).
   - `PaintList`가 그리는 동안 현재 맞춤을 든다(뿌리 SnapToPixel — 전경색 상속과 같은 방식). `Element::PaintSubtree`가 Inherit가 아니면 들어갈 때 바꾸고 나올 때 되돌린다.
   - `PaintBox::pixelSnap`(bool)을 기록 때 현재 값으로 채운다. 기록하는 쪽이 일부 기록만 끄려면 범위 객체 `PaintList::PixelSnappingScope{list, PixelSnapping::Disabled}`를 쓴다(UE `PushPixelSnappingMethod`·`PopPixelSnappingMethod` — Rocks는 할당 없는 RAII 범위로 짝을 보장한다, `DisabledEffectExemption`과 같은 방식). Inherit 범위는 값을 바꾸지 않는다. `Clear`는 참으로 되돌린다.
   - 상속 경로: `Element::PaintSubtree`(자기 OnPaint부터), 지연 그리기(`InheritedPaint::pixelSnap` — 조상 사슬로 다시 구한다), 지역 cache·보관 표면(`CacheRoot::Update`의 `inheritedPixelSnap`, `OffscreenLayer`·`ShadowBox`가 OnPaint에서 본 값을 캡처 열쇠에 넣는다).
2. **꼭짓점 맞춤(`DrawBatch::Build`·`Update`의 `AppendVertices`).** `pixelSnap`이면 렌더 변환 뒤 꼭짓점 x·y를 `Floor(v + 0.5)`로 맞춘다(UE `RoundToFloat`). 위치만 바꾸고 uv·지역 상자·머티리얼 칸(지역 uv·픽셀 크기)은 그대로다 — 둥근 상자·선 셰이더는 uv로 모양을 그리므로 맞춘 사각형에 늘어난다(UE와 같다).
3. **요소별 처리.**
   - 상자·둥근 상자·테두리·9분할·그라데이션·이미지·비트맵 글리프·선: 맞춘다.
   - 거리장 글리프(`PaintDistanceField` mode가 None이 아님): 맞추지 않는다(UE와 같다).
   - 삼각형(`PaintBoxKind::Mesh` — 영역 채움): 맞추지 않는다(UE custom verts와 같다).
   - 흐림·유리(`UsesLocalBox` — BlurBackdrop·BlurToBuffer·Glass): 맞추지 않는다. 정점 색 칸에 지역 상자를 싣고 AA 여유로 넓히는 합성이라 맞추면 덮음 계산이 어긋난다. UE에 없는 요소다.
   - 곡선(스플라인을 잘게 나눈 선): 기록하는 쪽이 Disabled로 끈다(UE 스플라인과 같다). Rocks에는 스플라인 기록이 따로 없고 꺾은선으로 그리므로, 곡선을 그리는 부품(그래프 연결선 — NodeGraph·Strata GraphView, 차트 곡선)이 `PixelSnappingScope`(Disabled)로 감싼다.
4. **벡터 이미지 상자(Rocks 차이).** `Brush.vectorImage`를 래스터한 자리로 바꾼 Image 상자는 렌더 변환이 회전·기울기 없는 축 정렬이면 왼쪽 위 꼭짓점을 맞추고 크기를 래스터 화소 크기 그대로 둔다(텍셀 1:1). 회전·기울기가 있으면 다른 상자처럼 꼭짓점마다 맞춘다.
   - 이유: Rocks는 그릴 크기를 반올림해 래스터하므로(UE `FVectorCacheKey`는 버림) 꼭짓점마다 맞추면 사각형 폭이 래스터보다 1px 크거나 작을 수 있고, 그만큼 다시 표본해 흐려진다. Strata 실험이 이 방식으로 대칭·또렷함을 확인했다.
   - `PaintBox`에 래스터 화소 크기(`snapSize`, 0이면 없음)를 싣는다. 기록 때 이미 계산한 값이다(`PaintList` 벡터 brush 경로).
5. **보관 표면(`CacheRoot`·`RecordToTexture`).** 표면 안 기록의 렌더 변환은 표면 픽셀이므로 표면 픽셀로 맞춘다. 표면을 창에 합성하는 상자도 다른 상자처럼 맞춘다.
6. **바뀌지 않는 것.** Geometry·배치·hit test·clip·scissor는 그대로다(GPU 정점만 바뀐다). 증분 갱신(`Update`의 변경 범위 교체)은 같은 `AppendVertices`를 쓰므로 맞춤이 같다.
7. **Widget 층.** `Widget.pixelSnapping`(`WidgetPixelSnapping` 리플렉션 enum, 범주 Rendering, 표시 이름 "Pixel Snapping" — UE `UWidget::PixelSnapping`). Element를 만들 때와 바뀔 때 `SetPixelSnapping`으로 넘긴다.

### 52.3 시험

- UiCore `DrawBatch`:
  - 맞춤 켬: 위치 10.4·10.6이 10·11이 되고, 폭 2인 상자는 어디서나 2px이다. 폭 1.46(2 × 0.73)이면 위치에 따라 1px·2px(UE와 같음을 문서로 확인한다).
  - Disabled 문맥(Push·Pop과 Element 상속): 소수 위치 그대로.
  - 거리장 글리프·삼각형·흐림·유리: 소수 위치 그대로. 비트맵 글리프·선: 맞춤.
  - 벡터 이미지 상자: 축 정렬이면 왼쪽 위가 정수이고 크기가 래스터 크기(배율 0.73, 11 UI → 8px, 위치 x.5에서도 8px). 회전이면 꼭짓점마다 맞춤.
  - 맞춤해도 uv·머티리얼 칸이 같다. `Update` 부분 교체 결과가 `Build`와 같다.
- UiFramework: `Element::SetPixelSnapping`이 Paint를 무효화하고, 자손이 Inherit로 받으며, 가까운 조상의 값이 이긴다.
- UiWidget: `pixelSnapping` 저장·다시 읽기와 Element 전달.
- 화면: UiDemo 갤러리 스냅샷 기준을 다시 잡고(모든 장이 바뀐다) 직접 본다 — 벡터 아이콘 대칭, 축 막대 폭 셋이 같음, 글자 흐림 없음. 그래프 연결 곡선이 각지지 않음(Strata GraphView가 끈 뒤).
- Sandbox: world screen·쇼케이스 기준 영상은 UI 없이 찍어 그대로다. HUD self-test 통과.

### 52.4 벡터 입력 칸 축 막대 간격(사용자 확인)

- 지금: 막대가 칸 왼쪽 여백 3(`VectorInputBox.LabelPadding`)에서 폭 2로 그려져 5에서 끝나고, 글자는 테마 글자 여백 8에서 시작해 사이가 3이다. UE(`SVectorInputBox` LabelPadding 3 + NarrowDecorator 2, `SSpinBox` Inset 1 + TextPadding 7)도 3이다.
- 바꿈: 테마 metric `VectorInputBox.AxisBarTextGap`(기본 5)를 두고, `colorAxisLabels`일 때 성분 칸 글자 왼쪽 여백 = 막대 여백 + 막대 폭 + 간격으로 계산한다. 그래서 Inspector Vector·Rotator·Scale·Quat 값 편집기와 `TransformInputBox`가 함께 맞춰진다.
- UE와 다른 점이다(사용자 확인으로 넓힘). 42장 metric 표와 47.6절 차이 표에 적는다.
- 시험: 막대 끝과 글자 시작 사이가 metric 값이고, 밀도 단계를 바꿔도 공식이 유지된다.

### 52.5 단계

| 단계 | 내용 | 확인 |
| --- | --- | --- |
| PS1 | UiCore `PixelSnapping`·`PaintList` 상속·`PaintBox::pixelSnap`·`snapSize`, `DrawBatch` 맞춤과 요소별 예외, `Element::SetPixelSnapping` | UiCore·UiFramework 시험, UiDemo 스냅샷 다시 잡기·직접 확인 |
| PS2 | Widget `pixelSnapping`, `VectorInputBox.AxisBarTextGap`, 차트 곡선 Disabled | UiWidget·UiFramework 시험, 갤러리 확인 |

- PS1·PS2는 한 커밋으로 해도 된다(스냅샷 기준을 한 번만 바꾼다).

### 52.6 다른 세션

- Strata: 해시를 받으면 핀·벡터 칸 캡처를 다시 본다. GraphView 연결 곡선을 `PixelSnappingScope`(Disabled)로 감싼다. 핀 값 칸의 글자 여백 직접 값(`pinValueAxisTextPadding` 10·1·3·1)을 테마 계산(52.4절)으로 바꾼다.
- 렌더: 새 hook 없음(정점 좌표만 바뀐다). 알림 불필요.
