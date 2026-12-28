#include "MaterialScenePathTranslucency.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathEnergy.h"
#include "MaterialScenePathHoldout.h"
#include "MaterialScenePathMedium.h"
#include "MaterialScenePathModels.h"
#include "MaterialScenePathScatter.h"
#include "MaterialScenePathSmoke.h"
#include "MaterialScenePathVolume.h"
#include "MaterialScenePathVolumeLit.h"
#include "MaterialScenePathTracingReference.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

constexpr double CubeHalf = 50.0;
constexpr double PlateHalf = 2.0;

// 하늘 → 뒤의 불투명한 상자 → 판의 차례일 필요는 없다. 광선이 만나는 순서는 추적해서 정한다.
const PathTranslucencyBox LayerBoxes[] = {
    {Vec3d(0.0, 0.0, 0.0), Vec3d(5000.0, 5000.0, 5000.0), PathTranslucencyMaterial::SkyDome},
    {Vec3d(0.0, 0.0, -20.0), Vec3d(400.0, 400.0, 20.0), PathTranslucencyMaterial::UnlitConstant},
    {Vec3d(-110.0, 90.0, 190.0), Vec3d(110.0, 90.0, PlateHalf),
     PathTranslucencyMaterial::Translucent},
    {Vec3d(-60.0, 30.0, 110.0), Vec3d(130.0, 110.0, PlateHalf),
     PathTranslucencyMaterial::AlphaComposite},
    {Vec3d(-100.0, 130.0, 50.0), Vec3d(110.0, 190.0, PlateHalf),
     PathTranslucencyMaterial::Modulate},
    // 뒤에 하늘만 있는 판이다.
    {Vec3d(-20.0, 150.0, 310.0), Vec3d(PlateHalf, 130.0, 60.0),
     PathTranslucencyMaterial::Translucent}};

// 하늘 안의 상자 하나다.
const PathTranslucencyBox GlassBoxes[] = {
    {Vec3d(-60.0, 50.0, 100.0), Vec3d::Splat(100.0), PathTranslucencyMaterial::Glass}};
const PathTranslucencyBox WaterBoxes[] = {
    {Vec3d(-60.0, 50.0, 100.0), Vec3d::Splat(100.0), PathTranslucencyMaterial::Water}};
// 카메라와 바닥이 모두 유리 안에 있다.
const PathTranslucencyBox InsideGlassBoxes[] = {
    {Vec3d(0.0, 0.0, 0.0), Vec3d::Splat(2000.0), PathTranslucencyMaterial::Glass},
    {Vec3d(0.0, 0.0, -20.0), Vec3d(400.0, 400.0, 20.0), PathTranslucencyMaterial::UnlitConstant}};

// 판은 스스로 빛나지 않아 바닥을 비추지 않는다.
const PathTranslucencyBox ShadowBoxes[] = {
    {Vec3d(0.0, 0.0, -20.0), Vec3d(400.0, 400.0, 20.0), PathTranslucencyMaterial::LitConstant},
    {Vec3d(130.0, 150.0, 60.0), Vec3d(150.0, 130.0, PlateHalf), PathTranslucencyMaterial::Modulate},
    {Vec3d(-30.0, -130.0, 60.0), Vec3d(150.0, 110.0, PlateHalf),
     PathTranslucencyMaterial::ThinTranslucent},
    {Vec3d(-150.0, 130.0, 100.0), Vec3d(80.0, 70.0, PlateHalf), PathTranslucencyMaterial::Glass}};
constexpr usize ShadowFloor = 0;
constexpr usize ShadowModulate = 1;
constexpr usize ShadowThin = 2;
constexpr usize ShadowGlass = 3;

// 바닥 둘과 거울이다. 차례는 MaterialScenePathDecals.cpp가 쓴다. 둘째 바닥은 데칼을 받지 않는다.
const PathTranslucencyBox DecalBoxes[] = {
    {Vec3d(-550.0, 0.0, -20.0), Vec3d(650.0, 700.0, 20.0), PathTranslucencyMaterial::LitConstant},
    {Vec3d(250.0, 0.0, -20.0), Vec3d(150.0, 700.0, 20.0), PathTranslucencyMaterial::LitConstant,
     false},
    {Vec3d(-148.0, 275.0, 290.0), Vec3d(PlateHalf, 65.0, 50.0), PathTranslucencyMaterial::Mirror}};

// 카메라에서 깊이 260, 520, 1000 cm에 하나씩이다. 가운데 것이 초점면에 있다.
const PathTranslucencyBox LensBoxes[] = {
    {Vec3d(-253.0, 35.0, 213.0), Vec3d::Splat(25.0), PathTranslucencyMaterial::UnlitConstant},
    {Vec3d(9.0, 47.0, 46.0), Vec3d::Splat(40.0), PathTranslucencyMaterial::UnlitConstant},
    {Vec3d(551.0, 143.0, -263.0), Vec3d::Splat(90.0), PathTranslucencyMaterial::UnlitConstant}};

// TestContent의 머티리얼이 갖는 값이다.
const Vec3d UnlitEmissive(0.25, 0.5, 0.75);
const Vec3d TranslucentEmissive(0.9, 0.2, 0.1);
constexpr double TranslucentOpacity = 0.35;
const Vec3d CompositeEmissive(0.2, 0.4, 0.6);
constexpr double CompositeOpacity = 0.6;
const Vec3d ModulateColor(0.5, 0.8, 0.3);
const Vec3d ThinColor(0.9, 0.5, 0.2);
constexpr double ThinOpacity = 0.25;
constexpr double ThinCoverage = 0.8;
constexpr double ThinF0 = 0.04;
const Vec3d SkyEmissive(0.5, 0.25, 0.125);

// 픽셀 필터(폭 3픽셀)의 반이다.
constexpr double FilterHalf = 1.5;
constexpr uint32 FilterCorners = 4;
constexpr double LayerTolerance = 0.01;
constexpr double LayerFloor = 0.02;
constexpr uint32 LayerMinimumPixels = 100;
// 판 하나와 두 겹 이상의 픽셀이다.
constexpr usize LayerGroups = 3;
constexpr uint32 ShadowPixelStep = 2;
constexpr double ShadowTolerance = 0.03;
constexpr double ShadowPixelTolerance = 0.25;
constexpr double ShadowFloorValue = 0.05;
constexpr uint32 ShadowMinimumPixels = 8;
constexpr uint32 ShadowWrongShare = 20;
// 해의 반그림자와 픽셀 필터보다 넓다(cm).
constexpr double ShadowMargin = 15.0;

double EnterBox(const PathTranslucencyBox& box, const Vec3d& start, const Vec3d& direction,
                double margin) noexcept {
    return EnterPathBox(box, start, direction, margin).distance;
}

struct LayerLook {
    Vec3d emission = Vec3d::Zero();
    Vec3d transparency = Vec3d::Zero();
};

LayerLook LookOf(PathTranslucencyMaterial material) noexcept {
    LayerLook look;
    switch (material) {
    case PathTranslucencyMaterial::UnlitConstant:
        look.emission = UnlitEmissive;
        break;
    case PathTranslucencyMaterial::Translucent:
        look.emission = TranslucentEmissive * TranslucentOpacity;
        look.transparency = Vec3d::Splat(1.0 - TranslucentOpacity);
        break;
    case PathTranslucencyMaterial::AlphaComposite:
        look.emission = CompositeEmissive;
        look.transparency = Vec3d::Splat(1.0 - CompositeOpacity);
        break;
    case PathTranslucencyMaterial::Modulate:
        look.transparency = ModulateColor;
        break;
    case PathTranslucencyMaterial::LitConstant:
    case PathTranslucencyMaterial::ThinTranslucent:
    case PathTranslucencyMaterial::SkyDome:
    case PathTranslucencyMaterial::Glass:
    case PathTranslucencyMaterial::Water:
    case PathTranslucencyMaterial::Mirror:
    case PathTranslucencyMaterial::ClearCoat:
    case PathTranslucencyMaterial::Cloth:
    case PathTranslucencyMaterial::TwoSidedFoliage:
    case PathTranslucencyMaterial::Hair:
    case PathTranslucencyMaterial::HairRough:
    case PathTranslucencyMaterial::LayerA:
    case PathTranslucencyMaterial::LayerB:
    case PathTranslucencyMaterial::LayerMix:
    case PathTranslucencyMaterial::LayerCoat:
    case PathTranslucencyMaterial::LayerSpecularProfile:
    case PathTranslucencyMaterial::Subsurface:
    case PathTranslucencyMaterial::ProfileSkinDefault:
    case PathTranslucencyMaterial::LayerScatter:
    case PathTranslucencyMaterial::RoughMetal:
    case PathTranslucencyMaterial::White:
    case PathTranslucencyMaterial::RoughGlass:
    case PathTranslucencyMaterial::VolumeLitNonDirectional:
    case PathTranslucencyMaterial::VolumeLitDirectional:
    case PathTranslucencyMaterial::AlphaHoldout:
        break;
    }

    return look;
}

struct LayerColor {
    Vec3d color = Vec3d::Zero();
    // 지나간 판의 수다.
    uint32 plates = 0;
};

// traces번까지 추적한 광선이 가져오는 색이다. 하늘에 닿으면 하늘을 더한다.
LayerColor ColorAlong(Span<const PathTranslucencyBox> boxes, const Vec3d& start,
                      const Vec3d& direction, uint32 traces) noexcept {
    LayerColor result;
    Vec3d weight = Vec3d::Splat(1.0);
    double last = 0.0;
    for (uint32 trace = 0; trace < traces; ++trace) {
        const PathTranslucencyBox* nearest = nullptr;
        double distance = 1.0e9;
        for (const PathTranslucencyBox& box : boxes) {
            const double enter = EnterBox(box, start, direction, 0.0);
            if (enter > last && enter < distance) {
                nearest = &box;
                distance = enter;
            }
        }

        if (nearest == nullptr) {
            result.color = result.color + weight * SkyEmissive;
            break;
        }

        const LayerLook look = LookOf(nearest->material);
        result.color = result.color + weight * look.emission;
        if (look.transparency.MaxComponent() <= 0.0) {
            break;
        }

        weight = weight * look.transparency;
        last = distance;
        ++result.plates;
    }

    return result;
}

// 필터 안의 모든 광선이 같은 색인가다. 판끼리 뚫고 지나가지 않으므로 모서리가 지나지 않으면 만나는
// 상자와 그 차례가 같다.
bool IsEven(Span<const PathTranslucencyBox> boxes, const RadiaCameraRays& rays, const Vec3d& start,
            uint32 column, uint32 row) noexcept {
    bool even = true;
    for (const PathTranslucencyBox& box : boxes) {
        even = even && !PathBoxEdgeCrossesPixel(box, rays, start, column, row);
    }

    return even;
}

// 색을 thickness번 곱한 것이다.
Vec3d ColorPower(const Vec3d& color, double thickness) noexcept {
    using platform::PlatformMath;
    return Vec3d(PlatformMath::Pow(color.x, thickness), PlatformMath::Pow(color.y, thickness),
                 PlatformMath::Pow(color.z, thickness));
}

// 두께가 없는 판의 투과 하나다(10.14.3절). 안에서 되풀이해 반사하는 빛도 더한다.
double ThinShare(double reflected, double absorbed) noexcept {
    const double inner = reflected * absorbed;
    return absorbed * math::Square(1.0 - reflected) / (1.0 - inner * inner);
}

// M_LitConstant의 바닥에 비친 빛이 이 유리를 지나는 비율이다(10.14.5절): 표면의 거칠기는 F0로 섞은
// 확산의 1과 자기 거칠기다.
double CausticShare(double glassRoughness) noexcept {
    const double metal =
        math::Clamp((radia_test::LitConstantSpecular().MaxComponent() - 0.08) / 0.32, 0.0, 1.0);
    const double floor =
        math::Lerp(1.0, static_cast<double>(radia_test::RadiaSceneRoughness), metal);
    return (1.0 - glassRoughness * glassRoughness) * math::Clamp(floor - glassRoughness, 0.0, 1.0);
}

// 그림자 광선은 판의 윗면과 아랫면을 모두 지난다. cosine은 판의 법선과 광선이 이루는 각의 것이다.
Vec3d ShadowOf(usize plate, double cosine) noexcept {
    Vec3d face = ModulateColor;
    Vec3d inside = Vec3d::Splat(1.0);
    if (plate == ShadowThin) {
        const double grazing = platform::PlatformMath::Pow(1.0 - cosine, 5.0);
        const double reflected = math::Lerp(ThinF0, 1.0, grazing);
        const Vec3d absorbed = ColorPower(ThinColor, 1.0 / cosine);
        const Vec3d passed(ThinShare(reflected, absorbed.x), ThinShare(reflected, absorbed.y),
                           ThinShare(reflected, absorbed.z));
        face = Vec3d::Splat(1.0 - ThinCoverage) + passed * ((1.0 - ThinOpacity) * ThinCoverage);
    } else if (plate == ShadowGlass) {
        const PathMediumLook look = PathGlassLook();
        face = Vec3d::Splat(math::Square(1.0 - PathMediumFresnel(look, cosine)) *
                            CausticShare(look.roughness));
        // 굴절하지 않은 광선의 길이로 흡수를 구한다.
        inside = ColorPower(Vec3d(platform::PlatformMath::Exp(-look.absorption.x),
                                  platform::PlatformMath::Exp(-look.absorption.y),
                                  platform::PlatformMath::Exp(-look.absorption.z)),
                            2.0 * PlateHalf / cosine);
    }

    return face * face * inside;
}

// 광선이 판을 지나는가다. 가장자리에서 가까우면 Unknown이다.
enum class PlateCrossing : uint8 {
    Misses,
    Crosses,
    Unknown
};

PlateCrossing CrossingOf(usize plate, const Vec3d& start, const Vec3d& direction) noexcept {
    const PathTranslucencyBox& box = ShadowBoxes[plate];
    PathTranslucencyBox inner = box;
    // 두께는 줄이지 않는다.
    inner.half = Vec3d(box.half.x - ShadowMargin, box.half.y - ShadowMargin, box.half.z);
    PlateCrossing crossing = PlateCrossing::Unknown;
    if (EnterBox(inner, start, direction, 0.0) >= 0.0) {
        crossing = PlateCrossing::Crosses;
    } else if (EnterBox(box, start, direction, ShadowMargin) < 0.0) {
        crossing = PlateCrossing::Misses;
    }

    return crossing;
}

const char* const LayerGroupNames[LayerGroups] = {"no plate", "one plate", "stacked plates"};

enum class ShadowGroup : uint8 {
    Open,
    Colored,
    Thin,
    Glass,
    Through,
    ThroughColored,
    Count
};

const char* const ShadowGroupNames[] = {
    "open floor",   "modulate shadow",           "thin glass shadow",
    "glass shadow", "behind the modulate plate", "modulate shadow behind its plate"};

// 필터의 네 귀를 지나는 광선이 만드는 뿔의 면이다. 법선은 뿔의 안을 본다.
struct FilterCone {
    Vec3d sides[FilterCorners];
};

FilterCone ConeOf(const RadiaCameraRays& rays, uint32 column, uint32 row) noexcept {
    // 이웃한 귀끼리 이어지는 차례다.
    constexpr double Across[FilterCorners] = {-FilterHalf, FilterHalf, FilterHalf, -FilterHalf};
    constexpr double Down[FilterCorners] = {-FilterHalf, -FilterHalf, FilterHalf, FilterHalf};
    const Vec3d middle = rays.DirectionOf(column, row);
    FilterCone cone;
    for (uint32 side = 0; side < FilterCorners; ++side) {
        const uint32 next = (side + 1) % FilterCorners;
        const Vec3d first = rays.DirectionOf(column + Across[side], row + Down[side]);
        const Vec3d second = rays.DirectionOf(column + Across[next], row + Down[next]);
        const Vec3d normal = Cross(first, second);
        cone.sides[side] = Dot(normal, middle) < 0.0 ? normal * -1.0 : normal;
    }

    return cone;
}

// 선분이 뿔을 지나는가다. 점은 뿔의 꼭짓점에서 잰다.
bool SegmentMeetsCone(const FilterCone& cone, const Vec3d& from, const Vec3d& to) noexcept {
    double first = 0.0;
    double last = 1.0;
    for (const Vec3d& side : cone.sides) {
        const double begin = Dot(side, from);
        const double change = Dot(side, to) - begin;
        if (change > 0.0) {
            first = math::Max(first, -begin / change);
        } else if (change < 0.0) {
            last = math::Min(last, -begin / change);
        } else if (begin < 0.0) {
            last = -1.0;
        }
    }

    return first <= last;
}

} // namespace

Span<const PathTranslucencyBox> PathTranslucencyBoxes(PathTracingSceneContent content) noexcept {
    static_assert(sizeof(LayerBoxes) / sizeof(LayerBoxes[0]) <= PathTranslucencyMaxBoxes);
    static_assert(sizeof(ShadowBoxes) / sizeof(ShadowBoxes[0]) <= PathTranslucencyMaxBoxes);
    Span<const PathTranslucencyBox> boxes;
    if (content == PathTracingSceneContent::Layers ||
        content == PathTracingSceneContent::FewLayers) {
        boxes = LayerBoxes;
    } else if (content == PathTracingSceneContent::ColoredShadows) {
        boxes = ShadowBoxes;
    } else if (content == PathTracingSceneContent::Glass) {
        boxes = GlassBoxes;
    } else if (content == PathTracingSceneContent::Water) {
        boxes = WaterBoxes;
    } else if (content == PathTracingSceneContent::InsideGlass) {
        boxes = InsideGlassBoxes;
    } else if (content == PathTracingSceneContent::Decals) {
        boxes = DecalBoxes;
    } else if (content == PathTracingSceneContent::Lens) {
        boxes = LensBoxes;
    } else if (PathSceneShowsModels(content)) {
        boxes = PathModelPlates(content);
    } else if (PathSceneScatters(content)) {
        boxes = PathScatterPlates(content);
    } else if (PathSceneShowsEnergy(content)) {
        boxes = PathEnergyPlates();
    } else if (content == PathTracingSceneContent::Holdout) {
        boxes = PathHoldoutBoxes();
    } else if (PathSceneHasFog(content) || PathSceneHasAtmosphere(content)) {
        boxes = PathVolumeBoxes(content);
    } else if (PathSceneHasVolumeLitPlates(content)) {
        boxes = PathVolumeLitBoxes();
    } else if (PathSceneHasSmoke(content)) {
        boxes = PathSmokeBoxes();
    }

    return boxes;
}

PathBoxFace EnterPathBox(const PathTranslucencyBox& box, const Vec3d& start, const Vec3d& direction,
                         double margin) noexcept {
    PathBoxFace face;
    double enter = 0.0;
    double leave = 1.0e9;
    for (uint32 axis = 0; axis < 3; ++axis) {
        // 0으로 나누지 않게 한다. 이만큼 기울어도 닿는 자리는 그대로다.
        const double slope = math::Abs(direction[axis]) < 1.0e-9 ? 1.0e-9 : direction[axis];
        const double half = box.half[axis] + margin;
        const double relative = start[axis] - box.center[axis];
        const double first = (-half - relative) / slope;
        const double second = (half - relative) / slope;
        const double nearer = math::Min(first, second);
        face.axis = nearer > enter ? axis : face.axis;
        enter = math::Max(enter, nearer);
        leave = math::Min(leave, math::Max(first, second));
    }

    face.distance = enter < leave ? enter : -1.0;
    return face;
}

bool PathBoxFillsPixel(const PathTranslucencyBox& box, const RadiaCameraRays& rays,
                       const Vec3d& start, uint32 column, uint32 row, uint32 axis) noexcept {
    bool same = true;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const double x = (corner & 1u) != 0u ? FilterHalf : -FilterHalf;
        const double y = (corner & 2u) != 0u ? FilterHalf : -FilterHalf;
        const PathBoxFace face =
            EnterPathBox(box, start, rays.DirectionOf(column + x, row + y), 0.0);
        same = same && face.distance > 0.0 && face.axis == axis;
    }

    return same;
}

bool PathBoxEdgeCrossesPixel(const PathTranslucencyBox& box, const RadiaCameraRays& rays,
                             const Vec3d& start, uint32 column, uint32 row) noexcept {
    const FilterCone cone = ConeOf(rays, column, row);
    bool crosses = false;
    for (uint32 axis = 0; axis < 3; ++axis) {
        // axis에 나란한 모서리 넷이다.
        for (uint32 edge = 0; edge < 4; ++edge) {
            double sides[3] = {1.0, 1.0, 1.0};
            sides[(axis + 1) % 3] = (edge & 1u) != 0u ? 1.0 : -1.0;
            sides[(axis + 2) % 3] = (edge & 2u) != 0u ? 1.0 : -1.0;
            const Vec3d to = box.center - start + box.half * Vec3d(sides[0], sides[1], sides[2]);
            sides[axis] = -1.0;
            const Vec3d from = box.center - start + box.half * Vec3d(sides[0], sides[1], sides[2]);
            crosses = crosses || SegmentMeetsCone(cone, from, to);
        }
    }

    return crosses;
}

Mat4d PathTranslucencyTransform(const PathTranslucencyBox& box) noexcept {
    return Mat4d::Scale(box.half * (1.0 / CubeHalf)) * Mat4d::Translation(box.center);
}

void CheckPathLayers(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept {
    const Span<const PathTranslucencyBox> all = PathTranslucencyBoxes(content);
    // 첫 상자는 하늘이라 광선이 보지 않는다.
    const Span<const PathTranslucencyBox> boxes(all.Data() + 1, all.Size() - 1);
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 traces = view.post.pathTracing.maxBounces + 1 +
                          PathTracingSceneSettings(content).pathTracing.maxTransparentLayers;
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    uint32 counts[LayerGroups] = {};
    uint32 wrong[LayerGroups] = {};
    double worst = 0.0;
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const LayerColor expected =
                ColorAlong(boxes, view.cameraLocation, rays.DirectionOf(column, row), traces);
            if (!IsEven(boxes, rays, view.cameraLocation, column, row)) {
                continue;
            }

            const usize index = static_cast<usize>(row) * width + column;
            const double first =
                LargestRelativeError(PixelColor(run.Of(PathTracingSceneImage::First), index),
                                     expected.color, LayerFloor);
            const double full = LargestRelativeError(
                PixelColor(run.Of(PathTracingSceneImage::Full), index), expected.color, LayerFloor);
            const double error = math::Max(first, full);
            const usize group = math::Min<usize>(expected.plates, LayerGroups - 1);
            ++counts[group];
            wrong[group] += error > LayerTolerance ? 1u : 0u;
            worst = math::Max(worst, error);
        }
    }

    bool enough = true;
    bool right = true;
    for (usize group = 0; group < LayerGroups; ++group) {
        printf("        %s: %u pixels, %u wrong\n", LayerGroupNames[group], counts[group],
               wrong[group]);
        enough = enough && counts[group] >= LayerMinimumPixels;
        right = right && wrong[group] == 0;
    }

    printf("        largest error %.5f\n", worst);
    check(enough, "scene PA shows single and stacked plates over the floor and the sky");
    check(right, "scene PA translucent plates blend with the surfaces and the sky behind them");
}

void CheckPathColoredShadows(const PathTracingSceneReadback& run,
                             PathTracingSceneCheckFn check) noexcept {
    constexpr PathTracingSceneContent Content = PathTracingSceneContent::ColoredShadows;
    constexpr usize Groups = static_cast<usize>(ShadowGroup::Count);
    const render::ViewDesc view = MakePathTracingSceneView(Content, {});
    const render::RenderLightDesc sun = PathTracingSceneLight(Content, 0);
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Vec3d start = view.cameraLocation;
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    RadiaFaceSum groups[Groups];
    uint32 count = 0;
    uint32 wrong = 0;
    for (uint32 row = 0; row < height; row += ShadowPixelStep) {
        for (uint32 column = 0; column < width; column += ShadowPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const double distance = EnterBox(ShadowBoxes[ShadowFloor], start, direction, 0.0);
            const Vec3d position = start + direction * distance;
            // 바닥의 윗면에서 가장자리와 먼 자리만 본다.
            const Vec3d& half = ShadowBoxes[ShadowFloor].half;
            if (distance <= 0.0 || math::Abs(position.x) > half.x - ShadowMargin ||
                math::Abs(position.y) > half.y - ShadowMargin) {
                continue;
            }

            const PlateCrossing shadeColored = CrossingOf(ShadowModulate, position, sun.direction);
            const PlateCrossing shadeThin = CrossingOf(ShadowThin, position, sun.direction);
            const PlateCrossing shadeGlass = CrossingOf(ShadowGlass, position, sun.direction);
            const PlateCrossing seenColored = CrossingOf(ShadowModulate, start, direction);
            // 유리는 스스로도 빛을 되비추므로 그 너머는 견주지 않는다.
            if (shadeColored == PlateCrossing::Unknown || shadeThin == PlateCrossing::Unknown ||
                shadeGlass == PlateCrossing::Unknown || seenColored == PlateCrossing::Unknown ||
                CrossingOf(ShadowThin, start, direction) != PlateCrossing::Misses ||
                CrossingOf(ShadowGlass, start, direction) != PlateCrossing::Misses) {
                continue;
            }

            const bool colored = shadeColored == PlateCrossing::Crosses;
            const bool thin = shadeThin == PlateCrossing::Crosses;
            const bool glass = shadeGlass == PlateCrossing::Crosses;
            const bool through = seenColored == PlateCrossing::Crosses;
            // 두 판을 함께 지난 자리는 견주지 않는다.
            if ((thin && glass) || ((thin || glass) && (colored || through))) {
                continue;
            }

            Vec3d light =
                PathReferenceLight({position, Vec3d(0.0, 0.0, 1.0), direction * -1.0}, sun);
            light = colored ? light * ShadowOf(ShadowModulate, sun.direction.z) : light;
            light = thin ? light * ShadowOf(ShadowThin, sun.direction.z) : light;
            light = glass ? light * ShadowOf(ShadowGlass, sun.direction.z) : light;
            Vec3d expected = light + Vec3d::Splat(radia_test::RadiaSceneEmissive);
            expected = through ? expected * ModulateColor : expected;
            ShadowGroup group = ShadowGroup::Open;
            if (thin) {
                group = ShadowGroup::Thin;
            } else if (glass) {
                group = ShadowGroup::Glass;
            } else if (colored) {
                group = through ? ShadowGroup::ThroughColored : ShadowGroup::Colored;
            } else if (through) {
                group = ShadowGroup::Through;
            }

            const usize index = static_cast<usize>(row) * width + column;
            const Vec3d value = PixelColor(run.Of(PathTracingSceneImage::Full), index);
            groups[static_cast<usize>(group)].Add(value, expected);
            wrong += LargestRelativeError(value, expected, ShadowFloorValue) > ShadowPixelTolerance
                         ? 1u
                         : 0u;
            ++count;
        }
    }

    printf("        %u pixels, %u far from the reference\n", count, wrong);
    check(count > 0 && wrong * ShadowWrongShare <= count,
          "scene PA colored shadows are close to the reference at most pixels");
    for (usize group = 0; group < Groups; ++group) {
        const RadiaFaceSum& face = groups[group];
        const Vec3d value = face.AverageValue();
        const Vec3d expected = face.AverageExpected();
        const double error = LargestRelativeError(value, expected, ShadowFloorValue);
        printf("        %s: %u pixels, (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f), error "
               "%.4f\n",
               ShadowGroupNames[group], face.count, value.x, value.y, value.z, expected.x,
               expected.y, expected.z, error);
        check(face.count >= ShadowMinimumPixels && error <= ShadowTolerance,
              "scene PA light passes the plates with their color");
    }
}

} // namespace sandbox
