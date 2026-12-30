#include <Renderer/LensDistortion.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/EditorPickPlan.h>
#include <Renderer/RenderView.h>

// 렌즈 왜곡의 규칙과 식이다(Docs/Design/Renderer 51.7.5절 PP4c).
namespace rocks::render {

namespace {

using platform::PlatformMath;

// 가운데 확대 배율을 재는 자리(화면 가운데에서 떨어진 거리, 화면 좌표 × 출력 픽셀 수)다(UE).
constexpr double MagnificationProbe = 10.0;
constexpr double MaxCenterMagnification = 2.0;

} // namespace

PaniniPoint PaniniProject(PaniniPoint direction, double distance, double vertical) noexcept {
    const double inverseLength = 1.0 / PlatformMath::Sqrt(1.0 + direction.x * direction.x);
    const double sinPhi = direction.x * inverseLength;
    const double tanTheta = direction.y * inverseLength;
    // cos φ = 1 ÷ √(1 + x²)다.
    const double cosPhi = inverseLength;
    const double scale = (distance + 1.0) / (distance + cosPhi);
    return {scale * sinPhi, scale * math::Lerp(tanTheta, tanTheta / cosPhi, vertical)};
}

PaniniPoint PaniniUnproject(PaniniPoint position, double distance, double vertical) noexcept {
    // 투영 중심과 position을 잇는 직선 ax + bz + c = 0이 원통(x² + z² = 1, z < 0)과 만나는 점이다.
    const double a = 1.0 + distance;
    const double b = -position.x;
    const double c = position.x * distance;
    const double quadratic = 1.0 + (b * b) / (a * a);
    const double linear = 2.0 * (b * c) / (a * a);
    const double constant = (c * c) / (a * a) - 1.0;
    const double cosPhi =
        (linear + PlatformMath::Sqrt(linear * linear - 4.0 * quadratic * constant)) /
        (2.0 * quadratic);
    const double sinPhi = PlatformMath::Sqrt(math::Max(1.0 - cosPhi * cosPhi, 0.0));
    const double scale = (distance + 1.0) / (distance + cosPhi);
    const double directionX = (position.x < 0.0 ? -sinPhi : sinPhi) / cosPhi;
    const double tanTheta = position.y / (scale * math::Lerp(1.0, 1.0 / cosPhi, vertical));
    return {directionX, tanTheta * PlatformMath::Sqrt(1.0 + directionX * directionX)};
}

LensDistortionPlan MakeLensDistortionPlan(const ViewLensSettings& settings, double tanHalfFovX,
                                          double tanHalfFovY, IntVec2 outputSize) noexcept {
    LensDistortionPlan plan;
    if (!(settings.paniniDistance > MinPaniniDistance) || outputSize.x <= 0 || outputSize.y <= 0) {
        return plan;
    }

    plan.tanHalfFov[0] = tanHalfFovX;
    plan.tanHalfFov[1] = tanHalfFovY;
    plan.paniniDistance = static_cast<double>(settings.paniniDistance);
    plan.paniniVerticalCompression = static_cast<double>(settings.paniniVerticalCompression);
    if (!math::IsFinite(tanHalfFovX) || !math::IsFinite(tanHalfFovY) || tanHalfFovX <= 0.0 ||
        tanHalfFovY <= 0.0) {
        plan.problem = "the field of view is too wide";
        return plan;
    }

    const PaniniPoint edge =
        PaniniProject({tanHalfFovX, 0.0}, plan.paniniDistance, plan.paniniVerticalCompression);
    plan.screenScale =
        math::Lerp(1.0, tanHalfFovX / edge.x, static_cast<double>(settings.paniniScreenFit));
    const double width = static_cast<double>(outputSize.x);
    const double height = static_cast<double>(outputSize.y);
    const double probeX = MagnificationProbe / width;
    const double probeY = MagnificationProbe / height;
    const PaniniPoint straight = PaniniUnproject(
        {probeX * tanHalfFovX / plan.screenScale, probeY * tanHalfFovY / plan.screenScale},
        plan.paniniDistance, plan.paniniVerticalCompression);
    const double magnification =
        math::Max(probeX * tanHalfFovX / straight.x, probeY * tanHalfFovY / straight.y);
    if (!math::IsFinite(magnification) || magnification >= MaxCenterMagnification) {
        plan.problem = "the projection would magnify the center of the view two times or more";
        return plan;
    }

    // 확대하지 않는 투영은 화면 끝을 채우지 못한다(UE도 하지 않는다).
    if (magnification <= 1.0) {
        return plan;
    }

    const double fraction = static_cast<double>(settings.distortionLutPercentage) / 100.0;
    plan.lutSize = IntVec2(math::Max(static_cast<int32>(fraction * width + 0.5), 1),
                           math::Max(static_cast<int32>(fraction * height + 0.5), 1));
    plan.centerMagnification = magnification;
    plan.enabled = true;
    return plan;
}

LensDistortionPlan MakeLensDistortionPlan(const RenderView& view) noexcept {
    if (!view.postProcessing || !view.lensDistortion ||
        view.projection != ViewProjection::Perspective) {
        return LensDistortionPlan{};
    }

    return MakeLensDistortionPlan(view.lensSettings, view.tanHalfFov[0], view.tanHalfFov[1],
                                  EditorPickOutputSize(view));
}

bool SameLensDistortion(const LensDistortionPlan& left, const LensDistortionPlan& right) noexcept {
    if (left.enabled != right.enabled || !left.enabled) {
        return left.enabled == right.enabled;
    }

    return left.tanHalfFov[0] == right.tanHalfFov[0] && left.tanHalfFov[1] == right.tanHalfFov[1] &&
           left.paniniDistance == right.paniniDistance &&
           left.paniniVerticalCompression == right.paniniVerticalCompression &&
           left.screenScale == right.screenScale;
}

bool DistortsLensInUpscaler(const LensDistortionUses& uses) noexcept {
    return uses.upscalerDistorts && uses.setting && !uses.selectionOutline &&
           !uses.simpleElements && !uses.sceneVisualization && !uses.sceneMaterials;
}

float LensDistortionResolutionScale(const ViewLensSettings& settings, double tanHalfFovX,
                                    double tanHalfFovY, IntVec2 outputSize) noexcept {
    if (!(settings.distortionAffectsScreenPercentage > 0.0f)) {
        return 1.0f;
    }

    const LensDistortionPlan plan =
        MakeLensDistortionPlan(settings, tanHalfFovX, tanHalfFovY, outputSize);
    return static_cast<float>(
        math::Lerp(1.0, plan.centerMagnification,
                   static_cast<double>(settings.distortionAffectsScreenPercentage)));
}

PaniniPoint DistortScreenUv(const LensDistortionPlan& plan, PaniniPoint uv) noexcept {
    const PaniniPoint projected = PaniniProject(
        {(uv.x * 2.0 - 1.0) * plan.tanHalfFov[0], (uv.y * 2.0 - 1.0) * plan.tanHalfFov[1]},
        plan.paniniDistance, plan.paniniVerticalCompression);
    return {projected.x / plan.tanHalfFov[0] * plan.screenScale * 0.5 + 0.5,
            projected.y / plan.tanHalfFov[1] * plan.screenScale * 0.5 + 0.5};
}

PaniniPoint UndistortScreenUv(const LensDistortionPlan& plan, PaniniPoint uv) noexcept {
    const PaniniPoint straight =
        PaniniUnproject({(uv.x * 2.0 - 1.0) * plan.tanHalfFov[0] / plan.screenScale,
                         (uv.y * 2.0 - 1.0) * plan.tanHalfFov[1] / plan.screenScale},
                        plan.paniniDistance, plan.paniniVerticalCompression);
    return {straight.x / plan.tanHalfFov[0] * 0.5 + 0.5,
            straight.y / plan.tanHalfFov[1] * 0.5 + 0.5};
}

} // namespace rocks::render
