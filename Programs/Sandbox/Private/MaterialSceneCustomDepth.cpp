#include "MaterialSceneCustomDepth.h"

#include "MaterialSceneMsaa.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr double BoxDistance = 225.0;
constexpr double BackBoxDistance = 300.0;
constexpr double BoxHalf = 25.0;
// M_CustomDepthProbe의 깊이 나눗수(cm)와 판 표시 값이다.
constexpr double ProbeDepthScale = 500.0;
constexpr double ProbeMark = 0.25;
// M_Wpo의 정점 이동(cm, +Z)이다.
constexpr double WpoOffset = 20.0;
constexpr double DepthTolerance = 2.0e-3;
constexpr double StencilTolerance = 0.25 / 255.0;
// 앞면 가장자리에서 떨어진 자리를 읽는다. U로는 0.15와 0.85다.
constexpr double FaceInset = 0.7;

struct Probed {
    double depth = 0.0;
    double stencil = 0.0;
    double mark = 0.0;
};

// 거리 distance의 평면 위 점 (y, z)가 보이는 픽셀의 값이다.
Probed ProbedAt(const Array<uint8>& image, double distance, double y, double z) noexcept {
    const double half = CustomDepthSceneSize.x * 0.5;
    const usize column = static_cast<usize>(half + y / distance * half);
    const usize row = static_cast<usize>(CustomDepthSceneSize.y * 0.5 - z / distance * half);
    const LinearColor color =
        MsaaSceneColor(image, row * static_cast<usize>(CustomDepthSceneSize.x) + column);
    return Probed{color.r, color.g, color.b};
}

struct Expected {
    // 0이면 아무것도 그려지지 않은 먼 깊이다.
    double depth = 0.0;
    uint32 stencil = 0;
};

bool Matches(const Probed& got, const Expected& expected) noexcept {
    const double depth =
        expected.depth > 0.0 ? math::Min(expected.depth / ProbeDepthScale, 1.0) : 1.0;
    return math::Abs(got.mark - ProbeMark) <= DepthTolerance &&
           math::Abs(got.depth - depth) <= DepthTolerance &&
           math::Abs(got.stencil - expected.stencil / 255.0) <= StencilTolerance;
}

struct ViewCheck {
    const Array<uint8>& image;
    CustomDepthSceneView view;
    const char* name;
    uint32 samples;
    CustomDepthSceneCheck check;

    // view 설정이 바꾸는 값(끔은 먼 깊이, 깊이만은 스텐실 0)을 반영한 기대 값이다.
    Expected ForView(const Expected& expected) const noexcept {
        if (view == CustomDepthSceneView::Off) {
            return Expected{};
        }

        return Expected{expected.depth,
                        view == CustomDepthSceneView::DepthOnly ? 0 : expected.stencil};
    }

    void Point(const char* what, double distance, double y, double z,
               const Expected& expected) const noexcept {
        const Probed got = ProbedAt(image, distance, y, z);
        const Expected value = ForView(expected);
        const bool ok = Matches(got, value);
        if (!ok) {
            printf("    scene CD %s (%u samples) %s: depth %.4f stencil %.2f mark %.4f, expected "
                   "%.1f cm and %u\n",
                   name, samples, what, got.depth, got.stencil * 255.0, got.mark, value.depth,
                   value.stencil);
        }

        char text[192];
        snprintf(text, sizeof(text), "scene CD %s (%u samples) reads the %s", name, samples, what);
        check(ok, text);
    }

    // opacity가 U인 상자다: 앞면 가운데와 네 끝 가운데 셋은 그려지고 U가 작은 끝 하나는 버려진다.
    void ClippedFace(const char* what, CustomDepthSceneObject object) const noexcept {
        const CustomDepthSceneBox box = CustomDepthSceneBoxOf(object);
        const Expected drawn{box.front.x, box.customDepth.stencilValue};
        Point(what, box.front.x, box.front.y, box.front.z, drawn);
        const double inset = BoxHalf * FaceInset;
        const double offsets[4][2] = {{-inset, 0.0}, {inset, 0.0}, {0.0, -inset}, {0.0, inset}};
        uint32 drawnEnds = 0;
        uint32 emptyEnds = 0;
        for (const auto& offset : offsets) {
            const Probed got =
                ProbedAt(image, box.front.x, box.front.y + offset[0], box.front.z + offset[1]);
            drawnEnds += Matches(got, ForView(drawn)) ? 1u : 0u;
            emptyEnds += Matches(got, Expected{}) ? 1u : 0u;
        }

        const bool off = view == CustomDepthSceneView::Off;
        const bool ok = off ? emptyEnds == 4 : drawnEnds == 3 && emptyEnds == 1;
        if (!ok) {
            printf("    scene CD %s (%u samples) %s: %u ends drawn, %u empty\n", name, samples,
                   what, drawnEnds, emptyEnds);
        }

        char text[192];
        snprintf(text, sizeof(text), "scene CD %s (%u samples) clips the low U end of the %s", name,
                 samples, what);
        check(ok, text);
    }
};

void CheckView(const ViewCheck& run) noexcept {
    const auto center = [&run](const char* what, CustomDepthSceneObject object,
                               uint32 stencil) noexcept {
        const CustomDepthSceneBox box = CustomDepthSceneBoxOf(object);
        run.Point(what, box.front.x, box.front.y, box.front.z, Expected{box.front.x, stencil});
    };

    center("occluded opaque box", CustomDepthSceneObject::Opaque, 200);
    run.ClippedFace("masked box", CustomDepthSceneObject::Masked);
    run.ClippedFace("translucent box that writes custom depth", CustomDepthSceneObject::Glass);

    // 겹친 자리는 앞 상자의 깊이와 두 상자의 bit를 모두 갖고, 뒤 상자만 보이는 테두리는 뒤 상자의
    // bit만 갖는다.
    center("overlapping stencil masks", CustomDepthSceneObject::MaskFront, 1 | 8);
    const CustomDepthSceneBox back = CustomDepthSceneBoxOf(CustomDepthSceneObject::MaskBack);
    run.Point("rim of the back box", back.front.x, back.front.y + back.half.y * 0.85, back.front.z,
              Expected{back.front.x, 8});

    const CustomDepthSceneBox plain =
        CustomDepthSceneBoxOf(CustomDepthSceneObject::PlainTranslucent);
    run.Point("translucent box without custom depth writes", plain.front.x, plain.front.y,
              plain.front.z, Expected{});

    // 정점 이동을 따라간다: 옮겨 간 자리에 있고 원래 자리의 아래쪽에는 없다.
    const CustomDepthSceneBox moved =
        CustomDepthSceneBoxOf(CustomDepthSceneObject::WorldPositionOffset);
    run.Point("box moved by world position offset", moved.front.x, moved.front.y,
              moved.front.z + BoxHalf + WpoOffset * 0.5,
              Expected{moved.front.x, moved.customDepth.stencilValue});
    run.Point("place the box moved away from", moved.front.x, moved.front.y,
              moved.front.z - BoxHalf + 6.0, Expected{});

    const Vec3d terrain = CustomDepthSceneTerrainCenter;
    const Expected land{terrain.x, CustomDepthSceneTerrainStencil};
    const double inset = CustomDepthSceneTerrainSize * 0.5 * FaceInset;
    run.Point("terrain", terrain.x, terrain.y, terrain.z, land);
    run.Point("upper corner of the terrain", terrain.x, terrain.y + inset, terrain.z + inset, land);
    run.Point("lower corner of the terrain", terrain.x, terrain.y - inset, terrain.z - inset, land);

    // 벽은 custom depth를 켜지 않았다.
    run.Point("wall without custom depth", BoxDistance, 0.0, -80.0, Expected{});
}

} // namespace

render::ViewDesc MakeCustomDepthSceneView(CustomDepthSceneView kind) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{static_cast<uint32>(kind), 1}};
    view.renderSize = CustomDepthSceneSize;
    view.bufferSize = CustomDepthSceneSize;
    view.renderPath = kind == CustomDepthSceneView::ForwardFirst ? render::RenderPath::ForwardPlus
                                                                 : render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.customDepthSettings.mode = 3;
    view.customDepthSettings.order = 1;
    switch (kind) {
    case CustomDepthSceneView::ForwardFirst:
        view.customDepthSettings.order = 0;
        break;
    case CustomDepthSceneView::DepthOnly:
        view.customDepthSettings.mode = 1;
        break;
    case CustomDepthSceneView::Off:
        view.customDepthSettings.mode = 0;
        break;
    default:
        break;
    }

    return view;
}

CustomDepthSceneBox CustomDepthSceneBoxOf(CustomDepthSceneObject object) noexcept {
    const Vec3d half(BoxHalf, BoxHalf, BoxHalf);
    const auto at = [](double y, double z) noexcept { return Vec3d(BoxDistance, y, z); };
    using Mask = render::RenderStencilMask;
    switch (object) {
    case CustomDepthSceneObject::Probe:
        return {Vec3d(95.0, 0.0, 0.0), Vec3d(5.0, 150.0, 100.0), {}};
    case CustomDepthSceneObject::Wall:
        return {Vec3d(145.0, 0.0, 0.0), Vec3d(5.0, 250.0, 150.0), {}};
    case CustomDepthSceneObject::Opaque:
        return {at(-150.0, 0.0), half, {true, 200, Mask::Default}};
    case CustomDepthSceneObject::Masked:
        return {at(-75.0, 0.0), half, {true, 37, Mask::Default}};
    case CustomDepthSceneObject::MaskFront:
        return {at(0.0, 0.0), Vec3d(15.0, 15.0, 15.0), {true, 255, Mask::Mask1}};
    case CustomDepthSceneObject::MaskBack:
        return {
            Vec3d(BackBoxDistance, 0.0, 0.0), Vec3d(30.0, 30.0, 30.0), {true, 255, Mask::Mask8}};
    case CustomDepthSceneObject::Glass:
        return {at(75.0, 0.0), half, {true, 64, Mask::Default}};
    case CustomDepthSceneObject::PlainTranslucent:
        return {at(150.0, 0.0), half, {true, 99, Mask::Default}};
    case CustomDepthSceneObject::WorldPositionOffset:
        return {at(-75.0, 60.0), half, {true, 129, Mask::Mask255}};
    default:
        return {};
    }
}

void CheckCustomDepthScene(const Array<uint8> (&images)[CustomDepthSceneViewCount], uint32 samples,
                           CustomDepthSceneCheck check) noexcept {
    const usize bytes =
        static_cast<usize>(CustomDepthSceneSize.x) * static_cast<usize>(CustomDepthSceneSize.y) * 8;
    const char* const names[CustomDepthSceneViewCount] = {"Deferred", "Forward+", "depth only",
                                                          "off"};
    for (uint32 index = 0; index < CustomDepthSceneViewCount; ++index) {
        const bool ready = images[index].Size() == bytes;
        check(ready, "scene CD view reads back");
        if (ready) {
            CheckView(ViewCheck{images[index], static_cast<CustomDepthSceneView>(index),
                                names[index], samples, check});
        }
    }
}

} // namespace sandbox
