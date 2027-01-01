#include "MaterialSceneRayHit.h"

#include "RaySurfaceComparison.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

// 견주는 픽셀의 최소 수다. 적으면 장면이 비었다.
constexpr uint32 RayHitMinimumPixels = 2000;
// 머티리얼 하나가 덮어야 하는 픽셀 수다.
constexpr uint32 RayHitMaterialPixels = 400;
// 다층 표면의 값에 두는 허용 오차다.
constexpr float RayHitLayeredTolerance = 0.01f;

constexpr const char* RayHitKindNames[RaySurfaceKindCount] = {
    "scene RH diffuse", "scene RH specular", "scene RH roughness", "scene RH normal",
    "scene RH emissive"};
constexpr const char* RayHitKindChecks[RaySurfaceKindCount] = {
    "scene RH rays find the diffuse color of the raster",
    "scene RH rays find the specular color of the raster",
    "scene RH rays find the roughness of the raster",
    "scene RH rays find the shading normal of the raster",
    "scene RH rays find the emissive color of the raster"};

// M_PolyteAttributes는 기본색의 파랑이 정점 색 1이다. 다른 머티리얼은 0.3이다.
bool IsAttributePixel(const RaySurfaceImages& images, int32 pixel) noexcept {
    return RasterBaseColor(images, pixel, 2) > 0.9f;
}

// M_PolyteAttributes의 빨강과 초록 emissive는 UV의 화면 기울기다. 광선의 기울기는 폭에서 구해
// 래스터와 다르다.
bool IsDerivativeChannel(const RaySurfaceImages& images, int32 pixel, uint32 channel) noexcept {
    return channel < 2 && IsAttributePixel(images, pixel);
}

RaySurfaceImages ImagesOf(const RayHitSceneReadback& run, uint32 kind) noexcept {
    RaySurfaceImages images;
    images.width = run.size;
    images.height = run.size;
    images.gbufferA = run.gbufferA.View();
    images.gbufferB = run.gbufferB.View();
    images.gbufferC = run.gbufferC.View();
    images.color = run.frames[RayHitSceneRaster].View();
    images.rays = run.frames[RayHitSceneRays + kind].View();
    return images;
}

// 래스터가 머티리얼마다 충분한 픽셀을 그렸는가다.
bool DrawsEveryMaterial(const RaySurfaceImages& images) noexcept {
    uint32 plain = 0;
    uint32 attributes = 0;
    uint32 unlit = 0;
    for (int32 pixel = 0; pixel < images.width * images.height; ++pixel) {
        const float blue = RasterBaseColor(images, pixel, 2);
        const float glow = RaySurfaceChannel(images.color, pixel, 0);
        attributes += blue > 0.9f ? 1u : 0u;
        plain += blue > 0.2f && blue < 0.4f ? 1u : 0u;
        unlit += blue < 0.01f && glow > 0.05f ? 1u : 0u;
    }

    const bool ok = plain >= RayHitMaterialPixels && attributes >= RayHitMaterialPixels * 2 &&
                    unlit >= RayHitMaterialPixels * 2;
    if (!ok) {
        printf("    scene RH: %u plain, %u attribute and %u unlit pixels\n", plain, attributes,
               unlit);
    }

    return ok;
}

struct RayHitLayeredValue {
    Vec3 diffuse;
    Vec3 f0;
    float roughness = 0.0f;
};

// M_LayerA, M_LayerB, 넓이를 0.75 대 0.25로 나눈 M_LayerMix다(각 .rmaterial의 상수).
constexpr RayHitLayeredValue RayHitLayeredValues[RayHitLayeredObjects] = {
    {Vec3(0.7f, 0.15f, 0.1f), Vec3(0.04f, 0.04f, 0.04f), 0.6f},
    {Vec3(0.0f, 0.0f, 0.0f), Vec3(0.9f, 0.6f, 0.3f), 0.35f},
    {Vec3(0.525f, 0.1125f, 0.075f), Vec3(0.255f, 0.18f, 0.105f), 0.5375f}};

// 사각형 가운데의 픽셀이다. 카메라는 원점에서 +X를 본다.
int32 LayeredPixel(const RayHitSceneReadback& run, RayHitLayeredObject object) noexcept {
    const Vec3d center = RayHitLayeredTransform(object).GetTranslation();
    const double x = (center.y / center.x * 0.5 + 0.5) * run.size;
    const double y = (0.5 - center.z / center.x * 0.5) * run.size;
    return static_cast<int32>(y) * run.size + static_cast<int32>(x);
}

bool ShowsLayeredValue(const RayHitSceneReadback& run, RaySurfaceKind kind,
                       RayHitLayeredObject object) noexcept {
    const RayHitLayeredValue& value = RayHitLayeredValues[static_cast<uint32>(object)];
    Vec3 expected;
    switch (kind) {
    case RaySurfaceKind::Diffuse:
        expected = value.diffuse;
        break;
    case RaySurfaceKind::Specular:
        expected = value.f0;
        break;
    case RaySurfaceKind::Roughness:
        expected = Vec3::Splat(value.roughness);
        break;
    case RaySurfaceKind::Normal:
        // 앞면이 카메라를 본다.
        expected = Vec3(0.0f, 0.5f, 0.5f);
        break;
    default:
        break;
    }

    const Span<const uint8> image = run.frames[RayHitSceneRays + static_cast<uint32>(kind)].View();
    const int32 pixel = LayeredPixel(run, object);
    bool same = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        // NaN도 틀린 값이다.
        same = same && math::Abs(RaySurfaceChannel(image, pixel, channel) - expected[channel]) <
                           RayHitLayeredTolerance;
    }

    if (!same) {
        printf("    %s, layered object %u: (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f)\n",
               RayHitKindNames[static_cast<uint32>(kind)], static_cast<uint32>(object),
               static_cast<double>(RaySurfaceChannel(image, pixel, 0)),
               static_cast<double>(RaySurfaceChannel(image, pixel, 1)),
               static_cast<double>(RaySurfaceChannel(image, pixel, 2)),
               static_cast<double>(expected[0]), static_cast<double>(expected[1]),
               static_cast<double>(expected[2]));
    }

    return same;
}

void CheckLayeredRayHits(const RayHitSceneReadback& run, RayHitSceneCheck check) noexcept {
    bool same = true;
    for (uint32 kind = 0; kind < RaySurfaceKindCount; ++kind) {
        for (uint32 object = 0; object < RayHitLayeredObjects; ++object) {
            same = ShowsLayeredValue(run, static_cast<RaySurfaceKind>(kind),
                                     static_cast<RayHitLayeredObject>(object)) &&
                   same;
        }
    }

    check(same, "scene RH rays find the weighted sum of the layered closures");
}

// 피치 90도인 사각형의 앞면이 카메라를 본다.
Mat4d PlaceRayHitPlane(const Vec3d& scale, const Rotator<double>& rotation,
                       const Vec3d& position) noexcept {
    return Mat4d::Scale(scale) * MakeRotation(rotation.ToQuaternion()) *
           Mat4d::Translation(position);
}

} // namespace

Mat4d RayHitSceneTransform(RayHitSceneObject object) noexcept {
    const Vec3d scale(1.5, 1.5, 1.0);
    switch (object) {
    case RayHitSceneObject::Wall:
        return PlaceRayHitPlane(Vec3d(16.0, 16.0, 1.0), Rotator<double>(90.0, 0.0, 0.0),
                                Vec3d(550.0, 0.0, 0.0));
    case RayHitSceneObject::Attributes:
        return PlaceRayHitPlane(scale, Rotator<double>(90.0, 25.0, 0.0),
                                Vec3d(300.0, -180.0, 110.0));
    case RayHitSceneObject::Mirrored:
        return PlaceRayHitPlane(Vec3d(-1.5, 1.5, 1.0), Rotator<double>(70.0, 0.0, 0.0),
                                Vec3d(300.0, 100.0, -110.0));
    case RayHitSceneObject::TwoSided:
        return PlaceRayHitPlane(scale, Rotator<double>(90.0, 155.0, 0.0), Vec3d(300.0, 0.0, 110.0));
    case RayHitSceneObject::Texture:
        return PlaceRayHitPlane(scale, Rotator<double>(65.0, 0.0, 0.0), Vec3d(300.0, 180.0, 110.0));
    case RayHitSceneObject::MirroredTwoSided:
        return PlaceRayHitPlane(Vec3d(-1.5, 1.5, 1.0), Rotator<double>(90.0, 155.0, 0.0),
                                Vec3d(300.0, 245.0, -110.0));
    default:
        return PlaceRayHitPlane(scale, Rotator<double>(90.0, 0.0, 0.0),
                                Vec3d(300.0, -100.0, -110.0));
    }
}

Mat4d RayHitLayeredTransform(RayHitLayeredObject object) noexcept {
    const double side = (static_cast<double>(object) - 1.0) * 190.0;
    return PlaceRayHitPlane(Vec3d(1.5, 1.5, 1.0), Rotator<double>(90.0, 0.0, 0.0),
                            Vec3d(300.0, side, 0.0));
}

void CheckRayHitScene(const RayHitSceneReadback& run, RayHitSceneCheck check) noexcept {
    if (!run.traces) {
        return;
    }

    check(run.present && run.frames.Size() == RayHitSceneFrames, "scene RH draws its frames");
    if (!run.present || run.frames.Size() != RayHitSceneFrames) {
        return;
    }

    if (run.layered) {
        CheckLayeredRayHits(run, check);
        return;
    }

    check(DrawsEveryMaterial(ImagesOf(run, 0)), "scene RH draws every material");
    for (uint32 kind = 0; kind < RaySurfaceKindCount; ++kind) {
        const RaySurfaceImages images = ImagesOf(run, kind);
        const RaySurfaceFilter filter{&IsDerivativeChannel, {}};
        const RaySurfaceDifference difference = CompareRaySurface(
            images, static_cast<RaySurfaceKind>(kind),
            static_cast<RaySurfaceKind>(kind) == RaySurfaceKind::Emissive ? filter
                                                                          : RaySurfaceFilter{});
        check(ReportRaySurface(RayHitKindNames[kind], images, difference, RayHitMinimumPixels),
              RayHitKindChecks[kind]);
    }
}

} // namespace sandbox
