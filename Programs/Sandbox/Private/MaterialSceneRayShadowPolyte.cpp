#include "MaterialSceneRayShadowPolyte.h"

#include "MaterialSceneRadiaCommon.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

using platform::PlatformMath;

// 인스턴스의 배율이다. 어긋남에 곱하지 않으면 첫 구가 다시 어두워진다.
constexpr double SphereScale = 2.5;
constexpr double SphereRadius = 100.0 * SphereScale;
constexpr double SphereSpacing = 600.0;
constexpr double CubeHalf = 60.0;
// 상자의 중심이 구의 중심에서 떨어진 거리다. 상자의 모서리가 구에 박혀 있다. 이 자리에서는 카메라가
// 상자의 그림자를 넉넉히 보고(픽셀 127개), 구가 상자를 가리지 않는다.
constexpr double CubeDistance = 325.0;
const Vec3d CubeSide = Vec3d(-0.8, -0.45, 0.3).NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
const Vec3d ToSun = Vec3d(-0.55, -0.35, 0.75).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
const Vec3d Camera(-2400.0, 0.0, 700.0);
constexpr double CameraPitch = -16.3;
constexpr double CameraFovDegrees = 64.0;
// 가장 고운 cluster(원본, 오차 0)만 그리게 한다. 이 화면은 한 픽셀이 약 9 cm라 기본값 1로는 줄인
// cluster를 그려, 넷째 구도 대체 메시와 어긋난다.
constexpr float FinePixelsPerEdge = 0.01f;
constexpr float CoarsePixelsPerEdge = 16.0f;

// 상자의 윤곽에서 이만큼(cm) 안의 픽셀과 광선은 견주지 않는다.
constexpr double CubeMargin = 6.0;
constexpr double MinimumFacing = 0.2;
constexpr double MinimumLit = 0.3;
constexpr double MinimumLight = 0.02;
constexpr double HalfLit = 0.5;
constexpr uint32 MinimumLitPixels = 400;
constexpr uint32 MinimumShadowPixels = 30;
constexpr uint32 MinimumBackPixels = 50;

Vec3d CenterOf(RayShadowPolyteObject object) noexcept {
    return object == RayShadowPolyteObject::Cube
               ? CenterOf(RayShadowPolyteObject::Lit) + CubeSide * CubeDistance
               : Vec3d(0.0, (static_cast<double>(object) - 1.5) * SphereSpacing, 0.0);
}

// 광선이 구에 처음 닿는 거리다. 닿지 않으면 음수다.
double SphereDistance(const Vec3d& start, const Vec3d& direction, const Vec3d& center) noexcept {
    const Vec3d toCenter = center - start;
    const double along = Dot(toCenter, direction);
    const double inside = SphereRadius * SphereRadius - (Dot(toCenter, toCenter) - along * along);
    return inside < 0.0 ? -1.0 : along - PlatformMath::Sqrt(inside);
}

// 반변이 half인 상자에 닿는 거리다. 닿지 않으면 음수다. 축에 나란한 상자다.
double CubeHit(const Vec3d& start, const Vec3d& direction, double half) noexcept {
    const Vec3d offset = start - CenterOf(RayShadowPolyteObject::Cube);
    const double starts[] = {offset.x, offset.y, offset.z};
    const double steps[] = {direction.x, direction.y, direction.z};
    double nearest = 0.0;
    double farthest = 1.0e9;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double step = math::Abs(steps[axis]) > 1.0e-9 ? steps[axis] : 1.0e-9;
        const double first = (-half - starts[axis]) / step;
        const double second = (half - starts[axis]) / step;
        nearest = math::Max(nearest, math::Min(first, second));
        farthest = math::Min(farthest, math::Max(first, second));
    }

    return nearest <= farthest ? nearest : -1.0;
}

// 픽셀 하나가 보는 것이다. 윤곽에 가까우면 found가 거짓이다.
struct Seen {
    bool found = false;
    RayShadowPolyteObject object = RayShadowPolyteObject::Count;
    double cosine = 0.0;
    // 상자가 해를 가리는가와, 그 답이 뚜렷한가다.
    bool shadowed = false;
    bool certain = false;
};

Seen Look(const Vec3d& start, const Vec3d& direction) noexcept {
    Seen seen;
    const bool cube = CubeHit(start, direction, CubeHalf - CubeMargin) >= 0.0;
    const bool nearCube = CubeHit(start, direction, CubeHalf + CubeMargin) >= 0.0;
    if (nearCube) {
        // 구에 박힌 자리에서는 구가 상자의 앞에 보일 수 있다.
        const double front = CubeHit(start, direction, CubeHalf) + CubeMargin;
        const double sphere =
            SphereDistance(start, direction, CenterOf(RayShadowPolyteObject::Lit));
        seen.found = cube && (sphere <= 0.0 || sphere > front);
        seen.object = RayShadowPolyteObject::Cube;
        return seen;
    }

    for (uint32 index = 0; index < static_cast<uint32>(RayShadowPolyteObject::Cube); ++index) {
        const RayShadowPolyteObject object = static_cast<RayShadowPolyteObject>(index);
        const double distance = SphereDistance(start, direction, CenterOf(object));
        if (distance > 0.0) {
            const Vec3d position = start + direction * distance;
            const Vec3d normal = (position - CenterOf(object)) * (1.0 / SphereRadius);
            seen.found = -Dot(normal, direction) > MinimumFacing;
            seen.object = object;
            seen.cosine = Dot(normal, ToSun);
            seen.shadowed = CubeHit(position, ToSun, CubeHalf - CubeMargin) >= 0.0;
            seen.certain = seen.shadowed || CubeHit(position, ToSun, CubeHalf + CubeMargin) < 0.0;
        }
    }

    return seen;
}

// 빛을 받을 픽셀 가운데 밝은 것의 수다.
struct Share {
    uint32 pixels = 0;
    uint32 bright = 0;

    void Add(bool isBright) noexcept {
        ++pixels;
        bright += isBright ? 1u : 0u;
    }

    double Bright() const noexcept {
        return pixels != 0 ? static_cast<double>(bright) / pixels : -1.0;
    }
};

bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

struct Comparison {
    // 물체마다 해를 보는 픽셀과, 상자의 그림자에 든 픽셀이다.
    Share lit[RayShadowPolyteObjects];
    Share shadowed[RayShadowPolyteObjects];
};

// image의 밝기를 그림자 없는 unshadowed와 견준다.
Comparison Compare(const RayShadowPolyteImages& images, RayShadowPolyteImage unshadowed,
                   RayShadowPolyteImage image) noexcept {
    const render::ViewDesc view = MakeRayShadowPolyteView();
    const radia_test::RadiaCameraRays rays(view, RayShadowPolyteSceneSize);
    Comparison result;
    for (int32 y = 0; y < RayShadowPolyteSceneSize.y; ++y) {
        for (int32 x = 0; x < RayShadowPolyteSceneSize.x; ++x) {
            const usize pixel = static_cast<usize>(y * RayShadowPolyteSceneSize.x + x);
            const Seen seen = Look(view.cameraLocation, rays.DirectionOf(x, y));
            const double unlit =
                radia_test::PixelColor(images.Of(RayShadowPolyteImage::Unlit), pixel).x;
            const double full = radia_test::PixelColor(images.Of(unshadowed), pixel).x - unlit;
            if (!seen.found || !seen.certain || seen.cosine < MinimumLit ||
                !(full > MinimumLight)) {
                continue;
            }

            const double light = radia_test::PixelColor(images.Of(image), pixel).x - unlit;
            Share* const shares = seen.shadowed ? result.shadowed : result.lit;
            shares[static_cast<uint32>(seen.object)].Add(light > full * HalfLit);
        }
    }

    return result;
}

} // namespace

Mat4d RayShadowPolyteTransform(RayShadowPolyteObject object) noexcept {
    // 보통 상자의 메시는 한 변이 100 cm다.
    const double scale = object == RayShadowPolyteObject::Cube ? CubeHalf / 50.0 : SphereScale;
    return Mat4d::Scale(Vec3d::Splat(scale)) * Mat4d::Translation(CenterOf(object));
}

render::RenderLightDesc RayShadowPolyteLight(RayShadowPolyteImage image) noexcept {
    const bool traced = image != RayShadowPolyteImage::Unshadowed &&
                        image != RayShadowPolyteImage::CoarseUnshadowed;
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.castShadows = traced;
    desc.rayShadow =
        traced ? render::RenderRayShadowMode::Enabled : render::RenderRayShadowMode::Disabled;
    desc.rayShadowSamples = 1;
    desc.direction = ToSun;
    desc.tangent = radia_test::RadiaLightTangent(ToSun);
    desc.color = Vec3d(3.0, 2.5, 2.0);
    return desc;
}

render::RendererSystemSettings RayShadowPolyteSettings(RayShadowPolyteImage image) noexcept {
    render::RendererSystemSettings settings;
    render::RayShadowSettings& shadows = settings.rayShadows;
    shadows.denoiser.enabled = false;
    if (image == RayShadowPolyteImage::Fixed || image == RayShadowPolyteImage::OneSidedFixed ||
        image == RayShadowPolyteImage::CoarseFixed) {
        shadows.polyteErrorScale = 0.0f;
    }

    if (image == RayShadowPolyteImage::Capped) {
        shadows.polyteErrorMaxDistance = shadows.selfIntersectionDistance * 0.5f;
    }

    shadows.twoSided =
        image != RayShadowPolyteImage::OneSidedFixed && image != RayShadowPolyteImage::OneSided;
    settings.polyte.loadAllPages = true;
    settings.polyte.maxPixelsPerEdge =
        image >= RayShadowPolyteImage::CoarseUnshadowed ? CoarsePixelsPerEdge : FinePixelsPerEdge;

    return settings;
}

render::ViewDesc MakeRayShadowPolyteView() noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(RayShadowPolyteSceneSize);
    view.cameraLocation = Camera;
    view.cameraRotation = Rotator<double>(CameraPitch, 0.0, 0.0);
    view.horizontalFov = math::DegreesToRadians(CameraFovDegrees);
    view.renderPath = render::RenderPath::Deferred;
    return view;
}

void CheckRayShadowPolyteScene(const RayShadowPolyteImages& images, bool keepsNearLimit,
                               RayShadowPolyteCheckFn check) noexcept {
    using Image = RayShadowPolyteImage;
    using Object = RayShadowPolyteObject;
    const auto at = [](Object object) noexcept { return static_cast<uint32>(object); };
    const Comparison fixed = Compare(images, Image::Unshadowed, Image::Fixed);
    const Comparison widened = Compare(images, Image::Unshadowed, Image::Widened);
    const Comparison coarseFixed = Compare(images, Image::CoarseUnshadowed, Image::CoarseFixed);
    const Comparison coarseWidened = Compare(images, Image::CoarseUnshadowed, Image::CoarseWidened);
    constexpr const char* Names[] = {"lit", "subsurface", "two sided", "exact"};
    for (uint32 index = 0; index < at(Object::Cube); ++index) {
        printf("    scene RS Polyte %s sphere: %u lit pixels, bright share fixed %.4f, widened "
               "%.4f; coarse fixed %.4f, widened %.4f\n",
               Names[index], widened.lit[index].pixels, fixed.lit[index].Bright(),
               widened.lit[index].Bright(), coarseFixed.lit[index].Bright(),
               coarseWidened.lit[index].Bright());
        check(widened.lit[index].pixels >= MinimumLitPixels,
              "scene RS Polyte sees enough lit pixels of every sphere");
    }

    // 고정 거리에서는 큰 대체 메시의 뒷면에 막히고, 늘린 거리에서는 막히지 않는다.
    constexpr Object Repaired[] = {Object::Lit, Object::Subsurface};
    for (const Object object : Repaired) {
        check(fixed.lit[at(object)].Bright() < 0.1,
              "scene RS Polyte spheres shadow themselves with the fixed distance");
        if (keepsNearLimit) {
            check(widened.lit[at(object)].Bright() > 0.995,
                  "scene RS Polyte spheres are lit with the widened distance");
        }
    }

    // 박아 놓은 상자의 그림자는 그대로 남는다.
    const Share& contact = widened.shadowed[at(Object::Lit)];
    printf("    scene RS Polyte contact shadow: %u pixels, bright share %.4f\n", contact.pixels,
           contact.Bright());
    check(contact.pixels >= MinimumShadowPixels && contact.Bright() < 0.02,
          "scene RS Polyte keeps the contact shadow of a closed mesh");

    // 양면 머티리얼은 뒷면이 늘 막으므로 고치지 못한다(7.3.1절의 표).
    check(widened.lit[at(Object::TwoSided)].Bright() < 0.1,
          "scene RS Polyte two sided surfaces still meet their back faces");

    // 원본을 그대로 그리고 대체 메시도 같으면 고정 거리로도 자기를 가리지 않는다.
    check(fixed.lit[at(Object::Exact)].Bright() > 0.995,
          "scene RS Polyte surfaces without an error are lit with the fixed distance");

    // 거친 cluster의 오차만으로도 거리가 늘어난다.
    check(coarseFixed.lit[at(Object::Exact)].Bright() < 0.9,
          "scene RS Polyte coarse clusters shadow themselves with the fixed distance");
    if (keepsNearLimit) {
        check(coarseWidened.lit[at(Object::Exact)].Bright() > 0.99,
              "scene RS Polyte widens the distance by the error of the drawn clusters");
    }

    // 어긋남이 없거나 거리를 늘리지 않는 픽셀은 값이 그대로다.
    const render::ViewDesc view = MakeRayShadowPolyteView();
    const radia_test::RadiaCameraRays rays(view, RayShadowPolyteSceneSize);
    constexpr usize PixelBytes = 4 * sizeof(uint16);
    uint32 same[RayShadowPolyteObjects] = {};
    uint32 compared[RayShadowPolyteObjects] = {};
    for (int32 y = 0; y < RayShadowPolyteSceneSize.y; ++y) {
        for (int32 x = 0; x < RayShadowPolyteSceneSize.x; ++x) {
            const Seen seen = Look(view.cameraLocation, rays.DirectionOf(x, y));
            const bool keeps = seen.object == Object::Cube || seen.object == Object::Exact ||
                               (seen.object == Object::Subsurface && seen.cosine < -0.05);
            if (seen.found && keeps) {
                const usize byte =
                    static_cast<usize>(y * RayShadowPolyteSceneSize.x + x) * PixelBytes;
                ++compared[at(seen.object)];
                same[at(seen.object)] +=
                    platform::MemoryEquals(images.Of(Image::Fixed).Data() + byte,
                                           images.Of(Image::Widened).Data() + byte, PixelBytes)
                        ? 1u
                        : 0u;
            }
        }
    }

    constexpr Object Unchanged[] = {Object::Cube, Object::Exact, Object::Subsurface};
    for (const Object object : Unchanged) {
        const uint32 index = at(object);
        printf("    scene RS Polyte unchanged pixels of object %u: %u of %u\n", index, same[index],
               compared[index]);
        check(compared[index] >= MinimumBackPixels && same[index] == compared[index],
              "scene RS Polyte leaves pixels without an error as they were");
    }

    check(SameBytes(images.Of(Image::Capped), images.Of(Image::Fixed)),
          "scene RS Polyte never goes beyond the longest distance");
    check(SameBytes(images.Of(Image::OneSided), images.Of(Image::OneSidedFixed)),
          "scene RS Polyte does not depend on the error when back faces do not block");
}

} // namespace sandbox
