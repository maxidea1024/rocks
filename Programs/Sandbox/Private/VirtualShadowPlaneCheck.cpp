#include "VirtualShadowPlaneCheck.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_plane_check {

using namespace render::virtual_shadow_layout;

// 정점의 자리를 float로 담아 잃는 정밀도(cm)다.
constexpr double PlaceError = 0.02;
// 래스터가 정점을 texel의 1/256에 맞추므로, 표면을 따라 그만큼 밀린다. 여유를 둔다.
constexpr double SnapTexels = 0.02;
// 광선과 평면의 각도의 sine이 이보다 작으면 견주지 않는다.
constexpr double MinIncidence = 0.05;
// 페이지의 둘레는 모두 보고 안쪽은 이만큼씩 건너뛴다.
constexpr uint32 InnerStep = 3;
constexpr uint32 MaxReported = 4;

} // namespace virtual_shadow_plane_check

VirtualShadowPlaneCheck::Hit VirtualShadowPlaneCheck::Trace(const VirtualShadowTestPage& page,
                                                            const Vec2d& ndc) const noexcept {
    using namespace virtual_shadow_plane_check;
    const render::VirtualShadowProjection& projection = page.map.projection;
    const Vec3d side = projection.axisX * (ndc.x / projection.scale) +
                       projection.axisY * (ndc.y / projection.scale);
    // 깊이가 1 커질 때 가는 길이다. 직교는 광선이 나란하고, 원근은 광원에서 퍼진다.
    const Vec3d ray = projection.orthographic ? projection.axisZ : projection.axisZ + side;
    const Vec3d start = projection.orthographic ? projection.origin + side : projection.origin;
    const Vec3d up(-plane_.slope.x, -plane_.slope.y, 1.0);
    const Vec3d normal = up * (1.0 / up.Length());
    const double toward = Dot(ray, normal);
    const double incidence = math::Abs(toward) / ray.Length();
    Hit hit;
    if (incidence < MinIncidence) {
        return hit;
    }

    hit.valid = true;
    hit.depth = Dot(plane_.corner - start, normal) / toward;
    if (!projection.orthographic && hit.depth <= projection.nearZ) {
        return hit;
    }

    const double texel =
        render::VirtualShadowTexelSize(projection, hit.depth) * static_cast<double>(1u << page.mip);
    // 래스터의 밀림이 표면에서 갖는 길이다.
    const double shift = texel * SnapTexels * ray.Length() / incidence + PlaceError;
    hit.error =
        shift + PlaceError +
        (projection.orthographic ? projection.depthRange * VirtualShadowTestDepthShare : 0.0);
    const Vec3d place = start + ray * hit.depth - plane_.corner;
    const bool stillOnly = page.layer == VirtualShadowPoolStaticLayer;
    for (uint32 tile = 0;
         tile < VirtualShadowTestPlane::SideTiles * VirtualShadowTestPlane::SideTiles; ++tile) {
        if (stillOnly && (plane_.stillTiles >> tile & 1u) == 0) {
            continue;
        }

        const double x = place.x - plane_.tileSize * (tile % VirtualShadowTestPlane::SideTiles);
        const double y = place.y - plane_.tileSize * (tile / VirtualShadowTestPlane::SideTiles);
        // 칸의 안쪽으로 들어간 길이다. 밖이면 음수다.
        const double depth =
            math::Min(math::Min(x, plane_.tileSize - x), math::Min(y, plane_.tileSize - y));
        hit.inside = hit.inside || depth > shift;
        hit.possible = hit.possible || depth > -shift;
    }

    return hit;
}

void VirtualShadowPlaneCheck::Check(const VirtualShadowTestPage& page) noexcept {
    using namespace virtual_shadow_plane_check;
    const render::VirtualShadowProjection& projection = page.map.projection;
    const double side = static_cast<double>(VirtualShadowMapTexels >> page.mip);
    const auto isEdge = [](uint32 at) noexcept {
        return at == 0 || at + 1 == VirtualShadowPageTexels;
    };
    for (uint32 y = 0; y < VirtualShadowPageTexels; ++y) {
        for (uint32 x = 0; x < VirtualShadowPageTexels; ++x) {
            if (!isEdge(x) && !isEdge(y) && (x % InnerStep != 0 || y % InnerStep != 0)) {
                continue;
            }

            if (!page.IsLit(x, y)) {
                continue;
            }

            const double placeX =
                page.page.x * static_cast<double>(VirtualShadowPageTexels) + x + 0.5;
            const double placeY =
                page.page.y * static_cast<double>(VirtualShadowPageTexels) + y + 0.5;
            const Hit hit =
                Trace(page, Vec2d(placeX / side * 2.0 - 1.0, 1.0 - placeY / side * 2.0));
            if (!hit.valid) {
                continue;
            }

            const uint32 word = page.texels[usize{y} * page.rowTexels + x];
            const double value = static_cast<double>(platform::BitCast<float>(word));
            const double depth = word == 0 ? 0.0
                                 : projection.orthographic
                                     ? (0.5 - value) * 2.0 * projection.depthRange
                                     : projection.nearZ / value;
            const double expected = hit.depth + plane_.push;
            ++tally_.texels;
            tally_.covered += hit.inside ? 1u : 0u;
            tally_.coveredStatic +=
                hit.inside && page.layer == VirtualShadowPoolStaticLayer ? 1u : 0u;
            tally_.coveredLocal += hit.inside && !projection.orthographic ? 1u : 0u;
            const bool same =
                word == 0 ? !hit.inside : hit.possible && math::Abs(depth - expected) <= hit.error;
            if (!same && tally_.wrong++ < MaxReported) {
                printf("    %s map level %d, mip %u, page (%d, %d), layer %u, texel (%u, %u): "
                       "depth %.3f cm%s, expected %.3f +- %.3f%s\n",
                       page.map.clipmap ? "directional" : "local", page.map.level, page.mip,
                       page.page.x, page.page.y, page.layer, x, y, depth,
                       word == 0 ? " (empty)" : "", expected, hit.error,
                       hit.possible ? "" : " outside the plane");
            }
        }
    }
}

} // namespace sandbox
