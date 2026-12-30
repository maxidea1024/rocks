#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/DebugPrint.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/PostBloom.h>
#include <Renderer/LightGrid.h>
#include <Renderer/LightShaft.h>
#include <Renderer/LocalFogVolume.h>
#include <Renderer/PostChainSettings.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/SkyLightTimeSlice.h>
#include <Renderer/SparseVolumeTextureStreamingSettings.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/TerrainRenderSettings.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricFogGrid.h>
#include <Renderer/VoxelConeTracing.h>

// 렌더러 설정이다(Docs/Design/Renderer 22.7절 결정 RA4·22.9.2절). Renderer 모듈의
// RegisterSettings가 호스트 설정 읽기 전에 등록한다.
//
// - render.gpu_scene.max_instances(Boot, 기본 2,097,152): 장면마다 GPU Scene 행 수 상한이다.
//   버퍼는 128K 행(24 MB)으로 시작해 필요한 만큼 커진다(55.4절). 장치 typed buffer 상한이 더 낮으면
//   그 값이다.
// - render.depth_prepass(Boot, 0·1, 기본 1): base pass 앞에 depth prepass를 그리는가다(23.5절 —
//   끄면 base pass가 깊이를 쓰고 velocity·HZB가 그 깊이를 쓴다).
// - render.msaa_count(Boot, 1·2·4, 기본 1): Forward+ 주 view의 MSAA 표본 수다(31.2절 결정 RS8-1 —
//   UE r.MSAACount, AA 방식과 따로). 장치가 낮출 수 있고(SelectMsaaSampleCount) Deferred·capture
//   view는 1표본이다.
// - render.path(Boot, 0·1, 기본 0): 호스트 장면 view의 렌더 경로다(28.6절 — 0 Forward+, 1 Deferred,
//   UE r.ForwardShading 자리. 렌더러는 view마다 경로를 받고 호스트가 이 값을 준다).
// - render.light_grid.pixel_size(Boot, 8–256, 기본 64)·render.light_grid.size_z(Boot, 2–256,
//   기본 32)·render.light_grid.max_lights_per_cell(Boot, 1–1024, 기본 32)·
//   render.light_culling_max_distance(Boot, cm, 기본 209,715.2): Forward+ light grid다(24.4절 —
//   UE r.Forward.LightGridPixelSize·LightGridSizeZ·MaxCulledLightsPerCell·
//   r.LightCulling.MaxDistanceOverrideKilometers).
// - render.screen_percentage(실행 중 변경, 0–400, 기본 0): 호스트 장면 view의 화면 비율
//   백분율이다(29.8절 RS6c — UE r.ScreenPercentage). 0은 자동(AutoResolutionFraction — 1280×720은
//   100%), 양수는 그 백분율이고 1보다 작은 양수는 ScaleViewRect가 거부한다(호스트가 Log Warning
//   뒤 100%로 그린다).
// - render.temporal_aa.upsampling(실행 중 변경, 0·1, 기본 1): 호스트 장면 view의 TAA 방식이다
//   (29.9절 RS6d2 — UE r.TemporalAA.Upsampling). 1은 MainUpsampling(출력 크기), 0은 Main(render
//   크기) 뒤 spatial upscale이다. 호스트가 PostSettings::temporalUpsampling에 준다.
// - render.temporal_upscaler(실행 중 변경, 0–4, 기본 0): 호스트 장면 view의 TemporalAA 자리
//   업스케일러다(50.5절 UP1 — 0 내장, 1 FSR, 2 DLSS, 3 XeSS, 4 MetalFX, UE plugin
//   r.FidelityFX.FSR3.Enabled·r.NGX.DLSS.Enable 대응). 쓸 수 없으면 내장 TAA와 Warning 한 번이다.
//   호스트가 PostSettings::temporalUpscaler에 준다.
// - render.upscaler_quality(실행 중 변경, 0–5, 기본 0): 외부 업스케일러 품질 모드다(0 Custom —
//   render.screen_percentage, 1 NativeAA, 2 Quality, 3 Balanced, 4 Performance, 5
//   UltraPerformance). 호스트가 PostSettings::upscalerQuality에 주고 Custom이 아니면 그 비율로
//   render 크기를 정한다.
// - render.fsr.sharpness(실행 중 변경, 0–1, 기본 0): FSR RCAS 세기다(50.6절 UP2d — UE
//   r.FidelityFX.FSR3.Sharpness). 0이면 RCAS를 끄고 사슬 tone map sharpen만 둔다. 호스트가
//   PostSettings::upscalerSharpness에 준다.
// - render.dlss.model(실행 중 변경, 0–3, 기본 0): DLSS의 모델이다(50.8a절 — 0 SDK가 정함, 1 K, 2 L,
//   3 M). 호스트가 PostSettings::dlssModel에 준다.
// - render.post_processing.propagate_alpha(실행 중 변경, 0·1, 기본 0): 장면 색 알파(배경 보임)를
//   TAA·tone map·FXAA·upscale을 거쳐 출력 알파로 넘긴다(46.4절 HO1 — UE
//   r.PostProcessing.PropagateAlpha). 0이면 출력 알파는 1이다. 호스트가
//   PostSettings::propagateAlpha에 준다.
// - render.post_processing.quantization_dither_bits(실행 중 변경, 0–16, 기본 0): 표시 색의 양자화
//   dither가 가정하는 채널 비트 수다(UE r.BackbufferQuantizationDitheringOverride). 0이면 표시
//   형식을 따른다. 16이면 8 bit 화면에서는 dither가 거의 없다. 화면을 견주는 시험이 쓴다. 호스트가
//   PostSettings::quantizationDitherBits에 준다.
// - render.deferred.support_primitive_alpha_holdout(Boot, 0·1, 기본 0): holdout 인스턴스가 알파를
//   전파하는 view에서 장면을 뚫는다(46.5절 HO2 — UE r.Deferred.SupportPrimitiveAlphaHoldout).
//   호스트가 RendererDesc::supportPrimitiveAlphaHoldout에 준다.
// - render.subsurface.transmittance_distance(실행 중 변경, m, 0.05–1, 기본 0.15): Subsurface 모델의
//   subsurface 색을 이 거리의 투과율로 본다(32.3절 RS9a1 — UE
//   r.SSS.SubSurfaceColorAsTansmittanceAtDistance). 호스트가
//   ViewDesc::subsurfaceTransmittanceDistance에 준다(View 상수 subsurfaceTransmittanceDistance).
// - render.subsurface.profile.sampling_channel(실행 중 변경, 0·1, 기본 1): subsurface profile
//   atlas의 표면 albedo·DMFP a 채널 기준이다(32.6.5절 — UE r.SSProfilesSamplingChannelSelection).
//   0은 DMFP가 가장 큰 채널, 1은 MFP가 가장 큰 채널이다. 호스트가 게임 lane에서 읽어 렌더 lane에
//   넘기고 RendererLaneScenes::SetSubsurfaceSamplingChannel에 준다(바뀌면 atlas 전체를 다시
//   만든다).
// - render.eye_adaptation.pre_exposure_override(실행 중 변경, 0 이상, 기본 0): Automatic 노출 전
//   배율 view의 고정값이다(51.4.1절 PP1a — UE r.EyeAdaptation.PreExposureOverride, 0이면 직전
//   노출로 정한다). 호스트가 ViewDesc::preExposureOverride에 준다.
// - render.bloom.apply_local_exposure(실행 중 변경, 0·1, 기본 1): bilateral 지역 노출을 bloom
//   setup에도 곱한다(51.4.3절 PP1c2 — UE r.Bloom.ApplyLocalExposure). 렌더러가 post 사슬 입력에
//   준다.
// - render.local_exposure.fusion_target_luminance(실행 중 변경, 유한 float, 기본 0.5)·
//   render.local_exposure.fusion_levels(실행 중 변경, int, 기본 16 — 쓸 때 UE처럼 uint32로 보고
//   [1, 단 상한]으로 자른다, 음수는 단 상한): exposure fusion 지역 노출의 목표 휘도와 피라미드 단
//   수다(51.4.4절 PP1d — UE r.LocalExposure.ExposureFusion.TargetLuminance·NumLevels). 렌더러가
//   post 사슬 입력에 준다.
// - render.local_exposure.visualization_mode(실행 중 변경, int, 기본 0 — 쓸 때 UE처럼 [0, 9]로
//   자른다): 지역 노출 가시화 view의 방식이다(51.4.5절 PP1e2 — UE
//   r.LocalExposure.VisualizationMode: 0 Overview, 1 지역 노출, 2 threshold, 3 밑 휘도, 4 detail
//   휘도, 5 grid 유효, 6–9 Fusion 노출 셋·가중). 렌더러가 post 사슬 입력에 준다.
// - render.eye_adaptation.method_override(실행 중 변경, int, 기본 −1, [−2, 3])·
//   render.eye_adaptation_quality(실행 중 변경, int, 기본 2, [0, 3])·
//   render.eye_adaptation.lens_attenuation(실행 중 변경, float, 기본 0.78, 0 이상)·
//   render.eye_adaptation.black_histogram_bucket_influence(실행 중 변경, float, 기본 0, 0 이상)·
//   render.eye_adaptation.exponential_transition_distance(실행 중 변경, float, 기본 1.5, 0.001
//   이상)·render.auto_exposure.extend_default_luminance_range(실행 중 변경, 0·1, 기본 1 — 끄면
//   밝기·histogram 설정을 휘도·log2 휘도로 읽으므로 호스트가 그 단위의 PostSettings를 준다; UE는
//   이 프로젝트 설정이 FPostProcessSettings 기본값 자체를 바꾸고 실행 중에 바뀌지 않는다):
//   노출 방식 결정과 view 노출 선택이다(51.4.6절 PP1f1 — UE r.EyeAdaptation.MethodOverride·
//   r.EyeAdaptationQuality·LensAttenuation·BlackHistogramBucketInfluence·
//   ExponentialTransitionDistance·r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange).
// - render.post_processing.quarter_resolution_downsample(실행 중 변경, int, 기본 0, [0, 2])·
//   render.post_processing.downsample_quality(실행 중 변경, 0·1, 기본 0)·
//   render.post_processing.downsample_chain_quality(실행 중 변경, 0·1, 기본 1): 노출·지역 노출·
//   bloom 입력의 처리 해상도(0 1/2, 1 1/4, 2 1/8)와 half·quarter·eighth 축소, 사슬 단의 품질(0
//   bilinear 하나, 1 넷 평균)이다(51.4.6절 PP1f3 — UE r.PostProcessing.QuarterResolutionDownsample·
//   DownsampleQuality·DownsampleChainQuality). 렌더러가 post 사슬 입력에 준다.
// - render.auto_exposure.luminance_method(실행 중 변경, int, 기본 0, [0, 2])·
//   render.eye_adaptation.exposure_compensation_curve_lut(실행 중 변경, 0·1, 기본 1)·
//   .num_samples(실행 중 변경, int, 기본 64, [1, 4096])·.min_x(실행 중 변경, float, 기본 −10)·
//   .max_x(실행 중 변경, float, 기본 20): 노출 휘도 가중 방식과 보정 커브 LUT다(51.4.6절 PP1f2 —
//   UE r.AutoExposure.LuminanceMethod·r.EyeAdaptation.ExposureCompensationCurveLUT·NumSamples·
//   MinX·MaxX). 위 열한 값은 호스트가 FillViewExposureSettings로 ViewDesc::exposureSettings에
//   준다(렌더러는 view 만들기에서 CVar를 읽지 않는다).
// - render.auto_exposure.ignore_materials(실행 중 변경, 0·1, 기본 0)과 그 아래
//   .reconstruct_from_scene_color(0·1, 기본 1)·.evaluation_position_bias(cm, 기본 10)·
//   .luminance_scale(기본 0.18)·.min_base_color_luminance(기본 0.01)·
//   .use_precalculated_illuminance(0·1, 기본 1)·.downscale_factor(기본 2, [1, 16])·.debug(0·1, 기본
//   0): illuminance 노출이다(51.4.6절 PP1f4 — UE r.AutoExposure.IgnoreMaterials와 그 아래 일곱).
//   같은 FillViewExposureSettings가 준다.
// - render.depth_of_field.*(실행 중 변경): 피사계 심도의 품질·방식 스물다섯이다(51.5.2절 PP2 — UE
//   r.DepthOfFieldQuality·r.DepthOfField.DepthBlur.*·r.DOF.*, 이름·기본·범위는
//   Private/PostDepthOfFieldCVars.cpp). 호스트가 FillViewDepthOfFieldSettings로
//   ViewDesc::depthOfFieldSettings에 준다.
// - render.motion_blur.*(실행 중 변경): motion blur의 품질·방식·덮어쓰기·가시화 열하나다(51.6.2절
//   PP3 — UE r.MotionBlurQuality·r.MotionBlur.*, 이름·기본·범위는 Private/PostMotionBlurCVars.cpp).
//   호스트가 FillViewMotionBlurSettings로 ViewDesc::motionBlurSettings에 준다.
// - render.custom_depth·.order·.temporal_aa_jitter(실행 중 변경): custom depth의 끔·깊이·스텐실,
//   base pass 앞뒤, TAA jitter다(51.9.5절 PP6b — UE r.CustomDepth*, 이름·기본·범위는
//   Private/CustomDepthCVars.cpp). 호스트가 FillViewCustomDepthSettings로
//   ViewDesc::customDepthSettings에 준다.
// - render.reflection_capture.lightmap_*(실행 중 변경): 반사 capture를 구운 조명과 섞는 다섯
//   값이다(30.6.8절 RS7e3 — UE r.ReflectionEnvironmentLightmapMixing 등, 이름·기본·범위는
//   Private/ReflectionMixingCVars.cpp). 호스트가 FillViewReflectionMixingSettings로
//   ViewDesc::reflectionMixingSettings에 준다.
// - render.post_materials·.stencil_test·.blend_modes(실행 중 변경): 후처리 머티리얼을 그리는가,
//   스텐실 시험과 blend mode를 쓰는가다(51.9.6절 PP6c — UE r.PostProcessing.DisableMaterials 등,
//   Private/PostMaterialCVars.cpp). 호스트가 FillViewPostMaterialSettings로
//   ViewDesc::postMaterialSettings에 준다.
// - render.scene_color_fringe.*·film_grain.*·lens_flare.*·lens_distortion.*(실행 중 변경): 렌즈·
//   필름 효과의 품질과 Panini 왜곡 열이다(51.7.2절 PP4 — UE r.SceneColorFringe*·r.FilmGrain*·
//   r.LensFlareQuality·r.LensDistortion.*, 이름·기본·범위는 Private/PostLensCVars.cpp). 호스트가
//   FillViewLensSettings로 ViewDesc::lensSettings에 준다.
// - render.anti_aliasing.method·upscale.*·smaa.*(실행 중 변경): anti-aliasing 방식, spatial upscale
//   필터와 선명화, SMAA 품질·가장자리·가시화다(53.8절 FU8 — UE r.AntiAliasingMethod·r.Upscale.*·
//   r.SMAA.*, 이름·기본·범위는 Private/PostAntiAliasingCVars.cpp). 호스트가
//   FillPostAntiAliasingSettings로 ViewDesc::post에 준다.
// - render.tsr.*(실행 중 변경): temporal super resolution의 이력·버림·깜박임 설정이다(54.1절 TS1 —
//   UE r.TSR.*, 이름·기본·범위는 Private/PostSuperResolutionCVars.cpp).
//   FillPostAntiAliasingSettings가 함께 담는다.
// - render.bloom.screen_percentage(실행 중 변경, 10–100, 기본 100)·cache_kernel(0·1, 기본 1):
//   convolution bloom의 해상도와 커널 캐시다(51.8.11절 PP5c — UE r.Bloom.ScreenPercentage·
//   CacheKernel). 호스트가 FillViewBloomSettings로 ViewDesc::bloomSettings에 준다.
// - render.color.*·lut.*·hdr.aces.*(실행 중 변경): 색 보정 켬, 표시 색 이차식, 톤 매핑 LUT, ACES
//   설정 열둘이다(51.8.2절 PP5a — UE r.Color.*·r.LUT.*·r.HDR.Aces.*, 이름·기본·범위는
//   Private/PostColorCVars.cpp). 호스트가 FillViewColorSettings로 ViewDesc::colorSettings에 준다.
// - render.display.*·render.hdr.*(실행 중 변경): 화면 값의 종류·색역·감마와 HDR 화면의 휘도
//   열이다(51.8.15절 PP5d1 — UE r.HDR.*·r.TonemapperGamma, 이름·기본·범위는
//   Private/DisplayOutputCVars.cpp). 호스트가 FillViewDisplayOutput으로 ViewDesc::displayOutput에
//   준다.
// - render.frame_generation(실행 중 변경, 0–1, 기본 0)·render.frame_generation.visualize(실행 중
//   변경, 0–2, 기본 0): 창의 프레임 생성이다(57.7절 FG4 — 0 끔, 1 FSR. 가시화는 0 장면, 1 움직임,
//   2 가림). 호스트가 FillFrameGenerationSettings로 프레임 packet에 담는다.
// - render.eye_adaptation.visualize_debug_type(실행 중 변경, int, 기본 0 — 0·1·2 밖은 검정)·
//   render.eye_adaptation.visualize_luminance_scale(실행 중 변경, float, 기본 1): HDR 가시화 view의
//   방식(0 LDR, 1 histogram 백분위, 2 휘도 × 배율)이다(51.4.5절 PP1e3 — UE r.EyeAdaptation.
//   VisualizeDebugType·VisualizeLuminanceScale). 렌더러가 post 사슬 입력에 준다.
// - render.subsurface.enable(실행 중 변경, 0·1, 기본 1)·render.subsurface.scale(실행 중 변경, 0–1,
//   기본 1): SubsurfaceProfile 화면 공간 산란이다(32.6.13절 RS9b2b — UE r.SubsurfaceScattering·
//   r.SSS.Scale). 호스트가 ViewDesc::subsurfaceEnable·subsurfaceScale에 준다. Deferred view만
//   산란한다.
// - render.subsurface.half_res(실행 중 변경, 0·1, 기본 1)·render.subsurface.subpixel_threshold(실행
//   중 변경, 0 이상, 기본 1): 산란 해상도와 passthrough 문턱이다(32.8.3절 RS9b3a — UE
//   r.SSS.HalfRes· r.SSS.Subpixel.Threshold). 호스트가
//   ViewDesc::subsurfaceHalfRes·subsurfaceSubpixelThreshold에 준다.
// - render.subsurface.sample_set(실행 중 변경, 0–2, 기본 2)·render.subsurface.filter(실행 중 변경,
//   0·1, 기본 1): 분리형 산란 커널 표본 수와 입력 필터다(32.8.4절 RS9b3b — UE r.SSS.SampleSet·
//   r.SSS.Filter). 호스트가 ViewDesc::subsurfaceSampleSet·subsurfaceBilinearFilter에 준다.
// - render.subsurface.half_res.force_separable(0·1, 기본 1)·render.subsurface.burley.quality(0·1,
//   기본 1)·burley.num_samples_override(0–64, 기본 0)·burley.min_generate_mips_tile_count(0 이상,
//   기본 4000)·burley.profile_id_cache(0·1, 기본 1)·burley.bilateral_filter(0·1, 기본 1), 모두 실행
//   중 변경: Burley AFIS 산란이다(32.9.2절 RS9b4 — UE r.SSS.HalfRes.ForceSeparable·r.SSS.Burley.*).
//   호스트가 ViewDesc::subsurfaceHalfResForceSeparable·subsurfaceBurley*에 준다.
// - render.translucency.standard_separated(실행 중 변경, 0·1, 기본 0): 굴절이 있는 1표본 view의
//   분리 반투명이다(28.4.1절 RS5c2 — UE r.Translucency.StandardSeparated, UE 기본과 같다). 호스트가
//   ViewDesc::translucencyStandardSeparated에 준다.
// - render.translucency.separate(실행 중 변경, 0·1, 기본 1): AfterDOF·AfterMotionBlur 반투명을 분리
//   버퍼에 그려 굴절 뒤·TAA 뒤에 합성한다(28.4.2절 RS5c3 — UE r.SeparateTranslucency). 0이면 모든
//   반투명을 한 묶음으로 장면색에 그린다. 호스트가 ViewDesc::translucencySeparate에 준다.
// - render.translucency.auto_before_depth_of_field(실행 중 변경, 기본 0.5): DOF view에서 초점
//   거리 ÷ (1 − 값)보다 먼 AfterDOF 반투명을 DOF 앞에 그려 배경과 함께 흐린다. 음수는 끔(51.5.9절
//   PP2d — UE r.Translucency.AutoBeforeDOF). 호스트가
//   ViewDesc::translucencyAutoBeforeDepthOfField에 준다.
// - render.max_anisotropy(실행 중 변경, 1–16, 기본 4): 샘플러 maxAnisotropy 0(쿠킹 텍스처의
//   "전역 값"·머티리얼 공유 샘플러)이 쓰는 장치 기본 이방성이다(33장 — UE r.MaxAnisotropy).
//   호스트가 게임 lane에서 읽어 RendererLaneScenes::SetMaxAnisotropy에 주고(렌더 lane은 설정을
//   읽지 않는다), RendererGpu::AddScenePasses가 장면 pass 앞에서
//   Device::SetDefaultMaxAnisotropy로 장치에 준다(바뀐 값은 그 뒤 기록부터 — 장치가 텍스처
//   샘플러를 다시 푼다). 다른 lane이 기록 중이라 장치가 Busy면 다음 프레임에 다시 준다.
// - quality.texture(품질 묶음, 등급 0–4, 기본 3): 텍스처 품질 등급이다(UE TextureQuality —
//   BaseScalability.ini). 등급 0–4가 render.max_anisotropy를 1·2·4·8·8로 펼친다. 그래서 묶음을
//   적용한 시작 값은 8이다(UE 기본 scalability Epic과 같다). 텍스처 스트리밍의 풀
//   (render.texture_streaming.pool_size_mb — 400·600·800·1000·3000)과 풀을 장치에 남은 메모리로
//   줄일지(…limit_to_vram — 등급 0–2만 켬), 배율(…boost — 등급 0만 0.3), 프레임당 올림 수
//   (…max_uploads_per_frame — 등급 0만 1)도 정한다.
// - render.texture_streaming.*(실행 중 변경): 텍스처 스트리밍의 켬·끔, 풀, 전송 상한, 배율이다
//   (Docs/Design/TextureStreaming 5.7.5절). 호스트가 프레임마다
//   TextureStreamingSettingsFromCVars로 읽어 텍스처 캐시(TextureStreamer::ApplySettings)에
//   준다. 콘솔 명령 retry_failed는 읽지 못한 텍스처를 다시 읽게 한다.
// - render.texture_group.*: 텍스처 그룹의 등급별 최대 크기 가운데 쓸 것을 고른다(같은 문서
//   5.10.2절). quality_level만 실행 중에 바꾼다. memory_tier는 기기 프로필이 정한다.
// - quality.anti_aliasing(품질 묶음, 등급 0–4, 기본 3): super resolution의 이력 크기·형식·갱신
//   품질·깜박임 판정·재투영 field·이력 되살리기를 정한다(54.10절 TS5e — UE AntiAliasingQuality).
//
// 사용 예:
//   const uint32 capacity = render::GpuSceneCapacityFor(device.Caps().limits.texelBufferElements);
namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::render {

struct FrameGenerationSettings;
struct PostChainInputs;
struct TextureStreamingSettings;

// GPU Scene 상한 설정의 범위 끝이다(장치 상한 2^27 원소 ÷ 12 — D3D typed buffer).
inline constexpr uint32 MaxGpuSceneInstancesSetting = (1u << 27) / 12;

ROCKS_RENDERER_API Result<void> RegisterRendererSettings(config::ConfigContext& context) noexcept;

// 텍스처 품질 묶음(quality.texture)의 등급 수와 기본 등급이다(33.2절 — UE TextureQuality
// Low·Medium·High·Epic·Cine).
inline constexpr int32 TextureQualityLevels = 5;
inline constexpr int32 DefaultTextureQualityLevel = 3;

// anti-aliasing 품질 묶음(quality.anti_aliasing)의 등급 수와 기본 등급이다(54.10절 — UE
// AntiAliasingQuality Low·Medium·High·Epic·Cine).
inline constexpr int32 AntiAliasingQualityLevels = 5;
inline constexpr int32 DefaultAntiAliasingQualityLevel = 3;

// 설정 render.max_anisotropy 값이다(1–16, 등록 전이면 기본값 4). 게임 lane에서 읽어
// RendererLaneScenes::SetMaxAnisotropy에 준다(CVar snapshot이 있는 스레드).
ROCKS_RENDERER_API uint32 MaxAnisotropySetting() noexcept;

// 설정 render.texture_streaming.*와 render.texture_group.* 값이다(TextureStreaming 5.7.5·5.10.2절,
// 등록 전이면 기본값). 게임 lane에서 읽어 TextureStreamer::ApplySettings에 준다.
ROCKS_RENDERER_API TextureStreamingSettings TextureStreamingSettingsFromCVars() noexcept;

// 설정 render.sparse_volume_texture 값이다(0·1, 기본 1 — Renderer 48.8절 4, UE
// r.SparseVolumeTexture). 게임 lane에서 읽어 RendererLaneScenes::SetSparseVolumeTexturesEnabled에
// 준다.
ROCKS_RENDERER_API bool SparseVolumeTextureSetting() noexcept;

// 설정 render.sparse_volume_texture.streaming.* 값이다(Renderer 48.9절 9 — UE
// r.SparseVolumeTexture.Streaming.*). 게임 lane에서 읽어
// RendererLaneScenes::SetSparseVolumeTextureStreamingSettings에 준다.
ROCKS_RENDERER_API SparseVolumeTextureStreamingSettings
SparseVolumeTextureStreamingSetting() noexcept;

// 머티리얼 공유 샘플러(SharedWrapSampler·SharedClampSampler) desc다(33.2절). 필터는 World 텍스처
// 그룹 값 AnisotropicPoint(다섯 target profile 공통 — UE 기본 World 그룹), maxAnisotropy 0(장치
// 기본 — render.max_anisotropy), 세 축 주소는 address다. view mip bias는 머티리얼 셰이더가 이미
// 넣어 샘플러에 두지 않는다. UI 머티리얼은 이것을 쓰지 않는다(2D — 명시 이방성 1).
//
// 사용 예:
//   const graphics::SamplerDesc wrap = MaterialSharedSamplerDesc(graphics::AddressMode::Wrap);
ROCKS_RENDERER_API graphics::SamplerDesc
MaterialSharedSamplerDesc(graphics::AddressMode address) noexcept;

// 설정 render.gpu_scene.max_instances 값이다(등록 전이면 기본값).
ROCKS_RENDERER_API uint32 GpuSceneMaxInstancesSetting() noexcept;

// 설정 render.depth_prepass 값이다(등록 전이면 기본값 — 켬). RendererGpuDesc::depthPrepass에 준다.
ROCKS_RENDERER_API bool DepthPrepassSetting() noexcept;

// 설정 render.dbuffer 값이다(등록 전이면 기본값 — 켬, UE r.DBuffer).
// RendererGpuDesc::dbufferDecals에 준다.
ROCKS_RENDERER_API bool DBufferDecalsSetting() noexcept;

// 설정 render.layered.storage 값이다(등록 전이면 기본값 — 켬, UE r.Substrate.GBufferFormat).
// RendererGpuDesc::layeredSurfaceStorage에 준다.
ROCKS_RENDERER_API bool LayeredSurfaceStorageSetting() noexcept;

// 설정 render.toon.profile_resolution 값이다(등록 전이면 기본값 64).
// RendererGpuDesc::toonProfileResolution에 준다.
ROCKS_RENDERER_API uint32 ToonProfileResolutionSetting() noexcept;

// 설정 render.material.specular_profile_resolution 값이다(등록 전이면 기본값 64).
// RendererGpuDesc::specularProfileResolution에 준다.
ROCKS_RENDERER_API uint32 SpecularProfileResolutionSetting() noexcept;

// 설정 render.toon.unified_diffuse 값이다(등록 전이면 기본값 — 끔).
// RendererGpuDesc::toonUnifiedDiffuse에 준다.
ROCKS_RENDERER_API bool ToonUnifiedDiffuseSetting() noexcept;

// 설정 render.toon.reflection_quantization 값이다(등록 전이면 기본값 — 끔).
// RendererGpuDesc::toonReflectionQuantization에 준다.
ROCKS_RENDERER_API bool ToonReflectionQuantizationSetting() noexcept;

// 설정 render.deferred.support_primitive_alpha_holdout 값이다(등록 전이면 기본값 — 끔, 46.5절
// HO2). 호스트가 RendererDesc::supportPrimitiveAlphaHoldout에 준다.
ROCKS_RENDERER_API bool SupportPrimitiveAlphaHoldoutSetting() noexcept;

// 설정 render.msaa_count 값이다(등록 전이면 기본값 1 — 1·2·4). RendererGpuDesc::msaaSampleCount에
// 준다.
ROCKS_RENDERER_API uint32 MsaaCountSetting() noexcept;

// 설정 render.path 값이다(등록 전이면 기본값 — Forward+). 호스트가 ViewDesc::renderPath에 준다.
ROCKS_RENDERER_API RenderPath RenderPathSetting() noexcept;

// 설정 render.screen_percentage 값이다(등록 전이면 기본값 0 — 자동).
ROCKS_RENDERER_API float ScreenPercentageSetting() noexcept;

// 설정 render.temporal_aa.upsampling 값이다(등록 전이면 기본값 — MainUpsampling).
ROCKS_RENDERER_API bool TemporalUpsamplingSetting() noexcept;

// 설정 render.temporal_upscaler·render.upscaler_quality 값이다(등록 전이면 기본값 — Builtin·
// Custom).
ROCKS_RENDERER_API TemporalUpscalerMethod TemporalUpscalerSetting() noexcept;
ROCKS_RENDERER_API UpscalerQualityMode UpscalerQualitySetting() noexcept;

// 설정 render.fsr.sharpness 값이다(0–1, 등록 전이면 기본값 0 — 끔).
ROCKS_RENDERER_API float FsrSharpnessSetting() noexcept;

// 설정 render.dlss.model 값이다(등록 전이면 기본값 Auto).
ROCKS_RENDERER_API DlssModel DlssModelSetting() noexcept;

// 설정 render.post_processing.propagate_alpha 값이다(등록 전이면 기본값 — 끔, 46.4절 HO1). 호스트가
// PostSettings::propagateAlpha에 준다.
ROCKS_RENDERER_API bool PropagateAlphaSetting() noexcept;

// 설정 render.post_processing.quantization_dither_bits 값이다(등록 전이면 기본값 0). 호스트가
// PostSettings::quantizationDitherBits에 준다.
ROCKS_RENDERER_API int32 QuantizationDitherBitsSetting() noexcept;

// 설정 render.subsurface.transmittance_distance 값이다(m, 등록 전이면 기본값 0.15 — 범위는
// RenderData/ViewDesc.h). 호스트가 ViewDesc::subsurfaceTransmittanceDistance에 준다.
ROCKS_RENDERER_API float SubsurfaceTransmittanceDistanceSetting() noexcept;

// 설정 render.subsurface.enable 값이다(등록 전이면 기본값 — 켬). 호스트가
// ViewDesc::subsurfaceEnable에 준다.
ROCKS_RENDERER_API bool SubsurfaceEnableSetting() noexcept;

// 설정 render.subsurface.scale 값이다(0–1, 등록 전이면 기본값 1). 호스트가
// ViewDesc::subsurfaceScale에 준다.
ROCKS_RENDERER_API float SubsurfaceScaleSetting() noexcept;

// 설정 render.eye_adaptation.pre_exposure_override 값이다(0 이상, 등록 전이면 기본값 0 — 51.4.1절
// PP1a). 호스트가 ViewDesc::preExposureOverride에 준다(Automatic view만 읽는다).
ROCKS_RENDERER_API float PreExposureOverrideSetting() noexcept;

// 설정 render.bloom.apply_local_exposure 값이다(0·1, 등록 전이면 기본값 1 — 51.4.3절 PP1c2).
// PostChainSettingsFromCVars가 싣는다.
ROCKS_RENDERER_API bool ApplyLocalExposureToBloomSetting() noexcept;
// 처리 해상도와 축소 품질 둘(51.4.6절 PP1f3 — render.post_processing.*; 0은 Bilinear, 1은
// High)이다.
ROCKS_RENDERER_API PostProcessingResolution PostProcessingResolutionSetting() noexcept;
ROCKS_RENDERER_API BloomDownsampleMode PostDownsampleQualitySetting() noexcept;
ROCKS_RENDERER_API BloomDownsampleMode PostDownsampleChainQualitySetting() noexcept;

// 설정 render.local_exposure.fusion_target_luminance·fusion_levels 값이다(등록 전이면 기본값 0.5·16
// — 51.4.4절 PP1d). PostChainSettingsFromCVars가 싣는다.
ROCKS_RENDERER_API float ExposureFusionTargetLuminanceSetting() noexcept;
ROCKS_RENDERER_API int32 ExposureFusionLevelsSetting() noexcept;

// 후처리 사슬 설정(PostChainSettings 아홉 칸 — 이 둘레 접근자 값)이다(등록 전이면 기본값). 게임
// lane이 장면 프레임 설정(SceneFrameSettings::postChain·Sandbox ScreenPacket::postChain)에 싣는다.
// 렌더 lane에서 부르면 CVar 규칙대로 Fatal이다(41.6c절 개정 606).
ROCKS_RENDERER_API PostChainSettings PostChainSettingsFromCVars() noexcept;

// 사슬 입력의 설정 칸 아홉을 채운다. 렌더러가 view마다 Renderer::GetPostChainSettings()로 부른다
// (51.4.6절 PP1f3 리뷰 — 전달을 단위 시험이 본다). CVar를 읽지 않는다.
ROCKS_RENDERER_API void FillPostChainSettings(const PostChainSettings& settings,
                                              PostChainInputs& inputs) noexcept;

// 설정 render.local_exposure.visualization_mode 값이다(int 전체, 등록 전이면 기본값 0 — 51.4.5절
// PP1e2). PostChainSettingsFromCVars가 싣는다(사슬이 자른다).
ROCKS_RENDERER_API int32 LocalExposureVisualizationModeSetting() noexcept;

// 설정 render.eye_adaptation.visualize_debug_type(int 전체, 기본 0 — 0·1·2 밖은 검정)과
// visualize_luminance_scale(float, 기본 1) 값이다(51.4.5절 PP1e3 — UE r.EyeAdaptation.
// VisualizeDebugType·VisualizeLuminanceScale). PostChainSettingsFromCVars가 싣는다.
ROCKS_RENDERER_API int32 EyeAdaptationVisualizeDebugTypeSetting() noexcept;
ROCKS_RENDERER_API float EyeAdaptationVisualizeLuminanceScaleSetting() noexcept;

// view 노출 선택 설정 값이다(51.4.6절 PP1f1 — UE r.EyeAdaptation.MethodOverride·
// r.EyeAdaptationQuality·LensAttenuation·BlackHistogramBucketInfluence·
// ExponentialTransitionDistance·r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange).
// MakeRenderView가 RenderView::eyeAdaptation에 담는다.
ROCKS_RENDERER_API int32 EyeAdaptationMethodOverrideSetting() noexcept;
ROCKS_RENDERER_API int32 EyeAdaptationQualitySetting() noexcept;
ROCKS_RENDERER_API double EyeAdaptationLensAttenuationSetting() noexcept;
ROCKS_RENDERER_API double EyeAdaptationBlackHistogramBucketInfluenceSetting() noexcept;
ROCKS_RENDERER_API double EyeAdaptationExponentialTransitionDistanceSetting() noexcept;
ROCKS_RENDERER_API bool AutoExposureExtendLuminanceRangeSetting() noexcept;
// 휘도 가중 방식·커브 LUT 설정 값이다(51.4.6절 PP1f2 — UE r.AutoExposure.LuminanceMethod·
// r.EyeAdaptation.ExposureCompensationCurveLUT·NumSamples·MinX·MaxX).
ROCKS_RENDERER_API int32 AutoExposureLuminanceMethodSetting() noexcept;
ROCKS_RENDERER_API bool EyeAdaptationCurveLutSetting() noexcept;
ROCKS_RENDERER_API int32 EyeAdaptationCurveLutSamplesSetting() noexcept;
ROCKS_RENDERER_API double EyeAdaptationCurveLutMinXSetting() noexcept;
ROCKS_RENDERER_API double EyeAdaptationCurveLutMaxXSetting() noexcept;
// 위 열한 값을 view 노출 설정에 담는다(호스트가 ViewDesc::exposureSettings를 채운다 — 렌더러는
// view 만들기에서 CVar를 읽지 않는다, 51.4.6절 개정 549).
ROCKS_RENDERER_API void FillViewExposureSettings(ViewExposureSettings& out) noexcept;

// 설정 render.depth_of_field.* 값을 view DOF 설정에 담는다(51.5.2절 PP2 — 호스트가
// ViewDesc::depthOfFieldSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void FillViewDepthOfFieldSettings(ViewDepthOfFieldSettings& out) noexcept;

// 설정 render.motion_blur.* 값을 view motion blur 설정에 담는다(51.6.2절 PP3 — 호스트가
// ViewDesc::motionBlurSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void FillViewMotionBlurSettings(ViewMotionBlurSettings& out) noexcept;

// 설정 render.custom_depth* 값을 view custom depth 설정에 담는다(51.9.5절 PP6b — 호스트가
// ViewDesc::customDepthSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void FillViewCustomDepthSettings(ViewCustomDepthSettings& out) noexcept;

// 설정 render.reflection_capture.lightmap_* 값을 view 섞기 설정에 담는다(30.6.8절 RS7e3 — 호스트가
// ViewDesc::reflectionMixingSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void
FillViewReflectionMixingSettings(ViewReflectionMixingSettings& out) noexcept;

// 설정 render.post_materials* 값을 view 후처리 머티리얼 설정에 담는다(51.9.6절 PP6c — 호스트가
// ViewDesc::postMaterialSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void FillViewPostMaterialSettings(ViewPostMaterialSettings& out) noexcept;

// 설정 render.scene_color_fringe.*·film_grain.*·lens_flare.*·lens_distortion.* 값을 view 렌즈
// 설정에 담는다(51.7.2절 PP4 — 호스트가 ViewDesc::lensSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void FillViewLensSettings(ViewLensSettings& out) noexcept;

// 설정 render.anti_aliasing.method·upscale.*·smaa.*·tsr.* 값을 후처리 설정의 같은 뜻 필드에 담는다
// (53.8절 FU8 — 호스트가 ViewDesc::post를 채운다. 등록 전이면 기본값이다). 나머지 필드는 그대로다.
ROCKS_RENDERER_API void FillPostAntiAliasingSettings(PostSettings& out) noexcept;

// 설정 render.bloom.screen_percentage·cache_kernel 값을 view convolution bloom 설정에 담는다
// (51.8.11절 PP5c — 호스트가 ViewDesc::bloomSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void FillViewBloomSettings(ViewBloomSettings& out) noexcept;

// 설정 render.color.*·lut.*·hdr.aces.* 값을 view 톤 매핑 LUT 설정에 담는다(51.8.2절 PP5a — 호스트가
// ViewDesc::colorSettings를 채운다. 등록 전이면 기본값이다).
ROCKS_RENDERER_API void FillViewColorSettings(ViewColorSettings& out) noexcept;

// 설정 render.display.*·render.hdr.* 값을 view 표시 출력에 담는다(51.8.15절 PP5d1). display는 창이
// 놓인 화면이고, null이면 HDR 출력을 자동으로 고르지 않는다.
ROCKS_RENDERER_API void FillViewDisplayOutput(ViewDisplayOutput& out,
                                              const graphics::SwapChainDisplay* display) noexcept;
// 설정 render.frame_generation·frame_generation.visualize 값을 담는다(57.7절 FG4 — 등록 전이면
// 기본값이다). 게임 lane이 읽어 프레임 packet에 싣는다.
ROCKS_RENDERER_API void FillFrameGenerationSettings(FrameGenerationSettings& out) noexcept;

// 설정 render.hdr.enable 값이다. 호스트가 창의 스왑체인을 HDR로 바꿀지 정한다.
ROCKS_RENDERER_API bool HdrOutputSetting() noexcept;
// 설정 render.hdr.paper_white 값(nit)이다. 창 합성의 장면 흰색이다(51.8.17절).
ROCKS_RENDERER_API float HdrPaperWhiteSetting() noexcept;

// 설정 render.subsurface.half_res(0·1, 기본 1 — 32.8.3절 RS9b3a)·subpixel_threshold(0 이상, 기본
// 1) 값이다(등록 전이면 기본값). 호스트가 ViewDesc::subsurfaceHalfRes·subsurfaceSubpixelThreshold에
// 준다.
ROCKS_RENDERER_API bool SubsurfaceHalfResSetting() noexcept;
ROCKS_RENDERER_API float SubsurfaceSubpixelThresholdSetting() noexcept;

// 설정 render.subsurface.sample_set(0–2, 기본 2)·filter(0·1, 기본 1 — 32.8.4절 RS9b3b) 값이다(등록
// 전이면 기본값). 호스트가 ViewDesc::subsurfaceSampleSet·subsurfaceBilinearFilter에 준다.
ROCKS_RENDERER_API uint32 SubsurfaceSampleSetSetting() noexcept;
ROCKS_RENDERER_API bool SubsurfaceBilinearFilterSetting() noexcept;

// 설정 render.subsurface.half_res.force_separable·burley.quality·burley.num_samples_override·
// burley.min_generate_mips_tile_count·burley.profile_id_cache·burley.bilateral_filter
// 값이다(32.9.2절 RS9b4, 등록 전이면 기본값). 호스트가
// ViewDesc::subsurfaceHalfResForceSeparable·subsurfaceBurley*에 준다.
ROCKS_RENDERER_API bool SubsurfaceHalfResForceSeparableSetting() noexcept;
ROCKS_RENDERER_API uint32 SubsurfaceBurleyQualitySetting() noexcept;
ROCKS_RENDERER_API uint32 SubsurfaceBurleyNumSamplesOverrideSetting() noexcept;
ROCKS_RENDERER_API uint32 SubsurfaceBurleyMinMipsTileCountSetting() noexcept;
ROCKS_RENDERER_API bool SubsurfaceBurleyProfileIdCacheSetting() noexcept;
ROCKS_RENDERER_API bool SubsurfaceBurleyBilateralNormalSetting() noexcept;

// 설정 render.translucency.standard_separated(0·1, 기본 0 — 28.4.1절 RS5c2) 값이다(등록 전이면
// 기본값). 호스트가 ViewDesc::translucencyStandardSeparated에 준다.
ROCKS_RENDERER_API bool TranslucencyStandardSeparatedSetting() noexcept;

// 설정 render.translucency.separate(0·1, 기본 1 — 28.4.2절 RS5c3) 값이다(등록 전이면 기본값).
// 호스트가 ViewDesc::translucencySeparate에 준다.
ROCKS_RENDERER_API bool TranslucencySeparateSetting() noexcept;

// 설정 render.translucency.auto_before_depth_of_field(기본 0.5 — 51.5.9절 PP2d) 값이다(등록 전이면
// 기본값). 호스트가 ViewDesc::translucencyAutoBeforeDepthOfField에 준다.
ROCKS_RENDERER_API float TranslucencyAutoBeforeDepthOfFieldSetting() noexcept;

// 설정 render.subsurface.profile.sampling_channel 값이다(등록 전이면 기본값 — MFP 최대 채널).
// 호스트가 Renderer::SetSubsurfaceSamplingChannel에 준다.
ROCKS_RENDERER_API SubsurfaceSamplingChannel SubsurfaceSamplingChannelSetting() noexcept;

// light grid 설정 값이다(등록 전이면 기본값). RendererDesc::lightGrid에 준다.
ROCKS_RENDERER_API LightGridSettings LightGridSettingsFromCVars() noexcept;

// VoxelConeTracing 설정을 CVar render.voxel_gi.*에서 읽는다(36.2절 — 짝수·128/256 검사는
// ValidateVoxelConeTracingSettings가 한다).
ROCKS_RENDERER_API VoxelConeTracingSettings VoxelConeTracingSettingsFromCVars() noexcept;

// 볼륨 안개 설정(render.volumetric_fog.* — Renderer 40.5a절 VF1)이다.
ROCKS_RENDERER_API VolumetricFogSettings VolumetricFogSettingsFromCVars() noexcept;

// 지역 안개 볼륨 설정(render.local_fog_volume.* — Renderer 40.5e절 LFV1)이다.
ROCKS_RENDERER_API LocalFogVolumeSettings LocalFogVolumeSettingsFromCVars() noexcept;

// 광선 축 설정(render.light_shaft.* — Renderer 40.5g절 LS1)이다.
ROCKS_RENDERER_API LightShaftSettings LightShaftSettingsFromCVars() noexcept;

// 반투명 조명 볼륨 설정(render.translucency_lighting_volume.* — 52.5절 TLV1)이다. 렌더 lane에서
// 읽는다.
ROCKS_RENDERER_API TranslucencyLightingVolumeSettings
TranslucencyLightingVolumeSettingsFromCVars() noexcept;

// 셰이더 print 설정(render.debug_print.* — 52.12절 TLV7b1)이다.
ROCKS_RENDERER_API DebugPrintSettings DebugPrintSettingsFromCVars() noexcept;

// 설정 render.sky_atmosphere.sample_light_shadowmap(0·1, 기본 1 — Renderer 44.5d절 VC4b2) 값이다
// (등록 전이면 기본값). 호스트가 RendererDesc::shadows.atmosphereSampleLightShadowmap에 준다.
ROCKS_RENDERER_API bool SkyAtmosphereSampleLightShadowmapSetting() noexcept;

// 볼륨 구름 설정(render.volumetric_cloud.* — Renderer 44.5a절 VC1)이다.
ROCKS_RENDERER_API VolumetricCloudSettings VolumetricCloudSettingsFromCVars() noexcept;

// 이종 볼륨 설정(render.heterogeneous_volumes.* — Renderer 47.5a절 HV1)이다. enabled는
// render.heterogeneous_volumes ∧ .allowed다.
ROCKS_RENDERER_API HeterogeneousVolumeSettings HeterogeneousVolumeSettingsFromCVars() noexcept;

// whole-scene 그림자 캐시 설정(render.shadow.cache_whole_scene·whole_scene_cache_mb·csm_caching —
// Renderer 43.5c절 BW3a·43.5d절 BW3b)이다. RendererSystemSettings::shadows.cache에 준다.
ROCKS_RENDERER_API ShadowCacheSettings ShadowCacheSettingsFromCVars() noexcept;

// 실시간 sky light capture 시간 분할
// 설정(render.sky_light.real_time_capture.time_slice·faces_per_frame — Renderer 43.5e절 BW4)이다.
// RendererGpuDesc::skyLightTimeSlice에 준다.
ROCKS_RENDERER_API SkyLightTimeSliceSettings SkyLightTimeSliceSettingsFromCVars() noexcept;

// 지형 렌더 설정(terrain.forced_lod·allow_shadows·async_lod_computation·render_polyte — Renderer
// 45.2.9절 TNR1b3)이다(등록 전이면 기본값). 게임 lane이 장면 프레임
// 설정(SceneFrameSettings::terrain·Sandbox ScreenPacket::terrain)에 싣는다.
ROCKS_RENDERER_API TerrainRenderSettings TerrainRenderSettingsFromCVars() noexcept;

// 장면마다 GPU Scene 행 수의 상한이다: min(texelBufferElements ÷ 12, 설정). texelBufferElements가
// 12보다 작으면 0이다(GPU Scene을 만들 수 없는 장치 — 렌더러 생성자가 거부한다).
ROCKS_RENDERER_API uint32 GpuSceneCapacityFor(uint32 texelBufferElements) noexcept;

} // namespace rocks::render
