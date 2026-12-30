#include "PolyteShadowExpectation.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace polyte_shadow_expectation {

using namespace render::virtual_shadow_layout;

constexpr double Empty = NumericLimits<double>::Max();
// 처음 메시가 구에서 벗어난 만큼(반지름의 비율)과 자리의 양자화(cm)다.
constexpr double MeshErrorShare = 0.0015;
constexpr double PlaceError = 0.02;
// 줄인 메시의 오차(texel)다. voxel은 칸의 두께가 더해진다.
constexpr double TriangleTexels = 1.5;
constexpr double VoxelTexels = 4.0;
// 직교 깊이를 float로 담아 잃는 정밀도다. 담는 깊이의 비율이다.
constexpr double OrthographicShare = 2.5e-7;
// 페이지의 둘레는 모두 보고 안쪽은 이만큼씩 건너뛴다.
constexpr uint32 InnerStep = 3;
constexpr uint32 MaxReported = 4;

} // namespace polyte_shadow_expectation

PolyteShadowExpectation::PolyteShadowExpectation(const render::VirtualShadowMap& map, uint32 mip,
                                                 Span<const PolyteShadowSphere> spheres) noexcept
    : map_(map), mip_(mip) {
    using namespace polyte_shadow_expectation;
    const render::VirtualShadowProjection& projection = map.projection;
    for (const PolyteShadowSphere& sphere : spheres) {
        if (count_ == MaxSpheres || sphere.missing || (sphere.localOnly && map.clipmap) ||
            render::VirtualShadowMapsTouching(Span<const render::VirtualShadowMap>(&map, 1),
                                              sphere.center, sphere.radius) == 0) {
            continue;
        }

        const Vec3d offset = sphere.center - projection.origin;
        Ball& ball = balls_[count_++];
        ball.center = Vec3d(Dot(offset, projection.axisX), Dot(offset, projection.axisY),
                            Dot(offset, projection.axisZ));
        const double texel = render::VirtualShadowTexelSize(projection, ball.center.z) *
                             static_cast<double>(1u << mip);
        const double error = sphere.radius * MeshErrorShare + PlaceError + sphere.slack +
                             texel * (sphere.voxel ? VoxelTexels : TriangleTexels) +
                             (map.clipmap ? projection.depthRange * OrthographicShare : 0.0);
        ball.outer = sphere.radius + error;
        ball.inner = sphere.radius - error;
        ball.still = sphere.still;
        ball.voxel = sphere.voxel;
    }
}

double PolyteShadowExpectation::FrontOf(const Ball& ball, double radius,
                                        const Vec2d& ndc) const noexcept {
    using namespace polyte_shadow_expectation;
    if (radius <= 0.0) {
        return Empty;
    }

    const double x = ndc.x / map_.projection.scale;
    const double y = ndc.y / map_.projection.scale;
    if (map_.clipmap) {
        const double dx = x - ball.center.x;
        const double dy = y - ball.center.y;
        const double rest = radius * radius - dx * dx - dy * dy;
        return rest < 0.0 ? Empty : ball.center.z - math::Sqrt(rest);
    }

    const Vec3d ray(x, y, 1.0);
    const double along = Dot(ray, ball.center);
    const double squared = Dot(ray, ray);
    const double rest = along * along - squared * (Dot(ball.center, ball.center) - radius * radius);
    return along <= 0.0 || rest < 0.0 ? Empty : (along - math::Sqrt(rest)) / squared;
}

double PolyteShadowExpectation::DepthOf(uint32 word) const noexcept {
    using namespace polyte_shadow_expectation;
    if (word == 0) {
        return Empty;
    }

    const double depth = static_cast<double>(platform::BitCast<float>(word));
    const render::VirtualShadowProjection& projection = map_.projection;
    return map_.clipmap ? (0.5 - depth) * 2.0 * projection.depthRange : projection.nearZ / depth;
}

void PolyteShadowExpectation::Compare(IntVec2 page, uint32 layer, const uint32* texels,
                                      usize rowTexels, PolyteShadowTally& tally) const noexcept {
    using namespace polyte_shadow_expectation;
    const double side = static_cast<double>(VirtualShadowMapTexels >> mip_);
    const double nearest = map_.clipmap ? -map_.projection.depthRange : 0.0;
    const bool onlyStill = layer == VirtualShadowPoolStaticLayer;
    const auto isEdge = [](uint32 at) noexcept {
        return at == 0 || at + 1 == VirtualShadowPageTexels;
    };
    for (uint32 y = 0; y < VirtualShadowPageTexels; ++y) {
        for (uint32 x = 0; x < VirtualShadowPageTexels; ++x) {
            if (!isEdge(x) && !isEdge(y) && (x % InnerStep != 0 || y % InnerStep != 0)) {
                continue;
            }

            const double placeX = page.x * static_cast<double>(VirtualShadowPageTexels) + x + 0.5;
            const double placeY = page.y * static_cast<double>(VirtualShadowPageTexels) + y + 0.5;
            const Vec2d ndc(placeX / side * 2.0 - 1.0, 1.0 - placeY / side * 2.0);
            // 그려진 표면은 front보다 앞일 수 없고, back과 thick보다 뒤일 수 없다.
            double front = Empty;
            double back = Empty;
            double thick = Empty;
            for (usize index = 0; index < count_; ++index) {
                const Ball& ball = balls_[index];
                if (onlyStill && !ball.still) {
                    continue;
                }

                front = math::Min(front, FrontOf(ball, ball.outer, ndc));
                double& far = ball.voxel ? thick : back;
                far = math::Min(far, FrontOf(ball, ball.inner, ndc));
            }

            // 가까운 면보다 앞은 그 면에 눌린다.
            tally.clamped += back < nearest ? 1u : 0u;
            front = math::Max(front, nearest);
            back = math::Max(back, nearest);
            thick = math::Max(thick, nearest);
            const double depth = DepthOf(texels[usize{y} * rowTexels + x]);
            ++tally.texels;
            const bool mustCover = back != Empty;
            tally.covered += mustCover ? 1u : 0u;
            tally.coveredStatic += mustCover && onlyStill ? 1u : 0u;
            if (thick < back) {
                ++tally.voxels;
                tally.holes += depth > thick ? 1u : 0u;
            }

            // 비어 있어도 되는 texel은 depth와 back이 모두 Empty다.
            const bool same = depth == Empty ? !mustCover : depth >= front && depth <= back;
            if (!same && tally.wrong++ < MaxReported) {
                printf("    %s map level %d, mip %u, page (%d, %d), layer %u, texel (%u, %u): "
                       "depth %.3f cm, expected %.3f to %.3f\n",
                       map_.clipmap ? "directional" : "local", map_.level, mip_, page.x, page.y,
                       layer, x, y, depth, front, back);
            }
        }
    }
}

} // namespace sandbox
