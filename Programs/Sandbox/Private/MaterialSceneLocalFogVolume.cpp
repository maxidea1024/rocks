#include "MaterialSceneLocalFogVolume.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Renderer/HeightFog.h>
#include <stdio.h>
#include <string.h>

// 장면 LF(지역 안개 볼륨 — Docs/Design/Renderer 40.5e절 LFV1) 값·CPU 참조다.
namespace sandbox {

namespace {

// 볼륨 넷의 중심(cm)·반경(cm)이다(카메라 x 100 — A는 view 깊이 4000, B는 6000).
const rocks::Vec3d SceneLfCenters[LocalFogVolumeSceneVolumeCount] = {
    rocks::Vec3d(4100.0, -1800.0, 0.0), rocks::Vec3d(6100.0, -400.0, 0.0),
    rocks::Vec3d(4100.0, 1500.0, 1500.0), rocks::Vec3d(4100.0, 1500.0, -1500.0)};
const double SceneLfRadii[LocalFogVolumeSceneVolumeCount] = {1000.0, 1500.0, 800.0, 800.0};
// D의 시작 거리(cm — 볼륨 뒤 끝 약 4900보다 멀다)다.
constexpr float SceneLfLateStart = 10000.0f;
// 광원 색·방향이다.
constexpr double SceneLfLightLevel = 3.0;
const rocks::Vec3d SceneLfToLight(0.0, 0.0, 1.0);
// height fog run의 균일 안개(1/cm)와 inscattering 색이다.
constexpr float SceneLfFogDensity = 1.0e-4f;
const rocks::Vec3d SceneLfFogInscattering(0.02, 0.03, 0.04);
// 표본 픽셀이다: A만(왼쪽), A·B 겹침, B만, C(숨김), D(시작 거리). 행은 가운데 바로 아래다.
constexpr rocks::int32 SceneLfRow = 130;
constexpr rocks::int32 SceneLfOnlyAX = 60;
constexpr rocks::int32 SceneLfOverlapX = 95;
constexpr rocks::int32 SceneLfOnlyBX = 140;
constexpr rocks::int32 SceneLfHiddenX = 176;
constexpr rocks::int32 SceneLfHiddenY = 80;
constexpr rocks::int32 SceneLfLateX = 176;
constexpr rocks::int32 SceneLfLateY = 176;
// 볼륨 안개 원평면(cm)과 A 표본 픽셀(froxel 16 px 중심 바로 옆 — 이웃 열 몫이 작다)이다(40.5f절).
constexpr float SceneLfVolumetricFogDistance = 9000.0f;
constexpr rocks::int32 SceneLfVolumetricAX = 55;
constexpr rocks::int32 SceneLfVolumetricRow = 135;
// 볼륨 안개 대조 허용 오차(상대 — 장면 Y와 같다, RGBA16Float 볼륨)다.
constexpr double SceneLfVolumetricRelativeTolerance = 0.05;
// 주입·해석 두 경로 차이의 하한(CPU 예측 — 이보다 작으면 판정이 의미 없다)이다.
constexpr double SceneLfVolumetricGapMinimum = 1.0e-3;
// 대조 허용 오차(상대·절대 — RGBA16Float, GPU float 적분)다.
constexpr double SceneLfRelativeTolerance = 0.02;
constexpr double SceneLfAbsoluteTolerance = 2.0e-3;
// reversed-Z 근평면 장치 깊이다.
constexpr double SceneLfNearDeviceDepth = 1.0;

double SceneLfHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d SceneLfPixel(const LocalFogVolumeSceneReadback& run, rocks::uint32 path,
                          rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
    return rocks::Vec3d(SceneLfHalfAt(run.colors[path], pixel * 4),
                        SceneLfHalfAt(run.colors[path], pixel * 4 + 1),
                        SceneLfHalfAt(run.colors[path], pixel * 4 + 2));
}

// 픽셀 중심 광선 방향(근평면 점 — 셰이더와 같다)이다.
rocks::Vec3d SceneLfRay(const rocks::render::RenderView& view, rocks::int32 x,
                        rocks::int32 y) noexcept {
    const double ndcX = (x + 0.5 - view.viewRectMin.x) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5 - view.viewRectMin.y) / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneLfNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 하늘 픽셀 참조다: 해석 안개(F — 수신점은 셰이더처럼 방향 × 하늘 거리) 위 지역 안개 볼륨(L)이다:
// L.rgb + F.rgb·L.a.
rocks::Vec3d SceneLfExpected(const LocalFogVolumeSceneReadback& run, rocks::int32 x,
                             rocks::int32 y) noexcept {
    const rocks::Vec3d ray = SceneLfRay(run.view, x, y);
    const rocks::render::LocalFogVolumeSample local = rocks::render::EvaluateLocalFogVolumes(
        run.volumes.instances.View(), ray, rocks::render::LocalFogVolumeSkyDistance,
        run.volumes.globalStartDistance, run.lighting);
    const rocks::render::HeightFogSample analytic = rocks::render::EvaluateHeightFog(
        run.fogConstants, ray * static_cast<double>(run.fogConstants.fogDistances.y),
        rocks::Vec3d());
    return local.luminance + analytic.color * local.transmittance;
}

void SceneLfReport(const char* label, const rocks::Vec3d& actual,
                   const rocks::Vec3d& expected) noexcept {
    printf("    scene LF %s: (%.5f, %.5f, %.5f) expected (%.5f, %.5f, %.5f)\n", label, actual.x,
           actual.y, actual.z, expected.x, expected.y, expected.z);
}

bool SceneLfNearWithin(const rocks::Vec3d& actual, const rocks::Vec3d& expected,
                       double relative) noexcept {
    const double a[3] = {actual.x, actual.y, actual.z};
    const double e[3] = {expected.x, expected.y, expected.z};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(a[channel] - e[channel]) >
            SceneLfAbsoluteTolerance + relative * rocks::math::Abs(e[channel])) {
            return false;
        }
    }

    return true;
}

bool SceneLfNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected) noexcept {
    return SceneLfNearWithin(actual, expected, SceneLfRelativeTolerance);
}

// view 사각형 기준 픽셀 위치(실수 — 픽셀 중심은 x + 0.5)의 광선 방향이다.
rocks::Vec3d SceneLfRayAt(const rocks::render::RenderView& view, double px, double py) noexcept {
    const double ndcX = px / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - py / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneLfNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// view 전방(카메라가 +X를 본다)이다.
const rocks::Vec3d SceneLfViewForward(1.0, 0.0, 0.0);

// 볼륨 안개 run의 하늘 픽셀 참조다(40.5f절 LFV2 — 셰이더 HeightFogShade 순서, UE와 같다): 해석
// 안개(볼륨 원평면 / cos 앞을 뺀다) 위에 볼륨 열을 얹는다. 지역 안개는 주입이면 볼륨 열 전에(같은
// 구간을 뺀다), 아니면 맨 위에 얹는다(개정 449). 볼륨 열은 적용 셰이더의 xy 삼선형처럼 이웃 froxel
// 넷(중심 광선 열)을 섞는다.
rocks::Vec3d SceneLfVolumetricExpected(const LocalFogVolumeSceneReadback& run, rocks::int32 x,
                                       rocks::int32 y) noexcept {
    const rocks::render::VolumetricFogView& volume = run.volumetricFog;
    const rocks::Vec3d ray = SceneLfRay(run.view, x, y);
    const double cosine = rocks::Dot(ray, SceneLfViewForward);
    const double exclude = volume.farPlane / cosine;
    rocks::render::HeightFogConstants constants = run.fogConstants;
    constants.exponentialFogParameters.w = static_cast<float>(
        rocks::math::Max(static_cast<double>(constants.exponentialFogParameters.w), exclude));
    const double skyDistance = run.fogConstants.fogDistances.y;
    const rocks::render::HeightFogSample analytic =
        rocks::render::EvaluateHeightFog(constants, ray * skyDistance, rocks::Vec3d());
    const rocks::render::LocalFogVolumeSample local = rocks::render::EvaluateLocalFogVolumes(
        run.volumes.instances.View(), ray, rocks::render::LocalFogVolumeSkyDistance,
        run.volumes.globalStartDistance, run.lighting,
        run.volumes.intoVolumetricFog ? exclude : 0.0);
    const bool into = run.volumes.intoVolumetricFog;
    const rocks::Vec3d below =
        into ? local.luminance + analytic.color * local.transmittance : analytic.color;
    // 이웃 froxel 넷의 가중치다(셀 좌표 = 픽셀 중심 / 격자 px − 0.5).
    const double cellSize = static_cast<double>(volume.pixelSize);
    const double cellX = (x + 0.5) / cellSize - 0.5;
    const double cellY = (y + 0.5) / cellSize - 0.5;
    const double baseX = rocks::math::Floor(cellX);
    const double baseY = rocks::math::Floor(cellY);
    rocks::render::VolumetricFogColumnInputs inputs;
    inputs.cameraLocation = run.view.cameraLocation;
    inputs.lightColor = LocalFogVolumeSceneLight().color;
    inputs.toLight = SceneLfToLight;
    inputs.localFogVolumes = &run.volumes;
    const rocks::render::RenderHeightFogDesc fog = LocalFogVolumeSceneFog(true);
    rocks::Vec4d column(0.0, 0.0, 0.0, 0.0);
    for (rocks::uint32 corner = 0; corner < 4; ++corner) {
        const double cornerX = baseX + (corner & 1u);
        const double cornerY = baseY + (corner >> 1u);
        const double weight =
            (1.0 - rocks::math::Abs(cellX - cornerX)) * (1.0 - rocks::math::Abs(cellY - cornerY));
        const rocks::Vec3d cellRay =
            SceneLfRayAt(run.view, (cornerX + 0.5) * cellSize, (cornerY + 0.5) * cellSize);
        inputs.rayDirection = cellRay;
        inputs.cosToForward = rocks::Dot(cellRay, SceneLfViewForward);
        column = column + rocks::render::EvaluateVolumetricFogColumnAtDepth(fog, volume, inputs,
                                                                            skyDistance * cosine) *
                              weight;
    }

    const rocks::Vec3d fogged(column.x + below.x * column.w, column.y + below.y * column.w,
                              column.z + below.z * column.w);
    return into ? fogged : local.luminance + fogged * local.transmittance;
}

// 볼륨 안개 run 픽셀 하나를 CPU와 대조하고 결과를 알린다.
bool SceneLfVolumetricMatches(const LocalFogVolumeSceneReadback& run, const char* label,
                              rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::Vec3d actual = SceneLfPixel(run, 0, x, y);
    const rocks::Vec3d expected = SceneLfVolumetricExpected(run, x, y);
    const bool near = SceneLfNearWithin(actual, expected, SceneLfVolumetricRelativeTolerance);
    if (!near) {
        SceneLfReport(label, actual, expected);
    }

    return near;
}

// tile (tx, ty)와 이웃 tile이 모두 볼륨이 없는가다(볼륨 안개 xy 삼선형이 이웃 froxel을 섞어도
// 볼륨 매질이 닿지 않는다).
bool SceneLfIsolatedEmptyTile(const rocks::render::LocalFogVolumeView& tiles, rocks::int32 tx,
                              rocks::int32 ty) noexcept {
    for (rocks::int32 dy = -1; dy <= 1; ++dy) {
        for (rocks::int32 dx = -1; dx <= 1; ++dx) {
            const rocks::int32 nx = rocks::math::Clamp(tx + dx, 0, tiles.tiles.x - 1);
            const rocks::int32 ny = rocks::math::Clamp(ty + dy, 0, tiles.tiles.y - 1);
            const rocks::usize tile = static_cast<rocks::usize>(ny) * tiles.tiles.x + nx;
            if (tiles.tileData[tile * tiles.tileStride] != 0) {
                return false;
            }
        }
    }

    return true;
}

bool SceneLfZero(const rocks::Vec3d& value) noexcept {
    return value.x == 0.0 && value.y == 0.0 && value.z == 0.0;
}

// 픽셀 하나를 CPU와 대조하고 결과를 알린다.
bool SceneLfMatches(const LocalFogVolumeSceneReadback& run, const char* label, rocks::int32 x,
                    rocks::int32 y) noexcept {
    const rocks::Vec3d actual = SceneLfPixel(run, 0, x, y);
    const rocks::Vec3d expected = SceneLfExpected(run, x, y);
    const bool near = SceneLfNear(actual, expected);
    if (!near) {
        SceneLfReport(label, actual, expected);
    }

    return near;
}

bool SceneLfSameBytes(const rocks::Array<rocks::uint8>& left,
                      const rocks::Array<rocks::uint8>& right) noexcept {
    return !left.IsEmpty() && left.Size() == right.Size() &&
           memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

} // namespace

bool LocalFogVolumeSceneVolumetric(LocalFogVolumeSceneMode mode) noexcept {
    return mode == LocalFogVolumeSceneMode::VolumetricFog ||
           mode == LocalFogVolumeSceneMode::IntoVolumetricFog ||
           mode == LocalFogVolumeSceneMode::ZeroDensity ||
           mode == LocalFogVolumeSceneMode::NotIntoVolumetricFog ||
           mode == LocalFogVolumeSceneMode::VolumetricFogHidden ||
           mode == LocalFogVolumeSceneMode::IntoVolumetricFogHidden;
}

bool LocalFogVolumeSceneFogHidden(LocalFogVolumeSceneMode mode) noexcept {
    return mode == LocalFogVolumeSceneMode::HeightFogHidden ||
           mode == LocalFogVolumeSceneMode::VolumetricFogHidden ||
           mode == LocalFogVolumeSceneMode::IntoVolumetricFogHidden;
}

bool LocalFogVolumeSceneNotInto(LocalFogVolumeSceneMode mode) noexcept {
    return mode == LocalFogVolumeSceneMode::NotIntoVolumetricFog ||
           mode == LocalFogVolumeSceneMode::VolumetricFogHidden;
}

rocks::render::RenderLocalFogVolumeDesc
LocalFogVolumeSceneVolume(rocks::uint32 index, LocalFogVolumeSceneMode mode) noexcept {
    rocks::render::RenderLocalFogVolumeDesc desc;
    desc.location = SceneLfCenters[index];
    desc.radius = SceneLfRadii[index];
    if (index == 0 && mode == LocalFogVolumeSceneMode::PrioritySwap) {
        desc.fogSortPriority = -1;
    }

    if (index == 1) {
        desc.heightFogExtinction = 2.0f;
        desc.heightFogFalloff = 500.0f;
        desc.fogEmissive = rocks::Vec3(0.02f, 0.04f, 0.08f);
        desc.fogAlbedo = rocks::Vec3(0.8f, 0.9f, 1.0f);
    }

    desc.visible = index != 2;
    desc.fogStartDistance = index == 3 ? SceneLfLateStart : 0.0f;
    return desc;
}

rocks::render::RenderLightDesc LocalFogVolumeSceneLight() noexcept {
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Directional;
    light.direction = SceneLfToLight;
    light.tangent = rocks::Vec3d(1.0, 0.0, 0.0);
    light.color = rocks::Vec3d(SceneLfLightLevel, SceneLfLightLevel, SceneLfLightLevel);
    light.castShadows = false;
    return light;
}

rocks::render::RenderHeightFogDesc LocalFogVolumeSceneFog(bool volumetric) noexcept {
    rocks::render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = SceneLfFogDensity;
    fog.heightFalloff[0] = 0.0f;
    fog.inscatteringColor = SceneLfFogInscattering;
    fog.volumetricFog = volumetric;
    fog.volumetricFogDistance = SceneLfVolumetricFogDistance;
    return fog;
}

void CheckLocalFogVolumeScene(
    const LocalFogVolumeSceneReadback (&runs)[LocalFogVolumeSceneRunCount],
    LocalFogVolumeSceneCheck check) noexcept {
    const LocalFogVolumeSceneReadback& base = runs[0];
    const LocalFogVolumeSceneReadback& off = runs[1];
    const LocalFogVolumeSceneReadback& swapped = runs[2];
    const LocalFogVolumeSceneReadback& fogged = runs[3];
    const LocalFogVolumeSceneReadback& volumetric = runs[4];
    const LocalFogVolumeSceneReadback& into = runs[5];
    const LocalFogVolumeSceneReadback& zeroDensity = runs[6];
    const LocalFogVolumeSceneReadback& notInto = runs[7];
    const LocalFogVolumeSceneReadback& heightHidden = runs[8];
    const LocalFogVolumeSceneReadback& volumetricHidden = runs[9];
    const LocalFogVolumeSceneReadback& intoHidden = runs[10];
    bool present = true;
    for (const LocalFogVolumeSceneReadback& run : runs) {
        present = present && run.present;
    }

    check(present, "scene LF runs read back");
    if (!present) {
        return;
    }

    // 볼륨 목록: 숨긴 C는 빠지고 B(먼 것)가 A보다 먼저다. 우선순위를 바꾼 run은 A가 먼저다.
    const auto firstX = [](const LocalFogVolumeSceneReadback& run) noexcept {
        return run.volumes.instances.IsEmpty() ? 0.0 : run.volumes.instances[0].center.x;
    };
    check(base.volumes.instances.Size() == 3 && firstX(base) > 5000.0,
          "scene LF lists the visible volumes back to front");
    check(swapped.volumes.instances.Size() == 3 && firstX(swapped) < 5000.0,
          "scene LF draws the lower priority volume behind");
    check(off.volumes.instances.IsEmpty(), "scene LF lists no volume when the setting is off");
    // 두 경로는 같은 안개다.
    bool samePaths = true;
    for (const LocalFogVolumeSceneReadback& run : runs) {
        samePaths = samePaths && SceneLfSameBytes(run.colors[0], run.colors[1]);
    }

    check(samePaths, "scene LF draws the same fog in Forward+ and Deferred");
    // (1) A만 지나는 픽셀과 B만 지나는 픽셀.
    check(SceneLfMatches(base, "volume A", SceneLfOnlyAX, SceneLfRow) &&
              SceneLfMatches(base, "volume B", SceneLfOnlyBX, SceneLfRow),
          "scene LF single volume pixels match the CPU analytic integral");
    // (2) 볼륨 없는 tile의 픽셀은 0이다.
    const rocks::render::LocalFogVolumeView& tiles = base.volumes;
    rocks::uint32 emptyTiles = 0;
    bool emptyZero = true;
    for (rocks::int32 y = 0; y < base.size.y; ++y) {
        for (rocks::int32 x = 0; x < base.size.x; ++x) {
            const rocks::usize tile =
                static_cast<rocks::usize>(y / static_cast<rocks::int32>(tiles.tilePixelSize)) *
                    static_cast<rocks::usize>(tiles.tiles.x) +
                static_cast<rocks::usize>(x / static_cast<rocks::int32>(tiles.tilePixelSize));
            if (tiles.tileData[tile * tiles.tileStride] != 0) {
                continue;
            }

            const bool tileCorner = static_cast<rocks::uint32>(x) % tiles.tilePixelSize == 0 &&
                                    static_cast<rocks::uint32>(y) % tiles.tilePixelSize == 0;
            emptyTiles += tileCorner ? 1u : 0u;
            emptyZero = emptyZero && SceneLfZero(SceneLfPixel(base, 0, x, y));
        }
    }

    check(emptyTiles > 0 && emptyZero, "scene LF tiles without volumes keep the scene color");
    // (3) 겹친 픽셀과 우선순위를 바꾼 run.
    const rocks::Vec3d overlap = SceneLfPixel(base, 0, SceneLfOverlapX, SceneLfRow);
    const rocks::Vec3d overlapSwapped = SceneLfPixel(swapped, 0, SceneLfOverlapX, SceneLfRow);
    const rocks::Vec3d expectedSwapped = SceneLfExpected(swapped, SceneLfOverlapX, SceneLfRow);
    const rocks::Vec3d expectedOverlap = SceneLfExpected(base, SceneLfOverlapX, SceneLfRow);
    check(SceneLfMatches(base, "overlap", SceneLfOverlapX, SceneLfRow) &&
              SceneLfMatches(swapped, "overlap swapped", SceneLfOverlapX, SceneLfRow),
          "scene LF overlapping volumes composite back to front like the CPU");
    const double predicted = rocks::math::Abs(expectedSwapped.z - expectedOverlap.z);
    check(predicted > SceneLfAbsoluteTolerance &&
              rocks::math::Abs(overlapSwapped.z - overlap.z) > predicted * 0.5,
          "scene LF sort priority changes the overlap order");
    // (4) 숨긴 볼륨·시작 거리 볼륨.
    check(SceneLfZero(SceneLfPixel(base, 0, SceneLfHiddenX, SceneLfHiddenY)) &&
              SceneLfZero(SceneLfPixel(base, 0, SceneLfLateX, SceneLfLateY)),
          "scene LF hidden and not yet started volumes add nothing");
    // (5) height fog 위.
    check(SceneLfMatches(fogged, "on height fog", SceneLfOnlyAX, SceneLfRow) &&
              SceneLfMatches(fogged, "height fog only", SceneLfHiddenX, SceneLfHiddenY),
          "scene LF composites over the analytic height fog like the CPU");
    // (6) 끈 run.
    bool offZero = true;
    for (rocks::usize index = 0; index * 2 < off.colors[0].Size(); ++index) {
        offZero = offZero && (index % 4 == 3 || SceneLfHalfAt(off.colors[0], index) == 0.0);
    }

    check(offZero, "scene LF draws nothing when local fog volumes are off");
    printf("    scene LF: volume A (%.4f, %.4f, %.4f), overlap blue %.4f (CPU %.4f), swapped %.4f "
           "(CPU %.4f), empty tiles %u, on fog %.4f\n",
           SceneLfPixel(base, 0, SceneLfOnlyAX, SceneLfRow).x,
           SceneLfPixel(base, 0, SceneLfOnlyAX, SceneLfRow).y,
           SceneLfPixel(base, 0, SceneLfOnlyAX, SceneLfRow).z, overlap.z, expectedOverlap.z,
           overlapSwapped.z, expectedSwapped.z, emptyTiles,
           SceneLfPixel(fogged, 0, SceneLfOnlyAX, SceneLfRow).x);

    // 볼륨 안개 run(40.5f절 LFV2).
    check(volumetric.volumetricFog.enabled && into.volumetricFog.enabled &&
              zeroDensity.volumetricFog.enabled && notInto.volumetricFog.enabled,
          "scene LF volumetric runs draw the volumetric fog");
    check(volumetric.volumes.instances.IsEmpty() && into.volumes.intoVolumetricFog &&
              zeroDensity.volumes.intoVolumetricFog && !notInto.volumes.intoVolumetricFog,
          "scene LF puts the volumes into the volumetric fog only when the setting is on");
    // (8) 주입 run: A 픽셀 = CPU 열, 볼륨에서 먼 tile은 (7)과 같다.
    check(SceneLfVolumetricMatches(into, "in volumetric fog", SceneLfVolumetricAX,
                                   SceneLfVolumetricRow),
          "scene LF volume voxelized into the volumetric fog matches the CPU column");
    const rocks::render::LocalFogVolumeView& intoTiles = into.volumes;
    rocks::uint32 isolatedPixels = 0;
    bool isolatedSame = true;
    bool zeroDensitySame = true;
    for (rocks::int32 y = 0; y < into.size.y; ++y) {
        for (rocks::int32 x = 0; x < into.size.x; ++x) {
            const rocks::Vec3d reference = SceneLfPixel(volumetric, 0, x, y);
            zeroDensitySame =
                zeroDensitySame && SceneLfNear(SceneLfPixel(zeroDensity, 0, x, y), reference);
            const rocks::int32 tileSize = static_cast<rocks::int32>(intoTiles.tilePixelSize);
            if (!SceneLfIsolatedEmptyTile(intoTiles, x / tileSize, y / tileSize)) {
                continue;
            }

            ++isolatedPixels;
            isolatedSame = isolatedSame && SceneLfNear(SceneLfPixel(into, 0, x, y), reference);
        }
    }

    check(isolatedPixels > 0 && isolatedSame,
          "scene LF volumetric fog away from the volumes is the same with or without them");
    // (9) 최대 밀도 0: 볼륨 안개 구간 안 볼륨은 해석 평가에서도 빠져 (7)과 같다.
    check(zeroDensitySame, "scene LF zero density volumes add nothing inside the volumetric fog");
    // (10) 주입 끔: 볼륨 안개 위 해석 LFV(UE 독립 LFV pass 순서 — 개정 449)다. 두 경로는 값이
    // 가깝다(UE 설계 — 같은 매질을 다르게 적분). 그래서 (8)과의 차이가 CPU가 예측한 차이와 부호가
    // 같고 크기가 그 반 안인지 본다.
    const rocks::Vec3d intoA = SceneLfPixel(into, 0, SceneLfVolumetricAX, SceneLfVolumetricRow);
    const rocks::Vec3d notIntoA =
        SceneLfPixel(notInto, 0, SceneLfVolumetricAX, SceneLfVolumetricRow);
    const rocks::Vec3d volumetricA =
        SceneLfPixel(volumetric, 0, SceneLfVolumetricAX, SceneLfVolumetricRow);
    const rocks::Vec3d intoExpected =
        SceneLfVolumetricExpected(into, SceneLfVolumetricAX, SceneLfVolumetricRow);
    const rocks::Vec3d notIntoExpected =
        SceneLfVolumetricExpected(notInto, SceneLfVolumetricAX, SceneLfVolumetricRow);
    const double predictedGap = notIntoExpected.x - intoExpected.x;
    const double actualGap = notIntoA.x - intoA.x;
    check(SceneLfVolumetricMatches(notInto, "analytic under volumetric fog", SceneLfVolumetricAX,
                                   SceneLfVolumetricRow) &&
              rocks::math::Abs(predictedGap) > SceneLfVolumetricGapMinimum &&
              rocks::math::Abs(actualGap - predictedGap) < rocks::math::Abs(predictedGap) * 0.5,
          "scene LF analytic path without voxelization matches the CPU and its gap to the "
          "voxelized path");
    check(!SceneLfNear(intoA, volumetricA),
          "scene LF voxelized volume brightens the volumetric fog");
    printf("    scene LF volumetric: A in fog %.4f (CPU %.4f), analytic %.4f (CPU %.4f), fog "
           "only %.4f, isolated pixels %u\n",
           intoA.x, intoExpected.x, notIntoA.x, notIntoExpected.x, volumetricA.x, isolatedPixels);
    // (11) 안개 숨김 run(44.5f절 VC6c1).
    const auto hiddenLikeBase = [&](const LocalFogVolumeSceneReadback& run) noexcept {
        return run.fogConstants.fogDistances.w == rocks::render::HeightFogHiddenInView &&
               SceneLfSameBytes(run.colors[0], base.colors[0]) &&
               SceneLfSameBytes(run.colors[1], base.colors[1]);
    };
    const bool heightSame = hiddenLikeBase(heightHidden);
    const bool volumetricSame =
        volumetricHidden.volumetricFog.enabled && hiddenLikeBase(volumetricHidden);
    printf("    scene LF fog hidden in the main pass: height fog same bytes as without fog %s, "
           "volumetric fog %s\n",
           heightSame ? "yes" : "no", volumetricSame ? "yes" : "no");
    check(heightSame && volumetricSame,
          "scene LF fog hidden in the main pass leaves only the local fog volumes");
    // (12) 주입 숨김 run(개정 451): 볼륨 안개에 넣은 볼륨도 fog pass 결과와 함께 버린다.
    const bool intoHiddenSame =
        intoHidden.fogConstants.fogDistances.w == rocks::render::HeightFogHiddenInView &&
        intoHidden.volumetricFog.enabled && intoHidden.volumes.intoVolumetricFog &&
        SceneLfSameBytes(intoHidden.colors[0], off.colors[0]) &&
        SceneLfSameBytes(intoHidden.colors[1], off.colors[1]);
    printf("    scene LF injected volumes with the fog hidden in the main pass: same bytes as the "
           "run without local fog %s\n",
           intoHiddenSame ? "yes" : "no");
    check(intoHiddenSame, "scene LF fog hidden in the main pass drops the local fog volumes "
                          "injected into the volumetric fog");
}

} // namespace sandbox
