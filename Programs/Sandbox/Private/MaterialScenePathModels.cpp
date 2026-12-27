#include "MaterialScenePathModels.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>

#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

const Vec3d ModelPlateHalf(90.0, 90.0, 2.0);
const PathTranslucencyBox ModelPlates[] = {
    {Vec3d(-170.0, 80.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::LitConstant},
    {Vec3d(30.0, 80.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::ClearCoat},
    {Vec3d(230.0, 80.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::Cloth},
    {Vec3d(-170.0, -120.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::TwoSidedFoliage},
    {Vec3d(30.0, -120.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::Hair},
    {Vec3d(230.0, -120.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::HairRough}};
const PathTranslucencyBox LayeredPlates[] = {
    {Vec3d(-170.0, 80.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::LayerA},
    {Vec3d(30.0, 80.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::LayerB},
    {Vec3d(230.0, 80.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::Cloth},
    {Vec3d(-170.0, -120.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::LayerMix},
    {Vec3d(30.0, -120.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::LayerCoat},
    {Vec3d(230.0, -120.0, 0.0), ModelPlateHalf, PathTranslucencyMaterial::LayerSpecularProfile}};

// 픽셀 필터(폭 3픽셀)가 닿는 자리다.
constexpr double ModelFilterHalf = 1.5;
constexpr uint32 ModelMinimumPixels = 40;
constexpr double ModelFloor = 0.01;
// 판이 이보다 어두우면 견주는 뜻이 없다.
constexpr double ModelMinimumColor = 0.02;
constexpr double ModelAverageTolerance = 0.03;
// 하나의 closure만 있는 판은 난수가 자리만 흔든다. 여러 겹은 표본마다 closure 하나를 골라 잡음이
// 있다.
constexpr double ModelPixelTolerance = 0.05;
constexpr double LayeredPixelTolerance = 0.3;
constexpr uint32 ModelWrongShare = 20;

// 필터가 닿는 자리가 모두 판의 윗면인가다.
bool SeesOnlyPlate(const PathTranslucencyBox& plate, const RadiaCameraRays& rays,
                   const Vec3d& start, uint32 column, uint32 row) noexcept {
    bool inside = true;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const double x = (corner & 1u) != 0 ? ModelFilterHalf : -ModelFilterHalf;
        const double y = (corner & 2u) != 0 ? ModelFilterHalf : -ModelFilterHalf;
        const PathBoxFace face =
            EnterPathBox(plate, start, rays.DirectionOf(column + x, row + y), 0.0);
        inside = inside && face.distance > 0.0 && face.axis == 2;
    }

    return inside;
}

} // namespace

bool PathSceneShowsModels(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Models ||
           content == PathTracingSceneContent::LayeredModels;
}

Span<const PathTranslucencyBox> PathModelPlates(PathTracingSceneContent content) noexcept {
    static_assert(sizeof(ModelPlates) / sizeof(ModelPlates[0]) <= PathTranslucencyMaxBoxes);
    static_assert(sizeof(LayeredPlates) / sizeof(LayeredPlates[0]) <= PathTranslucencyMaxBoxes);
    return content == PathTracingSceneContent::LayeredModels
               ? Span<const PathTranslucencyBox>(LayeredPlates)
               : Span<const PathTranslucencyBox>(ModelPlates);
}

render::RenderLightDesc PathModelLight() noexcept {
    render::RenderLightDesc light = radia_test::RadiaSceneSun();
    light.sourceRadius = 0.0f;
    // 그림자를 만들 물체가 없다. Raster의 그림자 맵이 판을 스스로 가리지 않게 한다.
    light.castShadows = false;
    return light;
}

void CheckPathModels(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const double tolerance = content == PathTracingSceneContent::LayeredModels
                                 ? LayeredPixelTolerance
                                 : ModelPixelTolerance;
    const Span<const PathTranslucencyBox> plates = PathModelPlates(content);
    for (usize plate = 0; plate < plates.Size(); ++plate) {
        RadiaFaceSum sum;
        uint32 wrong = 0;
        for (uint32 row = 2; row + 2 < height; ++row) {
            for (uint32 column = 2; column + 2 < width; ++column) {
                if (!SeesOnlyPlate(plates[plate], rays, view.cameraLocation, column, row)) {
                    continue;
                }

                const usize index = static_cast<usize>(row) * width + column;
                const Vec3d traced = PixelColor(run.Of(PathTracingSceneImage::Full), index);
                const Vec3d raster = PixelColor(run.Of(PathTracingSceneImage::Raster), index);
                sum.Add(traced, raster);
                wrong += LargestRelativeError(traced, raster, ModelFloor) > tolerance ? 1u : 0u;
            }
        }

        const Vec3d value = sum.AverageValue();
        const Vec3d expected = sum.AverageExpected();
        const double error = LargestRelativeError(value, expected, ModelFloor);
        printf("        plate %llu: %u pixels, %u far from the raster image, (%.4f, %.4f, %.4f), "
               "raster (%.4f, %.4f, %.4f), error %.4f\n",
               static_cast<unsigned long long>(plate), sum.count, wrong, value.x, value.y, value.z,
               expected.x, expected.y, expected.z, error);
        check(sum.count >= ModelMinimumPixels && expected.MaxComponent() > ModelMinimumColor,
              "scene PA sees a lit plate of each shading model");
        check(error <= ModelAverageTolerance && wrong * ModelWrongShare <= sum.count,
              "scene PA each shading model looks the same as in the raster image");
    }
}

} // namespace sandbox
