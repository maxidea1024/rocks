#include "MaterialScenePathEnergy.h"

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

// 윗면이 모두 z = 0에 있어 판끼리 비추지 않는다.
PathTranslucencyBox EnergyPlate(double x, PathTranslucencyMaterial material) noexcept {
    return {Vec3d(x, -20.0, -6.0), Vec3d(90.0, 190.0, 6.0), material};
}

const PathTranslucencyBox EnergyPlates[] = {
    EnergyPlate(-170.0, PathTranslucencyMaterial::RoughMetal),
    EnergyPlate(30.0, PathTranslucencyMaterial::White),
    EnergyPlate(230.0, PathTranslucencyMaterial::RoughGlass)};
constexpr usize EnergyMetal = 0;
constexpr usize EnergyGlass = 2;

// 원문의 머티리얼이 갖는 거칠기다.
constexpr double EnergyMetalRoughness = 0.9;
constexpr double EnergyWhiteRoughness = 0.6;
constexpr uint32 EnergyMinimumPixels = 40;
constexpr double EnergyTolerance = 0.02;
constexpr double EnergyLossyTolerance = 0.03;
// 보존하지 않는 거친 유리는 적어도 이만큼 어둡다. 들어갈 때와 나갈 때 한 번씩만 잃어도 0.7쯤이다.
constexpr double EnergyLossyGlass = 0.9;

// Raster의 식이 고른 하늘 아래에서 내는 밝기다.
Vec3d LossyColorOf(usize plate, const Vec3d& toViewer) noexcept {
    const bool metal = plate == EnergyMetal;
    PathReferenceSurface surface;
    surface.normal = Vec3d(0.0, 0.0, 1.0);
    surface.toViewer = toViewer;
    surface.diffuse = Vec3d::Splat(metal ? 0.0 : 1.0);
    surface.specular = Vec3d::Splat(metal ? 1.0 : 0.04);
    surface.roughness = metal ? EnergyMetalRoughness : EnergyWhiteRoughness;
    return PathReferenceSky(surface, Vec3d(PathTracingSceneSky()));
}

} // namespace

bool PathSceneShowsEnergy(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::KeptEnergy ||
           content == PathTracingSceneContent::LostEnergy;
}

Span<const PathTranslucencyBox> PathEnergyPlates() noexcept {
    return EnergyPlates;
}

void CheckPathEnergy(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Vec3d sky(PathTracingSceneSky());
    const bool keeps = content == PathTracingSceneContent::KeptEnergy;
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const Span<const PathTranslucencyBox> plates = PathEnergyPlates();
    for (usize plate = 0; plate < plates.Size(); ++plate) {
        const bool comparesSky = keeps || plate == EnergyGlass;
        RadiaFaceSum sum;
        for (uint32 row = 2; row + 2 < height; ++row) {
            for (uint32 column = 2; column + 2 < width; ++column) {
                if (!PathSeesOnlyTop(plates[plate], rays, view.cameraLocation, column, row)) {
                    continue;
                }

                const Vec3d expected =
                    comparesSky ? sky : LossyColorOf(plate, rays.DirectionOf(column, row) * -1.0);
                const usize index = static_cast<usize>(row) * width + column;
                sum.Add(PixelColor(run.Of(PathTracingSceneImage::Full), index), expected);
            }
        }

        const Vec3d value = sum.AverageValue();
        const Vec3d expected = sum.AverageExpected();
        const double error = LargestRelativeError(value, expected, 0.0);
        printf("        plate %llu: %u pixels, (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f), "
               "error %.4f\n",
               static_cast<unsigned long long>(plate), sum.count, value.x, value.y, value.z,
               expected.x, expected.y, expected.z, error);
        check(sum.count >= EnergyMinimumPixels, "scene PA sees each lossless plate");
        if (keeps) {
            check(error <= EnergyTolerance,
                  "scene PA a lossless rough surface vanishes in the sky");
        } else if (plate == EnergyGlass) {
            check(value.x > 0.0 && value.x <= expected.x * EnergyLossyGlass &&
                      value.y <= expected.y * EnergyLossyGlass &&
                      value.z <= expected.z * EnergyLossyGlass,
                  "scene PA rough glass loses light without energy conservation");
        } else {
            check(
                error <= EnergyLossyTolerance,
                "scene PA a rough surface follows the raster formula without energy conservation");
        }
    }
}

} // namespace sandbox
