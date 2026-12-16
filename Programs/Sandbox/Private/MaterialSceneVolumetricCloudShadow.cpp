#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <stdio.h>
#include <string.h>

// 장면 CS(구름 그림자 맵 — Docs/Design/Renderer 44.5d절 VC4a) 대조다. 렌더러가 export한 추적·최종
// 맵을 렌더러와 따로 계산한 CPU 맵 공간·texel 참조·복제·2×2 축소와 견준다.
namespace sandbox {

namespace {

// 원본 M_VolumeConstant의 소멸(1/m — 장면 CL과 같다)과 층 두께(m)다.
constexpr double SceneCsExtinction = 0.002;
constexpr double SceneCsLayerMeters = 1000.0;
// 대조 간격(추적 texel), RGBA16Float 앞 깊이 허용(상대 2⁻¹⁰ — 반올림 두 번), 소멸·광학 깊이
// 허용(상대 1%·절대 1e−4), 스침 판정 층 반지름 흔들기(km — ± 1 m)와 허용 비율(2%)이다.
constexpr rocks::int32 SceneCsStride = 4;
constexpr double SceneCsDepthRelative = 1.0 / 1024.0;
constexpr double SceneCsRelative = 0.01;
constexpr double SceneCsAbsolute = 1.0e-4;
constexpr double SceneCsGrazeKm = 0.001;
constexpr double SceneCsGrazeFraction = 0.02;

double SceneCsHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::render::VolumetricCloudShadowTexel SceneCsTexel(const rocks::Array<rocks::uint8>& bytes,
                                                       const rocks::IntVec2& size, rocks::int32 x,
                                                       rocks::int32 y) noexcept {
    const rocks::usize texel = static_cast<rocks::usize>(y) * size.x + x;
    rocks::render::VolumetricCloudShadowTexel value;
    value.frontDepthKm = SceneCsHalf(bytes, texel * 4);
    value.meanExtinction = SceneCsHalf(bytes, texel * 4 + 1);
    value.maxOpticalDepth = SceneCsHalf(bytes, texel * 4 + 2);
    return value;
}

double SceneCsConstantExtinction(const rocks::Vec3d&, const void*) noexcept {
    return SceneCsExtinction;
}

bool SceneCsNear(double actual, double expected, double relative, double absolute) noexcept {
    return rocks::math::Abs(actual - expected) <= relative * rocks::math::Abs(expected) + absolute;
}

bool SceneCsTexelNear(const rocks::render::VolumetricCloudShadowTexel& actual,
                      const rocks::render::VolumetricCloudShadowTexel& expected) noexcept {
    return SceneCsNear(actual.frontDepthKm, expected.frontDepthKm, SceneCsDepthRelative,
                       SceneCsAbsolute) &&
           SceneCsNear(actual.meanExtinction, expected.meanExtinction, SceneCsRelative,
                       SceneCsAbsolute) &&
           SceneCsNear(actual.maxOpticalDepth, expected.maxOpticalDepth, SceneCsRelative,
                       SceneCsAbsolute);
}

rocks::render::VolumetricCloudLayer SceneCsLayer(double radiusDeltaKm) noexcept {
    rocks::render::VolumetricCloudLayer layer = rocks::render::VolumetricCloudLayerOf(
        VolumetricCloudSceneCloud(), rocks::render::RenderSkyAtmosphereDesc{});
    layer.bottomRadiusKm += radiusDeltaKm;
    layer.topRadiusKm += radiusDeltaKm;
    return layer;
}

// 렌더러와 따로 정한 맵 공간이다(카메라 원점, 마지막 렌더러 frame).
rocks::render::VolumetricCloudShadowMap
SceneCsSpace(const VolumetricCloudSceneReadback& run) noexcept {
    rocks::render::VolumetricCloudSettings settings;
    settings.shadowMapTemporalNewFrameWeight = VolumetricCloudSceneShadowWeight(run.mode);
    return rocks::render::VolumetricCloudShadowMapOf(SceneCsLayer(0.0),
                                                     VolumetricCloudSceneSun(run.mode), settings,
                                                     rocks::Vec3d(), run.lastFrame);
}

struct SceneCsTraceResult {
    bool matches = true;
    rocks::uint32 compared = 0;
    rocks::uint32 grazing = 0;
    double centerOpticalDepth = 0.0;
};

// (2) 추적 맵 texel을 CPU 참조와 견준다. 층 반지름 ± 1 m의 참조가 서로 다르면 스침으로 센다.
SceneCsTraceResult
SceneCsCompareTraced(const VolumetricCloudSceneReadback& run,
                     const rocks::render::VolumetricCloudShadowMap& space) noexcept {
    SceneCsTraceResult result;
    const rocks::render::VolumetricCloudLayer layers[] = {
        SceneCsLayer(0.0), SceneCsLayer(SceneCsGrazeKm), SceneCsLayer(-SceneCsGrazeKm)};
    for (rocks::int32 y = SceneCsStride / 2; y < run.shadowTracedSize.y; y += SceneCsStride) {
        for (rocks::int32 x = SceneCsStride / 2; x < run.shadowTracedSize.x; x += SceneCsStride) {
            const rocks::IntVec2 texel(x, y);
            const rocks::render::VolumetricCloudShadowTexel actual =
                SceneCsTexel(run.shadowTraced, run.shadowTracedSize, x, y);
            rocks::render::VolumetricCloudShadowTexel expected[3];
            for (rocks::uint32 index = 0; index < 3; ++index) {
                expected[index] = rocks::render::EvaluateVolumetricCloudShadowTexel(
                    layers[index], space, texel, &SceneCsConstantExtinction, nullptr);
            }

            const bool stable = SceneCsTexelNear(expected[1], expected[0]) &&
                                SceneCsTexelNear(expected[2], expected[0]);
            if (!stable) {
                ++result.grazing;
                continue;
            }

            ++result.compared;
            if (!SceneCsTexelNear(actual, expected[0])) {
                if (result.matches) {
                    printf("    scene CS texel (%d, %d): GPU (%.4f, %.6f, %.4f) CPU (%.4f, %.6f, "
                           "%.4f)\n",
                           x, y, actual.frontDepthKm, actual.meanExtinction, actual.maxOpticalDepth,
                           expected[0].frontDepthKm, expected[0].meanExtinction,
                           expected[0].maxOpticalDepth);
                }

                result.matches = false;
            }
        }
    }

    const rocks::int32 center = run.shadowTracedSize.x / 2;
    result.centerOpticalDepth =
        SceneCsTexel(run.shadowTraced, run.shadowTracedSize, center, center).maxOpticalDepth;
    return result;
}

// (4) 최종 맵을 GPU 추적 맵에서 CPU로 만든 값(1/2 추적이면 복제 뒤 2×2 축소 한 번)과 견준다.
bool SceneCsCompareFiltered(const VolumetricCloudSceneReadback& run,
                            const rocks::render::VolumetricCloudShadowMap& space,
                            rocks::uint32& compared) noexcept {
    const rocks::IntVec2 fullSize(static_cast<rocks::int32>(space.resolution),
                                  static_cast<rocks::int32>(space.resolution));
    const rocks::IntVec2 expectedSize = rocks::render::VolumetricCloudShadowFilteredSize(fullSize);
    if (run.shadowMapSize != expectedSize) {
        return false;
    }

    // 2×2 축소 원천 순서(UE (0,0)·(1,0)·(1,1)·(0,1))다.
    const rocks::IntVec2 corners[] = {rocks::IntVec2(0, 0), rocks::IntVec2(1, 0),
                                      rocks::IntVec2(1, 1), rocks::IntVec2(0, 1)};
    bool matches = true;
    for (rocks::int32 y = 0; y < expectedSize.y; ++y) {
        for (rocks::int32 x = 0; x < expectedSize.x; ++x) {
            rocks::render::VolumetricCloudShadowTexel quad[4];
            for (rocks::uint32 index = 0; index < 4; ++index) {
                const rocks::IntVec2 full(x * 2 + corners[index].x, y * 2 + corners[index].y);
                const rocks::IntVec2 source =
                    rocks::render::VolumetricCloudShadowTracingSource(full, space.tracingScale);
                quad[index] =
                    SceneCsTexel(run.shadowTraced, run.shadowTracedSize, source.x, source.y);
            }

            const rocks::render::VolumetricCloudShadowTexel expected =
                rocks::render::FilterVolumetricCloudShadowQuad(quad);
            const rocks::render::VolumetricCloudShadowTexel actual =
                SceneCsTexel(run.shadowMap, run.shadowMapSize, x, y);
            ++compared;
            if (!SceneCsTexelNear(actual, expected)) {
                if (matches) {
                    printf("    scene CS filtered (%d, %d): GPU (%.4f, %.6f, %.4f) CPU (%.4f, "
                           "%.6f, %.4f)\n",
                           x, y, actual.frontDepthKm, actual.meanExtinction, actual.maxOpticalDepth,
                           expected.frontDepthKm, expected.meanExtinction,
                           expected.maxOpticalDepth);
                }

                matches = false;
            }
        }
    }

    return matches;
}

} // namespace

void CheckVolumetricCloudShadowScene(
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    const VolumetricCloudSceneReadback (&shadowRuns)[VolumetricCloudShadowSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    // (1) 장면 CL run의 해는 구름 그림자를 드리우지 않는다.
    bool noMaps = true;
    for (const VolumetricCloudSceneReadback& run : cloudRuns) {
        noMaps = noMaps && !run.shadowPresent;
    }

    check(noMaps, "scene CL runs have no cloud shadow map");
    for (const VolumetricCloudSceneReadback& run : shadowRuns) {
        const rocks::render::VolumetricCloudShadowMap space = SceneCsSpace(run);
        const bool readable =
            run.present && run.shadowPresent &&
            run.shadowTracedSize ==
                rocks::IntVec2(static_cast<rocks::int32>(space.tracingResolution),
                               static_cast<rocks::int32>(space.tracingResolution));
        check(readable, "scene CS run reads back its traced cloud shadow map");
        if (!readable) {
            continue;
        }

        // (5) 렌더러 맵 공간이 따로 계산한 것과 같다(1/2 추적 오프셋은 마지막 frame mod 4).
        const bool sameSpace =
            run.shadowSpace.resolution == space.resolution &&
            run.shadowSpace.tracingScale == space.tracingScale &&
            run.shadowSpace.tracingOffset == space.tracingOffset &&
            rocks::math::Abs(run.shadowSpace.sampleCount - space.sampleCount) < 1.0e-6;
        check(sameSpace, "scene CS renderer map space matches the CPU map space and offset");

        const SceneCsTraceResult traced = SceneCsCompareTraced(run, space);
        check(traced.matches && traced.compared > 0 &&
                  traced.grazing <= static_cast<rocks::uint32>(SceneCsGrazeFraction *
                                                               (traced.compared + traced.grazing)),
              "scene CS traced cloud shadow texels match the CPU reference");

        // (3) 평면 해석 해: σ × 두께 ÷ cosθ × (표본 수 ÷ N) — 행렬 코드와 따로다.
        const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(run.mode);
        const double cosine = sun.direction.z / sun.direction.Length();
        const double samples =
            rocks::platform::PlatformMath::Ceil(space.sampleCount - 0.5) / space.sampleCount;
        const double analytic = SceneCsExtinction * SceneCsLayerMeters / cosine * samples;
        check(SceneCsNear(traced.centerOpticalDepth, analytic, SceneCsRelative, SceneCsAbsolute),
              "scene CS center optical depth matches the planar analytic value");

        rocks::uint32 filteredCount = 0;
        const bool filtered = SceneCsCompareFiltered(run, space, filteredCount);
        check(filtered, "scene CS final cloud shadow map is the CPU expansion and 2x2 filter of "
                        "the traced map");
        printf("    scene CS %s: traced %u texels (grazing %u), center optical depth %.4f "
               "(analytic %.4f), filtered %u texels, offset (%d, %d)\n",
               run.mode == VolumetricCloudSceneMode::CloudShadow ? "tilted" : "half",
               traced.compared, traced.grazing, traced.centerOpticalDepth, analytic, filteredCount,
               run.shadowSpace.tracingOffset.x, run.shadowSpace.tracingOffset.y);
    }
}

} // namespace sandbox
