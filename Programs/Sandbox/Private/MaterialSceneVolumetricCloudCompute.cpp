#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 추적 CS(Docs/Design/Renderer 44.5g절 VC8a) 대조다. 추적 PS와 CS는 같은 본문
// (VolumetricCloudTraceEvaluate)을 단계만 달리 컴파일한다. 그래서 PS 강제 run과 구름 run(형식이
// 지원하면 CS)의 추적 텍스처와 장면 색이 같아야 한다. 갈래는 렌더러 Info 로그("uses the compute
// shader")로 남는다.
namespace sandbox {

namespace {

// 대조 허용(상대 1%, 절대 1e-3 × 노출 — 투과율은 절대 1e-3), 어긋남 비율 상한이다.
constexpr double ComputeRelative = 0.01;
constexpr double ComputeAbsolute = 1.0e-3;
constexpr double ComputeMaxMismatchRatio = 0.01;

double ComputeHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

bool ComputeNear(double actual, double expected, double absolute) noexcept {
    return rocks::math::Abs(actual - expected) <=
           absolute + ComputeRelative * rocks::math::Abs(expected);
}

// RGBA16Float 텍셀 count개를 대조해 어긋난 텍셀 수를 센다(rgb는 노출 배율 절대 허용, a는 1e-3 —
// channels가 3이면 알파는 보지 않는다).
rocks::uint32 ComputeMismatches(const rocks::Array<rocks::uint8>& actual,
                                const rocks::Array<rocks::uint8>& expected, rocks::usize count,
                                double exposure, const char* what,
                                rocks::usize channels = 4) noexcept {
    rocks::uint32 mismatches = 0;
    for (rocks::usize texel = 0; texel < count; ++texel) {
        bool near = true;
        for (rocks::usize channel = 0; channel < channels; ++channel) {
            const double absolute =
                channel == 3 ? ComputeAbsolute : ComputeAbsolute * exposure;
            near = near && ComputeNear(ComputeHalf(actual, texel * 4 + channel),
                                       ComputeHalf(expected, texel * 4 + channel), absolute);
        }

        if (!near) {
            if (mismatches == 0) {
                printf("    scene CL compute %s texel %u: (%.5f, %.5f, %.5f, %.5f) compute run "
                       "(%.5f, %.5f, %.5f, %.5f)\n",
                       what, static_cast<rocks::uint32>(texel), ComputeHalf(actual, texel * 4),
                       ComputeHalf(actual, texel * 4 + 1), ComputeHalf(actual, texel * 4 + 2),
                       ComputeHalf(actual, texel * 4 + 3), ComputeHalf(expected, texel * 4),
                       ComputeHalf(expected, texel * 4 + 1), ComputeHalf(expected, texel * 4 + 2),
                       ComputeHalf(expected, texel * 4 + 3));
            }

            ++mismatches;
        }
    }

    return mismatches;
}

} // namespace

void CheckVolumetricCloudComputeScene(
    const VolumetricCloudSceneReadback& pixelRun,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& cloud = cloudRuns[1];
    const rocks::usize pixels = static_cast<rocks::usize>(cloud.size.x) * cloud.size.y;
    const rocks::usize traceTexels =
        static_cast<rocks::usize>(cloud.traceSize.x) * cloud.traceSize.y;
    const bool read = pixels != 0 && traceTexels != 0 && cloud.view.preExposure > 0.0f &&
                      cloud.present && pixelRun.present && pixelRun.size == cloud.size &&
                      pixelRun.traceSize == cloud.traceSize &&
                      cloud.color.Size() == pixels * 8 && pixelRun.color.Size() == pixels * 8 &&
                      cloud.cloudColor.Size() == traceTexels * 8 &&
                      pixelRun.cloudColor.Size() == traceTexels * 8;
    check(read, "scene CL compute runs read back their scene colors and cloud traces");
    if (!read) {
        return;
    }

    check(pixelRun.cloudSettings.disableCompute && !cloud.cloudSettings.disableCompute,
          "scene CL pixel shader run disables compute tracing and the cloud run does not");
    const double exposure = static_cast<double>(cloud.view.preExposure);
    const rocks::uint32 traceMismatches =
        ComputeMismatches(pixelRun.cloudColor, cloud.cloudColor, traceTexels, exposure, "trace");
    const rocks::uint32 sceneMismatches =
        ComputeMismatches(pixelRun.color, cloud.color, pixels, exposure, "scene");
    printf("    scene CL compute: %u of %u trace texels and %u of %u scene pixels differ from the "
           "pixel shader run\n",
           traceMismatches, static_cast<rocks::uint32>(traceTexels), sceneMismatches,
           static_cast<rocks::uint32>(pixels));
    check(traceMismatches <= static_cast<double>(traceTexels) * ComputeMaxMismatchRatio,
          "scene CL compute tracing matches the pixel shader tracing");
    check(sceneMismatches <= static_cast<double>(pixels) * ComputeMaxMismatchRatio,
          "scene CL compute tracing composes like the pixel shader tracing");
}

void CheckVolumetricCloudEmptySpaceScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudEmptySpaceSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& empty = cloudRuns[0];
    const VolumetricCloudSceneReadback& cloud = cloudRuns[1];
    const VolumetricCloudSceneReadback& full = runs[0];
    const VolumetricCloudSceneReadback& none = runs[1];
    const rocks::usize pixels = static_cast<rocks::usize>(cloud.size.x) * cloud.size.y;
    const rocks::usize traceTexels =
        static_cast<rocks::usize>(cloud.traceSize.x) * cloud.traceSize.y;
    bool read = pixels != 0 && traceTexels != 0 && cloud.view.preExposure > 0.0f &&
                cloud.present && empty.present && empty.size == cloud.size &&
                empty.color.Size() == pixels * 8 && cloud.color.Size() == pixels * 8 &&
                cloud.cloudColor.Size() == traceTexels * 8;
    for (const VolumetricCloudSceneReadback& run : runs) {
        read = read && run.present && run.size == cloud.size && run.traceSize == cloud.traceSize &&
               run.color.Size() == pixels * 8 && run.cloudColor.Size() == traceTexels * 8;
    }

    check(read, "scene CL empty space runs read back their scene colors and cloud traces");
    if (!read) {
        return;
    }

    check(full.cloudSettings.emptySpaceSkipping && none.cloudSettings.emptySpaceSkipping &&
              !cloud.cloudSettings.emptySpaceSkipping,
          "scene CL empty space runs enable empty space skipping and the cloud run does not");
    const double exposure = static_cast<double>(cloud.view.preExposure);
    const double maxTrace = static_cast<double>(traceTexels) * ComputeMaxMismatchRatio;
    const double maxScene = static_cast<double>(pixels) * ComputeMaxMismatchRatio;
    // Full: 모든 slice에 매질이 있어 앞 깊이가 0이다(아무것도 건너뛰지 않는다).
    const rocks::uint32 fullMismatches = ComputeMismatches(
        full.cloudColor, cloud.cloudColor, traceTexels, exposure, "empty space full trace");
    printf("    scene CL empty space full: %u of %u trace texels differ from the cloud run\n",
           fullMismatches, static_cast<rocks::uint32>(traceTexels));
    check(fullMismatches <= maxTrace,
          "scene CL empty space skipping with matter in every slice traces like the cloud run");
    if (!none.traceComputeExpected) {
        // PS 추적(OpenGL)은 앞 깊이를 읽지 않는다(UE CS 전용).
        const rocks::uint32 mismatches = ComputeMismatches(
            none.cloudColor, cloud.cloudColor, traceTexels, exposure, "empty space none trace");
        printf("    scene CL empty space none (pixel shader): %u of %u trace texels differ from "
               "the cloud run\n",
               mismatches, static_cast<rocks::uint32>(traceTexels));
        check(mismatches <= maxTrace,
              "scene CL pixel shader tracing ignores empty space skipping");
        return;
    }

    // None(CS): 앞 깊이가 부피 깊이(40 km)라 층 구간(1–2 km 높이를 위로 본다)을 다 건너뛴다.
    rocks::uint32 traced = 0;
    for (rocks::usize texel = 0; texel < traceTexels; ++texel) {
        const double luminance = rocks::math::Max(
            rocks::math::Max(ComputeHalf(none.cloudColor, texel * 4),
                             ComputeHalf(none.cloudColor, texel * 4 + 1)),
            ComputeHalf(none.cloudColor, texel * 4 + 2));
        const double transmittance = ComputeHalf(none.cloudColor, texel * 4 + 3);
        if (luminance > ComputeAbsolute * exposure ||
            rocks::math::Abs(transmittance - 1.0) > ComputeAbsolute) {
            if (traced == 0) {
                printf("    scene CL empty space none texel %u: luminance %.5f transmittance "
                       "%.5f\n",
                       static_cast<rocks::uint32>(texel), luminance, transmittance);
            }

            ++traced;
        }
    }

    const rocks::uint32 sceneMismatches =
        ComputeMismatches(none.color, empty.color, pixels, exposure, "empty space none scene", 3);
    printf("    scene CL empty space none (compute): %u of %u trace texels hold cloud, %u of %u "
           "scene pixels differ from the run without clouds\n",
           traced, static_cast<rocks::uint32>(traceTexels), sceneMismatches,
           static_cast<rocks::uint32>(pixels));
    check(traced == 0, "scene CL empty space skipping without matter skips the whole layer");
    check(sceneMismatches <= maxScene,
          "scene CL empty space skipping without matter composes like the run without clouds");
}

void CheckVolumetricCloudLocalLightScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudLocalLightSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& cloud = cloudRuns[1];
    const VolumetricCloudSceneReadback& on = runs[0];
    const VolumetricCloudSceneReadback& off = runs[1];
    const rocks::usize traceTexels =
        static_cast<rocks::usize>(cloud.traceSize.x) * cloud.traceSize.y;
    bool read = traceTexels != 0 && cloud.view.preExposure > 0.0f && cloud.present &&
                cloud.cloudColor.Size() == traceTexels * 8;
    for (const VolumetricCloudSceneReadback& run : runs) {
        read = read && run.present && run.traceSize == cloud.traceSize &&
               run.cloudColor.Size() == traceTexels * 8;
    }

    check(read, "scene CL local light runs read back their cloud traces");
    if (!read) {
        return;
    }

    check(on.cloudSettings.localLightsSampling && !off.cloudSettings.localLightsSampling &&
              !cloud.cloudSettings.localLightsSampling,
          "scene CL local light run alone enables local lights sampling");
    const double exposure = static_cast<double>(cloud.view.preExposure);
    const double maxTrace = static_cast<double>(traceTexels) * ComputeMaxMismatchRatio;
    const rocks::uint32 offMismatches = ComputeMismatches(
        off.cloudColor, cloud.cloudColor, traceTexels, exposure, "local light off trace");
    printf("    scene CL local light off: %u of %u trace texels differ from the cloud run\n",
           offMismatches, static_cast<rocks::uint32>(traceTexels));
    check(offMismatches <= maxTrace,
          "scene CL clouds ignore local lights when local lights sampling is off");
    if (!on.traceComputeExpected) {
        // PS 추적(OpenGL)은 local 광원 퍼뮤테이션이 없다(UE CS 전용).
        const rocks::uint32 mismatches = ComputeMismatches(
            on.cloudColor, cloud.cloudColor, traceTexels, exposure, "local light trace");
        printf("    scene CL local light (pixel shader): %u of %u trace texels differ from the "
               "cloud run\n",
               mismatches, static_cast<rocks::uint32>(traceTexels));
        check(mismatches <= maxTrace, "scene CL pixel shader tracing ignores local lights");
        return;
    }

    rocks::uint32 transmittanceMismatches = 0;
    rocks::uint32 darker = 0;
    rocks::uint32 brighter = 0;
    const double tolerance = ComputeAbsolute * exposure;
    for (rocks::usize texel = 0; texel < traceTexels; ++texel) {
        const double green = ComputeHalf(on.cloudColor, texel * 4 + 1);
        const double cloudGreen = ComputeHalf(cloud.cloudColor, texel * 4 + 1);
        const double transmittance = ComputeHalf(on.cloudColor, texel * 4 + 3);
        const double cloudTransmittance = ComputeHalf(cloud.cloudColor, texel * 4 + 3);
        if (!ComputeNear(transmittance, cloudTransmittance, ComputeAbsolute)) {
            ++transmittanceMismatches;
        }

        if (green < cloudGreen - tolerance) {
            ++darker;
        } else if (green > cloudGreen + tolerance) {
            ++brighter;
        }
    }

    printf("    scene CL local light (compute): %u of %u trace texels brighter in green, %u "
           "darker, %u with another transmittance\n",
           brighter, static_cast<rocks::uint32>(traceTexels), darker, transmittanceMismatches);
    check(transmittanceMismatches <= maxTrace,
          "scene CL local lights leave the cloud transmittance unchanged");
    check(darker <= maxTrace, "scene CL local lights never darken the clouds");
    check(brighter >= static_cast<double>(traceTexels) * 0.1,
          "scene CL local light below the layer lights the cloud bottom");
}

void CheckVolumetricCloudOrthoComputeScene(const VolumetricCloudSceneReadback& pixelRun,
                                           const VolumetricCloudSceneReadback& ortho,
                                           VolumetricCloudSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(ortho.size.x) * ortho.size.y;
    const bool read = pixels != 0 && ortho.view.preExposure > 0.0f && ortho.present &&
                      pixelRun.present && pixelRun.size == ortho.size &&
                      ortho.color.Size() == pixels * 8 && pixelRun.color.Size() == pixels * 8;
    check(read, "scene CL ortho compute runs read back their scene colors");
    if (!read) {
        return;
    }

    check(pixelRun.cloudSettings.disableCompute && !ortho.cloudSettings.disableCompute,
          "scene CL ortho pixel shader run disables compute tracing and the ortho run does not");
    const rocks::uint32 mismatches =
        ComputeMismatches(pixelRun.color, ortho.color, pixels,
                          static_cast<double>(ortho.view.preExposure), "ortho", 3);
    printf("    scene CL ortho compute: %u of %u scene pixels differ from the pixel shader run\n",
           mismatches, static_cast<rocks::uint32>(pixels));
    check(mismatches <= static_cast<double>(pixels) * ComputeMaxMismatchRatio,
          "scene CL ortho compute tracing blends into the scene color like the pixel shader");
}

} // namespace sandbox
