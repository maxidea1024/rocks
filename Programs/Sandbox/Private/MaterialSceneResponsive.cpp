#include "MaterialSceneResponsive.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr IntVec2 RenderSize(192, 96);
constexpr IntVec2 RectMin(16, 8);
constexpr IntVec2 BufferSize(224, 112);
constexpr double NearPlane = 10.0;
constexpr double MeshSide = 100.0;
// 두께의 반(cm)이다. 옆면이 한 화소보다 좁게 보인다.
constexpr double HalfThickness = 0.25;
// 물체 가장자리에서 이만큼(화소) 안은 비교하지 않는다(TAA jitter와 rasterize 규칙).
constexpr double EdgePixels = 2.0;

// 카메라를 향한 면이다: 거리, 중심(y, z), 반변(y, z).
struct Face {
    double distance = 0.0;
    double centerY = 0.0;
    double centerZ = 0.0;
    double halfY = 0.0;
    double halfZ = 0.0;
};

Face FaceOf(ResponsiveObject object) noexcept {
    switch (object) {
    case ResponsiveObject::Wall:
        return Face{600.0, 0.0, 0.0, 1200.0, 1200.0};
    case ResponsiveObject::Occluder:
        return Face{300.0, 0.0, 0.0, 60.0, 400.0};
    case ResponsiveObject::ResponsiveBeforeDof:
        return Face{400.0, -160.0, 90.0, 120.0, 60.0};
    case ResponsiveObject::PlainBeforeDof:
        return Face{400.0, 160.0, 90.0, 120.0, 60.0};
    case ResponsiveObject::ResponsiveAfterDof:
        return Face{400.0, 160.0, -90.0, 120.0, 60.0};
    default:
        return Face{400.0, -160.0, -90.0, 120.0, 60.0};
    }
}

// 화소 중심의 시선(x = 1)이다.
Vec3d RayAt(int32 x, int32 y) noexcept {
    const double u = (x + 0.5 - RectMin.x) / static_cast<double>(RenderSize.x);
    const double v = (y + 0.5 - RectMin.y) / static_cast<double>(RenderSize.y);
    const double aspect = static_cast<double>(RenderSize.x) / static_cast<double>(RenderSize.y);
    return Vec3d(1.0, u * 2.0 - 1.0, (1.0 - v * 2.0) / aspect);
}

// 면 안쪽으로 들어온 깊이(화소)다. 음수면 밖이다.
double PixelsInside(const Face& face, const Vec3d& ray) noexcept {
    const double pixel = 2.0 * face.distance / RenderSize.x;
    const double y = face.halfY - math::Abs(ray.y * face.distance - face.centerY);
    const double z = face.halfZ - math::Abs(ray.z * face.distance - face.centerZ);
    return math::Min(y, z) / pixel;
}

} // namespace

render::ViewDesc MakeResponsiveView(render::RenderPath path, uint32 view) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{view, 1}};
    desc.nearPlane = NearPlane;
    desc.viewRectMin = RectMin;
    desc.renderSize = RenderSize;
    desc.bufferSize = BufferSize;
    desc.outputSize = RenderSize;
    desc.renderPath = path;
    desc.realtimeUpdate = true;
    desc.motionBlur = false;
    desc.post.antiAliasing =
        view == 0 ? render::AntiAliasingMethod::TemporalAA : render::AntiAliasingMethod::None;
    desc.post.ambientOcclusionIntensity = 0.0f;
    desc.post.screenSpaceReflectionIntensity = 0.0f;
    desc.post.exposureMethod = render::AutoExposureMethod::Manual;
    desc.post.applyPhysicalCameraExposure = false;
    return desc;
}

Mat4d ResponsiveObjectTransform(ResponsiveObject object) noexcept {
    const Face face = FaceOf(object);
    const double scale = 2.0 / MeshSide;
    return Mat4d::FromRows(Vec4d(HalfThickness * scale, 0.0, 0.0, 0.0),
                           Vec4d(0.0, face.halfY * scale, 0.0, 0.0),
                           Vec4d(0.0, 0.0, face.halfZ * scale, 0.0),
                           Vec4d(face.distance + HalfThickness, face.centerY, face.centerZ, 1.0));
}

void CheckResponsiveScene(render::RenderPath path, uint32 view, const Array<uint8>& stencil,
                          DecalCheck check) noexcept {
    const usize pixels = static_cast<usize>(BufferSize.x) * static_cast<usize>(BufferSize.y);
    check(stencil.Size() == pixels, "scene RA stencil reads back");
    if (stencil.Size() != pixels) {
        return;
    }

    constexpr ResponsiveObject Marked[] = {ResponsiveObject::ResponsiveBeforeDof,
                                           ResponsiveObject::ResponsiveAfterDof};
    const Face occluder = FaceOf(ResponsiveObject::Occluder);
    uint32 expectedCount[2] = {};
    uint32 hiddenCount = 0;
    uint32 wrong = 0;
    for (int32 y = RectMin.y; y < RectMin.y + RenderSize.y; ++y) {
        for (int32 x = RectMin.x; x < RectMin.x + RenderSize.x; ++x) {
            const Vec3d ray = RayAt(x, y);
            const double occluded = PixelsInside(occluder, ray);
            bool nearEdge = math::Abs(occluded) < EdgePixels;
            bool marked = false;
            for (uint32 index = 0; index < 2; ++index) {
                const double inside = PixelsInside(FaceOf(Marked[index]), ray);
                nearEdge = nearEdge || math::Abs(inside) < EdgePixels;
                if (inside >= EdgePixels && !nearEdge) {
                    hiddenCount += occluded > 0.0 ? 1u : 0u;
                    expectedCount[index] += occluded > 0.0 ? 0u : 1u;
                    marked = occluded < 0.0;
                }
            }

            if (nearEdge) {
                continue;
            }

            const uint32 expected =
                render::RendererStencilReceiveDecal |
                (marked && view == 0 ? render::RendererStencilResponsiveAA : 0u);
            const uint32 got = stencil[static_cast<usize>(y) * BufferSize.x + x];
            if (got != expected && wrong++ == 0) {
                printf("    scene RA first wrong stencil (%d, %d): %u, expected %u\n", x, y, got,
                       expected);
            }
        }
    }

    printf("    scene RA %s %s: marked %u + %u, hidden %u, wrong %u\n",
           path == render::RenderPath::Deferred ? "Deferred" : "Forward+",
           view == 0 ? "TAA" : "no AA", expectedCount[0], expectedCount[1], hiddenCount, wrong);
    check(expectedCount[0] > 0 && expectedCount[1] > 0 && hiddenCount > 0,
          "scene RA shows and hides responsive quads");
    check(wrong == 0, view == 0 ? "scene RA TAA marks exactly the visible responsive translucency"
                                : "scene RA without TAA leaves the responsive stencil bit clear");
}

} // namespace sandbox
