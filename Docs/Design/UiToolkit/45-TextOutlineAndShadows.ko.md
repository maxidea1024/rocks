## 45. 글자 외곽선과 범용 그림자(TX-OL·SH)

- 상태: 개정 1(2026-12-11 — 설계).
- 요청: 사용자 2026-12-11 — "글자에 드랍쉐도우, 아웃라인 적용 가능 여부", "전체 ui 요소에 범용적으로 드랍쉐도우 적용 가능 여부" 확인 뒤 "스펙부터 쓰고 순서대로 진행해".
- 순서: TX-OL 글자 외곽선 → SH-BOX 상자 그림자 → SH-SHAPE 모양 그림자(시작 때 45.6절에 상세를 더한다). 단계마다 리뷰어 하나.

### 45.1 확인한 사실

**UE 5.8**

- 글자 외곽선은 글꼴 지정의 일부다. `FFontOutlineSettings`(SlateFontInfo.h)는 `OutlineSize`(slate 단위, 0–1024), `bMiteredCorners`, `bSeparateFillAlpha`, `bApplyOutlineToDropShadows`, `OutlineMaterial`, `OutlineColor`(기본 검정)를 가진다. 글리프 cache 비교(`IsIdenticalToForCaching`)는 색·material을 뺀다.
- 그리기(ElementBatcher.cpp 1666–1688행):
  - 외곽선 글리프를 외곽선 색으로 먼저 그리고, 채움 글리프를 다음 층에 그린다.
  - 둘 다 `round(OutlineSize × FontScale)`만큼 오른쪽으로 민다.
  - 외곽선을 지원하지 않는 글리프(`SupportsOutline` 거짓 — 비트맵 strike·색 글리프)는 외곽선 pass에서 공백처럼 건너뛴다(3466행). 채움은 그대로 그린다.
- 측정(SlateTextRun.cpp 33–43·71–77행): run 폭에 양 끝 외곽선을, 줄 높이에 외곽선 하나를 더하고, 기준선을 외곽선만큼 내린다.
- 그림자(SlateTextRun.cpp 150–190행):
  - `bApplyOutlineToDropShadows`가 거짓이면 그림자 글꼴의 외곽선 크기를 0으로 한다.
  - 참이면 그림자도 외곽선 글리프와 채움 글리프를 둘 다 그린다.
  - 그림자 글꼴의 `OutlineColor`를 그림자 색으로 바꾸지만, 그리기 tint로는 원래 `OutlineColor`를 넘긴다. 그래서 그림자의 외곽선 부분이 외곽선 색으로 나온다(5.8의 실제 동작).
- 위젯 범용 그림자는 없다. Slate·UMG에서 그림자가 있는 것은 글자뿐이다. 메뉴·스크롤 상자 그림자는 미리 그린 이미지다(`Common/ScrollBoxShadow*` — 14장).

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
     - `size: float` — UI 단위, 배율 전, 0–`MaxFontOutlineSize`(1024 — UE ClampMax). 0이면 외곽선이 없다.
     - `mitered: bool`
     - `separateFillAlpha: bool`
     - `applyToDropShadows: bool`
     - `color: ColorRef` — 기본 `Specified` 검정.
   - `OutlineMaterial`은 뺀다. 글리프 머티리얼은 UI 머티리얼(41장)에서 글자 머티리얼을 열 때 함께 본다.
   - 같음 비교는 모든 필드로 한다. 래스터 키에 들어가는 것은 size·mitered·separateFillAlpha뿐이다(UE와 같다).
2. **`FontStyle::outline`.** 외곽선은 글꼴 지정에 둔다(UE와 같다). `TextStyle`도 이것을 그대로 가진다. 그래서 버튼·목록 같은 스타일이 외곽선을 지정할 수 있다.
3. **`TextLabel::SetOutline(const FontOutline&)`·`GetOutline()`**
   - 검증: size가 유한하지 않거나 0–1024 밖이면 InvalidArgument다. 색이 무효이면 InvalidArgument다.
   - 무효화: 크기나 그림자 적용 여부가 바뀌면 배치를 무효화한다. 색·모서리·채움 분리만 바뀌면 그리기만 무효화한다.
   - 글꼴 지정으로 셰이핑하는 길은 셰이핑에 성공한 뒤 그 지정의 외곽선을 레이블에 넣는다.
     - `BindText`·`RefreshText`·`SetTransformPolicy`는 레이블이 쥔 양식으로 셰이핑한다.
     - `FontText::SetText(label, value, FontStyle)`도 같다.
   - `SetShapedText`로 직접 넣은 글자는 외곽선을 바꾸지 않는다.
4. **배치 여백**
   - 외곽선 크기 o를 문단 margin의 네 변에 모두 더한다. 그림자 여백과는 변마다 큰 쪽을 쓴다. 그림자가 보일 때(지금 규칙 — 알파 > 0이고 offset ≠ 0) s를 그림자 offset, oS를 그림자 외곽선(`applyToDropShadows`면 o, 아니면 0)이라 하면:
     - 왼쪽 = max(o, oS − s.x)
     - 오른쪽 = max(o, oS + s.x)
     - 위 = max(o, oS − s.y)
     - 아래 = max(o, oS + s.y)
     - 각각 0보다 작으면 0이다.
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
   - resolve가 실패하면 그 글리프의 외곽선만 건너뛴다. 조용히 넘기지 않고, 프로세스에서 첫 실패를 Warning 한 줄로 남긴다(오류 이름 포함, "이후 실패는 남기지 않음"). 모든 실패는 `PaintList::GlyphOutlineFailures()` 원자 누계로 센다.
7. **그리는 순서**(UE와 같다)
   - 그림자 → 외곽선 → 채움.
   - 구간별로 그리는 길: 바탕 → 선택 → 외곽선 → 채움 → 밑줄·취소선.
   - 말줄임 길도 보이는 구간마다 같은 순서다.
   - 말줄임 표지("…")는 이 레이블의 외곽선으로 그린다(UE는 같은 글꼴로 표지를 셰이핑한다).
8. **색**
   - 외곽선 색은 테마로 풀고, 알파에 레이블 색 알파를 곱한다. 그림자와 같은 규칙이라 글자를 흐리게 하면 외곽선도 함께 흐려진다. UE는 위젯 tint만 곱한다.
   - 클러스터별 글자색(리치 텍스트 장식)은 외곽선 색을 바꾸지 않는다.
9. **외곽선 그림자**(`applyToDropShadows`)
   - 그림자 pass는 외곽선 글리프를 그림자 색으로 그린다. 외곽선 그림자도 한 색 실루엣이다. UE 5.8의 "그림자 외곽선이 외곽선 색"은 따르지 않는다.
   - 채움 글리프는 `separateFillAlpha`일 때만 더 그린다. 아니면 외곽선 글리프가 채움 영역을 이미 덮는다. 둘 다 그리면 반투명 그림자가 채움 영역에서만 진해진다(UE는 둘 다 그린다).
10. **거리장 글자.** UI 글자는 지금 비트맵 모드다. 거리장 글자의 외곽선(UE `SdfFont` 셰이더 — 외곽선 em으로 거리 기준을 옮김)은 UI가 거리장 글자를 쓰는 단계에서 함께 한다. 이번 범위 밖이다.
11. **Widget 층.** `TextLayoutWidget::SetTextOutline(const FontOutline&)`과 ReadOnly 속성 다섯을 둔다. 그림자 속성과 같은 방식이며 `ids add --field`로 등록한다.
    - `outlineSize`
    - `outlineColor`(LinearColor)
    - `outlineMitered`
    - `outlineSeparateFillAlpha`
    - `outlineApplyToDropShadows`
12. **범위 밖.** 리치 텍스트 run마다 다른 외곽선(레이블 단위만 한다 — 리치 텍스트 스타일 표에 글꼴 지정을 열 때), 편집 텍스트 외곽선의 커서·선택 표시 조정.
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
2. **`PaintList::TryAddBoxShadow(geometry, radii, shadow, layer)`**
   - 그림자 상자: 요소 사각형을 offset만큼 옮기고 spread만큼 키운다. 모서리 반경은 max(0, r + spread)다(CSS와 같다).
   - 그리는 사각형: 그림자 상자를 사방 ceil(3σ)만큼 넓힌다. UV는 그림자 상자 기준으로 0..1을 넘게 둔다. 잘라 그리기(clip)는 지금 둥근 상자처럼 UV를 비례해 줄인다.
   - 건너뛰는 경우: 색 알파가 0이거나 그림자 상자 크기가 0 이하이면 아무것도 기록하지 않는다. 오류가 아니다.
   - 오류: 유한하지 않은 값, 음수 blur는 InvalidArgument다.
   - 상속 불투명도는 색 알파에 곱한다.
3. **셰이더**(`UiRoundedBox.rsf` 그림자 모드)
   - `params.x` = σ > 0이면 그림자 모드다.
   - 덮임은 둥근 사각형 Gaussian의 해석식이다. x는 erf로 정확히 구하고 y는 ±3σ를 4점으로 적분한다(Evan Wallace "Fast Rounded Rectangle Shadows"). 모서리 반경은 화소가 있는 사분면의 값을 쓴다.
   - blur 0은 σ = `MinBoxShadowSigma`(0.25 로컬 단위)로 그린다. 그러면 가장자리만 부드러운 단단한 그림자가 된다.
   - 원래 상자 안에는 그림자를 그리지 않는다(CSS와 같다). 반투명 패널·유리 아래에 그림자가 비치지 않게 하려는 것이다.
     - 그림자 모드에서는 `outline` 상수 자리에 (offset.x, offset.y, spread, 0)을 싣는다.
     - 셰이더는 원래 상자의 덮임을 구해 (1 − 덮임)을 곱한다.
   - 출력은 straight 알파다(지금과 같다).
4. **batch.** `DrawBatch`·`CacheRoot`의 둥근 상자 합치기·같음 판정에 σ·offset·spread를 더한다.
5. **`Brush`·`StyleBrush`의 `shadow`**
   - brush를 그리기 전에 그림자를 먼저 그린다(`TryAddBrush`·`TryAddBrushRegion` — 조각 그리기는 brush 전체 사각형 기준으로 한 번).
   - 모양: 둥근 상자·알약은 그 반경, 다른 모드는 반경 0인 사각형이다. 이미지 brush의 투명 부분을 따르는 그림자는 SH-SHAPE 몫이다.
6. **`ShadowBox` 요소**(UiFramework `Effects/ShadowBox.h`)
   - 자식 하나를 둔다. Args는 `content`, `shadow: BoxShadow`, `cornerRadius: Vec4`, `common`이다.
   - 자기 사각형으로 그림자를 그리고 자식을 그린다. 아무 요소나 감싸면 그림자가 생긴다. 이것이 범용 경로다.
   - 원하는 크기는 자식과 같다. 그림자는 배치에 영향이 없다(CSS와 같다).
   - 그림자는 자기 경계 밖으로 나간다. 자기 경계로는 자르지 않지만, 자르는 부모 안에서는 잘린다.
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
| TX-OL | 45.2절 글자 외곽선 | 대기 |
| SH-BOX | 45.3절 상자 그림자 | 대기 |
| SH-SHAPE | 45.4절 모양 그림자(설계 → 구현) | 대기 |
