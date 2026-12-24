#include "MaterialSceneSpecifiedCapture.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr double MeshSide = 100.0;
constexpr double WallDistance = 300.0;
constexpr double WallInner = 40.0;
constexpr double WallOuter = 260.0;
constexpr double WallHalfHeight = 260.0;
// 두 capture의 영향 구가 서로의 벽에 닿지 않는다.
constexpr double CaptureOffset = 400.0;
constexpr double CaptureRadius = 420.0;

// M_LitConstant 원본의 값이다(specular 0.5 → 유전체 F0 0.04).
constexpr Vec3d BaseColor(0.8, 0.5, 0.3);
constexpr double Metallic = 0.25;
constexpr double DielectricF0 = 0.04;
constexpr double Emissive = 0.01;
// capture face는 F0을 확산에 이 배율로 더한다(UE EnvBRDFApproxFullyRough).
constexpr double FullyRoughScale = 0.45;
constexpr Vec3d LightColor(4.0, 3.0, 2.0);

constexpr double PlainTolerance = 5.0e-4;
constexpr double KeptRelative = 1.0e-3;
constexpr double ColorRelative = 0.01;
constexpr double FaceRelative = 0.005;
// 영향 구의 가장자리에서 옅어진 화소도 넘는 값이다.
constexpr double MinimumReflection = 0.003;

Vec3d PixelAt(const Array<uint8>& image, usize pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + pixel * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

double Difference(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Max(math::Abs(left.x - right.x),
                     math::Max(math::Abs(left.y - right.y), math::Abs(left.z - right.z)));
}

// 벽 안에서 좌우가 짝인 두 화소다.
struct WallPixels {
    usize left;
    usize right;
};

constexpr int32 FirstColumn = 9;
constexpr int32 LastColumn = 24;
constexpr int32 FirstRow = 12;
constexpr int32 LastRow = 52;

} // namespace

Vec3 SpecifiedCaptureColor(uint32 side) noexcept {
    return side == 0 ? Vec3(1.0f, 2.0f, 0.5f) : Vec3(3.0f, 0.5f, 1.0f);
}

render::ViewDesc MakeSpecifiedCaptureView(render::RenderPath path) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = SpecifiedCaptureSceneSize;
    desc.bufferSize = SpecifiedCaptureSceneSize;
    desc.renderPath = path;
    desc.post.antiAliasing = render::AntiAliasingMethod::None;
    desc.post.ambientOcclusionIntensity = 0.0f;
    desc.post.screenSpaceReflectionIntensity = 0.0f;
    desc.post.exposureMethod = render::AutoExposureMethod::Manual;
    desc.post.applyPhysicalCameraExposure = false;
    return desc;
}

Mat4d SpecifiedCaptureWall(uint32 side) noexcept {
    const double sign = side == 0 ? -1.0 : 1.0;
    const Vec3d size(0.1, (WallOuter - WallInner) / MeshSide, 2.0 * WallHalfHeight / MeshSide);
    return Mat4d::Scale(size) *
           Mat4d::Translation(Vec3d(WallDistance + size.x * MeshSide * 0.5,
                                    sign * (WallInner + WallOuter) * 0.5, 0.0));
}

render::RenderReflectionCaptureDesc SpecifiedCaptureDesc(uint32 side,
                                                         SpecifiedCaptureFrame frame) noexcept {
    render::RenderReflectionCaptureDesc desc;
    const double sign = side == 0 ? -1.0 : 1.0;
    desc.position = Vec3d(WallDistance - 100.0, sign * CaptureOffset, 0.0);
    desc.influenceRadius = CaptureRadius;
    desc.source = render::RenderReflectionCaptureSource::SpecifiedCubemap;
    desc.cubemapMips = SpecifiedCaptureCubeMips;
    if (side == 0 && frame == SpecifiedCaptureFrame::LeftRejected) {
        desc.cubemapMips = SpecifiedCaptureCubeMips + 1;
    } else if (side == 0 && frame == SpecifiedCaptureFrame::SceneFaces) {
        // 벽 앞에서 찍어 +X face 가운데에 벽만 보인다.
        desc.source = render::RenderReflectionCaptureSource::CapturedScene;
        desc.position = Vec3d(WallDistance - 100.0, -(WallInner + WallOuter) * 0.5, 0.0);
        desc.cubemapMips = 0;
    }

    return desc;
}

render::RenderLightDesc SpecifiedCaptureLight() noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = Vec3d(-0.8, 0.0, 0.6);
    desc.tangent = Vec3d(0.0, 1.0, 0.0);
    desc.color = LightColor;
    return desc;
}

void CheckSpecifiedCaptureScene(const SpecifiedCaptureImages& images, DecalCheck check) noexcept {
    const auto image = [&images](SpecifiedCaptureFrame frame) noexcept -> const Array<uint8>& {
        return images.frames[static_cast<usize>(frame)];
    };
    using Frame = SpecifiedCaptureFrame;
    const Vec3d plain(Emissive, Emissive, Emissive);
    const Vec3 leftColor = SpecifiedCaptureColor(0);
    const Vec3 rightColor = SpecifiedCaptureColor(1);
    const Vec3d ratio(static_cast<double>(rightColor.x / leftColor.x),
                      static_cast<double>(rightColor.y / leftColor.y),
                      static_cast<double>(rightColor.z / leftColor.z));
    double weakest = 1.0e9;
    double before = 0.0;
    double waiting = 0.0;
    double kept = 0.0;
    double color = 0.0;
    double rejected = 0.0;
    double stayed = 0.0;
    for (int32 y = FirstRow; y < LastRow; ++y) {
        for (int32 x = FirstColumn; x < LastColumn; ++x) {
            const usize row =
                static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x);
            const WallPixels at{row + static_cast<usize>(x),
                                row + static_cast<usize>(SpecifiedCaptureSceneSize.x - 1 - x)};
            const Vec3d left = PixelAt(image(Frame::LeftOnly), at.left) - plain;
            const double peak = math::Max(left.x, math::Max(left.y, left.z));
            weakest = math::Min(weakest, math::Min(left.x, math::Min(left.y, left.z)));
            before =
                math::Max(before, Difference(PixelAt(image(Frame::LeftOnly), at.right), plain));
            waiting = math::Max(waiting,
                                Difference(PixelAt(image(Frame::RightNotReady), at.right), plain));
            constexpr Frame Later[] = {Frame::RightNotReady, Frame::RightReady};
            for (const Frame frame : Later) {
                kept = math::Max(kept,
                                 Difference(PixelAt(image(frame), at.left) - plain, left) / peak);
            }

            const Vec3d right = PixelAt(image(Frame::RightReady), at.right) - plain;
            const Vec3d expected(left.x * ratio.x, left.y * ratio.y, left.z * ratio.z);
            color = math::Max(color, math::Max(math::Abs(right.x / expected.x - 1.0),
                                               math::Max(math::Abs(right.y / expected.y - 1.0),
                                                         math::Abs(right.z / expected.z - 1.0))));
            rejected = math::Max(rejected,
                                 Difference(PixelAt(image(Frame::LeftRejected), at.left), plain));
            stayed = math::Max(
                stayed, Difference(PixelAt(image(Frame::LeftRejected), at.right) - plain, right) /
                            math::Max(right.x, math::Max(right.y, right.z)));
        }
    }

    printf("    scene SC: reflection >= %.4f, without capture %.5f, not ready %.5f, kept %.5f, "
           "color %.5f, rejected %.5f, other kept %.5f\n",
           weakest, before, waiting, kept, color, rejected, stayed);
    check(weakest > MinimumReflection && before <= PlainTolerance,
          "scene SC wall reflects only its own specified capture");
    check(waiting <= PlainTolerance,
          "scene SC capture whose cubemap has no texture yet contributes nothing");
    check(kept <= KeptRelative, "scene SC keeps the old captures when the capture array grows");
    check(color <= ColorRelative, "scene SC captures the cubemap again once its texture is ready");
    check(rejected <= PlainTolerance,
          "scene SC rejects a cubemap whose declared mips differ from its texture");
    check(stayed <= KeptRelative, "scene SC rejection leaves the other capture alone");

    // +X face 가운데 네 texel이다(벽의 법선은 -X라 방향 광원의 NoL이 어디서나 같다).
    const render::RenderLightDesc light = SpecifiedCaptureLight();
    const double weight = -light.direction.x / math::Pi<double>;
    const auto lit = [weight](double base, double lightColor) noexcept {
        const double f0 = DielectricF0 + (base - DielectricF0) * Metallic;
        return (base * (1.0 - Metallic) + FullyRoughScale * f0) * lightColor * weight + Emissive;
    };
    const Vec3d expected(lit(BaseColor.x, LightColor.x), lit(BaseColor.y, LightColor.y),
                         lit(BaseColor.z, LightColor.z));
    double error = 0.0;
    Vec3d face;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const usize half = images.faceSize / 2;
        face = PixelAt(images.faces, (half - corner / 2) * images.faceSize + half - corner % 2);
        error = math::Max(error, Difference(face, expected) /
                                     math::Max(expected.x, math::Max(expected.y, expected.z)));
    }

    printf("    scene SC capture face: (%.4f, %.4f, %.4f), reference (%.4f, %.4f, %.4f)\n", face.x,
           face.y, face.z, expected.x, expected.y, expected.z);
    check(error <= FaceRelative, "scene SC captures lit surfaces as fully rough");
}

} // namespace sandbox
