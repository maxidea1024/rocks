#include "MaterialSceneCoverage.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/MsaaResolve.h>
#include <stdio.h>

#include "MaterialSceneMsaa.h"

namespace sandbox {

namespace {

// export 자리다(CoverageSceneExportCount 순).
constexpr rocks::uint32 CoverageColorExport = 0;
constexpr rocks::uint32 CoverageDepthExport = 1;
constexpr rocks::uint32 CoverageDeferredDepthExport = 2;
constexpr rocks::uint32 CoverageUnpackExport = CoverageDeferredDepthExport + 1;
// unpack 둘(색·깊이 — Forward+ export와 같은 순서)과 그 가운데 깊이 자리다.
constexpr rocks::uint32 CoverageUnpackCount = CoverageDepthExport - CoverageColorExport + 1;
constexpr rocks::uint32 CoverageDepthUnpack = CoverageDepthExport - CoverageColorExport;
static_assert(CoverageSceneExportCount == CoverageUnpackExport + CoverageUnpackCount,
              "the coverage scene exports are the Forward+ outputs, the Deferred depth and the "
              "unpacks");
// resolve 색 허용(31.7절 — half 저장 상대 1e-3, RS8b3 (a)와 같다)이다.
constexpr float CoverageResolveTolerance = 1.0e-3f;
// 색 표본이 머티리얼 emissive인가를 가르는 허용(선형 채널 — half 저장 여유)이다.
constexpr float CoverageEmissiveTolerance = 1.0e-2f;
// 중간 덮임 픽셀의 resolve 색이 1표본 색과 달라야 하는 최소 차이(선형 채널 최대)다.
constexpr float CoverageAntiAliasedDifference = 1.0e-2f;
// 어긋난 픽셀 가운데 출력하는 수다(진단 — 나머지는 수만 센다).
constexpr rocks::uint32 CoverageMaxPrinted = 4;
// 4-이웃 오프셋이다(경계 여유 — 이웃 픽셀 중심과의 U 차이).
constexpr rocks::int32 CoverageNeighbors[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

bool IsEmissive(const rocks::LinearColor& color) noexcept {
    const float channels[3] = {color.r, color.g, color.b};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(channels[channel] - CoverageSceneEmissive[channel]) >
            CoverageEmissiveTolerance) {
            return false;
        }
    }

    return true;
}

// 픽셀 (x, y)의 경계 여유다: 맞은 4-이웃 픽셀 중심과의 U 차이 가운데 가장 큰 값(한 픽셀 간격)이다.
double CoverageMargin(const CoverageSceneReadback& run, rocks::int32 x, rocks::int32 y) noexcept {
    const double center = run.u[static_cast<rocks::usize>(y) * run.size.x + x];
    double margin = 0.0;
    for (const auto& offset : CoverageNeighbors) {
        const rocks::int32 nx = x + offset[0];
        const rocks::int32 ny = y + offset[1];
        if (nx < 0 || ny < 0 || nx >= run.size.x || ny >= run.size.y) {
            continue;
        }

        const double neighbor = run.u[static_cast<rocks::usize>(ny) * run.size.x + nx];
        if (neighbor != CoverageSceneMissU) {
            margin = rocks::math::Max(margin, rocks::math::Abs(neighbor - center));
        }
    }

    return margin;
}

// U가 기대 덮임 경계(표 경계 U = clip + t·(1 − clip), 1표본은 U = clip)에서 margin 안인가다.
bool NearCoverageBoundary(double u, double margin, rocks::uint32 samples) noexcept {
    const double clip = CoverageSceneClip;
    if (samples == 1) {
        return rocks::math::Abs(u - clip) <= margin;
    }

    for (const float threshold : rocks::render::MaskedCoverageThresholds) {
        if (rocks::math::Abs(u - (clip + threshold * (1.0 - clip))) <= margin) {
            return true;
        }
    }

    return false;
}

// 표본 수 samples의 보이는 coverage 값 집합(bit 마스크 — 값 v면 1 << v)이다.
rocks::uint32 VisibleCoverageSet(rocks::uint32 samples) noexcept {
    const rocks::uint32 sampleBits = (1u << samples) - 1u;
    rocks::uint32 set = 1u;
    for (const rocks::uint32 bits : rocks::render::MaskedCoverageBits) {
        set |= 1u << (bits & sampleBits);
    }

    return set;
}

// 1표본 덮임(Forward+ 1표본 실행·Deferred view)을 대조한다(31.10절 (c)·(d)).
void CheckSingleSampleCoverage(const char* label, const char* what,
                               const CoverageSceneReadback& run,
                               const rocks::Array<rocks::uint8>& depth,
                               CoverageSceneCheck check) noexcept {
    rocks::uint32 compared = 0;
    rocks::uint32 mismatches = 0;
    rocks::uint32 covered = 0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
            const double u = run.u[pixel];
            if (u == CoverageSceneMissU || NearCoverageBoundary(u, CoverageMargin(run, x, y), 1)) {
                continue;
            }

            const bool expected =
                rocks::render::MaskedCoverage(static_cast<float>(u), CoverageSceneClip, 1) != 0;
            const bool actual = MsaaSceneFloat(depth, pixel) != 0.0f;
            ++compared;
            covered += actual ? 1u : 0u;
            if (expected != actual) {
                if (mismatches < CoverageMaxPrinted) {
                    printf("    %s coverage scene %s (%d, %d): U %.6f expected %s\n", label, what,
                           x, y, u, expected ? "covered" : "clipped");
                }

                ++mismatches;
            }
        }
    }

    check(compared > 0 && mismatches == 0,
          "the single sample coverage of the masked coverage plane is the clip result (U >= "
          "clip)");
    printf("    %s coverage scene %s: %u pixels compared, %u covered, %u mismatches\n", label, what,
           compared, covered, mismatches);
}

// MSAA 실행 하나를 대조한다(31.10절 (a)·(b)·(e)).
void CheckMsaaCoverage(const char* label, const CoverageSceneReadback& single,
                       const CoverageSceneReadback& run, CoverageSceneCheck check) noexcept {
    const rocks::uint32 samples = run.forwardSamples;
    const rocks::uint32 visible = VisibleCoverageSet(samples);
    rocks::uint32 expectedSeen = 0;
    rocks::uint32 compared = 0;
    rocks::uint32 boundary = 0;
    rocks::uint32 bitMismatches = 0;
    rocks::uint32 boundaryOutside = 0;
    rocks::uint32 colorMismatches = 0;
    rocks::uint32 resolveMismatches = 0;
    float worstResolve = 0.0f;
    rocks::uint32 partial = 0;
    rocks::uint32 antiAliased = 0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
            const double u = run.u[pixel];
            rocks::uint32 depthBits = 0;
            rocks::uint32 colorBits = 0;
            rocks::LinearColor colors[rocks::render::RendererMaxMsaaSampleCount];
            for (rocks::uint32 sample = 0; sample < samples; ++sample) {
                const rocks::usize at = pixel * samples + sample;
                colors[sample] = MsaaSceneColor(run.colorSamples, at);
                depthBits |= MsaaSceneFloat(run.depthSamples, at) != 0.0f ? 1u << sample : 0u;
                colorBits |= IsEmissive(colors[sample]) ? 1u << sample : 0u;
            }

            // (b) base pass가 깊이 표본과 같은 표본에 색을 쓴다.
            if (colorBits != depthBits) {
                if (colorMismatches < CoverageMaxPrinted) {
                    printf("    %s coverage scene %ux (%d, %d): color samples 0x%X, depth samples "
                           "0x%X\n",
                           label, samples, x, y, colorBits, depthBits);
                }

                ++colorMismatches;
            }

            // (e) resolve 색이 CPU 참조와 같다.
            const rocks::LinearColor reference = rocks::render::ResolveMsaaColor(
                rocks::Span<const rocks::LinearColor>(colors, samples));
            const rocks::LinearColor resolved = MsaaSceneColor(run.color, pixel);
            const float referenceChannels[4] = {reference.r, reference.g, reference.b, reference.a};
            const float resolvedChannels[4] = {resolved.r, resolved.g, resolved.b, resolved.a};
            bool resolveMatches = true;
            for (rocks::uint32 channel = 0; channel < 4; ++channel) {
                const float error =
                    rocks::math::Abs(resolvedChannels[channel] - referenceChannels[channel]);
                const float scale =
                    rocks::math::Max(1.0f, rocks::math::Abs(referenceChannels[channel]));
                worstResolve = rocks::math::Max(worstResolve, error / scale);
                resolveMatches = resolveMatches && error <= CoverageResolveTolerance * scale;
            }

            resolveMismatches += resolveMatches ? 0u : 1u;
            if (u == CoverageSceneMissU) {
                continue;
            }

            // (a) 경계 밖은 기대 bit와 같고, 경계 픽셀도 보이는 값 가운데 하나다.
            if (NearCoverageBoundary(u, CoverageMargin(run, x, y), samples)) {
                ++boundary;
                boundaryOutside += (visible & (1u << depthBits)) != 0 ? 0u : 1u;
                continue;
            }

            const rocks::uint32 expected =
                rocks::render::MaskedCoverage(static_cast<float>(u), CoverageSceneClip, samples);
            expectedSeen |= 1u << expected;
            ++compared;
            if (depthBits != expected) {
                if (bitMismatches < CoverageMaxPrinted) {
                    printf("    %s coverage scene %ux (%d, %d): U %.6f depth samples 0x%X, "
                           "expected 0x%X\n",
                           label, samples, x, y, u, depthBits, expected);
                }

                ++bitMismatches;
            }

            // (e) 중간 덮임은 1표본 실행과 색이 다르다(AA가 일어남).
            const rocks::uint32 full = (1u << samples) - 1u;
            if (expected != 0 && expected != full && single.present) {
                ++partial;
                const rocks::LinearColor singleColor = MsaaSceneColor(single.color, pixel);
                const float difference = rocks::math::Max(
                    rocks::math::Abs(resolved.r - singleColor.r),
                    rocks::math::Max(rocks::math::Abs(resolved.g - singleColor.g),
                                     rocks::math::Abs(resolved.b - singleColor.b)));
                antiAliased += difference > CoverageAntiAliasedDifference ? 1u : 0u;
            }
        }
    }

    check(expectedSeen == visible,
          "the coverage scene geometry produces every visible coverage value outside boundaries");
    check(compared > 0 && bitMismatches == 0,
          "the MSAA depth samples covered by the masked coverage plane match the CPU coverage "
          "table");
    check(boundaryOutside == 0,
          "boundary pixels of the masked coverage plane cover a visible coverage value");
    check(colorMismatches == 0,
          "the color samples covered by the base pass are the depth samples covered by the depth "
          "pass (Equal depth and SV_Coverage)");
    check(resolveMismatches == 0,
          "the coverage scene resolved color equals the luminance weighted CPU reference");
    check(single.present && partial > 0 && antiAliased == partial,
          "partially covered pixels differ from the single sample run (anti-aliased)");
    printf("    %s coverage scene %ux: %u compared (%u mismatches), %u boundary (%u outside the "
           "visible set), color %u, resolve %u mismatches (worst %.2e), %u partial (%u "
           "anti-aliased)\n",
           label, samples, compared, bitMismatches, boundary, boundaryOutside, colorMismatches,
           resolveMismatches, static_cast<double>(worstResolve), partial, antiAliased);
}

} // namespace

bool ExportCoverageSceneFrame(
    rocks::render::RenderGraph& graph, rocks::render::PipelineCache& cache,
    rocks::render::ShaderSet& engineShaders, const rocks::render::MsaaResolveShaders& unpack,
    const rocks::render::RendererSceneOutput& forward,
    const rocks::render::RendererSceneOutput& deferred, const rocks::IntVec2& size,
    rocks::render::RenderHandle (&exported)[CoverageSceneExportCount]) noexcept {
    for (rocks::render::RenderHandle& handle : exported) {
        handle = rocks::render::RenderHandle{};
    }

    rocks::render::GraphTexture textures[CoverageSceneExportCount] = {};
    textures[CoverageColorExport] = forward.sceneColor;
    textures[CoverageDepthExport] = forward.depth;
    textures[CoverageDeferredDepthExport] = deferred.depth;
    if (forward.sceneColor.IsNull() || forward.depth.IsNull() || deferred.depth.IsNull()) {
        printf("    coverage scene: the Forward+ view has no scene color or depth, or the Deferred "
               "view has no depth\n");
        return false;
    }

    if (forward.sampleCount > 1) {
        const rocks::render::GraphTexture sources[CoverageUnpackCount] = {forward.sceneColorMsaa,
                                                                          forward.depthMsaa};
        const rocks::graphics::PixelFormat formats[CoverageUnpackCount] = {
            rocks::render::RendererSceneColorFormat, rocks::graphics::PixelFormat::R32Float};
        for (rocks::uint32 index = 0; index < CoverageUnpackCount; ++index) {
            if (sources[index].IsNull()) {
                printf("    coverage scene: the %u sample view has no MSAA source %u\n",
                       forward.sampleCount, index);
                return false;
            }

            rocks::render::MsaaUnpackInputs inputs;
            inputs.source = sources[index];
            inputs.sampleCount = forward.sampleCount;
            inputs.size = size;
            inputs.depth = index == CoverageDepthUnpack;
            inputs.targetFormat = formats[index];
            auto added =
                rocks::render::AddMsaaUnpackPass(graph, cache, engineShaders, unpack, inputs);
            if (!added) {
                printf("    coverage scene: unpack %u failed (%s)\n", index,
                       rocks::ErrorCodeName(added.Error()));
                return false;
            }

            textures[CoverageUnpackExport + index] = added.Value();
        }
    }

    for (rocks::uint32 index = 0; index < CoverageSceneExportCount; ++index) {
        if (textures[index].IsNull()) {
            continue;
        }

        auto handle = graph.ExportTexture(textures[index]);
        if (!handle) {
            printf("    coverage scene: export %u failed (%s)\n", index,
                   rocks::ErrorCodeName(handle.Error()));
            return false;
        }

        exported[index] = handle.Value();
    }

    return true;
}

void ReadCoverageSceneFrame(rocks::graphics::Device& device,
                            rocks::render::RenderHandleTable& handles,
                            const rocks::render::RenderHandle (&exported)[CoverageSceneExportCount],
                            CoverageSceneReadback& out) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(out.size.x) * out.size.y;
    const rocks::usize unpacked = out.forwardSamples > 1 ? pixels * out.forwardSamples : 0;
    struct Read {
        rocks::Array<rocks::uint8>* bytes;
        rocks::usize size;
    };
    const Read reads[CoverageSceneExportCount] = {
        {&out.color, pixels * 4 * sizeof(rocks::uint16)},
        {&out.depth, pixels * sizeof(float)},
        {&out.deferredDepth, pixels * sizeof(float)},
        {&out.colorSamples, unpacked * 4 * sizeof(rocks::uint16)},
        {&out.depthSamples, unpacked * sizeof(float)}};
    out.present = true;
    for (rocks::uint32 index = 0; index < CoverageSceneExportCount; ++index) {
        const Read& read = reads[index];
        if (read.size == 0) {
            read.bytes->Clear();
            continue;
        }

        auto texture = handles.Texture(exported[index]);
        const bool ok = !exported[index].IsNull() && texture && read.bytes->TryResize(read.size) &&
                        device.ReadTexture(texture.Value(), 0, 0, read.bytes->View()).IsOk();
        if (!ok) {
            printf("    coverage scene %ux: readback %u failed\n", out.requestedSamples, index);
            read.bytes->Clear();
            out.present = false;
        }
    }
}

void CheckCoverageScene(const char* label,
                        const CoverageSceneReadback (&runs)[CoverageSceneRunCount],
                        CoverageSceneCheck check) noexcept {
    bool present = true;
    for (const CoverageSceneReadback& run : runs) {
        present = present && run.present;
    }

    check(present, "the masked coverage scene runs (1, 2 and 4 samples) read back");
    if (!present) {
        return;
    }

    const CoverageSceneReadback& single = runs[0];
    static_assert(CoverageSceneSampleCounts[0] == 1, "the first coverage run is single sampled");
    bool allHit = true;
    for (const double u : single.u) {
        allHit = allHit && u != CoverageSceneMissU;
    }

    // 기하 전제: plane이 view 전체를 덮는다(가장자리가 view 밖).
    check(allHit, "every pixel center ray of the coverage scene hits the masked coverage plane");
    check(single.forwardSamples == 1,
          "the renderer with one requested sample draws the coverage scene single sampled");
    for (rocks::uint32 index = 0; index < CoverageSceneRunCount; ++index) {
        const CoverageSceneReadback& run = runs[index];
        check(run.deferredSamples == 1,
              "the deferred view of the coverage scene stays single sampled");
        // 그림자 pass가 view 0 View 블록을 먼저 채우는 경로를 지난다(RendererGpu
        // viewZeroCommitted).
        check(run.shadowPlaced,
              "the coverage scene places a shadow view for its directional light");
        // 깊이를 float로 읽으므로 장치가 D32FloatS8Uint를 받아야 한다.
        if (!run.deviceFloatDepth) {
            printf("    %s coverage scene %ux: the device cannot render and sample "
                   "D32FloatS8Uint, checks skipped\n",
                   label, run.requestedSamples);
            continue;
        }

        check(run.floatDepth,
              "the coverage scene uses D32FloatS8Uint scene depth when the device supports it");
        if (!run.floatDepth) {
            continue;
        }

        // (d) Deferred view는 렌더러 표본 수와 무관하게 clip 결과다.
        char what[32];
        snprintf(what, sizeof(what), "%ux deferred", run.requestedSamples);
        CheckSingleSampleCoverage(label, what, run, run.deferredDepth, check);
        if (run.requestedSamples == 1) {
            // (c) 1표본 Forward+도 clip 결과다.
            CheckSingleSampleCoverage(label, "1x forward", run, run.depth, check);
            continue;
        }

        // 장치 한계만 건너뛴다. 장치가 받는데 렌더러가 낮추면 실패다(RS8b3 리뷰 규칙).
        if (run.deviceSamples != run.requestedSamples) {
            printf("    %s coverage scene: the device supports %u samples for %u requested, "
                   "checks skipped\n",
                   label, run.deviceSamples, run.requestedSamples);
            continue;
        }

        check(run.forwardSamples == run.requestedSamples,
              "the renderer draws the coverage scene with the sample count the device supports");
        if (run.forwardSamples != run.requestedSamples) {
            printf("    %s coverage scene: the renderer chose %u samples for %u supported\n", label,
                   run.forwardSamples, run.deviceSamples);
            continue;
        }

        const bool sameSize = run.size.x == single.size.x && run.size.y == single.size.y;
        check(sameSize, "the coverage scene runs have the same view size");
        if (!sameSize) {
            continue;
        }

        CheckMsaaCoverage(label, single, run, check);
    }
}

} // namespace sandbox
