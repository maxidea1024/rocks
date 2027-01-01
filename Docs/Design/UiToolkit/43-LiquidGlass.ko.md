## 43. Liquid glass(LQ)

- 상태: 개정 21(2027-01-01 — 밝기 상한, 43.12절). 개정 20(2026-12-31 — 바탕 brush를 유리로 그리기, 43.11절). 개정 19(2026-12-11 — 리뷰 반영 43.10절: premultiplied 색조·반사광, 겹친 멤버 α는 소속도 최댓값, 부풂 여유 (n − 1)·k/4, 정점 사각형 AA 여유, 풀리지 않은 거리장 유리는 나누지 않음, 중첩 유리는 가까운 GlassSurface에서 그룹 찾기를 멈춤, 거리장 축별 배율, 벡터 거리장 크기 16 화소 단위, spread는 합칠 거리만, 경고 원인별 표지, 모양 이미지 오류는 그 요소만 그리지 않음). 개정 18(2026-12-10 — LQ4d2 구현 기록 43.8절 18: 렌더 상수·CPU 기준의 거리장 판정을 출처 칸이 아니라 풀린 자원 `IsGlassFieldShape`로, 물방울 spread 32, self-test는 에셋 brush self-test 안). 개정 17(2026-12-10 — LQ4d1 구현 기록 43.8절 17: 위젯 애셋의 출처 둘은 Warning 뒤 에셋을 씀, 요소는 상태·텍스처·메타가 바뀌면 다시 그림). 개정 16(2026-12-10 — LQ4d 세부 설계 43.8절 16: 텍스처 렌더 정보·UI 에셋 상태에 거리장 메타, 모양 값 `GlassShape::fieldTexture`, `GlassSurface::SetShapeAsset`·위젯 `shapeAsset`(모양 출처는 하나), 읽는 중·거리장이 아닌 텍스처는 그리지 않음, 갤러리 텍스처 `T_UiGlassDrop`, self-test 195–197, 단계 LQ4d1·LQ4d2). 개정 15(2026-12-10 — 43.8절 15: 유리 PS의 배경·결과 텍스처 slot을 흐림 합성과 따로 찾는다. Vulkan은 상수 버퍼 `UiGlassShapes` 뒤로 텍스처 binding이 밀려 같은 slot 요구가 Open을 InvalidArgument로 막았다). 개정 14(2026-12-10 — LQ4c 구현 기록 43.8절 14: 갤러리 self-test Application에 실제 창과 같은 벡터 resolver를 단다). 개정 13(2026-12-10 — LQ4c 세부 결정 43.8절 8: `SetShapeImage`는 빈 키를 거부하고 지우기는 `ClearShapeImage`, 위젯 `shapeImage`는 벡터 이미지 키 경로 문자열(기존 경로 속성이 없어 새로 정함), 갤러리 SVG 둘을 데모 아이콘에 더함). 개정 12(2026-12-10 — LQ4b 구현 기록 43.8절 13: self-test 191의 경계 띠는 느슨한 허용 차(측정), 셰이더 다시 만들기가 유리 slot을 옮기지 않던 것을 고침). 개정 11(2026-12-10 — LQ4b 세부 결정 43.8절 4·5·6·9: 화소 크기는 `MaxVectorImagePixels` − 2·spread로 자르고 spread 배율은 두 열 길이 중 큰 값, 유리 명령의 `DrawCommand::resource`가 거리장 페이지(텍스처 풀기 경로 공유), 텍셀 크기는 셰이더 `GetDimensions`, self-test 191은 같은 자리 두 번 그려 비교·194는 batch만). 개정 10(2026-12-10 — LQ4a2 구현 기록 43.8절 12: `ResolveDistanceField` 기본 구현은 Unsupported, 띠를 더한 변도 `MaxVectorImagePixels` 안, `FontAtlasPage` 화소 byte 수 판, 오류 이름 NotSupported → Unsupported). 개정 9(2026-12-10 — LQ4a1 구현 기록 43.8절 11: 거리장 만들기는 TinySDF 대신 경계 조각 dead reckoning(0·1 화소는 화소 변, 부분 덮임은 Gustavson 덮임-거리 관계의 접선 조각), 측정 오차, LQ4a를 LQ4a1·LQ4a2로 나눔). 개정 8(2026-12-10 — LQ4 세부 설계 43.8절: 거리장은 R16Float 부호 거리(필드 화소), TinySDF식 덮임 EDT `raster::BuildSignedDistanceField`, 벡터 atlas 거리장 페이지·`ResolveDistanceField`, 모양마다 거리장 칸·명령당 거리장 페이지 하나, 상수 버퍼 512 byte, self-test 190–194, 단계 LQ4a–d). 개정 7(2026-12-09 — LQ3c 구현 기록 43.7절 10: 멤버는 그리기 때 조상 그룹을 찾고, 그룹 배치·스타일 변경이 멤버를 다시 기록, 갤러리 행은 움직이는 원). 개정 6(2026-12-09 — LQ3b 구현 기록 43.7절 9: 루트 상수 112 byte, 모양 상수 버퍼 묶기 실패는 그리지 않고 Error). 개정 5(2026-12-09 — LQ3a 구현 기록 43.7절 8: 명령 불투명도는 모양마다 곱해 두고 GlassDraw에 따로 두지 않음). 개정 4(2026-12-09 — LQ3 세부 설계 43.7절: smooth min 식·법선·모양별 α, 그룹 키로 batch에서 합치기, 모양 상수 버퍼 384 byte, GlassGroup 요소, self-test 104–109, 단계 LQ3a–c). 개정 3(2026-12-09 — LQ2 구현 기록 43.6절 끝: 테마 이름은 "Glass" 하나, 명시 스타일·`UseThemeStyle`, 갤러리 두 행, 43.2절 매끄러움을 남는 자리만큼 줄여 원·캡슐은 원호). 개정 2(2026-12-09 — LQ1 구현 기록 43.5절 7: 유리 풀 칸 이름 `glassIndex`·`PaintRecordPools`, 유리 기록은 캐시가 다시 조립, 상수 128 byte(Graphics 상한)·자체 VS, self-test를 LQ1로 당기고 실패 111–119). 개정 1(2026-12-09 — 설계).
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
  - 곡선은 반경 r 안에 머문다(q를 h − r에서 잰다). 그래도 짧은 변에 비해 큰 반경은 squircle로 보이므로 겉모습 규칙으로 s를 줄인다(Figma 규칙 — 기하 필요가 아니다): s' = clamp(min(s, m / r − 1), 0, 1), m = min(h). 모서리마다 따로 구하고, r = 0이면 쓰지 않는다. r = m(원·캡슐)이면 s' = 0이라 원호다 — 큰 반경이 squircle로 보이지 않는다(LQ2 갤러리에서 확인한 고침).
  - q = max(|p| − (h − r), 0)이고, d = ‖q‖ₑ − r + min(max(qx', qy'), 0)이다. qx'·qy'는 자르기 전 값이다.
  - e > 2이면 d는 정확한 유클리드 거리가 아니다. 모서리 대각 방향 오차는 기본 s 0.6(e 3.8)에서 약 15%다(리뷰 계산) — 턱 단면이 모서리에서 그만큼 좁거나 넓다. 가장자리 안티에일리어싱은 d의 화면 미분으로 1픽셀 폭이라 오차가 보이지 않는다.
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

- 순서: 굴절 표본 → 채도 → 밝기 → 밝기 상한(43.12절) → 색조 → 반사광 → 원본과 섞기다.
- 채도 v: 선형 Rec.709 휘도 Y에서 c' = Y + (c − Y) · v다. 1이 그대로이고 Apple식 vibrancy는 1.4–1.8이다.
- 밝기 β: c' · β다.
- 색조 (rgb, a): lerp(c', rgb · A, a)다. A는 굴절 표본의 alpha다. 대상은 premultiplied라 색조·반사광도 A를 곱한다 — 투명한 오프스크린 위에서 rgb > alpha가 되지 않는다(43.10절 1).
- 반사광:
  - 빛 방향 L은 화면 공간 각도다. 0°는 오른쪽이고 시계 방향(y 아래)으로 잰다. 여러 유리와 회전한 유리가 같은 빛을 받는다.
  - 지역 법선을 화면 공간으로 바꿔 쓴다(지역 → 화면 미분의 역전치).
  - 가장자리 띠 w(지역 단위)다. band = 1 − smoothstep(0, w, −d)이다.
  - 빛 쪽 반사광 = band · 세기 · max(0, n·L)²이고, 반대쪽 = band · 반대 세기 · max(0, −n·L)²다. Apple처럼 양쪽 가장자리가 다 빛난다.
  - 결과에 흰색 × A로 더한다.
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
| highlightLimit | 0 | 밝기 상한 M(0은 없음 — 43.12절) |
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
   - 모양마다 불투명도 α가 있다(위젯 하나만 나타나고 사라지는 애니메이션). 깊이 h로 섞지 않는다(43.10절 2). 소속도 m_i = clamp(1 − d_i / k, 0, 1)(안쪽 1, 바깥 k에서 0, k = 0이면 d_i ≤ 0일 때 1)이고 α = max_i(α_i · m_i) / max_i m_i다. 모든 m_i가 0이면 가장 가까운(d_i 최소) 모양의 α다.
   - k = 0이면 h는 계단이고 d = min(a, b)다(합치지 않고 겹치기만 한다).
   - 모양을 차례로 합친다(첫 모양부터 왼쪽 접기). 순서에 따라 값이 조금 다르지만 k가 모양 크기보다 작으면 보이지 않는다.
   - 접을 때마다 최대 k/4 바깥으로 부풀어, 모양 n개는 최대 (n − 1)·k/4다(43.10절 3). 명령 영역(정점 사각형·흐림 영역)은 모양 경계 합집합을 (n − 1)·k/4 넓힌 사각형이다(혼자인 유리는 0).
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

- 모양을 거리장 텍스처로 준다. 해석 모양(43.2절)과 같은 명령·같은 접기(43.7절 1)를 지나므로, 별·하트 같은 모양도 굴절·반사광·합치기가 그대로다.
- 거리장의 출처는 둘이다.
  - 벡터 이미지(`VectorImageResolver`)를 그릴 화소 크기로 래스터할 때 만든다(LQ4a–c).
  - 텍스처 에셋의 alpha에서 쿠킹할 때 만든다. 텍스처 처리 담당 세션의 영역이라 LQ4a 착수 때 쿠킹 선택을 요청하고, 런타임 연결(LQ4d)은 그 뒤다.

1. **인코딩.**
   - 값은 부호 있는 거리 그 자체(필드 화소 단위, 안쪽 음수)이고 형식은 `R16Float` 한 채널이다.
   - 개정 1의 "alpha 0.5 경계(글꼴 SDF식 8bit)"를 바꾼다. 유리는 경계만이 아니라 턱 폭 안쪽 거리와 기울기(법선)를 쓴다. 8bit로 spread 32 화소를 담으면 한 단계가 0.25 화소이고, 중심 차분 기울기가 흔들려 굴절에 띠가 보인다. half float는 64 화소에서 약 0.03 화소 정밀도이고 OpenGL ES 3.0에서도 bilinear가 된다.
   - `UiTextureFormat::R16Float`를 더한다(Graphics `R16Float`, 화소 2 byte). sampling 뜻은 쓰지 않는다(유리 셰이더만 읽는다).
2. **만들기 `raster::BuildSignedDistanceField`(RasterCodec).**
   - 덮임(0..1) 격자에서 부호 거리를 만드는 공용 함수다. 벡터 atlas(UiRender)와 텍스처 쿠킹(TextureTools) 둘 다 쓰므로 Core만 의존하는 래스터 모듈에 둔다(공용 기능 중복 금지). 이름공간은 모듈과 같은 `rocks::raster`다.
   - 식(경계 조각 dead reckoning — 개정 9에서 TinySDF를 바꿈, 아래 11): 경계를 품는 화소마다 경계 조각 하나를 둔다. 반대쪽 0·1 이웃(4 방향)과 맞닿은 0·1 화소는 맞닿은 화소 변 그 자체다. 부분 덮임 화소는 Sobel 덮임 기울기를 법선으로, 덮임과 법선 방향에서 경계까지 거리를 구해(Gustavson·Strand 2011 edgedf) 그만큼 옮긴 점을 지나는 반길이 0.5 화소의 접선 조각이다. 조각을 8 이웃으로 두 번 훑어(8SSEDT 순서) 퍼뜨리며 받은 조각까지의 실제 거리를 다시 재고, 안쪽(덮임 > 0.5) 화소는 부호를 뒤집는다. 격자 밖은 덮임 0이다.
   - 정확도(경계에서 6 화소 띠): 축에 나란한 0·1 경계와 그 모서리는 float 오차 안에서 정확하다. 부분 덮임 원(반경 6.3·12.4·25.1)은 0.05 화소 안이다. 부분 덮임의 날카로운 바깥 모서리(0.4 rad 회전 정사각형)는 0.34 화소다 — 덮임만으로는 모서리가 얼마나 뾰족한지 알 수 없다.
   - 인자: 덮임 `Span<const float>`, 너비·높이, 출력 `Span<float>`(같은 크기). 크기 0·길이 불일치·비유한 덮임은 InvalidArgument다. 작업 버퍼는 호출자가 주는 allocator가 아니라 모듈 기본 allocator다.
   - 거리는 자르지 않는다. 자르기·half 변환은 쓰는 쪽이 한다.
3. **벡터 atlas 거리장 페이지(UiRender `VectorImageAtlas`).**
   - `VectorImageResolver::ResolveDistanceField(key, width, height, spreadPixels)` → `ResolvedDistanceField { SlotHandle resource; Box2<float> uv; uint32 width; uint32 height; uint32 spreadPixels; }`.
   - 래스터는 (width + 2·spread) × (height + 2·spread) 화소이고 그림은 가운데 width × height에 그린다. uv는 그림 영역(가장자리 spread 제외)이다. spread 띠는 같은 페이지 안에 있어 셰이더가 uv를 spread만큼 넓혀 자른다.
   - 덮임은 색 래스터와 같은 경로(nanosvg·생성 이미지)의 alpha다. 생성 이미지(색상환)도 같다.
   - 키는 (그림, 너비, 높이, spread)다. 거리장 페이지(1024×1024 R16Float)는 색 페이지와 따로 세고, 한도(`MaxVectorAtlasPages`·`MaxVectorStandaloneImages`)와 `Revision`·`AdvanceFrame` 비우기 규칙은 같다(넘으면 둘 다 비운다).
   - 오류: 모르는 키 NotFound, 크기 0·spread 0 또는 `MaxGlassFieldSpreadPixels` 초과 InvalidArgument, 래스터·atlas 실패는 그 오류다.
4. **모양 값과 기록(UiCore).**
   - `GlassShape`에 `VectorImageKey fieldImage`(비면 해석 모양)와 기록이 채우는 `GlassShapeField field { SlotHandle resource; Box2<float> uv; Vec2 distanceScale; float spreadPixels; }`를 더한다. distanceScale은 축마다 필드 화소 → 명령 공간 단위(rect 크기 / 화소 크기)다(43.10절 7 — 처음엔 두 축 평균이었다).
   - 거리장 모양의 cornerRadius는 0이어야 한다(아니면 InvalidArgument — 무시하지 않는다).
   - `PaintList::TryAddGlass`가 fieldImage를 푼다. 화소 크기는 벡터 brush와 같다(rect 크기 × 그룹 공간 render 두 열 길이, 반올림). 범위는 1..`MaxVectorImagePixels` − 2·spread다(띠를 더한 변이 resolver 한도 안 — 12). resolver가 없거나 거리장을 만들지 않으면(`ResolveDistanceField` 기본 구현) Unsupported이고 목록은 그대로다(벡터 brush처럼 조용히 넘기지 않는다).
   - fieldImage가 비면 기록은 field를 비운다(호출자가 준 field 값은 쓰지 않는다).
   - spread(필드 화소) = clamp(ceil(mergeDistance × 배율(두 열 길이 중 큰 값)) + `GlassFieldSpreadMarginPixels` 2, `MinGlassFieldSpreadPixels` 4, `MaxGlassFieldSpreadPixels` 64)다. 거리장은 그림 전체를 재므로 안쪽은 어디서나 정확하고, 띠는 바깥(합칠 거리와 안티에일리어싱)만 담으면 된다(43.10절 9 — 처음엔 턱·띠 폭도 넣었다). 64에서 잘리면 그 바깥은 아래 6의 하한으로 근사한다(큰 k는 덜 부드럽게 이어진다).
5. **batch.**
   - 한 GlassDraw는 거리장 텍스처를 하나만 묶는다. 같은 그룹 키·clip·스타일·공간이어도 거리장 페이지가 다른 멤버는 새 명령을 시작하고 `DrawBatch::GlassFieldPageSplits()` 누계를 올리며 처음 한 번 Warning이다(8개 넘침과 같은 규칙). 해석 모양만인 명령은 페이지가 없다.
   - `GlassDraw`에 `SlotHandle fieldResource`를 더한다. 유리 명령의 `DrawCommand::resource`도 이 값이다 — 렌더러가 다른 텍스처 명령과 같은 길로 장치 텍스처를 풀고, 준비되지 않은 페이지를 읽는 유리는 그 명령처럼 건너뛴다.
   - 거리장 모양의 명령 영역은 rect다(그림은 rect 안에 그린다). 합치기 여유 k/4는 43.7절 1과 같다.
6. **셰이더(`UiGlassShape.rsh`·`UiGlass.rsf`).**
   - 상수 버퍼 `UiGlassShapes`에 `GlassShapeField[8]`(float4 uv min·max)을 더하고, `GlassShapeOpacity[i]`의 yz를 (거리장이면 1·spread 화소)로 쓴다. 거리장 모양은 반경이 없어 `GlassShapeRadii[i]`의 xy에 축별 distanceScale을 싣는다(43.10절 7). 384 → 512 byte다.
   - 텍스처 `UiGlassField`(거리장 페이지, 없으면 1×1 더미 R16Float — 어느 모양도 읽지 않는다)를 더한다. 더미는 유리 파이프라인과 함께 만들고 놓는다(null handle은 흰 텍스처로 묶이며 장치가 센다 — 쓰지 않는다). 텍셀 크기는 셰이더가 `GetDimensions`로 구한다(페이지 크기를 상수에 싣지 않는다).
   - 거리장 모양의 거리: uv = lerp(uv min, uv max, (p − rect.min) / rect 크기)를 uv 영역을 spread 화소만큼 넓힌 사각형으로 자르고 bilinear로 읽은 필드 화소 값 f를 명령 공간으로 바꾼다. 법선 방향의 축별 배율을 쓴다: ĝ = 정규화한 텍셀 기울기, G = (ĝx / sx, ĝy / sy)이면 거리 = f / ‖G‖, 법선 = G / ‖G‖다(sx = sy면 f · s). 기울기가 짧으면(가운데 능선) 거리 = f · min(sx, sy), 법선 0 벡터다. 이 값과 rect 상자 거리(반경 0) 중 큰 값을 쓴다 — 모양은 rect 안에 있어 상자 거리가 바깥에서 참 거리의 하한이라, spread 밖이나 잘린 uv에서도 거리가 너무 작아지지 않는다.
   - 법선: ±1 텍셀의 네 표본 중심 차분 기울기를 위처럼 축 배율로 나눠 정규화한다. 길이가 `GlassMinNormalLength`보다 짧으면(가운데 능선) 0 벡터다 — 그 자리는 t = 1 근처라 굴절·반사광이 0이다. 위 상자 거리가 이긴 자리는 상자 법선이다.
   - 접기·턱·굴절·빛은 해석 모양과 같다.
   - 엔진 셰이더 상수·텍스처가 바뀌어 GalleryContent를 다시 쿠킹한다.
7. **CPU 기준.** `SampleGlassFieldShape(local, shape, fieldPixels, fieldWidth, fieldHeight)`가 셰이더와 같은 식(bilinear·네 표본 법선·상자 하한)이고, `SampleGlassGroup`이 거리장 모양을 받는다. 단위 시험은 손 계산과 비교한다.
8. **요소·위젯·갤러리.**
   - `GlassSurface::Args::shapeImage`·`SetShapeImage(VectorImageKey)`·`ClearShapeImage`·`GetShapeImage`. 비면 해석 모양이다. `SetShapeImage`에 빈 키는 InvalidArgument다(지우기는 `ClearShapeImage` — 뜻이 둘인 값을 받지 않는다). 거리장 모양이면 cornerRadius는 쓰지 않는다(기록 때 0 — 반경 값은 남아 지우면 다시 쓴다).
   - `GlassSurfaceWidget` 속성 `shapeImage`는 벡터 이미지 키 경로 문자열이다(아이콘 루트 기준, 확장자 없음 — `VectorImageKey::FromPath`의 입력). 위젯에 벡터 이미지 경로 속성이 아직 없어 이것이 첫 방식이다(키 해시가 아니라 경로를 저장해 애셋에서 읽을 수 있게). 빈 문자열은 해석 모양이고, `SetShapeImage(StringView)`·`ClearShapeImage`다.
   - 갤러리 Effects "Liquid Glass (shape)" 행: 줄무늬 배경 위 별·하트 SVG 유리와, 그룹 안에서 원과 합쳐지는 별. SVG는 데모 아이콘 `UiDemo/GlassStar`·`UiDemo/GlassHeart`(Programs/UiDemo/Content/Icons)다.
9. **self-test `VerifyGlassField`(실패 190–194 — 120번대는 Viewport self-test가 쓴다).**
   - 190 그리기 실패.
   - 191 SVG 원 거리장 유리와 같은 크기 해석 원 유리(반경 = 반 변)를 같은 자리에 따로 그렸을 때 유리 사각형 안 픽셀의 차가 허용 오차(채널당 6/255)를 넘음 — 거리·법선·굴절이 해석 모양과 맞는지 본다. 배경은 x로 빨강, y로 초록이 변하는 화소 상자 기울기라 밀림 오차가 색 차로 바로 보이고 줄무늬처럼 경계에서 튀지 않는다. 화소 가운데가 경계에서 0.5 화소 안인 띠는 32/255로 본다(아래 13).
   - 192 모양 밖(rect 안, 원 밖 모서리) 픽셀이 원본이 아님.
   - 193 거리장 모양과 해석 상자가 그룹에서 합쳐져 틈이 이어지지 않음.
   - 194 거리장 페이지가 둘인 멤버를 명령 하나로 묶음(그리지 않고 batch만 본다 — 페이지보다 큰 두 그림은 단독 텍스처 둘이다). `GlassFieldPageSplits`가 오르지 않아도 실패다.
10. **단계.**
    - LQ4a1: `raster::BuildSignedDistanceField`·시험(원 셋·상자·회전 정사각형·빈·꽉 찬 격자·잘못된 입력). 텍스처 세션에 push를 알린다(alpha → 거리장 쿠킹 선택은 그 세션이 이 함수로 만든다).
    - LQ4a2: `UiTextureFormat::R16Float`, `FontAtlasPage` 화소 byte 수 지정, atlas 거리장 페이지·`ResolveDistanceField`·시험.
    - LQ4b: `GlassShape` 거리장 칸·`TryAddGlass` 풀기·batch 페이지 나눔, 셰이더·상수 512 byte·`UiGlassField`, CPU 기준·시험, `VerifyGlassField`. GalleryContent 다시 쿠킹.
    - LQ4c: `GlassSurface`·위젯 `shapeImage`, 갤러리 행, 스냅샷 확인.
    - LQ4d: 텍스처 에셋 거리장(쿠킹 선택이 생긴 뒤) — 에셋 brush(41.16절)처럼 텍스처 자원과 spread 메타를 모양에 연결한다. 세부는 아래 16이고 LQ4d1·LQ4d2로 나눈다.
11. **LQ4a1 상태(2026-12-10).**
    - 개정 8의 TinySDF식(바깥·안쪽 제곱 거리 격자 + Felzenszwalb 변환)을 구현해 재 보니 0·1 경계가 반 화소 밀리고(경계를 화소 중심 사이가 아니라 화소 중심에 둠) 안쪽 오차가 0.2 화소였다. 경계점 하나만 퍼뜨리는 dead reckoning으로 바꾸자 0·1 경계는 정확해졌으나, 굽은 경계 바로 밖에서 두 경계점 사이에 낀 화소가 0.3 화소 멀게 재졌다(점 간격 약 1.4 화소). 점마다 법선을 함께 두고 반길이 0.5의 접선 조각까지 재어 위 2의 정확도가 되었다. 반길이를 0.7·1.0으로 늘리면 원은 비슷하고 바깥 모서리가 0.47·0.59로 나빠졌다.
    - 작업 버퍼는 화소당 16 byte(조각 점·법선 float 넷)이고 모듈 정적 `SystemAllocator`에서 호출 동안만 잡는다. 출력 칸을 거리 버퍼로 같이 쓴다.
    - 시험 `RasterDistanceFieldTests.cpp` 다섯: 0·1 상자 전 화소 정확(1e-4), 원 셋 0.08, 회전 정사각형 0.4, 빈 격자는 모두 `DistanceFieldUnreached`·꽉 찬 격자는 격자 사각형, 잘못된 입력은 InvalidArgument와 출력 그대로.
12. **LQ4a2 상태(2026-12-10).**
    - `VectorImageResolver::ResolveDistanceField`는 순수 가상이 아니라 기본 구현이 Unsupported다. 색 brush만 푸는 시험 대역(UiCore·UiFramework·UiRemoteImage 시험 다섯)을 고치지 않는다. 오류 이름은 ErrorCode에 있는 Unsupported다(설계의 NotSupported는 없는 이름).
    - 띠를 더한 변((width + 2 · spread), (height + 2 · spread))이 `MaxVectorImagePixels`(2048)를 넘으면 InvalidArgument다. 단독 텍스처도 GL ES 3.0 보장 크기 안에 두기 위해서다. 그래서 LQ4b의 `TryAddGlass`는 거리장 화소 크기를 `MaxVectorImagePixels` − 2 · spread로 자른다.
    - 상수 `MaxGlassFieldSpreadPixels`(64)는 UiCore `ResolvedDistanceField.h`에 있다(resolver 검사와 LQ4b spread 식이 같이 쓴다).
    - `text::FontAtlasPage::TryCreate(allocator, width, height, bytesPerPixel)`를 더했다(1..`MaxFontAtlasBytesPerPixel` 16, 밖이면 InvalidArgument). 페이지는 내용 종류 대신 화소 byte 수를 들고, 쓰는 곳이 없던 `Content()`는 `BytesPerPixel()`로 바꿨다. 글꼴 판은 그대로 이 판을 부른다.
    - atlas는 색·거리장 공용 `State::Rasterize`(nanosvg·생성 이미지 세 경로)와 `State::Place`(형식이 같은 atlas 페이지만 찾고, 없으면 새 페이지, 한 변에 들지 않으면 단독 텍스처)로 나눴다. 거리장 덮임은 그 RGBA의 alpha / 255이고 half는 `Float16::FromFloatClamped`(빈 그림의 `DistanceFieldUnreached`는 half 최댓값으로 포화)를 little-endian 2 byte로 쓴다. 래스터 횟수(`RasterCount`)는 거리장도 센다.
    - atlas 여백 1 화소는 0(= 거리 0, 경계)이다. bilinear가 여백을 읽지 않게 하는 것은 셰이더 몫이다 — LQ4b는 uv를 spread만큼 넓혀 자를 때 반 텍셀 안쪽으로 자른다.
    - 시험: `VectorImageAtlasTests.cpp` 셋(R16Float 페이지·uv 폭·0·1 경계 거리 ±0.5·−7.5·띠 모서리 4.95·같은 키 재사용·spread가 다르면 새 자리·색 페이지와 분리·Upload / 잘못된 입력과 기본 구현 Unsupported / 거리장 페이지를 색과 따로 세어 한도 넘을 때 둘 다 비움), `GlyphCacheTests` 화소 byte 수 판, `LaneUiRendererTests` R16Float 만들기·갱신·크기 검사.
13. **LQ4b 상태(2026-12-10).**
    - UiCore: `GlassShapeField`·`GlassShape::fieldImage`·`field`, `GlassDraw::fieldResource`, `GlassFieldSpreadMarginPixels`·`MinGlassFieldSpreadPixels`(`GlassPaint.h`). `PaintList::ResolveGlassField`가 반경·resolver를 검사하고 spread·화소 크기를 정해 푼다. `DrawBatch::GroupGlass`는 페이지가 다른 멤버에서 새 명령을 시작하고 `GlassFieldPageSplits`를 올리며 처음 한 번 Warning이고, 유리 명령의 `resource`가 페이지다.
    - UiRender: `GlassFieldPage`·`SampleGlassFieldShape`·`GlassFieldTexelInset`, `SampleGlassGroup`의 `fieldPage` 인자, `GlassShapeConstants` 512 byte(`fields` 배열, opacity yzw). `UiGlassFieldName`, 렌더러의 `glassFieldSlot`·1×1 R16Float 더미(파이프라인과 함께 만들고 놓는다). 셰이더 다시 만들기(`ReloadShaders`)가 `glassShapesSlot`을 새 파이프라인 값으로 옮기지 않던 것을 함께 고쳤다(거리장 slot도 옮긴다, 더미는 옛 것을 쓴다).
    - 셰이더: `UiGlassShape.rsh` `GlassFieldDistance`(텍셀 크기 `GetDimensions`, 띠까지 넓히고 반 텍셀 들여 자름, 네 표본 법선, 상자 하한), `UiGlass.rsf` `GlassShapeField[8]`·`UiGlassField`. GalleryContent를 다시 쿠킹했다(세 backend 엔진 셰이더 라이브러리에 `UiGlassField`).
    - self-test 191 측정: 반경 20 원에서 경계 바로 안 화소(가운데 거리 −0.088)의 거리장 값이 +0.009였다(약 0.1 화소 — nanosvg가 원을 안쪽 다각형으로 그린 오차가 0·1 경계 정확도 위에 더해짐). 턱 기울기가 경계에서 무한이라 해석 원은 그 화소를 크게 밀고 거리장 원은 밖이라 원본을 보여 19/255 차가 났다(16 화소, 모두 같은 거리의 대칭 자리). 그 밖의 화소는 모두 6/255 안이라, 화소 가운데가 경계에서 0.5 화소 안인 띠만 32/255로 보고 나머지는 6/255를 유지한다.
    - 시험: `UiFramework_GlassFieldShapeResolvesField`(화소 크기·spread 34·하한 4·상한 64·띠를 뺀 화소 상한·해석 모양 field 비움), `UiFramework_GlassFieldShapeRejects`(resolver 없음·색 전용 Unsupported, 모르는 키 NotFound, 반경 InvalidArgument), `UiFramework_GlassFieldPagesSplitGroup`(해석 멤버는 어느 페이지에도, 다른 페이지는 새 명령·나눔 1, 명령 resource = 페이지), `UiRender_GlassFieldShapeMatchesHandValues`(선형 장 bilinear·법선·상자 하한·띠 밖 자르기·평평한 장 법선 0·빈 페이지), `UiRender_GlassShapeConstantsPackFields`. UiDemo `VerifyGlassField` 190–194 통과, 갤러리 Effects의 유리 세 행은 스냅샷에서 그대로다.
14. **LQ4c 상태(2026-12-10).**
    - UiFramework: `GlassSurface::Args::shapeImage`·`SetShapeImage`(빈 키 InvalidArgument)·`ClearShapeImage`·`GetShapeImage`. 그리기는 모양 이미지가 있으면 반경 0·`fieldImage`로 기록한다(그룹 멤버도 같다 — 반경 값은 남는다).
    - UiWidget: `GlassSurfaceWidget` 속성 `shapeImage`(String 경로, ids 등록)·`SetShapeImage(StringView)`·`ClearShapeImage`·`GetShapeImage`, `ApplyProperties`가 경로를 키로 바꿔 요소에 넣는다.
    - 갤러리: 데모 아이콘 `UiDemo/GlassStar`·`UiDemo/GlassHeart` SVG, Effects "Liquid Glass (shape)" 행(별·하트, 그룹 안 원과 별 — 합칠 거리 24, 틈 6). 스냅샷에서 별·하트 안쪽이 흐리고 굴절하며 반사광이 윤곽을 따르고, 원과 별이 목으로 이어지는 것을 확인했다.
    - 갤러리 self-test(`VerifyGallery`)의 Application이 벡터 resolver 없이 그려, 모양 이미지 유리의 Unsupported로 Effects 탭 그리기가 실패했다(293 — UI Material 행 단계의 "tab"). 실제 창과 같게 데모 아이콘 atlas를 resolver로 단다(인자 `VectorImageResolver& icons`). 그 뒤 벡터 brush도 실제 창처럼 래스터된다.
    - 같은 때 engine-runtime 병합(텍스처 거리장 쿠킹 TP8의 `TexturePlatformData` 형식 변경)으로 GalleryContent를 다시 쿠킹해야 머티리얼이 읽혔다(그 전 self-test 16).
    - 시험: `UiFramework_GlassSurfaceShapeImageRecordsFieldShape`(그룹 멤버 반경 0·페이지·지우면 반경 복귀·빈 키 거부), `UiWidget_GlassSurfaceShapeImageReachesElement`(경로 보존·키 전달·빈 경로 거부·지우기·다시 만들기). UI 시험 798 통과, UiDemo self-test 0.
15. **유리 텍스처 slot(2026-12-10, 렌더 세션).**
    - 값 1 layout의 slot은 backend 위치다(ShaderSystem 16.1절 SSD30). Vulkan은 한 단계의 binding을 종류 순서(상수 버퍼 → 구조화 → storage image → SRV 텍스처 → 샘플러)로 이어 매긴다(ShaderSystem 7.2절 4항). LQ3b가 `UiGlassPixel`에 상수 버퍼 `UiGlassShapes`를 더한 뒤로 Vulkan의 유리 `UiBackdrop`·`UiBlurResult`는 1·2이고 흐림 합성은 0·1이다. D3D(t·b register가 따로)와 GLES(유닛)는 같아 드러나지 않았다.
    - `BuildPipelines`가 유리 slot이 흐림 합성과 같기를 요구해 Vulkan에서 UI 렌더러 Open이 InvalidArgument로 실패했다(Sandbox `--self-test`의 Vulkan 화면·쿠킹 화면·텍스처 장면 전부).
    - 고침: 유리는 자기 slot(`glassBackdropSlot`·`glassResultSlot`)을 layout에서 찾아 묶는다. 같은 slot 요구는 같은 묶기 코드를 쓰는 것끼리(이미지·마스크·보관, 사슬 두 셰이더)만 남는다. 배경 텍스처를 복사 대상으로 쓰기 전에 내리는 자리(`CopyBackdrop`·구간 끝 복사)는 흐림 합성 배경 slot과 유리 배경·결과 slot을 모두 내린다(세기 0 유리는 결과 slot에도 배경을 묶는다). 셰이더 다시 만들기는 두 slot도 새 파이프라인 값으로 옮긴다.

16. **LQ4d 세부 설계(2026-12-10 — 개정 16).** 텍스처 에셋 거리장(AssetSystem 12.18절 TP8)을 유리 모양으로 잇는다. 길은 에셋 brush(41.16절)와 같다 — 요소가 lease로 텍스처를 읽고, Ready면 UI 텍스처 id를 모양에 싣는다.
    - **메타 전달.**
      - WorldIntegration `TextureRenderInfo`에 `TextureDistanceFieldMeta distanceField`를 더한다. `TextureRenderCache`가 크기·mip 수와 함께 `platformData.distanceField`를 옮긴다(렌더 세션 파일 — 칸 하나를 더하고 그 세션에 알린다).
      - UiFramework `UiAssetState`에 `UiAssetDistanceField distanceField { uint32 spread = 0; Vec2 contentSize{}; }`를 더한다. UiFramework는 텍스처 모듈을 모르므로 UI 쪽 값이다. spread 0은 거리장이 아니다.
      - `UiAssetBrushes::UpdateTexture`가 메타를 기록에 옮기고 `Find`가 돌려준다. 메타가 있는데 형식이 `R16Float`가 아니면 Failed(CorruptData)다. 쿠킹 검증(TP8 6)이 막는 조합이라, 오면 읽은 데이터가 깨진 것이다.
    - **모양 값(UiCore).**
      - `GlassShape`에 `GlassFieldTexture fieldTexture { UiTextureId texture; Vec2 contentSize; float spreadPixels; }`를 더한다. texture가 null이 아니면 텍스처 거리장 모양이다.
      - `PaintList::TryAddGlass`가 field를 채운다.
        - resource = texture.
        - uv = 여백을 뺀 안쪽 (s / (c + 2s)) .. ((s + c) / (c + 2s)), 축마다 c = contentSize, s = spread.
        - distanceScale = 0.5 · (rect 너비 / c.x + rect 높이 / c.y).
        - spreadPixels = s.
        - resolver를 부르지 않는다.
      - 오류(목록은 그대로):
        - fieldImage와 fieldTexture를 함께 줌: InvalidArgument. 출처가 둘이면 어느 것을 쓸지 뜻이 둘이다.
        - spread ≤ 0 또는 비유한, contentSize ≤ 0 또는 비유한: InvalidArgument.
        - cornerRadius ≠ 0: InvalidArgument(벡터 모양과 같다).
      - spread는 쿠킹 값을 그대로 쓴다.
        - 안쪽 거리는 그림 전체에서 정확하다. 쿠킹 거리장은 자르지 않는다.
        - 바깥은 spread × distanceScale(명령 공간)까지만 정확하고, 그 밖은 상자 하한(위 6)이다.
        - 합칠 거리가 이보다 크면 덜 부드럽게 이어진다(벡터 모양의 64 상한과 같은 근사). 고치려면 에셋의 `distanceFieldSpread`를 올린다.
        - 실패가 아니라 정밀도라 경고하지 않는다. 대신 에디터 도움말(`GlassSurface::SetShapeAsset` 주석)에 적는다.
    - **요소(UiFramework `GlassSurface`).**
      - `Args::shapeAsset`, `SetShapeAsset(UiAssetKey)`(null은 InvalidArgument — 지우기는 `ClearShapeAsset`), `ClearShapeAsset`, `GetShapeAsset`.
      - 모양 출처는 하나다. `SetShapeAsset`은 모양 이미지를 지우고, `SetShapeImage`는 모양 에셋을 지운다. Args에 둘 다 있으면 만들기가 InvalidArgument다.
      - lease는 하나다. Image는 키를 바꿀 때 앞 그림을 유지하는 두 lease를 쓰지만, 유리 모양은 잘 바뀌지 않으므로 바꾸는 동안 그리지 않는다.
      - lease 얻기: `SetShapeAsset`과 `OnUiHostServicesChanged` 때 `host->AssetResolver()->Acquire`로 얻는다.
      - 그리기(`OnPaint`) — 에셋 모양이면:
        - 해석기 없음·Acquire 실패: 키마다 Warning 한 번, 그리지 않는다.
        - Loading: 그리지 않는다. Image가 읽는 동안 그리지 않는 것과 같다. 해석 모양으로 대신 그리지 않는다.
        - Failed: 그리지 않는다. 해석기가 이미 Warning을 남겼다.
        - Ready인데 텍스처가 아니거나 spread 0: 키마다 Warning 한 번("is not a distance field texture"), 그리지 않는다.
        - Ready 거리장: `fieldTexture`를 채우고 반경 0으로 기록한다. 그룹 멤버도 같다.
      - 상태 변화는 해석기 `Revision`이 Application 전체 다시 측정·그리기로 잇는다(41.16절 3).
    - **위젯(UiWidget `GlassSurfaceWidget`).**
      - 속성 `shapeAsset`은 `SoftObjectRef<Object>`다. ImageWidget `resource`와 같은 방식이다.
      - `SetShapeAsset(AssetId)`: null은 지운다(ImageWidget `SetResource`와 같다). `GetShapeAsset()`.
      - 출처는 하나다. 모양 에셋을 넣으면 `shapeImage`를 비우고, `SetShapeImage`는 모양 에셋을 비운다.
      - `ApplyProperties`에서 두 속성이 모두 차 있으면(손으로 고친 애셋) 위젯 Warning 한 번(`UiWidget.Glass`)을 남기고 모양 에셋을 쓴다. 원인을 알리는 대체다(개정 17 — 요소에 "그리지 않음" 상태를 따로 두지 않는다). 세터는 서로 비우므로 코드로는 생기지 않는다.
    - **갤러리.**
      - GalleryContent 텍스처 `/Game/Textures/T_UiGlassDrop`. 원본은 `Sources/GlassDrop.png`, 128×128 물방울 알파이고 RGB는 흰색이다. 설정은 `distanceField` true, spread 32(개정 18 — 그룹 합칠 거리 24를 덮도록), `maxTextureSize` 0이다. id는 `0b70a001-5c3e-4d21-9f6a-0000000000a3`이다.
      - Effects "Liquid Glass (asset)" 행:
        - 줄무늬 배경 위에 물방울 유리 하나.
        - 그룹 안에서 원과 합쳐지는 물방울 하나.
    - **self-test `VerifyGlassAsset`(실패 195–197, 에셋 brush self-test가 끝난 뒤 같은 갤러리 콘텐츠로 그린다).**
      - 195 그리기 실패, 또는 텍스처가 정해진 프레임 안에 Ready가 되지 않음.
      - 196 거리장 모양 판정 실패. 기울기 배경 위에서 둘을 본다.
        - 물방울 안쪽 경계 근처 화소가 원본과 달라야 한다(굴절).
        - rect 안 물방울 밖 모서리 화소는 원본이어야 한다.
      - 197 거리장이 아닌 텍스처(`T_UiSample`)를 모양 에셋으로 준 유리. 그리지 않고(rect 안 화소가 모두 원본) Warning이 한 번 남아야 한다.
    - **단계.**
      - LQ4d1: 메타 전달(`TextureRenderInfo`·`UiAssetState`·`UiAssetBrushes`), `GlassShape::fieldTexture`·`TryAddGlass`, `GlassSurface`·위젯, 단위 시험(UiCore·UiFramework·UiWidget·UiWorld). 렌더 세션에 `TextureRenderInfo` 칸을 알린다.
      - LQ4d2: 갤러리 텍스처·행, `VerifyGlassAsset`, 스냅샷 확인.

17. **LQ4d1 상태(2026-12-10).**
    - WorldIntegration: `TextureRenderInfo::distanceField`(`TextureDistanceFieldMeta`), `TextureRenderCache`가 업로드 게시 때 `platformData.distanceField`를 옮긴다.
    - UiFramework: `UiAssetDistanceField`(`IsDistanceField`·`==`)와 `UiAssetState::distanceField`. `GlassSurface::Args::shapeAsset`·`SetShapeAsset`·`ClearShapeAsset`·`GetShapeAsset`·`GetShapeAssetState`.
      - lease는 `ApplyStyles`(측정)와 `OnUiHostServicesChanged`에서 맞춘다(Image와 같은 자리). 측정에서만 해석기 없음·Acquire 실패를 알린다.
      - 다시 그리기는 status만 보지 않고 status·kind·texture·distanceField 넷이 바뀌면 한다. Ready에서 Ready로 텍스처나 메타만 바뀌어도 해석기 revision이 다시 측정을 부르기 때문이다.
      - 출처 하나: 세터가 서로 지우고, Args에 둘 다 있으면 `Construct`가 InvalidArgument다.
    - UiCore: `GlassFieldTexture`·`GlassShape::fieldTexture`. `PaintList`의 이름 없는 이름공간 `TextureGlassField`가 uv·배율·spread를 채운다. 반경 검사는 벡터 모양과 같은 `HasGlassCornerRadius`다.
    - UiWorld: `UiAssetBrushes`가 메타를 기록·`Find`로 옮기고, 메타가 있는데 R16Float가 아니면 Failed(CorruptData)다.
    - UiWidget: `GlassSurfaceWidget` 속성 `shapeAsset`(`SoftObjectRef<Object>`, ids 등록)·`SetShapeAsset(AssetId)`(null은 지움)·`GetShapeAsset`.
    - 시험:
      - `UiFramework_GlassTextureShapeRecordsField`: 안쪽 uv, 축마다 다른 배율의 평균, spread.
      - `UiFramework_GlassTextureShapeRejects`: 출처 둘, 반경, 그림 크기 0·음수, spread 0·Inf.
      - `UiFramework_GlassSurfaceShapeAssetDraws`: 읽는 중 안 그림, Ready 거리장은 반경 0·텍스처, 거리장 아님은 안 그림·Warning 한 번, 출처 서로 비움·lease 놓음, Args 출처 둘 거부.
      - `UiFramework_GlassSurfaceShapeAssetLateResolver`: 해석기 없음 Warning 한 번, 늦게 단 해석기에서 얻음.
      - `UiWidget_GlassSurfaceShapeAssetReachesElement`: 요소 전달, 출처 서로 비움, null 지움, 다시 만들기.
      - `UiWorld_AssetBrushesDistanceFieldTexture`: R16Float 한 mip 쿠킹 패키지를 실제 캐시로 읽어 메타·여백 포함 크기가 상태에 옴, 보통 텍스처는 메타 없음.
      - UI 시험 804, `TextureRenderCache` 시험 7 통과.
    - CorruptData 갈래는 시험하지 않는다. 쿠킹 로드 검증(`TexturePlatformData::Validate`)이 그 조합을 먼저 거부해, 실제 캐시로는 닿지 않는 방어다.

18. **LQ4d2 상태(2026-12-10).**
    - 갤러리 콘텐츠:
      - `Sources/GlassDrop.png`: 원 (64, 80)·반경 42와, 꼭짓점 (64, 10)에서 원에 접하는 원뿔의 합이다. 4×4 표본 덮임을 알파로 둔다.
      - `T_UiGlassDrop`(id `…a3`): `distanceField` true, spread 32이고, 192×192 R16Float로 쿠킹된다.
      - spread를 16에서 32로 올렸다. 그룹 물방울(90 단위)의 배율은 약 0.7이라, 16이면 바깥 거리가 11 단위까지만 정확해 합칠 거리 24에 못 미친다.
      - README 표와 다시 임포트 명령에 더했다.
    - UiDemo:
      - `GalleryAsset::GlassDropTexture`를 더하고, `StartAssetBrushes`가 T_UiSample과 함께 미리 상주시킨다. 그래서 self-test의 `SettleAssets`가 IO를 시간으로 기다리지 않는다.
      - Effects "Liquid Glass (asset)" 행: 물방울 유리 하나와, 그룹 안에서 원과 이어지는 물방울이다. 쿠킹이 없으면 행을 두지 않는다. 쿠킹 안내는 Asset Brush 묶음이 보인다.
    - self-test: 에셋 brush self-test(`VerifyAssetBrushes`)가 Warning 없음 검사 뒤 `VerifyGlassAsset`을 부른다(같은 Capture 길·같은 로그 계수기, `UiFramework.Glass` Warning을 따로 센다).
      - 장면: T_UiSample을 96×96으로 늘린 배경 위에 같은 크기 유리 하나다.
      - 판정: 유리가 없는 그림과 비교한다. 196은 몸통 안쪽 두 자리의 세 채널 차 합이 12 이상, 사각형 모서리와 몸통 왼쪽 밖 4.5 자리는 채널당 2 안이다. 197은 T_UiSample 모양의 그림 전체가 원본이고 유리 Warning이 한 번이다.
      - 설계의 "텍스처가 정해진 프레임 안에 Ready가 아님"은 `SettleAssets` 실패로 195에 든다.
    - 찾아 고친 결함: 첫 self-test가 196(모서리가 27만큼 바뀜)으로 실패했고, 스냅샷의 물방울이 사각형이었다.
      - 원인: UiRender `MakeGlassShapeConstants`와 `SampleGlassGroup`이 "거리장 모양인가"를 `fieldImage`(벡터 이미지 출처)로 판정했다. 텍스처 출처 모양은 상수에서 해석 상자(반경 0)가 됐다.
      - 고침: UiCore `IsGlassFieldShape`(풀린 `field.resource`가 있는가)로 두 곳이 같이 판정한다. 기록이 두 출처 모두 field를 채우기 때문이다.
      - 시험: CPU 기준 시험 도우미는 출처 칸 대신 자원을 채운다. `UiRender_GlassShapeConstantsPackFields`에 텍스처 출처는 거리장, 풀리지 않은 출처 칸만 있으면 해석 모양을 더했다.
    - 확인:
      - UI 시험 804 통과, UiDemo self-test 0(195–197 포함).
      - Effects 스냅샷: 물방울 안쪽이 흐리고 굴절하며 반사광이 윤곽을 따른다. 그룹의 원과 물방울이 목으로 이어진다. 기존 유리 행은 그대로다.

### 43.9 버린 대안

- **실제 3D 렌즈 메시 렌더링**: 버린다. UI 한 장에 과하고, 2D SDF 단면으로 같은 겉모습이 나온다.
- **모양마다 미리 만든 밀림 텍스처(SVG displacement map 방식)**: 버린다. 크기마다 텍스처가 필요하고 크기·반경 애니메이션에 맞지 않는다. 해석 SDF는 해상도와 상관없다.
- **사용자 UI 머티리얼로 구현**: 버린다. UI 머티리얼 pass는 배경 복사본·흐림 사슬을 읽지 못한다. 엔진 효과로 두고 값은 스타일로 연다.
- **유리 셰이더 안에서 직접 흐림**: 버린다. 18.9절 7과 같은 이유(표본 수)다.
- **지역 공간 빛**: 버린다. 회전한 유리마다 밝은 쪽이 달라 여러 유리가 한 빛을 받는 느낌이 깨진다.
- **밀림을 바깥쪽으로(배경을 끌어오는 모양)**: 버린다. η > 1 볼록 렌즈에서 수직 시선은 안쪽으로 꺾인다. 바깥으로 밀면 영역 밖 표본이 필요하다.

### 43.10 리뷰 반영(2026-12-11, 개정 19)

LQ1–LQ4d2 리뷰(묶음 둘)의 지적을 이렇게 고친다. 단계 이름은 LQR이다.

1. **premultiplied 색조·반사광.** 대상은 premultiplied인데 색조 `lerp(c, tint.rgb, a)`와 반사광 덧셈이 배경 alpha를 곱하지 않아, 투명한 오프스크린 위 유리가 rgb > alpha인 잘못된 값을 냈다. 색조는 `tint.rgb · A`, 반사광은 `× A`(A = 굴절 표본 alpha)다(43.4절). 불투명 대상(A = 1)의 결과는 바뀌지 않는다.
2. **겹친 멤버의 α.** 깊이 h로 섞으면 낮은 α 멤버가 겹친 다른 멤버 안에서 더 깊을 때 구멍이 나고, α가 0에 닿을 때 튄다. 43.7절 1의 소속도 최댓값 규칙으로 바꾼다.
   - 모양 안(m = 1)에서는 겹친 다른 멤버와 상관없이 자기 α 이상이다.
   - 두 모양 사이 목은 큰 α를 따른다(같은 α면 그 값).
   - α는 각 α_i에 연속이다. α 0인 멤버 자리 중 다른 모양에서 k보다 먼 곳은 원본 그대로다(self-test 107 유지).
   - 모든 m이 0인 자리는 가장 가까운 모양의 α다(k = 0의 계단과 같다). 합친 거리는 (n − 1)·k/4까지 부풀 수 있어 그런 자리에도 덮음이 생길 수 있기 때문이다.
   - 셰이더 접기는 (가중 α 최댓값, 소속도 최댓값, 가장 가까운 거리, 그 α)를 함께 나르고 끝에서 α를 정한다. CPU 기준 `SampleGlassGroup`도 같다.
3. **부풂 여유.** smooth min은 접을 때마다 최대 k/4 부푼다. 셋 이상이면 k/4 여유를 넘어(셋이면 약 0.39k) 정점 사각형 밖이 잘렸다. 여유는 (n − 1)·k/4다(43.7절 1).
4. **정점 사각형 AA 여유.** 유리·흐림 합성 정점 사각형이 모양 사각형과 같아, 경계가 픽셀 사이에 오면 바깥쪽 덮음 반(유리 0.5 화면 픽셀, 흐림 테두리 1 지역 단위)이 잘렸다.
   - 유리(`AppendGlassVertices`)와 BlurBackdrop 정점(`AppendVertices`)은 사각형을 지역 단위 e = max(1, 1 / 짧은 열 길이)만큼 넓힌다(`GlassAaMarginLocal` 1 — 1 지역 단위이자 화면 1 픽셀). 열 길이가 `MinAaMarginScale` 1e-4보다 작으면(보이지 않는 변환) 1이다.
   - 정점 지역 상자 칸의 위치는 넓힌 모서리 값이고(음수 가능), 크기 칸은 넓히기 전 크기다. 셰이더는 그 위치로 거리를 재므로 덮음은 같고, 사각형 밖 픽셀만 새로 그린다.
   - 흐림 영역(`FindBlurRegion`)은 정점에서 구하므로 함께 넓어진다. BlurToBuffer는 합성하지 않아 넓히지 않는다.
5. **풀리지 않은 거리장 유리.** 거리장 페이지가 준비되지 않은 유리 명령은 그리기에서 건너뛰는데, 구간 나누기와 흐림 사슬은 그대로 돌았다. 나누기 단계에서 `resource`가 있고 풀린 텍스처가 없는 유리 명령은 BlurToBuffer처럼 나누지 않는다.
6. **중첩 유리.** `FindGlassGroup`이 조상 GlassSurface를 지나 바깥 그룹까지 올라가, 유리 판 안의 유리 단추가 바깥 그룹에 합쳐졌다. 가장 가까운 조상 GlassSurface에서 멈춘다 — 그 안의 유리는 혼자(또는 그 판 안의 GlassGroup으로) 바깥 유리 위에 그린다.
7. **거리장 축별 배율.** `GlassShapeField::distanceScale`을 `Vec2`로 바꾼다. 정사각이 아닌 rect에 늘린 텍스처(쿠킹 128² 물방울을 200 × 100에)나 비균일 render 배율에서 법선이 기울고 턱 폭이 축마다 틀렸다. 거리·법선 식은 43.8절 6이고 CPU 기준·셰이더가 같다. 셰이더 상수는 거리장 모양의 반경 칸에 (sx, sy)를 싣는다(크기는 512 byte 그대로).
8. **벡터 거리장 크기 단위.** 키에 화소 크기가 들어 있어 크기 애니메이션 중 프레임마다 래스터·거리 변환·atlas 칸 잡기가 일어나고, 한도를 넘으면 atlas 전체가 비워졌다. 화소 크기를 `GlassFieldSizeStepPixels` 16 배수로 올린다(한도 `MaxVectorImagePixels` − 2·spread 안). 늘어난 만큼은 7의 축별 배율이 맞춘다.
9. **spread 근거.** 거리장은 그림 전체에서 재므로 안쪽 거리는 어디서나 정확하다. spread는 합칠 거리와 안티에일리어싱만 담는다(43.8절 4). 합칠 거리 0이면 하한 4다.
10. **경고 원인별 표지.** 모양 에셋의 "해석기 없음", "lease 실패", "거리장 아님"이 표지 하나를 같이 써, 앞 원인을 알린 뒤 진짜 원인이 묻혔다. 원인마다 표지를 따로 두고 키가 바뀌면 모두 다시 세운다(43.8절 16의 키마다 원인마다 한 번).
11. **모양 이미지 오류.** `GlassSurface::OnPaint`가 `TryAddGlass`의 모양 이미지 오류(NotFound·Unsupported·CorruptData 등)를 그대로 돌려줘 창 전체 그리기가 실패했다. 모양 이미지가 있는 유리의 기록 오류 중 OutOfMemory가 아닌 것은 요소가 원인을 Warning으로 한 번(키마다) 남기고 자기만 그리지 않는다. OutOfMemory는 그대로 돌려준다.
12. **위젯 `SetShapeImage` 순서.** 모양 에셋을 먼저 비운 뒤 경로 저장이 실패하면 반만 바뀌었다. 경로를 먼저 저장하고 에셋을 비운다.
13. **시험.**
    - 단위: 겹친 낮은 α 멤버 안의 α(구멍 없음), 목의 α, α 연속(α_b 0 근처), 셋 합친 명령 영역 2·k/4, 정점 AA 여유(배율 1·2·0.5), 중첩 GlassSurface가 바깥 그룹에 들지 않음, 늘린 텍스처 거리장의 거리·법선(sx ≠ sy, 대각 경계), 벡터 거리장 크기 16 배수, 합칠 거리 0 spread 4, 해석기 늦게 단 뒤 "거리장 아님" Warning, 없는 모양 이미지가 목록 그리기를 실패시키지 않음.
    - self-test(`VerifyGlassQuality`): 투명한 오프스크린(배경 alpha 0 반쪽) 위 유리의 모든 픽셀이 rgb ≤ alpha(실패 198), 흐림 4(테마 기본) 유리의 가운데가 원본 줄무늬보다 고르다(실패 199).
14. **단계.** LQR 하나로 구현한다(셰이더 상수·식이 바뀌어 GalleryContent를 다시 쿠킹한다).

### 43.11 바탕을 유리로 그리기(개정 20)

`GlassSurface`는 유리만 그리는 그릇이다. 바탕과 외곽선이 이미 정해진 판(입력 칸, 카드, 메뉴)을 유리로 바꾸려면 요소를 하나 더 겹치고 색조를 테마에서 직접 풀어야 했다. 그래서 있는 바탕을 유리로 바꾸는 길을 둔다.

- `Frame::SetGlass(Optional<GlassStyle>)`와 `MenuStyle::glass`다. 비우면 전과 같다.
- 채움 색이 색조가 된다. 비율은 `style.tint.a`에 채움의 alpha를 곱한 것이다. 그릴 때마다 테마로 풀므로 테마를 바꾸면 따라간다. brush가 없으면 `style.tint` 그대로다.
- 순서는 그림자, 유리, 외곽선이다. 모서리는 brush의 반경이다. 외곽선은 원호이므로 외곽선이 있는 판에서는 `cornerSmoothing`을 0으로 두어야 둘이 겹친다.
- 요소의 색은 채움과 외곽선에 곱하고, 그 alpha는 유리의 세기가 된다.
- `OnPaint`를 다시 정의한 파생(`Button`)은 따르지 않는다. 단추는 유리로 만들지 않고 유리 판 위에 놓는다.
- 시험(`UiFramework_GlassBackground*`): 기록 순서와 색조, 외곽선만 남은 brush, 끄면 전과 같은 기록, 잘못된 스타일 거부, 메뉴의 바탕.

### 43.12 밝기 상한(개정 21)

글을 올리는 유리는 뒤가 희어도 글이 읽혀야 한다. `brightness`를 낮추거나 색조를 짙게 하면 그렇게 되지만, 어두운 배경까지 함께 어두워져 유리가 단색 판과 구별되지 않는다. 어두운 테마의 도구 화면에서 특히 그렇다. 그래서 밝은 곳만 누르는 값 `GlassStyle::highlightLimit`(M)을 둔다. 기본 0은 누르지 않는 것이고 개정 20까지의 그림과 같다.

- 채도와 밝기를 적용한 색 c'의 밝기는 P = sqrt(0.2126 r² + 0.7152 g² + 0.0722 b²)다. 음수 채널은 0으로 본다. 대상 값은 대개 sRGB로 부호화된 값이라 채널을 그대로 더한 휘도로는 원색의 밝기를 낮게 잡는다. 제곱해 더하면 선형 휘도와 가깝다.
- c'에 (1 + (P / (M · A))³)^(−1/3)을 곱한다. A는 굴절 표본의 alpha다(premultiplied). P가 M보다 훨씬 작으면 1에 가깝고, 커질수록 결과의 밝기가 M에 다가가되 넘지 않는다. 세 채널에 같은 배율을 곱하므로 색상이 그대로다.
- 색조와 반사광은 그 뒤에 더한다. 반사광은 누르지 않는다.
- 상수는 `UiGlassConstants.shape.w`에 싣는다(전에는 0이었다). 크기는 그대로다. CPU 기준은 `GlassHighlightScale`(UiRender/GlassShading.h)이다.
- 버린 대안: 색마다 자르기(min) — 밝은 배경의 무늬가 사라지고 원색의 색상이 바뀐다. `brightness`를 배경의 평균에 맞춰 바꾸기 — 화면을 읽어 와야 하고 스크롤할 때 판이 깜박인다.
- 시험: `UiRender_GlassHighlightLimit*`(순서가 뒤집히지 않음, 상한, premultiplied), `UiFramework_GlassStyleValidates`.
