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

bool SceneLfNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected) noexcept {
    const double a[3] = {actual.x, actual.y, actual.z};
    const double e[3] = {expected.x, expected.y, expected.z};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(a[channel] - e[channel]) >
            SceneLfAbsoluteTolerance + SceneLfRelativeTolerance * rocks::math::Abs(e[channel])) {
            return false;
        }
    }

    return true;
}

bool SceneLfZero(const rocks::Vec3d& value) noexcept {
    return value.x == 0.0 && value.y == 0.0 && value.z == 0.0;
}

void SceneLfReport(const char* label, const rocks::Vec3d& actual,
                   const rocks::Vec3d& expected) noexcept {
    printf("    scene LF %s: (%.5f, %.5f, %.5f) expected (%.5f, %.5f, %.5f)\n", label, actual.x,
           actual.y, actual.z, expected.x, expected.y, expected.z);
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

rocks::render::RenderHeightFogDesc LocalFogVolumeSceneFog() noexcept {
    rocks::render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = SceneLfFogDensity;
    fog.heightFalloff[0] = 0.0f;
    fog.inscatteringColor = SceneLfFogInscattering;
    fog.volumetricFog = false;
    return fog;
}

void CheckLocalFogVolumeScene(const LocalFogVolumeSceneReadback (&runs)[4],
                              LocalFogVolumeSceneCheck check) noexcept {
    const LocalFogVolumeSceneReadback& base = runs[0];
    const LocalFogVolumeSceneReadback& off = runs[1];
    const LocalFogVolumeSceneReadback& swapped = runs[2];
    const LocalFogVolumeSceneReadback& fogged = runs[3];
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
}

} // namespace sandbox
