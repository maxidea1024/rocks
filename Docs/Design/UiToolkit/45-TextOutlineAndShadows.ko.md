## 45. 글자 외곽선과 범용 그림자(TX-OL·SH)

- 상태: 개정 4(2026-12-11 — 45.7절 보관 표면 후속 SH-F1–F4). 개정 3(2026-12-11 — 45.6절 SH-SHAPE 상세 설계와 그 교차검증 반영: 내용을 대신하지 않는 표면, 마스크·흐린 결과 두 표면, layout 배율·해상도 상한, 이동만 한 프레임은 다시 캡처 안 함. 개정 2 — 교차검증 반영: UE 사실 정정, 외곽선 소유는 레이블 하나, 여백 올림·miter, 그리기 단계를 구간 전체에 걸쳐, 여백 공용 함수, 리치 텍스트 run 외곽선 거부, 그림자 원래 반경·CSS spread 반경, 조각 그리기 그림자 없음). 개정 1(2026-12-11 — 설계).
- 요청: 사용자 2026-12-11 — "글자에 드랍쉐도우, 아웃라인 적용 가능 여부", "전체 ui 요소에 범용적으로 드랍쉐도우 적용 가능 여부" 확인 뒤 "스펙부터 쓰고 순서대로 진행해".
- 순서: TX-OL 글자 외곽선 → SH-BOX 상자 그림자 → SH-SHAPE 모양 그림자(45.6절) → SH-W 위젯. 단계마다 리뷰어 하나. 이어서 45.7절 SH-F1 → SH-F2 → SH-F3 → SH-F4.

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
- 상세는 45.6절이다.

### 45.5 단계와 상태

| 단계 | 내용 | 상태 |
|---|---|---|
| TX-OL | 45.2절 글자 외곽선 | 완료(2026-12-11, 92dc034b5) — 리뷰 반영 아래 기록 |
| SH-BOX | 45.3절 상자 그림자 | 완료(2026-12-11) — 리뷰 반영 아래 기록 |
| SH-SHAPE | 45.6절 모양 그림자 | 끝(2026-12-11, 설계 개정 3·리뷰 반영) |
| SH-W | 45.6절 12항 `ShadowBoxWidget`(UiWidget) | 끝(2026-12-11, 리뷰 반영) |
| SH-F1 | 45.7절 OffscreenLayer 배율·물려받은 상태·테마 | 끝(2026-12-11, 리뷰 반영) |
| SH-F2 | 45.7절 표면 좌표 기록(회전 clip·소수 이동) | 대기 |
| SH-F3 | 45.7절 보관 형식 pipeline 묶음 | 대기 |
| SH-F4 | 45.7절 창 수준 회전 clip | 대기(SH-F3 뒤 상세 설계) |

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

### 45.6 SH-SHAPE 모양 그림자 상세 설계

#### 확인한 사실

- 보관 표면은 `SurfaceRecorder`가 만든다(`SurfaceRecorder.cpp` `Update`).
  - 크기는 요소 로컬 크기의 올림이고, 배율(DPI)을 넣지 않는다.
  - `RecordContent`는 요소 render 변환의 역을 곱해 요소 로컬 단위로 기록한다(`OffscreenLayer.cpp` `RecordContent`). 그래서 배율 2 창에서도 표면은 로컬 크기다.
  - `NeedsCapture`가 거짓이고 크기가 같으면 다시 캡처하지 않는다.
- `OffscreenLayer::NeedsCapture`는 `requested_ || frame % phaseCount_ == phase_`다. 기본(phaseCount 1)은 매 프레임 캡처한다(UE RetainerBox 위상).
- `CacheRoot::Revision`은 기록이 실제로 달라질 때만 오른다(`CacheRoot.cpp` 427행).
- 표면 pass는 `UiDrawBuffer`의 `UiSurfacePass`(Retained·Scene)이다. `UiLaneRenderer`·`LaneUiRenderer`·`NullUiRenderer`가 쌓인 순서대로 그린다.
- 배경 흐림(BQ1)의 Dual Kawase 사슬 `AddBlurChain`(`UiLaneRenderer.cpp`)은 원본 텍스처와 영역을 받는다. 원본이 창 배경일 필요는 없다. 계획은 `PlanBackdropBlur`(세기·커널 → 명시 다운샘플·사슬 σ, UE `SBackgroundBlur`)다.
- 텍스처 읽기 방식 `UiTextureSampling`은 Image·Mask(R 덮임률)·Premultiplied 셋이다. 보관 표면은 premultiplied라 알파가 곧 모양 덮임이다. 이 알파만 쓰는 셰이더는 아직 없다.

#### 결정(개정 3 — 설계 교차검증 반영, "(검증 n)"으로 적는다)

1. **모양과 값**(`ShadowShape::Content` — UE에 없다, CSS `filter: drop-shadow`)
   - 자식이 그린 알파(글자·아이콘·이미지·임의 조합)를 그림자 모양으로 쓴다. offset·blur(σ = blur / 2)·color는 Box와 같은 뜻이다.
   - spread는 drop-shadow에 없다. Content에서 spread ≠ 0은 InvalidArgument다(`SetShadow`, `SetShape`, `Construct` 모두 — 조용히 무시하지 않는다).
   - 원래 모양 안을 비우지 않는다(CSS drop-shadow와 같다). 반투명 자식 아래로 그림자가 비친다. 비우기가 필요하면 Box를 쓴다. API 주석에 적는다.
2. **내용을 대신하지 않는 표면**(검증 1)
   - `WidgetSurface`에 `bool ReplacesContent() const`(기본 참)를 더한다. 참인 표면(`OffscreenLayer`)은 자손이 그 표면을 통해서만 보인다. 그래서 `Discover`가 자손의 감싸는 표면(enclosing)으로 잡는다.
   - `ShadowBox`(Content)는 거짓이다. 자식은 창에 직접 그려지고, 표면은 그림자 마스크일 뿐이다. `Discover`는 거짓인 표면을 자손의 enclosing으로 잡지 않는다. 그래서 그림자 카드 안의 유리·배경 흐림(post buffer), viewport(장면), 안쪽 `OffscreenLayer`는 지금처럼 창 수준 표면으로 남는다.
   - 마스크 기록은 그 자손 상자들을 창에서 쓰는 텍스처째 복사한다. 자손 표면 pass가 먼저 쌓이므로(후위 순회) 순서가 맞다. 마스크에 쓰이는 것은 알파뿐이다.
   - 마스크 기록 안의 배경 흐림 명령은 마스크 pass의 바탕(투명)을 흐린다. 그 상자의 알파 모양은 그대로라 그림자 모양에는 영향이 없다.
3. **마스크 표면 사각형·배율·읽기 방식**
   - 표면 사각형은 로컬 (−pad, −pad)부터 크기 + 2 pad다. pad = ceil(3σ)라 흐림이 표면 경계에 닿지 않는다.
   - 배율은 요소 **layout** 변환의 축 길이(DPI·배치 배율)를 1/16 단위로 맞춘 값이다(검증 6). render 변환(팝업 확대 애니메이션 등)은 넣지 않는다. 애니메이션 동안 타깃을 매 프레임 다시 만들지 않으려는 것이다. 그래서 단단한 그림자(blur 0)도 배율 2 창에서 뭉개지지 않는다.
   - 해상도 상한(검증 6):
     - 흐림이 크면 마스크를 줄인다. 마스크 화소 σ(σ × 배율)가 `ShadowMaskSigmaPixels`(8)를 넘으면, 배율을 그만큼 낮춰 마스크 화소 σ를 8로 둔다(어차피 흐려 보이지 않는다).
     - 긴 변은 `ShadowMaskMaxPixels`(4096)를 넘지 않게 배율을 더 낮춘다(45.7절 SH-F1에서 이름 정리).
   - `WidgetSurface`에 가상 함수 넷을 더한다(2항 `ReplacesContent`와 함께). 기본값이면 지금 동작과 같다.
     - `Box2<float> SurfaceBounds(Vec2 elementSize) const`: 표면의 로컬 사각형이다. 기본 {0, elementSize}. recorder가 요소 크기를 넘긴다.
     - `float SurfaceScale() const`: 기본 1이다.
     - `UiTextureSampling SurfaceSampling() const`: 기본 Premultiplied다(검증 4). `ShadowBox`는 AlphaMask다.
     - `float SurfaceBlurSigma() const`: 표면 화소 단위 흐림 σ다. 기본 0(흐리지 않음)이다. `ShadowBox`는 σ × 배율이다(5항).
   - `SurfaceRecorder`는 이 사각형·배율로 타깃 크기(ceil(사각형 크기 × 배율))를, 읽기 방식으로 타깃을 정한다. `RecordContent`는 요소가 사각형 최소만큼 옮기고 배율을 곱해 기록한다.
   - `EnclosingCaptures`의 크기 판정(SurfaceRecorder.cpp:195)은 `ReplacesContent` 표면에만 쓰인다(2항). 그 판정도 `SurfaceBounds`·`SurfaceScale`로 바꾼다.
4. **다시 캡처**(검증 5)
   - 요소는 자식 전용 `CacheRoot`(mutable)와, 마지막으로 캡처한 로컬 기록(상자 목록)을 쥔다.
   - `NeedsCapture` 순서:
     1. 캐시를 갱신한다. 실패(할당 등)하면 참을 돌려 `RecordContent`가 같은 오류를 내게 한다(bool로 오류를 올릴 수 없다).
     2. Revision이 마지막 캡처 때와 같고 σ·사각형·배율·물려받은 상태(아래)도 같으면 거짓이다.
     3. Revision이 달라도, 로컬 좌표로 바꾼 기록이 마지막 캡처 기록과 같으면(요소가 이동·스크롤만 함) 거짓이다. 새 Revision만 기록한다. 그래서 스크롤 프레임마다 흐림 사슬을 돌지 않는다. 비교는 위치(표면 화소) 1/256·축 성분 1/65536 허용 오차로 한다(리뷰 반영). 창 좌표 기록을 역변환하면 스크롤 위치마다 1e-5 안팎으로 달라지기 때문이다. 창 화소에 맞추는 글리프는 소수 위치로 옮기면 맞춤 위치가 화소 단위로 바뀌어 다시 캡처한다(정수 화소 스크롤은 그대로다). 요소 기준 상대 기록은 13항 후속이다.
   - 마지막 캡처 Revision·기록은 `RecordContent`가 성공한 뒤에만 바꾼다. `NeedsCapture`는 한 프레임에 여러 번 불릴 수 있다.
   - 물려받은 전경색·비활성: `OnPaint`가 본 값(`PaintList`의 물려받은 전경색·`IsDisabledEffect`)을 mutable로 기록한다. 캐시 갱신에 그 값을 넘긴다. 값이 바뀌면 다시 캡처한다. 그래서 비활성 카드의 그림자도 창 글자처럼 옅다. 호스트는 `Record`를 `OnPaint`(paint cache 갱신)보다 먼저 부르므로 이 값은 한 프레임 늦다. 바뀐 프레임에는 옛 마스크가 한 번 보이고 다음 프레임에 다시 캡처된다(첫 캡처는 기본 테마·흰 전경색으로 하고 바로 다음 프레임에 맞춘다). `OffscreenLayer`의 같은 문제는 13항 후속이다.
   - 테마·벡터 brush·프레임 시각(구현 때 보탬): 자식 전용 캐시는 창 목록과 따로라, 넘기지 않으면 SVG 아이콘이 마스크에서 빠지고 테마 색이 기본 테마로 기록된다. 테마는 `OnPaint`가 본 것(포인터·revision)을, resolver·프레임 시각은 `RecordContent`의 출력 목록(recorder가 resolver를 준다) 것을 캐시에 넘긴다. Element 지역 캐시(`Element.cpp` Paint)와 같은 규칙이다. 테마·resolver가 바뀌면 캐시 전체를 다시 기록한다.
   - 마스크는 요소 경계 + 여백 사각형만 담는다. 경계 밖으로 넘친 자식 그림(넘치는 글자 등)에는 그림자가 없다. 갤러리 견본은 글자 칸을 글자보다 넓게 둔다.
   - 그림자 색·offset만 바뀌면 다시 캡처하지 않는다. 둘은 창 그리기 값이다.
   - 매 프레임 다시 그리는(volatile) 자식은 매 프레임 다시 흐린다(비용은 마스크 크기 비례 — 3항 상한).
5. **흐림 pass**(검증 2·3)
   - 표면은 둘이다: 마스크와 흐린 결과. 제자리 흐림은 하지 않는다.
   - `UiDrawBuffer::AddBlurPass(source, target, width, height, sigma)`와 `UiSurfacePassKind::Blur`를 더한다. source는 같은 묶음(아직 닫지 않은 pass)에 앞서 쌓인 Retained pass의 타깃이어야 한다. 아니면 InvalidArgument다(계약 위반). target은 source와 같은 크기다.
   - pass 종류는 셋이 된다. 종류를 이분법(Retained가 아니면 장면)으로 가르는 곳을 모두 switch로 바꾼다:
     - `UiDrawBuffer.cpp`, `UiFrameTypes.h`(`UiFramePass`에 source·sigma 칸), `LaneUiRenderer.cpp:687`, `UiLaneRenderer.cpp:1438–1470`(Blur pass가 장면 Clear pass가 되지 않게), `NullUiRenderer`, `RenderContractTests`.
   - 렌더러(`UiLaneRenderer`)
     - `AddBlurChain`의 원본을 {그래프 텍스처 | 외부 handle}로 일반화한다. 그래프 텍스처면 첫 pass가 `Texture(source, SrvGraphics)`를 선언한다. 마스크는 Retained pass가 RenderTarget으로 쓴 그래프 텍스처라, 선언이 있어야 RT → SRV 전이가 들어간다.
     - 사슬 중간 텍스처는 보관 타깃 형식(Rgba8Srgb)으로 만든다. blur pipeline은 보관 pass와 같은 묶음(창 형식 `format_` pipeline)을 쓴다. 보관 pass가 이미 그 묶음으로 Rgba8Srgb 타깃에 그리는 것과 같은 방식이다. 창 형식이 BGRA인 백엔드(Vulkan·D3D12 창)에서는 pipeline 형식과 타깃 형식이 달라진다. 기존 보관 pass와 같은 전제이며, 그 백엔드를 켤 때 보관·흐림 pipeline을 보관 형식으로 따로 만든다(13항 후속).
     - 마지막에 한 표본 Resample pass로 사슬 결과(다운샘플 크기)를 target(마스크 크기)에 쓴다. target은 `ImportTexture`로 들여와 RenderTarget으로 선언한다.
   - sigma는 마스크 화소 단위(σ × 3항 배율)이다. 계획은 `PlanBackdropBlur(width, height, sigma, AutoBackdropBlurKernel)`로, 배경 흐림과 같은 사슬이다.
   - 마스크 화소 σ가 사슬 하한(0.27) 이하이면 흐림 pass와 결과 표면이 없다. 요소가 받는 표면은 마스크다(blur 0 = 단단한 그림자). 사슬은 하한 0.27 초과 σ를 받지만 `PlanBackdropBlur`가 세기를 0.5 이상으로 올리므로(배경 흐림과 같은 UE 규칙) (0.27, 0.5] 구간은 σ 0.5로 흐린다. 마스크 화소 0.5 차이는 눈에 띄지 않아 따로 맞추지 않는다.
   - 오류: 크기 0, 빈 타깃, source = target, 유한하지 않거나 음수 sigma는 InvalidArgument다. 흐림 계획 실패는 Record 실패로 올린다(조용한 대체 금지). recorder 호출자가 `DiscardPending`한다.
6. **알파 마스크 읽기**(검증 4)
   - `UiTextureSampling::AlphaMask`를 더한다. 셰이더 `UiAlphaMaskPixel`은 (정점 rgb, 정점 a × 텍스처 a)를 낸다.
   - `ForSampling`(UiLaneRenderer.cpp:308–317)의 `default`를 지운다. 읽기 방식을 빠뜨리면 컴파일 경고·오류가 나게 해, Image로 조용히 넘어가지 않게 한다. pipeline 묶음 교체 목록, 생성 표, `Retire` 목록에 새 pipeline을 더한다. `DrawBatchRenderer`의 셰이더 표도 같다.
   - 엔진 셰이더 타입 집합이 하나 늘어난다. GalleryContent를 다시 쿠킹하고 peer에 공지한다(18.9절 5와 같다).
7. **그리기**(`OnPaint`, Content)
   - 표면이 있으면 먼저 `PaintBox`를 하나 기록한다.
     - geometry: 로컬 (사각형 최소 + offset), 사각형 크기.
     - resource: 요소가 받은 표면(흐린 결과, 흐림이 없으면 마스크).
     - color: 테마로 푼 그림자 색. 상속 불투명도는 `TryAddBox`가 곱한다.
     - uv: 타깃은 ceil(사각형 × 배율) 화소라 끝 열·행이 덜 찬다. uvEnd = (사각형 × 배율) / 타깃 화소로 찬 부분만 쓴다(리뷰 반영 — 늘려 그리면 화소 맞춤이 깨진다).
   - 화소 맞춤(검증 9): render 변환이 축 정렬(회전·기울임 없음)이면 그 상자의 창 좌표 원점을 정수 화소로 맞춘다. 마스크 화소와 창 화소가 1:1이면(배율이 같으면) 단단한 그림자 가장자리가 쌍선형 표본으로 반 화소 흐려지지 않는다.
   - 그다음 자식을 평소대로 그린다. 자식은 마스크와 창에 두 번 그려진다. 그래서 자식 화질·입력·배치는 그대로다. 마스크는 바뀔 때만 다시 그린다(4항).
   - 표면이 없으면(첫 프레임·recorder 없는 기록) 그림자 없이 자식만 그린다. `OffscreenLayer`의 null 표면과 같은 계약이다.
   - 그림자는 자기 경계 밖으로 나간다. 자르는 부모 안에서는 잘린다(Box와 같다).
8. **모양 바꾸기**(검증 7)
   - Box에서는 `GetWidgetSurface()`가 null이다. Box 그림자는 표면 항목이 아니다.
   - Box ↔ Content 전환은 `InvalidatePaintPlan`과 `InvalidatePaint`다. recorder는 Paint plan revision이 바뀔 때만 `Discover`한다(SurfaceRecorder.cpp `Record`). `InvalidatePaintPlan`은 부모 사슬의 plan revision만 올리고 다시 그리게 하지 않으므로 `InvalidatePaint`도 부른다.
   - `SetManagedSurface`는 handle이 바뀌면 `InvalidatePaint`를 부른다. 그림자 상자의 resource가 바뀌어 다시 그려야 한다. 표면 항목 집합은 그대로라 plan은 무효화하지 않는다.
   - σ가 바뀌어 사각형·흐림 여부가 바뀌면 recorder가 다음 `Update`에서 타깃 크기를 바꾸거나 결과 표면을 만들고 돌려준다.
9. **회전한 요소 안의 자르는 자식**(검증 8): `RecordContent`가 회전·자르기 조합을 만나면(`OffscreenLayer::RecordContent`와 같은 Unsupported 조건) 마스크를 비워 그림자를 생략한다. 원인 Warning을 요소당 한 번 남긴다. recorder 전체를 실패시키지 않는다. 회전 자르기 지원은 보관 표면 공통 후속이다(13항).
10. **중첩·수명**
    - 바깥 `OffscreenLayer` 안의 Content 그림자: 안쪽 표면부터 pass가 쌓인다. 바깥 기록은 그림자 상자를 `resource`째 복사한다. 바깥 표면 경계에서 잘리는 것은 45.3절 6항과 같다.
    - Content 그림자 안의 보관 표면(안쪽 `OffscreenLayer`·viewport·Content 그림자): 마스크는 그 표면 handle을 복사해 그리므로 안쪽이 같은 handle에 다시 그려도 그림자 요소 기록은 그대로다. recorder가 `Discover`에서 가장 가까운 조상 마스크 표면(내용을 대신하지 않는 보관 표면)을 기억한다. 안쪽 항목이 이번 프레임에 pass를 쌓으면 그 마스크도 `NeedsCapture`와 상관없이 다시 캡처한다(리뷰 반영). 매 프레임 그리는 장면을 담으면 마스크도 매 프레임 흐린다.
    - 버린 pass(리뷰 반영): `Record`가 실패하거나, 성공한 뒤 호출자가 `DiscardPending`하면 요소는 캡처했다고 아는데 타깃은 비어 있다. `Record` 실패 때는 recorder가, 호스트가 버릴 때는 호스트(`UiWindowSet`)가 `SurfaceRecorder::InvalidateCaptures`를 불러 다음 `Record`에서 보관 표면을 모두 다시 캡처한다.
    - 두 표면은 recorder가 만들고 돌려준다. 요소가 트리에서 떨어지거나 Box로 바뀌면 다음 Record가 돌려준다.
11. **시험**
    - UiCore
      - `UiDrawBuffer::AddBlurPass` 검증: 크기 0, 빈 타깃, source = target, 음수·NaN sigma, 앞에 source Retained pass 없음.
      - `SurfaceRecorder`(가짜 표면)
        - 사각형·배율로 정한 타깃 크기, 읽기 방식.
        - Retained 뒤 Blur 순서. 작은 σ면 Blur·결과 표면이 없다.
        - `NeedsCapture` 거짓이면 pass가 없다.
        - `ReplacesContent` 거짓 표면 아래의 post buffer·장면·보관 표면은 창 수준이다(enclosing이 아님 — 장면 pass가 매 프레임 쌓이고, 안쪽 보관 표면 갱신이 창 다시 그리기 신호를 낸다).
        - 모양 전환(Paint plan 무효) 뒤 Discover.
      - `NullUiRenderer`가 Blur pass를 센다.
    - UiRender(`LaneUiRendererTests` 방식)
      - Blur pass가 사슬과 결과 쓰기 pass를 넣고, 마스크 읽기를 SRV로 선언한다.
      - Blur pass가 장면 Clear pass로 처리되지 않는다.
      - 창 형식이 BGRA여도 사슬은 보관 형식이다.
      - AlphaMask 표면 명령이 알파 마스크 pipeline을 쓴다.
    - UiFramework `ShadowBox`(Content)
      - `GetWidgetSurface`(Box면 null), `ReplacesContent` 거짓, `SurfaceBounds`(−pad..크기+pad), `SurfaceScale`(layout 배율 1/16 단위, render 확대 애니메이션 무시, 흐림·크기 상한).
      - `RecordContent`가 자식을 pad만큼 옮겨 배율로 기록한다.
      - spread ≠ 0 거부.
      - `OnPaint`가 표면 상자를 자식보다 먼저 그리고, 축 정렬이면 원점이 정수 화소다.
      - `NeedsCapture`:
        - 색·offset 변경, 이동만 한 프레임, 같은 프레임 두 번째 호출이면 거짓이다.
        - blur·자식 변경, 비활성 전환이면 참이다.
      - 회전 + 자르는 자식은 그림자 생략과 Warning 한 번이다.
      - 유리·viewport·안쪽 OffscreenLayer를 품은 Content 그림자: 그 표면이 창 수준으로 그대로 동작한다.
    - UiDemo self-test: 실제 GPU로 둥근 판과 글자를 Content 그림자로 그린다.
      - 모양 밖 offset 쪽은 어둡고 멀어질수록 옅어지며, 3σ 밖은 바탕이다.
      - blur 0은 마스크 모양 그대로다(모서리 밖 바탕, 가장자리 화소 정렬).
      - 배율 2 대상에서도 같은 판정이다.
    - 갤러리 Effects 탭 "Shape Shadow" 행: 글자, SVG 아이콘, 겹친 조합(원 + 막대).
12. **Widget 층(SH-W)**: UMG 대응이 없으므로 `ShadowBoxWidget`(UiWidget, 자식 하나 패널)을 Rocks 위젯으로 둔다.
    - 속성: shadow 값(offset·blur·spread·color), cornerRadius, shape. 새 `ROCKS_PROPERTY`는 `ids add --field`로 등록한다.
    - `ApplyProperties`가 요소에 넣는다. 손으로 고친 애셋 값은 요소 상태와 상관없이 같은 규칙으로 읽는다(리뷰 반영 — 새 요소와 살아 있는 요소의 결과가 같게): 모르는 모양 값은 Box, Content의 spread는 0이다. 그래도 요소가 거부하는 값(무효 그림자·반경)은 요소의 이전 값이다. 잘못된 상태로 들어갈 때마다 Warning을 한 번 남긴다(값이 바로잡히면 다시 알릴 수 있다). 그림자 색은 지정 색만 받는다(TextLayoutWidget 외곽선과 같다 — 위젯은 값 색을 보관). 순서: Content로 갈 때는 그림자를 먼저, Box로 갈 때는 모양을 먼저 넣는다(spread 제약). shape는 uint8로 보관한다(inspector 범위 표시는 노출 때 후속).
13. **후속(이 단계 밖, 보관 표면 공통 — 45.7절 SH-F1–F3)**
    - `OffscreenLayer`도 `SurfaceScale`로 DPI 배율을 반영한다. 지금은 배율 2 창에서 보관 내용이 반 해상도다. 가상 함수는 이 단계에서 두므로 레이어가 배율만 돌려주면 된다.
    - `OffscreenLayer` 내용 기록에 물려받은 전경색·비활성을 넘긴다(4항과 같은 문제).
    - 보관 표면 안 회전 자르기 지원(9항).
    - `OffscreenLayer` 내용 기록에도 테마·벡터 brush resolver를 넘긴다(ShadowBox는 이 단계에서 넘긴다 — 4항).
    - 마스크를 요소 기준 상대 변환으로 기록한다(소수 위치 이동 때 글리프 맞춤으로 다시 캡처하지 않게 — 4항).
    - BGRA 창 백엔드용 보관 형식 pipeline 묶음(5항).

### 45.7 보관 표면 후속(SH-F) — 45.6절 13항

사용자 2026-12-11 "순서대로"로 13항 여섯 항목을 세 단계로 묶는다. 순서는 SH-F1 → SH-F2 → SH-F3이고, 창 수준 회전 clip(SH-F4)이 그 뒤다. 단계마다 리뷰어 하나.

#### 확인한 사실

- `OffscreenLayer::RecordContent`는 자식 전용 `CacheRoot`를 테마·resolver·물려받은 상태 없이 갱신한다. 그 뒤 창 좌표 기록에 요소 render 변환의 역을 곱해 붙인다(`OffscreenLayer.cpp` 327행). `SurfaceScale`은 기본 1이다.
  - 그래서 배율 2 창에서 보관 내용이 반 해상도로 기록되어 번진다.
  - 테마 색 자식은 기본 테마로, SVG 아이콘은 resolver가 없어 빠진다.
  - 비활성은 합성 상자가 비활성 목록에서 한 번 옅어진다(기록 안은 활성). 이 단계에서 비활성을 기록에 넣으면 합성에서 빼야 한다(리뷰 정정 — 4항).
- `OffscreenLayer::OnPaint`는 표면이 있을 때 자식을 그리지 않는다(`PaintChildren`이 비어 있다). `PaintSubtree`는 `OnPaint` 전에 목록의 전경색·비활성을 레이어 자신의 값으로 바꾼다. 그래서 `OnPaint`가 보는 값이 곧 자식이 물려받을 값이다(ShadowBox와 같다).
- `PaintList::PushClip`은 창 축에 평행하지 않은 render 변환을 Unsupported로 거부한다(`PaintList.cpp` 633행). 회전한 요소 안의 자르는 자식은 창에서도 그리기가 실패한다. 보관 표면은 창 좌표로 기록한 뒤 옮기므로 같은 거부를 받는다.
- 글리프 화소 맞춤은 `geometry.render`로 창 화소에 맞춘다(`PaintList.cpp` 119–157행). 보관 표면이 창 좌표로 기록하면 표면 화소가 아니라 창 화소에 맞춰진다. 그래서 요소가 소수 위치로 옮기면 기록이 달라진다(45.6절 4항).
- 창 형식: 지금 모든 호출자가 `RGBA8UnormSrgb`를 넘긴다(`StandaloneUiLaneProcessor.cpp` 31행). Vulkan 스왑체인도 RGBA sRGB 중간 이미지에 그린 뒤 blit한다(`VulkanSwapChain.cpp` 58–92행). 그러나 `UiLaneRenderer::Open`은 아무 형식이나 받는다. 보관·흐림 pass는 창 형식 pipeline으로 `SurfaceTargetFormat`(RGBA8 sRGB) 타깃에 그린다.

#### SH-F1 OffscreenLayer를 ShadowBox 규칙에 맞춤(13항 1·2·4)

1. **배율 공용화**
   - `WidgetSurface.h`에 `SurfaceScaleSteps`(16)·`MaxSurfacePixels`(16384)·`QuantizedSurfaceScale(const AffineTransform2D& layout)`·`LimitSurfaceScale(scale, bounds, maxPixels)`를 둔다. layout 변환 x축 길이를 1/16 단위로 맞추고 최소 1/16이다.
   - 상한(리뷰 반영): 보관 내용은 선명해야 하므로 데스크톱 장치가 보장하는 2D 텍스처 크기 16384다(5K 창 전체 레이어도 배율 2 그대로). 그림자 마스크는 흐리므로 `ShadowMaskMaxPixels`(4096)다. 장치 한계가 더 작으면 타깃 만들기가 실패해 Record 오류다(조용히 줄이지 않는다). 상한에 걸린 배율은 상한보다 반 화소 안쪽으로 둔다(실수 오차로 올림이 1 커지지 않게).
   - `ShadowBox`의 `ShadowMaskScaleSteps`·`MaxShadowMaskPixels`·`AxisScale`은 이것으로 바꾼다(이름 정리, 하위호환 없음). `ShadowMaskSigmaPixels`·`ShadowMaskMaxPixels`는 ShadowBox 전용이다.
   - `OffscreenLayer::SurfaceScale`은 `QuantizedSurfaceScale`을 `MaxSurfacePixels`로 제한한 값이다.
2. **기록**: `RecordContent`는 표면 변환 = 배율 × (요소 render 역)으로 기록을 옮긴다. clip 변환도 같은 변환을 쓴다.
3. **그리기**: 타깃이 ceil(크기 × 배율) 화소라 끝 열·행이 덜 찬다. `OnPaint`는 표면 상자와 effect 머티리얼 상자 모두 uvEnd = (크기 × 배율) / 타깃 화소로 그린다(ShadowBox 7항과 같다). effect 머티리얼의 TexCoord0·1도 그 범위이므로, 요소 위치로 효과를 계산하는 머티리얼(비네트·와이프)은 요소 로컬 0..1인 TexCoord4를 쓴다(API 주석).
4. **물려받은 상태와 테마·resolver·프레임 시각**
   - 테마(리뷰 반영): `UiHostServices`가 창 테마와 revision을 든다. Application이 테마 revision을 올릴 때마다(`ThemeChanged`) 넣는다. 보관 표면(OffscreenLayer·ShadowBox)은 `Element::FindTheme`으로 캡처 판정·기록 때마다 찾는다. 마지막 OnPaint 목록의 테마 주소를 들고 있으면, 레이어를 다른 창으로 옮긴 뒤 옛 창이 사라졌을 때 해제된 테마를 읽는다. 찾은 주소는 비교용으로만 둔다. 첫 캡처부터 창 테마다.
   - 열쇠와 자식 캐시는 같은 기준(테마 주소·revision)을 쓴다. 테마 값이 바뀌면 revision도 바뀐다(Application 계약).
   - 전경색·비활성: `OnPaint`가 본 값을 mutable로 기록해 `Update`에 넘긴다. 첫 캡처는 흰 전경색·활성이다. 값이 바뀌면 다음 프레임에 다시 캡처한다(한 프레임 늦다 — 45.6절 4항과 같다). 표면이 있으면 `OnPaint`는 자식을 그리지 않으므로, 상태는 레이어 `OnPaint`가 본 값뿐이다.
   - 비활성은 한 번만(리뷰 반영): 기록이 이미 비활성 효과를 받으므로 합성 상자(일반·머티리얼)는 `PaintList::DisabledEffectExemption` 안에서 넣는다. UE `SRetainerWidget`도 합성에 DisabledEffect를 넣지 않고 자식이 RT 안에서 한 번 받는다. ShadowBox Content의 그림자 상자도 같다(마스크가 비활성으로 기록된다).
   - resolver·프레임 시각은 `RecordContent`의 출력 목록 것이다.
5. **다시 캡처**: `NeedsCapture` = 요청 ∨ 위상 ∨ 캡처 열쇠(크기·배율·전경색·비활성·테마 주소·테마 revision)가 마지막 캡처와 다름. 마지막 캡처 열쇠는 `RecordContent`가 성공한 뒤에만 바꾼다. 위상(phaseCount > 1)으로 캡처를 건너뛰는 레이어도 상태가 바뀌면 다시 캡처한다.
6. **시험**
   - UiFramework(`OffscreenLayerTests` 새 파일)
     - layout 배율 1.25·2에서 `SurfaceScale`이 1/16 단위이고, `RecordContent` 기록이 그 배율로 커진다.
     - 긴 변 상한.
     - uvEnd(소수 크기).
     - 테마 색 자식이 창 테마(호스트 서비스)로 기록되고, 테마 revision이 바뀌면 위상과 상관없이 다시 캡처한다.
     - 벡터 brush resolver가 기록에 넘어간다.
     - 비활성 전환은 위상과 상관없이 다시 캡처하고, 기록 알파는 한 번 옅고 합성 상자 알파는 그대로다.
     - 회전한 레이어 안의 자르는 자식은 Unsupported다(SH-F2 전).
     - ShadowBox Content: 비활성이면 마스크 기록은 옅고 그림자 상자 알파는 그대로다.
   - UiDemo self-test(`SurfaceSelfTest`): 배율 2 대상에서 1 단위 폭 막대를 보관 표면으로 그린다. 창 화소 2열이 꽉 차야 한다(반 해상도면 번진다).

SH-F1 구현·리뷰 기록(2026-12-11, 리뷰어 하나 — 높음 하나·중간 셋·낮음 다섯):
1. (높음) 비활성 효과가 두 번 걸렸다. 기록이 물려받은 비활성으로 옅은데 합성 상자도 비활성 목록에서 0.45를 또 곱해 약 0.2가 되었다. 표면이 없는 첫 프레임과 알파가 달라 깜박였다. 합성 상자를 `DisabledEffectExemption` 안에서 넣는다(4항). 이미 push한 ShadowBox Content의 그림자 상자도 같은 문제라 함께 고쳤다.
2. (중간) 마지막 OnPaint 목록의 테마 주소를 들고 있어, 레이어를 다른 창으로 옮긴 뒤 옛 창이 사라지면 해제된 테마를 읽을 수 있었다. 테마를 `UiHostServices`에 두고 `Element::FindTheme`으로 그때마다 찾는다(4항). Application의 테마 revision 갱신은 `ThemeChanged` 하나로 모아 호스트에도 넣는다. 첫 캡처부터 창 테마라, 처음 구현 때 보탠 값 비교도 필요 없어졌다.
3. (중간) 캡처 열쇠는 테마 값, 자식 캐시는 주소·revision으로 기준이 달랐다. 둘 다 주소·revision으로 맞추고 "테마 값이 바뀌면 revision도 바뀐다"를 계약으로 적었다.
4. (중간) 긴 변 상한 4096은 선명해야 하는 보관 내용에 낮았다(5K 창 전체 레이어가 배율 1.6). 보관 내용 16384·그림자 마스크 4096으로 나눴다(1항).
5. (낮음) 상한에 걸린 배율을 다시 곱하면 실수 오차로 올림이 1 커질 수 있었다. 반 화소 안쪽으로 둔다.
6. (낮음) effect 머티리얼의 TexCoord0 범위가 찬 부분까지라 요소 위치 효과는 TexCoord4를 쓰라고 API 주석에 적었다(3항).
7. (낮음) 45.6절 3항의 옛 상수 이름을 고쳤다. 사실 1항의 비활성 서술을 정정했다.
8. (낮음) 시험을 더했다: 배율 1.25, 상한 올림, 회전 clip Unsupported, 테마 revision 다시 캡처, 비활성 합성 알파(OffscreenLayer·ShadowBox).
- 구현 때 고친 것: 첫 구현이 `RecordContent` 성공 끝에서 캡처 열쇠를 기록하지 않아 위상 시험이 실패했다.
- 시험: UiFramework `OffscreenLayerTests` 넷(배율·상한·UV, 회전 clip, 물려받은 상태·테마·비활성, 첫 캡처 위상), `ShadowBoxTests` 비활성 합성 알파. UiDemo self-test 300(배율 2 막대가 창 화소 2열을 채움).
- 확인: UiCore 89·UiFramework 581·UiRender 55·UiWidget 81·UiWindowHost 26 통과, UiDemo self-test 통과, Effects 스냅샷(Offscreen Layer·Shape Shadow 행) 직접 확인.

#### SH-F2 표면 좌표 기록(13항 3·5)

1. **기록 공간**
   - `PaintList::SetRecordSpace(const AffineTransform2D&)`를 더한다(기본 항등). 목록에 들어오는 모든 `Geometry`(공개 진입점 전부와 `PushClip`)에 이 변환을 먼저 곱한다.
   - 그래서 clip 축 정렬 판정, 글리프 화소 맞춤, 벡터 raster 크기가 기록 공간 화소로 계산된다.
   - 내부 진입점(공개 함수가 다른 공개 함수를 부르는 경로)은 두 번 곱하지 않게 공간 적용 뒤의 내부 함수를 쓴다.
2. **캐시**
   - `CacheRoot::SetRecordSpace`는 목록들에 넘긴다. 값이 바뀌면 전체를 다시 기록한다(옛 항목은 옛 공간 기록이다).
   - Element 지역 캐시는 바깥 목록의 공간을 물려받는다(테마·resolver와 같은 규칙).
3. **보관 표면**
   - `OffscreenLayer`·`ShadowBox`는 기록 공간 = 배율 × (−사각형 최소 이동) × (요소 render 역)으로 자식을 기록하고 그대로 붙인다. 역변환 루프와 회전 clip 거부(45.6절 9항)는 지운다.
   - 회전한 보관 요소 안의 자르는 자식은 표면에서 축 정렬이라 그대로 기록된다.
   - 글리프는 표면 화소에 맞춰진다. 그래서 요소가 소수 위치로 옮겨도 기록이 같아 다시 캡처하지 않는다. 비교 허용 오차(45.6절 4항)는 실수 오차용으로 남는다.
4. **남는 한계**: 표면이 아직 없는 첫 프레임 등 창에 직접 그리는 회전한 자르는 자식은 여전히 Unsupported다. UE는 축 정렬이 아닌 clip을 stencil clipping zone으로 그린다. 창 수준 회전 clip은 SH-F4로 따로 둔다.
5. **시험**
   - UiCore
     - 기록 공간 곱이 모든 진입점에 한 번만 들어간다(상자·글리프·brush·선·삼각형·유리·그림자·clip).
     - 공간 안에서 회전이 상쇄된 clip이 성공한다.
     - 글리프 맞춤이 공간 화소 기준이다.
     - 공간이 바뀌면 캐시가 다시 기록한다.
     - 지역 캐시가 공간을 물려받는다.
   - UiFramework
     - 회전한 `OffscreenLayer`·`ShadowBox`(Content) 안의 자르는 자식이 기록된다(Warning 없음).
     - 소수 위치 이동은 글자 자식이 있어도 다시 캡처하지 않는다.

#### SH-F3 보관 형식 pipeline 묶음(13항 6)

1. 창 형식이 `SurfaceTargetFormat`과 다르면 `UiLaneRenderer`가 보관 형식 pipeline 묶음을 하나 더 만든다. 보관·흐림 pass는 그 묶음을 쓰고, 같으면 창 묶음을 그대로 쓴다(지금과 같다).
2. 셰이더 다시 만들기·`Retire`·장치 손실 경로가 두 묶음을 함께 다룬다.
3. 시험(UiRender): BGRA 창 형식으로 열면 보관·흐림 pass pipeline이 보관 형식이고, 창 pass는 창 형식이다. 같은 형식이면 묶음이 하나다.

#### SH-F4 창 수준 회전 clip(뒤로 미룸)

- UE처럼 축 정렬이 아닌 clip을 stencil clipping zone으로 그린다(UE 5.8 확인은 상세 설계 때).
- 보관 표면 밖의 회전한 자르는 자식(첫 프레임 포함)을 지원한다. 상세 설계는 SH-F3 뒤에 한다.
