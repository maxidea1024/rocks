#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/HeightFog.h>
#include <Renderer/LocalFogVolume.h>
#include <Renderer/VolumetricFog.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 안개(Docs/Design/Renderer 44.5f절 VC6b) 대조다. 대기 없는 구름의 안개 몫을 같은 장면의
// 안개 없는 run에서 바뀐 몫으로 본다: 안개 없는 run 텍셀 (L, T)과 앞 깊이 tAP에서 CPU height
// fog(EvaluateHeightFog — 렌더러와 같은 식)를 구해 L_안개 = fog × 노출 × (1 − T) + fog.a × L을
// 예측한다. 늦은 적용(합성)은 재구성 텍셀과 구름 없는 안개 run의 장면 색으로 합성 픽셀을 예측한다.
namespace sandbox {

namespace {

// 몫 대조 허용(장면 CL 공중 원근과 같다 — 몫의 상대 10% + 큰 값의 fp16 반올림 2^-10 + 절대)이다.
constexpr double SceneFogChangeRelative = 0.1;
constexpr double SceneFogHalfRounding = 1.0 / 1024.0;
constexpr double SceneFogAbsolute = 1.0e-5;
// 구름 텍셀로 볼 투과율 상한과 멈춤 문턱(공중 원근 대조와 같다)이다.
constexpr double SceneFogCloudTransmittance = 0.99;
constexpr double SceneFogStopThreshold = 0.005;
// 안개가 휘도를 분명히 바꾼 텍셀의 비율, 최소 대조 수·바뀐 수, 추적·재구성 텍셀 → 장면 픽셀
// 배율(Mode 1 추적과 Mode 0 재구성은 1/2), 격자 간격이다.
constexpr double SceneFogEffectRatio = 0.05;
constexpr rocks::uint32 SceneFogMinimumCompared = 40;
constexpr rocks::uint32 SceneFogMinimumEffective = 20;
constexpr double SceneFogHalfScale = 2.0;
constexpr rocks::int32 SceneFogGridStep = 2;
// 볼륨 안개 run의 격자 간격(픽셀마다 CPU 열 넷을 적분하므로 성기게 — 짝수라 홀짝이 유지된다)과
// 지역 안개 run에서 합성 순서를 가르는 최소 픽셀 수다.
constexpr rocks::int32 SceneFogVolumetricGridStep = 8;
constexpr rocks::uint32 SceneFogMinimumOrdered = 20;
// 지역 안개 볼륨이 덮었다고 볼 투과율 상한이다.
constexpr double SceneFogLocalCoverTransmittance = 0.95;
constexpr double SceneFogKmToCm = 100000.0;
// 합성 대조(장면 CL 합성과 같은 상대 5% + 절대)와 합성 PS의 bilinear 갈래 문턱(추적 깊이 상대 차
// 0.1 — VolumetricCloudCompose.rsf)이다. 홀수 픽셀의 bilinear 가중은 축마다 원본 텍셀 3/4·이웃
// 1/4이다.
constexpr double SceneFogComposeRelative = 0.05;
constexpr double SceneFogComposeAbsolute = 1.0e-3;
constexpr double SceneFogComposeBilinearThreshold = 0.1;
constexpr double SceneFogComposeNearWeight = 0.75;
// 합성 PS 깊이 경계 갈래의 거리 가중 배수(VolumetricCloudCompose.rsf)다.
constexpr double SceneFogComposeWeightMultiplier = 1000.0;
// 하늘 픽셀의 거리(km — 추적 깊이의 상한)다.
constexpr double SceneFogComposeSkyKm = 65504.0;
// min/max 합성 PS가 앞 깊이가 픽셀 뒤인 텍셀을 버리는 여유(km — VolumetricCloudCompose.rsf)다.
constexpr double SceneFogComposeBehindKm = 0.001;
// 합성 대조가 깊이 경계 갈래로 본 최소 픽셀 수다(상자 둘레 — 볼륨 안개 run은 격자 간격 8이라 적다).
constexpr rocks::uint32 SceneFogMinimumEdges = 4;

double SceneFogHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

// 픽셀 (x, y) 중심 광선이 상자를 비켜 가는 하늘 픽셀인가다(합성 PS의 픽셀 거리가 넷의 추적 깊이
// 최댓값이다 — 래스터도 픽셀 중심으로 상자를 덮는다). 경계 갈래는 바로 옆 픽셀이 상자인 1/2 텍셀이
// 섞일 때만 생기므로 이웃 여유를 두지 않는다.
bool SceneFogSkyPixel(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                      rocks::int32 y) noexcept {
    return !VolumetricCloudSceneRayHitsBox(VolumetricCloudScenePixelRay(run, x + 0.5, y + 0.5));
}

// 불투명 판 run(44.5g절 VC8c 16)의 판 끝에서 이 거리(cm) 안에 닿는 픽셀 중심은 대조하지 않는다
// (래스터 덮개가 반올림에 갈릴 수 있다).
constexpr double SceneFogPlateEdgeMargin = 5.0;

// 합성 PS가 보는 픽셀 (x, y)의 거리(km — 하늘은 추적 깊이 상한)다. 불투명 판 run은 판 아랫면까지의
// 거리이고, 판 끝에 너무 가까우면 음수다. 가림 상자에 닿는 픽셀도 음수다(경계 갈래는 상자 밖만
// 본다).
double SceneFogPixelKm(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                       rocks::int32 y) noexcept {
    if (!VolumetricCloudSceneFogPlate(run.mode)) {
        return SceneFogSkyPixel(run, x, y) ? SceneFogComposeSkyKm : -1.0;
    }

    const rocks::Vec3d direction = VolumetricCloudScenePixelRay(run, x + 0.5, y + 0.5);
    const double distance = VolumetricCloudFogPlateBottom / direction.z;
    const double along =
        rocks::Dot(direction * distance, VolumetricCloudFogPlateAxis) - VolumetricCloudFogPlateEdge;
    if (rocks::math::Abs(along) < SceneFogPlateEdgeMargin) {
        return -1.0;
    }

    return along > 0.0 ? distance / SceneFogKmToCm : SceneFogComposeSkyKm;
}

bool SceneFogSameBytes(const rocks::Array<rocks::uint8>& left,
                       const rocks::Array<rocks::uint8>& right) noexcept {
    return left.Size() == right.Size() && !left.IsEmpty() &&
           memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

// 렌더러와 같은 안개 상수다(방향성 색 0·대기 없음이라 해 유무와 관계없이 방향성 몫이 0이다).
rocks::render::HeightFogConstants
SceneFogConstants(const VolumetricCloudSceneReadback& run) noexcept {
    return rocks::render::ComputeHeightFogConstants(VolumetricCloudSceneFogDesc(run.mode),
                                                    run.view.cameraLocation.z, nullptr,
                                                    rocks::render::HeightFogAtmosphereInputs{});
}

rocks::int32 SceneFogStepOf(const VolumetricCloudSceneReadback& run) noexcept {
    return run.volumetricFog.enabled ? SceneFogVolumetricGridStep : SceneFogGridStep;
}

// top 안개를 under 안개 위에 덮는다(rgb = top + under × top.a, a = 곱)다.
rocks::render::HeightFogSample SceneFogOver(const rocks::render::HeightFogSample& top,
                                            const rocks::render::HeightFogSample& under) noexcept {
    rocks::render::HeightFogSample result;
    result.color = top.color + under.color * top.transmittance;
    result.transmittance = top.transmittance * under.transmittance;
    return result;
}

// 볼륨 안개 몫이다: 적용 셰이더의 xy 삼선형처럼 픽셀 둘레 froxel 넷(중심 광선 열)을 섞고, z는 그
// 점의 view 깊이에서 보간한다.
rocks::render::HeightFogSample SceneFogVolumetric(const VolumetricCloudSceneReadback& run,
                                                  double pixelX, double pixelY,
                                                  double viewDepth) noexcept {
    const rocks::render::VolumetricFogView& volume = run.volumetricFog;
    const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(run.mode);
    const rocks::Vec3d forward =
        VolumetricCloudScenePixelRay(run, run.size.x * 0.5, run.size.y * 0.5);
    const double cellSize = volume.pixelSize;
    const double cellX = pixelX / cellSize - 0.5;
    const double cellY = pixelY / cellSize - 0.5;
    const double baseX = rocks::math::Floor(cellX);
    const double baseY = rocks::math::Floor(cellY);
    rocks::render::VolumetricFogColumnInputs inputs;
    inputs.cameraLocation = run.view.cameraLocation;
    inputs.lightColor = sun.color * static_cast<double>(sun.volumetricScatteringIntensity);
    inputs.toLight = sun.direction;
    inputs.localFogVolumes = &run.localFogVolumes;
    const rocks::render::RenderHeightFogDesc fog = VolumetricCloudSceneFogDesc(run.mode);
    rocks::Vec4d column(0.0, 0.0, 0.0, 0.0);
    for (rocks::uint32 corner = 0; corner < 4; ++corner) {
        const double cornerX = baseX + (corner & 1u);
        const double cornerY = baseY + (corner >> 1u);
        const double weight =
            (1.0 - rocks::math::Abs(cellX - cornerX)) * (1.0 - rocks::math::Abs(cellY - cornerY));
        const double readX = rocks::math::Clamp(cornerX, 0.0, volume.grid.x - 1.0);
        const double readY = rocks::math::Clamp(cornerY, 0.0, volume.grid.y - 1.0);
        inputs.rayDirection =
            VolumetricCloudScenePixelRay(run, (readX + 0.5) * cellSize, (readY + 0.5) * cellSize);
        inputs.cosToForward = rocks::Dot(inputs.rayDirection, forward);
        column = column +
                 rocks::render::EvaluateVolumetricFogColumnAtDepth(fog, volume, inputs, viewDepth) *
                     weight;
    }

    rocks::render::HeightFogSample result;
    result.color = rocks::Vec3d(column.x, column.y, column.z);
    result.transmittance = column.w;
    return result;
}

// 픽셀 (pixelX, pixelY) 방향 direction으로 distance(cm) 떨어진 점의 안개다(셰이더
// VolumetricCloudLateFog와 같은 순서): 해석 안개(볼륨 안개 구간을 뺀다) → 주입이면 지역 안개 →
// 볼륨 안개 → 비주입이면 지역 안개. localFog가 거짓이면 지역 안개를 덮지 않는다(추적 안).
// swapped는 지역 안개와 볼륨 안개의 순서를 바꾼다(대조가 순서를 가르는지 보는 값).
rocks::render::HeightFogSample SceneFogSample(const VolumetricCloudSceneReadback& run,
                                              const rocks::render::HeightFogConstants& base,
                                              const rocks::Vec3d& direction, double distance,
                                              double pixelX, double pixelY, bool localFog,
                                              bool swapped) noexcept {
    if (!run.volumetricFog.enabled) {
        return rocks::render::EvaluateHeightFog(base, direction * distance, rocks::Vec3d());
    }

    const rocks::Vec3d forward =
        VolumetricCloudScenePixelRay(run, run.size.x * 0.5, run.size.y * 0.5);
    const double cosine = rocks::Dot(direction, forward);
    const double exclude = run.volumetricFog.farPlane / cosine;
    rocks::render::HeightFogConstants constants = base;
    constants.exponentialFogParameters.w = static_cast<float>(
        rocks::math::Max(static_cast<double>(constants.exponentialFogParameters.w), exclude));
    rocks::render::HeightFogSample fog =
        rocks::render::EvaluateHeightFog(constants, direction * distance, rocks::Vec3d());
    const rocks::render::HeightFogSample volumetric =
        SceneFogVolumetric(run, pixelX, pixelY, distance * cosine);
    const bool into = run.localFogVolumes.intoVolumetricFog;
    rocks::render::HeightFogSample local;
    if (localFog) {
        const rocks::render::LocalFogVolumeSample sample = rocks::render::EvaluateLocalFogVolumes(
            run.localFogVolumes.instances.View(), direction, distance,
            run.localFogVolumes.globalStartDistance, run.localFogVolumeLighting,
            into ? exclude : 0.0);
        local.color = sample.luminance;
        local.transmittance = sample.transmittance;
    }

    const bool localFirst = into != swapped;
    fog = SceneFogOver(localFirst ? local : volumetric, fog);
    return SceneFogOver(localFirst ? volumetric : local, fog);
}

struct SceneFogResult {
    rocks::uint32 compared = 0;
    rocks::uint32 effective = 0;
    rocks::uint32 mismatches = 0;
    // 지역 안개와 볼륨 안개의 순서를 바꾼 기대값이 허용 밖으로 갈리는 픽셀 수다(합성 대조만 센다).
    rocks::uint32 ordered = 0;
    // 지역 안개 볼륨이 투과율을 분명히 낮춘 픽셀 수다(합성 대조만 센다).
    rocks::uint32 localCovered = 0;
    // 합성 PS 깊이 경계(거리 가중) 갈래로 대조한 픽셀 수다.
    rocks::uint32 edges = 0;
    // 그 가운데 min/max 합성의 가까운 물체 갈래로 대조한 픽셀 수다.
    rocks::uint32 nearEdges = 0;
    // min/max 합성의 깊이 가중 갈래 가운데 불투명 판에 닿은 픽셀과 하늘 픽셀 수다(44.5g절 VC8c 19).
    rocks::uint32 plateEdges = 0;
    rocks::uint32 skyEdges = 0;
    double worst = 0.0;
};

// 안개 run 결과(colorOn)와 안개 없는 run 결과(colorOff·depthOff — 같은 크기)를 격자로 견준다.
// 투과율·앞 깊이는 같아야 한다(depthOn). localFog면 기대값에 지역 안개 볼륨도 덮고(추적 CS —
// 44.5g절 VC8d) 지역 안개가 투과율을 분명히 낮춘 텍셀을 센다.
SceneFogResult SceneFogCompare(const char* label, const VolumetricCloudSceneReadback& run,
                               const rocks::Array<rocks::uint8>& colorOn,
                               const rocks::Array<rocks::uint8>& depthOn,
                               const rocks::Array<rocks::uint8>& colorOff,
                               const rocks::Array<rocks::uint8>& depthOff,
                               const rocks::IntVec2& size, bool localFog = false) noexcept {
    SceneFogResult result;
    const rocks::usize texels =
        static_cast<rocks::usize>(size.x) * static_cast<rocks::usize>(size.y);
    if (texels == 0 || colorOn.Size() != texels * 8 || colorOff.Size() != texels * 8 ||
        depthOn.Size() != texels * 4 || depthOff.Size() != texels * 4) {
        result.mismatches = 1;
        printf("    scene CL fog %s: result sizes differ\n", label);
        return result;
    }

    const rocks::render::HeightFogConstants constants = SceneFogConstants(run);
    const double exposure = run.view.preExposure;
    const rocks::int32 step = SceneFogStepOf(run);
    for (rocks::int32 y = 0; y < size.y; y += step) {
        for (rocks::int32 x = 0; x < size.x; x += step) {
            const rocks::usize texel = static_cast<rocks::usize>(y) * size.x + x;
            const double offT = SceneFogHalf(colorOff, texel * 4 + 3);
            if (!(offT < SceneFogCloudTransmittance)) {
                continue;
            }

            const double depthKm = SceneFogHalf(depthOff, texel * 2);
            const bool same = SceneFogHalf(colorOn, texel * 4 + 3) == offT &&
                              SceneFogHalf(depthOn, texel * 2) == depthKm;
            const double pixelX = (x + 0.5) * SceneFogHalfScale;
            const double pixelY = (y + 0.5) * SceneFogHalfScale;
            // 추적 안 지역 안개 볼륨은 추적 CS만 읽는다(44.5g절 VC8d — localFog).
            const rocks::Vec3d direction = VolumetricCloudScenePixelRay(run, pixelX, pixelY);
            const double distance = depthKm * SceneFogKmToCm;
            const rocks::render::HeightFogSample fog = SceneFogSample(
                run, constants, direction, distance, pixelX, pixelY, localFog, false);
            if (localFog) {
                const rocks::render::LocalFogVolumeSample local =
                    rocks::render::EvaluateLocalFogVolumes(
                        run.localFogVolumes.instances.View(), direction, distance,
                        run.localFogVolumes.globalStartDistance, run.localFogVolumeLighting, 0.0);
                result.localCovered +=
                    local.transmittance < SceneFogLocalCoverTransmittance ? 1u : 0u;
            }

            const double fogColor[3] = {fog.color.x, fog.color.y, fog.color.z};
            const double coverage = 1.0 - offT;
            bool texelMatches = same;
            bool texelEffective = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const double offValue = SceneFogHalf(colorOff, texel * 4 + channel);
                const double onValue = SceneFogHalf(colorOn, texel * 4 + channel);
                const double inscatter = fogColor[channel] * exposure;
                const double expected = inscatter * coverage + fog.transmittance * offValue;
                const double expectedChange = expected - offValue;
                const double actualChange = onValue - offValue;
                // 회색 투과율이 0이면 실제 평균은 [0, 문턱)이다 — 덮개 차만큼 더 허용한다.
                const double tolerance =
                    SceneFogChangeRelative * rocks::math::Abs(expectedChange) +
                    SceneFogHalfRounding *
                        rocks::math::Max(rocks::math::Abs(onValue), rocks::math::Abs(offValue)) +
                    SceneFogAbsolute + (offT == 0.0 ? inscatter * SceneFogStopThreshold : 0.0);
                const double ratio = rocks::math::Abs(actualChange - expectedChange) / tolerance;
                result.worst = rocks::math::Max(result.worst, ratio);
                texelMatches = texelMatches && ratio <= 1.0;
                texelEffective =
                    texelEffective || rocks::math::Abs(expectedChange) >
                                          SceneFogEffectRatio * rocks::math::Abs(offValue);
            }

            if (!texelMatches && result.mismatches == 0) {
                printf("    scene CL fog %s texel (%d, %d): tAP %.3f km, off (%.5f, %.5f, %.5f, "
                       "%.4f), "
                       "on (%.5f, %.5f, %.5f, %.4f), fog (%.5f, %.5f, %.5f, %.4f)%s\n",
                       label, x, y, depthKm, SceneFogHalf(colorOff, texel * 4),
                       SceneFogHalf(colorOff, texel * 4 + 1), SceneFogHalf(colorOff, texel * 4 + 2),
                       offT, SceneFogHalf(colorOn, texel * 4), SceneFogHalf(colorOn, texel * 4 + 1),
                       SceneFogHalf(colorOn, texel * 4 + 2), SceneFogHalf(colorOn, texel * 4 + 3),
                       fogColor[0] * exposure, fogColor[1] * exposure, fogColor[2] * exposure,
                       fog.transmittance, same ? "" : " (transmittance or depth changed)");
            }

            result.mismatches += texelMatches ? 0u : 1u;
            ++result.compared;
            result.effective += texelEffective ? 1u : 0u;
        }
    }

    printf("    scene CL fog %s: %u cloud texels (%u changed > %.0f%%), %u mismatches, worst %g x "
           "tolerance\n",
           label, result.compared, result.effective, SceneFogEffectRatio * 100.0, result.mismatches,
           result.worst);
    return result;
}

// min/max 합성 PS(44.5g절 VC8c)가 깊이 경계로 보는 깊이 범위(km)다.
constexpr double SceneFogComposeMinMaxRangeKm = 1.0;
// min/max 합성 PS의 깊이 가중 갈래(44.5g절 VC8c 9·19)의 상대 깊이 차 가중 배수와, 거리로 맞추는
// 투과율의 아래 끝·바뀜 문턱이다.
constexpr double SceneFogComposeNearDepthMultiplier = 300.0;
constexpr double SceneFogComposeMinTransmittance = 0.0001;
constexpr double SceneFogComposeMinTransmittanceDelta = 0.00001;

// min/max 합성 PS의 갈래다: 깊이 가중 갈래인가(edge), 가까운 물체 때문인가, 넷의 앞 깊이가 모두
// 픽셀 뒤라 PS가 덮지 않는 픽셀인가다.
struct SceneFogMinMaxBranch {
    bool edge = false;
    bool nearSurface = false;
    bool hidden = false;
};

// 거리가 pixelKm인 픽셀의 min/max 합성 갈래다(44.5g절 VC8c 9·19). corners는 (기준, x 이웃, y 이웃,
// 대각) 재구성 텍셀이다. closest 하나라도 끄는 거리 안이거나 넷의 깊이 범위가 1 km 이상이면 깊이
// 가중이다. 범위가 좁으면 넷 모두 앞 깊이 ≤ closest일 때 bilinear, 모두 픽셀 뒤면 덮지 않고, 그
// 밖에는 깊이 가중이다. Deferred의 물 픽셀은 가까운 물체가 없으면 언제나 bilinear다(VC8c 16 — 물 판
// run은 모든 픽셀이 물이다).
SceneFogMinMaxBranch SceneFogBranchMinMax(const VolumetricCloudSceneReadback& late,
                                          const rocks::usize (&corners)[4],
                                          double pixelKm) noexcept {
    const double disableKm =
        static_cast<double>(late.cloudSettings.minDistanceKmToDisableDisocclusion);
    SceneFogMinMaxBranch branch;
    bool allFront = true;
    bool allBehind = true;
    double low = 1.0e30;
    double high = 0.0;
    for (const rocks::usize texel : corners) {
        const double frontKm = SceneFogHalf(late.reconstructDepthMinMax, texel * 4);
        const double closestKm = SceneFogHalf(late.reconstructDepthMinMax, texel * 4 + 2);
        const double furthestKm = SceneFogHalf(late.reconstructDepthMinMax, texel * 4 + 3);
        allFront = allFront && frontKm <= closestKm;
        allBehind = allBehind && frontKm > pixelKm + SceneFogComposeBehindKm;
        branch.nearSurface = branch.nearSurface || closestKm < disableKm;
        low = rocks::math::Min(low, rocks::math::Min(closestKm, furthestKm));
        high = rocks::math::Max(high, rocks::math::Max(closestKm, furthestKm));
    }

    const bool water = VolumetricCloudSceneFogWater(late.mode);
    const bool depthEdge =
        branch.nearSurface || (!water && high - low >= SceneFogComposeMinMaxRangeKm);
    branch.hidden = !depthEdge && allBehind;
    branch.edge = depthEdge || (!water && !allFront);
    return branch;
}

// 앞 결과 low와 뒤 결과 high 사이 fraction 거리의 (휘도,
// 투과율)이다(VolumetricCloudComposeBetween).
rocks::Vec4d SceneFogBetween(const rocks::Vec4d& low, const rocks::Vec4d& high,
                             double fraction) noexcept {
    const double lowT = rocks::math::Max(low.w, SceneFogComposeMinTransmittance);
    const double highT = rocks::math::Clamp(high.w, SceneFogComposeMinTransmittance, lowT);
    const double drop = lowT - highT;
    const double weight = drop > SceneFogComposeMinTransmittanceDelta
                              ? (lowT - lowT * pow(highT / lowT, fraction)) / drop
                              : fraction;
    return low + (high - low) * rocks::math::Clamp(weight, 0.0, 1.0);
}

// 구간 끝 깊이가 끄는 거리 이상이면 구름 앞 깊이의 두 배를 구름의 끝으로 본다
// (VolumetricCloudComposeEnd).
double SceneFogComposeEnd(double startKm, double endKm, double frontKm, double disableKm) noexcept {
    const double lowKm = startKm + SceneFogComposeBehindKm;
    return endKm < disableKm
               ? endKm
               : rocks::math::Clamp(2.0 * frontKm, lowKm, rocks::math::Max(endKm, lowKm));
}

// 재구성 텍셀의 구름을 픽셀 거리까지로 맞춘 (휘도, 투과율)이다(VolumetricCloudComposeAt).
rocks::Vec4d SceneFogComposeAt(const VolumetricCloudSceneReadback& late, rocks::usize texel,
                               double pixelKm) noexcept {
    const auto load = [texel](const rocks::Array<rocks::uint8>& bytes) noexcept {
        return rocks::Vec4d(SceneFogHalf(bytes, texel * 4), SceneFogHalf(bytes, texel * 4 + 1),
                            SceneFogHalf(bytes, texel * 4 + 2), SceneFogHalf(bytes, texel * 4 + 3));
    };
    const double disableKm =
        static_cast<double>(late.cloudSettings.minDistanceKmToDisableDisocclusion);
    const rocks::Vec4d depth = load(late.reconstructDepthMinMax);
    const rocks::Vec4d closest = load(late.reconstructSecondary);
    const rocks::Vec4d furthest = load(late.reconstructColor);
    if (pixelKm >= depth.w) {
        return furthest;
    }

    if (pixelKm <= depth.z) {
        const double endKm = SceneFogComposeEnd(0.0, depth.z, depth.x, disableKm);
        return SceneFogBetween(rocks::Vec4d(0.0, 0.0, 0.0, 1.0), closest,
                               rocks::math::Clamp(pixelKm / endKm, 0.0, 1.0));
    }

    const double endKm = SceneFogComposeEnd(depth.z, depth.w, depth.x, disableKm);
    return SceneFogBetween(closest, furthest,
                           rocks::math::Clamp((pixelKm - depth.z) / (endKm - depth.z), 0.0, 1.0));
}

// 깊이 가중 갈래의 가중이다(VolumetricCloudComposeWeighted): bilinear 가중 ÷ (1 + 300 × 상대 깊이
// 차)의 정규화이고, 넷 어디에도 픽셀의 깊이가 없으면 픽셀까지 닿은 광선을 고르게 쓴다.
void SceneFogDepthWeights(const VolumetricCloudSceneReadback& late,
                          const rocks::usize (&corners)[4], double pixelKm,
                          double (&weights)[4]) noexcept {
    double gaps[4] = {};
    bool allApart = true;
    for (rocks::uint32 corner = 0; corner < 4; ++corner) {
        const rocks::usize texel = corners[corner];
        const double closestKm = SceneFogHalf(late.reconstructDepthMinMax, texel * 4 + 2);
        const double furthestKm = SceneFogHalf(late.reconstructDepthMinMax, texel * 4 + 3);
        gaps[corner] = rocks::math::Min(rocks::math::Abs(pixelKm - closestKm),
                                        rocks::math::Abs(pixelKm - furthestKm));
        allApart = allApart && gaps[corner] > pixelKm * SceneFogComposeBilinearThreshold;
    }

    double total = 0.0;
    for (rocks::uint32 corner = 0; corner < 4; ++corner) {
        const double furthestKm =
            SceneFogHalf(late.reconstructDepthMinMax, corners[corner] * 4 + 3);
        const double gap = allApart ? rocks::math::Max(pixelKm - furthestKm, 0.0) : gaps[corner];
        weights[corner] /= gap / rocks::math::Max(pixelKm, SceneFogComposeBehindKm) *
                               SceneFogComposeNearDepthMultiplier +
                           1.0;
        total += weights[corner];
    }

    for (double& weight : weights) {
        weight /= total;
    }
}

// 늦은 적용 합성 대조(설명은 머리 주석 (4)): 홀수 픽셀은 합성 PS의 bilinear 갈래(이웃 넷 추적
// 깊이가 고르다)에서 재구성 텍셀 넷을 축마다 3/4·1/4로 섞은 색·앞 깊이에, 깊이 경계 갈래(넷의 추적
// 깊이 차가 최댓값의 0.1 넘게)에서는 최댓값과의 거리 가중(1 / (차 × 1000 + 1) 정규화)으로 섞은
// 색·앞 깊이에 그 픽셀 방향 안개를 덮는다. 넷이 모두 구름(투과율 < 0.99)인 픽셀만 본다(상자 텍셀은
// 구름이 없다 — 하늘 픽셀이라 픽셀 거리는 넷의 추적 깊이 최댓값이다). min/max 합성(44.5g절
// VC8c)은 갈래를 SceneFogBranchMinMax로 정하고, 깊이 가중 갈래(VC8c 9·19)는 넷의 색을 픽셀
// 거리까지로 맞춰(SceneFogComposeAt) SceneFogDepthWeights로 평균하며, 같은 가중에 덮개(1 −
// 투과율)를 곱해 평균한 앞 깊이(픽셀 거리까지)로 이 픽셀에서 안개를 덮는다.
SceneFogResult SceneFogComposeCompare(const char* label, const VolumetricCloudSceneReadback& late,
                                      const VolumetricCloudSceneReadback& background) noexcept {
    SceneFogResult result;
    const rocks::IntVec2 half = late.reconstructSize;
    const rocks::usize halfTexels = static_cast<rocks::usize>(half.x) * half.y;
    const rocks::usize pixels = static_cast<rocks::usize>(late.size.x) * late.size.y;
    if (halfTexels == 0 || late.reconstructColor.Size() != halfTexels * 8 ||
        late.reconstructDepth.Size() != halfTexels * 4 || late.color.Size() != pixels * 8 ||
        background.color.Size() != pixels * 8 || background.size != late.size ||
        (late.minMax && (late.reconstructDepthMinMax.Size() != halfTexels * 8 ||
                         late.reconstructSecondary.Size() != halfTexels * 8))) {
        result.mismatches = 1;
        printf("    scene CL fog %s compose: result sizes differ\n", label);
        return result;
    }

    const rocks::render::HeightFogConstants constants = SceneFogConstants(late);
    const double exposure = late.view.preExposure;
    const rocks::int32 step = SceneFogStepOf(late);
    for (rocks::int32 y = 1; y + 1 < late.size.y; y += step) {
        for (rocks::int32 x = 1; x + 1 < late.size.x; x += step) {
            const rocks::int32 baseX = x / 2;
            const rocks::int32 baseY = y / 2;
            const rocks::int32 nextX = rocks::math::Min(baseX + 1, half.x - 1);
            const rocks::int32 nextY = rocks::math::Min(baseY + 1, half.y - 1);
            const rocks::usize corners[4] = {static_cast<rocks::usize>(baseY) * half.x + baseX,
                                             static_cast<rocks::usize>(baseY) * half.x + nextX,
                                             static_cast<rocks::usize>(nextY) * half.x + baseX,
                                             static_cast<rocks::usize>(nextY) * half.x + nextX};
            const double far = 1.0 - SceneFogComposeNearWeight;
            double weights[4] = {SceneFogComposeNearWeight * SceneFogComposeNearWeight,
                                 far * SceneFogComposeNearWeight, SceneFogComposeNearWeight * far,
                                 far * far};
            bool cloudy = true;
            double nearest = 1.0e30;
            double farthest = 0.0;
            double traceKm[4] = {};
            for (rocks::uint32 corner = 0; corner < 4; ++corner) {
                const rocks::usize texel = corners[corner];
                traceKm[corner] = SceneFogHalf(late.reconstructDepth, texel * 2 + 1);
                nearest = rocks::math::Min(nearest, traceKm[corner]);
                farthest = rocks::math::Max(farthest, traceKm[corner]);
                cloudy = cloudy && SceneFogHalf(late.reconstructColor, texel * 4 + 3) <
                                       SceneFogCloudTransmittance;
            }

            // 하늘 픽셀의 거리는 넷의 추적 깊이 최댓값이다 — 차가 그 0.1을 넘으면 거리 가중 갈래다.
            // 경계 갈래는 상자 둘레 하늘 픽셀(상자 텍셀이 섞여도 가중이 작다)도 보고, bilinear
            // 갈래는 넷이 모두 구름인 픽셀만 본다.
            const double pixelKm = SceneFogPixelKm(late, x, y);
            const SceneFogMinMaxBranch branch =
                late.minMax ? SceneFogBranchMinMax(late, corners,
                                                   pixelKm >= 0.0 ? pixelKm : SceneFogComposeSkyKm)
                            : SceneFogMinMaxBranch{};
            const double spread = farthest - nearest;
            const bool edge =
                late.minMax ? branch.edge : spread > SceneFogComposeBilinearThreshold * farthest;
            const bool drawn = pixelKm >= 0.0 && !branch.hidden;
            if (edge ? !drawn : !cloudy || (VolumetricCloudSceneFogPlate(late.mode) && !drawn)) {
                continue;
            }

            const bool weighted = edge && late.minMax;
            if (weighted) {
                SceneFogDepthWeights(late, corners, pixelKm, weights);
            }

            if (edge && !late.minMax) {
                double total = 0.0;
                for (rocks::uint32 corner = 0; corner < 4; ++corner) {
                    weights[corner] =
                        1.0 /
                        ((farthest - traceKm[corner]) * SceneFogComposeWeightMultiplier + 1.0);
                    total += weights[corner];
                }

                for (double& weight : weights) {
                    weight /= total;
                }
            }

            double rgbt[4] = {};
            double frontKm = 0.0;
            double cover = 0.0;
            const double fogX = x + 0.5;
            const double fogY = y + 0.5;
            for (rocks::uint32 corner = 0; corner < 4; ++corner) {
                const rocks::usize texel = corners[corner];
                const rocks::Vec4d cloud =
                    weighted ? SceneFogComposeAt(late, texel, pixelKm)
                             : rocks::Vec4d(SceneFogHalf(late.reconstructColor, texel * 4),
                                            SceneFogHalf(late.reconstructColor, texel * 4 + 1),
                                            SceneFogHalf(late.reconstructColor, texel * 4 + 2),
                                            SceneFogHalf(late.reconstructColor, texel * 4 + 3));
                rgbt[0] += weights[corner] * cloud.x;
                rgbt[1] += weights[corner] * cloud.y;
                rgbt[2] += weights[corner] * cloud.z;
                rgbt[3] += weights[corner] * cloud.w;
                const double cornerKm = SceneFogHalf(late.reconstructDepth, texel * 2);
                const double cornerCover = weights[corner] * (1.0 - cloud.w);
                frontKm += weighted ? cornerCover * rocks::math::Min(cornerKm, pixelKm)
                                    : weights[corner] * cornerKm;
                cover += cornerCover;
            }

            if (weighted) {
                frontKm = cover > 0.0 ? frontKm / cover : pixelKm;
            }

            if (!(rgbt[3] < SceneFogCloudTransmittance)) {
                continue;
            }

            const rocks::usize pixel = static_cast<rocks::usize>(y) * late.size.x + x;
            const double transmittance = rgbt[3];
            const rocks::Vec3d direction = VolumetricCloudScenePixelRay(late, fogX, fogY);
            const double frontCm = frontKm * SceneFogKmToCm;
            const rocks::render::HeightFogSample fog =
                SceneFogSample(late, constants, direction, frontCm, fogX, fogY, true, false);
            const rocks::render::HeightFogSample swapped =
                SceneFogSample(late, constants, direction, frontCm, fogX, fogY, true, true);
            const rocks::render::LocalFogVolumeSample local =
                rocks::render::EvaluateLocalFogVolumes(
                    late.localFogVolumes.instances.View(), direction, frontCm,
                    late.localFogVolumes.globalStartDistance, late.localFogVolumeLighting, 0.0);
            result.localCovered += local.transmittance < SceneFogLocalCoverTransmittance ? 1u : 0u;
            const double fogColor[3] = {fog.color.x, fog.color.y, fog.color.z};
            const double swappedColor[3] = {swapped.color.x, swapped.color.y, swapped.color.z};
            bool pixelMatches = true;
            bool pixelEffective = false;
            bool pixelOrdered = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const double scene = SceneFogHalf(background.color, pixel * 4 + channel);
                const double fogged = rgbt[channel] * fog.transmittance +
                                      (1.0 - transmittance) * fogColor[channel] * exposure;
                const double expected = scene * transmittance + fogged;
                const double swappedExpected =
                    scene * transmittance + rgbt[channel] * swapped.transmittance +
                    (1.0 - transmittance) * swappedColor[channel] * exposure;
                const double withoutFog = scene * transmittance + rgbt[channel];
                const double actual = SceneFogHalf(late.color, pixel * 4 + channel);
                const double tolerance =
                    SceneFogComposeRelative * rocks::math::Abs(expected) + SceneFogComposeAbsolute;
                result.worst =
                    rocks::math::Max(result.worst, rocks::math::Abs(actual - expected) / tolerance);
                pixelMatches = pixelMatches && rocks::math::Abs(actual - expected) <= tolerance;
                pixelOrdered =
                    pixelOrdered || rocks::math::Abs(swappedExpected - expected) > tolerance;
                pixelEffective =
                    pixelEffective || rocks::math::Abs(expected - withoutFog) >
                                          SceneFogEffectRatio * rocks::math::Abs(withoutFog);
            }

            if (!pixelMatches && result.mismatches == 0) {
                printf(
                    "    scene CL fog %s compose pixel (%d, %d): front %.3f km, scene %.5f, cloud "
                    "(%.5f, T %.4f), fog (%.5f, %.4f), composed %.5f\n",
                    label, x, y, frontKm, SceneFogHalf(background.color, pixel * 4), rgbt[0],
                    transmittance, fogColor[0] * exposure, fog.transmittance,
                    SceneFogHalf(late.color, pixel * 4));
            }

            result.mismatches += pixelMatches ? 0u : 1u;
            ++result.compared;
            result.effective += pixelEffective ? 1u : 0u;
            result.ordered += pixelOrdered ? 1u : 0u;
            result.edges += edge ? 1u : 0u;
            result.nearEdges += weighted && branch.nearSurface ? 1u : 0u;
            const bool onPlate = pixelKm < SceneFogComposeSkyKm;
            result.plateEdges += weighted && onPlate ? 1u : 0u;
            result.skyEdges += weighted && !onPlate ? 1u : 0u;
        }
    }

    printf("    scene CL fog %s compose: %u pixels (%u changed > %.0f%%, %u split by the order, %u "
           "under the local volume, %u on the depth edge branch, %u of them near a surface, %u "
           "of the weighted pixels on the plate, %u on the sky), %u mismatches, worst %g x "
           "tolerance\n",
           label, result.compared, result.effective, SceneFogEffectRatio * 100.0, result.ordered,
           result.localCovered, result.edges, result.nearEdges, result.plateEdges, result.skyEdges,
           result.mismatches, result.worst);
    for (const rocks::render::LocalFogVolumeInstance& instance :
         late.localFogVolumes.instances.View()) {
        const rocks::Vec3d toCenter = instance.center.TryNormalize().Value();
        const rocks::render::LocalFogVolumeSample sample = rocks::render::EvaluateLocalFogVolumes(
            late.localFogVolumes.instances.View(), toCenter,
            rocks::render::LocalFogVolumeSkyDistance, late.localFogVolumes.globalStartDistance,
            late.localFogVolumeLighting, 0.0);
        printf("    scene CL fog %s local volume: center (%.0f, %.0f, %.0f) cm, radius %.0f cm, "
               "camera (%.0f, %.0f, %.0f) cm, transmittance through the center %.4f\n",
               label, instance.center.x, instance.center.y, instance.center.z, instance.radius,
               late.view.cameraLocation.x, late.view.cameraLocation.y, late.view.cameraLocation.z,
               sample.transmittance);
    }
    return result;
}

bool SceneFogPasses(const SceneFogResult& result) noexcept {
    return result.mismatches == 0 && result.compared >= SceneFogMinimumCompared &&
           result.effective >= SceneFogMinimumEffective;
}

// 합성 대조가 통과하고 깊이 경계 갈래도 대조했는가다.
bool SceneFogComposePasses(const SceneFogResult& result) noexcept {
    return SceneFogPasses(result) && result.edges >= SceneFogMinimumEdges;
}

// 늦은 run의 추적·재구성 결과가 안개 없는 시간 run과 byte 같은가다.
bool SceneFogLateUnfogged(const char* label, const VolumetricCloudSceneReadback& late,
                          const VolumetricCloudSceneReadback& temporal) noexcept {
    const bool same = SceneFogSameBytes(late.cloudColor, temporal.cloudColor) &&
                      SceneFogSameBytes(late.cloudDepth, temporal.cloudDepth) &&
                      SceneFogSameBytes(late.reconstructColor, temporal.reconstructColor) &&
                      SceneFogSameBytes(late.reconstructDepth, temporal.reconstructDepth);
    printf("    scene CL fog %s: trace and reconstruction same bytes as without fog %s\n", label,
           same ? "yes" : "no");
    return same;
}

// 반투명용 안개 든 재구성 대조(44.5f절 VC6h3 — 셰이더 VolumetricCloudReconstructFogPixel): 재구성
// 텍셀 (x, y)의 안개 픽셀은 재구성 UV × 장면 크기, 깊이는 앞 깊이다. 기대값은 rgb × fog.a + (1 − T)
// × fog.rgb × 노출, 투과율은 재구성과 같다(합성 대조와 같은 허용).
SceneFogResult SceneFogOnTranslucentCompare(const VolumetricCloudSceneReadback& run) noexcept {
    SceneFogResult result;
    const rocks::IntVec2 half = run.reconstructSize;
    const rocks::usize texels = static_cast<rocks::usize>(half.x) * half.y;
    if (texels == 0 || run.reconstructColor.Size() != texels * 8 ||
        run.reconstructDepth.Size() != texels * 4 ||
        run.cloudOnTranslucentColor.Size() != texels * 8) {
        result.mismatches = 1;
        printf("    scene CL fog on translucent: result sizes differ\n");
        return result;
    }

    const rocks::render::HeightFogConstants constants = SceneFogConstants(run);
    const double exposure = run.view.preExposure;
    const rocks::int32 step = SceneFogStepOf(run);
    for (rocks::int32 y = 0; y < half.y; y += step) {
        for (rocks::int32 x = 0; x < half.x; x += step) {
            const rocks::usize texel = static_cast<rocks::usize>(y) * half.x + x;
            const double transmittance = SceneFogHalf(run.reconstructColor, texel * 4 + 3);
            if (!(transmittance < SceneFogCloudTransmittance)) {
                continue;
            }

            const double frontKm = SceneFogHalf(run.reconstructDepth, texel * 2);
            const double pixelX = (x + 0.5) / half.x * run.size.x;
            const double pixelY = (y + 0.5) / half.y * run.size.y;
            const rocks::render::HeightFogSample fog =
                SceneFogSample(run, constants, VolumetricCloudScenePixelRay(run, pixelX, pixelY),
                               frontKm * SceneFogKmToCm, pixelX, pixelY, true, false);
            const double fogColor[3] = {fog.color.x, fog.color.y, fog.color.z};
            bool texelMatches =
                SceneFogHalf(run.cloudOnTranslucentColor, texel * 4 + 3) == transmittance;
            bool texelEffective = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const double cloud = SceneFogHalf(run.reconstructColor, texel * 4 + channel);
                const double expected = cloud * fog.transmittance +
                                        (1.0 - transmittance) * fogColor[channel] * exposure;
                const double actual =
                    SceneFogHalf(run.cloudOnTranslucentColor, texel * 4 + channel);
                const double tolerance = SceneFogComposeRelative * rocks::math::Abs(expected) +
                                         SceneFogHalfRounding * rocks::math::Abs(actual) +
                                         SceneFogComposeAbsolute;
                const double ratio = rocks::math::Abs(actual - expected) / tolerance;
                result.worst = rocks::math::Max(result.worst, ratio);
                texelMatches = texelMatches && ratio <= 1.0;
                const double change = rocks::math::Abs(expected - cloud);
                texelEffective =
                    texelEffective || change > SceneFogEffectRatio * rocks::math::Abs(cloud);
            }

            if (!texelMatches && result.mismatches == 0) {
                printf("    scene CL fog on translucent texel (%d, %d): front %.3f km, cloud "
                       "(%.5f, T %.4f), fog (%.5f, %.4f), fogged (%.5f, T %.4f)\n",
                       x, y, frontKm, SceneFogHalf(run.reconstructColor, texel * 4), transmittance,
                       fogColor[0] * exposure, fog.transmittance,
                       SceneFogHalf(run.cloudOnTranslucentColor, texel * 4),
                       SceneFogHalf(run.cloudOnTranslucentColor, texel * 4 + 3));
            }

            result.mismatches += texelMatches ? 0u : 1u;
            ++result.compared;
            result.effective += texelEffective ? 1u : 0u;
        }
    }

    printf("    scene CL fog on translucent: %u cloud texels (%u changed > %.0f%%), %u mismatches, "
           "worst %g x tolerance\n",
           result.compared, result.effective, SceneFogEffectRatio * 100.0, result.mismatches,
           result.worst);
    return result;
}

} // namespace

void CheckVolumetricCloudOnTranslucentFogScene(const VolumetricCloudSceneReadback& fogged,
                                               const VolumetricCloudSceneReadback& late,
                                               VolumetricCloudSceneCheck check) noexcept {
    check(fogged.present && late.present,
          "scene CL late fog on translucent runs read back their results");
    const bool same = SceneFogSameBytes(fogged.cloudColor, late.cloudColor) &&
                      SceneFogSameBytes(fogged.cloudDepth, late.cloudDepth) &&
                      SceneFogSameBytes(fogged.reconstructColor, late.reconstructColor) &&
                      SceneFogSameBytes(fogged.reconstructDepth, late.reconstructDepth) &&
                      SceneFogSameBytes(fogged.color, late.color);
    printf("    scene CL fog on translucent: trace, reconstruction and scene same bytes as the "
           "late fog run %s\n",
           same ? "yes" : "no");
    check(same, "scene CL fogged clouds for translucency leave the trace, reconstruction and "
                "composition unchanged");
    check(SceneFogPasses(SceneFogOnTranslucentCompare(fogged)),
          "scene CL fogged clouds for translucency match the CPU late fog over the reconstruction");
}

void CheckVolumetricCloudFogScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudFogSceneRunCount],
    const VolumetricCloudSceneReadback& tilted, const VolumetricCloudSceneReadback& temporal,
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& trace = runs[0];
    const VolumetricCloudSceneReadback& allPixel = runs[1];
    const VolumetricCloudSceneReadback& late = runs[2];
    const VolumetricCloudSceneReadback& inTrace = runs[3];
    const VolumetricCloudSceneReadback& background = runs[4];
    const VolumetricCloudSceneReadback& volumetricTrace = runs[5];
    const VolumetricCloudSceneReadback& localTrace = runs[6];
    bool present = tilted.present && temporal.present;
    for (const VolumetricCloudSceneReadback& run : runs) {
        present = present && run.present;
    }

    check(present, "scene CL fog runs read back their results");

    // (1) 기운 run(Mode 1): 추적 안 안개.
    const SceneFogResult traced =
        SceneFogCompare("trace", trace, trace.cloudColor, trace.cloudDepth, tilted.cloudColor,
                        tilted.cloudDepth, trace.traceSize);
    check(SceneFogPasses(traced),
          "scene CL height fog over traced clouds matches the CPU height fog at tAP");

    // (2) 모든 추적 픽셀 CVar.
    const bool allPixelSame = SceneFogSameBytes(allPixel.cloudColor, trace.cloudColor) &&
                              SceneFogSameBytes(allPixel.cloudDepth, trace.cloudDepth);
    printf("    scene CL fog on all pixels: same bytes as the fog trace run %s\n",
           allPixelSame ? "yes" : "no");
    check(allPixelSame, "scene CL fog on all traced pixels leaves cloudless texels unchanged");

    // (3) Mode 0 늦게 끔: 재구성 텍셀에 추적 안 안개.
    const SceneFogResult reconstructed = SceneFogCompare(
        "in trace (mode 0)", inTrace, inTrace.reconstructColor, inTrace.reconstructDepth,
        temporal.reconstructColor, temporal.reconstructDepth, inTrace.reconstructSize);
    check(SceneFogPasses(reconstructed),
          "scene CL fog applied while tracing (apply_fog_late 0) matches the CPU height fog in the "
          "reconstruction");

    // (4) Mode 0 늦게: 추적·재구성에 안개가 없고 합성이 덮는다.
    check(SceneFogLateUnfogged("late", late, temporal),
          "scene CL late fog leaves the cloud trace and reconstruction unfogged");
    check(SceneFogComposePasses(SceneFogComposeCompare("late", late, background)),
          "scene CL late fog composes the CPU height fog over the reconstructed clouds");

    // 끄는 거리 0(가까운 물체 없음 — 44.5g절 VC8c 9)이어도 깊이 경계는 깊이로 가중한다(VC8c 19).
    const VolumetricCloudSceneReadback& lateFar = runs[13];
    const SceneFogResult farComposed =
        SceneFogComposeCompare("late without near surfaces", lateFar, background);
    check(SceneFogComposePasses(farComposed) && farComposed.nearEdges == 0,
          "scene CL late fog weighs the neighbouring texels by depth at edges beyond the disable "
          "distance");

    // 가까운 구름 뒤의 먼 물과 구름 속 판의 끝이다(44.5g절 VC8c 16). min/max가 아닌
    // backend(OpenGL)는 다른 합성 PS라 대조하지 않는다.
    const VolumetricCloudSceneReadback& lateWater = runs[14];
    const VolumetricCloudSceneReadback& latePlate = runs[16];
    check(lateWater.minMax == lateWater.minMaxExpected &&
              latePlate.minMax == latePlate.minMaxExpected,
          "scene CL late fog depth runs reconstruct the minimum and maximum depths");
    if (lateWater.minMax) {
        const SceneFogResult waterComposed =
            SceneFogComposeCompare("late over far water", lateWater, runs[15]);
        check(SceneFogPasses(waterComposed) && waterComposed.edges == 0,
              "scene CL late fog over deferred water uses the cloud distance, not the water "
              "distance");
    }

    if (latePlate.minMax) {
        const SceneFogResult plateComposed =
            SceneFogComposeCompare("late at a plate edge", latePlate, runs[17]);
        check(SceneFogComposePasses(plateComposed) &&
                  plateComposed.plateEdges >= SceneFogMinimumEdges &&
                  plateComposed.skyEdges >= SceneFogMinimumEdges,
              "scene CL late fog at a plate edge fits the clouds to the distance of the plate and "
              "of the sky");
    }

    // (5) 추적 안 볼륨 안개와 지역 안개 볼륨이다(44.5g절 VC8d — CS 추적만 지역 안개를 덮고, PS
    // 갈래는 UE처럼 읽지 않는다).
    check(volumetricTrace.volumetricFog.enabled && localTrace.volumetricFog.enabled &&
              !localTrace.localFogVolumes.instances.IsEmpty(),
          "scene CL volumetric fog runs draw volumetric fog and their local fog volume");
    const SceneFogResult volumetricTraced = SceneFogCompare(
        "volumetric trace", volumetricTrace, volumetricTrace.cloudColor, volumetricTrace.cloudDepth,
        tilted.cloudColor, tilted.cloudDepth, volumetricTrace.traceSize);
    check(SceneFogPasses(volumetricTraced),
          "scene CL volumetric fog over traced clouds matches the CPU fog column at tAP");
    const bool localTraceSame =
        SceneFogSameBytes(localTrace.cloudColor, volumetricTrace.cloudColor) &&
        SceneFogSameBytes(localTrace.cloudDepth, volumetricTrace.cloudDepth);
    printf("    scene CL fog local volume trace (compute %s): same bytes as without the volume "
           "%s\n",
           localTrace.traceComputeExpected ? "yes" : "no", localTraceSame ? "yes" : "no");
    if (localTrace.traceComputeExpected) {
        const SceneFogResult localTraced = SceneFogCompare(
            "local volume trace", localTrace, localTrace.cloudColor, localTrace.cloudDepth,
            tilted.cloudColor, tilted.cloudDepth, localTrace.traceSize, true);
        printf("    scene CL fog local volume trace: %u texels covered by the local volume\n",
               localTraced.localCovered);
        check(SceneFogPasses(localTraced) && localTraced.localCovered > 0 && !localTraceSame,
              "scene CL compute cloud tracing covers the CPU local fog volumes at tAP");
    } else {
        check(localTraceSame,
              "scene CL pixel shader cloud tracing does not read local fog volumes");
    }

    // (6) 늦은 볼륨 안개·지역 안개 볼륨(주입·비주입)이다.
    struct LateRun {
        const char* label;
        const VolumetricCloudSceneReadback& run;
        const VolumetricCloudSceneReadback& background;
        bool local;
        bool into;
    };
    const LateRun lateRuns[] = {{"volumetric late", runs[7], runs[10], false, false},
                                {"local into late", runs[8], runs[11], true, true},
                                {"local not into late", runs[9], runs[12], true, false}};
    for (const LateRun& entry : lateRuns) {
        check(entry.run.volumetricFog.enabled && entry.background.volumetricFog.enabled &&
                  entry.run.localFogVolumes.instances.IsEmpty() != entry.local &&
                  entry.run.localFogVolumes.intoVolumetricFog == entry.into,
              "scene CL late volumetric fog run has the expected fog volumes");
        check(SceneFogLateUnfogged(entry.label, entry.run, temporal),
              "scene CL late volumetric fog leaves the cloud trace and reconstruction unfogged");
        const SceneFogResult result =
            SceneFogComposeCompare(entry.label, entry.run, entry.background);
        check(SceneFogComposePasses(result),
              "scene CL late volumetric fog composes the CPU fog over the reconstructed clouds");
        check(!entry.local || result.localCovered >= SceneFogMinimumOrdered,
              "scene CL late local fog volume covers the compared cloud pixels");
        check(!entry.local || result.ordered >= SceneFogMinimumOrdered,
              "scene CL late local fog run tells the fog composition order apart");
    }
}

} // namespace sandbox
