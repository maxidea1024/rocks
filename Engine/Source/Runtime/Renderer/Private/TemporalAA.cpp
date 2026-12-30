#include <Renderer/TemporalAA.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostUpscale.h>

// TAA·TAAU의 CPU 몫이다(Docs/Design/Renderer 29.9절 RS6d).
namespace rocks::render {

namespace {

// jitter 칸에 들어가는 clip 배율(픽셀 → NDC 2 ÷ 크기)이다.
constexpr double TemporalJitterClipScale = 2.0;

double TemporalDot3(const Mat4d& left, const Mat4d& right, int column) noexcept {
    double sum = 0.0;
    for (int row = 0; row < 3; ++row) {
        sum += left.At(row, column) * right.At(row, column);
    }

    return sum;
}

} // namespace

uint32 TemporalSampleCount(bool upsampling, double fractionX) noexcept {
    if (!upsampling || !(fractionX > 0.0)) {
        return TemporalAABaseSampleCount;
    }

    // UE FMath::RoundToInt(float(8) * FMath::Max(1.f, 1.f / (f * f))) — float 식 그대로다.
    const float fraction = static_cast<float>(fractionX);
    const float scale = 1.0f / (fraction * fraction);
    const float samples =
        static_cast<float>(TemporalAABaseSampleCount) * (scale > 1.0f ? scale : 1.0f);
    return static_cast<uint32>(math::Floor(samples + 0.5f));
}

uint32 NextTemporalSampleIndex(uint32 previous, uint32 count, bool reset) noexcept {
    const uint32 next = previous + 1;
    return reset || next >= count ? 0u : next;
}

Vec2d TemporalJitterPixels(uint32 index, bool upsampling, bool perspective) noexcept {
    const double u1 = PostHalton(index + 1, TemporalJitterHaltonBaseX);
    const double u2 = PostHalton(index + 1, TemporalJitterHaltonBaseY);
    if (upsampling) {
        return Vec2d(u1 - 0.5, u2 - 0.5);
    }

    if (!perspective) {
        return Vec2d(0.0, 0.0);
    }

    // UE Gaussian 매핑(창 반지름 0.5 안으로 자른 정규 분포 — SceneVisibility.cpp:5407–5433).
    const double inWindow =
        platform::PlatformMath::Exp(-0.5 * (TemporalJitterOutWindow / TemporalJitterSigma) *
                                    (TemporalJitterOutWindow / TemporalJitterSigma));
    const double theta = 2.0 * math::Pi<double> * u2;
    const double radius =
        TemporalJitterSigma *
        math::Sqrt(-2.0 * platform::PlatformMath::Log((1.0 - u1) * inWindow + u1));
    return Vec2d(radius * math::Cos(theta), radius * math::Sin(theta));
}

Result<void> ApplyTemporalJitter(RenderView& view, Vec2d jitterPixels, uint32 index,
                                 uint32 count) noexcept {
    Mat4d viewToClip = view.viewToClipNoJitter;
    const int row = view.projection == ViewProjection::Perspective ? 2 : 3;
    viewToClip.At(row, 0) +=
        TemporalJitterClipScale * jitterPixels.x / static_cast<double>(view.renderSize.x);
    viewToClip.At(row, 1) -=
        TemporalJitterClipScale * jitterPixels.y / static_cast<double>(view.renderSize.y);
    const Mat4d translatedWorldToClip = view.translatedWorldToView * viewToClip;
    auto clipToView = viewToClip.TryInverse();
    auto clipToTranslatedWorld = translatedWorldToClip.TryInverse();
    if (!clipToView || !clipToTranslatedWorld) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    view.viewToClip = viewToClip;
    view.clipToView = clipToView.Value();
    view.translatedWorldToClip = translatedWorldToClip;
    view.clipToTranslatedWorld = clipToTranslatedWorld.Value();
    view.temporalJitter =
        Vec2(static_cast<float>(jitterPixels.x), static_cast<float>(jitterPixels.y));
    view.temporalSampleIndex = index;
    view.temporalSampleCount = count;
    return Result<void>::Success();
}

Mat4d ComputeClipToPrevClip(const RenderView& current, const RenderView& previous) noexcept {
    const Mat4d delta = Mat4d::Translation(current.cameraLocation - previous.cameraLocation);
    return current.clipToTranslatedWorldNoJitter * delta * previous.translatedWorldToClipNoJitter;
}

bool IsLargeCameraMovement(const RenderView& current, const RenderView& previous) noexcept {
    return IsLargeCameraMovement(current.translatedWorldToView, current.cameraLocation,
                                 previous.translatedWorldToView, previous.cameraLocation,
                                 LargeCameraRotationDegrees, LargeCameraTranslation);
}

bool IsLargeCameraMovement(const Mat4d& currentWorldToView, const Vec3d& currentLocation,
                           const Mat4d& previousWorldToView, const Vec3d& previousLocation,
                           double rotationDegrees, double translation) noexcept {
    const double threshold = math::Cos(math::DegreesToRadians(rotationDegrees));
    for (int column = 0; column < 3; ++column) {
        if (TemporalDot3(currentWorldToView, previousWorldToView, column) < threshold) {
            return true;
        }
    }

    const Vec3d distance = currentLocation - previousLocation;
    return distance.LengthSquared() > translation * translation;
}

void TemporalPlusWeights(Vec2d jitterPixels, double (&out)[TemporalPlusSampleCount]) noexcept {
    // UE는 9개 합으로 먼저 나누지만 + 다섯의 합으로 다시 나누므로 결과는 같다.
    constexpr int32 offsets[TemporalPlusSampleCount][2] = {
        {0, -1}, {-1, 0}, {0, 0}, {1, 0}, {0, 1}};
    double total = 0.0;
    for (uint32 index = 0; index < TemporalPlusSampleCount; ++index) {
        const double dx = static_cast<double>(offsets[index][0]) - jitterPixels.x;
        const double dy = static_cast<double>(offsets[index][1]) - jitterPixels.y;
        out[index] = platform::PlatformMath::Exp(-TemporalMainGaussianScale * (dx * dx + dy * dy));
        total += out[index];
    }

    for (double& weight : out) {
        weight /= total;
    }
}

double TemporalMaterialMipBias(double fraction) noexcept {
    const double log2 = platform::PlatformMath::Log2(fraction);
    double bias = -(-log2 > 0.0 ? -log2 : 0.0) + ViewTextureMipBiasOffset;
    bias = math::Clamp(math::Max(bias, ViewTextureMipBiasMin), -ViewTextureMipBiasRange,
                       ViewTextureMipBiasRange);
    const double step = ViewTextureMipBiasRange * 2.0 / ViewTextureMipBiasQuantization;
    return math::Ceil(bias / step) * step;
}

} // namespace rocks::render
