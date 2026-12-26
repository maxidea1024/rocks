#include "MaterialSceneRadiaTranslucency.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VolumetricFog.h>
#include <stdio.h>

#include "MaterialSceneRadiaSmoke.h"
#include "MaterialSceneRadiaVolumeImage.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestRelativeError;
using radia_test::LuminanceOf;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;
using radia_test::RadiaSphereLight;
using radia_test::RadiaSurfaceHit;
using radia_test::RadiaVolumeImage;
using radia_test::RadiaVolumeLight;

// M_TranslucentContactOff다: Additive, 확산색 0.6, 불투명도 0.5, 금속이 아니고 거칠기 0.5다.
constexpr double BoxDiffuse = 0.6;
constexpr double BoxOpacity = 0.5;
constexpr double BoxRoughness = 0.5;
constexpr double BoxF0 = 0.04;
// 반사는 거칠기를 보지 않지만 probe의 칸만큼 퍼진다. 그만큼 퍼진 빛과 견준다.
constexpr double ProbeRoughness = 0.25;

constexpr float VolumeEndDistance = 1500.0f;
// 고른 안개의 밀도다. 소멸은 그 절반(0.001/cm)이라 방의 반대쪽까지 광학 깊이가 1쯤이다.
constexpr float FogDensity = 0.002f;
constexpr float FogForward = 0.4f;

// 칸은 표면과 물체에서 이만큼(cm) 떨어진 것만 견준다.
constexpr double CellMargin = 30.0;
constexpr int32 CellStep = 2;
constexpr uint32 BoxPixelStep = 4;
constexpr uint32 FogPixelStep = 8;
constexpr uint32 FogSteps = 64;

// 칸마다 방향이 적고 자리가 흔들려 칸 하나는 다를 수 있다. 평균은 가깝다.
constexpr double CellAverageTolerance = 0.25;
constexpr double CellTolerance = 0.7;
constexpr double BoxAverageTolerance = 0.25;
constexpr double BoxPixelTolerance = 0.7;
// 볼륨의 칸은 깊이로 1 m쯤이라 상자의 어두운 면에 밝은 쪽의 빛이 섞인다. 이보다 어두우면 이 값에
// 견준다.
constexpr double BoxFloor = 0.05;
constexpr double ReflectionAverageTolerance = 0.4;
constexpr double FrontLayerAverageTolerance = 0.25;
constexpr double FrontLayerPixelTolerance = 0.7;
// 두 프레임의 차이라, 상자 뒤에 비치는 바닥의 간접광이 흔들리는 만큼(표준 편차 0.0015쯤)이 섞인다.
constexpr double FrontLayerPixelFloor = 0.008;
constexpr double FogAverageTolerance = 0.15;
constexpr double FogPixelTolerance = 0.4;
constexpr uint32 TranslucencyWrongShare = 10;
// 막힌 하늘은 열린 하늘보다 이만큼은 어둡다. 방이 되비추는 빛이 있어 경로 추적의 답도 0.92쯤이다.
constexpr double CoveredSkyShare = 0.96;

Vec3d ForwardOf(const render::ViewDesc& view) noexcept {
    return view.cameraRotation.ToQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0));
}

uint32 ColumnsOf(const render::ViewDesc& view) noexcept {
    return static_cast<uint32>(view.renderSize.x);
}

uint32 RowsOf(const render::ViewDesc& view) noexcept {
    return static_cast<uint32>(view.renderSize.y);
}

// 앞에 보이는 칸의 밝기와 밝기 × 방향을, 칸 가운데에서 사방으로 추적한 CPU 답과 견준다.
void CheckCells(const render::ViewDesc& view, const RadiaVolumeImage& volume,
                const render::RadiaTranslucencyLayout& layout,
                const radia_test::RadiaSceneLight& light, RadiaTranslucencyCheckFn check) noexcept {
    const RadiaCameraRays rays(view, view.renderSize);
    const Vec3d forward = ForwardOf(view);
    const double pixels = layout.pixelSize;
    RadiaFaceSum sum;
    uint32 wrong = 0;
    uint32 empty = 0;
    double momentError = 0.0;
    double momentSize = 0.0;
    for (int32 slice = 0; slice < layout.cells.z; ++slice) {
        for (int32 row = 0; row < layout.cells.y; row += CellStep) {
            for (int32 column = 0; column < layout.cells.x; column += CellStep) {
                const double x = (column + 0.5) * pixels;
                const double y = (row + 0.5) * pixels;
                if (x >= view.renderSize.x || y >= view.renderSize.y) {
                    continue;
                }

                const Vec3d direction = rays.DirectionOf(x - 0.5, y - 0.5);
                const double depth = static_cast<double>(
                    render::RadiaTranslucencyDepthOfSlice(static_cast<float>(slice) + 0.5f));
                const double distance = depth / Dot(direction, forward);
                const Vec3d position = view.cameraLocation + direction * distance;
                const RadiaSurfaceHit hit =
                    radia_test::TraceObjects(view.cameraLocation, direction);
                if ((hit.found && hit.distance < distance + CellMargin) ||
                    !radia_test::IsOpenPlace(position, CellMargin)) {
                    continue;
                }

                const RadiaVolumeLight value = volume.Cell(IntVec3{column, row, slice});
                const uint32 seed = static_cast<uint32>((slice * 64 + row) * 64 + column) + 1u;
                const RadiaSphereLight expected = radia_test::SphereLight(position, seed, light);
                empty += value.valid > 0.0 ? 0u : 1u;
                sum.Add(value.average, expected.average);
                wrong += LargestRelativeError(value.average, expected.average, 0.03) > CellTolerance
                             ? 1u
                             : 0u;
                momentError += (value.moment - expected.moment).Length();
                momentSize += LuminanceOf(expected.average);
            }
        }
    }

    const Vec3d value = sum.AverageValue();
    const Vec3d expected = sum.AverageExpected();
    const double error = LargestRelativeError(value, expected, 0.01);
    const double lean = momentError / math::Max(momentSize, 1.0e-6);
    printf("        volume %d x %d x %d: %u open cells, %u empty, %u far from the path tracer, "
           "(%.3f, %.3f, %.3f), path tracer (%.3f, %.3f, %.3f), error %.3f, direction error %.3f\n",
           layout.cells.x, layout.cells.y, layout.cells.z, sum.count, empty, wrong, value.x,
           value.y, value.z, expected.x, expected.y, expected.z, error, lean);
    check(sum.count > 100 && empty == 0, "scene RG every visible cell of the volume has light");
    check(wrong * TranslucencyWrongShare <= sum.count,
          "scene RG the light of the volume is close to the path tracer in most cells");
    check(error <= CellAverageTolerance,
          "scene RG the average light of the volume follows the path tracer");
    check(lean <= CellAverageTolerance,
          "scene RG the volume keeps the direction the light comes from");
}

// UE EnvBRDFApprox(Karis의 근사)다. 셰이더와 같은 식이다.
double BoxReflectance(double facing) noexcept {
    const double x = 1.0 - BoxRoughness;
    const double y = 0.0425 - 0.0275 * BoxRoughness;
    const double z = 1.04 - 0.572 * BoxRoughness;
    const double w = -0.04 + 0.022 * BoxRoughness;
    const double edge = platform::PlatformMath::Pow(2.0, -9.28 * facing);
    const double a = math::Min(x * x, edge) * x + y;
    return BoxF0 * (z - 1.04 * a) + (w + 1.04 * a);
}

// 반투명 상자가 더한 빛을 견준다. reflected면 반사의 몫이고, 아니면 확산의 몫이다.
void CheckBox(const render::ViewDesc& view, const RadiaTranslucencyImages& images,
              const radia_test::RadiaSceneLight& light, bool reflected,
              RadiaTranslucencyCheckFn check) noexcept {
    const RadiaCameraRays rays(view, view.renderSize);
    // 볼륨이 없으면 상자는 가려지지 않은 하늘을 받는다. 볼륨은 그것을 대신한다.
    const Vec3d openSky = light.sky * (reflected ? 0.0 : BoxOpacity * BoxDiffuse);
    RadiaFaceSum sum;
    uint32 wrong = 0;
    for (uint32 row = 0; row < RowsOf(view); row += BoxPixelStep) {
        for (uint32 column = 0; column < ColumnsOf(view); column += BoxPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = radia_test::TraceObject(
                radia_test::RadiaSceneTranslucentBox, view.cameraLocation, direction);
            const RadiaSurfaceHit behind = radia_test::TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !radia_test::IsClearSurface(hit) ||
                (behind.found && behind.distance < hit.distance)) {
                continue;
            }

            const uint32 index = row * ColumnsOf(view) + column;
            const Vec3d toCamera = direction * -1.0;
            Vec3d expected;
            if (reflected) {
                const double facing = Dot(hit.normal, toCamera);
                expected =
                    radia_test::ReflectedRadiance(hit, toCamera, ProbeRoughness, index + 1, light) *
                    (BoxOpacity * BoxReflectance(facing));
            } else {
                // 칸은 밝기의 평균과 밝기 × 방향만 안다. 표면은 그것으로 조도를
                // 어림한다(37.5p절 4.1).
                const RadiaSphereLight around =
                    radia_test::SphereLight(hit.position + hit.normal * 0.01, index + 1, light);
                const double lean = 2.0 * Dot(around.moment, hit.normal) /
                                    math::Max(LuminanceOf(around.average), 1.0e-6);
                expected = around.average * (math::Max(1.0 + lean, 0.0) * BoxOpacity * BoxDiffuse);
            }

            const Vec3d value =
                PixelColor(images.color, index) - PixelColor(images.previous, index) + openSky;
            sum.Add(value, expected);
            wrong += LargestRelativeError(value, expected, BoxFloor) > BoxPixelTolerance ? 1u : 0u;
        }
    }

    const Vec3d value = sum.AverageValue();
    const Vec3d expected = sum.AverageExpected();
    const double error = LargestRelativeError(value, expected, reflected ? 0.002 : 0.01);
    printf("        translucent box, %s: %u pixels, %u far from the path tracer, (%.4f, %.4f, "
           "%.4f), path tracer (%.4f, %.4f, %.4f), error %.3f\n",
           reflected ? "reflection" : "diffuse", sum.count, wrong, value.x, value.y, value.z,
           expected.x, expected.y, expected.z, error);
    check(sum.count > 30, "scene RG sees the translucent box");
    if (reflected) {
        check(error <= ReflectionAverageTolerance,
              "scene RG the translucent box reflects the light of the room");
        return;
    }

    check(wrong * TranslucencyWrongShare <= sum.count,
          "scene RG the light of the translucent box is close to the path tracer at most pixels");
    check(error <= BoxAverageTolerance,
          "scene RG the average light of the translucent box follows the path tracer");
    if (light.sun <= 0.0 && light.sky.LengthSquared() > 0.0) {
        check(LuminanceOf(value) < LuminanceOf(openSky) * CoveredSkyShare,
              "scene RG the room covers part of the sky of the translucent box");
    }
}

// 상자의 앞층에 추적한 반사를, 상자의 거칠기만큼 퍼진 빛과 견준다. world probe의 반사보다 화소마다
// 가까워야 한다.
void CheckFrontLayer(const render::ViewDesc& view, const RadiaTranslucencyImages& images,
                     const radia_test::RadiaSceneLight& light,
                     RadiaTranslucencyCheckFn check) noexcept {
    const RadiaCameraRays rays(view, view.renderSize);
    RadiaFaceSum sum;
    uint32 wrong = 0;
    double tracedError = 0.0;
    double probeError = 0.0;
    for (uint32 row = 0; row < RowsOf(view); row += BoxPixelStep) {
        for (uint32 column = 0; column < ColumnsOf(view); column += BoxPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = radia_test::TraceObject(
                radia_test::RadiaSceneTranslucentBox, view.cameraLocation, direction);
            const RadiaSurfaceHit behind = radia_test::TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !radia_test::IsClearSurface(hit) ||
                (behind.found && behind.distance < hit.distance)) {
                continue;
            }

            const uint32 index = row * ColumnsOf(view) + column;
            const Vec3d toCamera = direction * -1.0;
            const Vec3d expected =
                radia_test::ReflectedRadiance(hit, toCamera, BoxRoughness, index + 1, light) *
                (BoxOpacity * BoxReflectance(Dot(hit.normal, toCamera)));
            const Vec3d before = images.boxAverage[index];
            const Vec3d value = images.frontLayerAverage[index] - before;
            const double error = LargestRelativeError(value, expected, 0.004);
            sum.Add(value, expected);
            wrong += LargestRelativeError(value, expected, FrontLayerPixelFloor) >
                             FrontLayerPixelTolerance
                         ? 1u
                         : 0u;
            tracedError += error;
            probeError +=
                LargestRelativeError(images.probeAverage[index] - before, expected, 0.004);
        }
    }

    const Vec3d value = sum.AverageValue();
    const Vec3d expected = sum.AverageExpected();
    const double error = LargestRelativeError(value, expected, 0.002);
    printf("        translucent box, front layer: %u pixels, %u far from the path tracer, (%.4f, "
           "%.4f, %.4f), path tracer (%.4f, %.4f, %.4f), error %.3f, per pixel %.3f, world probes "
           "%.3f\n",
           sum.count, wrong, value.x, value.y, value.z, expected.x, expected.y, expected.z, error,
           tracedError / math::Max(sum.count, 1u), probeError / math::Max(sum.count, 1u));
    check(sum.count > 30, "scene RG sees the front layer of the translucent box");
    check(wrong * TranslucencyWrongShare <= sum.count,
          "scene RG the traced reflection of the translucent box is close at most pixels");
    check(error <= FrontLayerAverageTolerance,
          "scene RG the average reflection of the front layer follows the path tracer");
    check(tracedError < probeError,
          "scene RG the front layer reflects more exactly than the world probes");
}

// 안개가 더한 빛을, 되읽은 볼륨을 화소의 광선을 따라 적분한 값과 견준다.
void CheckFog(const render::ViewDesc& view, const RadiaTranslucencyImages& images,
              const RadiaVolumeImage& volume, RadiaTranslucencyCheckFn check) noexcept {
    const RadiaCameraRays rays(view, view.renderSize);
    const Vec3d forward = ForwardOf(view);
    const double extinction = render::VolumetricFogExtinction(RadiaTranslucencyFog(), 0.0);
    RadiaFaceSum sum;
    uint32 wrong = 0;
    for (uint32 row = FogPixelStep / 2; row < RowsOf(view); row += FogPixelStep) {
        for (uint32 column = FogPixelStep / 2; column < ColumnsOf(view); column += FogPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = radia_test::TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !radia_test::IsClearHit(hit, view.cameraLocation, direction)) {
                continue;
            }

            const double cosine = Dot(direction, forward);
            const double step = hit.distance / FogSteps;
            Vec3d expected = Vec3d::Zero();
            for (uint32 index = 0; index < FogSteps; ++index) {
                const double distance = (index + 0.5) * step;
                const RadiaVolumeLight light = volume.OnRay(column, row, distance * cosine);
                const double lean =
                    3.0 * static_cast<double>(FogForward) * Dot(light.moment, direction);
                const Vec3d scattered =
                    light.average *
                    math::Max(1.0 + lean / math::Max(LuminanceOf(light.average), 1.0e-6), 0.0);
                const double reached = platform::PlatformMath::Exp(-extinction * distance);
                expected = expected + scattered * (extinction * step * reached);
            }

            const uint32 index = row * ColumnsOf(view) + column;
            const Vec3d value =
                PixelColor(images.color, index) - PixelColor(images.previous, index);
            sum.Add(value, expected);
            wrong += LargestRelativeError(value, expected, 0.02) > FogPixelTolerance ? 1u : 0u;
        }
    }

    const Vec3d value = sum.AverageValue();
    const Vec3d expected = sum.AverageExpected();
    const double error = LargestRelativeError(value, expected, 0.01);
    printf("        fog: %u pixels, %u far from the volume, (%.4f, %.4f, %.4f), volume (%.4f, "
           "%.4f, %.4f), error %.3f\n",
           sum.count, wrong, value.x, value.y, value.z, expected.x, expected.y, expected.z, error);
    check(sum.count > 100 && wrong * TranslucencyWrongShare <= sum.count,
          "scene RG the fog scatters the light of the volume at most pixels");
    check(error <= FogAverageTolerance, "scene RG the average fog follows the volume");
}

} // namespace

bool RadiaTranslucencyHasBox(RadiaTranslucencyCase kind) noexcept {
    return kind == RadiaTranslucencyCase::BoxOff || kind == RadiaTranslucencyCase::BoxOn ||
           kind == RadiaTranslucencyCase::BoxReflection ||
           kind == RadiaTranslucencyCase::BoxFrontLayer;
}

bool RadiaTranslucencyHasFog(RadiaTranslucencyCase kind) noexcept {
    return kind == RadiaTranslucencyCase::FogOff || kind == RadiaTranslucencyCase::FogOn;
}

bool RadiaTranslucencyHasSmoke(RadiaTranslucencyCase kind) noexcept {
    return kind == RadiaTranslucencyCase::SmokeOff || RadiaTranslucencyLightsSmoke(kind);
}

bool RadiaTranslucencyLightsSmoke(RadiaTranslucencyCase kind) noexcept {
    return kind == RadiaTranslucencyCase::SmokeCache ||
           kind == RadiaTranslucencyCase::SmokeSamples ||
           kind == RadiaTranslucencyCase::SmokeOccluded;
}

bool RadiaTranslucencyAverages(RadiaTranslucencyCase kind) noexcept {
    return kind == RadiaTranslucencyCase::BoxOn || kind == RadiaTranslucencyCase::BoxReflection ||
           kind == RadiaTranslucencyCase::BoxFrontLayer;
}

bool RadiaTranslucencyHasVolume(RadiaTranslucencyCase kind) noexcept {
    return (RadiaTranslucencyHasBox(kind) && kind != RadiaTranslucencyCase::BoxOff) ||
           kind == RadiaTranslucencyCase::FogOn || RadiaTranslucencyLightsSmoke(kind);
}

void SetRadiaTranslucencySettings(RadiaTranslucencyCase kind,
                                  render::RadiaTranslucencySettings& settings) noexcept {
    settings.enabled = RadiaTranslucencyHasVolume(kind);
    settings.reflections = kind == RadiaTranslucencyCase::BoxReflection ||
                           kind == RadiaTranslucencyCase::BoxFrontLayer;
    settings.gridPixelSize = 16;
    settings.endDistance = VolumeEndDistance;
    // 이웃과 섞으면 칸의 답이 흐려진다. 안개와 이종 볼륨은 섞은 볼륨을 읽는다.
    settings.spatialFilter = RadiaTranslucencyHasFog(kind) || RadiaTranslucencyHasSmoke(kind);
    // 방 안에서도 광선이 world probe에 닿게 칸(50 cm)을 작게 한다. 볼륨의 칸이 깊이로 50 cm쯤마다
    // 표시하므로, 그보다 작으면 표면 둘레의 probe가 다 있지 않다.
    settings.probeClipmapExtent = 500.0f;
    settings.probeGridResolution = 20;
    settings.probeResolution = 16;
    settings.probeResolution = 16;
}

render::RenderHeightFogDesc RadiaTranslucencyFog() noexcept {
    render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = FogDensity;
    fog.heightFalloff[0] = 0.0f;
    fog.volumetricFog = true;
    fog.volumetricFogDistance = VolumeEndDistance;
    fog.volumetricFogScatteringDistribution = FogForward;
    return fog;
}

void CheckRadiaTranslucency(RadiaTranslucencyCase kind, const render::ViewDesc& view,
                            const RadiaTranslucencyImages& images,
                            const radia_test::RadiaSceneLight& light,
                            RadiaTranslucencyCheckFn check) noexcept {
    if (!RadiaTranslucencyHasVolume(kind)) {
        return;
    }

    const RadiaVolumeImage volume(images.volume, images.layout);
    const bool complete = volume.IsComplete() && images.previous.Size() == images.color.Size();
    check(complete, "scene RG the volume and the image before it are there");
    if (!complete) {
        return;
    }

    if (kind == RadiaTranslucencyCase::FogOn) {
        CheckFog(view, images, volume, check);
        return;
    }

    if (RadiaTranslucencyLightsSmoke(kind)) {
        // 이종 볼륨은 Deferred view만 그린다(47절).
        if (view.renderPath == render::RenderPath::Deferred) {
            CheckRadiaSmoke(kind, view, images, volume, check);
        }

        return;
    }

    if (kind == RadiaTranslucencyCase::BoxFrontLayer) {
        // 앞층은 Deferred view만 추적한다(RDD154).
        const usize pixels = images.color.Size() / 8;
        const bool before = images.boxAverage.Size() == pixels &&
                            images.probeAverage.Size() == pixels &&
                            images.frontLayerAverage.Size() == pixels;
        check(before, "scene RG the averages of the translucent box are there");
        if (before && view.renderPath == render::RenderPath::Deferred) {
            CheckFrontLayer(view, images, light, check);
        }

        return;
    }

    if (kind == RadiaTranslucencyCase::BoxOn) {
        CheckCells(view, volume, images.layout, light, check);
    }

    CheckBox(view, images, light, kind == RadiaTranslucencyCase::BoxReflection, check);
}

} // namespace sandbox
