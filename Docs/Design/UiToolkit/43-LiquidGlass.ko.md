## 43. Liquid glass(LQ)

- 상태: 개정 7(2026-12-09 — LQ3c 구현 기록 43.7절 10: 멤버는 그리기 때 조상 그룹을 찾고, 그룹 배치·스타일 변경이 멤버를 다시 기록, 갤러리 행은 움직이는 원). 개정 6(2026-12-09 — LQ3b 구현 기록 43.7절 9: 루트 상수 112 byte, 모양 상수 버퍼 묶기 실패는 그리지 않고 Error). 개정 5(2026-12-09 — LQ3a 구현 기록 43.7절 8: 명령 불투명도는 모양마다 곱해 두고 GlassDraw에 따로 두지 않음). 개정 4(2026-12-09 — LQ3 세부 설계 43.7절: smooth min 식·법선·모양별 α, 그룹 키로 batch에서 합치기, 모양 상수 버퍼 384 byte, GlassGroup 요소, self-test 104–109, 단계 LQ3a–c). 개정 3(2026-12-09 — LQ2 구현 기록 43.6절 끝: 테마 이름은 "Glass" 하나, 명시 스타일·`UseThemeStyle`, 갤러리 두 행, 43.2절 매끄러움을 남는 자리만큼 줄여 원·캡슐은 원호). 개정 2(2026-12-09 — LQ1 구현 기록 43.5절 7: 유리 풀 칸 이름 `glassIndex`·`PaintRecordPools`, 유리 기록은 캐시가 다시 조립, 상수 128 byte(Graphics 상한)·자체 VS, self-test를 LQ1로 당기고 실패 111–119). 개정 1(2026-12-09 — 설계).
- 요청: 사용자 2026-12-09 — "맥 UI처럼 liquid glass 효과를 줄수 있겠지? 네모 영역이 아니더라도?". BQ1(18.9절)과 Core math 정수 지원 뒤 "순서대로"로 착수.
- 순서: LQ1 렌더 경로 → LQ2 요소·위젯·테마·갤러리 → LQ3 합쳐지는 유리 → LQ4 임의 모양. 단계마다 리뷰어 하나.

### 43.1 기준과 범위

- UE 5.8에는 대응 기능이 없다. Slate·UMG·Slate 셰이더에 굴절이 없고 배경 효과는 `SBackgroundBlur`뿐이다. 그래서 자체 설계이고 이름도 Rocks식이다(`GlassSurface`). 흐림은 BQ1(18.9절)의 pass 나누기·Dual Kawase 사슬을 그대로 쓴다.
- 겉모습 기준은 Apple liquid glass(2025)다.
  - 흐린 배경.
  - 가장자리 둥근 턱(bezel)의 렌즈 굴절. 가장자리에서 가장 세고 안쪽으로 갈수록 평평하다.
  - 약한 색 분산.
  - 빛 방향을 따르는 가장자리 반사광.
  - 색조·채도(vibrancy).
  - 가까운 유리끼리 물방울처럼 합쳐짐(LQ3).
- 모양은 SDF(부호 있는 거리, 안쪽 음수)로 정한다. 둥근 상자·원·캡슐은 해석식(LQ1)이고, 임의 모양은 거리장 텍스처다(LQ4). 그래서 "네모가 아닌 영역"이 같은 셰이더 경로다.
- 범위 밖이다.
  - 주변 환경 반사.
  - 한 명령 안의 유리 겹침. 유리 위 유리는 보통 순서로 된다. 뒤 유리가 앞 유리까지 그려진 배경을 복사한다.
  - 기기 기울기 빛. 앱이 빛 각도를 바꾼다.

### 43.2 모양

- 거리 d는 지역(local) 단위이고 안쪽이 음수다. 중심 기준 위치 p, 반 크기 h다.
- 둥근 상자는 모서리마다 반경 r이 따로다(`cornerRadius` — 왼쪽 위부터 시계 방향, BackgroundBlur와 같다). r은 0..min(h)로 자른다.
- 모서리 매끄러움 s ∈ [0, 1]이다. 모서리 곡선은 지수 e = 2 + 3s의 superellipse다.
  - 상수: `GlassCornerExponentMin` 2, `GlassCornerExponentMax` 5.
  - s = 0은 원호다. 0.6 근처가 Apple식 연속 곡률 모서리와 비슷하다.
  - 매끄러운 곡선은 반경보다 (1 + s)r 길게 뻗는다. 남는 자리가 모자라면 s를 줄인다(Figma 규칙): s' = clamp(min(s, m / r − 1), 0, 1), m = min(h). 모서리마다 따로 구하고, r = 0이면 쓰지 않는다. r = m(원·캡슐)이면 s' = 0이라 원호다 — 큰 반경이 squircle로 보이지 않는다(LQ2 갤러리에서 확인한 고침).
  - q = max(|p| − (h − r), 0)이고, d = ‖q‖ₑ − r + min(max(qx', qy'), 0)이다. qx'·qy'는 자르기 전 값이다.
  - e > 2이면 d는 정확한 유클리드 거리가 아니다. 턱 폭 안에서 오차는 몇 %다. 가장자리 안티에일리어싱은 d의 화면 미분으로 1픽셀 폭이라 오차가 보이지 않는다.
- 법선 n은 d의 해석 기울기다.
  - 모서리 구간은 (sign(p)·qᵉ⁻¹)을 정규화한 값이다.
  - 곧은 변은 축 법선이다.
- 원·캡슐은 반경이 짧은 변의 반인 둥근 상자다. 위 규칙으로 매끄러움과 상관없이 원호다.
- CPU 기준 함수(43.5절 6)가 셰이더와 같은 식을 가진다.

### 43.3 굴절

- 턱 폭 b(지역 단위), 두께 H(지역 단위), 굴절률 η(1..`MaxGlassRefractiveIndex` 3)다.
- t = clamp(−d / b, 0, 1)이다. 가장자리 0, 턱 안쪽 끝 1이다.
- 높이 단면은 볼록 squircle h(t) = H · (1 − (1 − t)⁴)^¼이다. 가운데는 평평하고 가장자리는 가파르다.
- 기울기 m = h'(t) / b, 입사각 θ₁ = atan(m), 굴절각 θ₂ = asin(sin θ₁ / η)이다.
- 수직 시선이 유리 안에서 바닥까지 h(t)만큼 내려가며 옆으로 밀린다. 밀림 δ = h(t) · tan(θ₁ − θ₂)이다.
  - 방향은 −n(안쪽)이다. 빛이 법선 쪽으로 꺾이기 때문이다.
  - 그래서 가장자리 픽셀은 조금 안쪽 배경을 보여 주고, 표본이 모양 경계 안에 남는다.
  - t → 0에서 h → 0이라 맨 끝은 0이다. 1–2픽셀 안쪽에서 최대이고 t → 1에서 0으로 줄어든다.
- 밀림은 지역 단위다. 셰이더가 지역 위치의 화면 미분(ddx·ddy)으로 화면 픽셀 밀림으로 바꾼다. 회전·배율 위젯도 맞다.
- 색 분산 c ∈ [0, `MaxGlassDispersion` 0.2]이다.
  - 채널별 굴절률은 η · (1 + c · k)이고, k는 R −1, G 0, B +1이다.
  - c = 0이면 표본 하나, 아니면 셋이다.
- 표본은 흐림 결과(c = 0이면 원본 배경)를 화면 위치 + 밀림에서 bilinear로 읽는다. UV는 결과 경계로 자른다.

### 43.4 빛과 색

- 순서: 굴절 표본 → 채도 → 밝기 → 색조 → 반사광 → 원본과 섞기다.
- 채도 v: 선형 Rec.709 휘도 Y에서 c' = Y + (c − Y) · v다. 1이 그대로이고 Apple식 vibrancy는 1.4–1.8이다.
- 밝기 β: c' · β다.
- 색조 (rgb, a): lerp(c', rgb, a)다.
- 반사광:
  - 빛 방향 L은 화면 공간 각도다. 0°는 오른쪽이고 시계 방향(y 아래)으로 잰다. 여러 유리와 회전한 유리가 같은 빛을 받는다.
  - 지역 법선을 화면 공간으로 바꿔 쓴다(지역 → 화면 미분의 역전치).
  - 가장자리 띠 w(지역 단위)다. band = 1 − smoothstep(0, w, −d)이다.
  - 빛 쪽 반사광 = band · 세기 · max(0, n·L)²이고, 반대쪽 = band · 반대 세기 · max(0, −n·L)²다. Apple처럼 양쪽 가장자리가 다 빛난다.
  - 결과에 흰색으로 더한다.
- 덮음 coverage는 d의 화면 거리로 1픽셀 폭이다(18.9절 4 합성과 같은 smoothstep).
- 효과 불투명도 α는 위젯 상속 불투명도다. 출력 = lerp(원본, 유리, coverage · α)이고 블렌드는 없다. 이유는 18.9절 4와 같다(구간 pass의 첫 그리기, 반투명 오프스크린도 정확하다).

### 43.5 렌더 경로(LQ1)

1. **기록.**
   - `PaintOperation::Glass`를 더한다.
   - 유리 값은 PaintBox에 넣지 않고 PaintList의 유리 풀(`GlassPaint` 배열)에 둔다. PaintBox는 `glassIndex`만 가진다. 상자는 수가 많아 크기를 늘리지 않는다(선 기록의 `pointOffset`과 같은 방식).
   - 기록을 다른 목록에 붙이는 `TryAppendRecorded(boxes, pools)`는 점·유리 풀을 함께 받는다(`PaintRecordPools` — `PaintList::Pools()`). 유리 값을 받는 목록 풀로 옮기고 칸을 다시 맞추며, opacity에 그 목록의 불투명도를 곱한다.
   - `PaintList::TryAddGlass(geometry, const GlassPaint&, layer)`다. 값이 유한하지 않거나 범위 밖이면 InvalidArgument이고 목록은 그대로다.
   - `GlassPaint`는 모양(크기·반경·매끄러움)과 `GlassStyle` 값(43.6절)이다.
2. **batch.**
   - DrawBatch가 유리 값을 자기 배열로 복사하고, `DrawCommand::glassIndex`가 가리킨다.
   - 유리 명령은 묶이지 않는다.
   - 정점은 흐림처럼 색 칸에 지역 상자(x, y, w, h)를 싣는다.
   - 유리 기록은 선·삼각형 기록처럼 풀을 가리켜 `CacheRoot`가 제자리 덮어쓰기(정점만 갱신)를 하지 않고 다시 조립한다. 값이 바뀌면 batch를 다시 짓는다(애니메이션이 멈춘 값으로 남지 않는다).
3. **pass.**
   - `AddBatchPass`가 Glass 명령도 흐림 명령처럼 구간 경계로 나눈다. 구간 끝 `CopyPassTarget`, 사슬, 다음 구간 첫 그리기 합성 순서다.
   - 흐림 세기 > 0이면 BQ1 사슬(`PlanBackdropBlur`, 커널 −1)을 영역(모양 경계, 18.9절 2)에 돌린다.
   - 세기 0이면 사슬 없이 원본 배경을 결과 자리에 묶는다. 결과 사각형은 대상 전체이고 D는 1이다.
   - 밀림은 안쪽이라(43.3절) 영역을 넓히지 않는다.
4. **셰이더 `UiGlass.rsf`.**
   - `UiGlassVertex`는 흐림 합성 VS와 같은 식이지만 자기 상수 struct를 읽는다. 한 파이프라인의 VS·PS가 같은 크기의 root 상수를 선언하게 한다.
   - `UiGlassPixel`이 43.2–43.4절을 계산한다. 텍스처는 `UiBackdrop`(원본)·`UiBlurResult`(사슬 결과 또는 원본)다.
   - 모양 함수는 LQ3·LQ4가 같이 쓸 때 `UiGlassShape.rsh`로 나눈다(LQ1은 한 파일).
   - 상수는 128 byte(`UiGlassConstantBytes` — Graphics `MaxDrawConstantBytes`)다. 화면 변환, 결과 사각형, (결과 배율 D·빛 방향·띠 폭), (모서리 매끄러움 s·α — 지수는 셰이더가 모서리마다 구한다), 반경, (턱·두께·굴절률·분산), 색조, (채도·밝기·빛 쪽·반대쪽 세기)다.
   - 결과 UV 경계는 상수에 싣지 않고 D에서 계산한다(경계 = 0.5 · D / 결과가 덮는 크기). 모양 크기는 정점의 지역 상자 zw다.
   - 엔진 셰이더 타입 집합이 바뀐다. GalleryContent를 다시 쿠킹하고 peer에 공지한다(18.9절 5와 같다).
5. **낮은 품질.** `lowQuality`면 유리 명령 없이 대체 brush만 그린다(BackgroundBlur와 같다).
6. **CPU 기준.**
   - `UiRender/GlassShading.h`에 셰이더와 같은 식을 둔다: `GlassShapeDistance`·`GlassShapeNormal`·`GlassBezelHeight`·`GlassRefractionOffset`·`GlassRimLight`.
   - 단위 시험은 손으로 계산한 값과 비교한다. self-test는 GPU 픽셀이 이 함수의 예측 자리와 맞는지 본다.

### 43.6 요소·위젯·테마·갤러리(LQ2)

- **`GlassStyle`(UiCore 스타일).** "Glass"로 등록한다(UWS 패턴 — 앱이 같은 이름을 다시 등록하면 바뀐다). 기본값은 이름 있는 상수다.

| 칸 | 기본 | 뜻 |
|---|---|---|
| blurStrength | 4 | 흐림 세기(BQ1 세기, 0은 흐림 없음) |
| bezelWidth | 14 | 턱 폭(지역) |
| thickness | 20 | 두께 H(지역) |
| refractiveIndex | 1.5 | η |
| dispersion | 0.03 | 색 분산 c |
| saturation | 1.5 | 채도 v |
| brightness | 1.05 | 밝기 β |
| tint | 흰색, a 0.08 | 색조 |
| cornerSmoothing | 0.6 | 모서리 매끄러움 s |
| lightAngle | 225° | 빛 각도(왼쪽 위에서 비춤) |
| rimIntensity·rimBackIntensity | 0.6·0.3 | 반사광 세기 |
| rimWidth | 1.5 | 반사광 띠 폭(지역) |

- **`GlassSurface`(UiFramework/Effects, SizeBox 파생).**
  - Args: 내용, `cornerRadius`, 명시 `GlassStyle`(없으면 테마 "Glass"), `lowQuality`, 대체 brush, 공통 인자.
  - OnPaint는 유리 명령을 그리고 그 위 layer에 내용을 그린다.
  - Set 함수: 값이 범위 밖이면 InvalidArgument이고 그대로다.
- **`GlassSurfaceWidget`(UiWidget).** 리플렉션 속성이다. 새 `ROCKS_PROPERTY`는 `ids add --field`로 등록한다.
- **갤러리 Effects 탭 "Liquid Glass" 행.**
  - 색 줄무늬·글자·이미지 배경 위에 알약 단추, 원, 내용이 든 둥근 판을 놓는다.
  - 스냅샷은 정지이고, 실제 창(PrintWindow)으로도 확대해 본다.
- **UiDemo self-test `VerifyGlassQuality`(실패 111–119, D3D11 WARP — 140번대는 WorldWidget이 쓴다).** GPU 경로 확인이라 LQ1에서 넣는다(요소 없이 PaintList로 그린다).
  - 세로 검정·흰색 줄무늬 위에 유리 상자(분산 0, 흐림 0)를 놓는다.
  - 모양 밖 픽셀은 원본 그대로다.
  - 가운데(t = 1) 픽셀은 원본에 채도·밝기·색조만 적용한 값이다(허용 오차 안).
  - 왼쪽 턱 안 줄 경계가 `GlassRefractionOffset` 예측 자리(±2픽셀)로 안쪽에 밀린다.
  - 빛 쪽(왼쪽 위) 가장자리가 반대쪽보다 밝다.
  - 가장자리에 중간값 픽셀이 있다(안티에일리어싱).
  - 분산을 켠 두 번째 상자의 턱에서 R·B 채널 경계 자리가 다르다.

7. **LQ1 상태(2026-12-09).**
   - UiCore: `Styles/GlassStyle.h`(`GlassStyle`·`IsValidGlassStyle`·기본값 상수), `GlassPaint.h`, `PaintRecordPools.h`, `PaintOperation::Glass`·`PaintBox::glassIndex`·`PaintList::TryAddGlass`·`Glass`·`Pools`, `DrawCommand::glassIndex`·`DrawBatch::Glass`.
   - UiRender: `GlassShading.h`(CPU 기준·`MakeGlassShaderConstants`), `UiGlass.rsf`(`UiGlassVertex`·`UiGlassPixel`), `DrawBatchRenderer::CreateGlassPipeline`, `UiFrameBatch::glass`, `UiLaneRenderer` 유리 구간(흐림 0이면 사슬 없음), `AutoBackdropBlurKernel`.
   - 시험: `UiFramework_Glass*` 5개(스타일 범위, 풀 기록·거부, batch 복사·지역 상자, 옮기기, 캐시 다시 조립), `UiRender_Glass*` 4개(모양 거리·법선, 턱·굴절, 반사광, 상수), UiDemo `VerifyGlassQuality`.

8. **LQ2 상태(2026-12-09).**
   - 테마: `GlassStyleName`("Glass"), `StyleSet::SetValue`·`FindValue`(`GlassStyle`, 그릴 수 없으면 InvalidArgument), 핵심 집합이 기본값으로 등록한다. 스타일 이름을 고르는 Args는 두지 않았다 — 앱 전체 유리는 "Glass"를 다시 등록해 바꾸고, 하나만 다르게 하려면 명시 스타일을 준다(테마 이름이 늘면 그때 더한다).
   - `GlassSurface`: `SetCornerRadius`·`SetStyle`(명시)·`UseThemeStyle`·`IsThemeStyle`·`GetStyle`·`SetLowQuality`·`SetLowQualityFallbackBrush`. 테마 스타일은 `ApplyStyles`에서 읽고(키가 없으면 내장 기본값), 상속 불투명도 0이면 그리지 않는다.
   - `GlassSurfaceWidget`(UiWidget): 속성 `cornerRadius`·`lowQuality`·`fallbackTint`, 네이티브 `SetStyle`·`UseThemeStyle`·`SetLowQualityFallbackBrush`.
   - 갤러리 Effects: "Liquid Glass"(테마)·"Liquid Glass (clear)"(흐림 0·분산 0.08·색조 없음) 두 행. 바둑판·줄무늬 배경 위 알약 단추, 원, 글자가 든 둥근 판.
   - 모양 고침: 갤러리의 원(56 x 56, 반경 28)이 squircle로 보여 43.2절에 매끄러움 줄이기를 더했다. `GlassEffectiveSmoothing`(CPU)·셰이더 `GlassCornerExponent`가 모서리마다 지수를 구하고, 상수 `shape.x`는 이제 매끄러움 s다.
   - 시험: `UiFramework_GlassStyleRegisteredInCoreSet`, `UiFramework_GlassSurface*` 4개(등록부 없음 기본값, 테마 따르기·명시·되돌리기, lowQuality·불투명도 0, 잘못된 값 거부), `UiWidget_GlassSurface*`(속성 적용).

### 43.7 합쳐지는 유리(LQ3)

- `GlassGroup` 요소 안의 GlassSurface들은 유리 명령 하나가 된다. 가까워지면 물방울처럼 이어지고 멀어지면 떨어진다(Apple GlassEffectContainer와 같은 겉모습).
- 한 명령의 모양은 최대 `MaxGlassGroupShapes` 8개다. 넘으면 명령을 나누고 Warning을 남긴다(조용한 대체 금지).

1. **합치는 식.** 두 거리 a·b(안쪽 음수)를 다항 smooth min으로 합친다. k는 합칠 거리 `GlassStyle::mergeDistance`(지역 단위)다.
   - h = clamp(0.5 + 0.5 (b − a) / k, 0, 1), d = lerp(b, a, h) − k·h·(1 − h).
   - 법선은 같은 h로 섞어 정규화한다: n = normalize(lerp(n_b, n_a, h)). 다항 smooth min의 a 미분이 h라 이 값이 d의 기울기 방향이다.
   - 모양마다 불투명도 α가 있다(위젯 하나만 나타나고 사라지는 애니메이션). α = lerp(α_b, α_a, h)로 섞는다.
   - k = 0이면 h는 계단이고 d = min(a, b)다(합치지 않고 겹치기만 한다).
   - 모양을 차례로 합친다(첫 모양부터 왼쪽 접기). 순서에 따라 값이 조금 다르지만 k가 모양 크기보다 작으면 보이지 않는다.
   - 합친 모양은 원래 합집합보다 최대 k/4 바깥으로 부푼다. 명령 영역(정점 사각형·흐림 영역)은 모양 경계 합집합을 k/4 넓힌 사각형이다.
   - `GlassStyle::mergeDistance` 기본 16(`DefaultGlassMergeDistance`), 범위 0..`MaxGlassMergeDistance` 256이다.
2. **모양 값과 기록(UiCore).**
   - `GlassShape { Box2<float> rect; Vec4 cornerRadius; float opacity; }`다. rect는 명령 공간(그룹 지역)의 사각형이다.
   - `GlassPaint`는 `GlassStyle style`, `float opacity`(명령 전체), `GlassGroupKey group`(0 = 혼자), `Geometry space`(그룹 공간 — 혼자면 자기 geometry), `GlassShape shape`(자기 모양 하나)다. LQ1의 `cornerRadius` 칸은 `shape.cornerRadius`로 옮긴다.
   - `PaintList::TryAddGlass`는 그대로 받는다. 혼자인 유리는 shape.rect = (0, 0, 크기)다.
   - 그룹 공간으로 옮길 수 없는 멤버(그룹에 대해 회전·기울임이 있는 변환)는 그룹 키 0으로 혼자 그리고 Warning을 요소마다 한 번 남긴다.
3. **batch에서 합치기(UiCore DrawBatch).**
   - 그리기 순서(layer 정렬 뒤)에서 같은 그룹 키·같은 clip의 유리 명령을 첫 명령 자리로 모은다. 뒤 명령은 지운다.
   - 결과: 그룹의 모든 유리가 그룹 내용(글자·아이콘)보다 먼저 그려지고, 배경 잡기는 첫 멤버 자리에서 한 번이다. 멤버 사이에 그린 것(앞 멤버의 글자)은 뒤 멤버 유리에 굴절되지 않는다 — Apple 컨테이너와 같다.
   - clip이 다른 멤버(스크롤 안팎)는 합치지 않는다. 같은 clip끼리만 묶는다.
   - 9번째 모양부터 새 명령을 그 멤버 자리에 시작한다. `DrawBatch::GlassGroupOverflows()` 누계를 올리고 처음 한 번 Warning을 남긴다.
   - DrawBatch의 유리 배열 원소는 `GlassDraw { GlassStyle style; uint32 shapeCount; GlassShape shapes[MaxGlassGroupShapes]; }`다. 기록 opacity는 모양 opacity에 곱해 둔다(명령 하나에 멤버마다 다른 값이라 명령 칸이 없다). 혼자인 유리도 모양 하나짜리 GlassDraw다(경로 하나).
   - 정점 사각형은 1의 넓힌 영역을 그룹 공간 render 변환으로 옮긴 것이고, 정점 지역 상자 칸(xy)은 그룹 공간 위치다.
   - 캐시: LQ1과 같다(유리 기록은 다시 조립한다).
4. **렌더(UiRender).**
   - 모양 배열은 그리기별 상수 버퍼 `UiGlassShapes`다(`SetConstantData` — 모양당 48 byte(rect·반경·(α, 0, 0, 0)), 8개 384 byte 고정). slot은 셰이더 layout에서 이름으로 찾는다(머티리얼 경로와 같다).
   - 루트 상수의 반경 칸이 빠져 112 byte다. shape 칸은 (매끄러움 s, 모양 수, k, 0)이다(α는 모양마다).
   - 셰이더는 모양마다 43.2절 거리·법선을 구해 1의 식으로 접는다. 나머지(턱·굴절·빛)는 합친 d·n으로 LQ1과 같다.
   - 모양 함수는 `UiGlassShape.rsh`로 나눈다(LQ4 거리장도 쓴다).
   - CPU 기준: `SampleGlassGroup(local, shapes, smoothing, k)` → 거리·법선·α. 단위 시험은 손 계산과 비교한다.
5. **요소(UiFramework) `GlassGroup`.** SizeBox 파생(내용 하나)이고 자신은 그리지 않는다.
   - 스타일은 GlassSurface와 같다: 테마 "Glass" 또는 명시 `SetStyle`·`UseThemeStyle`. k(`mergeDistance`)도 스타일 칸이라 따로 setter를 두지 않는다.
   - 멤버 GlassSurface는 그릴 때 가장 가까운 조상 GlassGroup을 찾는다(부모를 따라 올라간다 — 다시 붙여도 다음 기록이 맞다). 찾으면 그 그룹 스타일로 그리고(자기 명시 스타일은 쓰지 않는다 — Apple 컨테이너처럼 한 재질), 그룹 키·그룹 geometry를 기록한다.
   - 그룹 키는 요소마다 한 번 받는 0 아닌 번호다(그룹 수명 안에서 같다).
   - 위젯 `GlassGroupWidget`(UiWidget)과 갤러리 Effects "Liquid Glass (group)" 행을 더한다. 행은 왼쪽 알약·오른쪽 판 사이를 슬라이더로 오가는 원이다(양 끝에서 이웃과 이어지고 가운데서 떨어진다).
6. **self-test `VerifyGlassGroup`(실패 104–109).**
   - 가까운 두 상자 사이 틈이 이어져 유리 픽셀이 된다(k > 틈).
   - 먼 상자 사이는 원본 그대로다.
   - k = 0이면 같은 틈이 원본 그대로다.
   - α 0인 멤버 자리는 원본 그대로다.
7. **단계.**
   - LQ3a: UiCore 기록·batch 합치기(`GlassShape`·`GlassDraw`·그룹 키, 넘침 Warning), CPU 기준 `SampleGlassGroup`, 단위 시험.
   - LQ3b: 셰이더·상수 버퍼·`UiGlassShape.rsh`, LQ1 self-test 유지, `VerifyGlassGroup`. 셰이더 상수 모양이 바뀌어 GalleryContent를 다시 쿠킹한다.
   - LQ3c: `GlassGroup`·`GlassGroupWidget`·테마·갤러리 행.

8. **LQ3a 상태(2026-12-09).**
   - UiCore: `GlassShape`·`GlassGroupKey`·`GlassDraw`·`MaxGlassGroupShapes`(`GlassPaint.h`), `GlassPaint`는 shape·style·opacity·group·space, `GlassStyle::mergeDistance`(기본 16, 상한 256), `TryAddGlass`가 혼자인 유리의 rect·space를 채우고 멤버 값을 검사, `DrawBatch::GroupGlass`가 같은 키·clip·스타일·공간을 첫 멤버 명령으로 모음, `GlassGroupOverflows`·처음 한 번 Warning.
   - UiRender: `SampleGlassGroup`(CPU 기준 smooth min), `MakeGlassShaderConstants(GlassDraw)`는 LQ3b 전까지 첫 모양만 싣는다(합친 명령은 LQ3c 전에는 생기지 않는다).
   - 시험: `UiFramework_GlassGroup*` 4개(합치기·정점, clip·스타일 나눔, 넘침, 잘못된 멤버), `UiRender_GlassGroupSmoothMinMatchesHandValues`.

9. **LQ3b 상태(2026-12-09).**
   - 셰이더: `UiGlassShape.rsh`(`GlassCornerExponent`·`GlassBoxDistance`·`GlassMerge`), `UiGlass.rsf`의 `cbuffer UiGlassShapes`(사각형·반경·불투명도 배열 8개씩)와 `GlassGroupShape` 접기. 정점 색 칸 xy는 명령 공간 위치다.
   - UiRender: `GlassShapeConstants`·`MakeGlassShapeConstants`, `GlassShaderConstants` 112 byte(`UiGlassConstantBytes`), `UiPixelConstantBufferSlot`·`UiGlassShapesName`, `UiLaneRenderer`가 유리마다 `SetConstantData`. 묶기에 실패하면 앞 유리 모양이 남을 수 있어 그 유리를 그리지 않고 pass 끝에 Error 한 줄을 남긴다.
   - 시험: `UiRender_GlassShapeConstantsPackShapes`, UiDemo `VerifyGlassGroup`(104 그리기 실패, 105 명령 하나로 안 합침, 106 가까운 틈 안 이어짐, 107 k 0인데 이어짐, 108 먼 쌍 이어짐, 109 불투명도 0 멤버 그림). LQ1 self-test·갤러리 스냅샷은 그대로다.

10. **LQ3c 상태(2026-12-09).**
   - UiFramework: `GlassGroup`(SizeBox 파생, `SetStyle`·`UseThemeStyle`·`GroupKey` — 키는 원자 번호), 그룹 `Arrange`가 geometry가 바뀌면, 스타일이 바뀌면 멤버(안쪽 그룹 멤버 제외)의 그리기를 무효화한다. `GlassSurface::OnPaint`는 그룹 공간 상대 변환이 축 정렬(회전·기울임 1e-4 이하, 배율 양수)이면 그룹 스타일·키·공간과 사각형(반경은 작은 배율을 곱함)으로 기록하고, 아니면 혼자 그리고 Warning 한 번.
   - UiWidget: `GlassGroupWidget`·`GlassGroupWidgetSlot`(ids 등록), 네이티브 `SetStyle`·`UseThemeStyle`.
   - 갤러리: "Liquid Glass (group)"(mergeDistance 24) — 스냅샷에서 알약과 원이 목으로 이어지고 판은 떨어진 것을 확인했다.
   - 시험: `UiFramework_GlassGroup*` 5개(그룹 스타일로 합치기, 스타일·이동 뒤 다시 기록, 회전 멤버 혼자, 안쪽 그룹 따로, 테마·잘못된 스타일), `UiWidget_GlassGroupStyleReachesElement`.

### 43.8 임의 모양(LQ4)

- 모양을 거리장 텍스처로 준다. alpha 0.5가 경계이고 spread는 픽셀 단위다. 글꼴 SDF 인코딩(TextLayout)과 같다.
- 법선은 텍스처 기울기(bilinear 차분)다.
- 거리장의 출처는 둘이다.
  - 벡터 이미지(`VectorImageResolver`)를 래스터할 때 만든다.
  - 이미지 alpha에서 쿠킹할 때 만든다. 텍스처 처리 담당 세션의 영역이라 착수 때 요청한다.
- 세부는 LQ3 끝에 이 절에 쓴다.

### 43.9 버린 대안

- **실제 3D 렌즈 메시 렌더링**: 버린다. UI 한 장에 과하고, 2D SDF 단면으로 같은 겉모습이 나온다.
- **모양마다 미리 만든 밀림 텍스처(SVG displacement map 방식)**: 버린다. 크기마다 텍스처가 필요하고 크기·반경 애니메이션에 맞지 않는다. 해석 SDF는 해상도와 상관없다.
- **사용자 UI 머티리얼로 구현**: 버린다. UI 머티리얼 pass는 배경 복사본·흐림 사슬을 읽지 못한다. 엔진 효과로 두고 값은 스타일로 연다.
- **유리 셰이더 안에서 직접 흐림**: 버린다. 18.9절 7과 같은 이유(표본 수)다.
- **지역 공간 빛**: 버린다. 회전한 유리마다 밝은 쪽이 달라 여러 유리가 한 빛을 받는 느낌이 깨진다.
- **밀림을 바깥쪽으로(배경을 끌어오는 모양)**: 버린다. η > 1 볼록 렌즈에서 수직 시선은 안쪽으로 꺾인다. 바깥으로 밀면 영역 밖 표본이 필요하다.
