#include <Renderer/VirtualShadowDetail.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Shared/VirtualShadowLayout.h>

namespace rocks::render {

using namespace virtual_shadow_layout;

namespace {

// 이보다 작은 값의 로그는 이 값의 로그로 한다. 0에서 무한대가 나오지 않게 한다(단계와 mip의
// 범위에서는 어차피 잘린다).
constexpr double MinLogInput = 1.0e-9;

// 끄는 거리보다 이만큼 성긴 단계부터 WPO 없이 그린다(UE
// r.Shadow.Virtual.Clipmap.WPODisableDistance.LodBias의 3).
constexpr double WorldOffsetLevels = -3.0;

double ClampedLog2(double value) noexcept {
    return platform::PlatformMath::Log2(math::Max(value, MinLogInput));
}

double Width(const RenderView& view) noexcept {
    return math::Max(static_cast<double>(view.renderSize.x), 1.0);
}

} // namespace

double VirtualShadowSettingBias(const VirtualShadowResolutionBias& bias, double movement,
                                float shadowResolutionScale) noexcept {
    const double alpha = math::Clamp(movement, 0.0, 1.0);
    const double still = static_cast<double>(bias.still);
    const double moving = math::Max(still, static_cast<double>(bias.moving));
    return math::Lerp(still, moving, alpha) - ClampedLog2(shadowResolutionScale);
}

double VirtualShadowScreenBias(const RenderView& view) noexcept {
    return ClampedLog2(0.5 / view.viewToClipNoJitter.At(0, 0) * VirtualShadowMapTexels /
                       Width(view));
}

double VirtualShadowClipmapBias(double settingBias, double screenBias, double poolBias) noexcept {
    return math::Max(settingBias + screenBias, 0.0) + math::Max(poolBias, 0.0);
}

int32 VirtualShadowWorldOffsetShift(double bias) noexcept {
    return math::CeilToInt32(WorldOffsetLevels - bias);
}

double VirtualShadowWorldOffsetRange(int32 level, int32 shift) noexcept {
    return platform::PlatformMath::Pow(4.0, static_cast<double>(level + shift));
}

double VirtualShadowDynamicDepthEnd(const VirtualShadowProjection& projection, const Vec3d& camera,
                                    int32 level, double bias) noexcept {
    const double reach = platform::PlatformMath::Pow(2.0, static_cast<double>(level) + 1.0 - bias);
    return VirtualShadowClipOf(projection, camera + projection.axisZ * reach).z;
}

int32 VirtualShadowClipmapLevelAt(double distance, double bias) noexcept {
    return math::FloorToInt32(ClampedLog2(distance) + bias);
}

int32 VirtualShadowOrthoClipmapLevelAt(double distance, double settingBias, double screenBias,
                                       double poolBias) noexcept {
    return math::Max(math::FloorToInt32(settingBias + screenBias + math::Max(poolBias, 0.0)),
                     VirtualShadowClipmapLevelAt(distance, 0.0));
}

double VirtualShadowPixelSize(const RenderView& view, double depth) noexcept {
    const double size = 2.0 / (view.viewToClipNoJitter.At(0, 0) * Width(view));
    return view.projection == ViewProjection::Orthographic ? size : size * depth;
}

double VirtualShadowLocalMip(const VirtualShadowProjection& projection, double lightDepth,
                             double pixelSize, double bias) noexcept {
    const double texel =
        VirtualShadowTexelSize(projection, math::Max(lightDepth, projection.nearZ));
    return ClampedLog2(pixelSize / texel) + bias;
}

double VirtualShadowFinestMip(const RenderView& view, const RenderLightDesc& light,
                              double bias) noexcept {
    // 감쇠 구 안의 점 p에서 광원까지의 거리를 q(≤ 반경 r)라 하면, 카메라까지는 D − q 이상이고 맵의
    // 축으로 잰 깊이는 q 이하다. 그래서 화소 ÷ texel은 q = r에서 가장 작다. view 깊이는
    // 카메라까지의 거리에 화면 구석의 cos을 곱한 것보다 작지 않다.
    const VirtualShadowProjection projection = MakeVirtualShadowLocalProjection(light, 0);
    const double distance = (light.position - view.cameraLocation).Length();
    const double cornerCosine = 1.0 / math::Sqrt(1.0 + view.tanHalfFov[0] * view.tanHalfFov[0] +
                                                 view.tanHalfFov[1] * view.tanHalfFov[1]);
    const double depth =
        math::Max((distance - light.attenuationRadius) * cornerCosine, view.nearPlane);
    return VirtualShadowLocalMip(projection, light.attenuationRadius,
                                 VirtualShadowPixelSize(view, depth), bias);
}

double VirtualShadowSourceSine(const RenderLightDesc& light) noexcept {
    return math::Clamp(static_cast<double>(light.sourceRadius) *
                           static_cast<double>(light.shadowSourceAngleFactor),
                       0.0, 1.0);
}

VirtualShadowMaskReach VirtualShadowMaskReachOf(double sourceSine, double texelSize,
                                                const VirtualShadowScreen& screen) noexcept {
    // 단계 L을 읽는 점은 2^(L + 1) cm 안에 있고 texel은 2^(L − 11) cm다. 그래서 카메라까지의 거리는
    // 어느 단계에서든 4096 texel을 넘지 않는다.
    constexpr double MaxDistanceTexels = VirtualShadowMapTexels / 4.0;
    // 점을 적어도 이만큼(cm) 민다. VirtualShadowSampling.rsh의 값과 같다.
    constexpr double MinNormalBias = 0.02;
    // 시작점을 흩뜨리는 1 texel과, 셰이더의 단정밀도 오차다.
    constexpr double Slack = 2.0;
    // 원근 화면의 값은 거리 1 cm마다의 것이라 가장 먼 점의 texel 수를 곱한다.
    const double scale = screen.orthographic ? 1.0 / texelSize : MaxDistanceTexels;
    const double along =
        MaxDistanceTexels * VirtualShadowDirectionalRayLength + screen.screenReach * scale;
    const double aside = math::Max(screen.normalBias * scale, MinNormalBias / texelSize) + Slack;
    return {along * sourceSine + aside,
            along * math::Max(sourceSine, VirtualShadowMaxMaskSine) + aside};
}

uint32 SelectVirtualShadowFirstMip(double finest, uint32 previous) noexcept {
    // 성겨지는 쪽의 여유다.
    constexpr double Slack = 0.5;
    const auto clamped = [](double mip) noexcept {
        return static_cast<uint32>(
            math::Clamp(math::FloorToInt32(mip), 0, static_cast<int32>(VirtualShadowMipCount) - 1));
    };
    const uint32 wanted = clamped(finest);
    if (previous == VirtualShadowNoMip || wanted <= previous) {
        return wanted;
    }

    return math::Max(previous, clamped(finest - Slack));
}

} // namespace rocks::render
