## 45. 글자 외곽선과 범용 그림자(TX-OL·SH)

- 상태: 개정 2(2026-12-11 — 교차검증 반영: UE 사실 정정, 외곽선 소유는 레이블 하나, 여백 올림·miter, 그리기 단계를 구간 전체에 걸쳐, 여백 공용 함수, 리치 텍스트 run 외곽선 거부, 그림자 원래 반경·CSS spread 반경, 조각 그리기 그림자 없음). 개정 1(2026-12-11 — 설계).
- 요청: 사용자 2026-12-11 — "글자에 드랍쉐도우, 아웃라인 적용 가능 여부", "전체 ui 요소에 범용적으로 드랍쉐도우 적용 가능 여부" 확인 뒤 "스펙부터 쓰고 순서대로 진행해".
- 순서: TX-OL 글자 외곽선 → SH-BOX 상자 그림자 → SH-SHAPE 모양 그림자(시작 때 45.6절에 상세를 더한다). 단계마다 리뷰어 하나.

### 45.1 확인한 사실

**UE 5.8**

- 글자 외곽선은 글꼴 지정의 일부다. `FFontOutlineSettings`(SlateFontInfo.h)는 `OutlineSize`(slate 단위, 0–1024), `bMiteredCorners`, `bSeparateFillAlpha`, `bApplyOutlineToDropShadows`, `OutlineMaterial`, `OutlineColor`(기본 검정)를 가진다. 글리프 cache 비교(`IsIdenticalToForCaching`)는 색·material을 뺀다.
- 그리기(ElementBatcher.cpp 1666–1688행):
  - 외곽선 글리프를 외곽선 색으로 먼저 그리고, 채움 글리프를 다음 층에 그린다.
  - 둘 다 `round(OutlineSize × FontScale)`만큼 오른쪽으로 민다.
  - 외곽선을 지원하지 않는 글리프는 외곽선 pass에서 공백처럼 건너뛴다(3463행). 채움은 그대로 그린다.
    - 지원 여부(`SupportsOutline`)는 `FT_IS_SCALABLE`이다(SlateFontRenderer.cpp 562행). 비트맵 strike(CBDT 색 글리프 포함)는 지원하지 않고, COLR 같은 scalable 색 글리프는 지원한다. Rocks `FontRaster`도 같다.
- 측정(SlateTextRun.cpp 33–43·71–77행):
  - run 폭에 양 끝 외곽선을 더한다.
  - 줄 높이에 외곽선 하나를 더하고 `GetBaseLine`에서 그만큼 뺀다. 그래서 기준선 아래 공간만 외곽선만큼 늘어나고, 위쪽은 늘지 않는다.
  - `OutlineSize`는 정수(int32)다.
- 그림자(SlateTextRun.cpp 150–190행):
  - `bApplyOutlineToDropShadows`가 거짓이면 그림자 글꼴의 외곽선 크기를 0으로 한다. 다만 그림자 색이 `OutlineColor`와 같으면 원래 셰이핑 결과를 그대로 쓴다(153행). 그래서 이 값이 거짓이어도 그림자에 외곽선이 생긴다.
  - 참이면 그림자도 외곽선 글리프와 채움 글리프를 둘 다 그린다.
  - 그림자 글꼴의 `OutlineColor`를 그림자 색으로 바꾸지만, 그리기 tint로는 원래 `OutlineColor`를 넘긴다. 그래서 그림자의 외곽선 부분이 외곽선 색으로 나온다(5.8의 실제 동작).
- 위젯 범용 그림자는 없다. Slate·UMG에서 그림자가 있는 것은 글자뿐이다. 그림자가 필요한 곳은 미리 그린 이미지를 쓴다.
  - 스크롤 상자: `Common/ScrollBoxShadow*`(14장)
  - Starship 스타일의 `BoxShadow`·`drawer-shadow` 이미지 brush
  - 메뉴 바탕(`Menu.Background`)은 그림자 없는 단색이다.

**Rocks 지금 상태**

- TextLayout은 외곽선 래스터를 이미 한다.
  - `GlyphOutline`(크기·mitered·separateFillAlpha)과 FreeType stroker 래스터, cache 키가 있다(글꼴 설계 6장).
  - 거리장 spread도 외곽선 크기를 반영한다.
- UI는 그 외곽선을 쓰지 않는다.
  - UI의 글리프 요청(`FontText.cpp` 243·298행)이 외곽선을 넘기지 않는다.
  - `FontStyle`(UE `FSlateFontInfo`의 UI 쪽)에 외곽선이 없다.
- 글자 그림자는 있다.
  - `TextLabel::SetParagraphStyle`의 offset·색이며, 같은 글리프를 그림자 색으로 한 번 더 그린다.
  - 여백은 문단 margin으로 잡는다. 줄 높이는 늘리지 않는다.
  - 흐림은 없다.
- 상자 모양은 `UiRoundedBox.rsf`가 거리장으로 그린다. 상수 `params.x`는 비어 있다(0).
- 임의 내용을 텍스처로 먼저 그리는 `OffscreenLayer`(41.14절)와 Dual Kawase 흐림 사슬(18.9절)이 있다.

### 45.2 TX-OL 글자 외곽선

1. **`FontOutline`**(UiCore `Styles/FontOutline.h`, UE `FFontOutlineSettings`)
   - 필드:
     - `size: float` — UI 단위, 배율 전, 0–`MaxFontOutlineSize`(1024 — UE ClampMax). 0이면 외곽선이 없다. UE는 정수지만 Rocks는 소수를 허용한다. 래스터는 `RoundHalfUp(size × 배율)` 화소다(FontRaster).
     - `mitered: bool`
     - `separateFillAlpha: bool`
     - `applyToDropShadows: bool`
     - `color: ColorRef` — 기본 `Specified` 검정.
   - `OutlineMaterial`은 뺀다. 글리프 머티리얼은 UI 머티리얼(41장)에서 글자 머티리얼을 열 때 함께 본다.
   - 같음 비교는 모든 필드로 한다. 래스터 키에 들어가는 것은 size·mitered·separateFillAlpha뿐이다(UE와 같다).
2. **`FontStyle::outline`.** 외곽선은 글꼴 지정에 둔다(UE와 같다). `TextStyle`도 이것을 그대로 가진다. 그래서 버튼·목록 같은 스타일이 외곽선을 지정할 수 있다.
   - 외곽선은 셰이핑 입력이 아니다. `BindText`는 typeface·size·letterSpacing이 같으면 외곽선만 바뀌어도 다시 셰이핑하지 않는다(UE `IsIdenticalToForCaching`처럼 캐시 비교에서 그리기 값을 뺀다).
3. **`TextLabel::SetOutline(const FontOutline&)`·`GetOutline()` — 외곽선의 주인은 레이블 하나다.**
   - 검증: size가 유한하지 않거나 0–1024 밖이면 InvalidArgument다. 색이 무효이면 InvalidArgument다.
   - 무효화: 여백(크기·모서리·그림자 적용)이 바뀌면 배치를 무효화한다. 색·채움 분리만 바뀌면 그리기만 무효화한다.
   - 묶인 글자(`BindText`)는 셰이핑에 성공한 뒤 쥔 양식의 외곽선을 레이블에 넣는다. `RefreshText`(언어 전환)·`SetTransformPolicy`도 같다.
   - 묶인 레이블에 `SetOutline`을 부르면 쥔 양식의 외곽선도 바꾼다. 그래야 언어 전환이 직접 넣은 값을 되돌리지 않는다.
   - `FontText::SetText(label, value, FontStyle)`는 글자만 바꾸고 외곽선은 건드리지 않는다. 크기만 받는 `TextShaper::Shape`가 외곽선 없는 양식으로 이 함수를 부르기 때문이다. 묶지 않은 레이블에 외곽선을 주려면 `SetOutline`을 부른다.
   - `SetShapedText`로 직접 넣은 글자도 외곽선을 바꾸지 않는다.
4. **배치 여백**
   - 외곽선 여백 o = ceil(size × k)다. k는 둥근 모서리면 1, 각진 모서리면 2다.
     - 각진 모서리는 FreeType miter 한계 2 때문에 뾰족한 꼭짓점에서 두께의 2배까지 나간다(FontRaster `DefaultMiterLimit`).
     - 올림은 소수 두께가 화소로 반올림되어 커지는 몫을 덮는다. 배율이 소수면 반 화소 안쪽(AA 가장자리)은 넘칠 수 있다.
   - 이 여백을 문단 margin의 네 변에 모두 더한다. 그림자 여백과는 변마다 큰 쪽을 쓴다. 그림자가 보일 때(지금 규칙 — 알파 > 0이고 offset ≠ 0) s를 그림자 offset, oS를 그림자 외곽선(`applyToDropShadows`면 o, 아니면 0)이라 하면:
     - 왼쪽 = max(o, oS − s.x)
     - 오른쪽 = max(o, oS + s.x)
     - 위 = max(o, oS − s.y)
     - 아래 = max(o, oS + s.y)
     - 각각 0보다 작으면 0이다.
   - 여백 계산은 공용 함수 하나(`InkMargin`)로 한다. 배치(`Reflow`), 재기(`MeasureText`), 말줄임 영역(`PlanElision`의 왼쪽·폭·아래)이 모두 같은 값을 쓴다.
   - UE와 다른 점:
     - UE는 위쪽 외곽선 자리를 따로 두지 않는다. Rocks는 잘라 그리는 부모 안에서 위쪽 외곽선이 잘리지 않게 위에도 둔다.
     - 줄 높이는 늘리지 않는다. 그림자와 같은 규칙이고, 줄 간격은 `lineHeightPercentage`로 정한다.
5. **래스터**
   - `GlyphResolver::Resolve(source, scale, outline)`에 `PaintGlyphOutline{size, mitered, separateFillAlpha}`(UiCore, 라이브러리 중립)를 더한다. 기본값은 외곽선 없음이다.
   - `FontText`는 이것을 `GlyphKey.outline`으로 옮긴다.
   - 외곽선을 지원하지 않는 글리프(`CachedGlyph::supportsOutline` 거짓)는 크기 0을 돌려준다. 그 글리프는 외곽선을 건너뛰고 채움만 그린다(UE와 같다).
   - 원본(`source.resolver`)이 없는 글리프(이미지·시험 글리프)도 외곽선이 없다.
6. **`PaintList::TryAddGlyphOutlineRun(geometry, glyphs, outline, color, layer)`**
   - 원본이 있는 글리프마다 외곽선 글리프를 resolve해서 그린다. 배율 1에서도 resolve한다. 채움은 배율 1이면 shaping 때 래스터한 글리프를 쓰지만, 외곽선 글리프는 미리 만들어 두지 않는다.
   - 배율 규칙은 채움 재래스터와 같다. 축 정렬 등배율이면 1/16 단위로 맞춘 배율로 래스터한다. 아니면 배율 1로 래스터해 늘려 그린다.
   - 자리도 채움 재래스터와 같다. 펜 위치를 창 화소에 맞추고 정수 bearing을 더한다.
   - 배율 1로 늘려 그리는 경우(등배율이 아님, 배율 8 넘음)는 채움과 외곽선이 각자 왼쪽 위를 화소에 맞춘다. 그래서 둘이 최대 1화소 어긋날 수 있다.
   - resolve가 실패하면 그 글리프의 외곽선만 건너뛴다. 조용히 넘기지 않는다.
     - 누계 `FetchAdd`가 0을 돌려준 첫 실패만 Warning 한 줄로 남긴다(오류 이름 포함, "이후 실패는 남기지 않음").
     - 모든 실패는 `PaintList::GlyphOutlineFailures()` 원자 누계로 센다. 시험은 이 누계의 차이로 단언한다(프로세스 전역이라 시험 순서와 무관하게).
   - 외곽선이 없는 글리프의 처리는 `GlyphOutlineMissing`으로 고른다. 글자 외곽선은 Skip(건너뜀)이다. 외곽선 그림자는 Fill이다(채움 글리프를 그림자 색 실루엣으로 — 9항).
7. **그리는 순서**(UE와 같다)
   - 그림자 → 외곽선 → 채움.
   - 구간별로 그리는 길(클러스터 색·바탕·선택이 있을 때)과 말줄임 길은 단계를 모든 줄·구간에 걸쳐 나눈다. 바탕·선택(전 구간) → 외곽선(전 구간) → 채움·밑줄·취소선(전 구간) 순이다.
     - 줄·구간마다 [바탕, 외곽선, 채움]을 그리면 다음 줄 외곽선이 윗줄 채움(내림 획)을 덮는다. 빠른 길과 모양이 달라져, 선택만 해도 글자가 바뀌어 보인다.
   - 말줄임 표지("…")는 이 레이블의 외곽선·그림자 규칙으로 그린다(UE는 같은 글꼴로 표지를 셰이핑한다). 표지의 글꼴 종류가 `ShapeEllipsis(fontSize)`라 다른 것은 기존 문제이고 이번 범위 밖이다.
8. **색**
   - 외곽선 색은 테마로 풀고, 레이블 색 알파는 곱하지 않는다(UE와 같다 — 위젯 tint만). `separateFillAlpha`의 목적이 채움만 반투명하게 하고 외곽선은 그대로 두는 것이기 때문이다. 요소 불투명도(render opacity·비활성)는 다른 상자처럼 `PaintList`가 곱한다.
   - 클러스터별 글자색(리치 텍스트 장식)은 외곽선 색을 바꾸지 않는다.
9. **외곽선 그림자**(`applyToDropShadows`)
   - 그림자 pass는 외곽선 글리프를 그림자 색으로 그린다. 외곽선 그림자도 한 색 실루엣이다. UE 5.8의 "그림자 외곽선이 외곽선 색"은 따르지 않는다.
   - 채움 글리프는 `separateFillAlpha`일 때만 더 그린다. 아니면 외곽선 글리프가 채움 영역을 이미 덮는다(FontRaster가 채움 칸을 255로 채운다 — UE와 같다). 둘 다 그리면 반투명 그림자가 채움 영역에서만 진해진다(UE는 둘 다 그린다).
   - 채움을 따로 그리지 않을 때 외곽선이 없는 글리프(비트맵 strike 등)는 채움 실루엣으로 그린다. 그래야 그 글리프만 그림자가 빠지지 않는다.
   - UE의 "그림자 색 = 외곽선 색이면 외곽선 그림자"라는 우연한 규칙은 따르지 않는다. `applyToDropShadows`만 본다.
10. **거리장 글자.** UI 글자는 지금 비트맵 모드다. 거리장 글자의 외곽선(UE `SdfFont` 셰이더 — 외곽선 em으로 거리 기준을 옮김)은 UI가 거리장 글자를 쓰는 단계에서 함께 한다. 이번 범위 밖이다.
11. **Widget 층.** `TextLayoutWidget::SetTextOutline(const FontOutline&)`과 ReadOnly 속성 다섯을 둔다. 그림자 속성과 같은 방식이며 `ids add --field`로 등록한다.
    - `outlineSize`
    - `outlineColor`(LinearColor)
    - `outlineMitered`
    - `outlineSeparateFillAlpha`
    - `outlineApplyToDropShadows`
12. **범위 밖.** 리치 텍스트 run마다 다른 외곽선, 편집 텍스트 외곽선의 커서·선택 표시 조정.
    - run 외곽선은 리치 텍스트 스타일 표에 글꼴 지정을 열 때 한다. 지금은 레이블 단위만 된다.
    - `TextShapeRun.font`·`ParagraphShapeOptions.defaultFont`는 `FontStyle`이라 외곽선을 실을 수 있다. 조용히 버리지 않는다. `FontText::ShapeRuns`는 보이는 외곽선이 든 run·기본 글꼴을 Unsupported로 거부한다. 레이블 전체 외곽선은 `SetOutline`으로 준다.
13. **시험**
    - UiCore: 외곽선 run의 resolve 인자, 지원하지 않는 글리프·원본 없는 글리프 건너뜀, 배율 1·확대·회전 자리, 실패 누계와 Warning 한 번.
    - UiFramework TextLabel: 네 변 여백과 그림자 결합, 무효화 종류, 그리는 순서(그림자·외곽선·채움 상자 순서와 색), 그림자 외곽선의 채움 생략, 글꼴 지정 셰이핑의 외곽선 적용.
    - UiWindowHost: `FontText`의 외곽선 키가 다른 cache 칸을 쓰는지.
    - 갤러리 Text 탭 "Outline" 행:
      - 외곽선 1·2·4, 각진·둥근 모서리
      - 투명 채움 + `separateFillAlpha`
      - 외곽선 그림자
      - UiDemo self-test 화소 검사로 글자 둘레에 외곽선 색이 있는지 본다.

### 45.3 SH-BOX 상자 그림자

1. **`BoxShadow`**(UiCore `Styles/BoxShadow.h` — UE에 없다, CSS `box-shadow`와 같은 뜻)
   - 필드:
     - `offset: Vec2`
     - `blur: float` — 흐림 반경, 0 이상, σ = blur / 2.
     - `spread: float` — 음수 허용.
     - `color: ColorRef` — 기본 투명 = 그림자 없음.
   - 테마로 푼 값은 `PaintBoxShadow{offset, blur, spread, LinearColor color}`다.
2. **`PaintList::TryAddBoxShadow(geometry, radii, shadow, layer)`**(radii는 원래 상자의 모서리 반경)
   - 그림자 상자: 요소 사각형을 offset만큼 옮기고 spread만큼 키운다.
   - 그림자 모서리 반경은 CSS Backgrounds 3의 spread 반경식을 따른다.
     - spread ≥ 0: r = 0이면 0으로 둔다(각진 모서리는 각진 채로). r ≥ spread면 r + spread다. 0 < r < spread면 r + spread × (1 + (r/spread − 1)³)다.
     - spread < 0: max(0, r + spread)다.
   - 그리는 사각형: 그림자 상자를 사방 ceil(3σ)만큼 넓힌다. UV는 그림자 상자 기준으로 0..1을 넘게 둔다. 잘라 그리기(clip)는 지금 둥근 상자처럼 UV를 비례해 줄인다.
   - 건너뛰는 경우: 색 알파가 0이거나 그림자 상자 크기가 0 이하이면 아무것도 기록하지 않는다. 오류가 아니다.
   - 오류: 유한하지 않은 값, 음수 blur는 InvalidArgument다.
   - 상속 불투명도는 색 알파에 곱한다.
3. **셰이더**(`UiRoundedBox.rsf` 그림자 모드)
   - `params.x` = σ > 0이면 그림자 모드다.
   - 덮임은 둥근 사각형 Gaussian의 해석식이다. x는 erf로 정확히 구하고 y는 ±3σ를 4점으로 적분한다(Evan Wallace "Fast Rounded Rectangle Shadows").
     - 원식은 반경이 하나다. 여기서는 y 표본마다 그 높이의 왼쪽·오른쪽 반경(위 반쪽은 왼쪽 위·오른쪽 위, 아래 반쪽은 왼쪽 아래·오른쪽 아래)으로 가로 구간을 구해, 네 반경이 다른 상자도 다룬다. y 4점 적분은 근사다(blur가 상자 높이만큼 크면 모서리 모양이 조금 무디다).
     - 그림자 반경은 그림자 상자 짧은 변의 절반을 넘지 않게 자른다(CSS와 같다). brush 채움은 UE처럼 반경을 자르지 않는다. 그래서 반경이 짧은 변의 절반보다 큰 brush(세로로 긴 알약 등)는 그림자 모서리가 brush 모서리와 조금 다르다.
   - blur 0은 σ = `MinBoxShadowSigma`(0.25 로컬 단위)로 그린다. 그러면 가장자리만 부드러운 단단한 그림자가 된다.
   - 원래 상자 안에는 그림자를 그리지 않는다(CSS와 같다). 반투명 패널·유리 아래에 그림자가 비치지 않게 하려는 것이다.
     - 원래 반경은 그림자 반경에서 되살릴 수 없다. 음수 spread로 0에 잘리면 원래 r을 모른다. 그래서 상수에 float4 하나(`shadowSource` = 원래 반경)를 더한다(64 → 80 byte).
     - 그림자 모드에서는 `outline` 상수 자리에 (offset.x, offset.y, spread, 0)을 싣는다.
     - 셰이더는 원래 상자(그림자 상자 로컬에서 offset만큼 거꾸로 옮기고 spread만큼 줄인 상자, 원래 반경)의 덮임을 구해 (1 − 덮임)을 곱한다. 덮임은 brush 채움과 같은 거리 함수(`RoundedBoxDistance`)·자르지 않은 반경·같은 경계 폭이라, 반투명 brush 가장자리와 어긋나지 않는다. 가장자리 화소에서 brush AA와 (1 − 덮임)이 겹쳐 생기는 옅은 줄은 브라우저와 같은 정도로 둔다.
   - 출력은 straight 알파다(지금과 같다).
   - 다른 둥근 길은 `params.x` = 0을 그대로 둔다. 머티리얼 둥근 상자(`UiMaterialPass`·`UiMaterial.rsf`)와 Checkerboard가 그렇다. 그림자 상자는 머티리얼·텍스처가 없는 단색 상자다.
4. **기록 값과 batch**
   - σ·offset·spread·원래 반경은 `PaintBox`의 별도 필드로 둔다(`shadowSigma`·`shadowOffset`·`shadowSpread`·`shadowSourceRadius`). `outlineColor`에 싣지 않는다. `TryAddBox`가 그 알파에 불투명도를 곱하기 때문이다. 셰이더 상수에서만 `outline` 자리에 싣는다.
   - `DrawBatch`의 둥근 상자 합치기(`sameRoundedBox`)와 `CacheRoot`의 정점만 갱신하는 비교에 새 필드를 더한다.
5. **`Brush`·`StyleBrush`의 `shadow`**
   - brush 전체를 그리는 `TryAddBrush`만 그림자를 먼저 그린다.
   - brush 기록이 실패하면 먼저 넣은 그림자도 걷는다. 벡터 brush는 resolver가 없으면(창·GPU 없는 기록) brush가 아무것도 그리지 않으므로 그림자도 넣지 않는다.
   - 조각 그리기 `TryAddBrushRegion`은 그림자를 그리지 않는다. `TryAddBrush`가 조각 그리기를 부르므로, 거기서도 그리면 두 번 그려진다. 진행 막대 채움처럼 조각만 그리는 곳에 전체 그림자가 나오는 것도 막는다.
   - 모양: 둥근 상자·알약은 그 반경, 다른 모드는 반경 0인 사각형이다. 이미지 brush의 투명 부분을 따르는 그림자는 SH-SHAPE 몫이다.
6. **`ShadowBox` 요소**(UiFramework `Effects/ShadowBox.h`)
   - 자식 하나를 둔다. Args는 `content`, `shadow: BoxShadow`, `cornerRadius: Vec4`, `common`이다.
   - 자기 사각형으로 그림자를 그리고 자식을 그린다. 아무 요소나 감싸면 그림자가 생긴다. 이것이 범용 경로다.
   - 원하는 크기는 자식과 같다. 그림자는 배치에 영향이 없다(CSS와 같다).
   - 그림자는 자기 경계 밖으로 나간다. 자기 경계로는 자르지 않지만, 자르는 부모 안에서는 잘린다. 요소 경계 크기의 보관 표면(`OffscreenLayer`) 안에서도 그 표면 경계에서 잘리므로, 그림자 범위만큼 여백을 두고 감싼다(SH-SHAPE 표면 여백과 같은 문제다).
   - 모양 종류 `ShadowShape{Box, Content}`를 두고, SH-BOX는 Box만 구현한다. Content는 SH-SHAPE에서 구현하며, 그 전에는 쓰면 InvalidArgument다.
7. **테마**
   - 높이 단계 상수를 `CoreStyles`에 둔다. 색은 지정 검정에 알파만 다르다.
     - `ShadowElevationLow`(0,1 · blur 3 · α 0.30)
     - `ShadowElevationMedium`(0,4 · blur 12 · α 0.35)
     - `ShadowElevationHigh`(0,8 · blur 24 · α 0.40)
   - 에디터 부품의 기본 겉모습은 바꾸지 않는다. UE 5.8 에디터는 평평하다(4.2절 기준선). 쓰는 곳은 갤러리 견본과 게임 UI 스타일이다.
8. **Widget 층.** `ShadowBox`를 감싸는 위젯은 UMG 대응이 없으니 SH-SHAPE 뒤 함께 정한다.
9. **시험**
   - UiCore: 그림자 상자·넓힌 사각형·UV·반경 계산, 건너뜀·오류, 불투명도.
   - DrawBatch: 그림자 값이 다르면 합치지 않는다.
   - UiRender: 상수 배치(σ·offset·spread).
   - UiFramework: `ShadowBox`의 크기·그리는 순서, Content면 InvalidArgument.
   - 갤러리 Effects 탭 "Box shadow" 행:
     - 높이 셋, spread, offset 0 색 그림자(빛남), 반투명 패널(원래 상자 안 생략 확인)
     - UiDemo self-test로 그림자 밝기가 가장자리에서 멀어질수록 줄어드는지, 반투명 패널 안에 그림자가 없는지 화소로 본다.

### 45.4 SH-SHAPE 모양 그림자(방향)

- `ShadowBox`의 `ShadowShape::Content`다. 자식 트리를 보관 표면으로 그린다(`OffscreenLayer`와 같은 `SurfaceRecorder` pass). 그 알파를 BQ1 Dual Kawase 사슬로 흐린 그림자 타깃을 만든다. 그림자 색·offset으로 합성한 뒤 자식을 그린다.
- 글자·아이콘·이미지·임의 조합의 실제 모양을 따른다. 글자를 감싸면 흐린 글자 그림자가 된다. 이것은 UE에 없다.
- 시작 때 확인할 것:
  - 보관 표면(창 배경이 아닌 렌더 타깃)을 원본으로 하는 흐림 pass
  - 흐림 범위만큼 표면을 넓히는 여백
  - DPI 배율
  - 보관 갱신 비용(자식이 바뀔 때만 다시 흐림)
  - 입력·배치는 실제 자식이 그대로 받음(41.14절과 같다)
- 상세는 SH-SHAPE 시작 때 45.6절에 쓴다.

### 45.5 단계와 상태

| 단계 | 내용 | 상태 |
|---|---|---|
| TX-OL | 45.2절 글자 외곽선 | 완료(2026-12-11, 92dc034b5) — 리뷰 반영 아래 기록 |
| SH-BOX | 45.3절 상자 그림자 | 완료(2026-12-11) — 리뷰 반영 아래 기록 |
| SH-SHAPE | 45.4절 모양 그림자(설계 → 구현) | 대기 |

TX-OL 구현 기록(2026-12-11):
- UiCore
  - `Styles/FontOutline.h`: `FontOutline`, `MaxFontOutlineSize`.
  - `FontStyle.outline`.
  - `GlyphResolver::Resolve`가 `PaintGlyphOutline`을 받는다.
  - `PaintList::TryAddGlyphOutlineRun`, `GlyphOutlineMissing`, `GlyphOutlineFailures`.
- UiWindowHost: `FontText::Resolve`가 외곽선 글리프를 래스터하고, 외곽선을 지원하지 않는 글꼴은 빈 결과를 낸다. `ShapeRuns`는 보이는 run 외곽선을 Unsupported로 거부한다.
- UiFramework
  - `TextLabel::SetOutline`·`GetOutline`, `InkMargin`(Reflow·MeasureText·PlanElision 공용).
  - 그리는 순서: 그림자 → 외곽선 → 채움, 단계마다 모든 줄을 돈다. 생략 표지도 같은 순서다.
- UiWidget: `TextLayoutWidget::SetTextOutline`과 속성 다섯(`outlineSize_`·`outlineColor_`·`outlineMitered_`·`outlineSeparateFillAlpha_`·`outlineApplyToDropShadows_`).
- 시험
  - UiCore: `GlyphSnapTests` 셋.
  - UiFramework: `TextLabelOutlineTests` 넷.
  - UiDemo self-test: `TextOutlineSelfTest`. 실제 FontText로 배율 1·2에서 외곽선 상자가 채움 상자보다 먼저, 더 크게 그려지는지 본다.
- 갤러리 Text 탭 행 넷: Outline, mitered, hollow, with shadow. 스냅샷으로 직접 확인했다.

TX-OL 리뷰 반영(2026-12-11, 리뷰어 하나):
1. 외곽선 여백이 그림자를 덮으면 그림자 offset만 바꿀 때 여백이 같아 다시 그리지 않았다. 이제 offset이 바뀌면 다시 그린다.
2. 채움 run과 외곽선 run의 배율 규칙이 달랐다. 1/16 단위로 맞춘 배율이 1이면(0.98 등) 채움은 늘려 그리고 외곽선은 창 원래 크기로 그려 고리가 어긋났다. 규칙을 `GlyphRasterScale` 하나로 묶고 허용 오차를 이름 있는 상수로 했다.
3. 외곽선 그림자(Fill)에서 resolve가 실패하면 그 글리프 그림자가 빠졌다. 이제 실패를 센 뒤 채움 실루엣으로 그린다.
4. `FontText::Resolve`는 외곽선 지원 여부를 셰이핑 때 cache에 든 배율 1 채움 칸에서 먼저 본다. 미지원 글리프를 외곽선 키로 래스터해 atlas 칸을 쓰고 버리지 않게 하려는 것이다.
5. `FontOutline` 색 주석과 `TextLabel::SetOutline` 주석을 개정 2에 맞췄다.
6. `FontStyle::SameShaping`을 두었다(UE `IsIdenticalToForCaching`). BindText 다시 셰이핑 판정이 이것을 쓴다.
7. BindText 실패 계약에 셰이핑 뒤 외곽선 재배치 실패의 상태를 적었다. 새 글자·묶음은 남고 외곽선은 이전 값이며, 다음 RefreshText가 다시 넣는다.
- 더한 시험
  - UiCore: 배율 0.98·1.03 일치, Fill 실패 실루엣.
  - UiFramework: 그림자 offset 다시 그리기, 말줄임 여백·표지 외곽선 단계, 묶인 레이블 외곽선(다시 셰이핑 없음·언어 전환 유지·복사·무효 거부).
  - UiWidget: `SetTextOutline` 테마 색 거부·요소 반영.
  - UiDemo self-test: ShapeRuns run·기본 글꼴 외곽선 Unsupported.
- FontText 단위 시험은 UiWindowHost가 TextLayoutBackend에 의존하지 않아 두지 않는다. 실제 글꼴 경로(외곽선 키가 다른 cache 칸인지)는 self-test가 본다.

SH-BOX 구현 기록(2026-12-11):
- UiCore
  - `Styles/BoxShadow.h`: `BoxShadow`·`PaintBoxShadow`, `MinBoxShadowSigma`(0.25)·`BoxShadowBlurPerSigma`(2)·`BoxShadowSigmaExtent`(3).
  - `PaintList::TryAddBoxShadow`, `TryAddBrush`가 brush 그림자를 먼저 그린다(실패하면 기록을 되돌린다).
  - `PaintBox`·`DrawCommand`의 `shadowSigma`·`shadowOffset`·`shadowSpread`·`shadowSourceRadius`, `sameRoundedBox`·`CacheRoot` 비교.
  - `Brush.shadow`·`StyleBrush.shadow`(`StyleBrush` 불투명도는 그림자에 곱하지 않는다 — 상속 불투명도는 `TryAddBox`가 곱한다).
  - `CoreStyles`의 `ShadowElevationLow`·`Medium`·`High`.
- UiRender
  - `UiRoundedBoxConstants.h`: 상수 구조체(80 byte)와 `MakeUiRoundedBoxConstants`. `UiLaneRenderer`·`DrawBatchRenderer`가 함께 쓴다.
  - `UiRoundedBox.rsf` 그림자 모드. 채움 길의 사분면 선택은 `QuadrantRadius(radii, uv − 0.5)`로 옮겼다(`step(uv, 0.5)`와 같은 값).
- UiFramework: `Effects/ShadowBox.h`(`ShadowShape{Box, Content}` — Content는 InvalidArgument).
- 시험
  - UiCore `BoxShadowTests` 다섯: 그림자 상자·넓힌 사각형·UV·반경·상수 값, CSS spread 반경식, 건너뜀·오류, brush 그림자 순서(조각 그리기 제외), 그림자 값이 다르면 명령을 나눔.
  - UiRender `UiRoundedBoxConstantsTests`: 채움·그림자 상수 배치.
  - UiFramework `ShadowBoxTests` 둘.
  - UiDemo self-test `BoxShadowSelfTest`(실패 종료 코드 298): 96 × 72 타깃에 원래 상자 (24, 12, 48, 24)·offset (0, 6)·blur 8을 그려 한 열을 읽는다. 원래 상자 안은 바탕과 같고(knockout), 그림자 상자 안 → 가장자리 → 바깥 → 3σ 밖 순으로 어두움이 줄어야 한다. 실측 어두움(0..255)은 안 0, 덮임 103, 가장자리 44, 바깥 7, 3σ 밖 0이다.
- 갤러리 Effects 탭 행 셋(`Gallery/ShadowRows.cpp`): "Box Shadow"(높이 셋), "Box Shadow (spread, glow)"(spread 3 테두리, 테마 강조색 glow, brush 그림자), "Box Shadow (translucent panel)"(반투명 판 아래 띠가 어두워지지 않음). 스냅샷으로 직접 확인했다.
- 셰이더 상수 모양이 바뀌어 GalleryContent를 다시 쿠킹했다. 낡은 쿠킹은 그림자를 단색 상자로 그려 self-test 298로 실패한다(셰이더 타입 집합은 그대로다).

SH-BOX 리뷰 반영(2026-12-11, 리뷰어 하나 — 높음·중간 없음, 낮음 여섯):
1. 반경이 서로 다른 상자에서 화소 사분면의 반경 하나를 y 적분 표본 전부에 썼다. 이제 표본마다 그 높이의 왼쪽·오른쪽 반경을 쓴다(45.3절 3항).
2. 원래 상자 비우기의 거리 함수가 brush 채움과 달라 모서리에서 반 화소쯤 어긋났다. 이제 brush와 같은 `RoundedBoxDistance`·자르지 않은 반경을 쓴다.
3. 반경이 짧은 변의 절반보다 큰 brush는 그림자 모서리가 다르다. brush는 UE처럼 자르지 않으므로 그대로 두고 45.3절 3항에 적었다.
4. 벡터 brush에 resolver가 없으면 brush 없이 그림자만 남았다. 이제 그림자도 넣지 않는다.
5. 보관 표면 안에서 그림자가 잘리는 것을 `ShadowBox` 주석과 45.3절 6항에 적었다.
6. 시험을 더했다.
   - UiCore `UiCore_BrushShadowRollsBackWithTheBrush`: resolver 실패 시 그림자 되돌림, resolver 없는 벡터 brush.
   - UiFramework `UiFramework_ShadowBoxRepaintsOnlyWhenItsValuesChange`: 같은 값은 다시 그리지 않음, offset·반경만 바꿔도 그리기 캐시 명령 상수가 새 값.
   - UiDemo self-test 두 번째 견본: offset (0, 10)·spread −4·blur 4. 원래 상자와 겹친 곳 0, 원래 상자 아래 126, 3σ 밖 0.
- 확인: UiCore 87·UiFramework 573·UiRender 54·UiWidget 79·UiWindowHost 26 통과, GalleryContent 다시 쿠킹 뒤 self-test 통과, Effects 스냅샷 직접 확인.
