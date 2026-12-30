#include "MaterialScenePathSmoke.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathTracingReference.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using platform::PlatformMath;
using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

const PathTranslucencyBox SmokeFloor[] = {
    {Vec3d(0.0, 0.0, -20.0), Vec3d(200.0, 200.0, 20.0), PathTranslucencyMaterial::LitConstant}};
// 연기의 자리다. 머티리얼은 쓰지 않는다.
const PathTranslucencyBox SmokePlace = {Vec3d(0.0, 0.0, 110.0), Vec3d::Splat(100.0)};

// M_VolumeConstant의 값이다. 소멸과 발광은 local 1마다다.
constexpr double SmokeLocalHalf = 256.0;
constexpr double SmokeLocalExtinction = 0.002;
constexpr double SmokeExtinction = SmokeLocalExtinction * SmokeLocalHalf / 100.0;
const Vec3d SmokeAlbedo(0.8, 0.6, 0.4);
// 발광 ÷ 소멸이다. 끝없이 두꺼운 연기의 밝기다.
const Vec3d SmokeGlow(1.0, 0.0, 0.0);
constexpr int32 SmokeResolution = 16;
constexpr float SmokeVoxelSize = 1.0f;
// 격자가 한 축에 큰 칸 일곱이 된다.
constexpr float SmokeGridVoxelSize = 2.0f;
constexpr float SmokeLightIntensity = 1.5f;

constexpr uint32 SmokePixelStep = 2;
constexpr uint32 SmokeSteps = 24;
// 산란한 빛이 떠나는 방향을 공 위에 고르게 놓은 수다.
constexpr uint32 SmokeDirections = 48;
constexpr double SmokeFloorValue = 0.02;
// 바닥에서 이만큼(cm) 안을 지나는 광선은 픽셀 필터가 바닥과 섞을 수 있다.
constexpr double SmokeFloorMargin = 12.0;
constexpr double SmokeAverageTolerance = 0.04;
constexpr uint32 SmokeMinimumPixels = 40;

enum SmokeGroup : uint32 {
    FloorBehind,
    FloorShaded,
    SmokeAlone,
    SmokeGroups
};

constexpr const char* SmokeGroupNames[SmokeGroups] = {"floor behind smoke", "floor in its shadow",
                                                      "smoke"};

// 연기 안이나 표면 위의 자리에서 연기를 지나는 길이다.
double SmokeLength(const Vec3d& start, const Vec3d& direction) noexcept {
    const PathBoxFace face = EnterPathBox(SmokePlace, start, direction, 0.0);
    if (face.distance < 0.0) {
        return 0.0;
    }

    double leave = 1.0e9;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double edge = direction[axis] < 0.0 ? -SmokePlace.half[axis] : SmokePlace.half[axis];
        if (math::Abs(direction[axis]) > 1.0e-9) {
            leave =
                math::Min(leave, (SmokePlace.center[axis] + edge - start[axis]) / direction[axis]);
        }
    }

    return math::Max(leave - face.distance, 0.0);
}

double SmokePassed(double length) noexcept {
    return PlatformMath::Exp(-SmokeExtinction * length);
}

// place에서 모든 방향으로 본 연기의 발광의 평균이다. 산란한 광선이 다시 만나는 빛이다.
Vec3d SmokeGlowAround(const Vec3d& place) noexcept {
    constexpr double GoldenAngle = 2.3999632297286533;
    double sum = 0.0;
    for (uint32 index = 0; index < SmokeDirections; ++index) {
        const double height = 1.0 - 2.0 * (index + 0.5) / SmokeDirections;
        const double across = math::Sqrt(1.0 - height * height);
        const double angle = (index + 0.5) * GoldenAngle;
        const Vec3d direction(across * PlatformMath::Cos(angle), across * PlatformMath::Sin(angle),
                              height);
        sum += 1.0 - SmokePassed(SmokeLength(place, direction));
    }

    return SmokeGlow * (sum / SmokeDirections);
}

// 광선이 연기에서 받는 빛이다. 스스로 낸 빛, 한 번 산란한 햇빛, 한 번 산란한 발광이다.
Vec3d SmokeAlong(const render::RenderLightDesc& sun, const Vec3d& start,
                 const Vec3d& direction) noexcept {
    const double length = SmokeLength(start, direction);
    const double enter = EnterPathBox(SmokePlace, start, direction, 0.0).distance;
    const double width = length / SmokeSteps;
    const Vec3d lit = sun.color * (SmokeLightIntensity / (4.0 * math::Pi<double>));
    Vec3d color = SmokeGlow * (1.0 - SmokePassed(length));
    for (uint32 step = 0; step < SmokeSteps; ++step) {
        const Vec3d place = start + direction * (enter + (step + 0.5) * width);
        const double met = SmokePassed(step * width) - SmokePassed((step + 1) * width);
        const Vec3d incoming =
            lit * SmokePassed(SmokeLength(place, sun.direction)) + SmokeGlowAround(place);
        color = color + SmokeAlbedo * incoming * met;
    }

    return color;
}

struct SmokeAnswer {
    Vec3d color;
    // SmokeGroups이면 견주지 않는다.
    uint32 group = SmokeGroups;
};

SmokeAnswer SmokePixel(const render::RenderLightDesc& sun, const RadiaCameraRays& rays,
                       const Vec3d& camera, uint32 column, uint32 row) noexcept {
    const PathTranslucencyBox& floor = SmokeFloor[0];
    const Vec3d direction = rays.DirectionOf(column, row);
    const double length = SmokeLength(camera, direction);
    const PathBoxFace face = EnterPathBox(floor, camera, direction, 0.0);
    SmokeAnswer answer;
    if (face.distance > 0.0) {
        constexpr uint32 UpAxis = 2;
        const Vec3d position = camera + direction * face.distance;
        const double shade = SmokeLength(position, sun.direction);
        if (face.axis == UpAxis && (length > 0.0 || shade > 0.0) &&
            PathBoxFillsPixel(floor, rays, camera, column, row, UpAxis)) {
            const PathReferenceSurface surface{position, Vec3d(0.0, 0.0, 1.0), direction * -1.0};
            answer.color = (Vec3d::Splat(radia_test::RadiaSceneEmissive) +
                            PathReferenceLight(surface, sun) * SmokePassed(shade)) *
                               SmokePassed(length) +
                           SmokeAlong(sun, camera, direction);
            answer.group = length > 0.0 ? FloorBehind : FloorShaded;
        }
    } else if (length > 0.0 &&
               EnterPathBox(floor, camera, direction, SmokeFloorMargin).distance < 0.0) {
        answer.color = SmokeAlong(sun, camera, direction);
        answer.group = SmokeAlone;
    }

    return answer;
}

} // namespace

bool PathSceneHasSmoke(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Smoke;
}

Span<const PathTranslucencyBox> PathSmokeBoxes() noexcept {
    return SmokeFloor;
}

render::RenderLightDesc PathSmokeLight() noexcept {
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = radia_test::RadiaSceneToSun();
    sun.tangent = radia_test::RadiaLightTangent(sun.direction);
    sun.color = Vec3d(6.0, 5.0, 4.0);
    sun.castShadows = true;
    sun.castVolumetricShadow = true;
    sun.volumetricScatteringIntensity = SmokeLightIntensity;
    return sun;
}

render::RenderHeterogeneousVolumeDesc PathSmokeVolume(render::RenderMaterialId material) noexcept {
    const float half = static_cast<float>(SmokeLocalHalf);
    render::RenderHeterogeneousVolumeDesc desc;
    desc.localToWorld = Mat4d::Scale(SmokePlace.half * (1.0 / SmokeLocalHalf)) *
                        Mat4d::Translation(SmokePlace.center);
    desc.localBoundsOrigin = Vec3(0.0f, 0.0f, 0.0f);
    desc.localBoundsExtent = Vec3(half, half, half);
    desc.voxelResolution = IntVec3(SmokeResolution, SmokeResolution, SmokeResolution);
    desc.pivotAtCentroid = true;
    desc.minimumVoxelSize = SmokeVoxelSize;
    desc.material = material;
    // 경로 추적은 이 설정과 상관없이 빛을 가린다.
    desc.castShadow = false;
    return desc;
}

void SetPathSmokeSettings(render::PathTracingSystemSettings& settings) noexcept {
    settings.heterogeneousVoxelSize = SmokeGridVoxelSize;
}

void CheckPathSmoke(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(PathTracingSceneContent::Smoke, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const render::RenderLightDesc sun = PathSmokeLight();
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    RadiaFaceSum groups[SmokeGroups];
    for (uint32 row = 0; row < height; row += SmokePixelStep) {
        for (uint32 column = 0; column < width; column += SmokePixelStep) {
            const SmokeAnswer answer = SmokePixel(sun, rays, view.cameraLocation, column, row);
            if (answer.group < SmokeGroups) {
                const usize index = static_cast<usize>(row) * width + column;
                groups[answer.group].Add(PixelColor(run.Of(PathTracingSceneImage::Full), index),
                                         answer.color);
            }
        }
    }

    bool enough = true;
    bool right = true;
    for (uint32 group = 0; group < SmokeGroups; ++group) {
        Vec3d value = groups[group].AverageValue();
        const Vec3d expected = groups[group].AverageExpected();
        // 바닥에서 튕긴 광선이 만난 연기의 발광은 답에 없다. 발광은 빨강에만 있다.
        value.x = group == SmokeAlone ? value.x : math::Clamp(expected.x, 0.0, value.x);
        const double error = LargestRelativeError(value, expected, SmokeFloorValue);
        printf("        %s: %u pixels, (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f), "
               "error %.4f\n",
               SmokeGroupNames[group], groups[group].count, value.x, value.y, value.z, expected.x,
               expected.y, expected.z, error);
        enough = enough && groups[group].count >= SmokeMinimumPixels;
        right = right && error <= SmokeAverageTolerance;
    }

    check(enough, "scene PA shows every part of the smoke");
    check(right, "scene PA the smoke glows, scatters the sun and dims what lies behind it");
}

} // namespace sandbox
