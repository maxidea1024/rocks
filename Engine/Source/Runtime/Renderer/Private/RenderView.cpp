#include <Renderer/RenderView.h>

#include <Renderer/IndirectLighting.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostColor.h>
#include <Renderer/PostConvolutionBloom.h>
#include <Renderer/PostLens.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/CustomDepth.h>
#include <Renderer/ReflectionMixing.h>
#include <Renderer/TemporalAA.h>
#include <Renderer/TemporalSuperResolutionMath.h>
#include <Renderer/ViewResolution.h>
#include <Shared/SubsurfaceProfileLayout.h>

namespace rocks::render {

namespace {

// View frameIndexMod8의 법이다(UE FrameIndexMod8).
constexpr uint64 FrameIndexModulus = 8;
// device Z 변환의 0 나눗셈 방지값(UE r.SceneDepthFudgeFactor 1e-13, M32 = 0 대체 1e-8)이다.
constexpr float SceneDepthFudgeFactor = 1.0e-13f;
constexpr float SceneDepthMinDepthAdd = 1.0e-8f;

// clip 열 j(행 벡터 규약 clip = p·M이라 clip 성분 j = p·열 j)다.
Vector4<double> ClipColumn(const Mat4d& matrix, int column) noexcept {
    return Vector4<double>(matrix.At(0, column), matrix.At(1, column), matrix.At(2, column),
                           matrix.At(3, column));
}

// a·p + d ≥ 0이 안쪽인 평면을 단위 normal 평면으로 만든다(Plane: Dot(n, p) = distance).
bool AppendPlane(const Vector4<double>& clip, Plane<double>* planes, uint32& count) noexcept {
    auto plane = Plane<double>::TryMake(Vec3d(clip.x, clip.y, clip.z), -clip.w);
    if (!plane) {
        return false;
    }

    planes[count++] = plane.Value();
    return true;
}

// 행 벡터 규약 view-projection에서 frustum 평면을 뽑는다(UE 주 view의 GetViewFrustumBounds(…,
// false) — SceneView.cpp:807: near 평면 없음, reversed-Z far는 z ≥ 0). 무한 원평면 원근은 far가
// 없고, maxViewDistance가 0보다 크면 forward 축의 그 거리에 먼 평면을 둔다(UE
// OverrideFarClippingPlaneDistance — SceneView.cpp:798). 평면이 퇴화하면(극단 입력) 실패다.
Result<ConvexVolume<double>> TryMakeFrustum(const Mat4d& translatedWorldToClip, bool withFar,
                                            const Vec3d& forward, double maxViewDistance) noexcept {
    const Vector4<double> x = ClipColumn(translatedWorldToClip, 0);
    const Vector4<double> y = ClipColumn(translatedWorldToClip, 1);
    const Vector4<double> z = ClipColumn(translatedWorldToClip, 2);
    const Vector4<double> w = ClipColumn(translatedWorldToClip, 3);
    Plane<double> planes[OrthographicFrustumPlanes];
    uint32 count = 0;
    const bool built =
        AppendPlane(w + x, planes, count) && AppendPlane(w - x, planes, count) &&
        AppendPlane(w + y, planes, count) && AppendPlane(w - y, planes, count) &&
        (!withFar || AppendPlane(z, planes, count)) &&
        (withFar || !(maxViewDistance > 0.0) ||
         AppendPlane(Vector4<double>(-forward.x, -forward.y, -forward.z, maxViewDistance), planes,
                     count));
    if (!built) {
        return Result<ConvexVolume<double>>::Failure(ErrorCode::InvalidArgument);
    }

    return ConvexVolume<double>::TryMake(Span<const Plane<double>>(planes, count));
}

shader::ShaderFloat4 TanAndInvTan(const RenderView& view) noexcept {
    return {static_cast<float>(view.tanHalfFov[0]), static_cast<float>(view.tanHalfFov[1]),
            static_cast<float>(view.invTanHalfFov[0]), static_cast<float>(view.invTanHalfFov[1])};
}

shader::ShaderFloat2 FieldOfView(const RenderView& view) noexcept {
    return {static_cast<float>(view.fieldOfViewX), static_cast<float>(view.fieldOfViewY)};
}

bool IsFiniteRotator(const Rotator<double>& rotator) noexcept {
    return math::IsFinite(rotator.pitch) && math::IsFinite(rotator.yaw) &&
           math::IsFinite(rotator.roll);
}

bool IsFiniteRadiaSettings(const PostRadiaSettings& radia) noexcept {
    return math::IsFinite(radia.sceneLightingQuality) && math::IsFinite(radia.sceneDetail) &&
           math::IsFinite(radia.sceneViewDistance) &&
           math::IsFinite(radia.sceneLightingUpdateSpeed) &&
           math::IsFinite(radia.finalGatherQuality) &&
           math::IsFinite(radia.finalGatherLightingUpdateSpeed) &&
           math::IsFinite(radia.maxTraceDistance) && math::IsFinite(radia.surfaceCacheResolution) &&
           math::IsFinite(radia.diffuseColorBoost) && math::IsFinite(radia.skylightLeaking) &&
           math::IsFinite(radia.skylightLeakingTint[0]) &&
           math::IsFinite(radia.skylightLeakingTint[1]) &&
           math::IsFinite(radia.skylightLeakingTint[2]) &&
           math::IsFinite(radia.fullSkylightLeakingDistance) &&
           math::IsFinite(radia.ambientOcclusionIntensity) &&
           math::IsFinite(radia.reflectionQuality) && math::IsFinite(radia.reflectionMaxRoughness);
}

} // namespace

const char* ValidateViewDesc(const ViewDesc& desc) noexcept {
    if (desc.id.IsNull()) {
        return "null view id";
    }

    if (desc.renderSize.x <= 0 || desc.renderSize.y <= 0) {
        return "render size is not positive";
    }

    if (desc.viewRectMin.x < 0 || desc.viewRectMin.y < 0 ||
        static_cast<int64>(desc.viewRectMin.x) + desc.renderSize.x > desc.bufferSize.x ||
        static_cast<int64>(desc.viewRectMin.y) + desc.renderSize.y > desc.bufferSize.y) {
        return "view rectangle does not fit in the buffer";
    }

    if (desc.outputSize.x == 0 && desc.outputSize.y == 0) {
        if (desc.outputRectMin.x != 0 || desc.outputRectMin.y != 0) {
            return "output rectangle min is set without an output size";
        }
    } else if (desc.outputRectMin.x < 0 || desc.outputRectMin.y < 0 ||
               !IsViewResolutionValid(desc.renderSize, desc.outputSize)) {
        return "output rectangle min is negative or the render size is outside 1% to 400% of the "
               "output size";
    }

    // view 출력 대상(41.6a절 RS14a): 출력 사각형이 대상 안이고 지우기 색이 유한하다.
    if (!desc.outputTarget.IsNull()) {
        const bool nativeOutput = desc.outputSize.x == 0 && desc.outputSize.y == 0;
        const IntVec2 outputMin = nativeOutput ? desc.viewRectMin : desc.outputRectMin;
        const IntVec2 outputExtent = nativeOutput ? desc.renderSize : desc.outputSize;
        if (desc.outputTargetSize.x <= 0 || desc.outputTargetSize.y <= 0 || outputMin.x < 0 ||
            outputMin.y < 0 ||
            static_cast<int64>(outputMin.x) + outputExtent.x > desc.outputTargetSize.x ||
            static_cast<int64>(outputMin.y) + outputExtent.y > desc.outputTargetSize.y) {
            return "output target size is not positive or the output rectangle does not fit in it";
        }

        if (!math::IsFinite(desc.outputClear.r) || !math::IsFinite(desc.outputClear.g) ||
            !math::IsFinite(desc.outputClear.b) || !math::IsFinite(desc.outputClear.a)) {
            return "output target clear color is not finite";
        }
    }

    if (!desc.cameraLocation.IsFinite() || !IsFiniteRotator(desc.cameraRotation) ||
        !math::IsFinite(desc.time) || !math::IsFinite(desc.realTime) ||
        !math::IsFinite(desc.deltaTime)) {
        return "camera or time is not finite";
    }

    if (!(desc.realDeltaTime >= 0.0f) || !math::IsFinite(desc.realDeltaTime)) {
        return "real delta time is negative or not finite";
    }

    if (desc.cullingSign != 1.0f) {
        return "mirrored views (cullingSign -1) are not supported before planar reflections";
    }

    if (!(desc.preExposure > 0.0f) || !math::IsFinite(desc.preExposure)) {
        return "pre-exposure is not positive";
    }

    if (static_cast<uint8>(desc.preExposureMode) > LastPreExposureMode) {
        return "unknown pre-exposure mode";
    }

    if (!math::IsFinite(desc.preExposureOverride)) {
        return "pre-exposure override is not finite";
    }

    if (!math::IsFinite(desc.fixedExposureEv100)) {
        return "fixed exposure EV100 is not finite";
    }

    // 노출 설정(51.4.6절 PP1f1·PP1f2)은 같은 이름 CVar의 범위다.
    const ViewExposureSettings& exposure = desc.exposureSettings;
    if (exposure.methodOverride < ExposureMinMethodOverride ||
        exposure.methodOverride > ExposureMaxMethodOverride || exposure.quality < 0 ||
        exposure.quality > ExposureMaxQuality) {
        return "exposure method override or quality is out of range";
    }

    if (!(exposure.lensAttenuation >= 0.0f) || !math::IsFinite(exposure.lensAttenuation) ||
        !(exposure.blackHistogramBucketInfluence >= 0.0f) ||
        !math::IsFinite(exposure.blackHistogramBucketInfluence) ||
        !(exposure.exponentialTransitionDistance >=
          static_cast<float>(ExposureMinTransitionDistance)) ||
        !math::IsFinite(exposure.exponentialTransitionDistance)) {
        return "exposure lens attenuation, black bucket influence or transition distance is out "
               "of range";
    }

    if (exposure.luminanceMethod < ExposureLuminanceMethodUniform ||
        exposure.luminanceMethod > ExposureLuminanceMethodWorkingColorSpace ||
        exposure.curveLutSamples < 1 || exposure.curveLutSamples > ExposureCurveLutMaxSamples ||
        !math::IsFinite(exposure.curveLutMinX) || !math::IsFinite(exposure.curveLutMaxX)) {
        return "exposure luminance method or curve LUT layout is out of range";
    }

    if (!(exposure.ignoreMaterialsPositionBias >= 0.0f) ||
        !math::IsFinite(exposure.ignoreMaterialsPositionBias) ||
        !(exposure.ignoreMaterialsLuminanceScale >= 0.0f) ||
        !math::IsFinite(exposure.ignoreMaterialsLuminanceScale) ||
        !(exposure.ignoreMaterialsMinBaseColorLuminance >= 0.0f) ||
        !math::IsFinite(exposure.ignoreMaterialsMinBaseColorLuminance) ||
        exposure.ignoreMaterialsDownscaleFactor < MinExposureIlluminanceDownscaleFactor ||
        exposure.ignoreMaterialsDownscaleFactor > MaxExposureIlluminanceDownscaleFactor) {
        return "exposure illuminance bias, scale, base color limit or downscale factor is out of "
               "range";
    }

    // DOF 품질 설정과 렌즈 값(51.5.2절 PP2)이다.
    if (const char* reason =
            ValidateDepthOfFieldSettings(desc.depthOfFieldSettings, desc.post.depthOfField)) {
        return reason;
    }

    if (const char* reason =
            ValidateMotionBlurSettings(desc.motionBlurSettings, desc.post.motionBlur)) {
        return reason;
    }

    if (const char* reason = ValidateCustomDepthSettings(desc.customDepthSettings)) {
        return reason;
    }

    if (const char* reason = ValidateReflectionMixingSettings(desc.reflectionMixingSettings)) {
        return reason;
    }

    // NaN도 거부한다(53.8절 FU8).
    // 엔진의 super resolution은 AA 방식이 고른다(54.0절 TSD2).
    if (desc.post.temporalUpscaler == TemporalUpscalerMethod::SuperResolution) {
        return "SuperResolution is chosen by the anti-aliasing method, not as a temporal upscaler";
    }

    if (!IsValidSuperResolutionSettings(desc.post.superResolution)) {
        return "a temporal super resolution setting is out of range";
    }

    if (!(desc.post.upscaleSoftness >= 0.0f && desc.post.upscaleSoftness <= 1.0f) ||
        !(desc.post.upscaleSharpening >= 0.0f && desc.post.upscaleSharpening <= 1.0f) ||
        desc.post.smaa.quality > LastSmaaQuality) {
        return "upscale softness, sharpening or SMAA quality is out of range";
    }

    if (const char* reason = ValidateLensSettings(desc.lensSettings, desc.post.lens)) {
        return reason;
    }

    if (const char* reason = ValidateBloomSettings(desc.bloomSettings, desc.post.bloomMethod,
                                                   desc.post.convolutionBloom)) {
        return reason;
    }

    if (const char* reason =
            ValidateColorSettings(desc.colorSettings, desc.fade, desc.post.color)) {
        return reason;
    }

    if (const char* reason = ValidateDisplayOutput(desc.displayOutput)) {
        return reason;
    }

    if (!(desc.depthOfFieldInFocusDistance >= 0.0f) ||
        !math::IsFinite(desc.depthOfFieldInFocusDistance)) {
        return "depth of field in focus distance is negative or not finite";
    }

    if (desc.renderPath != RenderPath::ForwardPlus && desc.renderPath != RenderPath::Deferred) {
        return "unknown render path";
    }

    if (!math::IsFinite(desc.subsurfaceTransmittanceDistance)) {
        return "subsurface transmittance distance is not finite";
    }

    if (!math::IsFinite(desc.subsurfaceScale)) {
        return "subsurface scale is not finite";
    }

    if (!math::IsFinite(desc.translucencyAutoBeforeDepthOfField)) {
        return "translucency before depth of field distance is not finite";
    }

    // 동적 GI·반사 방식 요청과 간접광 색·세기(35.2절 RS11a)다.
    if (static_cast<uint8>(desc.post.dynamicGlobalIlluminationMethod) > LastDynamicGiMethod ||
        static_cast<uint8>(desc.post.reflectionMethod) > LastReflectionMethod) {
        return "unknown dynamic global illumination or reflection method";
    }

    if (!math::IsFinite(desc.post.indirectLightingIntensity) ||
        !math::IsFinite(desc.post.indirectLightingColor[0]) ||
        !math::IsFinite(desc.post.indirectLightingColor[1]) ||
        !math::IsFinite(desc.post.indirectLightingColor[2])) {
        return "indirect lighting color or intensity is not finite";
    }

    if (static_cast<uint8>(desc.post.radia.rayLighting) > LastRadiaRayLightingMode) {
        return "unknown Radia ray lighting mode";
    }

    if (!IsFiniteRadiaSettings(desc.post.radia)) {
        return "a Radia setting is not finite";
    }

    // 렌더 모드와 PathTracing 표본 수(35.2절 RS11b)다.
    if (static_cast<uint8>(desc.renderMode) > LastRenderMode) {
        return "unknown render mode";
    }

    // 편집 보기 모드(42.5a절 RN6a)다.
    if (static_cast<uint8>(desc.viewMode) > LastRenderViewMode) {
        return "unknown view mode";
    }

    if (static_cast<uint8>(desc.distanceFieldVisualization) > LastDistanceFieldVisualization) {
        return "unknown distance field visualization";
    }

    if (static_cast<uint8>(desc.raySceneVisualization) > LastRaySceneVisualization) {
        return "unknown ray scene visualization";
    }

    if (static_cast<uint8>(desc.radiaVisualization) > LastRadiaVisualization) {
        return "unknown Radia visualization";
    }

    if (static_cast<uint8>(desc.polyteVisualization) > LastPolyteVisualization) {
        return "unknown Polyte visualization";
    }

    if (static_cast<uint8>(desc.layeredVisualization) > LastLayeredVisualization) {
        return "unknown layered surface visualization";
    }

    // Wireframe 배경(42.5c절 RN6c)이다.
    const LinearColor& background = desc.wireframeBackground;
    if (!(background.r >= 0.0f) || !(background.g >= 0.0f) || !(background.b >= 0.0f) ||
        !math::IsFinite(background.r) || !math::IsFinite(background.g) ||
        !math::IsFinite(background.b)) {
        return "wireframe background is negative or not finite";
    }

    // 편집 선택 외곽선 색(49.5절 SP-RN2b)이다.
    const LinearColor* const selectionColors[] = {&desc.editorSelectionColor,
                                                  &desc.editorSubduedSelectionColor};
    for (const LinearColor* color : selectionColors) {
        if (!(color->r >= 0.0f) || !(color->g >= 0.0f) || !(color->b >= 0.0f) ||
            !math::IsFinite(color->r) || !math::IsFinite(color->g) || !math::IsFinite(color->b)) {
            return "editor selection color is negative or not finite";
        }
    }

    if (!math::IsFinite(desc.editorSelectionHighlightIntensity)) {
        return "editor selection highlight intensity is not finite";
    }

    // 지형 강제 LOD(45.2.9절 TNR1b3 — −1 = 없음)다.
    if (desc.forcedLod < -1) {
        return "terrain forced LOD is below -1";
    }

    if (desc.post.pathTracing.samplesPerPixel == 0) {
        return "path tracing samples per pixel is zero";
    }

    if (!math::IsFinite(desc.post.pathTracing.maxPathIntensity) ||
        desc.post.pathTracing.maxPathIntensity < 0.0f) {
        return "path tracing max path intensity is not finite or is negative";
    }

    if (!math::IsFinite(desc.lodDistanceFactor) || desc.lodDistanceFactor < 0.0) {
        return "LOD distance factor is not finite or is negative";
    }

    if (desc.projection == ViewProjection::Perspective) {
        if (!(desc.horizontalFov > 0.0) || !(desc.horizontalFov < math::Pi<double>) ||
            !(desc.nearPlane > 0.0) || !math::IsFinite(desc.nearPlane)) {
            return "perspective field of view or near plane is out of range";
        }

        if (!(desc.maxViewDistance >= 0.0) || !math::IsFinite(desc.maxViewDistance)) {
            return "max view distance is negative or not finite";
        }
    } else if (desc.projection == ViewProjection::Orthographic) {
        if (!(desc.orthoWidth > 0.0) || !math::IsFinite(desc.orthoWidth) ||
            !(desc.orthoNearPlane >= 0.0) || !math::IsFinite(desc.orthoFarPlane) ||
            !(desc.orthoFarPlane > desc.orthoNearPlane)) {
            return "orthographic width or clip planes are out of range";
        }
    } else {
        return "unknown projection";
    }

    return nullptr;
}

Result<RenderView> MakeRenderView(const ViewDesc& desc) noexcept {
    return MakeRenderView(desc, MakeViewRotation(desc.cameraRotation));
}

Result<RenderView> MakeRenderView(const ViewDesc& desc,
                                  const Mat4d& translatedWorldToView) noexcept {
    if (ValidateViewDesc(desc) != nullptr) {
        return Result<RenderView>::Failure(ErrorCode::InvalidArgument);
    }

    RenderView view;
    view.id = desc.id;
    view.projection = desc.projection;
    view.renderPath = desc.renderPath;
    view.pathTraced = desc.renderMode == RenderMode::PathTracing;
    view.post = desc.post;
    // 편집 보기 모드 파생값(42.5a절 RN6a — UE EngineShowFlagOverride: Unlit·Wireframe·Lightmap
    // Density·Lightmap Texels·Stationary Light Overlap과 가상 텍스처 둘은 Lighting·PostProcessing
    // 끔)이다.
    view.viewMode = desc.viewMode;
    view.lighting = desc.viewMode != RenderViewMode::Unlit &&
                    desc.viewMode != RenderViewMode::Wireframe &&
                    desc.viewMode != RenderViewMode::LightmapDensity &&
                    desc.viewMode != RenderViewMode::LightmapTexels &&
                    desc.viewMode != RenderViewMode::StationaryLightOverlap &&
                    desc.viewMode != RenderViewMode::VirtualTextureResidency &&
                    desc.viewMode != RenderViewMode::VirtualTexturePages;
    view.postProcessing = view.lighting;
    // 이어서 갱신하지 않는 view는 표본을 쌓을 프레임이 없다(UE
    // FSceneView::SetupAntiAliasingMethod).
    if (!desc.realtimeUpdate && IsTemporalAntiAliasing(view.post.antiAliasing)) {
        view.post.antiAliasing = AntiAliasingMethod::Fxaa;
    }

    view.directLighting = view.lighting && desc.viewMode != RenderViewMode::Reflections;
    view.wireframe = desc.viewMode == RenderViewMode::Wireframe;
    view.wireframeBackground = desc.wireframeBackground;
    // 두 모드는 pass가 같고 셰이더가 viewMode로 색을 가른다(42.5g절).
    view.lightmapDensity = desc.viewMode == RenderViewMode::LightmapDensity ||
                           desc.viewMode == RenderViewMode::LightmapTexels;
    view.stationaryLightOverlap = desc.viewMode == RenderViewMode::StationaryLightOverlap;
    view.showVolumeLightmapSamples = desc.showVolumeLightmapSamples && view.lighting;
    view.forcedLod = desc.forcedLod;
    if (!view.lighting) {
        view.post.ambientOcclusionIntensity = 0.0f;
        view.post.screenSpaceReflectionIntensity = 0.0f;
        view.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::None;
    }

    if (!view.postProcessing) {
        view.post.antiAliasing = AntiAliasingMethod::None;
        view.post.bloomIntensity = 0.0f;
        view.post.sharpen = 0.0f;
        view.post.quantizationDither = false;
        view.post.exposureMethod = AutoExposureMethod::Manual;
        view.post.applyPhysicalCameraExposure = false;
    }

    view.depthOfField = desc.depthOfField;
    view.visualizeDepthOfField = desc.visualizeDepthOfField;
    view.depthOfFieldInFocusDistance = desc.depthOfFieldInFocusDistance;
    view.depthOfFieldSettings = desc.depthOfFieldSettings;
    view.realtimeUpdate = desc.realtimeUpdate;
    view.motionBlur = desc.motionBlur;
    view.visualizeMotionBlur = desc.visualizeMotionBlur;
    view.visualizeReprojection = desc.visualizeReprojection;
    view.visualizeSuperResolution = desc.visualizeSuperResolution;
    view.distanceFieldVisualization = desc.distanceFieldVisualization;
    view.raySceneVisualization = desc.raySceneVisualization;
    view.radiaVisualization = desc.radiaVisualization;
    view.polyteVisualization = desc.polyteVisualization;
    view.layeredVisualization = desc.layeredVisualization;
    view.layeredVisualizationPixel = desc.layeredVisualizationPixel;
    view.cameraMotionBlur = desc.cameraMotionBlur;
    view.motionBlurSettings = desc.motionBlurSettings;
    view.customDepthSettings = desc.customDepthSettings;
    view.reflectionMixingSettings = desc.reflectionMixingSettings;
    view.postMaterialSettings = desc.postMaterialSettings;
    view.post.motionBlur = ResolveMotionBlurSettings(desc.motionBlurSettings, desc.post.motionBlur);
    view.lensDistortion = desc.lensDistortion;
    view.lensSettings = desc.lensSettings;
    view.bloomSettings = desc.bloomSettings;
    ResolveLensSettings(desc, view.postProcessing, view.post);
    view.colorSettings = desc.colorSettings;
    view.displayOutput = desc.displayOutput;
    view.fade = desc.fade;
    view.visualizeColorGrading = desc.visualizeColorGrading;
    ResolveColorSettings(desc, view.post);
    // 노출 선택(51.4.6절 PP1f1 — UE GetAutoExposureMethod·GetEyeAdaptationScalarParameters가 읽는
    // CVar·show flag·FExposureSettings·IsAutoExposureDebugMode의 !Lighting)이다. 결정된 방식을
    // post.exposureMethod에 써서 렌더러의 모든 소비자가 같은 방식을 본다.
    const ViewExposureSettings& exposureSettings = desc.exposureSettings;
    EyeAdaptationOptions& exposure = view.eyeAdaptation;
    exposure.methodOverride = exposureSettings.methodOverride;
    exposure.quality = exposureSettings.quality;
    exposure.showFlag = desc.eyeAdaptation && exposure.quality > 0;
    exposure.debugView = !view.lighting || !view.postProcessing;
    exposure.fixedExposure = desc.fixedExposure;
    exposure.fixedEv100 = desc.fixedExposureEv100;
    exposure.extendLuminanceRange = exposureSettings.extendLuminanceRange;
    exposure.lensAttenuation = exposureSettings.lensAttenuation;
    exposure.blackBucketInfluence = exposureSettings.blackHistogramBucketInfluence;
    exposure.transitionDistance = exposureSettings.exponentialTransitionDistance;
    exposure.luminanceMethod = exposureSettings.luminanceMethod;
    exposure.curveLut = exposureSettings.curveLut;
    exposure.curveLutSamples = exposureSettings.curveLutSamples;
    exposure.curveLutMinX = exposureSettings.curveLutMinX;
    exposure.curveLutMaxX = exposureSettings.curveLutMaxX;
    ExposureIlluminanceOptions& illuminance = exposure.illuminance;
    illuminance.ignoreMaterials = exposureSettings.ignoreMaterials;
    illuminance.reconstructFromSceneColor = exposureSettings.ignoreMaterialsReconstruct;
    illuminance.evaluationPositionBias = exposureSettings.ignoreMaterialsPositionBias;
    illuminance.luminanceScale = exposureSettings.ignoreMaterialsLuminanceScale;
    illuminance.minBaseColorLuminance = exposureSettings.ignoreMaterialsMinBaseColorLuminance;
    illuminance.usePrecalculatedIlluminance = exposureSettings.ignoreMaterialsPrecalculated;
    illuminance.downscaleFactor = exposureSettings.ignoreMaterialsDownscaleFactor;
    illuminance.debugOutput = exposureSettings.ignoreMaterialsDebug;
    view.post.exposureMethod = ResolveAutoExposureMethod(view.post.exposureMethod, exposure);
    // PostProcessing 끔(Unlit·Wireframe — RN6a)은 override가 있어도 수동이다(UE는 이때 최소
    // 사슬이라 노출 pass가 없다 — PP1f1 리뷰 S3-1).
    if (!view.postProcessing) {
        view.post.exposureMethod = AutoExposureMethod::Manual;
        // 뒤에서 방식을 다시 정하는 곳(노출 파라미터·illuminance 노출)이 override로 되돌리지 않게
        // 비운다.
        exposure.methodOverride = ExposureNoMethodOverride;
    }

    // UE도 [0.05, 1]로 자른다(SceneRendering.cpp — FViewInfo 설정).
    view.subsurfaceTransmittanceDistance =
        math::Clamp(desc.subsurfaceTransmittanceDistance, MinSubsurfaceTransmittanceDistance,
                    MaxSubsurfaceTransmittanceDistance);
    // 산란은 Deferred view만이다(UE: forward면 후처리 산란 없음 —
    // PostProcessSubsurface.cpp:331–344).
    view.subsurfaceScale = math::Max(desc.subsurfaceScale, MinSubsurfaceScale);
    view.subsurfaceScattering = desc.renderPath == RenderPath::Deferred && desc.subsurfaceEnable &&
                                view.subsurfaceScale > 0.0f;
    // UE GetSubsurfaceModeForView: show flag가 꺼지면 Bypass, 아니면 r.SSS.HalfRes(32.8.3절).
    view.heterogeneousVolumes = desc.heterogeneousVolumes;
    view.offlineRender = desc.offlineRender;
    view.visualizeLocalExposure = desc.visualizeLocalExposure;
    // UE bVisualizeHDR = VisualizeHDR && !Wireframe(PostProcessing.cpp:492).
    view.visualizeHdr = desc.visualizeHdr && !view.IsViewModePass();
    view.subsurfaceMode = !desc.subsurfaceScatteringPass ? SubsurfaceMode::Bypass
                          : desc.subsurfaceHalfRes       ? SubsurfaceMode::HalfRes
                                                         : SubsurfaceMode::FullRes;
    view.subsurfaceSubpixelThreshold =
        math::Max(desc.subsurfaceSubpixelThreshold, MinSubsurfaceSubpixelThreshold);
    view.subsurfaceSampleSet = math::Min(desc.subsurfaceSampleSet, MaxSubsurfaceSampleSet);
    view.subsurfaceBilinearFilter = desc.subsurfaceBilinearFilter;
    // UE bForceRunningInSeparable(PostProcessSubsurface.cpp:1356–1357, 32.9.2절).
    view.subsurfaceForceSeparable =
        desc.subsurfaceBurleyQuality == 0 ||
        (view.subsurfaceMode == SubsurfaceMode::HalfRes && desc.subsurfaceHalfResForceSeparable);
    view.subsurfaceBurleyNumSamplesOverride =
        math::Min(desc.subsurfaceBurleyNumSamplesOverride, MaxSubsurfaceBurleyNumSamplesOverride);
    view.subsurfaceBurleyMinMipsTileCount = desc.subsurfaceBurleyMinMipsTileCount;
    view.subsurfaceBurleyProfileIdCache = desc.subsurfaceBurleyProfileIdCache;
    view.subsurfaceBurleyBilateralNormal = desc.subsurfaceBurleyBilateralNormal;
    view.translucencyStandardSeparated = desc.translucencyStandardSeparated;
    view.editorView = desc.editorView;
    view.showVirtualTexturePrimitives = desc.editorView && desc.showVirtualTexturePrimitives;
    view.editorSelectionColor = desc.editorSelectionColor;
    view.editorSubduedSelectionColor = desc.editorSubduedSelectionColor;
    view.editorSelectionHighlightIntensity =
        math::Clamp(desc.editorSelectionHighlightIntensity, 0.0f, 1.0f);
    // 직교 view는 반투명을 늘 고른다(UE SceneRendering.cpp:2921–2924).
    view.editorAllowSelectTranslucent =
        desc.editorAllowSelectTranslucent || desc.projection == ViewProjection::Orthographic;
    view.translucencySeparate = desc.translucencySeparate;
    view.translucencyAutoBeforeDepthOfField = desc.translucencyAutoBeforeDepthOfField;
    view.alphaInvert = desc.alphaInvert;
    view.allowPrimitiveAlphaHoldout = desc.allowPrimitiveAlphaHoldout;
    view.lodDistanceFactor = desc.lodDistanceFactor;
    view.cameraLocation = desc.cameraLocation;
    view.translatedWorldToView = translatedWorldToView;
    const double width = static_cast<double>(desc.renderSize.x);
    const double height = static_cast<double>(desc.renderSize.y);
    if (desc.projection == ViewProjection::Perspective) {
        // near보다 먼 거리만 유한한 먼 평면이 된다(UE SceneCaptureRendering.cpp:1772).
        const bool finiteFar = desc.finiteFarPlane && desc.maxViewDistance > desc.nearPlane;
        auto projection =
            finiteFar ? TryMakePerspective(desc.horizontalFov * 0.5, width, height, desc.nearPlane,
                                           desc.maxViewDistance)
                      : TryMakePerspective(desc.horizontalFov * 0.5, width, height, desc.nearPlane);
        if (!projection) {
            return Result<RenderView>::Failure(projection.Error());
        }

        view.viewToClip = projection.Value();
        view.nearPlane = desc.nearPlane;
        // UE FieldOfViewWideAngles·TanAndInvTanHalfFOV(투영 행렬 대각에서 읽는다).
        const double m00 = view.viewToClip.At(0, 0);
        const double m11 = view.viewToClip.At(1, 1);
        view.tanHalfFov[0] = 1.0 / m00;
        view.tanHalfFov[1] = 1.0 / m11;
        view.invTanHalfFov[0] = m00;
        view.invTanHalfFov[1] = m11;
        view.fieldOfViewX = 2.0 * math::Atan(1.0 / m00);
        view.fieldOfViewY = 2.0 * math::Atan(1.0 / m11);
    } else {
        // UE FReversedZOrthoMatrix(OrthoWidth / 2, OrthoHeight / 2, …) — 높이는 폭 / 화면 비율.
        const double halfWidth = desc.orthoWidth * 0.5;
        auto projection = TryMakeOrthographic(halfWidth, halfWidth * height / width,
                                              desc.orthoNearPlane, desc.orthoFarPlane);
        if (!projection) {
            return Result<RenderView>::Failure(projection.Error());
        }

        view.viewToClip = projection.Value();
        view.nearPlane = desc.orthoNearPlane;
        view.orthoFarPlane = desc.orthoFarPlane;
    }

    // 극단 입력(아주 작은 화각·near·폭, 아주 큰 폭)은 역행렬·평면이 유한하지 않아 실패한다.
    view.translatedWorldToClip = view.translatedWorldToView * view.viewToClip;
    auto viewInverse = view.translatedWorldToView.TryInverse();
    auto projectionInverse = view.viewToClip.TryInverse();
    auto clipInverse = view.translatedWorldToClip.TryInverse();
    auto frustum =
        TryMakeFrustum(view.translatedWorldToClip, desc.projection == ViewProjection::Orthographic,
                       ViewForwardOf(view), desc.maxViewDistance);
    if (!viewInverse || !projectionInverse || !clipInverse || !frustum) {
        return Result<RenderView>::Failure(ErrorCode::InvalidArgument);
    }

    view.viewToTranslatedWorld = viewInverse.Value();
    view.clipToView = projectionInverse.Value();
    view.clipToTranslatedWorld = clipInverse.Value();
    // jitter는 렌더러가 ApplyTemporalJitter로 넣는다(29.9절) — 그 전에는 같다.
    view.viewToClipNoJitter = view.viewToClip;
    view.clipToViewNoJitter = view.clipToView;
    view.translatedWorldToClipNoJitter = view.translatedWorldToClip;
    view.clipToTranslatedWorldNoJitter = view.clipToTranslatedWorld;
    view.frustum = frustum.Value();
    view.renderSize = desc.renderSize;
    view.bufferSize = desc.bufferSize;
    view.viewRectMin = desc.viewRectMin;
    const bool native = desc.outputSize.x == 0 && desc.outputSize.y == 0;
    view.outputRectMin = native ? desc.viewRectMin : desc.outputRectMin;
    view.outputSize = native ? desc.renderSize : desc.outputSize;
    view.outputTarget = desc.outputTarget;
    view.outputTargetSize = desc.outputTargetSize;
    view.outputClear = desc.outputClear;
    view.frameIndex = desc.frameIndex;
    view.time = desc.time;
    view.realTime = desc.realTime;
    view.deltaTime = desc.deltaTime;
    view.realDeltaTime = desc.realDeltaTime;
    view.worldPaused = desc.worldPaused;
    view.preExposure = desc.preExposure;
    view.preExposureMode = desc.preExposureMode;
    view.preExposureOverride = desc.preExposureOverride;
    return Result<RenderView>::Success(view);
}

void SplitDoubleFloat(const Vec3d& value, shader::ShaderFloat3& high,
                      shader::ShaderFloat3& low) noexcept {
    high = {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
    low = {static_cast<float>(value.x - static_cast<double>(high.x)),
           static_cast<float>(value.y - static_cast<double>(high.y)),
           static_cast<float>(value.z - static_cast<double>(high.z))};
}

Vec3d ViewForwardOf(const RenderView& view) noexcept {
    const Mat4d& matrix = view.translatedWorldToView;
    return Vec3d(matrix.At(0, 2), matrix.At(1, 2), matrix.At(2, 2));
}

Vec4 ComputeInvDeviceZToWorldZTransform(const Mat4d& viewToClip) noexcept {
    const float depthMul = static_cast<float>(viewToClip.At(2, 2));
    float depthAdd = static_cast<float>(viewToClip.At(3, 2));
    if (depthAdd == 0.0f) {
        depthAdd = SceneDepthMinDepthAdd;
    }

    if (viewToClip.At(3, 3) < 1.0) {
        const float subtract = depthMul / depthAdd - SceneDepthFudgeFactor;
        return Vec4(0.0f, 0.0f, 1.0f / depthAdd, subtract);
    }

    return Vec4(static_cast<float>(1.0 / viewToClip.At(2, 2)),
                static_cast<float>(-viewToClip.At(3, 2) / viewToClip.At(2, 2) + 1.0), 0.0f, 1.0f);
}

float ConvertFromDeviceZ(float deviceZ, const Vec4& transform) noexcept {
    return deviceZ * transform.x + transform.y + 1.0f / (deviceZ * transform.z - transform.w);
}

void MakeEditorViewConstants(const RenderView& view, const ViewConstants& scene,
                             ViewConstants& out) noexcept {
    out = scene;
    out.translatedWorldToClip = ToShaderMatrix(view.translatedWorldToClipNoJitter);
    out.clipToTranslatedWorld = ToShaderMatrix(view.clipToTranslatedWorldNoJitter);
    out.viewToClip = ToShaderMatrix(view.viewToClipNoJitter);
    out.clipToView = ToShaderMatrix(view.clipToViewNoJitter);
    out.temporalAaParams = {0.0f, 1.0f, 0.0f, 0.0f};
    const IntVec2 size =
        view.outputSize.x > 0 && view.outputSize.y > 0 ? view.outputSize : view.renderSize;
    const float width = static_cast<float>(size.x);
    const float height = static_cast<float>(size.y);
    out.renderSize = {width, height};
    out.invRenderSize = {1.0f / width, 1.0f / height};
    out.viewRectMin = {0.0f, 0.0f};
    out.invBufferSize = {1.0f / width, 1.0f / height};
    out.resolutionFraction = {1.0f, 1.0f};
    out.msaaSampleCount = 1;
}

shader::ShaderFloat4x4 ToShaderMatrix(const Mat4d& matrix) noexcept {
    shader::ShaderFloat4x4 result;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            result.m[row][column] = static_cast<float>(matrix.At(row, column));
        }
    }

    return result;
}

void FillViewConstants(const RenderView& current, const RenderView& previous, uint64 frame,
                       ViewConstants& out) noexcept {
    out.translatedWorldToClip = ToShaderMatrix(current.translatedWorldToClip);
    out.translatedWorldToClipNoJitter = ToShaderMatrix(current.translatedWorldToClipNoJitter);
    out.clipToTranslatedWorld = ToShaderMatrix(current.clipToTranslatedWorld);
    out.translatedWorldToView = ToShaderMatrix(current.translatedWorldToView);
    out.viewToTranslatedWorld = ToShaderMatrix(current.viewToTranslatedWorld);
    out.translatedWorldToCameraView = out.translatedWorldToView;
    out.cameraViewToTranslatedWorld = out.viewToTranslatedWorld;
    out.viewToClip = ToShaderMatrix(current.viewToClip);
    out.clipToView = ToShaderMatrix(current.clipToView);

    out.prevTranslatedWorldToClip = ToShaderMatrix(previous.translatedWorldToClip);
    out.prevTranslatedWorldToClipNoJitter = ToShaderMatrix(previous.translatedWorldToClipNoJitter);
    out.prevClipToTranslatedWorld = ToShaderMatrix(previous.clipToTranslatedWorld);
    out.prevTranslatedWorldToView = ToShaderMatrix(previous.translatedWorldToView);
    out.prevViewToTranslatedWorld = ToShaderMatrix(previous.viewToTranslatedWorld);
    out.prevTranslatedWorldToCameraView = out.prevTranslatedWorldToView;
    out.prevCameraViewToTranslatedWorld = out.prevViewToTranslatedWorld;
    out.prevViewToClip = ToShaderMatrix(previous.viewToClip);
    out.prevClipToView = ToShaderMatrix(previous.clipToView);

    out.tanAndInvTanHalfFov = TanAndInvTan(current);
    out.prevTanAndInvTanHalfFov = TanAndInvTan(previous);
    // 1인칭 기능 전에는 장면 값과 같다(UE GetFirstPersonTanAndInvTanHalfFOV 기본).
    out.firstPersonTanAndInvTanHalfFov = out.tanAndInvTanHalfFov;
    out.prevFirstPersonTanAndInvTanHalfFov = out.prevTanAndInvTanHalfFov;
    // UE TemporalAAParams(번호, 길이, jitter x·y 픽셀 — SceneRendering.cpp:1903)다.
    out.temporalAaParams = {static_cast<float>(current.temporalSampleIndex),
                            static_cast<float>(current.temporalSampleCount),
                            current.temporalJitter.x, current.temporalJitter.y};
    const Vec4 deviceZ = ComputeInvDeviceZToWorldZTransform(current.viewToClip);
    out.invDeviceZToWorldZTransform = {deviceZ.x, deviceZ.y, deviceZ.z, deviceZ.w};

    SplitDoubleFloat(current.cameraLocation, out.cameraPositionHigh, out.cameraPositionLow);
    SplitDoubleFloat(previous.cameraLocation, out.prevCameraPositionHigh,
                     out.prevCameraPositionLow);

    const float width = static_cast<float>(current.renderSize.x);
    const float height = static_cast<float>(current.renderSize.y);
    out.renderSize = {width, height};
    out.invRenderSize = {1.0f / width, 1.0f / height};
    out.viewRectMin = {static_cast<float>(current.viewRectMin.x),
                       static_cast<float>(current.viewRectMin.y)};
    out.invBufferSize = {1.0f / static_cast<float>(current.bufferSize.x),
                         1.0f / static_cast<float>(current.bufferSize.y)};

    out.fieldOfView = FieldOfView(current);
    out.prevFieldOfView = FieldOfView(previous);
    out.firstPersonFieldOfView = out.fieldOfView;
    out.prevFirstPersonFieldOfView = out.prevFieldOfView;
    // render ÷ 출력 크기와 그 역수다(UE ResolutionFractionAndInv — 29.8·29.9절).
    out.resolutionFraction = {
        static_cast<float>(current.renderSize.x) / static_cast<float>(current.outputSize.x),
        static_cast<float>(current.outputSize.x) / static_cast<float>(current.renderSize.x)};

    out.time = current.time;
    out.prevTime = previous.time;
    out.realTime = current.realTime;
    out.prevRealTime = previous.realTime;
    out.deltaTime = current.deltaTime;
    out.nearPlane = static_cast<float>(current.nearPlane);
    out.preExposure = current.preExposure;
    out.oneOverPreExposure = 1.0f / current.preExposure;
    out.firstPersonScale = 1.0f;
    out.prevFirstPersonScale = 1.0f;
    // 자동 view mip bias(UE TemporalUpscale일 때만 — 29.9절)와 미분 배율 2^bias다.
    const double mipBias = current.temporalUpsampling
                               ? TemporalMaterialMipBias(static_cast<double>(current.renderSize.x) /
                                                         static_cast<double>(current.outputSize.x))
                               : 0.0;
    out.materialTextureMipBias = static_cast<float>(mipBias);
    out.materialTextureDerivativeMultiply =
        static_cast<float>(platform::PlatformMath::Pow(2.0, mipBias));
    out.subsurfaceTransmittanceDistance = current.subsurfaceTransmittanceDistance;
    // profile 반사는 Deferred view만 이중 lobe다(32.6.13절 RS9b2a — UE FORWARD_SHADING).
    // 산란 마커(SubsurfaceViewScattering)는 재합성 pass를 붙이는 view(subsurfaceScattering —
    // Deferred ∧ enable ∧ 배율 > 0)만 켠다(RS9b2b2).
    // 거울 view(ViewFlagMirrored)는 planar 반사가 켠다(ValidateViewDesc가 그 전에는 거부한다).
    out.viewFlags =
        (current.renderPath == RenderPath::Deferred ? SubsurfaceViewDualSpecular | ViewFlagDeferred
                                                    : 0u) |
        (current.subsurfaceScattering ? SubsurfaceViewScattering : 0u) |
        (GathersIndirectDiffuse(current.indirectLighting.gi) ? ViewFlagRadiaGather : 0u) |
        // noise는 시간 누적이 있어야 사라진다(VirtualTexture VTD12).
        (IsTemporalAntiAliasing(current.post.antiAliasing) ? ViewFlagVirtualTextureNoise : 0u);
    out.viewMode = static_cast<uint32>(current.viewMode);
    // 간접광 배율 셋(35.2절 RS11a — UE
    // IndirectLightingColorScale·PrecomputedIndirect*ColorScale)이다.
    const IndirectLightingScales scales =
        ComputeIndirectLightingScales(current.post, current.indirectLighting);
    // w 넷과 스칼라 셋은 머티리얼 노드 DepthOfFieldFunction의 값이다(51.5.9절 PP2d — UE View
    // DepthOfField*·CircleDOFParams). DOF를 끈 view에도 초점 값은 채운다(UE와 같다).
    const PostDepthOfFieldSettings& lens = current.post.depthOfField;
    const CircleDepthOfField circle = MakeCircleDepthOfField(current);
    out.depthOfFieldFocalDistance = lens.focalDistance;
    out.depthOfFieldFocalRegionBits = platform::BitCast<uint32>(lens.focalRegion);
    out.depthOfFieldNearTransitionBits =
        platform::BitCast<uint32>(math::Max(lens.nearTransitionRegion, MinDepthOfFieldTransition));
    out.lightGridZParams.w = circle.blurRadius;
    out.indirectLightingColorScale = {
        scales.indirect.x, scales.indirect.y, scales.indirect.z,
        math::Max(lens.farTransitionRegion, MinDepthOfFieldTransition)};
    out.precomputedIndirectLightingColorScale = {scales.precomputedDiffuse.x,
                                                 scales.precomputedDiffuse.y,
                                                 scales.precomputedDiffuse.z, circle.radius};
    out.precomputedIndirectSpecularColorScale = {scales.precomputedSpecular.x,
                                                 scales.precomputedSpecular.y,
                                                 scales.precomputedSpecular.z, circle.blurExponent};
    out.stateFrameIndex = static_cast<uint32>(frame);
    out.frameIndexMod8 = static_cast<uint32>(frame % FrameIndexModulus);
    out.postVolumeUserFlags = current.post.userFlags;
}

} // namespace rocks::render
