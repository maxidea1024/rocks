#include "PolyteShadowExpectation.h"

#include "VirtualShadowPageCheck.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace polyte_shadow_expectation {

using namespace render::virtual_shadow_layout;

// 처음 메시가 구에서 벗어난 만큼(반지름의 비율)과 자리의 양자화(cm)다.
constexpr double MeshErrorShare = 0.0015;
constexpr double PlaceError = 0.02;
// voxel의 오차(texel)다. 줄인 메시의 오차에 칸의 두께가 더해진다.
constexpr double VoxelTexels = 4.0;
// 열린 구에서 두 섹션의 경계가 벗어난 만큼과, 안쪽 면의 삼각형이 앞면일 수 있는 가장자리의 폭이다.
// 둘 다 표면의 오차의 배수다.
constexpr double SeamErrors = 2.0;
constexpr double RimErrors = 6.0;
// 열린 쪽의 반대편 극에서는 처음부터 아주 가는 삼각형이 모여, 줄인 단계에 뒤집힌 것이 몇 개 남는다.
// 가운데에서 극 쪽으로 반지름의 이만큼을 넘으면 안쪽 면이 보여도 된다.
constexpr double PoleShare = 0.95;
// 성긴 단계의 메시가 구 밖으로 나가도 이 배율의 구 안이다.
constexpr double LoadingScale = 1.1;
// 꼭 막히는 광선은 텍셀 가운데에서 이만큼(texel의 비율) 벗어나도 막힌다.
constexpr double RayMargin = 1.0 / 16.0;
// voxel이 덮어야 하는 텍셀을 이만큼에 하나씩 CPU로 확인한다.
constexpr uint32 ProbeStep = 499;
// 페이지의 둘레는 모두 보고 안쪽은 이만큼씩 건너뛴다.
constexpr uint32 InnerStep = 3;
constexpr uint32 MaxReported = 4;

} // namespace polyte_shadow_expectation

bool IsStillInMap(const PolyteShadowSphere& sphere, const render::VirtualShadowMap& map) noexcept {
    const double distance = sphere.offsetDisableDistance;
    return sphere.still && (distance == 0.0 || distance * distance < map.worldOffsetRange);
}

PolyteShadowExpectation::PolyteShadowExpectation(const render::VirtualShadowMap& map, uint32 mip,
                                                 Span<const PolyteShadowSphere> spheres,
                                                 double meshTexels) noexcept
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
        const double error =
            sphere.radius * MeshErrorShare + PlaceError + sphere.slack +
            texel * (sphere.voxel ? VoxelTexels : meshTexels) +
            (map.clipmap ? projection.depthRange * VirtualShadowTestDepthShare : 0.0);
        ball.outer = sphere.radius + error;
        ball.inner = sphere.radius - error;
        ball.error = error;
        ball.still = IsStillInMap(sphere, map);
        ball.voxel = sphere.voxel;
        ball.isOpen = sphere.openSide != Vec3d();
        ball.openSide =
            Vec3d(Dot(sphere.openSide, projection.axisX), Dot(sphere.openSide, projection.axisY),
                  Dot(sphere.openSide, projection.axisZ));
        ball.twoSided = sphere.twoSided;
        ball.loading = sphere.loading && !ball.still;
        ball.settled = sphere.settled;
        ball.clusters = sphere.voxel ? sphere.clusters : nullptr;
        ball.margin = texel * RayMargin + PlaceError + sphere.slack;
        ball.view.center = ball.center;
        ball.view.scale = sphere.axes[0].Length();
        ball.view.orthographic = map.clipmap;
        ball.view.nearZ = projection.nearZ;
        ball.view.error =
            render::VirtualShadowTexelSize(projection, 1.0) * static_cast<double>(1u << mip);
        ball.view.hiddenSections = sphere.hiddenSections;
        for (usize axis = 0; axis < 3; ++axis) {
            ball.view.axes[axis] = Vec3d(Dot(sphere.axes[axis], projection.axisX),
                                         Dot(sphere.axes[axis], projection.axisY),
                                         Dot(sphere.axes[axis], projection.axisZ));
        }
    }
}

PolyteShadowExpectation::Crossing PolyteShadowExpectation::Cross(const Ball& ball, double radius,
                                                                 const Vec2d& ndc) const noexcept {
    if (radius <= 0.0) {
        return Crossing{};
    }

    const double x = ndc.x / map_.projection.scale;
    const double y = ndc.y / map_.projection.scale;
    if (map_.clipmap) {
        const double dx = x - ball.center.x;
        const double dy = y - ball.center.y;
        const double rest = radius * radius - dx * dx - dy * dy;
        if (rest < 0.0) {
            return Crossing{};
        }

        const double half = math::Sqrt(rest);
        return Crossing{ball.center.z - half, ball.center.z + half};
    }

    const Vec3d ray(x, y, 1.0);
    const double along = Dot(ray, ball.center);
    const double squared = Dot(ray, ray);
    const double rest = along * along - squared * (Dot(ball.center, ball.center) - radius * radius);
    if (along <= 0.0 || rest < 0.0) {
        return Crossing{};
    }

    const double half = math::Sqrt(rest);
    return Crossing{(along - half) / squared, (along + half) / squared};
}

bool PolyteShadowExpectation::IsBlocked(const Ball& ball, const Vec2d& ndc,
                                        double farthest) const noexcept {
    if (ball.clusters == nullptr) {
        return false;
    }

    const double margin = map_.clipmap ? ball.margin : ball.margin / math::Max(ball.center.z, 1.0);
    const PolyteClusterRay center{ndc.x / map_.projection.scale, ndc.y / map_.projection.scale};
    const PolyteClusterRay rays[] = {center,
                                     {center.x - margin, center.y - margin},
                                     {center.x + margin, center.y - margin},
                                     {center.x - margin, center.y + margin},
                                     {center.x + margin, center.y + margin}};
    for (const PolyteClusterRay& ray : rays) {
        if (!IsPolyteRayBlocked(*ball.clusters, ball.view, ray, farthest)) {
            return false;
        }
    }

    return true;
}

PolyteShadowExpectation::Range PolyteShadowExpectation::RangeOf(const Ball& ball,
                                                                const Vec2d& ndc) const noexcept {
    Range range;
    const Crossing outer = Cross(ball, ball.outer, ndc);
    if (outer.enter == Empty) {
        return range;
    }

    const Crossing inner = Cross(ball, ball.inner, ndc);
    if (ball.isOpen) {
        range = OpenRange(ball, ndc, outer, inner);
    } else {
        range.front = outer.enter;
        range.back = inner.enter;
    }

    if (ball.voxel && range.back != Empty) {
        range.thick = range.back;
        range.back = Empty;
    }

    return range;
}

PolyteShadowExpectation::Range
PolyteShadowExpectation::OpenRange(const Ball& ball, const Vec2d& ndc, const Crossing& outer,
                                   const Crossing& inner) const noexcept {
    using namespace polyte_shadow_expectation;
    // 광선의 점이 가운데에서 열린 쪽으로 나온 거리다. z에 대해 일차식이라 두 끝만 보면 된다.
    const auto openness = [&](double z) noexcept {
        const double x = ndc.x / map_.projection.scale * (map_.clipmap ? 1.0 : z);
        const double y = ndc.y / map_.projection.scale * (map_.clipmap ? 1.0 : z);
        return Dot(Vec3d(x, y, z) - ball.center, ball.openSide);
    };
    const bool hit = inner.enter != Empty;
    // 표면을 만나는 자리는 두 구 사이다. 안의 구를 비껴가면 그 사이가 하나로 이어진다.
    const double middle = 0.5 * (outer.enter + outer.leave);
    const double enter[2] = {openness(outer.enter), openness(hit ? inner.enter : middle)};
    const double leave[2] = {openness(outer.leave), openness(hit ? inner.leave : middle)};
    const double seam = ball.error * SeamErrors;
    const bool mayEnter = math::Min(enter[0], enter[1]) <= seam;
    const bool mustEnter = hit && math::Max(enter[0], enter[1]) < -seam;
    // voxel은 어느 쪽에서도 그린다. 가장자리에서는 줄인 메시의 삼각형이 앞면일 수 있다.
    const bool rim = Cross(ball, ball.outer - 2.0 * RimErrors * ball.error, ndc).enter == Empty;
    const bool pole = math::Min(leave[0], leave[1]) < -PoleShare * ball.inner;
    const bool mayLeave =
        math::Min(leave[0], leave[1]) <= seam && (ball.twoSided || ball.voxel || rim || pole);
    const bool mustLeave = hit && ball.twoSided && math::Max(leave[0], leave[1]) < -seam;
    Range range;
    range.front = mayEnter ? outer.enter : mayLeave ? (hit ? inner.leave : middle) : Empty;
    range.back = mustEnter ? inner.enter : mustLeave ? outer.leave : Empty;
    range.inside = !mayEnter && mustLeave;
    range.open = hit && !mayEnter && !mayLeave;
    return range;
}

double PolyteShadowExpectation::Nearest() const noexcept {
    return map_.clipmap ? -map_.projection.depthRange : 0.0;
}

double PolyteShadowExpectation::DepthMargin() const noexcept {
    return map_.projection.depthRange * VirtualShadowTestDepthShare;
}

double PolyteShadowExpectation::Farthest() const noexcept {
    return map_.clipmap ? map_.projection.depthRange - DepthMargin() : Empty;
}

PolyteShadowExpectation::Range PolyteShadowExpectation::RangeAt(const Vec2d& ndc,
                                                                bool onlyStill) const noexcept {
    using namespace polyte_shadow_expectation;
    Range range;
    for (usize index = 0; index < count_; ++index) {
        const Ball& ball = balls_[index];
        if (onlyStill && !ball.still) {
            continue;
        }

        if (ball.loading && Cross(ball, ball.outer * LoadingScale, ndc).enter != Empty) {
            range.loading = true;
            range.settled = range.settled && ball.settled;
        }

        Range one = RangeOf(ball, ndc);
        if (map_.clipmap && one.front != Empty) {
            // 먼 면 뒤는 잘린다. 그 면에 가까운 것은 어느 쪽이어도 된다.
            const double farthest = Farthest();
            one.beyond = one.front > farthest + 2.0 * DepthMargin();
            one.front = one.beyond ? Empty : one.front;
            one.inside = one.inside && one.back <= farthest;
            one.back = one.back > farthest ? Empty : one.back;
            one.thick = one.thick > farthest ? Empty : one.thick;
        }

        range.front = math::Min(range.front, one.front);
        range.back = math::Min(range.back, one.back);
        range.thickBall = one.thick < range.thick ? index : range.thickBall;
        range.thick = math::Min(range.thick, one.thick);
        range.inside = range.inside || one.inside;
        range.open = range.open || one.open;
        range.beyond = range.beyond || one.beyond;
    }

    const double nearest = Nearest();
    range.front = math::Max(range.front, nearest);
    range.back = math::Max(range.back, nearest);
    range.thick = math::Max(range.thick, nearest);
    return range;
}

void PolyteShadowExpectation::Compare(const VirtualShadowTestPage& page, PolyteShadowTally& tally,
                                      bool dense) const noexcept {
    using namespace polyte_shadow_expectation;
    const double side = static_cast<double>(VirtualShadowMapTexels >> mip_);
    const double nearest = Nearest();
    const bool onlyStill = page.layer == VirtualShadowPoolStaticLayer;
    const auto isEdge = [](uint32 at) noexcept {
        return at == 0 || at + 1 == VirtualShadowPageTexels;
    };
    for (uint32 y = 0; y < VirtualShadowPageTexels; ++y) {
        for (uint32 x = 0; x < VirtualShadowPageTexels; ++x) {
            if (!dense && !isEdge(x) && !isEdge(y) && (x % InnerStep != 0 || y % InnerStep != 0)) {
                continue;
            }

            if (!page.IsLit(x, y)) {
                continue;
            }

            const double placeX =
                page.page.x * static_cast<double>(VirtualShadowPageTexels) + x + 0.5;
            const double placeY =
                page.page.y * static_cast<double>(VirtualShadowPageTexels) + y + 0.5;
            const Vec2d ndc(placeX / side * 2.0 - 1.0, 1.0 - placeY / side * 2.0);
            const Range range = RangeAt(ndc, onlyStill);
            if (range.loading && !(range.settled && page.requested)) {
                ++tally.loading;
                continue;
            }

            tally.settled += range.loading ? 1u : 0u;

            const double front = range.front;
            const double back = range.back;
            const double thick = range.thick;
            // 꼭 덮인 texel이 그 면에 눌렸다.
            tally.clamped += math::Min(back, thick) <= nearest ? 1u : 0u;
            const double depth = page.DepthAt(x, y);
            ++tally.texels;
            const bool mustCover = back != Empty;
            tally.inside += range.inside ? 1u : 0u;
            tally.open += range.open && front == Empty ? 1u : 0u;
            tally.beyond += range.beyond && front == Empty ? 1u : 0u;
            tally.covered += mustCover ? 1u : 0u;
            tally.coveredStatic += mustCover && onlyStill ? 1u : 0u;
            if (thick < back) {
                const bool hole = depth > thick;
                const bool probed = tally.voxels % ProbeStep == 0;
                const bool blocked =
                    (hole || probed) && IsBlocked(balls_[range.thickBall], ndc, thick);
                ++tally.voxels;
                tally.voxelsStatic += onlyStill ? 1u : 0u;
                tally.holes += hole ? 1u : 0u;
                tally.probed += probed ? 1u : 0u;
                tally.blocked += probed && blocked ? 1u : 0u;
                if (hole && blocked && tally.missed++ < MaxReported) {
                    printf("    missed voxels: %s map level %d, mip %u, page (%d, %d), layer %u, "
                           "texel (%u, %u): depth %.3f cm behind %.3f\n",
                           map_.clipmap ? "directional" : "local", map_.level, mip_, page.page.x,
                           page.page.y, page.layer, x, y, depth == Empty ? -1.0 : depth, thick);
                }
            }

            // 비어 있어도 되는 texel은 depth와 back이 모두 Empty다.
            const bool same = depth == Empty ? !mustCover : depth >= front && depth <= back;
            if (!same && tally.wrong++ < MaxReported) {
                printf("    %s map level %d, mip %u, page (%d, %d), layer %u, texel (%u, %u): "
                       "depth %.3f cm, expected %.3f to %.3f\n",
                       map_.clipmap ? "directional" : "local", map_.level, mip_, page.page.x,
                       page.page.y, page.layer, x, y, depth, front, back);
            }
        }
    }
}

} // namespace sandbox
