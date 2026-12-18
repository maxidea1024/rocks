#include "MaterialSceneVolumetricCloud.h"

#include "MaterialSceneSimpleElements.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/BuiltinResources.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <stdio.h>
#include <string.h>

// 장면 CS(구름 그림자 맵 — Docs/Design/Renderer 44.5d절 VC4a·VC4b) 대조다. 렌더러가 export한
// 추적·최종 맵을 렌더러와 따로 계산한 CPU 맵 공간·texel 참조·복제·2×2 축소와 견주고, 맵을 읽는 구름
// 추적을 CPU ShadowMap·None 참조와 견준다.
namespace sandbox {

namespace {

// 원본 M_VolumeConstant·M_VolumeHalfSpace의 소멸(1/m — 장면 CL과 같다)과 층 두께(m)다.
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
// 반공간 경계(world X = 0)를 흔드는 거리(cm — ± 1 m, GPU float 표본 위치 오차보다 훨씬 크다)다.
constexpr double SceneCsBoundaryShiftCm = 100.0;
// 경계 열 판정: 매질 그림자 texel은 최대 광학 깊이가 층을 다 지나는 값의 절반보다 큰 texel이고, CPU
// 값이 그 문턱의 ± 2% 안이면 그 행은 애매해 건너뛴다(건너뛴 행은 대조 행의 2% 이하).
constexpr double SceneCsBoundaryFraction = 0.5;
constexpr double SceneCsBoundaryAmbiguity = 0.02;
// 불투명 그림자 run(44.5d절 VC4b2): 최소 대조 수, 층 경계 상한 비율, 그림자가 분명한 텍셀 최소
// 수다.
constexpr rocks::uint32 SceneCsOpaqueMinCompared = 100;
constexpr double SceneCsOpaqueMaxBoundaryRatio = 0.02;
constexpr rocks::uint32 SceneCsOpaqueMinShadowed = 4;
// 표면 run(44.5d절 VC4b3): 격자 시작·간격(픽셀), 바닥 윗면 높이(cm), 비율 허용(절대 0.005·상대
// 1% — RGBA16Float 장면 색·GPU bilinear 가중 정밀도), 직접광이 있다고 볼 최소 초록 값, 그림자가
// 분명한 T 문턱, 분석 해 비교 여유(cm — 반공간 경계에서 떨어진 쪽)와 허용(상대 2% — 평면 근사),
// 최소 대조·그림자·분석 픽셀 수다.
constexpr rocks::int32 SceneCsSurfaceGridStart = 4;
constexpr rocks::int32 SceneCsSurfaceGridStep = 8;
constexpr double SceneCsSurfaceFloorTopCm = 0.0;
constexpr double SceneCsSurfaceAbsolute = 0.005;
constexpr double SceneCsSurfaceRelative = 0.01;
constexpr double SceneCsSurfaceMinDirect = 0.01;
constexpr double SceneCsSurfaceShadowedT = 0.9;
constexpr double SceneCsSurfaceAnalyticMarginCm = 5000.0;
constexpr double SceneCsSurfaceAnalyticRelative = 0.02;
constexpr rocks::uint32 SceneCsSurfaceMinCompared = 900;
constexpr rocks::uint32 SceneCsSurfaceMinShadowed = 100;
constexpr rocks::uint32 SceneCsSurfaceMinAnalytic = 50;
// 층 바닥 높이(cm — 장면 CL 층 바닥 1 km)다.
constexpr double SceneCsSurfaceLayerBottomCm = 100000.0;
// 반투명 안개 run(44.5f절 VC6c1 리뷰 반영): 안개 run이 달라야 하는 판 격자 픽셀 몫이다.
constexpr double SceneCsFogMinChangedShare = 0.5;
// 정점 run(44.5d절 VC4b3b): 판 테두리에서 뺄 여유(cm — 래스터 경계 픽셀), 정점 보간이 픽셀 T와
// 분명히 다르다고 볼 차이와 그런 픽셀 최소 수, 최소 대조·그림자 픽셀 수, 물이 어두워졌다고 볼
// 비율과 최소 픽셀 수, 무게중심 좌표 안쪽 허용이다.
constexpr double SceneCsVertexEdgeMarginCm = 1000.0;
constexpr double SceneCsVertexInterpolationGap = 0.02;
constexpr rocks::uint32 SceneCsVertexMinInterpolated = 10;
constexpr rocks::uint32 SceneCsVertexMinCompared = 300;
constexpr rocks::uint32 SceneCsVertexMinShadowed = 50;
constexpr double SceneCsVertexWaterDarker = 0.98;
constexpr rocks::uint32 SceneCsVertexWaterMinDarker = 50;
constexpr double SceneCsVertexBarycentricSlack = 1.0e-6;
// 판 윗면 삼각형 상한(상자 면마다 정점 4 — 삼각형 둘)이다.
constexpr rocks::uint32 SceneCsVertexMaxTopTriangles = 2;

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

// M_VolumeHalfSpace다: world X ≥ 0(UE If — AEqualsB 없으면 A ≥ B가 AGreaterThanB)에서만 소멸이
// 있다. context는 경계를 옮길 거리(cm, double)다.
double SceneCsHalfSpaceExtinction(const rocks::Vec3d& position, const void* context) noexcept {
    const double shift = *static_cast<const double*>(context);
    return position.x + shift >= 0.0 ? SceneCsExtinction : 0.0;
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

bool SceneCsSameBytes(const rocks::Array<rocks::uint8>& left,
                      const rocks::Array<rocks::uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// 대기 atmosphere 아래 장면 구름의 층이다(반지름을 radiusDeltaKm 옮긴다).
rocks::render::VolumetricCloudLayer
SceneCsLayerOf(const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
               double radiusDeltaKm) noexcept {
    rocks::render::VolumetricCloudLayer layer =
        rocks::render::VolumetricCloudLayerOf(VolumetricCloudSceneCloud(), atmosphere);
    layer.bottomRadiusKm += radiusDeltaKm;
    layer.topRadiusKm += radiusDeltaKm;
    return layer;
}

rocks::render::VolumetricCloudLayer SceneCsLayer(double radiusDeltaKm) noexcept {
    return SceneCsLayerOf(rocks::render::RenderSkyAtmosphereDesc{}, radiusDeltaKm);
}

// 렌더러와 따로 정한 맵 공간이다(카메라 원점, 주어진 렌더러 frame).
rocks::render::VolumetricCloudShadowMap SceneCsSpace(VolumetricCloudSceneMode mode,
                                                     rocks::uint64 frame) noexcept {
    rocks::render::VolumetricCloudSettings settings;
    settings.shadowMapTemporalNewFrameWeight = VolumetricCloudSceneShadowWeight(mode);
    return rocks::render::VolumetricCloudShadowMapOf(
        SceneCsLayer(0.0), VolumetricCloudSceneSun(mode), settings, rocks::Vec3d(), frame);
}

// run 머티리얼의 CPU 매질이다(반공간 run은 경계 이동 거리를 context로 받는다).
struct SceneCsMedium {
    rocks::render::VolumetricCloudShadowExtinction extinction = nullptr;
    const void* context = nullptr;
};

// 층 반지름(± 1 m)·반공간 경계(± 1 m)를 흔든 참조다: [0]은 그대로, 나머지는 흔든 값이다.
constexpr rocks::uint32 SceneCsVariantCount = 5;
const double SceneCsShifts[] = {0.0, SceneCsBoundaryShiftCm, -SceneCsBoundaryShiftCm};

struct SceneCsVariants {
    rocks::render::VolumetricCloudShadowTexel texels[SceneCsVariantCount];
    bool stable = true;
};

SceneCsVariants SceneCsEvaluate(bool halfSpace,
                                const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
                                const rocks::render::VolumetricCloudShadowMap& space,
                                const rocks::IntVec2& texel) noexcept {
    const auto medium = [&](rocks::uint32 shift) noexcept {
        SceneCsMedium value;
        value.extinction = halfSpace ? &SceneCsHalfSpaceExtinction : &SceneCsConstantExtinction;
        value.context = &SceneCsShifts[shift];
        return value;
    };
    const rocks::render::VolumetricCloudLayer layers[] = {
        SceneCsLayerOf(atmosphere, 0.0), SceneCsLayerOf(atmosphere, SceneCsGrazeKm),
        SceneCsLayerOf(atmosphere, -SceneCsGrazeKm)};
    const rocks::uint32 layerOf[SceneCsVariantCount] = {0, 1, 2, 0, 0};
    const rocks::uint32 shiftOf[SceneCsVariantCount] = {0, 0, 0, 1, 2};
    SceneCsVariants result;
    for (rocks::uint32 index = 0; index < SceneCsVariantCount; ++index) {
        const SceneCsMedium chosen = medium(shiftOf[index]);
        result.texels[index] = rocks::render::EvaluateVolumetricCloudShadowTexel(
            layers[layerOf[index]], space, texel, chosen.extinction, chosen.context);
        result.stable = result.stable && SceneCsTexelNear(result.texels[index], result.texels[0]);
    }

    return result;
}

struct SceneCsTraceResult {
    bool matches = true;
    rocks::uint32 compared = 0;
    rocks::uint32 grazing = 0;
    double centerOpticalDepth = 0.0;
};

// (2) 추적 맵(RGBA16Float byte) texel을 대기 atmosphere 층·매질(halfSpace면 반공간)의 CPU
// 참조와 견준다. 흔든 참조가 서로 다르면 스침으로 센다.
SceneCsTraceResult
SceneCsCompareTraced(const rocks::Array<rocks::uint8>& traced, const rocks::IntVec2& tracedSize,
                     bool halfSpace, const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
                     const rocks::render::VolumetricCloudShadowMap& space) noexcept {
    SceneCsTraceResult result;
    for (rocks::int32 y = SceneCsStride / 2; y < tracedSize.y; y += SceneCsStride) {
        for (rocks::int32 x = SceneCsStride / 2; x < tracedSize.x; x += SceneCsStride) {
            const rocks::render::VolumetricCloudShadowTexel actual =
                SceneCsTexel(traced, tracedSize, x, y);
            const SceneCsVariants expected =
                SceneCsEvaluate(halfSpace, atmosphere, space, rocks::IntVec2(x, y));
            if (!expected.stable) {
                ++result.grazing;
                continue;
            }

            ++result.compared;
            if (!SceneCsTexelNear(actual, expected.texels[0])) {
                if (result.matches) {
                    printf("    scene CS texel (%d, %d): GPU (%.4f, %.6f, %.4f) CPU (%.4f, %.6f, "
                           "%.4f)\n",
                           x, y, actual.frontDepthKm, actual.meanExtinction, actual.maxOpticalDepth,
                           expected.texels[0].frontDepthKm, expected.texels[0].meanExtinction,
                           expected.texels[0].maxOpticalDepth);
                }

                result.matches = false;
            }
        }
    }

    const rocks::int32 center = tracedSize.x / 2;
    result.centerOpticalDepth = SceneCsTexel(traced, tracedSize, center, center).maxOpticalDepth;
    return result;
}

bool SceneCsGrazingWithin(const SceneCsTraceResult& traced) noexcept {
    return traced.grazing <=
           static_cast<rocks::uint32>(SceneCsGrazeFraction * (traced.compared + traced.grazing));
}

// run 해의 층을 다 지나는 광선의 평면 해석 광학 깊이다(VolumetricCloudSceneUniformOpticalDepth).
double SceneCsAnalyticOpticalDepth(const VolumetricCloudSceneReadback& run,
                                   const rocks::render::VolumetricCloudShadowMap& space) noexcept {
    return VolumetricCloudSceneUniformOpticalDepth(VolumetricCloudSceneSun(run.mode), space);
}

struct SceneCsBoundaryResult {
    bool matches = true;
    rocks::uint32 rows = 0;
    rocks::uint32 skipped = 0;
    rocks::uint32 interiorRows = 0;
    rocks::int32 centerColumn = -1;
};

// (6) 반공간 run: 대조 행마다 매질 그림자 texel 수(문턱 = 해석 광학 깊이 × 0.5)가 GPU와 CPU에서
// 같다(경계가 행 안에 있는 행이 하나 이상). 가운데 행의 경계 열(첫 texel과 상태가 다른 첫 열)도
// 돌려준다.
SceneCsBoundaryResult SceneCsCompareBoundary(const VolumetricCloudSceneReadback& run,
                                             const rocks::render::VolumetricCloudShadowMap& space,
                                             double analytic) noexcept {
    SceneCsBoundaryResult result;
    const double threshold = analytic * SceneCsBoundaryFraction;
    const rocks::int32 centerRow = run.shadowTracedSize.y / 2;
    for (rocks::int32 y = SceneCsStride / 2; y < run.shadowTracedSize.y; y += SceneCsStride) {
        rocks::int32 gpuCount = 0;
        rocks::int32 cpuCount = 0;
        bool ambiguous = false;
        for (rocks::int32 x = 0; x < run.shadowTracedSize.x; ++x) {
            const double gpu =
                SceneCsTexel(run.shadowTraced, run.shadowTracedSize, x, y).maxOpticalDepth;
            const SceneCsMedium medium{&SceneCsHalfSpaceExtinction, &SceneCsShifts[0]};
            const double cpu = rocks::render::EvaluateVolumetricCloudShadowTexel(
                                   SceneCsLayer(0.0), space, rocks::IntVec2(x, y),
                                   medium.extinction, medium.context)
                                   .maxOpticalDepth;
            gpuCount += gpu > threshold ? 1 : 0;
            cpuCount += cpu > threshold ? 1 : 0;
            ambiguous = ambiguous ||
                        rocks::math::Abs(cpu - threshold) <= SceneCsBoundaryAmbiguity * threshold;
        }

        if (y == centerRow - centerRow % SceneCsStride + SceneCsStride / 2) {
            const bool first =
                SceneCsTexel(run.shadowTraced, run.shadowTracedSize, 0, y).maxOpticalDepth >
                threshold;
            for (rocks::int32 x = 1; x < run.shadowTracedSize.x && result.centerColumn < 0; ++x) {
                const bool state =
                    SceneCsTexel(run.shadowTraced, run.shadowTracedSize, x, y).maxOpticalDepth >
                    threshold;
                result.centerColumn = state != first ? x : -1;
            }
        }

        if (ambiguous) {
            ++result.skipped;
            continue;
        }

        ++result.rows;
        // 경계선은 맵에서 기울어 위·아래 행에서는 맵 밖으로 나간다 — 행 안에 경계가 있는 행을 센다.
        result.interiorRows += cpuCount > 0 && cpuCount < run.shadowTracedSize.x ? 1u : 0u;
        if (gpuCount != cpuCount) {
            if (result.matches) {
                printf("    scene CS boundary row %d: GPU %d shadowed texels, CPU %d\n", y,
                       gpuCount, cpuCount);
            }

            result.matches = false;
        }
    }

    return result;
}

// (7) 맵을 만들지 않는 run이 맵 없이 장면 CL 구름 run과 byte 같은가다.
void SceneCsCheckNoMap(
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    const VolumetricCloudSceneReadback& run, VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback* reference = nullptr;
    for (const VolumetricCloudSceneReadback& cloud : cloudRuns) {
        reference = cloud.mode == VolumetricCloudSceneMode::Cloud ? &cloud : reference;
    }

    const bool same = reference != nullptr && reference->present && run.present &&
                      SceneCsSameBytes(run.color, reference->color) &&
                      SceneCsSameBytes(run.cloudColor, reference->cloudColor) &&
                      SceneCsSameBytes(run.cloudDepth, reference->cloudDepth);
    const bool strength = run.mode == VolumetricCloudSceneMode::CloudShadowNoStrength;
    check(!run.shadowPresent, strength ? "scene CS zero-strength run makes no cloud shadow map"
                                       : "scene CS run with the shadow map CVar off makes no map");
    check(same, strength ? "scene CS zero-strength run matches the scene CL cloud run byte for byte"
                         : "scene CS run with the shadow map CVar off matches the scene CL cloud "
                           "run byte for byte");
    printf("    scene CS %s: no map, same bytes as scene CL cloud run %s\n",
           strength ? "strength 0" : "CVar off", same ? "yes" : "no");
}

// 맵 표본 문맥이다(44.5d절 VC4b): readback한 최종 맵 texel·크기, 그 view 카메라 기준 translated →
// 광원 clip 행렬과 far km다. 광원 1은 맵이 없다(광학 깊이 0).
struct SceneCsShadowSampler {
    rocks::Span<const rocks::render::VolumetricCloudShadowTexel> texels;
    rocks::IntVec2 size;
    rocks::Mat4d translatedToClip;
    double farDepthKm = 0.0;
};

double SceneCsShadowOpticalDepth(rocks::uint32 light, const rocks::Vec3d& translatedCm,
                                 const void* context) noexcept {
    const SceneCsShadowSampler& sampler = *static_cast<const SceneCsShadowSampler*>(context);
    double depth = 0.0;
    if (light == 0) {
        (void)rocks::render::SampleVolumetricCloudShadow(sampler.texels, sampler.size,
                                                         sampler.translatedToClip,
                                                         sampler.farDepthKm, translatedCm, &depth);
    }

    return depth;
}

// 상자 밖 대표 추적 텍셀(가로 1/4·세로 가운데 — 가운데는 상자)의 휘도다(읽지 못했으면 음수).
double SceneCsCenterLuminance(const VolumetricCloudSceneReadback& run) noexcept {
    const rocks::usize texels =
        static_cast<rocks::usize>(run.traceSize.x) * static_cast<rocks::usize>(run.traceSize.y);
    if (!run.present || texels == 0 || run.cloudColor.Size() != texels * 8) {
        return -1.0;
    }

    const rocks::usize center = static_cast<rocks::usize>(run.traceSize.y / 2) * run.traceSize.x +
                                static_cast<rocks::usize>(run.traceSize.x / 4);
    return SceneCsHalf(run.cloudColor, center * 4);
}

// (8) 적용 run: 노드 없는 머티리얼의 구름 추적 격자 텍셀이 readback한 최종 맵을 표본으로 쓰는 CPU
// ShadowMap 참조와 같다.
void SceneCsCheckApplied(const VolumetricCloudSceneReadback& run, double centerOpticalDepth,
                         double analytic, rocks::Allocator& allocator,
                         VolumetricCloudSceneCheck check) noexcept {
    rocks::Array<rocks::render::VolumetricCloudShadowTexel> texels(allocator);
    const rocks::usize count = static_cast<rocks::usize>(run.shadowMapSize.x) *
                               static_cast<rocks::usize>(run.shadowMapSize.y);
    bool converted = run.shadowMap.Size() == count * 8 && texels.TryReserve(count).IsOk();
    for (rocks::int32 y = 0; converted && y < run.shadowMapSize.y; ++y) {
        for (rocks::int32 x = 0; converted && x < run.shadowMapSize.x; ++x) {
            converted =
                texels.TryPushBack(SceneCsTexel(run.shadowMap, run.shadowMapSize, x, y)).IsOk();
        }
    }

    check(converted, "scene CS applied run converts its final cloud shadow map");
    if (!converted) {
        return;
    }

    SceneCsShadowSampler sampler;
    sampler.texels =
        rocks::Span<const rocks::render::VolumetricCloudShadowTexel>(texels.Data(), texels.Size());
    sampler.size = run.shadowMapSize;
    sampler.translatedToClip = rocks::render::VolumetricCloudShadowTranslatedToClip(
        run.shadowSpace, run.view.cameraLocation);
    sampler.farDepthKm = run.shadowSpace.farDepthKm;
    const VolumetricCloudSceneGridResult grid = CompareVolumetricCloudSceneGrid(
        run, rocks::render::VolumetricCloudLightTransmittance::ShadowMap,
        &SceneCsShadowOpticalDepth, &sampler, "scene CS applied");
    check(VolumetricCloudSceneGridPasses(grid),
          "scene CS cloud without the advanced output node reads its self shadow from the cloud "
          "shadow map (CPU shadow map reference)");
    printf("    scene CS applied: strength 0.5, center optical depth %.4f (analytic %.4f), traced "
           "%u texels (%.4f..%.4f), layer boundary %u\n",
           centerOpticalDepth, analytic, grid.compared, grid.lowest, grid.highest, grid.boundary);
}

// (9) 맵 없음 run: 노드 없는 머티리얼은 맵이 없으면 광원 투과율 1이다(자기 그림자 없음 — UE와
// 같다).
void SceneCsCheckNone(const VolumetricCloudSceneReadback& run,
                      VolumetricCloudSceneCheck check) noexcept {
    check(run.present && !run.shadowPresent,
          "scene CS run without castCloudShadows makes no cloud shadow map");
    const VolumetricCloudSceneGridResult grid =
        CompareVolumetricCloudSceneGrid(run, rocks::render::VolumetricCloudLightTransmittance::None,
                                        nullptr, nullptr, "scene CS none");
    check(VolumetricCloudSceneGridPasses(grid),
          "scene CS cloud without the advanced output node and without a map has no self shadow "
          "(CPU reference without light transmittance)");
    printf("    scene CS none: traced %u texels (%.4f..%.4f), layer boundary %u\n", grid.compared,
           grid.lowest, grid.highest, grid.boundary);
}

// (10)·(11) 불투명 그림자 run(44.5d절 VC4b2): 구름 그림자 맵은 없다. 켠 run은 격자 텍셀이 그림자
// 상자를 줄인·늘인 해석 참조 사이이고 그림자가 분명한 텍셀이 있으며, CVar 끈 run은 그림자 없는
// 참조와 같다.
void SceneCsCheckOpaque(const VolumetricCloudSceneReadback& run,
                        VolumetricCloudSceneCheck check) noexcept {
    const bool shadowed = run.mode == VolumetricCloudSceneMode::CloudOpaqueShadow;
    check(run.present && !run.shadowPresent,
          "scene CS opaque shadow run makes no cloud shadow map");
    const VolumetricCloudSceneOpaqueResult result = CompareVolumetricCloudSceneOpaqueGrid(
        run, shadowed, shadowed ? "scene CS opaque" : "scene CS opaque disabled");
    const bool counted =
        result.compared >= SceneCsOpaqueMinCompared &&
        result.boundary <= rocks::math::Max(1.0, result.compared * SceneCsOpaqueMaxBoundaryRatio);
    if (shadowed) {
        check(result.matches && counted && result.shadowed >= SceneCsOpaqueMinShadowed,
              "scene CS cloud samples in the shadow of the opaque caster lose the light 0 "
              "scattering (between the shrunk and grown analytic caster references)");
    } else {
        check(result.matches && counted,
              "scene CS cloud ignores the opaque shadow when "
              "render.volumetric_cloud.shadow.sample_atmospheric_light_shadowmap is 0");
    }

    printf("    scene CS opaque %s: traced %u texels, shadowed %u (darkest green ratio %.4f), "
           "layer boundary %u\n",
           shadowed ? "applied" : "disabled", result.compared, result.shadowed, result.darkestRatio,
           result.boundary);
}

// (5) 1/2 추적 run: 프레임마다 렌더러 오프셋이 그 frame의 CPU 값이고 넷이 모두 다르며, 프레임마다
// 최종 맵이 CPU 복제·축소다.
bool SceneCsCheckHalfFrames(const VolumetricCloudSceneReadback& run) noexcept {
    bool matches = run.shadowFrameCount == VolumetricCloudShadowSceneHalfFrames;
    for (rocks::uint32 index = 0; matches && index < run.shadowFrameCount; ++index) {
        const rocks::render::VolumetricCloudShadowMap space =
            SceneCsSpace(run.mode, run.firstFrame + index);
        matches =
            run.shadowFrameOffsets[index] == space.tracingOffset && run.shadowFrameFiltered[index];
        for (rocks::uint32 other = 0; other < index; ++other) {
            matches = matches && run.shadowFrameOffsets[other] != run.shadowFrameOffsets[index];
        }
    }

    return matches;
}

// 장면 색(RGBA16Float) 픽셀의 초록이다.
double SceneCsGreen(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                    rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
    return SceneCsHalf(run.color, pixel * 4 + 1);
}

bool SceneCsSurfaceNear(double actual, double expected) noexcept {
    return rocks::math::Abs(actual - expected) <=
           SceneCsSurfaceAbsolute + SceneCsSurfaceRelative * rocks::math::Abs(expected);
}

// run이 readback한 최종 맵(RGBA16Float)을 표본 texel로 바꾼다. 맵이 없거나 크기가 맞지 않으면
// 거짓이다.
bool SceneCsTexels(const rocks::Array<rocks::uint8>& bytes, const rocks::IntVec2& size,
                   rocks::Array<rocks::render::VolumetricCloudShadowTexel>& texels) noexcept {
    const rocks::usize count =
        static_cast<rocks::usize>(size.x) * static_cast<rocks::usize>(size.y);
    bool converted =
        size.x > 0 && size.y > 0 && bytes.Size() == count * 8 && texels.TryReserve(count).IsOk();
    for (rocks::int32 y = 0; converted && y < size.y; ++y) {
        for (rocks::int32 x = 0; converted && x < size.x; ++x) {
            converted = texels.TryPushBack(SceneCsTexel(bytes, size, x, y)).IsOk();
        }
    }

    return converted;
}

bool SceneCsMapTexels(const VolumetricCloudSceneReadback& run,
                      rocks::Array<rocks::render::VolumetricCloudShadowTexel>& texels) noexcept {
    return run.shadowPresent && SceneCsTexels(run.shadowMap, run.shadowMapSize, texels);
}

// 판 윗면 삼각형 하나다: 꼭짓점 world xy(cm)와 그 꼭짓점의 정점 구름 그림자(CPU 맵 표본 T)다.
struct SceneCsTopTriangle {
    rocks::Vec3d corners[3];
    double transmittance[3] = {};
};

// 점 p(world xy)의 삼각형 무게중심 좌표다. 안이면 참이다.
bool SceneCsBarycentric(const SceneCsTopTriangle& triangle, const rocks::Vec3d& p,
                        double (&weights)[3]) noexcept {
    const rocks::Vec3d& a = triangle.corners[0];
    const rocks::Vec3d& b = triangle.corners[1];
    const rocks::Vec3d& c = triangle.corners[2];
    const double area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (area == 0.0) {
        return false;
    }

    weights[0] = ((b.x - p.x) * (c.y - p.y) - (c.x - p.x) * (b.y - p.y)) / area;
    weights[1] = ((c.x - p.x) * (a.y - p.y) - (a.x - p.x) * (c.y - p.y)) / area;
    weights[2] = 1.0 - weights[0] - weights[1];
    return weights[0] >= -SceneCsVertexBarycentricSlack &&
           weights[1] >= -SceneCsVertexBarycentricSlack &&
           weights[2] >= -SceneCsVertexBarycentricSlack;
}

} // namespace

double VolumetricCloudSceneUniformOpticalDepth(
    const rocks::render::RenderLightDesc& sun,
    const rocks::render::VolumetricCloudShadowMap& space) noexcept {
    const double cosine = sun.direction.z / sun.direction.Length();
    const double samples =
        rocks::platform::PlatformMath::Ceil(space.sampleCount - 0.5) / space.sampleCount;
    return static_cast<double>(sun.cloudShadowStrength) * SceneCsExtinction * SceneCsLayerMeters /
           cosine * samples;
}

double
VolumetricCloudSceneUniformTransmittance(const rocks::render::RenderLightDesc& sun) noexcept {
    const rocks::render::VolumetricCloudShadowMap space = rocks::render::VolumetricCloudShadowMapOf(
        SceneCsLayer(0.0), sun, rocks::render::VolumetricCloudSettings{}, rocks::Vec3d(), 0);
    return rocks::platform::PlatformMath::Exp(-VolumetricCloudSceneUniformOpticalDepth(sun, space));
}

bool VolumetricCloudSceneMapTexels(
    const VolumetricCloudSceneReadback& run,
    rocks::Array<rocks::render::VolumetricCloudShadowTexel>& texels) noexcept {
    return SceneCsMapTexels(run, texels);
}

bool VolumetricCloudSceneTexels(
    const rocks::Array<rocks::uint8>& bytes, const rocks::IntVec2& size,
    rocks::Array<rocks::render::VolumetricCloudShadowTexel>& texels) noexcept {
    return SceneCsTexels(bytes, size, texels);
}

bool VolumetricCloudSceneTracedMatches(const char* label, const rocks::Array<rocks::uint8>& traced,
                                       const rocks::IntVec2& tracedSize,
                                       const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
                                       const rocks::render::VolumetricCloudShadowMap& space,
                                       bool halfSpace) noexcept {
    const bool sized = tracedSize.x > 0 && tracedSize.y > 0 &&
                       traced.Size() == static_cast<rocks::usize>(tracedSize.x) * tracedSize.y * 8;
    if (!sized) {
        printf("    %s traced map: %u bytes for %d x %d\n", label,
               static_cast<rocks::uint32>(traced.Size()), tracedSize.x, tracedSize.y);
        return false;
    }

    const SceneCsTraceResult result =
        SceneCsCompareTraced(traced, tracedSize, halfSpace, atmosphere, space);
    printf("    %s traced map: %u texels compared, %u grazing, center optical depth %g, %s\n",
           label, result.compared, result.grazing, result.centerOpticalDepth,
           result.matches ? "matching" : "mismatching");
    return result.matches && result.compared > 0 && SceneCsGrazingWithin(result);
}

bool VolumetricCloudShadowSceneFilteredMatches(
    const rocks::Array<rocks::uint8>& traced, const rocks::IntVec2& tracedSize,
    const rocks::Array<rocks::uint8>& map, const rocks::IntVec2& mapSize,
    const rocks::render::VolumetricCloudShadowMap& space) noexcept {
    const rocks::int32 resolution = static_cast<rocks::int32>(space.resolution);
    const rocks::IntVec2 fullSize(resolution, resolution);
    const rocks::IntVec2 expectedSize = rocks::render::VolumetricCloudShadowFilteredSize(fullSize);
    const rocks::int32 scale = static_cast<rocks::int32>(space.tracingScale);
    if (mapSize != expectedSize || tracedSize.x * scale != resolution ||
        tracedSize.y * scale != resolution ||
        traced.Size() != static_cast<rocks::usize>(tracedSize.x) * tracedSize.y * 8 ||
        map.Size() != static_cast<rocks::usize>(mapSize.x) * mapSize.y * 8) {
        return false;
    }

    // 2×2 축소 소스 순서(UE (0,0)·(1,0)·(1,1)·(0,1))다.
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
                quad[index] = SceneCsTexel(traced, tracedSize, source.x, source.y);
            }

            const rocks::render::VolumetricCloudShadowTexel expected =
                rocks::render::FilterVolumetricCloudShadowQuad(quad);
            const rocks::render::VolumetricCloudShadowTexel actual =
                SceneCsTexel(map, mapSize, x, y);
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

void CheckVolumetricCloudShadowScene(
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    const VolumetricCloudSceneReadback (&shadowRuns)[VolumetricCloudShadowSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept {
    // (1) 장면 CL run의 해는 구름 그림자를 드리우지 않는다.
    bool noMaps = true;
    for (const VolumetricCloudSceneReadback& run : cloudRuns) {
        noMaps = noMaps && !run.shadowPresent;
    }

    check(noMaps, "scene CL runs have no cloud shadow map");
    for (const VolumetricCloudSceneReadback& run : shadowRuns) {
        if (run.mode == VolumetricCloudSceneMode::CloudShadowNoStrength ||
            run.mode == VolumetricCloudSceneMode::CloudShadowDisabled) {
            SceneCsCheckNoMap(cloudRuns, run, check);
            continue;
        }

        if (run.mode == VolumetricCloudSceneMode::CloudShadowNone) {
            SceneCsCheckNone(run, check);
            continue;
        }

        if (VolumetricCloudSceneOpaqueCaster(run.mode)) {
            SceneCsCheckOpaque(run, check);
            continue;
        }

        const rocks::render::VolumetricCloudShadowMap space = SceneCsSpace(run.mode, run.lastFrame);
        const bool readable =
            run.present && run.shadowPresent &&
            run.shadowTracedSize ==
                rocks::IntVec2(static_cast<rocks::int32>(space.tracingResolution),
                               static_cast<rocks::int32>(space.tracingResolution));
        check(readable, "scene CS run reads back its traced cloud shadow map");
        if (!readable) {
            continue;
        }

        // 렌더러 맵 공간이 따로 계산한 것과 같다(1/2 추적 오프셋은 마지막 frame mod 4).
        const bool sameSpace =
            run.shadowSpace.resolution == space.resolution &&
            run.shadowSpace.tracingScale == space.tracingScale &&
            run.shadowSpace.tracingOffset == space.tracingOffset &&
            rocks::math::Abs(run.shadowSpace.sampleCount - space.sampleCount) < 1.0e-6;
        check(sameSpace, "scene CS renderer map space matches the CPU map space and offset");

        const SceneCsTraceResult traced =
            SceneCsCompareTraced(run.shadowTraced, run.shadowTracedSize,
                                 run.mode == VolumetricCloudSceneMode::CloudShadowBoundary,
                                 rocks::render::RenderSkyAtmosphereDesc{}, space);
        check(traced.matches && traced.compared > 0 && SceneCsGrazingWithin(traced),
              "scene CS traced cloud shadow texels match the CPU reference");

        const double analytic = SceneCsAnalyticOpticalDepth(run, space);
        const bool filtered = VolumetricCloudShadowSceneFilteredMatches(
            run.shadowTraced, run.shadowTracedSize, run.shadowMap, run.shadowMapSize, space);
        check(filtered, "scene CS final cloud shadow map is the CPU expansion and 2x2 filter of "
                        "the traced map");
        const rocks::uint32 filteredCount = static_cast<rocks::uint32>(run.shadowMapSize.x) *
                                            static_cast<rocks::uint32>(run.shadowMapSize.y);
        if (run.mode == VolumetricCloudSceneMode::CloudShadowBoundary) {
            const SceneCsBoundaryResult boundary = SceneCsCompareBoundary(run, space, analytic);
            const rocks::uint32 rowsSeen = boundary.rows + boundary.skipped;
            check(boundary.matches && boundary.interiorRows > 0 && boundary.rows > 0 &&
                      boundary.skipped <=
                          static_cast<rocks::uint32>(SceneCsBoundaryAmbiguity * rowsSeen),
                  "scene CS half-space shadow boundary columns match the CPU prediction");
            printf("    scene CS boundary: traced %u texels (grazing %u), rows %u (interior %u, "
                   "skipped %u), center row boundary column %d of %d, filtered %u texels\n",
                   traced.compared, traced.grazing, boundary.rows, boundary.interiorRows,
                   boundary.skipped, boundary.centerColumn, run.shadowTracedSize.x, filteredCount);
            continue;
        }

        check(SceneCsNear(traced.centerOpticalDepth, analytic, SceneCsRelative, SceneCsAbsolute),
              "scene CS center optical depth matches the planar analytic value");
        if (run.mode == VolumetricCloudSceneMode::CloudShadowApplied) {
            SceneCsCheckApplied(run, traced.centerOpticalDepth, analytic, allocator, check);
            continue;
        }

        const bool half = run.mode == VolumetricCloudSceneMode::CloudShadowHalf;
        if (half) {
            check(SceneCsCheckHalfFrames(run),
                  "scene CS half tracing offsets cycle per frame and every frame's final map is "
                  "the CPU expansion and filter");
        }

        printf("    scene CS %s: traced %u texels (grazing %u), center optical depth %.4f "
               "(analytic %.4f), filtered %u texels, offset (%d, %d)",
               half ? "half" : "tilted", traced.compared, traced.grazing, traced.centerOpticalDepth,
               analytic, filteredCount, run.shadowSpace.tracingOffset.x,
               run.shadowSpace.tracingOffset.y);
        for (rocks::uint32 index = 0; half && index < run.shadowFrameCount; ++index) {
            printf("%s(%d, %d)", index == 0 ? ", frames " : " ", run.shadowFrameOffsets[index].x,
                   run.shadowFrameOffsets[index].y);
        }

        printf("\n");
    }

    // (9) 자기 그림자가 있는 적용 run의 상자 밖 대표 추적 텍셀은 맵 없음 run보다 어둡다.
    double appliedCenter = -1.0;
    double noneCenter = -1.0;
    for (const VolumetricCloudSceneReadback& run : shadowRuns) {
        if (run.mode == VolumetricCloudSceneMode::CloudShadowApplied) {
            appliedCenter = SceneCsCenterLuminance(run);
        } else if (run.mode == VolumetricCloudSceneMode::CloudShadowNone) {
            noneCenter = SceneCsCenterLuminance(run);
        }
    }

    check(appliedCenter > 0.0 && noneCenter > appliedCenter,
          "scene CS cloud shadow map darkens the cloud compared with the run without a map");
    printf("    scene CS off-box texel: applied %.4f, no map %.4f\n", appliedCenter, noneCenter);
}

void CheckVolumetricCloudSurfaceScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSurfaceSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback* full = nullptr;
    const VolumetricCloudSceneReadback* half = nullptr;
    const VolumetricCloudSceneReadback* none = nullptr;
    const VolumetricCloudSceneReadback* dark = nullptr;
    const VolumetricCloudSceneReadback* forward = nullptr;
    const VolumetricCloudSceneReadback* forwardNone = nullptr;
    for (const VolumetricCloudSceneReadback& run : runs) {
        full = run.mode == VolumetricCloudSceneMode::CloudSurface ? &run : full;
        half = run.mode == VolumetricCloudSceneMode::CloudSurfaceHalf ? &run : half;
        none = run.mode == VolumetricCloudSceneMode::CloudSurfaceNone ? &run : none;
        dark = run.mode == VolumetricCloudSceneMode::CloudSurfaceDark ? &run : dark;
        forward = run.mode == VolumetricCloudSceneMode::CloudSurfaceForward ? &run : forward;
        forwardNone =
            run.mode == VolumetricCloudSceneMode::CloudSurfaceForwardNone ? &run : forwardNone;
    }

    const bool present = full != nullptr && half != nullptr && none != nullptr && dark != nullptr &&
                         forward != nullptr && forwardNone != nullptr && full->present &&
                         half->present && none->present && dark->present && forward->present &&
                         forwardNone->present;
    check(present, "scene CS surface runs read back");
    if (!present) {
        return;
    }

    // (5) Forward+ 불투명은 구름 그림자를 곱하지 않는다(UE와 같다).
    const bool forwardSame = SceneCsSameBytes(forward->color, forwardNone->color);
    check(forwardSame, "scene CS Forward+ floor ignores the surface cloud shadow strength (UE "
                       "forward base pass has no opaque cloud shadow)");
    // (1) 맵을 표본 문맥으로 바꾼다.
    check(full->shadowPresent, "scene CS surface run makes a cloud shadow map");
    rocks::Array<rocks::render::VolumetricCloudShadowTexel> texels(allocator);
    const bool converted = SceneCsMapTexels(*full, texels);
    check(converted, "scene CS surface run converts its final cloud shadow map");
    if (!converted) {
        return;
    }

    const rocks::Span<const rocks::render::VolumetricCloudShadowTexel> map(texels.Data(),
                                                                           texels.Size());
    const rocks::Mat4d toClip = rocks::render::VolumetricCloudShadowTranslatedToClip(
        full->shadowSpace, full->view.cameraLocation);
    const rocks::Vec3d toLight = VolumetricCloudSceneSun(full->mode).direction;
    // 매질(world X ≥ 0)을 다 지나는 바닥: 해 쪽 광선이 층 바닥에서 X ≥ 0이다(여유 50 m).
    const double fullShadowX =
        -toLight.x / toLight.z * SceneCsSurfaceLayerBottomCm + SceneCsSurfaceAnalyticMarginCm;
    // 맵 ray march의 표본 수 비율을 곱한 평면 해석 해다(맵 시험 (3)과 같은 식).
    const double analytic =
        rocks::platform::PlatformMath::Exp(-SceneCsAnalyticOpticalDepth(*full, full->shadowSpace));
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 shadowed = 0;
    rocks::uint32 analyticCount = 0;
    rocks::uint32 analyticMismatches = 0;
    double lowest = 1.0;
    const rocks::Vec3d camera = full->view.cameraLocation;
    for (rocks::int32 y = SceneCsSurfaceGridStart; y < full->size.y; y += SceneCsSurfaceGridStep) {
        for (rocks::int32 x = SceneCsSurfaceGridStart; x < full->size.x;
             x += SceneCsSurfaceGridStep) {
            const rocks::Vec3d direction = VolumetricCloudScenePixelRay(*full, x + 0.5, y + 0.5);
            if (!(direction.z < 0.0)) {
                continue;
            }

            const rocks::Vec3d translated =
                direction * ((SceneCsSurfaceFloorTopCm - camera.z) / direction.z);
            const double transmittance = rocks::render::SampleVolumetricCloudShadow(
                map, full->shadowMapSize, toClip, full->shadowSpace.farDepthKm, translated,
                nullptr);
            const double emissive = SceneCsGreen(*dark, x, y);
            const double direct = SceneCsGreen(*none, x, y) - emissive;
            if (!(direct > SceneCsSurfaceMinDirect)) {
                ++mismatches;
                continue;
            }

            const double fullRatio = (SceneCsGreen(*full, x, y) - emissive) / direct;
            const double halfRatio = (SceneCsGreen(*half, x, y) - emissive) / direct;
            const double halfExpected = 1.0 + (transmittance - 1.0) * 0.5;
            ++compared;
            shadowed += transmittance < SceneCsSurfaceShadowedT ? 1u : 0u;
            lowest = rocks::math::Min(lowest, fullRatio);
            if (!SceneCsSurfaceNear(fullRatio, transmittance) ||
                !SceneCsSurfaceNear(halfRatio, halfExpected)) {
                if (mismatches == 0) {
                    printf("    scene CS surface pixel (%d, %d): ratio %.4f (expected %.4f), half "
                           "%.4f (expected %.4f), direct %.4f, emissive %.4f\n",
                           x, y, fullRatio, transmittance, halfRatio, halfExpected, direct,
                           emissive);
                }

                ++mismatches;
            }

            if (camera.x + translated.x > fullShadowX) {
                ++analyticCount;
                analyticMismatches += rocks::math::Abs(transmittance - analytic) <=
                                              SceneCsSurfaceAnalyticRelative * analytic
                                          ? 0u
                                          : 1u;
            }
        }
    }

    check(mismatches == 0 && compared >= SceneCsSurfaceMinCompared,
          "scene CS Deferred floor direct light is scaled by lerp(1, cloud shadow map "
          "transmittance, surface strength) for strengths 1 and 0.5");
    check(shadowed >= SceneCsSurfaceMinShadowed,
          "scene CS floor has pixels clearly in the cloud shadow");
    check(analyticCount >= SceneCsSurfaceMinAnalytic && analyticMismatches == 0,
          "scene CS floor under the whole medium matches the analytic transmittance "
          "exp(-sigma * thickness / cos)");
    printf("    scene CS surface: compared %u pixels, mismatches %u, shadowed %u, darkest ratio "
           "%.4f, analytic %u (%.4f, mismatches %u), Forward+ same bytes %s\n",
           compared, mismatches, shadowed, lowest, analyticCount, analytic, analyticMismatches,
           forwardSame ? "yes" : "no");
}

void CheckVolumetricCloudVertexScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudVertexSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback* translucent = nullptr;
    const VolumetricCloudSceneReadback* translucentOff = nullptr;
    const VolumetricCloudSceneReadback* translucentNone = nullptr;
    const VolumetricCloudSceneReadback* water = nullptr;
    const VolumetricCloudSceneReadback* waterOff = nullptr;
    const VolumetricCloudSceneReadback* waterNone = nullptr;
    for (const VolumetricCloudSceneReadback& run : runs) {
        translucent = run.mode == VolumetricCloudSceneMode::CloudTranslucent ? &run : translucent;
        translucentOff =
            run.mode == VolumetricCloudSceneMode::CloudTranslucentOff ? &run : translucentOff;
        translucentNone =
            run.mode == VolumetricCloudSceneMode::CloudTranslucentNone ? &run : translucentNone;
        water = run.mode == VolumetricCloudSceneMode::CloudWater ? &run : water;
        waterOff = run.mode == VolumetricCloudSceneMode::CloudWaterOff ? &run : waterOff;
        waterNone = run.mode == VolumetricCloudSceneMode::CloudWaterNone ? &run : waterNone;
    }

    const bool present = translucent != nullptr && translucentOff != nullptr &&
                         translucentNone != nullptr && water != nullptr && waterOff != nullptr &&
                         waterNone != nullptr && translucent->present && translucentOff->present &&
                         translucentNone->present && water->present && waterOff->present &&
                         waterNone->present;
    check(present, "scene CS vertex runs read back");
    if (!present) {
        return;
    }

    // (1) 마커를 끄면(다른 pass 마커는 켬) 대표 광원 표면 강도 0인 run과 같다.
    const bool translucentSame = SceneCsSameBytes(translucentOff->color, translucentNone->color);
    const bool waterSame = SceneCsSameBytes(waterOff->color, waterNone->color);
    check(translucentSame, "scene CS translucent plate without the translucent cloud shadow flag "
                           "matches the run without a surface cloud shadow");
    check(waterSame, "scene CS water plate without the water cloud shadow flag matches the run "
                     "without a surface cloud shadow");
    // (2) 맵을 표본 문맥으로 바꾼다.
    check(translucent->shadowPresent, "scene CS translucent run makes a cloud shadow map");
    rocks::Array<rocks::render::VolumetricCloudShadowTexel> texels(allocator);
    const bool converted = SceneCsMapTexels(*translucent, texels);
    check(converted, "scene CS translucent run converts its final cloud shadow map");
    if (!converted) {
        return;
    }

    const rocks::Span<const rocks::render::VolumetricCloudShadowTexel> map(texels.Data(),
                                                                           texels.Size());
    const rocks::Vec3d camera = translucent->view.cameraLocation;
    const rocks::Mat4d toClip =
        rocks::render::VolumetricCloudShadowTranslatedToClip(translucent->shadowSpace, camera);
    const auto sampleAt = [&](const rocks::Vec3d& world) noexcept {
        return rocks::render::SampleVolumetricCloudShadow(map, translucent->shadowMapSize, toClip,
                                                          translucent->shadowSpace.farDepthKm,
                                                          world - camera, nullptr);
    };
    // 판 윗면 삼각형(상자 +Z 면 — 꼭짓점 셋 모두 local z = 반 크기)과 꼭짓점 T다.
    const rocks::render::BuiltinMeshData cube =
        rocks::render::GetBuiltinMeshData(rocks::render::BuiltinMesh::Cube);
    const rocks::Vec3d scale = VolumetricCloudScenePlateHalf * (1.0 / SimpleSceneCubeHalf);
    SceneCsTopTriangle top[SceneCsVertexMaxTopTriangles];
    rocks::uint32 topCount = 0;
    bool topFits = true;
    for (rocks::usize first = 0; first + 2 < cube.indices.Size(); first += 3) {
        bool onTop = true;
        SceneCsTopTriangle triangle;
        for (rocks::usize corner = 0; corner < 3; ++corner) {
            const rocks::render::BuiltinVertex& vertex =
                cube.vertices[cube.indices[first + corner]];
            onTop = onTop && static_cast<double>(vertex.position[2]) == SimpleSceneCubeHalf;
            triangle.corners[corner] =
                rocks::Vec3d(vertex.position[0] * scale.x, vertex.position[1] * scale.y,
                             vertex.position[2] * scale.z) +
                VolumetricCloudSceneFloorCenter;
            triangle.transmittance[corner] = sampleAt(triangle.corners[corner]);
        }

        if (!onTop) {
            continue;
        }

        topFits = topFits && topCount < SceneCsVertexMaxTopTriangles;
        if (topCount < SceneCsVertexMaxTopTriangles) {
            top[topCount++] = triangle;
        }
    }

    check(topFits && topCount == SceneCsVertexMaxTopTriangles,
          "scene CS plate top face is two triangles of the builtin cube");
    const double plateTop = VolumetricCloudSceneFloorCenter.z + VolumetricCloudScenePlateHalf.z;
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 interpolated = 0;
    rocks::uint32 shadowed = 0;
    double lowest = 1.0;
    double widestGap = 0.0;
    for (rocks::int32 y = SceneCsSurfaceGridStart; y < translucent->size.y;
         y += SceneCsSurfaceGridStep) {
        for (rocks::int32 x = SceneCsSurfaceGridStart; x < translucent->size.x;
             x += SceneCsSurfaceGridStep) {
            const rocks::Vec3d direction =
                VolumetricCloudScenePixelRay(*translucent, x + 0.5, y + 0.5);
            if (!(direction.z < 0.0)) {
                continue;
            }

            const rocks::Vec3d hit = camera + direction * ((plateTop - camera.z) / direction.z);
            const rocks::Vec3d local = hit - VolumetricCloudSceneFloorCenter;
            if (rocks::math::Abs(local.x) >
                    VolumetricCloudScenePlateHalf.x - SceneCsVertexEdgeMarginCm ||
                rocks::math::Abs(local.y) >
                    VolumetricCloudScenePlateHalf.y - SceneCsVertexEdgeMarginCm) {
                continue;
            }

            double expected = -1.0;
            for (rocks::uint32 index = 0; expected < 0.0 && index < topCount; ++index) {
                double weights[3] = {};
                if (SceneCsBarycentric(top[index], hit, weights)) {
                    expected = weights[0] * top[index].transmittance[0] +
                               weights[1] * top[index].transmittance[1] +
                               weights[2] * top[index].transmittance[2];
                }
            }

            const double direct = SceneCsGreen(*translucentOff, x, y);
            if (expected < 0.0 || !(direct > SceneCsSurfaceMinDirect)) {
                if (mismatches == 0) {
                    printf("    scene CS translucent pixel (%d, %d): no plate (expected %.4f, "
                           "direct %.4f)\n",
                           x, y, expected, direct);
                }

                ++mismatches;
                continue;
            }

            const double ratio = SceneCsGreen(*translucent, x, y) / direct;
            const double pixelT = sampleAt(hit);
            ++compared;
            shadowed += expected < SceneCsSurfaceShadowedT ? 1u : 0u;
            lowest = rocks::math::Min(lowest, ratio);
            const double gap = rocks::math::Abs(expected - pixelT);
            widestGap = rocks::math::Max(widestGap, gap);
            interpolated += gap > SceneCsVertexInterpolationGap ? 1u : 0u;
            if (!SceneCsSurfaceNear(ratio, expected)) {
                if (mismatches == 0) {
                    printf("    scene CS translucent pixel (%d, %d): ratio %.4f (expected %.4f, "
                           "pixel T %.4f), direct %.4f\n",
                           x, y, ratio, expected, pixelT, direct);
                }

                ++mismatches;
            }
        }
    }

    check(mismatches == 0 && compared >= SceneCsVertexMinCompared,
          "scene CS translucent plate direct light is scaled by the vertex cloud shadow "
          "interpolated across the plate triangles");
    check(interpolated >= SceneCsVertexMinInterpolated,
          "scene CS translucent vertex cloud shadow differs from the per pixel shadow "
          "(interpolated, not sampled per pixel)");
    check(shadowed >= SceneCsVertexMinShadowed,
          "scene CS translucent plate has pixels clearly in the cloud shadow");
    // (6) 물: 켬 run은 끔 run보다 어둡거나 같다(그림자 속 픽셀은 분명히 어둡다).
    rocks::uint32 waterPixels = 0;
    rocks::uint32 darker = 0;
    rocks::uint32 brighter = 0;
    double waterLowest = 1.0;
    for (rocks::int32 y = SceneCsSurfaceGridStart; y < water->size.y; y += SceneCsSurfaceGridStep) {
        for (rocks::int32 x = SceneCsSurfaceGridStart; x < water->size.x;
             x += SceneCsSurfaceGridStep) {
            const double off = SceneCsGreen(*waterOff, x, y);
            if (!(off > SceneCsSurfaceMinDirect)) {
                continue;
            }

            const double on = SceneCsGreen(*water, x, y);
            ++waterPixels;
            waterLowest = rocks::math::Min(waterLowest, on / off);
            darker += on < off * SceneCsVertexWaterDarker ? 1u : 0u;
            brighter += on > off + SceneCsSurfaceAbsolute ? 1u : 0u;
        }
    }

    check(darker >= SceneCsVertexWaterMinDarker && brighter == 0,
          "scene CS water plate darkens under the vertex cloud shadow and never brightens");
    printf("    scene CS vertex: translucent compared %u pixels, mismatches %u, shadowed %u, "
           "darkest ratio %.4f, interpolated %u (widest gap %.4f), off same bytes %s; water %u "
           "pixels, darker %u, brighter %u, darkest ratio %.4f, off same bytes %s\n",
           compared, mismatches, shadowed, lowest, interpolated, widestGap,
           translucentSame ? "yes" : "no", waterPixels, darker, brighter, waterLowest,
           waterSame ? "yes" : "no");
}

void CheckVolumetricCloudTranslucentFogScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudTranslucentFogSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback* clear = nullptr;
    const VolumetricCloudSceneReadback* fog = nullptr;
    const VolumetricCloudSceneReadback* hidden = nullptr;
    for (const VolumetricCloudSceneReadback& run : runs) {
        clear = run.mode == VolumetricCloudSceneMode::CloudTranslucent ? &run : clear;
        fog = run.mode == VolumetricCloudSceneMode::CloudTranslucentFog ? &run : fog;
        hidden = run.mode == VolumetricCloudSceneMode::CloudTranslucentFogHidden ? &run : hidden;
    }

    const bool present = clear != nullptr && fog != nullptr && hidden != nullptr &&
                         clear->present && fog->present && hidden->present;
    check(present, "scene CS translucent fog runs read back");
    if (!present) {
        return;
    }

    // (1) 주 pass에서 숨긴 안개는 반투명 forward 안개 적분과 안개 pass를 모두 건너뛴다.
    const bool hiddenSame = SceneCsSameBytes(clear->color, hidden->color);
    check(hiddenSame, "scene CS translucent plate with the height fog hidden from the main pass "
                      "matches the run without fog");
    // (2) 안개 run의 판 픽셀은 안개 없는 run과 분명히 다르다(시험이 안개를 실제로 본다).
    const rocks::Vec3d camera = clear->view.cameraLocation;
    const double plateTop = VolumetricCloudSceneFloorCenter.z + VolumetricCloudScenePlateHalf.z;
    rocks::uint32 compared = 0;
    rocks::uint32 changed = 0;
    double widest = 0.0;
    for (rocks::int32 y = SceneCsSurfaceGridStart; y < clear->size.y; y += SceneCsSurfaceGridStep) {
        for (rocks::int32 x = SceneCsSurfaceGridStart; x < clear->size.x;
             x += SceneCsSurfaceGridStep) {
            const rocks::Vec3d direction = VolumetricCloudScenePixelRay(*clear, x + 0.5, y + 0.5);
            if (!(direction.z < 0.0)) {
                continue;
            }

            const rocks::Vec3d hit = camera + direction * ((plateTop - camera.z) / direction.z);
            const rocks::Vec3d local = hit - VolumetricCloudSceneFloorCenter;
            if (rocks::math::Abs(local.x) >
                    VolumetricCloudScenePlateHalf.x - SceneCsVertexEdgeMarginCm ||
                rocks::math::Abs(local.y) >
                    VolumetricCloudScenePlateHalf.y - SceneCsVertexEdgeMarginCm) {
                continue;
            }

            const double without = SceneCsGreen(*clear, x, y);
            if (!(without > SceneCsSurfaceMinDirect)) {
                continue;
            }

            const double gap = rocks::math::Abs(SceneCsGreen(*fog, x, y) - without);
            ++compared;
            widest = rocks::math::Max(widest, gap);
            changed += gap > SceneCsSurfaceAbsolute + SceneCsSurfaceRelative * without ? 1u : 0u;
        }
    }

    check(compared >= SceneCsVertexMinCompared &&
              static_cast<double>(changed) >= SceneCsFogMinChangedShare * compared,
          "scene CS translucent plate changes under the height fog");
    printf("    scene CS translucent fog: compared %u pixels, changed %u (widest gap %.4f), "
           "hidden same bytes %s\n",
           compared, changed, widest, hiddenSame ? "yes" : "no");
}

} // namespace sandbox
