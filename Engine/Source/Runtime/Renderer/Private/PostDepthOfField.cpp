#include <Renderer/PostDepthOfField.h>

#include "PostMath.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// DOF의 켜는 조건·렌즈 모델·조리개 모델·pass 계획이다(Docs/Design/Renderer 51.5절 PP2).
namespace rocks::render {

namespace {

using platform::PlatformMath;
using post_math::DivideRoundUp;
using post_math::Inside;
using post_math::Within;

constexpr float LensMillimetersToCentimeters = 0.1f;
constexpr float KilometersToCentimeters = 100000.0f;
constexpr float ReferenceWidth = 1920.0f;
constexpr float MinSqueeze = 0.1f;
constexpr float MaxSqueeze = 10.0f;
constexpr int32 MinBladeCount = 4;
constexpr int32 MaxBladeCount = 16;
// gather pass를 만드는 최소 흐림 반경(gather 픽셀 — UE kMinimalAbsGatherPassCocRadius)이다.
// 불투명도가 반경 1에서 2까지 올라가므로 이보다 작은 흐림은 보이지 않는다.
constexpr float MinGatherRadius = 1.0f;
// 전체 해상도 픽셀 → half 해상도 픽셀(최소 흐림 설정의 단위 변환)이다.
constexpr float FullResolutionToHalf = 0.5f;
// 배경 흩뿌리기가 gather의 가림을 비교하는 합성 방식이다(scatter.background_compositing).
constexpr int32 ScatterCompositingOcclusion = 2;
constexpr float MaxPetzvalStrength = 10.0f;
constexpr float MaxPetzvalFalloff = 100.0f;
constexpr float MaxMatteBoxPitch = 90.0f;
// Petzval만 켠 view의 통 반경(cm)이다. 어떤 조리개도 가리지 않는다.
constexpr float OpenBarrelRadius = 1000.0f;

int32 CeilToInt(float value) noexcept {
    return static_cast<int32>(PlatformMath::Ceil(value));
}

// 거리 흐림의 절반 거리(km)와 반경(1920 폭 픽셀)에 CVar 보정을 건다(UE SceneView.cpp
// EndFinalPostprocessSettings). width는 화면 비율 적용 전의 출력 폭이다.
void ResolveDepthBlur(const RenderView& view, float& amount, float& radius) noexcept {
    const PostDepthOfFieldSettings& lens = view.post.depthOfField;
    const ViewDepthOfFieldSettings& settings = view.depthOfFieldSettings;
    amount = settings.depthBlurAmount > 0.0f ? lens.depthBlurAmount * settings.depthBlurAmount
                                             : -settings.depthBlurAmount;
    const float over =
        math::Max(static_cast<float>(view.outputSize.x) / ReferenceWidth - 1.0f, 0.0f);
    radius = lens.depthBlurRadius *
             (1.0f + over * (math::Max(settings.depthBlurResolutionScale, 1.0f) - 1.0f));
    radius = settings.depthBlurScale > 0.0f ? radius * settings.depthBlurScale
                                            : -settings.depthBlurScale;
}

// 반경 inFocusRadius까지의 배경 흐림을 없앤다(셰이더 DepthOfFieldOffsetCoc와 같은 식 — UE
// GetCocOffset의 LUT를 반경 32에서 맞춘 곡선 그대로 푼 것이다). 두 반경의 단위는 같기만 하면 된다.
float OffsetCocRadius(float circle, float inFocusRadius) noexcept {
    constexpr float Steepness = 15.3284f;
    constexpr float Power = 7.12095f;
    constexpr float MaxRatio = 9.0f;
    if (inFocusRadius < 0.0f) {
        return circle;
    }

    const float ratio = math::Clamp(circle / math::Max(inFocusRadius, 1.0e-20f), 1.0f, MaxRatio);
    const float kept =
        PlatformMath::Pow(1.0f + PlatformMath::Exp(Steepness * (1.0f - ratio)), -Power);
    return math::Max(circle - (1.0f - kept) * inFocusRadius, 0.0f);
}

// 가시화 표시를 뺀 DOF의 켜는 조건이다.
bool DepthOfFieldConfigured(const RenderView& view) noexcept {
    const PostDepthOfFieldSettings& lens = view.post.depthOfField;
    return view.depthOfField && view.depthOfFieldSettings.quality > 0 && lens.enabled &&
           (lens.focalDistance > 0.0f || lens.depthBlurRadius > 0.0f) && view.lighting &&
           view.postProcessing && view.projection == ViewProjection::Perspective;
}

bool FiniteLensEffects(const PostDepthOfFieldSettings& lens) noexcept {
    bool finite = math::IsFinite(lens.petzvalBokeh) && math::IsFinite(lens.petzvalBokehFalloff) &&
                  math::IsFinite(lens.petzvalExclusionBoxExtents[0]) &&
                  math::IsFinite(lens.petzvalExclusionBoxExtents[1]) &&
                  math::IsFinite(lens.petzvalExclusionBoxRadius);
    for (const PostMatteBoxFlag& flag : lens.matteBoxFlags) {
        finite = finite && math::IsFinite(flag.pitch) && math::IsFinite(flag.roll) &&
                 math::IsFinite(flag.length);
    }

    return finite;
}

} // namespace

const char* ValidateDepthOfFieldSettings(const ViewDepthOfFieldSettings& settings,
                                         const PostDepthOfFieldSettings& lens) noexcept {
    const ViewDepthOfFieldSettings& s = settings;
    if (!Within(s.quality, 0, MaxDepthOfFieldQuality) || !math::IsFinite(s.depthBlurAmount) ||
        !math::IsFinite(s.depthBlurScale) || !math::IsFinite(s.depthBlurResolutionScale)) {
        return "depth of field quality or depth blur correction is out of range";
    }

    if (!Within(s.gatherResolutionDivisor, 1, MaxDepthOfFieldResolutionDivisor) ||
        !Within(s.gatherAccumulatorQuality, 0, MaxDepthOfFieldAccumulatorQuality) ||
        !math::IsFinite(s.gatherDistinctionLimit) ||
        !Within(s.gatherPostfilterMethod, 0, MaxDepthOfFieldPostfilterMethod) ||
        !Within(s.gatherRingCount, MinDepthOfFieldRingCount, MaxDepthOfFieldRingCount) ||
        !Within(s.gatherMaxMipCount, 1, MaxDepthOfFieldMipCount)) {
        return "depth of field gather settings are out of range";
    }

    if (!Within(s.scatterForegroundCompositing, 0, MaxDepthOfFieldForegroundCompositing) ||
        !Within(s.scatterBackgroundCompositing, 0, MaxDepthOfFieldBackgroundCompositing) ||
        !Inside(s.scatterMinCocRadius, MinDepthOfFieldScatterCocRadius,
                MaxDepthOfFieldScatterCocRadius) ||
        !Inside(s.scatterMaxSpriteRatio, 0.0f, 1.0f) ||
        !math::IsFinite(s.scatterNeighborCompareMaxColor)) {
        return "depth of field scatter settings are out of range";
    }

    if (!Within(s.recombineQuality, 0, MaxDepthOfFieldRecombineQuality) ||
        !math::IsFinite(s.recombineMinFullresBlurRadius) || !Within(s.temporalAAQuality, 0, 1) ||
        !Inside(s.temporalAACocBilateralFilterStrength, 0.0f, 1.0f) ||
        !math::IsFinite(s.slightOutOfFocusHistoryRejectionBoost) ||
        !Inside(s.maxForegroundRadius, 0.0f, 1.0f) || !Inside(s.maxBackgroundRadius, 0.0f, 1.0f)) {
        return "depth of field recombine, temporal or kernel settings are out of range";
    }

    if (!math::IsFinite(lens.focalDistance) || !math::IsFinite(lens.minFstop) ||
        !math::IsFinite(lens.squeezeFactor) || !math::IsFinite(lens.depthBlurAmount) ||
        !math::IsFinite(lens.depthBlurRadius) || !math::IsFinite(lens.barrelRadius) ||
        !math::IsFinite(lens.barrelLength)) {
        return "depth of field lens values are not finite";
    }

    if (!FiniteLensEffects(lens)) {
        return "depth of field petzval or matte box values are not finite";
    }

    if (!(lens.sensorWidth > 0.0f) || !math::IsFinite(lens.sensorWidth) ||
        !(lens.aspectRatioScalar > 0.0f) || !math::IsFinite(lens.aspectRatioScalar)) {
        return "depth of field sensor width or aspect ratio scalar is not positive";
    }

    return nullptr;
}

bool DepthOfFieldEnabled(const RenderView& view) noexcept {
    return !view.visualizeDepthOfField && DepthOfFieldConfigured(view) &&
           !ReferenceDepthOfFieldEnabled(view);
}

bool ReferenceDepthOfFieldEnabled(const RenderView& view) noexcept {
    return view.pathTraced && view.post.pathTracing.referenceDepthOfField &&
           !view.visualizeDepthOfField && DepthOfFieldConfigured(view) &&
           view.post.depthOfField.focalDistance > 0.0f && view.post.cameraFstop > 0.0f;
}

bool DepthOfFieldVisualized(const RenderView& view) noexcept {
    return view.visualizeDepthOfField && DepthOfFieldConfigured(view);
}

DepthOfFieldCocModel MakeDepthOfFieldCocModel(const RenderView& view) noexcept {
    const PostDepthOfFieldSettings& lens = view.post.depthOfField;
    const ViewDepthOfFieldSettings& settings = view.depthOfFieldSettings;
    DepthOfFieldCocModel model;
    model.fstop = view.post.cameraFstop;
    model.focusDistance = lens.focalDistance;
    model.squeeze = math::Clamp(lens.squeezeFactor, MinSqueeze, MaxSqueeze);
    model.renderAspect = static_cast<float>(view.outputSize.x) /
                         static_cast<float>(math::Max(view.outputSize.y, 1)) *
                         lens.aspectRatioScalar;
    model.sensorWidth = lens.sensorWidth * LensMillimetersToCentimeters;
    model.sensorHeight = model.sensorWidth / (model.renderAspect / model.squeeze);
    model.focalLength = 0.5f * model.sensorHeight * static_cast<float>(view.invTanHalfFov[1]);
    const bool hasAperture = model.fstop > 0.0f;
    const float aperture = hasAperture ? model.focalLength / model.fstop : 0.0f;
    model.barrelRadius = math::Max(lens.barrelRadius, aperture * 0.5f + 0.5f);
    model.barrelLength = lens.barrelLength;

    model.minForegroundRadius = -settings.maxForegroundRadius;
    model.maxBackgroundRadius = settings.maxBackgroundRadius;

    float blurAmount = 0.0f;
    float blurRadius = 0.0f;
    ResolveDepthBlur(view, blurAmount, blurRadius);
    if (blurAmount > 0.0f && blurRadius > 0.0f) {
        // 설정 반경은 half 해상도 픽셀이다(UE Circle DOF가 half에서 계산했다).
        model.depthBlurRadius = blurRadius / ReferenceWidth * 2.0f;
        model.depthBlurExponent = 1.0f / (blurAmount * KilometersToCentimeters);
    }

    const float lensToFocus = model.focusDistance - model.focalLength;
    if (!hasAperture || !(model.focusDistance > 0.0f) || lensToFocus == 0.0f) {
        model.minForegroundRadius = 0.0f;
        return model;
    }

    // 무한 배경의 흐림 원 지름(센서 위 cm): f² ÷ (N × (d − f)).
    const float diameter = model.focalLength * model.focalLength / (model.fstop * lensToFocus);
    const float uncroppedVertical = diameter * 0.5f / model.sensorHeight;
    const float desqueezedAspect = model.sensorWidth / model.sensorHeight * model.squeeze;
    const float vertical =
        uncroppedVertical * math::Max(model.renderAspect / desqueezedAspect, 1.0f);
    model.infinityRadius = vertical / model.renderAspect;
    if (view.depthOfFieldInFocusDistance > 0.0f) {
        const float nearness = model.focusDistance / view.depthOfFieldInFocusDistance;
        model.inFocusRadius = math::Max(model.infinityRadius * (1.0f - nearness), 0.0f);
    }

    return model;
}

CircleDepthOfField MakeCircleDepthOfField(const RenderView& view) noexcept {
    const PostDepthOfFieldSettings& lens = view.post.depthOfField;
    CircleDepthOfField circle;
    if (!view.depthOfField || view.depthOfFieldSettings.quality <= 0 || !lens.enabled ||
        !(lens.focalDistance > 0.0f) || ReferenceDepthOfFieldEnabled(view)) {
        return circle;
    }

    // 렌즈 길이는 mm다. 무한 배경의 흐림 원 지름은 f² ÷ (N × (d − f))이고, 화면 픽셀로 바꿔 half
    // 해상도 반경(÷ 4)으로 둔다.
    const float width = static_cast<float>(view.renderSize.x);
    const float focalLength = 0.5f * lens.sensorWidth * static_cast<float>(view.invTanHalfFov[0]);
    const float focalDistance = lens.focalDistance / LensMillimetersToCentimeters;
    const float denominator = view.post.cameraFstop * (focalDistance - focalLength);
    if (denominator != 0.0f && lens.sensorWidth > 0.0f) {
        circle.radius = focalLength * focalLength / denominator * width / lens.sensorWidth * 0.25f;
    }

    float blurAmount = 0.0f;
    float blurRadius = 0.0f;
    ResolveDepthBlur(view, blurAmount, blurRadius);
    if (blurAmount > 0.0f) {
        circle.blurExponent = 1.0f / (blurAmount * KilometersToCentimeters);
        circle.blurRadius = blurRadius * width / ReferenceWidth;
    }

    return circle;
}

float DepthOfFieldCocRadius(const DepthOfFieldCocModel& model, float depth, float basis) noexcept {
    const float circle = OffsetCocRadius(
        (depth - model.focusDistance) / depth * model.infinityRadius, model.inFocusRadius);
    const float blur =
        (1.0f - PlatformMath::Pow(2.0f, -depth * model.depthBlurExponent)) * model.depthBlurRadius;
    float radius = math::Max(math::Abs(circle), blur);
    if (circle < 0.0f) {
        radius = -radius;
    }

    return basis * math::Clamp(radius, model.minForegroundRadius, model.maxBackgroundRadius);
}

float DepthOfFieldMaxBackgroundRadius(const DepthOfFieldCocModel& model, float basis) noexcept {
    const float circle = OffsetCocRadius(model.infinityRadius, model.inFocusRadius);
    return math::Min(math::Max(circle, model.depthBlurRadius), model.maxBackgroundRadius) * basis;
}

float DepthOfFieldMinForegroundRadius(const DepthOfFieldCocModel& model, float nearPlane,
                                      float basis) noexcept {
    return DepthOfFieldCocRadius(model, nearPlane, basis);
}

DepthOfFieldPetzvalModel
MakeDepthOfFieldPetzvalModel(const PostDepthOfFieldSettings& lens) noexcept {
    DepthOfFieldPetzvalModel model;
    model.strength = math::Clamp(lens.petzvalBokeh, -MaxPetzvalStrength, MaxPetzvalStrength);
    model.falloff = math::Clamp(lens.petzvalBokehFalloff, 0.0f, MaxPetzvalFalloff);
    model.boxExtents[0] = math::Max(lens.petzvalExclusionBoxExtents[0], 0.0f);
    model.boxExtents[1] = math::Max(lens.petzvalExclusionBoxExtents[1], 0.0f);
    model.boxRadius = math::Clamp(lens.petzvalExclusionBoxRadius, 0.0f, 1.0f) *
                      math::Min(model.boxExtents[0], model.boxExtents[1]);
    return model;
}

DepthOfFieldVignetteModel MakeDepthOfFieldVignetteModel(const PostDepthOfFieldSettings& lens,
                                                        const DepthOfFieldCocModel& model,
                                                        float basis) noexcept {
    DepthOfFieldVignetteModel vignette;
    vignette.barrelRadius = OpenBarrelRadius;
    bool hasFlags = false;
    for (const PostMatteBoxFlag& flag : lens.matteBoxFlags) {
        hasFlags |= flag.length > 0.0f;
    }

    if (!hasFlags && !(model.barrelLength > 0.0f)) {
        return vignette;
    }

    vignette.active = true;
    vignette.barrelRadius = model.barrelRadius;
    vignette.barrelLength = math::Max(model.barrelLength, 0.0f);
    // 센서에서 렌즈까지의 거리다(얇은 렌즈 식). 초점이 없으면 무한에 맞춘 렌즈다.
    const float imageDistance =
        model.focusDistance > model.focalLength
            ? model.focalLength * model.focusDistance / (model.focusDistance - model.focalLength)
            : model.focalLength;
    vignette.slope[0] = model.sensorWidth * 0.5f / imageDistance;
    vignette.slope[1] = model.sensorHeight * 0.5f / imageDistance;
    // 깊이 d의 점과 조리개를 잇는 빛다발은 통 끝에서 1 − 길이 ÷ d배로 좁아진다. 1 ÷ d는 CoC 반경의
    // 일차식이다.
    vignette.apertureBase = model.fstop > 0.0f ? model.focalLength / model.fstop * 0.5f : 0.0f;
    const float infinity = model.infinityRadius * basis;
    if (model.focusDistance > 0.0f && infinity > 0.0f) {
        const float reach = vignette.barrelLength / model.focusDistance;
        vignette.apertureSlope = vignette.apertureBase * reach / infinity;
        vignette.apertureBase *= 1.0f - reach;
    }

    for (uint32 index = 0; index < PostDepthOfFieldSettings::MaxMatteBoxFlags; ++index) {
        const PostMatteBoxFlag& flag = lens.matteBoxFlags[index];
        if (!(flag.length > 0.0f)) {
            continue;
        }

        const float pitch =
            math::DegreesToRadians(math::Clamp(flag.pitch, -MaxMatteBoxPitch, MaxMatteBoxPitch));
        const float roll = math::DegreesToRadians(flag.roll);
        // 판의 바깥쪽 끝이 축에서 떨어진 거리와, 모든 값에 곱하는 기울기(판이 축에 수직이면 0)다.
        const float lean = math::Cos(pitch);
        const float edge = model.barrelRadius + math::Sin(pitch) * flag.length;
        DepthOfFieldVignetteModel::Flag& out = vignette.flags[index];
        out.direction[0] = math::Cos(roll) * lean;
        out.direction[1] = math::Sin(roll) * lean;
        out.limit = edge * lean;
        out.rise = flag.length * lean;
    }

    return vignette;
}

DepthOfFieldBokehModel MakeDepthOfFieldBokehModel(const PostDepthOfFieldSettings& lens,
                                                  float fstop) noexcept {
    constexpr float Pi = math::Pi<float>;
    DepthOfFieldBokehModel model;
    model.squeeze = math::Clamp(lens.squeezeFactor, MinSqueeze, MaxSqueeze);
    const float minFstop = math::Max(lens.minFstop, 0.0f);
    if (fstop <= minFstop) {
        return model;
    }

    // 외접원 반경 1인 정다각형의 한 날이 덮는 반각과 그 삼각형 넓이다.
    model.bladeCount = math::Clamp(lens.bladeCount, MinBladeCount, MaxBladeCount);
    const float count = static_cast<float>(model.bladeCount);
    const float coverage = Pi / count;
    const float triangle = math::Cos(coverage) * math::Sin(coverage);
    if (minFstop == 0.0f) {
        model.shape = DepthOfFieldBokehShape::StraightBlades;
        model.radiusToCircumscribed = 1.0f / math::Sqrt(count * triangle / Pi);
        model.radiusToIncircle = model.radiusToCircumscribed * math::Cos(coverage);
        return model;
    }

    model.shape = DepthOfFieldBokehShape::RoundedBlades;
    // 날 원의 반경(외접원 1 기준), 날에서 보이는 반각, 날 원 중심이 bokeh 중심에서 떨어진 거리다.
    const float blade = fstop / minFstop;
    const float visible = math::Asin(math::Sin(coverage) / blade);
    const float offset = blade * math::Cos(visible) - math::Cos(coverage);
    // 곧은 날 다각형 위에 둥근 날이 더하는 활꼴 넓이다.
    const float segment =
        blade * blade * visible - blade * blade * math::Cos(visible) * math::Sin(visible);
    const float upscale = math::Sqrt(Pi / (count * (triangle + segment)));
    const float pivotX = 0.5f * (blade - 1.0f);
    const float pivotY = math::Sqrt(blade * blade - pivotX * pivotX);
    model.rotation = math::Atan2(pivotX, pivotY);
    model.bladeRadius = upscale * blade;
    model.bladeCenterOffset = upscale * offset;
    model.radiusToCircumscribed = upscale;
    model.radiusToIncircle = upscale * (blade - offset);
    return model;
}

DepthOfFieldDilatePlan PlanDepthOfFieldDilate(float maxRadius, int32 ringCount) noexcept {
    // gather 커널 중심의 무작위 이동이 더하는 오차다.
    const float error = 1.0f + 1.0f / (static_cast<float>(ringCount) + 0.5f);
    const int32 target =
        math::Max(CeilToInt(maxRadius * error / static_cast<float>(DepthOfFieldTileSize)), 1);
    DepthOfFieldDilatePlan plan;
    int32 covered = math::Min(target, MaxDepthOfFieldDilateRadius);
    plan.radius[0] = covered;
    plan.multiplier[0] = 1;
    plan.count = 1;
    for (int32 pass = 1; pass < 3 && covered < target; ++pass) {
        // 타일을 건너뛰지 않는 가장 큰 간격이다.
        const int32 widest = covered + 1;
        plan.radius[pass] = math::Min(target / widest, MaxDepthOfFieldDilateRadius);
        // 간격은 UE처럼 늘 두 번째 pass의 반경으로 나눈다.
        const int32 ideal = DivideRoundUp(target - covered, plan.radius[1]);
        plan.multiplier[pass] = math::Min(ideal, widest);
        covered += plan.radius[pass] * plan.multiplier[pass];
        ++plan.count;
    }

    return plan;
}

IntVec2 DepthOfFieldPlan::ReducedSize() const noexcept {
    const int32 multiple = math::Max(1 << (mipCount - 1), DepthOfFieldTileSize);
    const IntVec2 blocks = DivideRoundUp(preprocessSize, multiple);
    return IntVec2(blocks.x * multiple, blocks.y * multiple);
}

IntVec2 DepthOfFieldPlan::TileCount() const noexcept {
    return DivideRoundUp(gatherSize, DepthOfFieldTileSize);
}

DepthOfFieldPlan PlanDepthOfField(const RenderView& view,
                                  const DepthOfFieldCocModel& model) noexcept {
    const ViewDepthOfFieldSettings& settings = view.depthOfFieldSettings;
    DepthOfFieldPlan plan;
    plan.alpha = view.post.propagateAlpha;
    plan.divisor = settings.gatherResolutionDivisor >= 2 ? 2 : 1;
    plan.fullSize = view.renderSize;
    plan.gatherSize = DivideRoundUp(view.renderSize, plan.divisor);
    plan.temporal = view.temporalAA;
    plan.temporalUpsampling = view.temporalAA && view.temporalUpsampling;
    plan.preprocessViewSize = plan.temporalUpsampling ? view.outputSize : view.renderSize;
    plan.preprocessSize = DivideRoundUp(plan.preprocessViewSize, plan.divisor);
    plan.gatherBasis = static_cast<float>(plan.gatherSize.x);
    plan.encodedBasis = static_cast<float>(plan.preprocessSize.x);
    plan.maxBackgroundRadius = DepthOfFieldMaxBackgroundRadius(model, plan.gatherBasis);
    // 초점이 맞은 배경을 둔 view는 전경 흐림이 없다.
    plan.maxForegroundRadius =
        model.inFocusRadius >= 0.0f
            ? 0.0f
            : math::Abs(DepthOfFieldMinForegroundRadius(model, static_cast<float>(view.nearPlane),
                                                        plan.gatherBasis));
    plan.maxRadius = math::Max(plan.maxBackgroundRadius, plan.maxForegroundRadius);
    plan.ringCount =
        math::Clamp(settings.gatherRingCount, MinDepthOfFieldRingCount, MaxDepthOfFieldRingCount);
    plan.recombineQuality =
        math::Clamp(settings.recombineQuality, 0, MaxDepthOfFieldRecombineQuality);
    const bool slightOutOfFocus = plan.recombineQuality > 0;
    const float required = slightOutOfFocus
                               ? settings.recombineMinFullresBlurRadius * FullResolutionToHalf
                               : MinGatherRadius;
    // 최소 흐림 설정이 0 이하여도 흐림이 전혀 없으면 pass를 만들지 않는다.
    plan.enabled = plan.maxRadius > 0.0f && plan.maxRadius >= required;
    if (!plan.enabled) {
        return plan;
    }

    plan.gatherForeground = plan.maxForegroundRadius > MinGatherRadius;
    plan.gatherBackground = plan.maxBackgroundRadius > MinGatherRadius;
    const float minScatter =
        math::Max(settings.scatterMinCocRadius, MinDepthOfFieldScatterCocRadius);
    const bool scatters = settings.scatterMaxSpriteRatio > 0.0f;
    plan.scatterForeground = scatters && settings.scatterForegroundCompositing != 0 &&
                             plan.maxForegroundRadius > minScatter;
    plan.scatterBackground = scatters && settings.scatterBackgroundCompositing != 0 &&
                             plan.maxBackgroundRadius > minScatter;
    // 전경이 없으면 메울 구멍도 없다(UE는 pass를 만들고 타일마다 건너뛴다).
    plan.gatherHoleFilling = slightOutOfFocus && plan.gatherForeground;
    plan.gatherSlightOutOfFocus = slightOutOfFocus;
    plan.foregroundKind = settings.gatherAccumulatorQuality == 0
                              ? DepthOfFieldGatherKind::ForegroundLow
                              : DepthOfFieldGatherKind::Foreground;
    if (plan.scatterBackground &&
        settings.scatterBackgroundCompositing == ScatterCompositingOcclusion) {
        plan.backgroundKind = settings.gatherAccumulatorQuality == MaxDepthOfFieldAccumulatorQuality
                                  ? DepthOfFieldGatherKind::BackgroundCinematic
                                  : DepthOfFieldGatherKind::Background;
    }

    plan.postfilter = static_cast<DepthOfFieldPostfilter>(
        math::Clamp(settings.gatherPostfilterMethod, 0, MaxDepthOfFieldPostfilterMethod));
    plan.gatherBokeh = settings.gatherBokeh && (plan.gatherForeground || plan.gatherBackground);
    plan.scatterBokeh = settings.scatterBokeh && (plan.scatterForeground || plan.scatterBackground);
    plan.recombineBokeh = settings.recombineBokeh && slightOutOfFocus;
    plan.petzval = MakeDepthOfFieldPetzvalModel(view.post.depthOfField);
    plan.vignette = MakeDepthOfFieldVignetteModel(view.post.depthOfField, model, plan.gatherBasis);
    plan.scatterLens = settings.gatherAccumulatorQuality != 0 &&
                       (plan.scatterForeground || plan.scatterBackground) &&
                       (plan.petzval.Active() || plan.vignette.active);
    if (plan.divisor == 1) {
        plan.setupOutput = DepthOfFieldSetupOutput::Full;
    } else {
        plan.setupOutput = slightOutOfFocus && !plan.alpha ? DepthOfFieldSetupOutput::FullAndHalf
                                                           : DepthOfFieldSetupOutput::Half;
    }

    // mip k는 커널 고리 간격이 2^k 픽셀일 때 쓴다. 낮은 품질 누적은 한 단 더 흐린 입력을 읽는다.
    const float ringSpacing = plan.maxRadius * 0.5f / static_cast<float>(plan.ringCount);
    const int32 levels = CeilToInt(PlatformMath::Log2(ringSpacing)) +
                         (settings.gatherAccumulatorQuality == 0 ? 1 : 0);
    plan.mipCount = math::Clamp(levels, 1, settings.gatherMaxMipCount);
    plan.dilate = PlanDepthOfFieldDilate(plan.maxRadius, plan.ringCount);
    return plan;
}

} // namespace rocks::render
