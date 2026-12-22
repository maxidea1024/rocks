#include <IgnisCore/Estimate/BakeSkyEmitter.h>

#include "BakeSphericalRect.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeSkyMapping.h>
#include <IgnisCore/Texture/BakeCube.h>

namespace rocks::ignis {

namespace BakeSkyEmitter_cpp {

// 가장 밝은 텍셀이 평균의 이 배 이하면 균일한 하늘이다.
constexpr double UniformLimit = 1.0 + 1.0 / 1024.0;
constexpr double SphereSolidAngle = 4.0 * BakePi;
// portal이 있을 때 맵 표본의 몫이다.
constexpr double MapShare = 0.5;
// [0, 1) 안의 가장 큰 double이다.
constexpr double BelowOne = 1.0 - 1.0 / 9007199254740992.0;

double ToUnit(double value) noexcept {
    return math::Min(math::Max(value, 0.0), BelowOne);
}

uint32 CeilPowerOfTwo(uint32 value) noexcept {
    uint32 out = 1;
    while (out < value) {
        out *= 2;
    }

    return out;
}

float MaxChannel(const Vec3& color) noexcept {
    return math::Max(math::Max(color.x, color.y), color.z);
}

} // namespace BakeSkyEmitter_cpp

Result<BakeSkyEmitter> BakeSkyEmitter::TryMake(const BakeSky& sky, Span<const BakePortal> portals,
                                               Allocator& allocator) noexcept {
    const usize faceTexels = static_cast<usize>(sky.resolution) * sky.resolution;
    if (sky.resolution == 0 || sky.faces.Size() != faceTexels * bake_texture::BakeCubeFaces) {
        return Result<BakeSkyEmitter>::Failure(ErrorCode::InvalidArgument);
    }

    BakeSkyEmitter out(allocator);
    const Vec3 color = Vec3(sky.color.r, sky.color.g, sky.color.b) * sky.intensity;
    out.colors_[static_cast<uint8>(BakeLightUse::Direct)] = color;
    out.colors_[static_cast<uint8>(BakeLightUse::Indirect)] = color * sky.indirectLightingIntensity;
    if (auto built = out.BuildMap(sky); !built) {
        return Result<BakeSkyEmitter>::Failure(built.Error());
    }

    if (auto built = out.BuildWeights(); !built) {
        return Result<BakeSkyEmitter>::Failure(built.Error());
    }

    for (const BakePortal& portal : portals) {
        if (auto added = out.AddPortal(portal); !added) {
            return Result<BakeSkyEmitter>::Failure(added.Error());
        }
    }

    return Result<BakeSkyEmitter>::Success(static_cast<BakeSkyEmitter&&>(out));
}

Result<void> BakeSkyEmitter::BuildMap(const BakeSky& sky) noexcept {
    using namespace BakeSkyEmitter_cpp;
    resolution_ = 2 * CeilPowerOfTwo(sky.resolution);
    if (!radiance_.TryResize(static_cast<usize>(resolution_) * resolution_)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const double texelSize = 1.0 / resolution_;
    usize texel = 0;
    for (uint32 y = 0; y < resolution_; ++y) {
        for (uint32 x = 0; x < resolution_; ++x) {
            const Vec3d direction =
                BakeSkyDirection(Vec2d((x + 0.5) * texelSize, (y + 0.5) * texelSize));
            const LinearColor color = bake_texture::SampleBakeCubeMip(
                sky.faces.Data(), sky.resolution, bake_texture::BakeCubePointOf(direction),
                bake_texture::BakeTextureFilter::Bilinear);
            radiance_[texel] = Vec3(color.r, color.g, color.b);
            ++texel;
        }
    }

    return Result<void>::Success();
}

Result<void> BakeSkyEmitter::BuildWeights() noexcept {
    using namespace BakeSkyEmitter_cpp;
    double sum = 0.0;
    double brightest = 0.0;
    for (const Vec3& color : radiance_) {
        sum += MaxChannel(color);
        brightest = math::Max(brightest, static_cast<double>(MaxChannel(color)));
    }

    const double average = sum / static_cast<double>(radiance_.Size());
    averageRadiance_ = static_cast<float>(average);
    if (!(brightest > average * UniformLimit)) {
        // 균일한 하늘이다. 가중을 비워 두면 맵 표본을 하지 않는다.
        return Result<void>::Success();
    }

    for (const Vec3& color : radiance_) {
        const double weight = math::Max(MaxChannel(color) - average, 0.0);
        if (!weights_.TryPushBack(static_cast<float>(weight))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    usize source = 0;
    for (uint32 size = resolution_; size > 1; size /= 2) {
        const usize next = weights_.Size();
        for (uint32 y = 0; y < size; y += 2) {
            for (uint32 x = 0; x < size; x += 2) {
                const usize first = source + static_cast<usize>(y) * size + x;
                const float total = (weights_[first] + weights_[first + 1]) +
                                    (weights_[first + size] + weights_[first + size + 1]);
                if (!weights_.TryPushBack(total * 0.25f)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        source = next;
    }

    averageWeight_ = weights_[weights_.Size() - 1];
    return Result<void>::Success();
}

Result<void> BakeSkyEmitter::AddPortal(const BakePortal& portal) noexcept {
    Portal out;
    out.center = Vec3d(portal.transform.translation);
    const Vec3d width(portal.transform.axisY);
    const Vec3d height(portal.transform.axisZ);
    auto axisX = width.TryNormalize();
    if (!axisX) {
        return Result<void>::Success();
    }

    // 기운 변환이면 직사각형이 되도록 높이 축을 폭 축에 수직으로 맞춘다. 표본과 평가가 같은
    // 사각형을 쓰므로 기댓값은 바뀌지 않는다.
    out.axisX = axisX.Value();
    const Vec3d upright = height - out.axisX * Dot(height, out.axisX);
    auto axisY = upright.TryNormalize();
    if (!axisY) {
        return Result<void>::Success();
    }

    out.axisY = axisY.Value();
    out.axisZ = Cross(out.axisX, out.axisY);
    out.extentX = width.Length();
    out.extentY = upright.Length();
    return portals_.TryPushBack(out) ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::OutOfMemory);
}

usize BakeSkyEmitter::TexelOf(const Vec3d& direction) const noexcept {
    using namespace BakeSkyEmitter_cpp;
    const Vec2d uv = BakeSkyUv(direction);
    const usize x = static_cast<usize>(ToUnit(uv.x) * resolution_);
    const usize y = static_cast<usize>(ToUnit(uv.y) * resolution_);
    return y * resolution_ + x;
}

BakeSkyEmitter::MapPick BakeSkyEmitter::PickMap(double u, double v) const noexcept {
    using namespace BakeSkyEmitter_cpp;
    // 1 × 1 밉에서 시작해 한 단계씩 내려가며 넷 가운데 하나를 가중에 비례해 고른다.
    usize levelEnd = weights_.Size() - 1;
    usize x = 0;
    usize y = 0;
    for (uint32 size = 2; size <= resolution_; size *= 2) {
        const usize level = levelEnd - static_cast<usize>(size) * size;
        x *= 2;
        y *= 2;
        const float* row = weights_.Data() + level + y * size + x;
        const double w00 = row[0];
        const double w10 = row[1];
        const double w01 = row[size];
        const double w11 = row[size + 1];
        const double left = w00 + w01;
        const double probabilityX = left / (left + (w10 + w11));
        const bool right = !(u < probabilityX);
        u = ToUnit(right ? (u - probabilityX) / (1.0 - probabilityX) : u / probabilityX);
        const double top = right ? w10 : w00;
        const double probabilityY = top / (top + (right ? w11 : w01));
        const bool below = !(v < probabilityY);
        v = ToUnit(below ? (v - probabilityY) / (1.0 - probabilityY) : v / probabilityY);
        x += right ? 1 : 0;
        y += below ? 1 : 0;
        levelEnd = level;
    }

    MapPick out;
    out.texel = y * resolution_ + x;
    out.direction = BakeSkyDirection(Vec2d((static_cast<double>(x) + u) / resolution_,
                                           (static_cast<double>(y) + v) / resolution_));
    return out;
}

double BakeSkyEmitter::MapPdf(usize texel) const noexcept {
    using namespace BakeSkyEmitter_cpp;
    return weights_.IsEmpty() ? 0.0
                              : static_cast<double>(weights_[texel]) /
                                    (SphereSolidAngle * static_cast<double>(averageWeight_));
}

double BakeSkyEmitter::SinglePortalPdf(const Portal& portal, const Vec3& point,
                                       const Vec3d& direction) noexcept {
    const Vec3d center = portal.center - Vec3d(point);
    const double facing = Dot(direction, portal.axisZ);
    if (facing == 0.0) {
        return 0.0;
    }

    const double distance = Dot(center, portal.axisZ) / facing;
    if (!(distance > 0.0)) {
        return 0.0;
    }

    const Vec3d offset = direction * distance - center;
    if (math::Abs(Dot(offset, portal.axisX)) > portal.extentX ||
        math::Abs(Dot(offset, portal.axisY)) > portal.extentY) {
        return 0.0;
    }

    const BakeSphericalRect rect = MakeBakeSphericalRect(
        center, portal.axisX, portal.axisY, portal.axisZ, portal.extentX, portal.extentY);
    const double inversePdf = BakeSphericalRectInversePdf(rect, direction, distance * distance);
    return inversePdf > 0.0 ? 1.0 / inversePdf : 0.0;
}

double BakeSkyEmitter::PortalPdf(const Vec3& point, const Vec3d& direction) const noexcept {
    double sum = 0.0;
    for (const Portal& portal : portals_) {
        sum += SinglePortalPdf(portal, point, direction);
    }

    return portals_.IsEmpty() ? 0.0 : sum / static_cast<double>(portals_.Size());
}

double BakeSkyEmitter::PortalSolidAngle(const Vec3& point) const noexcept {
    double sum = 0.0;
    for (const Portal& portal : portals_) {
        sum += MakeBakeSphericalRect(portal.center - Vec3d(point), portal.axisX, portal.axisY,
                                     portal.axisZ, portal.extentX, portal.extentY)
                   .solidAngle;
    }

    return sum;
}

double BakeSkyEmitter::CombinedPdf(const Vec3& point, const Vec3d& direction,
                                   usize texel) const noexcept {
    using namespace BakeSkyEmitter_cpp;
    if (portals_.IsEmpty()) {
        return MapPdf(texel);
    }

    const double portalPdf = PortalPdf(point, direction);
    return weights_.IsEmpty() ? portalPdf : MapShare * MapPdf(texel) + (1.0 - MapShare) * portalPdf;
}

float BakeSkyEmitter::Estimate(const Vec3& point, BakeLightUse use) const noexcept {
    using namespace BakeSkyEmitter_cpp;
    const double map = SphereSolidAngle * averageWeight_;
    const double portal = portals_.IsEmpty() ? 0.0 : averageRadiance_ * PortalSolidAngle(point);
    return BakeLuma(colors_[static_cast<uint8>(use)]) * static_cast<float>(map + portal);
}

BakeLightSample BakeSkyEmitter::Sample(const Vec3& point, float u, float v,
                                       BakeLightUse use) const noexcept {
    using namespace BakeSkyEmitter_cpp;
    const bool hasMap = !weights_.IsEmpty();
    if (!hasMap && portals_.IsEmpty()) {
        return BakeLightSample{};
    }

    MapPick pick;
    double first = u;
    if (hasMap && (portals_.IsEmpty() || first < MapShare)) {
        pick = PickMap(portals_.IsEmpty() ? first : first / MapShare, v);
    } else {
        first = hasMap ? (first - MapShare) / (1.0 - MapShare) : first;
        const double scaled = ToUnit(first) * static_cast<double>(portals_.Size());
        const usize index = static_cast<usize>(scaled);
        const Portal& portal = portals_[index];
        const BakeSphericalRect rect =
            MakeBakeSphericalRect(portal.center - Vec3d(point), portal.axisX, portal.axisY,
                                  portal.axisZ, portal.extentX, portal.extentY);
        auto direction =
            SampleBakeSphericalRect(rect, scaled - static_cast<double>(index), v).TryNormalize();
        if (!direction) {
            return BakeLightSample{};
        }

        // 점이 문의 평면 위에 있으면 고른 문의 pdf가 0이다. 이 방향은 문이 고른 것이 아니다.
        if (!(SinglePortalPdf(portal, point, direction.Value()) > 0.0)) {
            return BakeLightSample{};
        }

        pick.direction = direction.Value();
        pick.texel = TexelOf(pick.direction);
    }

    const double pdf = CombinedPdf(point, pick.direction, pick.texel);
    if (!(pdf > 0.0)) {
        return BakeLightSample{};
    }

    BakeLightSample out;
    out.direction = Vec3(pick.direction);
    out.distance = BakeInfiniteDistance;
    out.pdf = static_cast<float>(pdf);
    out.radianceOverPdf =
        radiance_[pick.texel] * colors_[static_cast<uint8>(use)] * static_cast<float>(1.0 / pdf);
    return out;
}

BakeLightHit BakeSkyEmitter::Evaluate(const Vec3& point, const Vec3& direction,
                                      BakeLightUse use) const noexcept {
    const Vec3d toward(direction);
    const usize texel = TexelOf(toward);
    BakeLightHit out;
    out.isHit = true;
    out.radiance = radiance_[texel] * colors_[static_cast<uint8>(use)];
    out.pdf = static_cast<float>(CombinedPdf(point, toward, texel));
    out.distance = BakeInfiniteDistance;
    return out;
}

Vec3 BakeEnvironmentRadiance(const BakeSceneSettings& settings, const Vec3& direction) noexcept {
    if (!(direction.z > 0.0f)) {
        return Vec3();
    }

    const LinearColor& color = settings.environmentColor;
    return Vec3(color.r, color.g, color.b) *
           static_cast<float>(settings.environmentIntensity / BakePi);
}

} // namespace rocks::ignis
