#include "MaterialScenePathDecals.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>

#include "MaterialScenePathTracingReference.h"
#include "MaterialScenePathTranslucency.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

// PathTranslucencyBoxes(Decals)의 차례다.
constexpr usize ReceivingFloor = 0;
constexpr usize PlainFloor = 1;
constexpr usize Mirror = 2;

constexpr double DecalHalfDepth = 40.0;

const PathSceneDecal Decals[] = {{-200.0, 110.0, 50.0, 50.0, PathDecalMaterial::BaseColor, 0},
                                 {-70.0, 200.0, 45.0, 45.0, PathDecalMaterial::NormalRoughness, 0},
                                 {-60.0, 70.0, 60.0, 60.0, PathDecalMaterial::Emissive, 0},
                                 // 색을 모두 덮는 데칼이 위다.
                                 {-200.0, -40.0, 50.0, 50.0, PathDecalMaterial::AlphaComposite, 2},
                                 {-200.0, -40.0, 50.0, 50.0, PathDecalMaterial::BaseColor, 1},
                                 // 같은 둘의 차례를 바꾼다.
                                 {-60.0, -95.0, 65.0, 65.0, PathDecalMaterial::BaseColor, 4},
                                 {-60.0, -95.0, 65.0, 65.0, PathDecalMaterial::AlphaComposite, 3},
                                 // 두 바닥에 걸친다.
                                 {105.0, -20.0, 95.0, 70.0, PathDecalMaterial::BaseColor, 0},
                                 // 카메라 뒤에 있어 거울로만 보인다.
                                 {-850.0, 300.0, 300.0, 250.0, PathDecalMaterial::Emissive, 0}};

// 시험 머티리얼이 갖는 값이다. 데칼은 쓰지 않는 값을 specular 0.5, metallic 0으로 둔다.
constexpr double LitMetallic = 0.25;
constexpr double DielectricF0 = 0.04;
const Vec3d LitBase(0.8, 0.5, 0.3);
const Vec3d PaintColor(0.9, 0.1, 0.1);
constexpr double PaintOpacity = 0.75;
const Vec3d DecalNormal(0.6, 0.0, 0.8);
constexpr double DecalRoughness = 0.9;
const Vec3d DecalEmissive(2.0, 1.0, 0.5);
const Vec3d CompositeBase(0.25, 0.5, 0.75);
constexpr double CompositeRoughness = 0.6;
constexpr double CompositeEmissive = 0.25;
constexpr double MirrorReflectance = 0.9;

// 필터(폭 3픽셀)가 닿는 자리다.
constexpr double DecalFilterHalf = 1.5;
constexpr uint32 DecalSceneMinimumPixels = 40;
constexpr double DecalPixelTolerance = 0.25;
constexpr uint32 DecalWrongShare = 20;
constexpr double DecalAverageTolerance = 0.03;
// 거울의 거칠기가 색을 조금 더 줄인다.
constexpr double DecalMirrorTolerance = 0.06;
constexpr double DecalFloorValue = 0.05;
// 거울의 그림자의 경계에서 이만큼(cm) 안은 견주지 않는다.
constexpr double DecalShadowMargin = 15.0;

enum class DecalGroup : uint8 {
    Bare,
    BaseColor,
    NormalRoughness,
    Emissive,
    CompositeOnTop,
    BaseColorOnTop,
    NotReceiving,
    Mirrored,
    Count,
    // 견주지 않는 자리다.
    None = Count
};

constexpr usize DecalGroups = static_cast<usize>(DecalGroup::Count);
const char* const DecalGroupNames[DecalGroups] = {
    "bare floor",           "base color decal",        "normal and roughness decal",
    "emissive decal",       "composite on base color", "base color on composite",
    "floor without decals", "decal in the mirror"};

// 섞고 난 바닥이다.
struct DecalSurface {
    Vec3d baseColor = LitBase;
    double metallic = LitMetallic;
    double roughness = static_cast<double>(radia_test::RadiaSceneRoughness);
    Vec3d normal = Vec3d(0.0, 0.0, 1.0);
    Vec3d emission = Vec3d::Splat(radia_test::RadiaSceneEmissive);
};

void Blend(DecalSurface& surface, PathDecalMaterial material) noexcept {
    switch (material) {
    case PathDecalMaterial::BaseColor:
        surface.baseColor = surface.baseColor * (1.0 - PaintOpacity) + PaintColor * PaintOpacity;
        break;
    case PathDecalMaterial::NormalRoughness:
        surface.normal = DecalNormal;
        surface.roughness = DecalRoughness;
        surface.metallic = 0.0;
        break;
    case PathDecalMaterial::Emissive:
        surface.emission = surface.emission + DecalEmissive;
        break;
    case PathDecalMaterial::AlphaComposite:
        surface.baseColor = CompositeBase;
        surface.roughness = CompositeRoughness;
        surface.metallic = 0.0;
        surface.emission = surface.emission + Vec3d::Splat(CompositeEmissive);
        break;
    }
}

// 바닥의 한 자리에 놓인 데칼들이다. bit 번호는 Decals의 번호다.
uint32 DecalsAt(const Vec3d& position) noexcept {
    uint32 found = 0;
    for (usize index = 0; index < PathSceneDecals(PathTracingSceneContent::Decals).Size();
         ++index) {
        const PathSceneDecal& decal = Decals[index];
        const bool inside = math::Abs(position.x - decal.centerX) < decal.halfX &&
                            math::Abs(position.y - decal.centerY) < decal.halfY;
        found |= inside ? 1u << index : 0u;
    }

    return found;
}

// sortOrder의 차례로 섞는다.
DecalSurface SurfaceUnder(uint32 decals) noexcept {
    DecalSurface surface;
    uint32 left = decals;
    while (left != 0) {
        uint32 first = PathSceneMaxDecals;
        for (uint32 index = 0; index < PathSceneMaxDecals; ++index) {
            if ((left & (1u << index)) != 0u &&
                (first == PathSceneMaxDecals ||
                 Decals[index].sortOrder < Decals[first].sortOrder)) {
                first = index;
            }
        }

        Blend(surface, Decals[first].material);
        left &= ~(1u << first);
    }

    return surface;
}

// 광선이 닿은 바닥이다. 거울을 거치면 mirrored다.
struct DecalHit {
    bool found = false;
    bool mirrored = false;
    bool receives = false;
    uint32 decals = 0;
    Vec3d position = Vec3d::Zero();
};

bool operator==(const DecalHit& left, const DecalHit& right) noexcept {
    return left.found == right.found && left.mirrored == right.mirrored &&
           left.receives == right.receives && left.decals == right.decals;
}

DecalHit HitAlong(const Vec3d& start, const Vec3d& direction) noexcept {
    const Span<const PathTranslucencyBox> boxes =
        PathTranslucencyBoxes(PathTracingSceneContent::Decals);
    Vec3d from = start;
    Vec3d along = direction;
    DecalHit hit;
    const PathBoxFace mirror = EnterPathBox(boxes[Mirror], start, direction, 0.0);
    if (mirror.distance > 0.0) {
        // 카메라를 보는 넓은 면만 쓴다. 거울은 바닥보다 가깝다.
        if (mirror.axis != 0) {
            return hit;
        }

        hit.mirrored = true;
        from = start + direction * mirror.distance;
        along = Vec3d(-direction.x, direction.y, direction.z);
    }

    for (usize floor = ReceivingFloor; floor <= PlainFloor; ++floor) {
        const PathBoxFace face = EnterPathBox(boxes[floor], from, along, 0.0);
        if (face.distance > 0.0 && face.axis == 2 && !hit.found) {
            hit.found = true;
            hit.receives = floor == ReceivingFloor;
            hit.position = from + along * face.distance;
            hit.decals = hit.receives ? DecalsAt(hit.position) : 0u;
        }
    }

    return hit;
}

DecalGroup GroupOf(const DecalHit& hit) noexcept {
    DecalGroup group = DecalGroup::Bare;
    if (hit.mirrored) {
        group = hit.decals != 0 ? DecalGroup::Mirrored : DecalGroup::None;
    } else if (!hit.receives) {
        // 데칼이 덮는 자리만 본다.
        group = DecalsAt(hit.position) != 0 ? DecalGroup::NotReceiving : DecalGroup::None;
    } else {
        const PathSceneDecal* top = nullptr;
        uint32 count = 0;
        for (uint32 index = 0; index < PathSceneMaxDecals; ++index) {
            if ((hit.decals & (1u << index)) != 0u) {
                top = top == nullptr || Decals[index].sortOrder > top->sortOrder ? &Decals[index]
                                                                                 : top;
                ++count;
            }
        }

        if (count > 1) {
            group = top->material == PathDecalMaterial::AlphaComposite ? DecalGroup::CompositeOnTop
                                                                       : DecalGroup::BaseColorOnTop;
        } else if (top != nullptr) {
            switch (top->material) {
            case PathDecalMaterial::BaseColor:
                group = DecalGroup::BaseColor;
                break;
            case PathDecalMaterial::NormalRoughness:
                group = DecalGroup::NormalRoughness;
                break;
            case PathDecalMaterial::Emissive:
                group = DecalGroup::Emissive;
                break;
            case PathDecalMaterial::AlphaComposite:
                group = DecalGroup::None;
                break;
            }
        }
    }

    return group;
}

// 필터의 네 귀가 모두 같은 데칼 안인가다.
bool IsEven(const RadiaCameraRays& rays, const Vec3d& start, uint32 column, uint32 row,
            const DecalHit& middle) noexcept {
    bool even = true;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const double x = (corner & 1u) != 0u ? DecalFilterHalf : -DecalFilterHalf;
        const double y = (corner & 2u) != 0u ? DecalFilterHalf : -DecalFilterHalf;
        even = even && HitAlong(start, rays.DirectionOf(column + x, row + y)) == middle;
    }

    return even;
}

Vec3d ExpectedColor(const DecalHit& hit, const Vec3d& toViewer,
                    const render::RenderLightDesc& sun) noexcept {
    const DecalSurface blended = SurfaceUnder(hit.decals);
    if (hit.mirrored) {
        // 거울이 마지막으로 튕기는 자리라 그 너머는 스스로 내는 빛만 온다.
        return blended.emission * MirrorReflectance;
    }

    PathReferenceSurface surface{hit.position, blended.normal, toViewer};
    surface.diffuse = blended.baseColor * (1.0 - blended.metallic);
    surface.specular = Vec3d::Splat(DielectricF0 * (1.0 - blended.metallic)) +
                       blended.baseColor * blended.metallic;
    surface.roughness = blended.roughness;
    return blended.emission + PathReferenceLight(surface, sun);
}

} // namespace

Span<const PathSceneDecal> PathSceneDecals(PathTracingSceneContent content) noexcept {
    static_assert(sizeof(Decals) / sizeof(Decals[0]) == PathSceneMaxDecals);
    Span<const PathSceneDecal> decals;
    if (content == PathTracingSceneContent::Decals) {
        decals = Decals;
    }

    return decals;
}

Mat4d PathSceneDecalTransform(const PathSceneDecal& decal) noexcept {
    return Mat4d::FromRows(Vector4<double>(0.0, 0.0, -DecalHalfDepth, 0.0),
                           Vector4<double>(0.0, decal.halfY, 0.0, 0.0),
                           Vector4<double>(decal.halfX, 0.0, 0.0, 0.0),
                           Vector4<double>(decal.centerX, decal.centerY, 0.0, 1.0));
}

void CheckPathDecals(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept {
    constexpr PathTracingSceneContent Content = PathTracingSceneContent::Decals;
    const render::ViewDesc view = MakePathTracingSceneView(Content, {});
    const render::RenderLightDesc sun = PathTracingSceneLight(Content, 0);
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const PathTranslucencyBox& mirror = PathTranslucencyBoxes(Content)[Mirror];
    const Vec3d start = view.cameraLocation;
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    RadiaFaceSum groups[DecalGroups];
    uint32 count = 0;
    uint32 wrong = 0;
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const DecalHit hit = HitAlong(start, direction);
            const DecalGroup group = hit.found ? GroupOf(hit) : DecalGroup::None;
            const bool shaded =
                !hit.mirrored &&
                EnterPathBox(mirror, hit.position, sun.direction, DecalShadowMargin).distance >=
                    0.0;
            if (group == DecalGroup::None || shaded || !IsEven(rays, start, column, row, hit)) {
                continue;
            }

            const usize index = static_cast<usize>(row) * width + column;
            const Vec3d expected = ExpectedColor(hit, direction * -1.0, sun);
            const Vec3d value = PixelColor(run.Of(PathTracingSceneImage::Full), index);
            groups[static_cast<usize>(group)].Add(value, expected);
            wrong += LargestRelativeError(value, expected, DecalFloorValue) > DecalPixelTolerance
                         ? 1u
                         : 0u;
            ++count;
        }
    }

    printf("        %u pixels, %u far from the reference\n", count, wrong);
    check(count > 0 && wrong * DecalWrongShare <= count,
          "scene PA decals are close to the reference at most pixels");
    for (usize group = 0; group < DecalGroups; ++group) {
        const RadiaFaceSum& face = groups[group];
        const Vec3d value = face.AverageValue();
        const Vec3d expected = face.AverageExpected();
        const double error = LargestRelativeError(value, expected, DecalFloorValue);
        const double tolerance = group == static_cast<usize>(DecalGroup::Mirrored)
                                     ? DecalMirrorTolerance
                                     : DecalAverageTolerance;
        printf("        %s: %u pixels, (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f), error "
               "%.4f\n",
               DecalGroupNames[group], face.count, value.x, value.y, value.z, expected.x,
               expected.y, expected.z, error);
        check(face.count >= DecalSceneMinimumPixels && error <= tolerance,
              "scene PA decals change the surfaces that rays hit");
    }
}

} // namespace sandbox
