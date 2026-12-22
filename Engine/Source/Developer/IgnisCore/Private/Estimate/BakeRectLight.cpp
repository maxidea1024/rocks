#include "BakeRectLight.h"

#include "BakeSphericalRect.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::ignis {

namespace BakeRectLight_cpp {

// 이보다 cos이 작은 barn door(88도 이상)는 가리지 않는다(UE GetRect).
constexpr double MinimumBarnCosine = 0.035;
constexpr double MinimumBarnDepth = 0.0001;
constexpr double MinimumShadingDepth = 0.001;

double Clamp(double value, double low, double high) noexcept {
    return math::Min(math::Max(value, low), high);
}

// 한 축에서 보이는 구간이다(광원 중심 기준, 보는 점 쪽 부호).
struct VisibleRange {
    double low = 0.0;
    double high = 0.0;
};

// 한 축에서 barn door가 가리고 남은 구간이다. toLight는 그 축의 성분, depth는 광원 앞쪽 거리,
// barnDepth·barnSpread는 문 끝의 깊이와 벌어진 폭이다.
VisibleRange VisibleAlong(double toLight, double extent, double depth, double barnDepth,
                          double barnSpread) noexcept {
    const double side = toLight > 0.0 ? 1.0 : (toLight < 0.0 ? -1.0 : 0.0);
    const double edge = extent + barnSpread;
    // 보는 점이 문 안쪽이면 문 끝으로 당겨 가림이 없게 한다.
    const double beyond = math::Max(math::Abs(toLight), edge) - edge;
    const double shadow =
        barnDepth * beyond / math::Max(depth - barnDepth, MinimumShadingDepth) - barnSpread;
    VisibleRange out;
    out.low = Clamp(-extent + (side < 0.0 ? shadow : 0.0), -extent, extent);
    out.high = Clamp(extent - (side > 0.0 ? shadow : 0.0), -extent, extent);
    return out;
}

// 보는 점에서 보이는 부분 사각형이다.
struct VisibleRect {
    bool isVisible = false;
    // 사각형 중심까지의 벡터와 반 크기다.
    Vec3d center;
    double extentX = 0.0;
    double extentY = 0.0;
};

VisibleRect VisibleRectOf(const BakeLightEmitter& emitter, const Vec3d& toLight) noexcept {
    const BakeLight& light = *emitter.light;
    const double depth = -Dot(emitter.normal, toLight);
    VisibleRect out;
    out.center = toLight;
    out.extentX = 0.5 * light.sourceWidth;
    out.extentY = 0.5 * light.sourceHeight;
    if (!(depth > 0.0)) {
        return out;
    }

    if (emitter.cosBarnDoor > MinimumBarnCosine) {
        const double cosine = emitter.cosBarnDoor;
        const double sine = math::Sqrt(math::Max(1.0 - cosine * cosine, 0.0));
        const double fullDepth = cosine * light.barnDoorLength;
        const double barnDepth = math::Min(depth, fullDepth);
        const double spread =
            sine * light.barnDoorLength * (barnDepth / math::Max(MinimumBarnDepth, fullDepth));
        const VisibleRange x =
            VisibleAlong(Dot(emitter.bitangent, toLight), out.extentX, depth, barnDepth, spread);
        const VisibleRange y =
            VisibleAlong(Dot(emitter.tangent, toLight), out.extentY, depth, barnDepth, spread);
        out.center = toLight - emitter.bitangent * (0.5 * (x.low + x.high)) -
                     emitter.tangent * (0.5 * (y.low + y.high));
        out.extentX = 0.5 * (x.high - x.low);
        out.extentY = 0.5 * (y.high - y.low);
    }

    out.isVisible = out.extentX > 0.0 && out.extentY > 0.0;
    return out;
}

BakeSphericalRect SphericalRectOf(const BakeLightEmitter& emitter,
                                  const VisibleRect& visible) noexcept {
    return MakeBakeSphericalRect(visible.center, emitter.bitangent, emitter.tangent,
                                 -emitter.normal, visible.extentX, visible.extentY);
}

// 사각형 위 점(보는 점 기준)의 결과다.
BakeRectShape ShapeAt(const BakeLightEmitter& emitter, const Vec3d& toLight,
                      const BakeSphericalRect& rect, const Vec3d& at) noexcept {
    const BakeLight& light = *emitter.light;
    const double distanceSquared = at.LengthSquared();
    BakeRectShape out;
    if (!(distanceSquared > 0.0)) {
        return out;
    }

    const double distance = math::Sqrt(distanceSquared);
    const Vec3d offset = at - toLight;
    out.u = Dot(offset, emitter.bitangent) / light.sourceWidth + 0.5;
    out.v = Dot(offset, emitter.tangent) / light.sourceHeight + 0.5;
    out.shape.isHit = true;
    out.shape.direction = at / distance;
    out.shape.distance = distance;
    out.shape.radiance = 1.0;
    out.shape.inversePdf = BakeSphericalRectInversePdf(rect, out.shape.direction, distanceSquared);
    out.shape.radianceOverPdf = out.shape.inversePdf;
    return out;
}

const Vec3& TexelAt(const BakeLightImage& image, double x, double y) noexcept {
    const double column = Clamp(x, 0.0, image.width - 1.0);
    const double row = Clamp(y, 0.0, image.height - 1.0);
    return image.texels[static_cast<usize>(row) * image.width + static_cast<usize>(column)];
}

} // namespace BakeRectLight_cpp

BakeRectShape SampleBakeRect(const BakeLightEmitter& emitter, const Vec3d& toLight, double u,
                             double v) noexcept {
    using namespace BakeRectLight_cpp;
    const VisibleRect visible = VisibleRectOf(emitter, toLight);
    if (!visible.isVisible) {
        return BakeRectShape{};
    }

    const BakeSphericalRect rect = SphericalRectOf(emitter, visible);
    return ShapeAt(emitter, toLight, rect, SampleBakeSphericalRect(rect, u, v));
}

BakeRectShape EvaluateBakeRect(const BakeLightEmitter& emitter, const Vec3d& toLight,
                               const Vec3d& direction) noexcept {
    using namespace BakeRectLight_cpp;
    const double facing = Dot(direction, emitter.normal);
    const VisibleRect visible = VisibleRectOf(emitter, toLight);
    if (!visible.isVisible || !(facing < 0.0)) {
        return BakeRectShape{};
    }

    const Vec3d at = direction * (Dot(toLight, emitter.normal) / facing);
    const Vec3d offset = at - visible.center;
    if (math::Abs(Dot(offset, emitter.bitangent)) > visible.extentX ||
        math::Abs(Dot(offset, emitter.tangent)) > visible.extentY) {
        return BakeRectShape{};
    }

    return ShapeAt(emitter, toLight, SphericalRectOf(emitter, visible), at);
}

Vec3 SampleBakeLightImage(const BakeLight& light, double u, double v) noexcept {
    using namespace BakeRectLight_cpp;
    if (!light.sourceTexture) {
        return Vec3::One();
    }

    const BakeLightImage& image = *light.sourceTexture;
    const double x = (u * image.scale.x + image.offset.x) * image.width - 0.5;
    const double y = ((1.0 - v) * image.scale.y + image.offset.y) * image.height - 0.5;
    const double column = deterministic::Floor(x);
    const double row = deterministic::Floor(y);
    const float weightX = static_cast<float>(x - column);
    const float weightY = static_cast<float>(y - row);
    const Vec3 top = Lerp(TexelAt(image, column, row), TexelAt(image, column + 1.0, row), weightX);
    const Vec3 bottom =
        Lerp(TexelAt(image, column, row + 1.0), TexelAt(image, column + 1.0, row + 1.0), weightX);
    return Lerp(top, bottom, weightY);
}

} // namespace rocks::ignis
