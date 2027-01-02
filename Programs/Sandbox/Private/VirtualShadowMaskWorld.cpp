#include "VirtualShadowMaskWorld.h"
#include "VirtualShadowTestSettings.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/VirtualShadowSettings.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_mask_world {

constexpr double Pi = 3.14159265358979323846;

} // namespace virtual_shadow_mask_world

Vec3d DirectionFromAngles(double pitch, double yaw) noexcept {
    const double level = math::Cos(pitch);
    return Vec3d(level * math::Cos(yaw), level * math::Sin(yaw), math::Sin(pitch));
}

VirtualShadowMaskWorld::VirtualShadowMaskWorld(Allocator& allocator, uint32 seed) noexcept
    : random_(seed), pixels_(allocator) {
}

bool VirtualShadowMaskWorld::Build(uint32 round) noexcept {
    hasOpacity_ = round % 5 != 4;
    if (!BuildView(round)) {
        return false;
    }

    BuildBoxes();
    return BuildPixels();
}

bool VirtualShadowMaskWorld::BuildView(uint32 round) noexcept {
    using namespace virtual_shadow_mask_world;
    viewDistance_ = platform::PlatformMath::Pow(2.0, static_cast<double>(Next(8.5f, 11.5f)));
    base_ = Vec3d(Next(-1.0e6f, 1.0e6f), Next(-1.0e6f, 1.0e6f), Next(-1.0e4f, 1.0e4f));
    const double pitch = Next(-1.4f, -0.5f);
    const double yaw = Next(-3.1f, 3.1f);
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = base_ - DirectionFromAngles(pitch, yaw) * viewDistance_;
    desc.cameraRotation = Rotator<double>(pitch * 180.0 / Pi, yaw * 180.0 / Pi, 0.0);
    desc.renderSize = IntVec2(ViewWidth, ViewHeight);
    desc.bufferSize = IntVec2(SceneWidth, SceneHeight);
    desc.viewRectMin = IntVec2(ViewLeft, ViewTop);
    if (round % 3 == 2) {
        desc.projection = render::ViewProjection::Orthographic;
        desc.orthoWidth = viewDistance_ * 0.5;
        desc.orthoFarPlane = viewDistance_ * 8.0;
    } else {
        desc.horizontalFov = 0.5;
        desc.nearPlane = 10.0;
    }

    auto view = render::MakeRenderView(desc);
    if (!view) {
        return false;
    }

    view_ = view.Value();
    screen_ = render::VirtualShadowScreenOf(view_, PlainVirtualShadowSettings());
    return true;
}

void VirtualShadowMaskWorld::BuildBoxes() noexcept {
    for (Box& box : boxes_) {
        const Vec3d center(viewDistance_ * static_cast<double>(Next(-0.2f, 0.2f)),
                           viewDistance_ * static_cast<double>(Next(-0.2f, 0.2f)), 0.0);
        const double half = viewDistance_ * static_cast<double>(Next(0.01f, 0.05f));
        // 땅에 선 것과 떠 있는 것이 섞인다.
        const double low = math::Max(static_cast<double>(Next(-0.1f, 0.1f)), 0.0) * viewDistance_;
        const double height = viewDistance_ * static_cast<double>(Next(0.02f, 0.15f));
        box.low = base_ + center + Vec3d(-half, -half, low);
        box.high = base_ + center + Vec3d(half, half, low + height);
    }
}

Vec3d VirtualShadowMaskWorld::Unproject(double x, double y, double depth) const noexcept {
    const Vec4d point = view_.clipToTranslatedWorld.TransformVector4(Vec4d(x, y, depth, 1.0));
    return Vec3d(point.x, point.y, point.z) * (1.0 / point.w);
}

Vec3d VirtualShadowMaskWorld::PositionOf(const IntVec2& pixel) const noexcept {
    return Unproject((pixel.x + 0.5) / ViewWidth * 2.0 - 1.0,
                     1.0 - (pixel.y + 0.5) / ViewHeight * 2.0,
                     static_cast<double>(PixelAt(pixel).depth));
}

VirtualShadowMaskWorld::Hit VirtualShadowMaskWorld::Trace(const Vec3d& origin,
                                                          const Vec3d& direction,
                                                          double first) const noexcept {
    constexpr double Parallel = 1.0e-12;
    Hit hit;
    hit.distance = NumericLimits<double>::Max();
    if (math::Abs(direction.z) > Parallel) {
        const double ground = (base_.z - origin.z) / direction.z;
        if (ground > first) {
            hit = Hit{true, ground, Vec3d(0.0, 0.0, 1.0)};
        }
    }

    for (const Box& box : boxes_) {
        const double lows[3] = {box.low.x - origin.x, box.low.y - origin.y, box.low.z - origin.z};
        const double highs[3] = {box.high.x - origin.x, box.high.y - origin.y,
                                 box.high.z - origin.z};
        const double along[3] = {direction.x, direction.y, direction.z};
        double enter = -NumericLimits<double>::Max();
        double leave = NumericLimits<double>::Max();
        uint32 enterAxis = 0;
        for (uint32 axis = 0; axis < 3; ++axis) {
            if (math::Abs(along[axis]) <= Parallel) {
                if (lows[axis] > 0.0 || highs[axis] < 0.0) {
                    leave = -NumericLimits<double>::Max();
                }

                continue;
            }

            const double a = lows[axis] / along[axis];
            const double b = highs[axis] / along[axis];
            if (math::Min(a, b) > enter) {
                enter = math::Min(a, b);
                enterAxis = axis;
            }

            leave = math::Min(leave, math::Max(a, b));
        }

        if (enter < leave && enter > first && enter < hit.distance) {
            const double side = along[enterAxis] > 0.0 ? -1.0 : 1.0;
            hit = Hit{true, enter,
                      Vec3d(enterAxis == 0 ? side : 0.0, enterAxis == 1 ? side : 0.0,
                            enterAxis == 2 ? side : 0.0)};
        }
    }

    return hit;
}

bool VirtualShadowMaskWorld::BuildPixels() noexcept {
    constexpr ShadingModel Models[] = {ShadingModel::DefaultLit,
                                       ShadingModel::DefaultLit,
                                       ShadingModel::DefaultLit,
                                       ShadingModel::DefaultLit,
                                       ShadingModel::Cloth,
                                       ShadingModel::Subsurface,
                                       ShadingModel::TwoSidedFoliage,
                                       ShadingModel::SubsurfaceProfile,
                                       ShadingModel::Hair,
                                       ShadingModel::Eye,
                                       ShadingModel::Unlit};
    if (!pixels_.TryResize(ScenePixels)) {
        return false;
    }

    for (int32 y = 0; y < SceneHeight; ++y) {
        for (int32 x = 0; x < SceneWidth; ++x) {
            // 사각형 밖도 같은 장면으로 채운다. 셰이더가 다른 화소를 읽으면 드러난다.
            const double ndcX = (x - ViewLeft + 0.5) / ViewWidth * 2.0 - 1.0;
            const double ndcY = 1.0 - (y - ViewTop + 0.5) / ViewHeight * 2.0;
            const Vec3d from = Unproject(ndcX, ndcY, 1.0);
            const Vec3d along = Unproject(ndcX, ndcY, 0.5) - from;
            const Hit hit = Trace(view_.cameraLocation + from, along, 0.0);
            Texels& texels = pixels_[static_cast<usize>(y * SceneWidth + x)];
            texels = Texels{};
            render::GBufferSurface surface;
            if (hit.found && NextBelow(20) != 0) {
                const Vec3d point = from + along * hit.distance;
                const Vec4d clip = view_.translatedWorldToClip.TransformVector4(
                    Vec4d(point.x, point.y, point.z, 1.0));
                texels.depth = static_cast<float>(clip.z / clip.w);
                surface.normal =
                    Vec3(static_cast<float>(hit.normal.x), static_cast<float>(hit.normal.y),
                         static_cast<float>(hit.normal.z));
            }

            constexpr uint32 ModelCount = sizeof(Models) / sizeof(Models[0]);
            surface.shadingModel = static_cast<uint32>(Models[NextBelow(ModelCount)]);
            surface.opacity = Next(0.0f, 1.0f);
            const render::GBufferTexels encoded = render::EncodeGBuffer(surface, {});
            texels.a = encoded.a;
            platform::MemoryCopy(texels.b, encoded.b, sizeof(texels.b));
            if (hasOpacity_) {
                platform::MemoryCopy(texels.d, encoded.d, sizeof(texels.d));
            }
        }
    }

    return true;
}

} // namespace sandbox
