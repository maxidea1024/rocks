#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <stdio.h>
#include <string.h>

// 장면 CL 볼륨 렌더 타깃 Mode 3·2(Docs/Design/Renderer 44.5g절 VC8e1) 대조다. Mode 3은 추적이 view
// 크기이고 합성이 한 표본(UE UpsamplingMode 2)이라 하늘 픽셀은 제 추적 텍셀, 상자 픽셀은 구름 없음
// run과 같다. Mode 2는 재구성이 view 크기·추적이 그 1/4이고, 마지막 프레임에 막 추적한 자리(4 × 4
// 순서의 오프셋)는 추적 텍셀을 그대로 Load한다. Mode 3 holdout(44.5g절 VC8e2)은 CS 추적이면 덮개를
// 장면 알파에 더한다.
namespace sandbox {

namespace {

// 합성 대조 허용(상대 5%·절대 2e-3 — 장면 CL 합성 대조와 같다)과 같음 허용(상자 픽셀)이다.
constexpr double TargetComposeRelative = 0.05;
constexpr double TargetAbsolute = 2.0e-3;
constexpr double TargetSame = 1.0e-3;
// 장면 CL 가림 상자 중심 픽셀과, 하늘 픽셀로 보는 상자 중심에서의 거리(장면 CL 대조와 같다)다.
constexpr rocks::int32 TargetBoxPixel = 128;
constexpr rocks::int32 TargetSkyDistance = 24;
// Mode 2 run 마지막 프레임 번호(첫 프레임 1 — 직전 없음, 17 프레임이면 한 바퀴 돌아 다시 1)와 그
// 오프셋(UE 4 × 4 순서[1] = 8 → (8 mod 4, 8 ÷ 4))이다.
constexpr rocks::uint32 TargetFullFrameId = 1;
constexpr rocks::int32 TargetFullOffsetX = 0;
constexpr rocks::int32 TargetFullOffsetY = 2;
constexpr rocks::int32 TargetFullTraceDownsample = 4;
// Mode 3 holdout run(44.5g절 VC8e2)의 덮개 픽셀 투과율 상한(장면 CL holdout 대조와 같다), 알파
// 허용(CS는 덮개 R16Float 더하기라 2e-3, PS는 1e-3), 하늘 RGB 상한(× 노출), 상자 알파 어긋남 비율
// 상한, 최소 덮개 픽셀 수다.
constexpr double TargetHoldoutCovered = 0.98;
constexpr double TargetHoldoutComputeAlpha = 2.0e-3;
constexpr double TargetHoldoutPixelAlpha = 1.0e-3;
constexpr double TargetHoldoutSkyLimit = 1.0e-4;
constexpr double TargetHoldoutBoxRatio = 0.02;
constexpr rocks::uint32 TargetHoldoutMinimumPixels = 100;

double TargetHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec4d TargetRgba(const rocks::Array<rocks::uint8>& bytes, rocks::int32 width,
                        rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
    return rocks::Vec4d(TargetHalf(bytes, pixel * 4), TargetHalf(bytes, pixel * 4 + 1),
                        TargetHalf(bytes, pixel * 4 + 2), TargetHalf(bytes, pixel * 4 + 3));
}

rocks::Vec2d TargetRg(const rocks::Array<rocks::uint8>& bytes, rocks::int32 width, rocks::int32 x,
                      rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
    return rocks::Vec2d(TargetHalf(bytes, pixel * 2), TargetHalf(bytes, pixel * 2 + 1));
}

bool TargetNear(double actual, double expected, double relative, double absolute) noexcept {
    return rocks::math::Abs(actual - expected) <= absolute + relative * rocks::math::Abs(expected);
}

bool TargetSky(rocks::int32 x, rocks::int32 y) noexcept {
    return rocks::math::Abs(x - TargetBoxPixel) >= TargetSkyDistance ||
           rocks::math::Abs(y - TargetBoxPixel) >= TargetSkyDistance;
}

bool TargetBox(const VolumetricCloudSceneReadback& run, rocks::int32 x, rocks::int32 y) noexcept {
    return VolumetricCloudSceneRayHitsBox(VolumetricCloudScenePixelRay(run, x + 0.5, y + 0.5));
}

// Mode 3 run(CloudFullTrace)이다.
void CheckFullTrace(const VolumetricCloudSceneReadback& run,
                    const VolumetricCloudSceneReadback& noCloud,
                    VolumetricCloudSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const bool read = pixels != 0 && run.present && noCloud.present && run.size == noCloud.size &&
                      run.traceSize == run.size && run.reconstructSize == run.size &&
                      run.color.Size() == pixels * 8 && noCloud.color.Size() == pixels * 8 &&
                      run.cloudColor.Size() == pixels * 8 && run.cloudDepth.Size() == pixels * 4;
    check(read, "scene CL mode 3 run traces at the view size and reads back");
    if (!read) {
        return;
    }

    const VolumetricCloudSceneGridResult grid = CompareVolumetricCloudSceneGrid(
        run, rocks::render::VolumetricCloudLightTransmittance::RayMarch, nullptr, nullptr,
        "scene CL mode 3");
    check(VolumetricCloudSceneGridPasses(grid),
          "scene CL mode 3 traced texels match the CPU reference at full resolution");

    bool skyMatches = true;
    bool boxSame = true;
    rocks::uint32 skyPixels = 0;
    rocks::uint32 boxPixels = 0;
    for (rocks::int32 y = 1; y + 1 < run.size.y; y += 2) {
        for (rocks::int32 x = 1; x + 1 < run.size.x; x += 2) {
            const rocks::Vec4d scene = TargetRgba(run.color, run.size.x, x, y);
            if (TargetBox(run, x, y)) {
                const rocks::Vec4d clear = TargetRgba(noCloud.color, noCloud.size.x, x, y);
                const bool same = TargetNear(scene.x, clear.x, 0.0, TargetSame) &&
                                  TargetNear(scene.y, clear.y, 0.0, TargetSame) &&
                                  TargetNear(scene.z, clear.z, 0.0, TargetSame);
                if (!same && boxSame) {
                    printf("    scene CL mode 3 box pixel (%d, %d): (%.5f, %.5f, %.5f) cloudless "
                           "(%.5f, %.5f, %.5f)\n",
                           x, y, scene.x, scene.y, scene.z, clear.x, clear.y, clear.z);
                }

                boxSame = boxSame && same;
                ++boxPixels;
                continue;
            }

            if (!TargetSky(x, y)) {
                continue;
            }

            const rocks::Vec4d traced = TargetRgba(run.cloudColor, run.size.x, x, y);
            const bool matches =
                TargetNear(scene.x, traced.x, TargetComposeRelative, TargetAbsolute);
            if (!matches && skyMatches) {
                printf("    scene CL mode 3 sky pixel (%d, %d): %.5f traced %.5f\n", x, y,
                       scene.x, traced.x);
            }

            skyMatches = skyMatches && matches;
            ++skyPixels;
        }
    }

    check(skyPixels > 0 && skyMatches,
          "scene CL mode 3 composes each sky pixel from its own traced texel");
    check(boxPixels > 0 && boxSame, "scene CL mode 3 keeps box pixels like the cloudless run");
    printf("    scene CL mode 3: grid %u texels (boundary %u), sky pixels %u, box pixels %u\n",
           grid.compared, grid.boundary, skyPixels, boxPixels);
}

// Mode 2 run(CloudTemporalFull)이다.
void CheckFullReconstruct(const VolumetricCloudSceneReadback& run,
                          VolumetricCloudSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const rocks::IntVec2 traceSize(
        (run.size.x + TargetFullTraceDownsample - 1) / TargetFullTraceDownsample,
        (run.size.y + TargetFullTraceDownsample - 1) / TargetFullTraceDownsample);
    const rocks::usize traceTexels = static_cast<rocks::usize>(traceSize.x) * traceSize.y;
    const bool read = pixels != 0 && run.present && run.reconstructSize == run.size &&
                      run.traceSize == traceSize && !run.minMax &&
                      run.color.Size() == pixels * 8 && run.reconstructColor.Size() == pixels * 8 &&
                      run.reconstructDepth.Size() == pixels * 4 &&
                      run.cloudColor.Size() == traceTexels * 8 &&
                      run.cloudDepth.Size() == traceTexels * 4;
    check(read, "scene CL mode 2 run reconstructs at the view size from a quarter size trace");
    if (!read) {
        return;
    }

    check(run.reconstructFrameId == TargetFullFrameId,
          "scene CL mode 2 run walks the 4 x 4 cycle once and ends on frame id 1");
    bool newMatches = true;
    rocks::uint32 newPixels = 0;
    for (rocks::int32 y = TargetFullOffsetY; y < run.size.y; y += TargetFullTraceDownsample) {
        for (rocks::int32 x = TargetFullOffsetX; x < run.size.x; x += TargetFullTraceDownsample) {
            const rocks::int32 traceX = x / TargetFullTraceDownsample;
            const rocks::int32 traceY = y / TargetFullTraceDownsample;
            const rocks::Vec4d actual = TargetRgba(run.reconstructColor, run.size.x, x, y);
            const rocks::Vec4d traced = TargetRgba(run.cloudColor, traceSize.x, traceX, traceY);
            const rocks::Vec2d actualDepth = TargetRg(run.reconstructDepth, run.size.x, x, y);
            const rocks::Vec2d tracedDepth = TargetRg(run.cloudDepth, traceSize.x, traceX, traceY);
            const bool matches = actual == traced && actualDepth == tracedDepth;
            if (!matches && newMatches) {
                printf("    scene CL mode 2 new sample (%d, %d): (%.5f, %.5f) front %.4f km traced "
                       "(%.5f, %.5f) front %.4f km\n",
                       x, y, actual.x, actual.w, actualDepth.x, traced.x, traced.w,
                       tracedDepth.x);
            }

            newMatches = newMatches && matches;
            ++newPixels;
        }
    }

    check(newPixels > 0 && newMatches,
          "scene CL mode 2 new sample pixels of the last frame load their traced texel");

    bool skyMatches = true;
    rocks::uint32 skyPixels = 0;
    for (rocks::int32 y = 1; y + 1 < run.size.y; y += 2) {
        for (rocks::int32 x = 1; x + 1 < run.size.x; x += 2) {
            if (!TargetSky(x, y) || TargetBox(run, x, y)) {
                continue;
            }

            const rocks::Vec4d scene = TargetRgba(run.color, run.size.x, x, y);
            const rocks::Vec4d reconstructed = TargetRgba(run.reconstructColor, run.size.x, x, y);
            const bool matches =
                TargetNear(scene.x, reconstructed.x, TargetComposeRelative, TargetAbsolute);
            if (!matches && skyMatches) {
                printf("    scene CL mode 2 sky pixel (%d, %d): %.5f reconstructed %.5f\n", x, y,
                       scene.x, reconstructed.x);
            }

            skyMatches = skyMatches && matches;
            ++skyPixels;
        }
    }

    check(skyPixels > 0 && skyMatches,
          "scene CL mode 2 composes each sky pixel from its own reconstructed texel");
    printf("    scene CL mode 2: new sample pixels %u, sky pixels %u\n", newPixels, skyPixels);
}

// Mode 3 holdout run(CloudFullTraceHoldout)이다. 덮개 픽셀(추적 T가 0 < T < 0.98)의 알파는 CS 추적이면
// 배경 1 × T + 덮개(1 − T) = 1, PS 추적이면 덮개 없이 T다(44.5g절 VC8e2 7항).
void CheckFullTraceHoldout(const VolumetricCloudSceneReadback& run,
                           VolumetricCloudSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const bool read = pixels != 0 && run.present && run.view.preExposure > 0.0f &&
                      run.traceSize == run.size && run.color.Size() == pixels * 8 &&
                      run.cloudColor.Size() == pixels * 8;
    check(read, "scene CL mode 3 holdout run traces at the view size and reads back");
    if (!read) {
        return;
    }

    const double exposure = static_cast<double>(run.view.preExposure);
    const double tolerance =
        run.traceComputeExpected ? TargetHoldoutComputeAlpha : TargetHoldoutPixelAlpha;
    rocks::uint32 covered = 0;
    rocks::uint32 alphaMismatches = 0;
    rocks::uint32 skyLit = 0;
    rocks::uint32 boxPixels = 0;
    rocks::uint32 boxMismatches = 0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::Vec4d scene = TargetRgba(run.color, run.size.x, x, y);
            if (TargetBox(run, x, y)) {
                ++boxPixels;
                boxMismatches += scene.w > TargetSame ? 1u : 0u;
                continue;
            }

            if (!TargetSky(x, y)) {
                continue;
            }

            const double maxRgb =
                rocks::math::Max(scene.x, rocks::math::Max(scene.y, scene.z));
            if (maxRgb > TargetHoldoutSkyLimit * exposure) {
                if (skyLit == 0) {
                    printf("    scene CL mode 3 holdout sky pixel (%d, %d): (%.5f, %.5f, %.5f)\n",
                           x, y, scene.x, scene.y, scene.z);
                }

                ++skyLit;
            }

            const double transmittance = TargetRgba(run.cloudColor, run.size.x, x, y).w;
            if (!(transmittance > 0.0 && transmittance < TargetHoldoutCovered)) {
                continue;
            }

            ++covered;
            const double expected = run.traceComputeExpected ? 1.0 : transmittance;
            if (rocks::math::Abs(scene.w - expected) > tolerance) {
                if (alphaMismatches == 0) {
                    printf("    scene CL mode 3 holdout pixel (%d, %d): alpha %.5f expected %.5f "
                           "(T %.5f)\n",
                           x, y, scene.w, expected, transmittance);
                }

                ++alphaMismatches;
            }
        }
    }

    printf("    scene CL mode 3 holdout (%s): covered %u, alpha %u, sky lit %u, box %u of %u\n",
           run.traceComputeExpected ? "compute" : "pixel shader", covered, alphaMismatches,
           skyLit, boxMismatches, boxPixels);
    check(covered >= TargetHoldoutMinimumPixels && alphaMismatches == 0,
          run.traceComputeExpected
              ? "scene CL mode 3 holdout adds the cloud coverage to the scene alpha (alpha 1)"
              : "scene CL mode 3 holdout on the pixel shader path keeps the alpha at T");
    check(skyLit == 0, "scene CL mode 3 holdout run leaves the sky color black");
    check(boxPixels > 0 &&
              boxMismatches <= static_cast<double>(boxPixels) * TargetHoldoutBoxRatio,
          "scene CL mode 3 holdout run keeps the opaque box alpha at 0");
}

} // namespace

void CheckVolumetricCloudRenderTargetScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudRenderTargetSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    CheckFullTrace(runs[0], cloudRuns[0], check);
    CheckFullReconstruct(runs[1], check);
    CheckFullTraceHoldout(runs[2], check);
}

} // namespace sandbox
