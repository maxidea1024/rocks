#include "MaterialScenePathScatter.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>

#include "MaterialScenePathModels.h"
#include "MaterialScenePathTracingReference.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

// 윗면이 모두 z = 0에 있다.
constexpr double ScatterThickHalf = 6.0;
constexpr double ScatterThinHalf = 1.0;

PathTranslucencyBox ScatterPlate(double x, double halfHeight,
                                 PathTranslucencyMaterial material) noexcept {
    return {Vec3d(x, 20.0, -halfHeight), Vec3d(90.0, 190.0, halfHeight), material};
}

const PathTranslucencyBox ScatterPlates[] = {
    ScatterPlate(-230.0, ScatterThickHalf, PathTranslucencyMaterial::Subsurface),
    ScatterPlate(-30.0, ScatterThinHalf, PathTranslucencyMaterial::Subsurface),
    ScatterPlate(170.0, ScatterThickHalf, PathTranslucencyMaterial::ProfileSkinDefault)};
const PathTranslucencyBox LayeredScatterPlates[] = {
    ScatterPlate(-230.0, ScatterThickHalf, PathTranslucencyMaterial::LayerScatter),
    ScatterPlate(-30.0, ScatterThinHalf, PathTranslucencyMaterial::LayerScatter)};

// 판의 옆면으로 드나드는 빛이 닿지 않는 거리(cm)다.
constexpr double ScatterEdge = 40.0;
constexpr uint32 ScatterMinimumPixels = 40;
constexpr double ScatterAverageTolerance = 0.04;
constexpr double ScatterFloor = 0.05;

// 매질과 반사다.
struct ScatterLook {
    Vec3d color;
    Vec3d radius;
    Vec3d specular;
    double roughness = 0.5;
    double specularShare = 1.0;
};

// 원문의 머티리얼이 갖는 값이다.
ScatterLook ScatterLookOf(PathTranslucencyMaterial material) noexcept {
    ScatterLook look;
    look.specular = Vec3d::Splat(0.04);
    if (material == PathTranslucencyMaterial::Subsurface) {
        // 확산색 (0.7, 0.6, 0.5)와 비쳐 나오는 색 (0.9, 0.3, 0.2)의 합을 1까지로 줄인 것이다.
        look.color = Vec3d(1.6, 0.9, 0.7) * (1.0 / 1.6);
        look.radius = Vec3d::Splat(5.0);
    } else if (material == PathTranslucencyMaterial::ProfileSkinDefault) {
        // 판보다 훨씬 짧으므로 정확한 값이 답을 바꾸지 않는다.
        look.color = Vec3d(0.7, 0.6, 0.5);
        look.radius = Vec3d::Splat(0.1);
    } else {
        look.color = Vec3d::Splat(0.6);
        look.radius = Vec3d(6.0, 2.0, 0.02);
        look.specularShare = 0.0;
    }

    return look;
}

} // namespace

bool PathSceneScatters(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Scattering ||
           content == PathTracingSceneContent::ScatteringFromBehind ||
           content == PathTracingSceneContent::LayeredScattering;
}

Span<const PathTranslucencyBox> PathScatterPlates(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::LayeredScattering
               ? Span<const PathTranslucencyBox>(LayeredScatterPlates)
               : Span<const PathTranslucencyBox>(ScatterPlates);
}

render::RenderLightDesc PathScatterLight() noexcept {
    render::RenderLightDesc light = radia_test::RadiaSceneSun();
    light.direction.z = -light.direction.z;
    light.sourceRadius = 0.0f;
    return light;
}

void CheckPathScattering(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                         PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const bool behind = content == PathTracingSceneContent::ScatteringFromBehind;
    const render::RenderLightDesc light = PathScatterLight();
    const Vec3d transmitted = light.color * (-light.direction.z / math::Pi<double>);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const Span<const PathTranslucencyBox> plates = PathScatterPlates(content);
    for (usize plate = 0; plate < plates.Size(); ++plate) {
        const ScatterLook look = ScatterLookOf(plates[plate].material);
        const PathReferenceSlab slab =
            PathReferenceSlabOf(look.color, look.radius, plates[plate].half.z * 2.0);
        PathTranslucencyBox middle = plates[plate];
        middle.half = middle.half - Vec3d(ScatterEdge, ScatterEdge, 0.0);
        RadiaFaceSum sum;
        for (uint32 row = 2; row + 2 < height; ++row) {
            for (uint32 column = 2; column + 2 < width; ++column) {
                if (!PathSeesOnlyTop(middle, rays, view.cameraLocation, column, row)) {
                    continue;
                }

                Vec3d expected(slab.through.x * transmitted.x, slab.through.y * transmitted.y,
                               slab.through.z * transmitted.z);
                if (!behind) {
                    // 앞과 뒤의 하늘이 같은 밝기이므로 어느 쪽으로 나와도 같다.
                    PathReferenceSurface surface;
                    surface.normal = Vec3d(0.0, 0.0, 1.0);
                    surface.toViewer = rays.DirectionOf(column, row) * -1.0;
                    surface.diffuse = slab.returned + slab.through;
                    surface.specular = look.specular;
                    surface.roughness = look.roughness;
                    surface.specularShare = look.specularShare;
                    expected = PathReferenceSky(surface, Vec3d(PathTracingSceneSky()));
                }

                const usize index = static_cast<usize>(row) * width + column;
                sum.Add(PixelColor(run.Of(PathTracingSceneImage::Full), index), expected);
            }
        }

        const Vec3d value = sum.AverageValue();
        const Vec3d expected = sum.AverageExpected();
        const double error = LargestRelativeError(value, expected, ScatterFloor);
        printf("        plate %llu: %u pixels, returns (%.3f, %.3f, %.3f), lets through (%.3f, "
               "%.3f, %.3f), (%.4f, %.4f, %.4f), reference (%.4f, %.4f, %.4f), error %.4f\n",
               static_cast<unsigned long long>(plate), sum.count, slab.returned.x, slab.returned.y,
               slab.returned.z, slab.through.x, slab.through.y, slab.through.z, value.x, value.y,
               value.z, expected.x, expected.y, expected.z, error);
        check(sum.count >= ScatterMinimumPixels,
              "scene PA sees the middle of each scattering plate");
        check(error <= ScatterAverageTolerance,
              "scene PA the light that leaves a scattering plate follows the reference");
    }
}

} // namespace sandbox
