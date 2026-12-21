# 렌더러(Renderer) 설계 — 51. 후처리 catalog 설계(PP1–PP6)

[목차](README.ko.md)

## 51. 후처리 catalog 설계(2026-12-21, 개정 520)

계획 26장 후처리 catalog의 렌더러 쪽 구현 설계다. 11장의 `PostChain` 자리와 29장 RS6(노출·bloom·tone map·FXAA·TAA·spatial upscale) 위에 UE 5.8 `FPostProcessSettings`의 나머지 항목과 그 pass를 옮긴다. 순서는 사용자 확정(2026-12-15)대로 지역 노출 → DOF → motion blur → 렌즈 플레어·렌즈/필름 효과 → bloom 확장·HDR 출력 → PostProcess Volume·후처리 머티리얼이다.

- 이번 개정은 전체 나눔(51.2절), 공통 기반(51.3절), PP1 상세(51.4절)를 정한다. PP2–PP6의 상세는 각 단계를 시작하기 전에 이 장에 더한다(스펙 먼저). 51.5–51.9절은 범위와 나눔만 정한다.
- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **EN/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).

### 51.1 범위와 기준

- **UE 기준.** 설정은 `EN/Classes/Engine/Scene.h` `FPostProcessSettings`(override 표지 206개)이고 기본값은 `EN/Private/Scene.cpp:398` 생성자다. 사슬은 `R/PostProcess/PostProcessing.cpp` `AddPostProcessingPasses`, pass 순서는 `EPass`(`:507`)다. Rocks `PostSettings`는 UE `FinalPostProcessSettings`(volume·카메라를 섞은 최종 값)에 해당한다. override 표지와 섞기는 PP6이다.
- **지금 있는 것(29·46·50장).** histogram·수동 노출, CombineLUT Filmic(색 보정은 항등), tone map(노출·vignette 세기·bloom·sharpen·dither), Gaussian bloom 6단, FXAA, TAA·TAAU, spatial upscale, 외부 업스케일러, 알파 holdout, AfterDOF·AfterMotionBlur 반투명 합성.
- **계획 26.1절 행과 단계.**

| 계획 26.1절 행 | 이 장 | 다른 곳 |
|---|---|---|
| 노출 | PP1 | — |
| Tone mapping / 색 | PP5(색 보정 전체·ACES·LUT 텍스처) | 29장(Filmic) |
| 출력·색 관리 | PP5(HDR 출력 장치·색역·paper white) | — |
| Bloom / Glare | PP4(dirt mask), PP5(convolution bloom) | 29.7절(Gaussian) |
| 렌즈·필름 | PP4 | — |
| Depth of Field | PP2 | — |
| Motion Blur | PP3 | — |
| AA / 재구성 | — | 29장·50장, RS-T17(TSR·responsive AA), SMAA(RS-T 목록에 더한다 — UE `SubpixelMorphologicalAA.cpp`) |
| AO·반사·GI·디노이징·안개 | — | RS7·RS10·A25·Radia |
| 물·날씨·왜곡, 아트·게임 효과 | PP6(후처리 머티리얼 — UE도 머티리얼로 한다) | 49장(선택 외곽선) |
| 유틸리티·접근성 | 단계마다 가시화(PP1e 등), PP5(색각 보정) | RN6(보기 모드) |
| 확장 | PP6 | — |

- **UE에 없는 계획 항목.** anamorphic streak·halation·rolling shutter·STMap 같은 항목은 UE 5.8 렌더러에 pass가 없다. 이 장은 UE를 옮기므로 이 항목은 PP6 후처리 머티리얼 preset 또는 계획 26.4절 M7/M8 단계로 넘긴다. UE에 있는 항목은 하나도 빼지 않는다.

### 51.2 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| PP1a | 노출 텍스처 2 texel, 노출 readback ring, 자동 preExposure(RS-T14를 흡수), 후처리 커브 타입 `PostCurve` | readback 값 = 노출 텍스처, 자동 preExposure에서 표시 = preExposure 1 표시(허용 오차), 형식 넷 |
| PP1b | 장면 축소 사슬(UE half-res downsample·`FTextureDownsampleChain` — bloom과 공유, bloom setup pass 분리), `AEM_Basic`, metering mask, 노출 보정 커브 LUT | 사슬 = CPU 참조, bloom 표시 byte 동일(기존 시험), Basic 노출 = CPU 참조, mask·커브 프레임 = CPU 참조 |
| PP1c | bilateral 지역 노출(grid·blurred log 휘도·평균 지역 노출·tone map·bloom setup 적용, 대비 커브) | grid·blurred = CPU 참조, 표시 = CPU 참조, 기본값은 지역 노출 없는 표시와 같음 |
| PP1d | exposure fusion 지역 노출(Laplacian 피라미드) | fusion 결과·표시 = CPU 참조 |
| PP1e | 노출 가시화(UE Visualize HDR·Visualize Local Exposure — RN6 보기 모드) | 가시화 영상 = CPU 참조, 보기 모드 메뉴 |
| PP2 | Diaphragm DOF(51.5절) | 51.5절 상세에서 정한다 |
| PP3 | motion blur(51.6절) | 51.6절 |
| PP4 | lens flare·dirt mask·색수차·film grain·vignette 확장·scene color tint·lens distortion·Panini(51.7절) | 51.7절 |
| PP5 | 색 보정 전체·ACES·LUT 텍스처·convolution bloom·HDR 출력(51.8절) | 51.8절 |
| PP6 | PostProcess Volume·카메라 설정 섞기·후처리 머티리얼·custom depth/stencil(51.9절) | 51.9절 |

### 51.3 공통 기반

- **설정 이름·기본값.** `PostSettings`에 더하는 필드는 UE 이름의 camelCase(접두 `b` 없음)와 `Scene.cpp` 기본값이다. 기본값이 효과를 켜는 항목(motion blur 양 0.5, lens flare 세기 1 등)은 기존 기준 영상을 바꾼다 — 그 단계 구현 기록에 바뀐 영상과 사람 확인을 적는다.
- **커브 `PostCurve`(RenderData).** UE `UCurveFloat*` 설정(`AutoExposureBiasCurve`·`LocalExposureHighlightContrastCurve`·`LocalExposureShadowContrastCurve`)의 값 타입이다. `PostSettings`는 값으로 복사되므로(lane packet) 고정 용량이다: Curves 모듈 `TangentCurveKey` 최대 `PostCurveMaxKeys`(16)개와 앞뒤 외삽. 키 0개가 UE nullptr(커브 없음)이다. 평가는 Curves 모듈의 키 span 평가 함수로 `TangentCurve::Evaluate`와 같은 결과다(span 평가가 없으면 Curves에 더한다 — `TangentCurve::Evaluate`가 그것을 부른다). 키가 16개를 넘는 커브는 `PostCurve`로 바꾸는 함수가 이름 있는 실패를 돌려준다(PP6 섞기·호스트가 받는다).
- **텍스처 설정.** UE `UTexture*` 설정(`AutoExposureMeterMask`·`BloomDirtMask`·`ColorGradingLUT`·`FilmGrainTexture`·`LensFlareBokehShape`·`BloomConvolutionTexture`·`VignetteTexture`)은 `RenderTextureRef`다(빈 ref = UE nullptr). 렌더러는 handle 표에서 찾고, 없거나 차원·형식이 맞지 않으면 그 효과를 끄고 view마다 Warning 한 번이다(UE는 dummy 텍스처 — 효과 없음과 같다).
- **엔진 pass의 표본.** 엔진 compute pass에 샘플러를 묶는 길이 없으므로(29.7절) bilinear·trilinear는 Load 넷·여덟로 한다. 주소 모드(clamp·mirror)는 좌표 계산으로 한다.
- **보기 모드.** UE show flag 가시화(Visualize HDR·Local Exposure·DOF·Motion Blur·Motion Vectors·Color Grading 등)는 RN6 `ViewMode` 값으로 더한다. 단계마다 가시화 하위 단계를 둔다.
- **자리(11.2절 갱신).** PP 단계가 들이는 pass 자리는 UE 순서를 따른다: DOF(PC1, render 해상도) → TAA·upscaler(PC3) → motion blur(PC4) → 장면 축소 사슬·지역 노출 grid(PC5a — PP1b·PP1c) → histogram·노출(PC6) → bloom(PC7 — FFT·setup) → lens flare(PC7a) → tone map(PC8 — 지역 노출·grain·색수차·dirt) → FXAA(PC9) → 후처리 머티리얼 자리(PP6) → spatial upscale(PC10 — lens distortion·Panini). 11.2절 표는 각 단계 구현 때 고친다.
- **시험 원칙.** 단계마다 UE 식의 CPU 참조(double), Sandbox self-test 형식 넷(d3d12·d3d11·opengl-es·vulkan-software), 효과를 끈 기본값에서 기존 시험 결과가 바뀌지 않음(기본값이 켜는 효과는 위 규칙).

### 51.4 PP1 상세 — 노출 확장·지역 노출

UE 기준: `R/PostProcess/PostProcessEyeAdaptation.cpp`(파라미터 `:593–772`, readback `:1430–1502`, preExposure `:1504–1593`, 보정 커브 `:463–491, 533–543`), `R/PostProcess/PostProcessHistogram.cpp`(`AddLocalExposurePass` `:475–542`), `R/PostProcess/PostProcessLocalExposure.cpp`, `R/PostProcess/PostProcessing.cpp:799–882, 1300–1470, 1522–1564`, `S/PostProcessHistogram.usf`, `S/PostProcessHistogramCommon.ush:251–357`, `S/PostProcessEyeAdaptation.usf:202–249`, `S/PostProcessLocalExposure.usf`, `S/PostProcessTonemap.usf:411–438, 521–524`, `S/PostProcessBloom.usf:20–52`.

#### 51.4.1 PP1a — 노출 readback·자동 preExposure·커브

- **노출 텍스처 2 texel.** `PostExposureFormat` 2×1이다(UE `EXPOSURE_BUFFER_SIZE_IN_VECTOR4` 2). texel 0은 지금 값(x 노출, y 목표 노출, z 평균 장면 휘도, w 중간 회색 보정 — UE buffer[0]), texel 1은 (평균 지역 노출, 0, 0, 0)이다(UE `RWEyeAdaptationBuffer[1]`). 지역 노출이 없거나 수동 노출이면 1이다. 다른 읽기(tone map·bloom·TAA·이력)는 (0, 0)만 읽어 바뀌지 않는다.
- **readback 판.** 노출 pass 뒤 compute `PostExposureReadbackCompute`(1 group, thread 8)가 두 texel의 float 여덟 개를 bit 그대로 `RGBA8Unorm` 8×1 텍스처(`RenderTarget | Storage`)에 쓴다: texel i = float i의 byte 넷 ÷ 255(작은 끝 순서). 장치 readback(GX8)의 4 byte texel RenderTarget 계약 안이고 편집 picking 결과(49.4절)와 같은 부호화다. 그래프가 export해 view 이력에 둔다.
- **요청·회수(렌더러 안, 호스트 변경 없음).** 다음 프레임 `AddScenePasses` 시작(그래프 기록 전 — 직전 그래프는 제출됐다)에 view마다 직전 readback 판으로 `Device::RequestReadback`을 부른다. view마다 ring 4칸(UE `MAX_READBACK_BUFFERS` 4)이고, 가득 차면 그 프레임은 요청하지 않는다(UE와 같다). 매 프레임 시작에 오래된 칸부터 `TryReadback`하고 준비된 가장 새 칸의 값을 view 이력 `lastExposure`·`lastAverageSceneLuminance`·`lastAverageLocalExposure`에 둔다(UE `GetLatestReadbackBuffer`·`UpdateLastExposureFromBuffer`). 처음 값은 0·0·1이다(UE `SafeRelease`). 이력이 지워지는 view(cut 아님 — view 제거·크기 무관)의 칸은 `ReleaseReadback`한다. 요청이 실패하면 그 view에 Error 한 번이고 그 칸은 비운다. readback 판 handle은 요청 뒤 이번 프레임 retired에 붙는다(장치 FIFO — 복사가 회수보다 먼저다).
- **자동 preExposure(UE `FViewInfo::UpdatePreExposure`).** 호스트 preExposure(29.3절)가 0보다 크면 그 값이다(UE `r.EyeAdaptation.PreExposureOverride`). 0이면 자동이다: 수동 노출은 이번 프레임 고정 노출(UE `bUseFixedExposure`), 자동 노출은 `lastExposure` > 0이면 그 값, 아니면 1이고, 여기에 scene color tint 휘도(PP4 — 그 전에는 1, 0.0001 아래로 내리지 않는다)와 `lastAverageLocalExposure`를 곱한다. 노출이 표시에 영향을 주지 않는 보기 모드(UE `IsPreExposureRelevant` — RN6 Unlit·Wireframe 등 tone map을 건너는 모드)는 1이다. 계산한 preExposure는 View 상수와 이력의 이번 preExposure이고, TAA·업스케일러 history의 preExposure 보정(29.9절)이 그대로 쓴다. 호스트 기본값은 0(자동)으로 바꾼다. 29장 CPU 참조 시험처럼 preExposure 값을 정해야 하는 시험은 값을 넘긴다.
- **`PostCurve`.** 51.3절. PP1a는 타입·평가·바꾸기 함수와 단위 시험(TangentCurve 평가와 같은 값 — 외삽·빈 커브·16키 상한 실패)만 넣는다.
- **CVar.** `render.eye_adaptation.pre_exposure_override`(float, 0 — UE와 같은 이름 뜻, 0보다 크면 호스트 값보다 먼저)는 `RendererSettings.cpp`에 등록한다.
- **시험.** 단위: readback 판 부호화 왕복(CPU 부호화·복호화), preExposure 식(수동·자동·override·tint·지역 노출), ring(가득 참·순서·가장 새 칸). self-test: 노출 시험 장면에서 몇 프레임 뒤 readback 값 = 노출 텍스처 readback(bit 동일), 자동 preExposure 프레임의 표시 = preExposure 1 표시(LUT 보간 허용 오차 — 29.5절과 같다), 형식 넷.

#### 51.4.2 PP1b — 장면 축소 사슬·Basic 노출·metering mask·보정 커브

- **장면 축소 사슬(UE `PostProcessing.cpp:1300–1427`).** half-res 장면 색(UE `AddDownsamplePass`, `r.PostProcessing.DownsampleQuality` 0 — bilinear 하나, view 사각형 `GetDownscaledRect`)을 먼저 만들고 그것을 1단으로 하는 6단 사슬(UE `FTextureDownsampleChain`, 2단부터 고품질 넷 평균)을 만든다. 지금 bloom 축소 1단은 threshold를 안에 곱하므로 나눈다: threshold·지역 노출 적용이 없으면 bloom이 장면 사슬을 그대로 쓰고(UE `:1530`), 있으면 half-res에 bloom setup pass(UE `AddBloomSetupPass` — `BloomSetupCommon` 식은 29.7절과 같다)를 건 뒤 bloom 전용 사슬을 만든다(UE `:1536–1561`). threshold 프레임의 값은 같은 식이라 기존 bloom 시험이 그대로 통과해야 한다. 장면 사슬은 Basic 노출·blurred 휘도·lens flare(PP4)가 함께 쓰며, 필요한 소비자가 있을 때만 만든다(UE `bProduceSceneColorChain`). Basic 노출이면 마지막 단 알파에 log 휘도를 둔다(UE `bLogLumaInAlpha`, `BasicEyeAdaptationSetupPS` — clamp(log2 휘도, −10, 20) × histogram scale + bias).
- **`AEM_Basic`.** `AutoExposureMethod::Basic` = 2다(UE는 `AEM_Basic` 1·`AEM_Manual` 2지만 Rocks는 RS6a에서 `Manual` = 1로 정했으므로 값은 다음 번호다 — 이름 대응만 UE와 같다). UE `AddBasicEyeAdaptationPass`·`S/PostProcessEyeAdaptation.usf` `BasicEyeAdaptationCS`(16 × 16 thread 가중 평균, `AdaptationWeightTexture` 가중)를 옮기고 출력은 같은 2 texel 노출 텍스처다.
- **metering mask(`autoExposureMeterMask`).** histogram·Basic 가중이 UE `AdaptationWeightTexture`(`S/PostProcessHistogramCommon.ush`)를 따른다 — mask 텍스처의 화면 UV bilinear 값(mask가 없으면 1). histogram은 quad마다 한 번 표본한다(UE `:139–141`).
- **노출 보정 커브(`autoExposureBiasCurve`).** UE 기본 `r.EyeAdaptation.ExposureCompensationCurveLUT` 참의 GPU 경로다: 렌더러가 커브를 64표본(x = −10 … 20 — UE `NumSamples`·`MinX`·`MaxX`, 표본 i의 x는 UE `UpdateExposureCompensationCurveLUT`와 같은 식)으로 `R32Float` 64×1에 굽고(커브 값이 바뀐 프레임에만 올린다), 노출 CS가 평균 휘도 EV100 + log2(1 ÷ 0.18)을 UE scale·bias(`:533–543`)로 좌표로 바꿔 선형 보간한 값을 보정 지수에 더한다. 커브가 없으면 0이다.
- **시험.** 장면 사슬 6단 = CPU 참조(29.7절 기준과 같은 허용), bloom 기존 시험 그대로, Basic 노출 = CPU 참조(가중 평균·적응), mask(반쪽 0) 노출 = CPU 참조, 보정 커브 LUT 값 = CPU 평가, 커브 노출 = CPU 참조.

#### 51.4.3 PP1c — bilateral 지역 노출

- **설정(UE 이름·기본값).** `localExposureMethod`(`Bilateral` 0·`Fusion` 1, 기본 Bilateral), `localExposureHighlightContrastScale` 1·`localExposureShadowContrastScale` 1, `localExposureHighlightContrastCurve`·`localExposureShadowContrastCurve`(빈 커브), `localExposureDetailStrength` 1, `localExposureBlurredLuminanceBlend` 0.6, `localExposureBlurredLuminanceKernelSizePercent` 50, `localExposureHighlightThreshold` 0·`localExposureShadowThreshold` 0, `localExposureHighlightThresholdStrength` 1·`localExposureShadowThresholdStrength` 1, `localExposureMiddleGreyBias` 0.
- **켜짐(UE `:799–805`).** 대비 둘 중 하나가 1이 아니거나(UE `IsNearlyEqual` 허용 10⁻⁸), 커브가 있거나, detail이 1이 아니면 켠다. 기본값은 꺼져 있다.
- **bilateral grid(UE `AddLocalExposurePass`).** compute `LocalExposureGridCompute`: 입력 half-res 장면 색(PP1b), group 8 × 8, thread마다 8 × 8 texel(2 × 2 quad 열여섯 — 29.3절 histogram과 같은 quad, 홀수 끝 행·열 제외), bucket 32. 휘도 = UE `CalculateEyeAdaptationLuminance`(색 ÷ preExposure), 위치 = saturate(log2 휘도 × histogram scale + bias), 두 bucket에 (가중, 위치 × 가중)을 16 + 16 bit 고정소수(UE `PackTwoFloatToUINT32`, scale 2⁹)로 groupshared에 InterlockedAdd한다(정수 합이라 결정적). 끝에 bucket마다 (Σ log 휘도, Σ 가중)을 `RG32Float` 3D 텍스처(타일 x, 타일 y, 32)에 쓴다(log 휘도 = (Σ 위치·가중 − Σ 가중 × bias) ÷ scale). black bucket·mask 가중은 쓰지 않는다(UE와 같다). 장치가 `RG32Float` 3D storage를 못 쓰면 이름 있는 오류로 지역 노출을 끄고 view마다 Error 한 번이다(UE는 조용히 건너뛴다 — Rocks는 형식 넷에서 지원을 시험으로 확인한다).
- **blurred log 휘도(UE `AddLocalExposureBlurredLogLuminancePass`).** blend > 0일 때만: 장면 사슬 4단(1/32)의 log2 휘도를 `R16Float`에 쓰고(`LocalExposureLogLuminanceCompute`), bloom Gaussian blur CS(29.7절)를 tint 1·additive 없음·`kernelSizePercent` = 설정 값·mirror 주소(UE `UseMirrorAddressMode`)로 가로·세로 건다 — blur 상수에 mirror 표지를 더한다. blend가 0이면 검은 1 × 1을 묶는다(UE `BlackDummy`).
- **파라미터(CPU, UE `GetLocalExposureParameters`).** 대비에 커브를 곱한다: 평균 장면 휘도 = PP1a `lastAverageSceneLuminance`(> 0일 때만), EV = UE `LuminanceToEV100`(렌즈 감쇠 `LuminanceMax`) + log2(1 ÷ 0.18). middle grey 보정 = 2^`middleGreyBias`, 수동 노출이면 노출 보정 설정 × 보정 커브 값으로 나눈다. grid UV scale = half-res 크기 ÷ (64 × 타일 수)(UE `GetLocalExposureBilateralGridUVScale`). Fusion이면 PP1d의 EV 변환을 더한다.
- **평균 지역 노출(UE `COMPUTE_AVERAGE_LOCAL_EXPOSURE`).** histogram 노출 CS가 bucket마다 `CalculateLogLocalExposure`(base = bucket 휘도 + log2 노출, detail 0)를 histogram 값으로 가중 평균해 exp2로 texel 1에 쓴다. Basic 노출도 같은 값을 쓴다(UE `AddBasicEyeAdaptationPass` 인자).
- **tone map 적용(UE `LOCAL_EXPOSURE_MODE_BILATERAL`).** 휘도 = 장면 색 ÷ preExposure의 노출 휘도, middle grey = log2(0.18 × 노출 w × middle grey 보정), base = `CalculateBaseLogLuminance`(grid trilinear — UVW = view UV × grid UV scale, z = (위치 × 31 + 0.5) ÷ 32, Σ 가중 < 0.001이면 blurred로 대체 — 그리고 blurred bilinear, blend로 섞고 + log2 노출), 지역 노출 = `CalculateLocalExposure`(threshold·대비·detail — `S/PostProcessHistogramCommon.ush:279–315`). 선형 = 장면 색 × tint × (1 ÷ preExposure × 노출 × vignette × 지역 노출) + bloom × (1 ÷ preExposure × 노출 × vignette)(UE `:521–524` — bloom에는 곱하지 않는다). 셰이더는 상수 표지로 고른다(UE permutation `LOCAL_EXPOSURE_MODE` 대신).
- **bloom 적용(UE `r.Bloom.ApplyLocalExposure` 참).** bilateral grid가 있으면 bloom setup pass(PP1b)가 `S/PostProcessBloom.usf:40–52`대로 지역 노출을 곱한다. CVar `render.bloom.apply_local_exposure`(bool, 참)를 등록한다.
- **CPU 참조(`Renderer/PostLocalExposure.h`).** grid 만들기(같은 고정소수), blurred, 파라미터, `CalculateLogLocalExposure`·`CalculateBaseLogLuminance`, 평균 지역 노출 — double.
- **시험.** 단위: threshold·대비·detail 손 계산, 파라미터(커브·수동 노출 보정·UV scale), 고정소수 합. self-test: 밝은 창·어두운 방 합성 HDR 프레임(대비 0.5·0.8, detail 1.5, threshold 1)에서 grid = CPU(bit 동일), blurred = CPU(상대 10⁻³), 평균 지역 노출 = CPU, 표시 = CPU(LUT 보간 허용), bloom 프레임 = CPU, 기본값 표시 = 지역 노출 코드 전 표시(byte 동일), 형식 넷.

#### 51.4.4 PP1d — exposure fusion 지역 노출

- **UE `AddLocalExposureFusionPass`.** 입력은 TAA 뒤 장면 색(UE `SceneColorSlice`, 전체 해상도)이다. setup CS: 휘도 = 노출 휘도 × (1 ÷ preExposure) × 노출, 노출 셋(그대로·× highlight·× shadow — highlight = 2^−lerp(6, 0, c), shadow = 2^lerp(6, 0, c), c는 51.4.3절 대비), 각각 `ExposureFusionTonemap`(FilmToneMap(film 설정) 뒤 sqrt), 가중 = exp2(−(v − target)² ÷ (2 × 0.2²)) 정규화(target = `render.local_exposure.fusion_target_luminance` 0.5). 두 축소 사슬(고품질, 단 수 = clamp(`render.local_exposure.fusion_levels` 16, 1, log2(짧은 변) + 1))과 굵은 단부터의 Laplacian 섞기(결과 = 굵은 결과 bilinear + dot(단 값 − 굵은 단 bilinear, 가중))다.
- **tone map(UE `LOCAL_EXPOSURE_MODE_FUSION`).** 지역 노출 = `ExposureFusionInverseTonemap`(min(fusion, 1)) ÷ 휘도 — `FilmToneMapInverse`를 `Color/FilmicToneCurve.rsh`에 더한다(UE `TonemapCommon.ush`).
- **시험.** setup 값·피라미드 섞기 = CPU 참조(상대 10⁻³), 표시 = CPU, 형식 넷.

#### 51.4.5 PP1e — 노출 가시화

- **보기 모드.** `ViewMode::VisualizeHdr`(UE Visualize HDR — `R/PostProcess/PostProcessVisualizeHDR.cpp`: histogram 막대·노출 곡선·값 글자)와 `ViewMode::VisualizeLocalExposure`(`R/PostProcess/PostProcessVisualizeLocalExposure.cpp`, `S/PostProcessVisualizeLocalExposure.usf`)를 RN6에 더한다. UE와 같이 tone map 뒤 자리다.
- **글자.** UE는 canvas 글자로 값을 쓴다. 렌더러에는 글자 그리기가 없으므로 PP1e 상세(착수 전)에서 RS13 단순 요소에 글자 요소를 더하는 방법을 정한다.

### 51.5 PP2 — DOF(범위)

- UE `R/PostProcess/DiaphragmDOF.cpp`·`DiaphragmDOFUtils.cpp`·`S/DiaphragmDOF/*.usf`(gather·scatter·recombine·hybrid scatter), 가시화 `R/PostProcess/PostProcessBokehDOF.cpp`(Visualize DOF). `R/PostProcess/PostProcessDOF.cpp`는 UE 모바일 Gaussian DOF라 대상이 아니다(Rocks GLES는 desktop 경로 — 29.8절 upscale과 같은 판단). 단 UE 설정의 모바일 항목(`DepthOfFieldScale`·`NearBlurSize`·`FarBlurSize`·`FocalRegion`·`NearTransitionRegion`·`FarTransitionRegion`·`MobileHQGaussian`)도 `PostSettings`에 두어 PP6 섞기가 잃지 않게 한다.
- 설정: `depthOfFieldEnabled`·`FocalDistance`·`Fstop`·`MinFstop`·`BladeCount`·`SensorWidth`·`SqueezeFactor`·`DepthBlurAmount`·`DepthBlurRadius`·`Occlusion`·`SkyFocusDistance`·`VignetteSize`·`UseHairDepth`·`PetzvalBokeh`·`PetzvalBokehFalloff`·`PetzvalExclusionBoxExtents`·`PetzvalExclusionBoxRadius`·`AspectRatioScalar`·`MatteBoxFlags`·`BarrelRadius`·`BarrelLength`(UE `DepthOfField*`).
- 나눔(안): PP2a CoC·setup·축소·타일 CoC, PP2b gather(전경·배경·약한 흐림), PP2c scatter bokeh(조리개 날 모양), PP2d recombine·반투명(AfterDOF 합성과의 순서)·hybrid, PP2e Petzval·matte box·barrel, PP2f Visualize DOF. 카메라 쪽 값(CineCamera filmback·초점 추적)은 컴포넌트 카탈로그와의 계약으로 PP2 상세에서 정한다.

### 51.6 PP3 — motion blur(범위)

- UE `R/PostProcess/PostProcessMotionBlur.cpp`·`S/PostProcessMotionBlur.usf`·`S/MotionBlur/*`(velocity flatten·tile max·neighbor max·filter·scatter), 가시화 `R/PostProcess/VisualizeMotionVectors.cpp`·Visualize Motion Blur.
- 설정: `motionBlurAmount` 0.5·`motionBlurMax` 5·`motionBlurTargetFps` 30·`motionBlurPerObjectSize` 0(UE 기본값 — 기본이 켜진 효과라 기준 영상이 바뀐다, 51.3절). UE `r.DefaultFeature.MotionBlur`·`r.MotionBlurQuality`·`r.MotionBlur.Scale` 등 CVar.
- 자리는 TAA 뒤·AfterMotionBlur 합성 앞(PC4 — 28.4.2절 합성 자리와 맞춘다). velocity는 렌더러 공통 규약(11.2절)이다. per-object 제외·배율(UE primitive `bAlwaysHasVelocity` 등)은 PP3 상세에서 정한다.

### 51.7 PP4 — 렌즈·필름(범위)

- lens flare: UE `R/PostProcess/PostProcessLensFlares.cpp`(`LensFlareIntensity`·`Tint`·`Tints[8]`·`BokehSize`·`BokehShape`·`Threshold`), bloom 뒤 자리, 장면 축소 사슬 사용.
- bloom dirt mask(`BloomDirtMask`·`Intensity`·`Tint` — tone map 합성 `S/PostProcessTonemap.usf:392–396`).
- 색수차(`SceneFringeIntensity`·`ChromaticAberrationStartOffset` — tone map 장면 색 표본), film grain(`FilmGrainIntensity`·`IntensityShadows`·`Midtones`·`Highlights`·`ShadowsMax`·`HighlightsMin`·`HighlightsMax`·`Scale`·`Texture` — `S/PostProcessTonemap.usf:526–540`), scene color tint(`SceneColorTint` — PP1a preExposure에 들어간다).
- vignette 확장: UE 5.8 `VignetteType`·`VignetteCenter`·`VignetteColor`·`VignetteSize`·`VignetteSoftness`·`VignetteTexture`(`ComputeVignetteMask` 인자 — 29.4절은 세기만 옮겼다).
- lens distortion(UE `R/PostProcess/LensDistortion.cpp` — 왜곡 LUT를 upscale에서 적용), Panini 투영(UE `r.Upscale.Panini.*` — `PostProcessUpscale`).

### 51.8 PP5 — 색 보정·bloom 확장·HDR 출력(범위)

- 색 보정: UE CombineLUT 전체 항목(`TemperatureType`·`WhiteTemp`·`WhiteTint`, Global·Shadows·Midtones·Highlights의 `ColorSaturation`·`Contrast`·`Gamma`·`Gain`·`Offset`, `ColorCorrectionShadowsMax`·`HighlightsMin`·`HighlightsMax`, `ColorGradingIntensity`·`ColorGradingLUT`), `TonemappingMethod`(Filmic·StandardACES — `R/PostProcess/ACESUtils.cpp`), `R/PostProcess/PostProcessCombineLUTs.cpp` 전체, 가시화 `VisualizeColorGrading.cpp`. UE 색각 보정(`r.Color.Deficiency.*`)도 여기다.
- bloom 확장: `BloomMethod`(Gaussian·Convolution), FFT convolution bloom(`R/PostProcess/PostProcessFFTBloom.cpp` — `BloomConvolution*` 설정, 지역 노출 적용 `AddApplyLocalExposurePass`).
- HDR 출력: 출력 장치·색역(UE `r.HDR.Display.OutputDevice`·`ColorGamut` — CombineLUT 인코딩 ST2084·scRGB 등), paper white·UI 휘도, `R/PostProcess/PostProcessDeviceEncodingOnly.cpp`, 스왑체인 색 공간(RenderBase 출력 표면 계약 — PP5 상세에서 RenderBase와 정한다).

### 51.9 PP6 — PostProcess Volume·후처리 머티리얼(범위)

- 설정 섞기: UE `EN/Private/SceneView.cpp` `OverridePostProcessSettings`(`LERP_PP`·`SET_PP`·`IF_PP` — 값마다 섞는 방식), override 표지, volume(bounds·unbound·priority·blend radius·weight — `APostProcessVolume`), 카메라 설정(blend weight), `r.DefaultFeature.*` 프로젝트 기본값. 섞기는 WorldIntegration(게임 lane)이 하고 렌더러는 최종 `PostSettings`를 받는다 — 컴포넌트 카탈로그·Strata와의 계약은 PP6 상세에서 정한다.
- 후처리 머티리얼: UE `R/PostProcess/PostProcessMaterial.cpp`, blendable 자리(`BL_SceneColorBeforeDOF`·`AfterDOF`·`TranslucencyAfterDOF`·`SSRInput`·`BeforeTranslucency`·`SceneColorBeforeBloom`·`ReplacingTonemapper`·`SceneColorAfterTonemapping`), 가중 blendable 목록, 머티리얼 영역 PostProcess(머티리얼 스펙과 협의 — 14장 MRD12).
- custom depth/stencil pass(UE `CustomDepthRendering.cpp`): 지금은 dummy 값이다(28.7절). 후처리 머티리얼의 입력이므로 PP6에서 만든다.

### 51.10 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 520 | 2026-12-21 | 장 신설: 범위·계획 26.1절 행 대응·PP1–PP6 나눔·공통 기반(`PostCurve`·텍스처 설정·자리), PP1 상세(PP1a readback·자동 preExposure — RS-T14 흡수, PP1b 장면 축소 사슬·Basic·mask·보정 커브 LUT, PP1c bilateral, PP1d fusion, PP1e 가시화). |
