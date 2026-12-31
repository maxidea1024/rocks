#include <Renderer/VirtualShadowClipmap.h>

#include <Core/Math/MathUtility.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/ShadowSetup.h>
#include <Shared/VirtualShadowLayout.h>

namespace rocks::render {

using namespace virtual_shadow_layout;

namespace {

// 투영의 반폭은 맡는 반지름의 이 배수다. 중심을 반지름 단위로 반올림해도(어긋남은 반지름의 절반
// 이하) 맡는 반지름의 바깥으로 반지름의 절반이 남는다.
constexpr double HalfWidthRadii = 2.0;
// 깊이 범위(중심에서 한쪽)는 맡는 반지름의 이 배수다(UE ZRangeScale).
constexpr double DepthRangeRadii = 1000.0;
// 카메라가 깊이 범위의 이 비율을 넘게 벗어나면 깊이 중심을 새로 정한다.
constexpr double DepthHoldFraction = 0.9;
// 중심 한 칸(맡는 반지름)이 덮는 페이지 수다: 맵의 폭은 반지름 네 개다.
constexpr int32 CenterPages = VirtualShadowMapPages / 4;

// 광원 기저의 x와 −y에서 centre가 놓인 칸이다.
int64 CenterOf(double position, double radius) noexcept {
    return math::FloorToInt64(position / radius + 0.5);
}

} // namespace

double VirtualShadowClipmapRadius(int32 level) noexcept {
    return level >= 0 ? static_cast<double>(uint64{2} << level) : 1.0;
}

double VirtualShadowCameraDepth(const RenderLightDesc& light,
                                const Vec3d& cameraLocation) noexcept {
    return Dot(cameraLocation, LightShadowBasis(light).z);
}

bool VirtualShadowDepthHolds(int32 level, double cameraDepth, double depthCenter) noexcept {
    const double radius = VirtualShadowClipmapRadius(level);
    return math::Abs(cameraDepth - depthCenter) + radius <=
           DepthHoldFraction * DepthRangeRadii * radius;
}

VirtualShadowClipmapLevel MakeVirtualShadowClipmapLevel(const RenderLightDesc& light,
                                                        const Vec3d& cameraLocation, int32 level,
                                                        double depthCenter) noexcept {
    const ShadowBasis basis = LightShadowBasis(light);
    const double radius = VirtualShadowClipmapRadius(level);
    VirtualShadowClipmapLevel out;
    out.level = level;
    out.centerX = CenterOf(Dot(cameraLocation, basis.x), radius);
    out.centerY = CenterOf(-Dot(cameraLocation, basis.y), radius);
    out.depthCenter = depthCenter;
    out.projection.origin = basis.x * (static_cast<double>(out.centerX) * radius) -
                            basis.y * (static_cast<double>(out.centerY) * radius) +
                            basis.z * depthCenter;
    out.projection.axisX = basis.x;
    out.projection.axisY = basis.y;
    out.projection.axisZ = basis.z;
    out.projection.orthographic = true;
    out.projection.scale = 1.0 / (HalfWidthRadii * radius);
    out.projection.depthRange = DepthRangeRadii * radius;
    return out;
}

IntVec2 VirtualShadowNextLevelOffset(const VirtualShadowClipmapLevel& current,
                                     const VirtualShadowClipmapLevel& next) noexcept {
    // 단계 L의 맵은 절대 페이지 center · CenterPages − MapPages / 2에서 시작한다. 이 값이
    // 짝수이므로 다음 단계의 절대 페이지(절대 페이지 ÷ 2의 내림)는 (page >> 1) + 시작 ÷ 2다.
    constexpr int64 HalfMap = VirtualShadowMapPages / 2;
    const auto offset = [](int64 fine, int64 coarse) noexcept {
        return static_cast<int32>((fine * CenterPages - HalfMap) / 2 -
                                  (coarse * CenterPages - HalfMap));
    };
    return IntVec2(offset(current.centerX, next.centerX), offset(current.centerY, next.centerY));
}

bool VirtualShadowClipmapPageShift(const VirtualShadowClipmapLevel& previous,
                                   const VirtualShadowClipmapLevel& current,
                                   IntVec2& out) noexcept {
    // 중심이 네 칸(맵 하나의 폭) 이상 움직이면 겹치지 않는다. 곱하기 전에 걸러 넘치지 않는다.
    constexpr int64 MapCenters = VirtualShadowMapPages / CenterPages;
    const int64 x = previous.centerX - current.centerX;
    const int64 y = previous.centerY - current.centerY;
    if (previous.level != current.level || math::Abs(x) >= MapCenters ||
        math::Abs(y) >= MapCenters) {
        return false;
    }

    out = IntVec2(static_cast<int32>(x) * CenterPages, static_cast<int32>(y) * CenterPages);
    return true;
}

} // namespace rocks::render
