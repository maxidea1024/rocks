# 렌더러(Renderer) 설계 — 29. RS6 설계(후처리 사슬 1차)

[목차](README.ko.md)

## 29. RS6 설계 — 후처리 사슬 1차

17절 RS6 행(`PostChain` 1차: 노출·bloom·tone map·LUT, FXAA, spatial upscale U0, TAA·TAAU U1, `Upscaler` interface)의 구현 설계다. 11장의 자리(PC3·PC6·PC7·PC8·PC9·PC10)와 계획 12절의 업스케일 계약을 구현 단위로 내린다. 결정은 권장안으로 확정했다(개정 89).

### 29.1 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS6a | `PostChain` 골격(렌더러가 view마다 SceneColor → 표시 색), view 후처리 설정 `PostSettings`, histogram 자동 노출(UE `AEM_Histogram`)과 view 노출 이력, 수동 노출(UE `AEM_Manual` 물리 카메라), CombineLUT 32³(UE Filmic 경로), tone map PS(노출·vignette·LUT), 호스트 스왑체인 직접 출력 | 노출 식 단위 시험(UE 식 손 계산), self-test 합성 SceneColor로 노출 버퍼 = CPU 참조(cut·밝아짐 지수·선형 구간), 표시 픽셀 = CPU 참조(LUT 보간 허용), 6장치, world screen 두 경로 같음 |
| RS6b | bloom: UE `BM_SOG` Gaussian 6단(축소 사슬·threshold·단마다 크기·tint), tone map 합성 | 축소·blur CPU 참조, bloom 합 에너지 대조 |
| RS6c | `Upscaler` interface(계획 12.1절), Native·Spatial(U0 — UE `PostProcessUpscale` bilinear·Catmull-Rom), screen percentage(render 크기 ≠ 출력 크기), FXAA(UE `FxaaPS` 품질 기본), tone map sharpen(UE `r.Tonemapper.Sharpen`), 출력 양자화 dither(UE grain quantization) | 모든 출력 크기·resize 두 경로 표시, upscale CPU 참조, FXAA 결정성 |
| RS6d | TAA·TAAU(U1 — UE `TemporalAA.usf` Gen 4 기본 경로): jitter(Halton 2·3, 8 표본), history·reprojection(velocity·깊이), history reset 규칙, 시퀀스 시험 | 17절 RS6: 계획 12.3절 시퀀스(정지·회전·고속·resize·cut), cut 잔상 0 프레임, history reset 조건 시험 |

### 29.2 RS6a — 설정과 사슬 자리

- **설정 `PostSettings`(RenderData).** view마다 `ViewDesc::post`로 받고 `RenderView`가 그대로 갖는다. 기본값은 UE 5.8 `FPostProcessSettings`(`Engine/Private/Scene.cpp:398` 생성자)와 UE 템플릿의 확장 휘도 범위(`r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange` 참 — EV100 단위)다. 월드 쪽 공급(후처리 volume·카메라 설정 섞기)은 컴포넌트 카탈로그 후속이고, RS6a의 호스트는 기본값을 넘긴다.

| 필드 | 기본값 | UE |
|---|---|---|
| `exposureMethod` | `Histogram` | `AutoExposureMethod` `AEM_Histogram`(`Manual` = `AEM_Manual`, `AEM_Basic`은 후속) |
| `exposureBias` | 1.0 | `AutoExposureBias` = `r.DefaultFeature.AutoExposure.Bias` |
| `exposureMinEv100`·`exposureMaxEv100` | −10·20 | `AutoExposureMinBrightness`·`MaxBrightness`(확장 범위) |
| `exposureLowPercent`·`exposureHighPercent` | 10·90 | `AutoExposureLowPercent`·`HighPercent` |
| `exposureSpeedUp`·`exposureSpeedDown` | 3·1 | `AutoExposureSpeedUp`·`SpeedDown` |
| `histogramLogMin`·`histogramLogMax` | −10·20 | `HistogramLogMin`·`Max`(확장 범위) |
| `cameraFstop`·`cameraShutterSpeed`·`cameraIso`·`applyPhysicalCameraExposure` | 4·60·100·참 | `DepthOfFieldFstop`·`CameraShutterSpeed`·`CameraISO`·`AutoExposureApplyPhysicalCameraExposure` |
| `filmSlope`·`filmToe`·`filmShoulder`·`filmBlackClip`·`filmWhiteClip` | 0.88·0.55·0.26·0·0.04 | `Film*` |
| `blueCorrection`·`expandGamut`·`toneCurveAmount` | 0.6·1·1 | 같은 이름 |
| `vignetteIntensity` | 0.4 | `VignetteIntensity`(cos⁴ 법칙 — `VignetteType` 기본) |

- **자리.** `PostChain`은 view의 장면 pass(투명·하늘·안개·굴절까지) 뒤 `RendererGpu`가 넣는다. 입력은 SceneColor(view 사각형)·`PostSettings`·노출 이력이고 출력은 표시 대상이다. RS6a 순서: histogram(PC6) → 노출 → CombineLUT → tone map(PC8). bloom(PC7)은 RS6b, FXAA(PC9)·spatial upscale(PC10)은 RS6c, temporal(PC3)은 RS6d가 같은 사슬에 넣는다. Forward+·Deferred가 같은 사슬이다(11.2절 경로 독립).
- **표시 대상.** `RendererLaneScenes::Record`가 `RendererDisplayTarget`(스왑체인 handle, 형식 `RendererDisplayFormat` = `RGBA8UnormSrgb`, clear 색)을 선택 인자로 받는다. 있으면 사슬의 마지막 pass가 그 스왑체인의 view 사각형에 쓰고(UE 마지막 pass `OverrideOutput`과 같은 자리 — 따로 복사 pass가 없다), 처리 순서로 첫 view가 지우고 나머지는 Load다. 없으면(시험·도구) 렌더러가 `RendererDisplayFormat` 그래프 텍스처(view `bufferSize`)를 만들어 `RendererSceneOutput::displayColor`로 낸다. 출력은 선형 표시 색이고 sRGB 부호화는 대상 view가 한다(RenderBase 18.5절과 같다). 형식이 다르면 `InvalidArgument`(Log Error)다.
- **호스트.** Sandbox `ScreenRenderer`는 렌더러 장면을 그릴 때 스왑체인을 표시 대상으로 넘기고 자기 tone map pass를 쓰지 않는다(그 pass는 렌더러 장면이 없는 화면 — 시험 삼각형·텍스처 검사기 — 에만 남는다).

### 29.3 RS6a — 노출

- **파라미터(CPU, `Renderer/PostExposure.h`).** UE `GetEyeAdaptationParameters`(`PostProcessEyeAdaptation.cpp:593–772`)와 같은 식이다. 렌즈 감쇠 0.78(`r.EyeAdaptation.LensAttenuation`)이라 `LuminanceMax` = 0.78 ÷ 0.78 = 1, 백분율은 [1, 99]로 자르고 0.01을 곱한다. `HistogramLogMax` = EV100 + log2(`LuminanceMax`), `HistogramLogMin` = min(같은 식, `LogMax` − 1), 흰점 휘도 = `LuminanceMax` × 2^EV100(수동은 물리 카메라 EV100 = log2(N² × 셔터 × 100 ÷ max(1, ISO)) — `CalculateManualAutoExposure`, 물리 카메라를 끄면 EV100 0), 최소 흰점 = min(최소, 최대). `HistogramScale` = 1 ÷ (`LogMax` − `LogMin`), `HistogramBias` = −`LogMin` × scale, `LuminanceMin` = 2^`LogMin`. 시작 거리 1.5(`r.EyeAdaptation.ExponentialTransitionDistance`), 시작 시간 = 거리 ÷ max(속도, 0.001), 지수 배율 M = (1/60) ÷ ((1 − 2^(−(1/60) × 속도)) × 시작 시간)(올림·내림 따로). 평균 휘도 범위 = 흰점 × 0.18(UE `MinAverageLuminance`·`MaxAverageLuminance` — 방식과 무관하다), 보정 = 2^bias. 강제 목표(`forceTarget` 1)는 수동·view cut·이력 없음(첫 프레임·크기 바뀜·이력 handle이 준비 안 됨)이다(UE `bCameraCut`·`ViewState` 없음·`AEM_Manual`). 흑 bucket 영향 0(`r.EyeAdaptation.BlackHistogramBucketInfluence`), 휘도 가중 (1/3, 1/3, 1/3)(`r.AutoExposure.LuminanceMethod` 0).
- **histogram CS(`PostHistogramCompute`).** UE `PostProcessHistogram.usf` 비 bilateral 경로: 64 bucket, group 8×4 thread, thread마다 8×8 texel(2×2 quad 16개 — UE Gather의 quad와 같은 픽셀), quad 왼쪽 위 p가 view 끝 − 1보다 작을 때만(홀수 끝 행·열 제외 — UE와 같다). 휘도 = max(dot(색 × (1 ÷ preExposure), 가중), `LuminanceMin`), 위치 = saturate(log2(휘도) × scale + bias) × 63, 두 bucket에 1 − frac·frac을 나눈다(bucket 0 몫은 흑 bucket 영향을 곱한다). thread별 groupshared uint histogram에 2^19 고정소수로 InterlockedAdd(정수 합이라 결정적), 끝에 bucket마다 group 합 ÷ view 넓이를 `R32Float` 텍스처(폭 64, 행 = group 번호 x + y × group 수 x)에 쓴다.
- **노출 CS(`EyeAdaptationCompute`).** 64 thread group 하나. thread i가 bucket i를 모든 행에서 순서대로 더한다(UE `PostProcessHistogramReduce` 몫 — 순서 고정이라 결정적). thread 0이 UE `ComputeAverageLuminanceWithoutOutlier`(낮은·높은 백분율 몫 빼기, bucket 로그 휘도 = (i ÷ 63 − bias) ÷ scale, 가중 로그 평균의 2^, 합 0이면 최소 평균 ÷ 0.18, 백분율이 같으면 1) → `EyeAdaptationCommon`(목표 = clamp(평균, 최소, 최대) ÷ 0.18, 이전 노출 = 보정 ÷ 이전 배율(0이면 1), `ComputeEyeAdaptation` 로그 공간 지수·선형 적응 → `forceTarget`으로 목표에 lerp → [최소 ÷ 0.18, 최대 ÷ 0.18] clamp) → (보정 ÷ 노출, 보정 ÷ 목표, 평균, 보정)을 1×1 `RGBA32Float` 노출 텍스처에 쓴다(UE `EyeAdaptationBuffer[0]` — GLES 3.1은 PS의 storage 버퍼를 보장하지 않으므로 텍스처다). 수동이면 histogram pass 없이 노출 CS만 평균 = 최소 평균으로 돈다(UE 고정 노출 = 0.18 ÷ 평균 × 보정과 같은 값).
- **이력.** 노출 텍스처는 (장면, view)마다 export해 다음 프레임에 import한다(HZB 이력과 같은 규칙 — 22.9.1절). 시간 간격은 view `deltaTime`(UE `DeltaWorldTime`)이다.
- **preExposure.** UE는 지난 노출을 비동기 readback해 다음 프레임 `PreExposure`로 쓴다(`FViewInfo::UpdatePreExposure`). 장치 readback(GX8)은 그래프 기록 중에 부를 수 없으므로 RS6a의 preExposure는 호스트 값(기본 1)이고 노출·tone map은 1 ÷ preExposure를 곱해 어느 값에서나 같은 결과다. 자동 preExposure(렌더 lane의 비동기 버퍼 readback — 장치 API 확장)는 후속 RS-T14다.

### 29.4 RS6a — CombineLUT와 tone map

- **CombineLUT CS(`CombineLutCompute`).** UE `PostProcessCombineLUTs.usf` `MainCS`: 32³ 3D `RGBA16Float`(GLES image 형식에 RGB10A2 저장이 없다), 표본 (x, y, z) ÷ 31을 로그 인코딩으로 푼다 — 선형 = `LogToLin`(인코딩) − `LogToLin`(0)(`LogToLin`(c) = 2^((c − 444/1023) × 14) × 0.18, `GammaCorrectionCommon.ush:88`). 색 경로는 기본 색 보정(white balance·채도·대비 등 항등)을 뺀 UE Filmic 경로이며 `Color/FilmicToneCurve.rsh` `RocksFilmicDisplayColor`를 그대로 쓴다(넓은 색역 확장 → blue correction → `FilmToneMap` → 곡선 양 → 되돌림). 값은 선형 표시 색이다(sRGB 부호화는 대상 view). 색 보정 항목은 후속(계획 26절 catalog)이다.
- **tone map PS(`PostTonemapPixel`).** UE `TonemapCommonPS`의 기본 경로: 선형 = SceneColor × (1 ÷ preExposure × 노출 × vignette)(bloom은 RS6b, 색 tint·지역 노출·grain·sharpen·색수차는 후속), LUT 표본 = `LinToLog`(선형 + `LogToLin`(0)) × (31 ÷ 32) + 0.5 ÷ 32(삼선형). vignette = UE `ComputeVignetteMask` cos⁴: 위치 = 출력 viewport [−1, 1] × (1, 높이 ÷ 폭) × √2 ÷ √(1 + (높이 ÷ 폭)²)(`VignetteSpace`), 가중 = 1 ÷ (|위치 × 강도|² + 1)². 알파는 1이다(FXAA 휘도는 RS6c).
- **CPU 참조.** `Renderer/PostExposure.h`가 파라미터·평균(외곽값 제거)·적응 한 걸음·고정 노출을 double로 계산한다. self-test는 같은 histogram을 CPU로 만들고(고정소수 2^19 반올림 아님 — 내림까지 같게), LUT는 32³ 표본을 CPU filmic(CpuDisplayColor)으로 만들어 half로 자른 뒤 삼선형으로 읽는다.

### 29.5 RS6a — 시험

- **단위(`Renderer/Tests/PostExposureTests`).** UE 기본값 파라미터(scale 1/30, bias 1/3, `LuminanceMin` 2^−10, 최소·최대 평균 0.18 × 2^−10·0.18 × 2^20, M 값), 수동 EV100(4·60·100 → log2 960), 외곽값 제거 평균(한 bucket·두 bucket·백분율 경계·빈 histogram·백분율 같음), 적응 한 걸음(지수 구간·선형 구간·내림 속도·force·clamp).
- **self-test(Sandbox `PostChainSelfTest`, 6장치).** 합성 SceneColor(64×48, 두 휘도 띠·홀수 끝 제외 확인용 마지막 행·열 다른 값)로 사슬을 직접 부른다. 프레임 1(cut): 노출 텍스처 = CPU(평균·목표·노출). 프레임 2·3(장면 4배 밝게 — 1/60초·0.5초 간격): 지수·선형 구간의 노출 = CPU. 표시 픽셀(띠 중앙·모서리 vignette) = CPU 참조(채널 2/255). 수동 모드 프레임: 노출 = 고정 노출.
- **월드 화면.** world screen 기준 영상을 자동 노출·vignette로 갱신한다(사람 확인 대기), d3d12-deferred·d3d11·vulkan = d3d12.

### 29.6 RS6a 구현 기록(개정 90)

- **노출 이력.** RGBA32F 노출 텍스처의 제자리 읽기·쓰기는 GLES에서 보장되지 않으므로 프레임마다 새 1×1을 만들어 export하고(`SceneBuffers::latestExposure`), 다음 프레임이 import해 읽는다(HZB 이력과 같은 latest·previous 갈마들기). 이력이 없으면 빈 compute pass가 연 1×1을 previous로 묶고 상수 `hasHistory` 0으로 이전 배율 1을 쓴다. 이력은 같은 view·`historyReset` 아님·Ready일 때만 쓴다.
- **histogram 결정성.** thread마다 자기 groupshared 칸(64 bucket × 32 thread)을 2^19 고정소수 uint로 더하고 group 합도 uint로 더한다(atomic 없음 — 순서 무관 정수 합). 행은 group마다 하나(R32F, 폭 64)다.
- **표시 대상.** `RendererLaneScenes::Record`가 `RendererDisplayTarget`(스왑체인·형식·clear)을 받으면 사슬의 tone map이 스왑체인 sRGB view에 바로 쓴다(복사 pass·sRGB 왕복 없음). 첫 view만 clear하고 다음 view는 Load다. 표시 대상이 없으면 `DisplayColor` 렌더 타깃(`RendererDisplayFormat`)에 쓴다. Sandbox 렌더러 장면의 옛 tone map pass는 지웠다(내장 장면은 그대로).
- **GLES 상수 멤버 이름.** 상수 struct 멤버에 GLSL 예약어·내장 함수 이름(`input`·`output`·`normalize` 등)을 쓰지 않는다 — SPIRV-Cross가 이름을 바꿔 GLES 상수 버퍼 흉내(ShaderSystem 7.2절 5항)의 멤버 경로가 맞지 않는다. 그래서 `PostTonemapConstants::outputScale`·`PostHistogramConstants::area`·`BloomDownsampleConstants::sourceRect`다.
- **self-test 실제 구성.** 합성 SceneColor 64×48 half, view 사각형 (1, 1)–61×45(왼쪽 30열 0.5·나머지 2.0, view 밖·마지막 열·행은 1000 — 세면 평균이 크게 바뀐다), preExposure 2. 프레임 다섯: (1) 이력 없음 → 목표, (2) 2배·1/60초 → 지수 구간(목표에 못 미침 확인), (3) 32배·0.5초 → 선형 구간, (4) cut → 목표, (5) 수동 노출 → 고정 배율. histogram bucket은 CPU quad 규칙 histogram과 절대 1e−4, 노출 넷은 CPU 한 걸음(이전 배율은 GPU readback 값)과 상대 2e−3, 표시 색(프레임 1·4)은 CPU tone map(노출·vignette·half로 자른 32³ LUT 삼선형·sRGB 8 bit)과 ±2다. CPU filmic은 Sandbox `CpuDisplayColor` `FilmicDisplayLinear`다.

### 29.7 RS6b — bloom(개정 91)

UE 5.8 `AddGaussianBloomPasses`(`PostProcessBloomSetup.cpp:197`)·`FTextureDownsampleChain`(`PostProcessDownsample.cpp:195`)·`AddGaussianBlurPass`(`PostProcessWeightedSampleSum.cpp:467`)·`FilterPixelShader.usf`·`PostProcessBloom.usf` `BloomSetupCommon`과 tone map 합성(`PostProcessTonemap.usf:526`)의 기본 경로(`BM_SOG`, `r.BloomQuality` 5 → 6단, `r.Filter.LoopMode` 0 → 표본 32까지, `r.FastBlurThreshold` 7, `r.Filter.SizeScale` 1, `r.Bloom.Cross` 0)를 옮긴다.

- **설정(`PostSettings`).** `bloomIntensity` 0.675(0이면 bloom pass 없음)·`bloomGaussianIntensity` 1·`bloomThreshold` −1(−1 이하면 threshold 없음)·`bloomSizeScale` 4·`bloomSizes[6]` 0.3·1·2·10·30·64(%)·`bloomTints[6]` 0.3465·0.138·0.1176·0.066·0.066·0.061(회색 RGB). 1–6은 UE `Bloom1`–`Bloom6`(1이 가장 큰 해상도)다. dirt mask·FFT(convolution)·lens flare·local exposure는 후속이다.
- **축소 사슬.** view 사각형의 절반(UE `GetDownscaledRect` — min은 내림, max는 올림 나눗셈, 최소 1)이 1단(1/2), 다음 단은 앞 단 크기 올림 ÷ 2(최소 1)로 6단(1/2–1/64)이다. 단 텍스처는 view마다 원점 사각형(크기 = 범위)이고 형식 `PostBloomFormat` = `RGBA16Float`(UE `PF_FloatRGB` — GLES image 저장이 없어 바꿈)다. 1단은 SceneColor에서 bilinear 표본 하나(UE `r.PostProcessing.DownsampleQuality` 0): 입력 UV = (view min + (출력 픽셀 + 0.5) ÷ 출력 크기 × view 크기) ÷ SceneColor 크기, view의 bilinear 안쪽 경계([min + 0.5, max − 0.5] ÷ 크기)로 clamp. 2단부터는 고품질(`r.PostProcessing.DownsampleChainQuality` 1): 출력 픽셀 중심 UV ± 입력 texel 하나의 bilinear 넷 평균, max(·, 0). bilinear는 Load 넷으로 한다(엔진 pass에 샘플러를 묶는 경로가 없다 — 28.5절과 같다).
- **threshold.** `bloomThreshold` > −1이면 1단 결과에 UE `BloomSetupCommon`을 곱한다: 양 = saturate((휘도(색 ÷ preExposure) × 노출 − threshold) × 0.5), 휘도 가중은 sRGB 작업 공간 (0.2126390059, 0.7151686788, 0.0721923154)(UE `LuminanceFactors`), 노출은 이번 프레임 노출 텍스처 x다. UE는 1/2 SceneColor 뒤 따로 pass지만 texel 중심 표본이라 1단 pass 안에 합친다(같은 값).
- **Gaussian blur.** 작은 단(6단)부터 1단까지, 크기 > 10⁻⁸인 단마다 가로·세로 두 pass다. 반경 = 단 폭 × 크기 × `bloomSizeScale` × 0.01 × 0.5(UE `GetBlurRadius`), clamp 반경 = clamp(반경, 10⁻⁸, 31), 정수 반경 = min(ceil(clamp 반경), 31). 커널(UE `Compute1DGaussianFilterKernel`): i = −R, −R + 2, …, R마다 w0 = N(i), w1 = (i ≠ R면 N(i + 1), 아니면 0), 표본 위치 i + w1 ÷ (w0 + w1), 가중 w0 + w1, 합으로 정규화. N(x) = exp(−16.7 × (|x| ÷ clamp 반경)²). 셰이더가 같은 식으로 커널을 계산한다(UE는 CPU 표 — 루트 상수 128 byte에 32표본 표가 들어가지 않는다). 반경 ≥ 7이면 가로 pass 출력 폭이 올림 ÷ 2다(UE fast blur — 세로 pass가 그 텍스처를 원래 크기로 읽는다). 표본 = 출력 픽셀 중심 UV + 위치 × 축 ÷ 원래 단 크기, bilinear(UE `USE_MANUAL_UV_BORDER` 경로 — 안쪽 경계로 clamp한 표본 × 축마다 saturate(1 − 벗어난 texel 수)). 세로 pass 가중은 tint × (1/6) × `bloomIntensity` × `bloomGaussianIntensity`이고, 앞 단(더 작은) 결과를 출력 픽셀 중심 UV에서 안쪽 경계 clamp bilinear로 더한다(additive). 결과는 1단 크기 bloom 텍스처다.
- **tone map 합성.** 선형 = (SceneColor + bloom) × (1 ÷ preExposure × 노출 × vignette). bloom UV = view 안 UV(픽셀 중심 ÷ render 크기), 안쪽 경계 clamp bilinear다. bloom이 없으면(세기 0) 상수 표지 0으로 읽지 않는다.
- **셰이더 타입.** `BloomDownsampleCompute`(8×8, 쓰기 `BloomTarget`, 읽기 `BloomInput`·`Exposure`), `BloomBlurCompute`(8×8, 쓰기 `BloomTarget`, 읽기 `BloomFilter`·`BloomAdditive`). additive가 없으면 빈 1×1을 묶고 표지 0이다.
- **CPU 참조(`Renderer/PostBloom.h`).** `BloomBlurRadius`·`ComputeBloomKernel`(위치·가중)·`PlanBloom`(단 크기·반경·fast·가로 출력 크기·tint)이다. 영상 처리 CPU 기준(double, 단마다 half로 자름)은 Sandbox self-test에 둔다.
- **시험.** 단위(`PostBloomTests`): 커널 손 계산(반경 1·0.5·31 상한), 정규화 합 1, 단 계획(1280×720·홀수 view 사각형·1×1 바닥, fast 단). self-test: 64×48 노출 프레임의 표시 색이 bloom 포함 CPU와 같고, 400×240 장면(fast 단 포함)에서 bloom 텍스처 = CPU 참조(상대 10⁻², 최대값의 10⁻³), threshold 프레임, bloom 합(에너지) = CPU 합(상대 10⁻²), 세기 0이면 bloom 없는 표시와 같다.

- **구현 기록(개정 92).** 장치 결과: D3D12·D3D12 WARP·D3D11·D3D11 WARP·Vulkan·Vulkan software·GLES(ES 3.2·GL core) 모두 일곱 프레임 통과(Metal은 장치 없음). 축소 상수의 입력 사각형 멤버는 `sourceRect`다 — `input`은 GLSL ES 예약어라 GLES 상수 버퍼 흉내가 멤버 경로를 못 찾았다(29.6절 GLES 상수 멤버 이름). 월드 화면 기준 영상(`TestContent/Reference/WorldScene.png`)은 bloom을 넣어 다시 찍었다 — 밝은 바닥·하늘이 어두운 띠와 그림자로 번져 픽셀 약 9%가 바뀌고, 경로·backend 사이는 0%로 같다(사람 확인은 마지막 묶음).
