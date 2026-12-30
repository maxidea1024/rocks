#include "MaterialScenePathHoldout.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathFog.h"
#include "MaterialScenePathVolume.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestError;
using radia_test::PixelAlpha;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;

constexpr double PlateHalf = 2.0;

// 차례는 HoldoutGroup과 같다.
const PathTranslucencyBox HoldoutBoxes[] = {
    {Vec3d(0.0, 0.0, -20.0), Vec3d(400.0, 400.0, 20.0), PathTranslucencyMaterial::UnlitConstant},
    {Vec3d(-230.0, -30.0, 40.0), Vec3d(50.0, 50.0, 40.0), PathTranslucencyMaterial::UnlitConstant,
     true, true},
    {Vec3d(-190.0, 180.0, 150.0), Vec3d(75.0, 60.0, PlateHalf),
     PathTranslucencyMaterial::AlphaHoldout},
    // 뒤에 아무것도 없다.
    {Vec3d(-20.0, 150.0, 310.0), Vec3d(PlateHalf, 130.0, 60.0),
     PathTranslucencyMaterial::Translucent, true, true},
    {Vec3d(-60.0, -60.0, 60.0), Vec3d(80.0, 75.0, PlateHalf), PathTranslucencyMaterial::Modulate,
     true, true},
    {Vec3d(-40.0, 230.0, 60.0), Vec3d(90.0, 60.0, PlateHalf),
     PathTranslucencyMaterial::ThinTranslucent, true, true},
    {Vec3d(130.0, 60.0, 60.0), Vec3d(70.0, 70.0, 60.0), PathTranslucencyMaterial::Glass, true,
     true}};
constexpr usize HoldoutBoxCount = sizeof(HoldoutBoxes) / sizeof(HoldoutBoxes[0]);
static_assert(HoldoutBoxCount == PathTranslucencyMaxBoxes);

// 픽셀에서 처음 만난 상자로 묶는다. 마지막은 빈 자리다.
constexpr usize HoldoutGroups = HoldoutBoxCount + 1;
const char* const HoldoutGroupNames[HoldoutGroups] = {"floor",
                                                      "held box",
                                                      "holdout material",
                                                      "held plate over nothing",
                                                      "held modulate plate",
                                                      "held thin plate",
                                                      "held glass",
                                                      "nothing"};

// TestContent의 머티리얼이 갖는 값이다.
const Vec3d FloorEmissive(0.25, 0.5, 0.75);
constexpr double PlateOpacity = 0.35;
const Vec3d ModulateColor(0.5, 0.8, 0.3);
constexpr double ThinCoverage = 0.8;

// 필터(폭 3픽셀)가 닿는 자리다.
constexpr double FilterHalf = 1.5;
constexpr double HoldoutTolerance = 0.005;
constexpr uint32 HoldoutMinimumPixels = 80;
constexpr double FogFloorMargin = 12.0;
constexpr uint32 FogSteps = 64;
constexpr double FogAverageTolerance = 0.01;
constexpr double FogPixelTolerance = 0.05;

struct HoldoutLook {
    Vec3d color = Vec3d::Zero();
    // 1이 빈 자리다.
    double alpha = 0.0;
    usize group = HoldoutBoxCount;
};

// holdout인 상자가 그대로 지나가게 하는 비율이다. 굴절하는 유리는 불투명하게 가린다.
Vec3d TransparencyOf(PathTranslucencyMaterial material) noexcept {
    Vec3d transparency = Vec3d::Zero();
    if (material == PathTranslucencyMaterial::AlphaHoldout ||
        material == PathTranslucencyMaterial::Translucent) {
        transparency = Vec3d::Splat(1.0 - PlateOpacity);
    } else if (material == PathTranslucencyMaterial::Modulate) {
        transparency = ModulateColor;
    } else if (material == PathTranslucencyMaterial::ThinTranslucent) {
        transparency = Vec3d::Splat(1.0 - ThinCoverage);
    }

    return transparency;
}

double AverageOf(const Vec3d& value) noexcept {
    return (value.x + value.y + value.z) / 3.0;
}

HoldoutLook LookAlong(const Vec3d& start, const Vec3d& direction) noexcept {
    HoldoutLook look;
    Vec3d weight = Vec3d::Splat(1.0);
    double last = 0.0;
    for (usize step = 0; step <= HoldoutBoxCount; ++step) {
        usize nearest = HoldoutBoxCount;
        double distance = 1.0e9;
        for (usize box = 0; box < HoldoutBoxCount; ++box) {
            const double enter = EnterPathBox(HoldoutBoxes[box], start, direction, 0.0).distance;
            if (enter > last && enter < distance) {
                nearest = box;
                distance = enter;
            }
        }

        look.group = step == 0 ? nearest : look.group;
        if (nearest == HoldoutBoxCount) {
            look.alpha += AverageOf(weight);
            break;
        }

        if (nearest == 0) {
            look.color = weight * FloorEmissive;
            break;
        }

        const Vec3d passed = TransparencyOf(HoldoutBoxes[nearest].material);
        look.alpha += AverageOf(weight * (Vec3d::Splat(1.0) - passed));
        weight = weight * passed;
        last = distance;
    }

    return look;
}

// 상자의 꼭짓점 하나라도 필터의 네 귀를 지나는 광선 안에 있는가다. sides는 이웃한 귀의 광선이 놓인
// 평면이고, 법선은 안쪽을 본다.
bool HasBoxCorner(const Vec3d& start, const Vec3d (&sides)[4]) noexcept {
    bool found = false;
    for (const PathTranslucencyBox& box : HoldoutBoxes) {
        for (uint32 corner = 0; corner < 8; ++corner) {
            const Vec3d toward = box.center - start +
                                 Vec3d((corner & 1u) != 0u ? box.half.x : -box.half.x,
                                       (corner & 2u) != 0u ? box.half.y : -box.half.y,
                                       (corner & 4u) != 0u ? box.half.z : -box.half.z);
            bool inside = true;
            for (const Vec3d& side : sides) {
                inside = inside && Dot(side, toward) >= 0.0;
            }

            found = found || inside;
        }
    }

    return found;
}

// 필터 안이 모두 같은 답인가다. 네 귀의 답이 같아야 한다. 상자는 볼록하고 필터보다 넓으므로, 네
// 귀를 피해 들어오는 것은 상자의 꼭짓점뿐이다.
bool IsEven(const RadiaCameraRays& rays, const Vec3d& start, uint32 column, uint32 row,
            const HoldoutLook& middle) noexcept {
    // 필터의 둘레를 도는 차례다.
    constexpr double Around[4][2] = {{-FilterHalf, -FilterHalf},
                                     {FilterHalf, -FilterHalf},
                                     {FilterHalf, FilterHalf},
                                     {-FilterHalf, FilterHalf}};
    Vec3d corners[4];
    bool even = true;
    for (uint32 corner = 0; corner < 4; ++corner) {
        corners[corner] = rays.DirectionOf(column + Around[corner][0], row + Around[corner][1]);
        const HoldoutLook other = LookAlong(start, corners[corner]);
        even = even && other.group == middle.group &&
               LargestError(other.color, middle.color) < 1.0e-9 &&
               math::Abs(other.alpha - middle.alpha) < 1.0e-9;
    }

    if (!even) {
        return false;
    }

    const Vec3d center = rays.DirectionOf(column, row);
    Vec3d sides[4];
    for (uint32 corner = 0; corner < 4; ++corner) {
        const Vec3d normal = Cross(corners[corner], corners[(corner + 1) % 4]);
        sides[corner] = Dot(normal, center) < 0.0 ? normal * -1.0 : normal;
    }

    return !HasBoxCorner(start, sides);
}

} // namespace

bool PathSceneHoldsOut(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Holdout ||
           content == PathTracingSceneContent::HeldFog;
}

Span<const PathTranslucencyBox> PathHoldoutBoxes() noexcept {
    return HoldoutBoxes;
}

void CheckPathHoldout(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(PathTracingSceneContent::Holdout, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    uint32 counts[HoldoutGroups] = {};
    double worst[HoldoutGroups] = {};
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const HoldoutLook expected =
                LookAlong(view.cameraLocation, rays.DirectionOf(column, row));
            if (!IsEven(rays, view.cameraLocation, column, row, expected)) {
                continue;
            }

            const usize index = static_cast<usize>(row) * width + column;
            double error = 0.0;
            for (const PathTracingSceneImage kind :
                 {PathTracingSceneImage::First, PathTracingSceneImage::Full}) {
                const Array<uint8>& image = run.Of(kind);
                error = math::Max(error, LargestError(PixelColor(image, index), expected.color));
                error = math::Max(error, math::Abs(PixelAlpha(image, index) - expected.alpha));
            }

            ++counts[expected.group];
            worst[expected.group] = math::Max(worst[expected.group], error);
        }
    }

    bool enough = true;
    bool right = true;
    for (usize group = 0; group < HoldoutGroups; ++group) {
        printf("        %s: %u pixels, largest error %.5f\n", HoldoutGroupNames[group],
               counts[group], worst[group]);
        enough = enough && counts[group] >= HoldoutMinimumPixels;
        right = right && worst[group] <= HoldoutTolerance;
    }

    check(enough, "scene PA shows every held out object");
    check(right, "scene PA held out objects give no light and leave their share in the alpha");
}

void CheckPathHeldFog(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept {
    constexpr PathTracingSceneContent Content = PathTracingSceneContent::HeldFog;
    const render::ViewDesc view = MakePathTracingSceneView(Content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Vec3d start = view.cameraLocation;
    const PathFogReference fog(PathSceneFog(Content), start);
    const PathTranslucencyBox& floor = PathVolumeBoxes(Content)[0];
    const Array<uint8>& image = run.Of(PathTracingSceneImage::Full);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    // 0은 바닥, 1은 안개만 있는 자리다.
    uint32 counts[2] = {};
    double sums[2] = {};
    double worst[2] = {};
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const PathBoxFace face = EnterPathBox(floor, start, direction, 0.0);
            const bool shown = face.distance > 0.0;
            const bool clear =
                shown ? PathBoxFillsPixel(floor, rays, start, column, row, face.axis)
                      : EnterPathBox(floor, start, direction, FogFloorMargin).distance < 0.0;
            if (!clear) {
                continue;
            }

            const double passed = shown ? platform::PlatformMath::Exp(-fog.DepthTo(
                                              start, direction, face.distance, FogSteps))
                                        : 0.0;
            const usize index = static_cast<usize>(row) * width + column;
            const double error =
                math::Max(LargestError(PixelColor(image, index), FloorEmissive * passed),
                          math::Abs(PixelAlpha(image, index) - (1.0 - passed)));
            const usize group = shown ? 0 : 1;
            ++counts[group];
            sums[group] += error;
            worst[group] = math::Max(worst[group], error);
        }
    }

    bool right = true;
    for (usize group = 0; group < 2; ++group) {
        const double average = sums[group] / math::Max(counts[group], 1u);
        printf("        %s: %u pixels, average error %.5f, largest %.5f\n",
               group == 0 ? "floor in fog" : "only fog", counts[group], average, worst[group]);
        right = right && counts[group] >= HoldoutMinimumPixels && average <= FogAverageTolerance &&
                worst[group] <= FogPixelTolerance;
    }

    check(right, "scene PA held out fog dims the floor and leaves its share in the alpha");
}

} // namespace sandbox
