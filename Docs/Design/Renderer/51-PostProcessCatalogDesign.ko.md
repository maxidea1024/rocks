# 렌더러(Renderer) 설계 — 51. 후처리 catalog 설계(PP1–PP6)

[목차](README.ko.md)

## 51. 후처리 catalog 설계(2026-12-21, 개정 520–528)

계획 26장 후처리 catalog의 렌더러 쪽 구현 설계다. 11장의 `PostChain` 자리와 29장 RS6(노출·bloom·tone map·FXAA·TAA·spatial upscale) 위에 UE 5.8 `FPostProcessSettings`의 나머지 항목과 그 pass를 옮긴다. 순서는 사용자 확정(2026-12-15)대로 지역 노출 → DOF → motion blur → 렌즈 플레어·렌즈/필름 효과 → bloom 확장·HDR 출력 → PostProcess Volume·후처리 머티리얼이다.

- 이번 개정은 전체 나눔(51.2절), 공통 기반(51.3절), PP1 상세(51.4절)를 정한다. PP2–PP6의 상세는 각 단계를 시작하기 전에 이 장에 더한다(스펙 먼저). 51.5–51.9절은 범위와 나눔만 정한다.
- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **EN/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).

### 51.0 진행 상태(다음 세션 인계 — 단계가 바뀔 때마다 이 표를 고친다)

기준 시각 2026-12-21. 작업 branch `render-batch-512`(push 대상 `feature/engine-runtime`에는 아직 들어가지 않았다). 상태 값: **스펙** = 이 장에 구현 규칙 있음, **코드** = commit 있음, **빌드** = 빌드·단위 시험 통과, **GPU** = self-test 형식 넷 통과, **리뷰** = 리뷰 지적 반영 끝.

| 단계 | 상태 | commit | 남은 일 |
|---|---|---|---|
| PP1a | 스펙·코드·리뷰 | `4500faca0`, 리뷰 반영 `04422f6c7`(개정 527), ring 정체 Warning(개정 528 — PP1b3 commit에 같이) | `04422f6c7` 빌드 batch524 진행 중(첫 시도는 Commandlet clang OOM — 다른 빌드와 겹침, 다시 돌림). 단위 시험·self-test 장면 EX 형식 넷 |
| PP1b1 | 스펙·코드·리뷰 | `e48998e4b`, 리뷰 반영(개정 528 — PP1b3 commit에 같이: `PostSceneChainSizes`, 빈 노출 하나, bloom 사슬 노출 의존 뺌, 문서 모순) | 빌드·단위 시험(PostBloom `Renderer_PostSceneChainSizes`·RendererShaders_), self-test post chain 형식 넷, 빌드 뒤 바뀐 노출 값 기록(리뷰 S2 — 아래 PP1b1 리뷰 반영 항목) |
| PP1b2 | 스펙·코드 | `3b59c37f1` | 빌드·단위 시험(PostExposure `Renderer_PostExposureBasic*`·PostProcessView·RendererShaders_ 개수 14), self-test post chain 프레임 8·9(Basic) 형식 넷, 리뷰 |
| PP1b3 | 스펙·코드(개정 528) | PP1b3 commit(이 표를 고친 commit) | 빌드·단위 시험(PostExposure `Renderer_PostExposureMeterMaskWeight`·`BasicAverageMasked`·`CurveLut`), self-test post chain 프레임 10–13·수동 커브 프레임 형식 넷, 리뷰 |
| PP1c–PP1f, PP2–PP6 | 시작 전 | — | 51.4.3절부터 차례로(PP1e·PP1f 범위는 개정 526 UE 문서 대조로 넓혔다) |

- **빌드·시험 방법.** 빌드는 PP1a–PP1b2(가능하면 PP1b3까지)를 한 번에 한다. 단위 시험 filter: PostExposure, PostCurve, RenderView, RendererSettings, PostBloom, RendererShaders_, TangentCurve, Curves, PostProcessView. self-test는 d3d12 먼저, 다음 d3d11·opengl-es·vulkan-software(동시에 돌리지 않는다). 엔진 셰이더를 다시 cook한다(새 셰이더 `BasicEyeAdaptation.rsf`, include `EyeAdaptationCommon.rsh`).
- **아직 확인하지 않은 위험.** `BloomDownsampleConstants` 80 byte·노출 상수 96 byte(`PostHistogramConstants`·`EyeAdaptationConstants`·`BasicEyeAdaptationConstants`)의 root constant 배치(생성 헤더), 노출 CS 읽기 slot 넷(`PostComputeDispatch`), `R16Float` Sampled 업로드(GLES), `BasicEyeAdaptation.rsf`의 groupshared XOR 축소가 GLES·WARP에서 결정적인지, PP1b1에서 threshold bloom 값이 half 반올림만큼 바뀐 기준 영상.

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
| PP1a | 노출 readback ring(평균 지역 노출 자리는 PP1c 전까지 1), 자동 preExposure(`PreExposureMode::Automatic` — RS-T14를 흡수), 후처리 커브 타입 `PostCurve` | readback 값 = 노출 텍스처, 자동 preExposure에서 표시 = preExposure 1 표시(허용 오차), 고정 모드 시험 결과 불변, 형식 넷 |
| PP1b | half-res 장면 색·장면 축소 사슬(UE `FTextureDownsampleChain` — bloom과 공유, bloom setup pass 분리), histogram 입력 half-res(UE), `AEM_Basic`, metering mask, 노출 보정 커브 LUT | 사슬 = CPU 참조, bloom 표시 byte 동일(기존 시험), histogram·노출 = 바꾼 CPU 참조, Basic 노출 = CPU 참조, mask·커브 프레임 = CPU 참조 |
| PP1c | bilateral 지역 노출(grid·blurred log 휘도·평균 지역 노출 텍스처와 readback 연결·tone map·bloom setup 적용, 대비 커브) | grid·blurred = CPU 참조, 표시 = CPU 참조, 기본값은 지역 노출 없는 표시와 같음 |
| PP1d | exposure fusion 지역 노출(Laplacian 피라미드) | fusion 결과·표시 = CPU 참조 |
| PP1e | 노출 가시화(UE Visualize HDR·Visualize Local Exposure — RN6 보기 모드) | 가시화 영상 = CPU 참조, 보기 모드 메뉴 |
| PP1f | 노출 나머지 UE 항목(51.4.6절 — 방식 override·노출 품질·처리 해상도·illuminance 노출·고정 EV100·LUT 끈 CPU 경로) | 항목마다 CPU 참조 |
| PP2 | Diaphragm DOF(51.5절) | 51.5절 상세에서 정한다 |
| PP3 | motion blur(51.6절) | 51.6절 |
| PP4 | lens flare·dirt mask·색수차·film grain·vignette 확장·scene color tint·lens distortion·Panini(51.7절) | 51.7절 |
| PP5 | 색 보정 전체·ACES·LUT 텍스처·convolution bloom·HDR 출력(51.8절) | 51.8절 |
| PP6 | PostProcess Volume·카메라 설정 섞기·후처리 머티리얼·custom depth/stencil(51.9절) | 51.9절 |

### 51.3 공통 기반

- **설정 이름·기본값.** `PostSettings`에 더하는 필드는 UE 이름의 camelCase(접두 `b` 없음)와 `Scene.cpp` 기본값이다. 기본값이 효과를 켜는 항목(motion blur 양 0.5, lens flare 세기 1 등)은 기존 기준 영상을 바꾼다 — 그 단계 구현 기록에 바뀐 영상과 사람 확인을 적는다.
- **커브 `PostCurve`(RenderData).** UE `UCurveFloat*` 설정(`AutoExposureBiasCurve`·`LocalExposureHighlightContrastCurve`·`LocalExposureShadowContrastCurve`)의 값 타입이다. `PostSettings`는 값으로 복사되므로(lane packet) 고정 용량이다: Curves 모듈 `TangentCurveKey` 최대 `PostCurveMaxKeys`(16)개와 앞뒤 외삽. `present`(UE 포인터가 null이 아님)와 기본값(키가 없는 커브의 `TangentCurve` 기본값 — UE `FRichCurve::DefaultValue`)을 함께 담는다: `present`가 거짓이면 UE nullptr(커브 없음), 참이고 키 0개면 기본값을 돌려준다. 평가는 Curves 모듈의 키 span 평가 함수로 `TangentCurve::Evaluate`와 같은 결과다(span 평가가 없으면 Curves에 더한다 — `TangentCurve::Evaluate`가 그것을 부른다). 키가 16개를 넘는 커브는 `PostCurve`로 바꾸는 함수가 이름 있는 실패를 돌려준다(PP6 섞기·호스트가 받는다).
- **텍스처 설정.** UE `UTexture*` 설정(`AutoExposureMeterMask`·`BloomDirtMask`·`ColorGradingLUT`·`FilmGrainTexture`·`LensFlareBokehShape`·`BloomConvolutionTexture`·`VignetteTexture`)은 `RenderTextureRef`다(빈 ref = UE nullptr). 렌더러는 handle 표에서 찾고, 없거나 차원·형식이 맞지 않으면 그 효과를 끄고 view마다 Warning 한 번이다(UE는 dummy 텍스처 — 효과 없음과 같다).
- **엔진 pass의 표본.** 엔진 compute pass에 샘플러를 묶는 길이 없으므로(29.7절) bilinear·trilinear는 Load 넷·여덟로 한다. 주소 모드(clamp·mirror)는 좌표 계산으로 한다.
- **보기 모드.** UE show flag 가시화(Visualize HDR·Local Exposure·DOF·Motion Blur·Motion Vectors·Color Grading 등)는 RN6 `ViewMode` 값으로 더한다. 단계마다 가시화 하위 단계를 둔다.
- **자리(11.2절 갱신).** PP 단계가 들이는 pass 자리는 UE 순서를 따른다: DOF(PC1, render 해상도) → TAA·upscaler(PC3) → motion blur(PC4) → 장면 축소 사슬·지역 노출 grid(PC5a — PP1b·PP1c) → histogram·노출(PC6) → bloom(PC7 — FFT·setup) → lens flare(PC7a) → tone map(PC8 — 지역 노출·grain·색수차·dirt) → FXAA(PC9) → 후처리 머티리얼 자리(PP6) → spatial upscale(PC10 — lens distortion·Panini). 11.2절 표는 각 단계 구현 때 고친다.
- **시험 원칙.** 단계마다 UE 식의 CPU 참조(double), Sandbox self-test 형식 넷(d3d12·d3d11·opengl-es·vulkan-software), 효과를 끈 기본값에서 기존 시험 결과가 바뀌지 않음(기본값이 켜는 효과는 위 규칙).

### 51.4 PP1 상세 — 노출 확장·지역 노출

UE 기준: `R/PostProcess/PostProcessEyeAdaptation.cpp`(파라미터 `:593–772`, readback `:1430–1502`, preExposure `:1504–1593`, 보정 커브 `:463–491, 533–543`), `R/PostProcess/PostProcessHistogram.cpp`(`AddLocalExposurePass` `:475–542`), `R/PostProcess/PostProcessLocalExposure.cpp`, `R/PostProcess/PostProcessing.cpp:799–882, 1300–1470, 1522–1564`, `S/PostProcessHistogram.usf`, `S/PostProcessHistogramCommon.ush:251–357`, `S/PostProcessEyeAdaptation.usf:202–249`, `S/PostProcessLocalExposure.usf`, `S/PostProcessTonemap.usf:411–438, 475, 521–526`, `S/PostProcessBloom.usf:20–52`.

#### 51.4.1 PP1a — 노출 readback·자동 preExposure·커브

- **노출 텍스처는 그대로 1 × 1이다.** 소비자(tone map·bloom·TAA·노출 이력·SSR 시간 필터·외부 업스케일러 어댑터 — FFX·SDK는 1 × 1 노출 계약)를 바꾸지 않는다. UE `RWEyeAdaptationBuffer[1]`(평균 지역 노출)은 지역 노출이 없는 동안 늘 1이다(UE 노출 CS가 지역 노출 없음·수동 노출이면 1을 쓴다). 그래서 PP1a의 readback CS는 평균 지역 노출 자리에 상수 1을 쓰고, 따로 된 평균 지역 노출 1 × 1 텍스처(`PostExposureFormat`, 노출 CS의 두 번째 쓰기 대상)는 그 값을 처음 만드는 PP1c가 들인다(개정 521). tone map 등 지금 소비자는 읽지 않는다(UE도 preExposure에만 쓴다).
- **readback 판.** 노출 pass 뒤 compute `PostExposureReadbackCompute`(1 group, thread 8)가 노출 texel(float 넷)과 평균 지역 노출(float 하나 — PP1c 전에는 상수 1)을 bit 그대로 `RGBA8Unorm` 8 × 1 텍스처(`RenderTarget | Storage`)에 쓴다: texel i = float i의 byte 넷 ÷ 255(작은 끝 순서, 쓰지 않는 칸 0). 장치 readback(GX8)의 4 byte texel RenderTarget 계약 안이고 편집 picking 결과(49.4절)와 같은 부호화다(GLES image `rgba8` 가능). 그래프가 export해 view 이력에 둔다.
- **preExposure 모드(`ViewDesc`).** `PreExposureMode::Fixed`(기본 — 지금처럼 `preExposure` 값, `ValidateViewDesc`는 ≤ 0을 그대로 거부한다)와 `PreExposureMode::Automatic`(UE `FViewInfo::UpdatePreExposure`)이다. 렌더러 기본은 Fixed 1이라 기존 호스트·시험 결과는 바뀌지 않는다(51.3절). 실제 게임·편집 view를 만드는 호스트(WorldIntegration view 공급·ScreenRenderer)는 Automatic을 고른다 — UE 실제 view와 같다. 그 호스트의 기준 영상(월드 화면)은 바뀔 수 있어 구현 기록에 적는다.
- **자동 preExposure 계산(UE 순서).** view를 만들 때(`MakeRenderView` — ApplyFrame 안, View 상수를 채우기 전) view 이력의 `lastExposure`·`lastAverageLocalExposure`로 정한다. UE 우선순위대로: 노출이 표시에 영향을 주지 않는 보기 모드(UE `IsPreExposureRelevant` 거짓 — RN6 Unlit·Wireframe 등 tone map을 건너는 모드)는 1, 다음 고정값 `ViewDesc::preExposureOverride` > 0이면 그 값(호스트가 CVar `render.eye_adaptation.pre_exposure_override`를 옮긴다 — 다른 렌더 설정과 같은 호스트 전달 방식), 아니면 노출 값 — 수동 노출이면 이번 프레임 고정 노출(UE `bUseFixedExposure`), 자동이면 `lastExposure` > 0이면 그 값·아니면 1 — 에 scene color tint 휘도(PP4 전에는 1, 0.0001 아래로 내리지 않는다)와 `lastAverageLocalExposure`를 곱한다(UE `:1561–1592` — 수동 갈래도 tint·지역 노출을 곱한다). 마지막 갈래(수동 포함 — 고정값·관련 없음이 아닌 view)를 "readback 필요"로 표시한다(UE `bUpdateLastExposure`는 그 갈래 전체에서 참이다). 공급자(`ExposureFeedbackSource` — `RendererGpu`가 등록)가 없으면 처음 값이다.
- **회수·요청(UE `UpdateLastExposureFromBuffer`·`EnqueueExposureBufferReadback`).** 회수는 `RendererGpu::CollectSceneExposureReadbacks`가 **`Renderer::ApplyFrame` 앞**(BuildViews가 feedback을 읽기 전 — `RendererLaneScenes::Record`가 packet마다 부르고, ApplyFrame을 직접 부르는 호출자도 같은 순서로 부른다)에 scene의 ring마다 오래된 칸부터 `TryReadback`해 준비된 가장 새 칸 값을 `lastExposure`·`lastAverageSceneLuminance`·`lastAverageLocalExposure`에 둔다(UE `GetLatestReadbackBuffer`). 그래서 프레임 f 노출이 f+2 view의 preExposure가 된다 — UE와 같은 지연(f 노출 pass에서 복사, f+1 회수, f+2 `UpdatePreExposure`)이다(개정 527 — 처음 구현은 회수를 `AddScenePasses` 안에 두어 f+3이었다). 요청은 readback 필요 view이고 노출 이력이 있을 때만(UE `bUpdateLastExposure && bValidEyeAdaptationBuffer` — `SceneViewState.h:619–633`) `AddScenePasses` 시작(그래프 기록 전 — 장치 `BeginFrame`은 그래프 실행 안이라 `RequestReadback`이 Busy가 아니다)에 직전 프레임 readback 판으로 `Device::RequestReadback`을 부른다. 직전 프레임에 export한 판이 Ready가 아니면 계약 위반이라 view마다 Error 한 번이다. readback을 끈 view(Fixed·override로 바뀜)는 ring을 놓고 feedback만 둔다. 회수 실패·요청 실패·판 상태 오류는 각각 따로 한 번 알린다. view마다 ring 4칸(UE `MAX_READBACK_BUFFERS` 4)이고 가득 차면 그 프레임은 요청하지 않는다. 처음 값은 0·0·1(UE `SafeRelease`). 받은 값이 유한하지 않거나 노출·평균 지역 노출이 0 이하면 그 칸을 버리고 앞 값을 두며 view마다 Warning 한 번이다(UE는 `ensure`만 한다 — 조용한 대체가 아니라 기록한다). view가 사라지면 칸을 `ReleaseReadback`한다. 요청 실패는 그 view에 Error 한 번이고 그 칸은 비운다. readback 판 handle은 요청 뒤 이번 프레임 retired에 붙는다(장치 FIFO — 복사가 회수보다 먼저다). 29.3절의 "그래프 기록 중에 부를 수 없다"는 이 시점으로 풀린다(29.3절에 적는다).
- **`PostCurve`.** 51.3절. PP1a는 타입·평가·바꾸기 함수와 단위 시험(TangentCurve 평가와 같은 값 — 외삽·키 없는 기본값·없음·16키 상한 실패)만 넣는다.
- **CVar.** `render.eye_adaptation.pre_exposure_override`(float, 0, 음수 거부)를 `RendererSettings.cpp`에 등록하고 `PreExposureOverrideSetting()`으로 읽는다. `ViewDesc::preExposureOverride`는 유한해야 한다(`ValidateViewDesc`).
- **시험.** 단위: readback 판 부호화 왕복, preExposure 식(모드·보기 모드·override·수동·자동·tint·지역 노출 순서), ring(가득 참·순서·가장 새 칸·나쁜 값 버림·오류 칸), `Renderer::BuildViews`의 Automatic view(View 상수 1 ÷ 배율 포함)·Fixed view는 공급자를 묻지 않음, Fixed 기본 `ValidateViewDesc` 동작 불변, CVar 기본·범위. self-test 장면 EX(기하 없는 높이 안개, Automatic·Fixed 1 view 둘, 일곱 프레임): 프레임 간격 1/30초·프레임마다 노출 bias +0.5로 노출이 프레임마다 다르고(그것도 확인한다), 프레임 f 노출 판은 f+1에 요청·f+2 ApplyFrame 앞에 회수되어 그 값 = 프레임 f 노출 텍스처(bit 동일), f+2 view의 preExposure = 그 노출(bit 동일), Fixed view는 readback 상태가 없음, 사라진 view의 상태는 놓임, 마지막 프레임 Automatic 표시 = Fixed 1 표시(RGBA8 차 ≤ 2 — half 장면 색 반올림), 형식 넷.

#### 51.4.2 PP1b — 장면 축소 사슬·histogram 입력·Basic 노출·metering mask·보정 커브

- **나눔(개정 523).** PP1b1 = half-res 장면 색·장면 사슬·bloom setup 분리·histogram half-res, PP1b2 = `AEM_Basic`, PP1b3 = metering mask·보정 커브 LUT. 단계마다 아래 시험 중 그 범위 것을 완료 기준으로 한다.
- **PP1b1 구현 규칙.** half-res·사슬·setup은 모두 기존 `BloomDownsampleCompute`의 갈래다(`control.x`: 0 bilinear 하나 — UE `DOWNSAMPLE_QUALITY_LOW`, 1 넷 평균 — `HIGH`, 2 같은 크기 Load — bloom setup). bilinear·넷 평균 갈래는 알파도 표본·평균한다(UE `DownsampleCommon` float4). setup 갈래는 알파 0이다(UE `BloomSetupCommon`). 형식은 셋 다 `PostBloomFormat`(`RGBA16Float`)이다 — UE half-res `PF_FloatRGB`(R11G11B10)는 GLES image 형식이 아니라서 29.7절과 같은 이유로 바꾼다(정밀도는 UE보다 높다). half-res 크기는 `PostHalfResolutionSize`(UE `GetDownscaledRect` — 29.7절 1단 크기 식을 `PlanBloom`에서 떼어 낸 것)다. threshold가 있으면 bloom 1단 값은 half 반올림한 half-res에 threshold를 곱한 것이라(UE와 같은 순서) 전에 한 pass로 float 안에서 곱하던 값과 half 반올림만큼 다르다 — CPU 참조도 그 순서로 바꾼다. threshold가 없으면 bloom 값은 byte 그대로다.
- **PP1b2 구현 규칙(개정 524).** log 휘도 알파는 별도 setup pass(UE `AddBasicEyeAdaptationSetupPass`)를 두지 않고 사슬 단 1 축소 dispatch에 합친다: `BloomDownsampleConstants`에 `logLuminance`(켬, histogram scale·bias, 휘도 하한)를 더하고(80 byte) `luminance.w`에 노출 휘도 가중(`ExposureLuminanceWeight` 1/3 — UE `r.AutoExposure.LuminanceMethod` 0)을 둔다. 알파 = scale × clamp(log2 max(dot(rgb ÷ preExposure, w), `LuminanceMin`), −10, 20) + bias이고 rgb는 half로 반올림하기 전 값이다(UE는 반올림된 단 1을 다시 읽는다 — 차는 half 한 ulp의 log, 시험 허용 안). Basic의 `LuminanceMin`은 0.0001이다(UE `:690–693`). 평균은 새 `BasicEyeAdaptationCompute`(16 × 16 thread group 하나, subregion은 UE와 같이 열마다 행을 더한다, 가중 = max(1, 0.05) — mask는 PP1b3, histogram bucket floor(saturate(a) × 63) = 0이면 × 흑 bucket 가중, 빈 subregion (0, 10⁻¹⁰), group 합은 XOR 나비)가 사슬 마지막 단(1/64, 원점 사각형)을 읽어 내고, 적응 한 걸음은 histogram CS와 같은 `EyeAdaptationCommon.rsh`(새로 떼어 낸 공통 include)다. 상수는 `BasicEyeAdaptationConstants`(80 byte — 적응 칸은 `EyeAdaptationConstants`와 같은 자리, 마지막 칸이 사각형 크기)다. Basic이면 histogram은 빈 것(행 0)이고 장면 사슬은 bloom과 무관하게 늘 만든다. 평균 지역 노출(UE `:338–353`)은 PP1a와 같이 PP1c로 옮긴다(그 전에는 readback 자리 1). 알 수 없는 노출 방식 값은 view를 그리지 않는다(`InvalidArgument`). World `AutoExposureMethod::Basic`은 렌더러 Basic으로 옮긴다(지원 안 함으로 세지 않는다).
- **PP1b3 구현 규칙(개정 525).** `PostSettings`에 `autoExposureMeterMask`(`RenderTextureRef`, 빈 ref = UE nullptr)와 `autoExposureBiasCurve`(`PostCurve`, `present` 거짓 = 없음)를 더한다. World `PostProcessSettings`에는 텍스처·커브 asset 칸이 아직 없다 — 다른 `UTexture*`·`UCurveFloat*` 설정과 함께 PP6(섞기·asset 칸)이 옮기고, 그 전에는 호스트가 `PostSettings`에 직접 넣는다.
  - **mask 찾기(개정 528 구현).** `RendererGpu`가 사슬 입력을 만들 때(수동 노출이 아니면) ref를 handle 표에서 찾는다: Ready 텍스처이고 장치가 알려 준 slice가 1이면 장치 mip·slice 수(`Device::GetTextureSubresources` — 장치가 모르면 1 × 1 선언)로 그래프에 import해 `PostChainInputs::meterMask`로 넘긴다. 같은 mask를 쓰는 view는 한 import를 같이 읽는다. 없거나 맞지 않으면 mask를 끄고 **그 mask ref에 Warning 한 번**이다(`meterMaskReported_` — sky cube `skyCubemapReported_`와 같은 규칙, 쓸 수 있게 되면 비운다). handle 표에는 텍스처 desc가 없으므로 형식은 렌더러가 보지 않는다 — 호스트 계약은 색(float로 읽히는) 형식이고 x 채널을 쓴다. 크기 칸(`meterMaskSize`)은 두지 않고 셰이더가 `GetDimensions`로 읽는다. 사슬은 mask가 없으면 빈 텍스처를 묶고 상수 표지로 가중 1을 쓴다(UE `WhiteDummy` — 같은 값).
  - **mask 가중(UE `AdaptationWeightTexture`).** mask 텍스처 mip 0의 x 채널을 화면 UV로 bilinear·clamp 표본한다(51.3절 — Load 넷, px = u × 폭 − 0.5). histogram은 quad마다 한 번 quad 왼쪽 위 texel의 UV = (texel − 사각형 min) ÷ 사각형 크기(UE `PostProcessHistogram.usf:139–141`)로 표본해 두 bucket 가중(흑 bucket 가중 뒤)에 곱한다. Basic은 texel (i, j)마다 UV = (i ÷ 폭, j ÷ 높이)(UE `:99` — 0.5를 더하지 않는다)로 표본해 가중 = max(mask, 0.05)다. CPU 참조는 `MeterMaskWeight`(같은 식, double)이고 `ReferenceHistogram`·`BasicAverageLuminance`가 받는다.
  - **보정 커브 LUT(UE `CreateCurveLUT`·`EyeAdaptationCommon`).** 커브가 있고 수동 노출이 아니면(UE 수동은 고정 노출 — 커브를 무시한다) 렌더러가 64표본 i마다 2^`EvaluatePostCurve`(−10 + 30 × i ÷ 63, 0)을 `R16Float` 64 × 1(`ExposureCurveLutFormat`)로 굽고 그래프 `UploadTexture`로 올린다. UE는 view 상태에 두고 커브가 바뀐 프레임에만 다시 굽지만 Rocks는 view 이력 없이 매 프레임 128 byte를 올린다(값은 같다 — 커브 비교 비용이 더 크다). 노출 CS(histogram·Basic 모두 — `EyeAdaptationCommon.rsh`)가 EV = log2(평균 ÷ 0.18 ÷ `LuminanceMax`)를 texel 좌표 (EV + 10) × 63 ÷ 30(UE scale·bias를 texel로 푼 식)으로 바꿔 clamp한 두 texel을 선형 보간하고 그 값을 회색 보정에 곱한다 — 적응·출력 w 모두 곱한 보정이다. 커브가 없으면 1이다. 상수는 `EyeAdaptationConstants`·`BasicEyeAdaptationConstants`에 `curve`(켬, `LuminanceMax`의 역수, mask 켬, 0)를 더한다(96 byte). CPU 참조는 `BakeExposureCurveLut`(half 반올림)·`ExposureCurveFactor`이고 `EyeAdaptationStep`이 곱 인자를 받는다.
  - **시험(개정 528 구현).** 단위: `Renderer_PostExposureMeterMaskWeight`(2 × 2 mask texel 중심·사이·clamp·없음), `Renderer_PostExposureBasicAverageMasked`(열마다 다른 가중 → log 평균 3.8, 고른 mask = mask 없음), `Renderer_PostExposureCurveLut`(선형 키 (−10, 0)·(20, 3): 표본 0·21·42·63 = 1·2·4·8, 크기 다름 거짓, 보간·clamp·빈 LUT, `EyeAdaptationStep` 곱 인자). self-test post chain: mask는 4 × 2 RGBA16Float(x = 0, 0.25, 1, 1 / 0.5, 0, 1, 0.75 — 어두운 왼쪽을 덜 센다)를 장치 텍스처로 만들어 import한다. 프레임 10 histogram + mask·bloom 끔(띠 장면 cut — half-res만 있고 장면 사슬 없음도 본다, PP1b1 리뷰 N5), 프레임 11 Basic + mask(점광 장면 cut), 프레임 12 histogram + 커브(보정이 설정 보정보다 커짐), 프레임 13 Basic + 커브 + mask, 수동 + 커브 + mask = 고정 배율 그대로. 노출 = CPU 참조(`ReferenceHistogram` quad 가중·`BasicAverageLuminance` mask·`CurveFactor`). 커브 없음·mask 없음 프레임은 기존 값 그대로다.
- **PP1b1 리뷰 반영(개정 528).**
  - **장면 사슬 단 크기(S1).** 단 i 크기는 앞 단 크기의 올림 ÷ 2가 아니라 UE `FTextureDownsampleChain`처럼 view 사각형에 `GetDownscaledRect`를 단마다 다시 건 것이다(min ÷ 2 버림, max ÷ 2 올림 — view 시작이 홀수면 1 texel 다르다, 예: view (4, 2)–390 × 236은 195 × 118 → 98 × 60 → 50 × 30 → 25 × 15 → 13 × 8 → 7 × 4). 새 `PostSceneChainSizes`(R/`PostBloom.cpp`)를 `PlanBloom`·사슬·self-test CPU 참조가 같이 쓴다. 텍스처는 원점 사각형 그대로이고 표본은 사각형끼리 UV 대응이라 크기만 맞으면 UE와 같은 texel 값이다.
  - **알파(N1).** UE half-res는 `PF_FloatRGB`라 알파가 없다(읽으면 1). Rocks는 장면 알파를 표본·평균해 들고 가지만 Basic 단 1 이후 말고는 읽는 곳이 없다 — UE와 다른 점으로 적어 둔다. setup 알파 0·bilinear 알파는 시험하지 않는다(읽는 곳이 생기면 그 단계에서 시험한다).
  - **사슬 조건(N2).** UE는 threshold가 있어도 Gaussian bloom이면 장면 사슬을 만들지만(`PostProcessing.cpp:878–882`) 그때 bloom은 setup 사슬을 쓰므로(`:1530–1561`) 소비자가 없어 만들지 않는다 — 출력은 같다.
  - **정리(N4·N5).** 이력 없는 노출 자리는 앞에서 만든 빈 노출을 다시 쓰고, bloom setup 뒤 넷 평균 단은 노출을 읽지 않으므로 빈 노출을 묶는다(노출 pass 의존 없음).
  - **기록할 값(S2).** histogram 입력이 half-res로 바뀌어 기본 Histogram 노출을 쓰는 `MaterialSceneSelfTest` 장면의 노출이 바뀐다. 빌드 뒤 장면 EX 등 바뀐 값을 51.0절 표·이 항목에 적는다(아직 빌드 전).
- **PP1a 리뷰 반영 보탬(개정 528).** 노출 readback ring이 가득 차 요청을 건너뛴 프레임이 `ExposureReadbackStallFrames`(16) 이어지면 view마다 Warning 한 번이다(`CollectSceneExposureReadbacks`를 빠뜨린 `ApplyFrame` 호출자나 GPU 정체 — 전에는 로그 없이 갱신이 멈췄다). 요청이 되면 수를 0으로 되돌린다.

- **half-res 장면 색과 장면 축소 사슬(UE `PostProcessing.cpp:1300–1427`).** half-res 장면 색(UE `AddDownsamplePass`, `r.PostProcessing.DownsampleQuality` 0 — bilinear 하나, view 사각형 `GetDownscaledRect`)을 먼저 만들고 그것을 1단(1/2)으로 하는 6단 사슬(UE `FTextureDownsampleChain`, 2단부터 고품질 넷 평균 — 29.7절 단 번호: 1단 = 1/2 … 6단 = 1/64)을 만든다. 지금 bloom 축소 1단은 threshold를 안에 곱하므로 나눈다: threshold·지역 노출 적용이 없으면 bloom이 장면 사슬을 그대로 쓰고(UE `:1530`), 있으면 half-res에 bloom setup pass(UE `AddBloomSetupPass` — 식은 29.7절과 같다)를 건 뒤 bloom 전용 사슬을 만든다(UE `:1536–1561`). threshold 프레임의 값은 half 반올림만큼 바뀌므로 CPU 참조도 같은 순서로 바꾼다(PP1b1 구현 규칙). 장면 사슬은 필요한 소비자(Basic 노출·blurred 휘도·threshold 없는 bloom)가 있을 때만 만든다(UE `bProduceSceneColorChain` — UE는 threshold여도 만들지만 소비자가 없다, PP1b1 리뷰 반영 N2).
- **histogram 입력(UE `:1380`).** histogram CS 입력을 half-res 장면 색으로 바꾼다(UE와 같다 — 29.3절은 전체 해상도였다). 노출 CPU 참조도 half-res로 바꾸고, 바뀌는 노출 시험 기대값·기준 영상을 구현 기록에 적는다.
- **`AEM_Basic`.** `AutoExposureMethod::Basic` = 2다(UE는 `AEM_Basic` 1·`AEM_Manual` 2지만 Rocks는 RS6a에서 `Manual` = 1로 정했으므로 값은 다음 번호다 — 이름 대응만 UE와 같다). log 휘도 알파는 사슬의 **첫 축소 pass**에서 넣는다(UE `PostProcessDownsample.cpp:237–242` `BasicEyeAdaptationSetup`: 알파 = clamp(log2 노출 휘도, −10, 20) × histogram scale + bias)이고 뒤 단은 그 알파를 평균으로 내린다(평균의 log가 아니라 log의 평균). `BasicEyeAdaptationCS`(UE `S/PostProcessEyeAdaptation.usf:307–367`)를 옮긴다: 16 × 16 thread가 마지막 단을 subregion으로 나눠 가중 합(가중 = max(`AdaptationWeightTexture`, 0.05), bucket 0이면 × black bucket 영향 — `:91–125`), group 축소, (평균 − bias) ÷ scale의 exp2가 평균 장면 휘도다. 평균 지역 노출은 subregion log 평균별 `CalculateLogLocalExposure`의 개수 가중 평균이다(UE `:338–353` — histogram 식과 다르다).
- **metering mask(`autoExposureMeterMask`).** histogram·Basic 가중이 UE `AdaptationWeightTexture`(`S/PostProcessHistogramCommon.ush`)를 따른다 — mask 텍스처의 화면 UV bilinear 값(mask가 없으면 1). histogram은 quad마다 한 번 표본한다(UE `S/PostProcessHistogram.usf:139–141`).
- **노출 보정 커브(`autoExposureBiasCurve`).** UE 기본 `r.EyeAdaptation.ExposureCompensationCurveLUT` 참의 GPU 경로다: 렌더러가 64표본(x = −10 … 20 — UE `NumSamples`·`MinX`·`MaxX`, 표본 x는 UE `UpdateExposureCompensationCurveLUT`와 같은 식)마다 **2^커브값**을 `R16Float` 64 × 1에 굽고(UE `PostProcessEyeAdaptation.cpp:834–842` — 커브 값이 바뀐 프레임에만 올린다, 표본만 하므로 GLES storage 제약과 무관), 노출 CS가 EV = log2(평균 휘도 ÷ 0.18 ÷ `LuminanceMax`)를 UE scale·bias(`:533–543`)로 좌표로 바꿔 선형 보간한 값을 보정에 **곱한다**(UE `.usf:175–179` — `MiddleGreyExposureCompensation` = 설정 보정 × 스칼라 커브(LUT 경로에서 1, `.cpp:633`) × LUT). 커브가 없으면 1이다(UE `WhiteDummy`, `.cpp:786`).
- **시험.** 장면 사슬 6단 = CPU 참조(29.7절 허용), bloom 기존 시험 그대로, histogram half-res 노출 = 바꾼 CPU 참조, Basic 노출 = CPU 참조(첫 단 log 알파·가중·적응), mask(반쪽 0) 노출 = CPU 참조, 보정 LUT 값 = CPU 평가의 2^, 커브 노출 = CPU 참조.

#### 51.4.3 PP1c — bilateral 지역 노출

- **설정(UE 이름·기본값).** `localExposureMethod`(`Bilateral` 0·`Fusion` 1, 기본 Bilateral), `localExposureHighlightContrastScale` 1·`localExposureShadowContrastScale` 1, `localExposureHighlightContrastCurve`·`localExposureShadowContrastCurve`(없음), `localExposureDetailStrength` 1, `localExposureBlurredLuminanceBlend` 0.6, `localExposureBlurredLuminanceKernelSizePercent` 50, `localExposureHighlightThreshold` 0·`localExposureShadowThreshold` 0, `localExposureHighlightThresholdStrength` 1·`localExposureShadowThresholdStrength` 1, `localExposureMiddleGreyBias` 0.
- **켜짐(UE `:799–805`).** 대비 둘 중 하나가 1이 아니거나(UE `IsNearlyEqual` 허용 10⁻⁸), 커브가 있거나, detail이 1이 아니면 켠다. 기본값은 꺼져 있다.
- **bilateral grid(UE `AddLocalExposurePass`).** compute `LocalExposureGridCompute`: 입력 half-res 장면 색(PP1b), group 8 × 8, thread마다 8 × 8 texel(2 × 2 quad 열여섯 — histogram과 같은 quad, 홀수 끝 행·열 제외), bucket 32. 휘도 = UE `CalculateEyeAdaptationLuminance`(색 ÷ preExposure), 위치 = saturate(log2 휘도 × histogram scale + bias), 두 bucket에 (가중, 위치 × 가중)을 16 + 16 bit 고정소수(UE `PackTwoFloatToUINT32`, scale 2⁹)로 groupshared에 InterlockedAdd한다(정수 합이라 결정적). 끝에 bucket마다 (Σ log 휘도, Σ 가중)을 3D 텍스처(타일 x, 타일 y, 32)의 xy에 쓴다(log 휘도 = (Σ 위치·가중 − Σ 가중 × bias) ÷ scale). 형식은 `RGBA32Float`(zw 쓰지 않음)다 — UE `PF_G32R32F`(RG32Float)는 GLES image 형식이 아니라서(ES 3.1 image 형식에 rg32f 없음 — `GlesFormats.cpp`) 형식 넷이 모두 storage로 쓰는 형식으로 바꾼다. black bucket·mask 가중은 쓰지 않는다(UE와 같다).
- **blurred log 휘도(UE `AddLocalExposureBlurredLogLuminancePass`).** blend > 0일 때만: 장면 사슬 **5단(1/32 — UE `BlurredLumMip` 4, 0부터 센 번호)**의 log2 휘도를 쓰고(`LocalExposureLogLuminanceCompute`), bloom Gaussian blur CS(29.7절)를 tint 1·additive 없음·`kernelSizePercent` = 설정 값·mirror 주소(UE `UseMirrorAddressMode`)로 가로·세로 건다 — blur 상수에 mirror 표지를 더한다. 형식은 `PostBloomFormat`(`RGBA16Float`, x만 쓴다)이다 — UE `PF_R16F`는 GLES image 형식이 아니라서 29.7절과 같은 이유로 바꾼다(정밀도는 같은 half). blend가 0이면 검은 1 × 1을 묶는다(UE `BlackDummy`).
- **파라미터(CPU, UE `GetLocalExposureParameters`).** 대비에 커브를 곱한다: 평균 장면 휘도 = PP1a `lastAverageSceneLuminance`(> 0일 때만), EV = UE `LuminanceToEV100`(렌즈 감쇠 `LuminanceMax`) + log2(1 ÷ 0.18). middle grey 보정 = 2^`middleGreyBias`, 수동 노출이면 노출 보정 설정 × 스칼라 보정 커브 값(LUT 경로라 1 — 51.4.2절)으로 나눈다. grid UV scale = half-res 크기 ÷ (64 × 타일 수)(UE `GetLocalExposureBilateralGridUVScale`). Fusion이면 PP1d의 EV 변환을 더한다.
- **threshold 범위(이름 있는 규칙).** UE는 smoothstep 끝값을 threshold + 1 ÷ (1 − strength)로 둬서(`S/PostProcessHistogramCommon.ush:294, 299`) 기본 strength 1에서 1 ÷ 0이다(IEEE에서 +∞ → T = 0). GLSL ES에서는 0 나눗셈·edge0 ≥ edge1 smoothstep이 정의되지 않으므로 CPU가 역 범위 `thresholdRangeInverse` = max(1 − strength, 0)를 넘기고 셰이더는 t = saturate((|base| − threshold) × 역 범위), T = t²(3 − 2t)로 계산한다. strength ≥ 1이면 역 범위 0 → T = 0으로 UE(IEEE) 결과와 같고, strength > 1(UE에서 정의되지 않음)도 같은 값이다. CPU 참조도 같은 규칙이다.
- **평균 지역 노출(UE `COMPUTE_AVERAGE_LOCAL_EXPOSURE`).** histogram 노출 CS가 bucket마다 `CalculateLogLocalExposure`(base = bucket 휘도 + log2 노출, detail 0)를 histogram 값으로 가중 평균해 exp2로 평균 지역 노출 텍스처에 쓴다(UE `.usf:202–228`). Basic은 51.4.2절 식이다.
- **tone map 적용(UE `LOCAL_EXPOSURE_MODE_BILATERAL`).** 휘도 = 장면 색 ÷ preExposure의 노출 휘도, middle grey = log2(0.18 × 노출 w × middle grey 보정), base = `CalculateBaseLogLuminance`(grid trilinear — UVW = view UV × grid UV scale, z = (위치 × 31 + 0.5) ÷ 32, Σ 가중 < 0.001이면 blurred로 대체 — 그리고 blurred bilinear, blend로 섞고 + log2 노출), 지역 노출 = `CalculateLocalExposure`(threshold·대비·detail — `S/PostProcessHistogramCommon.ush:279–315`, threshold는 위 규칙). 선형 = 장면 색 × tint × (1 ÷ preExposure × 노출 × vignette × 지역 노출) + bloom × (1 ÷ preExposure × 노출 × vignette)(UE `:521–526` — bloom에는 곱하지 않는다). sharpen의 HDR 가장자리 값에도 지역 노출을 곱한다(UE `:475`). 셰이더는 상수 표지로 고른다(UE permutation `LOCAL_EXPOSURE_MODE` 대신).
- **bloom 적용(UE `r.Bloom.ApplyLocalExposure` 참).** bilateral grid가 있으면 bloom setup pass(PP1b)가 `S/PostProcessBloom.usf:40–52`대로 지역 노출을 곱한다. CVar `render.bloom.apply_local_exposure`(bool, 참)를 등록한다.
- **CPU 참조(`Renderer/PostLocalExposure.h`).** grid 만들기(같은 고정소수), blurred, 파라미터, `CalculateLogLocalExposure`(threshold 규칙)·`CalculateBaseLogLuminance`, 평균 지역 노출 — double.
- **시험.** 단위: threshold(strength 0.5·1·1.5)·대비·detail 손 계산, 파라미터(커브·수동 노출 보정·UV scale), 고정소수 합. self-test: 밝은 창·어두운 방 합성 HDR 프레임(대비 0.5·0.8, detail 1.5, threshold 1)에서 grid = CPU(bit 동일), blurred = CPU(상대 10⁻³), 평균 지역 노출 = CPU, 표시 = CPU(LUT 보간 허용), bloom 프레임 = CPU, 기본값 표시 = 지역 노출 코드 전 표시(byte 동일), 형식 넷.

#### 51.4.4 PP1d — exposure fusion 지역 노출

- **UE `AddLocalExposureFusionPass`.** 입력은 TAA 뒤 장면 색(UE `SceneColorSlice`, 전체 해상도)이다. setup CS: 휘도 = 노출 휘도 × (1 ÷ preExposure) × 노출, 노출 셋(그대로·× highlight·× shadow — highlight = 2^−lerp(6, 0, c), shadow = 2^lerp(6, 0, c), c는 51.4.3절 대비), 각각 `ExposureFusionTonemap`(FilmToneMap(film 설정) 뒤 sqrt), 가중 = exp2(−(v − target)² ÷ (2 × 0.2²)) 정규화(target = `render.local_exposure.fusion_target_luminance` 0.5). 두 축소 사슬(고품질, 단 수 = clamp(`render.local_exposure.fusion_levels` 16, 1, log2(짧은 변) + 1))과 굵은 단부터의 Laplacian 섞기(결과 = 굵은 결과 bilinear + dot(단 값 − 굵은 단 bilinear, 가중))다.
- **tone map(UE `LOCAL_EXPOSURE_MODE_FUSION`).** 지역 노출 = `ExposureFusionInverseTonemap`(min(fusion, 1)) ÷ 휘도 — `FilmToneMapInverse`를 `Color/FilmicToneCurve.rsh`에 더한다(UE `TonemapCommon.ush`).
- **시험.** setup 값·피라미드 섞기 = CPU 참조(상대 10⁻³), 표시 = CPU, 형식 넷.

#### 51.4.5 PP1e — 노출 가시화

- **보기 모드.** `ViewMode::VisualizeHdr`(UE Visualize HDR — `R/PostProcess/PostProcessVisualizeHDR.cpp`: histogram 막대·노출 곡선·값 글자)와 `ViewMode::VisualizeLocalExposure`(`R/PostProcess/PostProcessVisualizeLocalExposure.cpp`, `S/PostProcessVisualizeLocalExposure.usf`)를 RN6에 더한다. UE와 같이 tone map 뒤 자리다.
- **Visualize HDR 내용(UE 문서·`PostProcessVisualizeHDR.cpp`).** histogram 차트(양 끝 = histogram log 최소·최대, 목표 EV100 파란 선·실제 보라 선·보정 뒤 최종 흰 선), 노출·커브 값 목록(평균 EV100, 보정(설정)·보정(커브)·보정(전체)), 초점 점의 NIT·LUX 값이다. histogram 디버그 가시화 `r.EyeAdaptation.VisualizeDebugType` 1(`PostProcessEyeAdaptation.cpp:95` — histogram 범위 아래 픽셀 빨강·위 파랑)은 CVar `render.eye_adaptation.visualize_debug_type`으로 같은 보기 모드 안에 넣는다.
- **글자.** UE는 canvas 글자로 값을 쓴다. 렌더러에는 글자 그리기가 없으므로 PP1e 상세(착수 전)에서 RS13 단순 요소에 글자 요소를 더하는 방법을 정한다.

#### 51.4.6 PP1f — 노출 나머지 UE 항목

PP1a–e 뒤에 옮긴다(상세는 착수 전 이 절에 더한다).

- `r.EyeAdaptation.MethodOverride`(`R/PostProcess/PostProcessEyeAdaptation.cpp:77–86`)·`r.EyeAdaptationQuality`(`:359–374` — 품질 0·1·2의 노출 끄기·Basic 강제)·`r.EyeAdaptation.BlackHistogramBucketInfluence`(지금 상수 — CVar로).
- 처리 해상도 `r.PostProcessing.QuarterResolutionDownsample`·eighth(UE `PostProcessing.cpp:872–873` — grid·histogram·사슬 기준 해상도).
- illuminance 노출(`r.AutoExposure.IgnoreMaterials*` — `:143–198`, `PostProcessing.cpp:1382`): 머티리얼 반사율을 뺀 조도로 histogram을 만든다(GBuffer·Forward+ 보조 출력 필요 — 그 입력 계약은 착수 때 정한다).
- 고정 노출 `ExposureSettings.bFixed`·`FixedEV100`(UE `.cpp:641–648` — 에디터 viewport 노출 고정, `ViewDesc` 설정).
- `r.EyeAdaptation.ExposureCompensationCurveLUT` 0의 CPU 경로(UE `GetAutoExposureCompensationFromCurve` — `lastAverageSceneLuminance` 사용).
- 휘도 범위 확장 끔(UE 프로젝트 설정 `r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange` — `.cpp:339` `IsExtendLuminanceRangeEnabled`): RS6a는 켬(EV100 의미)으로 고정했다. 끔이면 `LuminanceMax`가 렌즈 감쇠와 무관하게 1이고(`.cpp:378–388`), 최소·최대 밝기가 휘도(cd/m²) 그대로, histogram 범위가 log2 휘도다(`.cpp:610–611, 659–668`). CVar `render.auto_exposure.extend_default_luminance_range`(bool, 기본 참 — 지금 결과 불변)와 끔 갈래 CPU 참조를 더한다.
- `r.EyeAdaptation.ExponentialTransitionDistance`(`.cpp:88` — 지금은 상수 `ExposureExponentialTransitionDistance` 1.5)를 CVar `render.eye_adaptation.exponential_transition_distance`로 바꾼다(기본 1.5, 음수 거부).
- 편집기 viewport 노출 덮어쓰기 UI(UE 보기 모드 메뉴의 "게임 설정"·"자동" 체크와 EV100 슬라이더 → `FExposureSettings`): 위 고정 노출 항목의 편집기 쪽이다. Editor viewport 보기 메뉴(RN6)에 넣고 `ViewDesc` 고정 노출 칸으로 넘긴다.
- `r.Mobile.EyeAdaptation`(`R/PostProcess/PostProcessMobile.cpp:30`)은 UE 모바일 렌더러 전용이다. Rocks는 GLES도 데스크톱 사슬을 쓰고 모바일 렌더러가 없으므로 이 장에서는 대응이 없다 — 모바일 렌더러 단계가 생기면 그 단계 스펙이 받는다(빼는 것이 아니라 자리를 옮긴다). `r.EyeAdaptationQuality`는 위 첫 항목이다.
- **UE 문서 대조(개정 526 — "Auto Exposure" 문서, `dev.epicgames.com/documentation/unreal-engine/auto-exposure-in-unreal-engine`).** 미터링 방식 셋(Histogram·Manual = RS6a, Basic = PP1b2), 수동 식·물리 카메라 노출(RS6a), 노출 보정(RS6a), 보정 커브·metering mask(PP1b3 — 문서도 histogram·Basic 둘 다 mask를 쓴다고 한다), 속도·지수 전환 거리(RS6a, CVar는 위), 휘도 범위 확장(위), 사전 노출(PP1a — UE 프로젝트 설정 `r.UsePreExposure`는 Rocks `PreExposureMode`), 지역 노출 설정 전체(PP1c·PP1d — threshold·threshold 세기 포함), 가시화 HDR·지역 노출·histogram 디버그(PP1e), 편집기 viewport 덮어쓰기(위), 모바일(위). 문서에만 있고 이 장에 자리가 없는 항목은 없다.

### 51.5 PP2 — DOF(범위)

- UE `R/PostProcess/DiaphragmDOF.cpp`·`DiaphragmDOFUtils.cpp`·`S/DiaphragmDOF/*.usf`(gather·scatter·recombine·hybrid scatter), 가시화 `R/PostProcess/PostProcessBokehDOF.cpp`(Visualize DOF). `R/PostProcess/PostProcessDOF.cpp`는 UE 모바일 Gaussian DOF라 대상이 아니다(Rocks GLES는 desktop 경로 — 29.8절 upscale과 같은 판단). 단 UE 설정의 모바일 항목(`DepthOfFieldScale`·`NearBlurSize`·`FarBlurSize`·`FocalRegion`·`NearTransitionRegion`·`FarTransitionRegion`·`MobileHQGaussian`)도 `PostSettings`에 두어 PP6 섞기가 잃지 않게 한다.
- 설정: `depthOfFieldEnabled`·`FocalDistance`·`Fstop`·`MinFstop`·`BladeCount`·`SensorWidth`·`SqueezeFactor`·`DepthBlurAmount`·`DepthBlurRadius`·`Occlusion`·`SkyFocusDistance`·`VignetteSize`·`UseHairDepth`·`PetzvalBokeh`·`PetzvalBokehFalloff`·`PetzvalExclusionBoxExtents`·`PetzvalExclusionBoxRadius`·`AspectRatioScalar`·`MatteBoxFlags`·`BarrelRadius`·`BarrelLength`(UE `DepthOfField*`).
- 나눔(안): PP2a CoC·setup·축소·타일 CoC, PP2b gather(전경·배경·약한 흐림), PP2c scatter bokeh(조리개 날 모양), PP2d recombine·반투명(AfterDOF 합성과의 순서)·hybrid, PP2e Petzval·matte box·barrel, PP2f Visualize DOF. 카메라 쪽 값(CineCamera filmback·초점 추적)은 컴포넌트 카탈로그와의 계약으로 PP2 상세에서 정한다.

### 51.6 PP3 — motion blur(범위)

- UE `R/PostProcess/PostProcessMotionBlur.cpp`·`S/PostProcessMotionBlur.usf`·`S/MotionBlur/*`(velocity flatten·tile max·neighbor max·filter·scatter), 가시화 `R/PostProcess/VisualizeMotionVectors.cpp`·Visualize Motion Blur.
- 설정: `motionBlurAmount` 0.5·`motionBlurMax` 5·`motionBlurTargetFps` 30·`motionBlurPerObjectSize` 0(UE 기본값 — 기본이 켜진 효과라 기준 영상이 바뀐다, 51.3절). UE `r.DefaultFeature.MotionBlur`·`r.MotionBlurQuality`·`r.MotionBlur.Scale` 등 CVar.
- 자리는 TAA 뒤·AfterMotionBlur 합성 앞(PC4 — 28.4.2절 합성 자리와 맞춘다). velocity는 렌더러 공통 규약(11.2절)이다. per-object 제외·배율(UE primitive `bAlwaysHasVelocity` 등)은 PP3 상세에서 정한다.

### 51.7 PP4 — 렌즈·필름(범위)

- lens flare: UE `R/PostProcess/PostProcessLensFlares.cpp`(`LensFlareIntensity`·`Tint`·`Tints[8]`·`BokehSize`·`BokehShape`·`Threshold`), bloom 뒤 자리. 입력은 bloom이 쓴 사슬이다(bloom setup이 있으면 bloom 전용 사슬 — UE `PostProcessing.cpp:1532, 1561`).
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
| 528 | 2026-12-21 | PP1b3 구현 기록(mask는 장치 mip·slice로 import·mask ref마다 Warning 한 번·크기 칸 없음, 시험 프레임 10–13), PP1b1 리뷰 반영(`PostSceneChainSizes` — UE 단마다 `GetDownscaledRect`, 알파·사슬 조건 UE 차이 기록, 빈 노출 정리, 29장·51장 threshold 문장 모순), PP1a ring 정체 Warning(`ExposureReadbackStallFrames`). |
| 527 | 2026-12-21 | PP1a 리뷰 반영: 노출 readback 회수를 ApplyFrame 앞(`CollectSceneExposureReadbacks`)으로 옮겨 UE와 같은 2프레임 지연, 판 상태 오류 Error, readback 끈 view의 ring 놓음, 실패 알림 분리, 장면 EX가 지연을 가려내게(프레임 간격·bias 변화). |
| 526 | 2026-12-21 | UE "Auto Exposure" 문서 대조: PP1f에 휘도 범위 확장 끔·지수 전환 거리 CVar·편집기 viewport 노출 덮어쓰기 UI·`r.Mobile.EyeAdaptation` 자리, PP1e에 Visualize HDR 내용과 histogram 디버그 가시화. 빠진 항목 없음. |
| 525 | 2026-12-21 | PP1b3 구현 규칙: `autoExposureMeterMask`·`autoExposureBiasCurve` 설정(World 칸은 PP6), mask 찾기·가중 UV(histogram quad·Basic texel), 보정 커브 LUT 매 프레임 업로드·CS 보간, 노출 상수 96 byte, 수동 노출은 커브 무시. |
| 524 | 2026-12-21 | PP1b2 구현 규칙: log 휘도 알파를 사슬 단 1 축소에 합침(`BloomDownsampleConstants` 80 byte), `BasicEyeAdaptationCompute`·`EyeAdaptationCommon.rsh`, Basic `LuminanceMin` 0.0001, Basic 평균 지역 노출은 PP1c, 알 수 없는 노출 방식 거부, World Basic 대응. |
| 523 | 2026-12-21 | PP1b 나눔(PP1b1·b2·b3)과 PP1b1 구현 규칙(축소 CS 갈래 셋·알파·RGBA16Float·PostHalfResolutionSize·threshold 순서). 11.2절 표에 PC5a, 29.3·29.7절에 바뀐 입력을 적었다. |
| 522 | 2026-12-21 | PP1a 구현: 평균 지역 노출 텍스처는 PP1c로(readback 자리 상수 1), 고정값은 `ViewDesc::preExposureOverride`(호스트가 CVar를 옮긴다), 수동 갈래도 tint·지역 노출을 곱하고 readback한다(UE `:1561–1592`), 공급자 `ExposureFeedbackSource`, self-test 장면 EX 기준. 호스트 둘(ScreenHost·EditorViewSettings)이 Automatic을 고른다. |
| 521 | 2026-12-21 | 리뷰 반영(PP1): preExposure 모드(Fixed 기본·Automatic — `ValidateViewDesc`·기존 시험 불변), 자동 preExposure는 view를 만들 때·readback 회수는 그 뒤(UE 순서)·readback은 자동 노출 값을 쓴 view만, 평균 지역 노출 별도 1 × 1(노출 텍스처 1 × 1 유지 — SSR·업스케일러 계약), grid `RGBA32Float`·blurred `RGBA16Float`(GLES image 형식), 보정 커브 LUT = 2^커브 `R16Float` 곱(없으면 1), Basic 첫 축소 pass log 알파·가중·평균 지역 노출 식, threshold 역 범위 규칙, 사슬 5단(1/32), histogram half-res(UE), sharpen HDR 가장자리 × 지역 노출, PP1f(노출 나머지 UE 항목), `PostCurve` present·기본값, 나쁜 readback 값 규칙, lens flare 사슬, 인용. 29.3절 readback 문장 고침. |
| 520 | 2026-12-21 | 장 신설: 범위·계획 26.1절 행 대응·PP1–PP6 나눔·공통 기반(`PostCurve`·텍스처 설정·자리), PP1 상세(PP1a readback·자동 preExposure — RS-T14 흡수, PP1b 장면 축소 사슬·Basic·mask·보정 커브 LUT, PP1c bilateral, PP1d fusion, PP1e 가시화). |
