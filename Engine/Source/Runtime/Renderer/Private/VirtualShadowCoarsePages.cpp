#include <Renderer/VirtualShadowCoarsePages.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RenderView.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowLayout.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

// 셰이더의 단은 반지름 2 cm(단 0)부터 센다.
static_assert(virtual_shadow_layout::VirtualShadowFirstCoarseStep ==
                  static_cast<uint32>(VirtualShadowFirstCoarseLevel),
              "the shaders and the CPU must agree on the first coarse clipmap level");

namespace virtual_shadow_coarse_pages {

// dot(normal, p) + distance ≥ 0인 쪽이 안이다. 길이는 상관없다.
struct HalfSpace {
    Vec3d normal;
    double distance = 0.0;
};

// w가 0이면 방향(끝없이 먼 점)이다.
bool AllOutside(const HalfSpace& side, Span<const Vec4d> points) noexcept {
    for (const Vec4d& point : points) {
        if (Dot(side.normal, Vec3d(point.x, point.y, point.z)) + side.distance * point.w >= 0.0) {
            return false;
        }
    }

    return true;
}

} // namespace virtual_shadow_coarse_pages

bool HasVirtualShadowCoarsePages(const VirtualShadowMap& map) noexcept {
    return !map.clipmap || map.stepsLeft == 0 ||
           (map.level >= VirtualShadowFirstCoarseLevel &&
            map.level <= VirtualShadowLastCoarseLevel);
}

IntVec2 VirtualShadowPagesAround(const VirtualShadowProjection& projection,
                                 const Vec3d& camera) noexcept {
    // 페이지의 가운데끼리 견주므로 반 칸을 뺀다.
    const Vec2d texel = VirtualShadowTexelOf(VirtualShadowClipOf(projection, camera));
    return IntVec2(
        math::FloorToInt32(texel.x / virtual_shadow_layout::VirtualShadowPageTexels - 0.5),
        math::FloorToInt32(texel.y / virtual_shadow_layout::VirtualShadowPageTexels - 0.5));
}

bool CullsByVirtualShadowMask(const VirtualShadowMap& map) noexcept {
    return map.mask != virtual_shadow_layout::VirtualShadowNone && map.stepsLeft != 0;
}

bool ViewSeesVirtualShadowMap(const RenderView& view, const VirtualShadowMap& map) noexcept {
    using virtual_shadow_coarse_pages::AllOutside;
    using virtual_shadow_coarse_pages::HalfSpace;
    // 맵이 비추는 곳은 광원에서 시작해 깊이가 감쇠 반경인 면에서 끝나는 사각뿔에 담긴다. 두 볼록한
    // 영역 가운데 하나의 면이 다른 하나를 통째로 밖에 두면 겹치지 않는다. 위치는 카메라에서 잰다.
    const VirtualShadowProjection& projection = map.projection;
    const Vec3d origin = projection.origin - view.cameraLocation;
    const double side = map.radius / projection.scale;
    const Vec3d end = origin + projection.axisZ * map.radius;
    const Vec3d right = projection.axisX * side;
    const Vec3d up = projection.axisY * side;
    const auto pointOf = [](const Vec3d& point) noexcept {
        return Vec4d(point.x, point.y, point.z, 1.0);
    };
    const Vec4d pyramid[] = {pointOf(origin), pointOf(end - right - up), pointOf(end + right - up),
                             pointOf(end - right + up), pointOf(end + right + up)};
    for (const Plane<double>& plane : view.frustum.Planes()) {
        // Plane은 dot(normal, p) == distance다.
        if (AllOutside({plane.normal, -plane.distance}, pyramid)) {
            return false;
        }
    }

    // 화면의 여덟 모서리다. 깊이가 가까울수록 크므로 원근 화면의 먼 모서리(깊이 0)는 방향이 된다.
    Vec4d corners[8];
    for (uint32 index = 0; index < 8; ++index) {
        corners[index] = view.clipToTranslatedWorldNoJitter.TransformVector4(
            Vec4d((index & 1) != 0 ? 1.0 : -1.0, (index & 2) != 0 ? 1.0 : -1.0,
                  (index & 4) != 0 ? 1.0 : 0.0, 1.0));
    }

    const auto through = [](const Vec3d& normal, const Vec3d& point) noexcept {
        return HalfSpace{normal, -Dot(normal, point)};
    };
    const Vec3d wideX = projection.axisX * projection.scale;
    const Vec3d wideY = projection.axisY * projection.scale;
    const HalfSpace sides[] = {
        through(projection.axisZ - wideX, origin), through(projection.axisZ + wideX, origin),
        through(projection.axisZ - wideY, origin), through(projection.axisZ + wideY, origin),
        through(projection.axisZ * -1.0, end)};
    for (const HalfSpace& half : sides) {
        if (AllOutside(half, corners)) {
            return false;
        }
    }

    return true;
}

Result<void> AppendVirtualShadowCoarseMarks(const VirtualShadowMapList& maps, uint32 number,
                                            const RenderView& view,
                                            Array<VirtualShadowPageMark>& marks) noexcept {
    constexpr int32 LastPage = static_cast<int32>(virtual_shadow_layout::VirtualShadowMapPages) - 1;
    const Span<const VirtualShadowMap> list = maps.Maps();
    for (uint32 index = 0; index < list.Size(); ++index) {
        const VirtualShadowMap& map = list[index];
        if (map.idle) {
            continue;
        }

        VirtualShadowPageMark mark;
        mark.map = index;
        if (map.clipmap) {
            if (map.view != number || !HasVirtualShadowCoarsePages(map)) {
                continue;
            }

            // 맵의 중심은 페이지 32개씩 움직이므로 카메라는 맵의 가운데에 있지 않다.
            const IntVec2 first = VirtualShadowPagesAround(map.projection, view.cameraLocation);
            mark.firstX = static_cast<uint32>(math::Clamp(first.x, 0, LastPage));
            mark.firstY = static_cast<uint32>(math::Clamp(first.y, 0, LastPage));
            mark.lastX = static_cast<uint32>(math::Clamp(first.x + 1, 0, LastPage));
            mark.lastY = static_cast<uint32>(math::Clamp(first.y + 1, 0, LastPage));
        } else {
            if (!ViewSeesVirtualShadowMap(view, map)) {
                continue;
            }

            mark.mip = virtual_shadow_layout::VirtualShadowMipCount - 1;
        }

        if (auto pushed = marks.TryPushBack(mark); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
