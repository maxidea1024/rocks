#include "MaterialSceneMsaa.h"

#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Renderer/MsaaResolve.h>
#include <Renderer/Upscaler.h>
#include <stdio.h>

namespace sandbox {

namespace {

// 색 resolve 허용(31.7절 — half 저장 상대 1e-3, MsaaResolveSelfTest와 같다)이다.
constexpr float MsaaSceneResolveTolerance = 1.0e-3f;
// 내부·가장자리를 가르는 픽셀 안 표본 view z 비다(31.9절 RS8b3). reversed-Z라 view z = near / 깊이
// 이고 비는 깊이 최댓값 / 최솟값이다.
constexpr double MsaaSceneInteriorDepthRatio = 1.01;
constexpr double MsaaSceneEdgeDepthRatio = 1.10;
// 내부 픽셀의 1표본 대조 허용이다(Forward+ 경로 허용 — CheckLitScene PathTolerance와 같다).
constexpr double MsaaScenePathTolerance = 8.0 / 255.0;
constexpr double MsaaScenePathRelativeTolerance = 0.02;
// (b)·(d) 하한(첫 실측 367·286의 절반)과 모서리 픽셀 상한(실측 46의 두 배)이다(31.9절 RS8b3
// 구현 기록).
constexpr rocks::uint32 MsaaSceneMinEdgePixels = 183;
constexpr rocks::uint32 MsaaSceneMinAntiAliasedPixels = 143;
constexpr rocks::uint32 MsaaSceneMaxCreasePixels = 92;
// export 자리다(MsaaSceneExportCount 순).
constexpr rocks::uint32 MsaaSceneColorExport = 0;
constexpr rocks::uint32 MsaaSceneDepthExport = 1;
constexpr rocks::uint32 MsaaSceneVelocityExport = 2;
constexpr rocks::uint32 MsaaSceneUnpackExport = MsaaSceneVelocityExport + 1;
// unpack 셋(색·깊이·velocity — 1표본 export와 같은 순서)과 그 가운데 깊이 자리다.
constexpr rocks::uint32 MsaaSceneUnpackCount = MsaaSceneVelocityExport - MsaaSceneColorExport + 1;
constexpr rocks::uint32 MsaaSceneDepthUnpack = MsaaSceneDepthExport - MsaaSceneColorExport;
constexpr rocks::uint32 MsaaSceneHistoryExport = MsaaSceneUnpackExport + MsaaSceneUnpackCount;
static_assert(MsaaSceneExportCount == MsaaSceneHistoryExport + 1,
              "the MSAA scene exports are the single sample outputs, the unpacks and the history");
// 내부 불일치 가운데 표본까지 출력하는 픽셀 수다(진단 — 나머지는 수만 센다).
constexpr rocks::uint32 MsaaSceneMaxPrintedMismatches = 4;

rocks::TraceScopeName MsaaSceneHistoryCopyName("SelfTest.MsaaSceneHistoryCopy");

// 픽셀 하나의 표본 깊이 분류다.
enum class MsaaScenePixelKind : rocks::uint8 {
    Interior,
    Edge,
    Between
};

MsaaScenePixelKind ClassifyMsaaScenePixel(const float* depths, rocks::uint32 samples) noexcept {
    float nearest = depths[0];
    float farthest = depths[0];
    for (rocks::uint32 sample = 1; sample < samples; ++sample) {
        nearest = rocks::math::Max(nearest, depths[sample]);
        farthest = rocks::math::Min(farthest, depths[sample]);
    }

    // 깊이 0은 하늘(먼 평면)이다: 모두 하늘이면 내부, 하늘과 표면이 섞이면 가장자리다.
    if (nearest == 0.0f) {
        return MsaaScenePixelKind::Interior;
    }

    if (farthest <= 0.0f) {
        return MsaaScenePixelKind::Edge;
    }

    const double ratio = static_cast<double>(nearest) / static_cast<double>(farthest);
    return ratio <= MsaaSceneInteriorDepthRatio ? MsaaScenePixelKind::Interior
           : ratio >= MsaaSceneEdgeDepthRatio   ? MsaaScenePixelKind::Edge
                                                : MsaaScenePixelKind::Between;
}

// 장면 색 rgb 둘이 경로 허용 안인지다(기준은 1표본 실행). 가장 큰 오차를 worst에 모은다.
bool MsaaSceneWithinPath(const rocks::LinearColor& reference, const rocks::LinearColor& actual,
                         double& worst) noexcept {
    const float wanted[3] = {reference.r, reference.g, reference.b};
    const float got[3] = {actual.r, actual.g, actual.b};
    bool same = true;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        const double error = rocks::math::Abs(static_cast<double>(got[channel]) - wanted[channel]);
        const double tolerance =
            MsaaScenePathTolerance + MsaaScenePathRelativeTolerance * wanted[channel];
        worst = rocks::math::Max(worst, error - tolerance);
        same = same && error <= tolerance;
    }

    return same;
}

} // namespace

rocks::uint16 MsaaSceneHalfBits(const rocks::Array<rocks::uint8>& bytes,
                                rocks::usize index) noexcept {
    return static_cast<rocks::uint16>(bytes[index * 2] | (bytes[index * 2 + 1] << 8));
}

float MsaaSceneHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    return rocks::Float16::FromBits(MsaaSceneHalfBits(bytes, index)).ToFloat();
}

float MsaaSceneFloat(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    float value = 0.0f;
    rocks::platform::MemoryCopy(&value, bytes.Data() + index * sizeof(float), sizeof(value));
    return value;
}

rocks::LinearColor MsaaSceneColor(const rocks::Array<rocks::uint8>& bytes,
                                  rocks::usize texel) noexcept {
    return rocks::LinearColor(MsaaSceneHalf(bytes, texel * 4), MsaaSceneHalf(bytes, texel * 4 + 1),
                              MsaaSceneHalf(bytes, texel * 4 + 2),
                              MsaaSceneHalf(bytes, texel * 4 + 3));
}

bool ExportMsaaSceneFrame(rocks::render::RenderGraph& graph, rocks::render::PipelineCache& cache,
                          rocks::render::ShaderSet& engineShaders,
                          const rocks::render::MsaaResolveShaders& unpack,
                          const rocks::render::RendererSceneOutput& forward,
                          const rocks::render::RendererSceneOutput& temporal,
                          const rocks::IntVec2& size,
                          rocks::render::RenderHandle (&exported)[MsaaSceneExportCount],
                          bool*& historyCopied) noexcept {
    historyCopied = nullptr;
    for (rocks::render::RenderHandle& handle : exported) {
        handle = rocks::render::RenderHandle{};
    }

    rocks::render::GraphTexture textures[MsaaSceneExportCount] = {};
    textures[MsaaSceneColorExport] = forward.sceneColor;
    textures[MsaaSceneDepthExport] = forward.depth;
    textures[MsaaSceneVelocityExport] = forward.velocity;
    if (forward.sceneColor.IsNull() || forward.depth.IsNull() || forward.velocity.IsNull()) {
        printf("    msaa scene: the Forward+ view has no scene color, depth or velocity\n");
        return false;
    }

    if (forward.sampleCount > 1) {
        const rocks::render::GraphTexture sources[MsaaSceneUnpackCount] = {
            forward.sceneColorMsaa, forward.depthMsaa, forward.velocityMsaa};
        const rocks::graphics::PixelFormat formats[MsaaSceneUnpackCount] = {
            rocks::render::RendererSceneColorFormat, rocks::graphics::PixelFormat::R32Float,
            rocks::render::RendererSceneVelocityFormat};
        for (rocks::uint32 index = 0; index < MsaaSceneUnpackCount; ++index) {
            if (sources[index].IsNull()) {
                printf("    msaa scene: the %u sample view has no MSAA source %u\n",
                       forward.sampleCount, index);
                return false;
            }

            rocks::render::MsaaUnpackInputs inputs;
            inputs.source = sources[index];
            inputs.sampleCount = forward.sampleCount;
            inputs.size = size;
            inputs.depth = index == MsaaSceneDepthUnpack;
            inputs.targetFormat = formats[index];
            auto added =
                rocks::render::AddMsaaUnpackPass(graph, cache, engineShaders, unpack, inputs);
            if (!added) {
                printf("    msaa scene: unpack %u failed (%s)\n", index,
                       rocks::ErrorCodeName(added.Error()));
                return false;
            }

            textures[MsaaSceneUnpackExport + index] = added.Value();
        }
    }

    // TAA history는 렌더러가 다음 프레임용으로 이미 export하므로 복사본을 export한다.
    if (temporal.postTemporalHistory.IsNull()) {
        printf("    msaa scene: the TAA view has no temporal history\n");
        return false;
    }

    rocks::graphics::TextureDesc desc;
    desc.width = static_cast<rocks::uint32>(size.x);
    desc.height = static_cast<rocks::uint32>(size.y);
    desc.format = rocks::render::TemporalAAHistoryFormat;
    desc.usage = rocks::graphics::TextureUsage::RenderTarget;
    auto copy = graph.CreateTexture(desc, "MsaaSceneHistoryCopy");
    auto copiedSlot = graph.Arena().TryNew<bool>(false);
    if (!copy || !copiedSlot) {
        printf("    msaa scene: the history copy target could not be created\n");
        return false;
    }

    bool* const copied = copiedSlot.Value();
    const rocks::render::GraphTexture from = temporal.postTemporalHistory;
    const rocks::render::GraphTexture to = copy.Value();
    rocks::render::GraphPassAccesses accesses(graph);
    accesses.Texture(from, rocks::graphics::ResourceAccess::CopySource)
        .Texture(to, rocks::graphics::ResourceAccess::CopyDestination);
    const bool added =
        graph
            .AddPass(
                MsaaSceneHistoryCopyName, rocks::render::GraphPassKind::Copy,
                rocks::render::GraphPassFlags::None, accesses,
                [from, to, copied](rocks::render::GraphPassContext& pass) noexcept {
                    *copied =
                        pass.Commands().CopyTexture(pass.Texture(to), pass.Texture(from)).IsOk();
                })
            .IsOk();
    if (!added) {
        printf("    msaa scene: the history copy pass could not be added\n");
        return false;
    }

    textures[MsaaSceneHistoryExport] = to;
    historyCopied = copied;
    for (rocks::uint32 index = 0; index < MsaaSceneExportCount; ++index) {
        if (textures[index].IsNull()) {
            continue;
        }

        auto handle = graph.ExportTexture(textures[index]);
        if (!handle) {
            printf("    msaa scene: export %u failed (%s)\n", index,
                   rocks::ErrorCodeName(handle.Error()));
            return false;
        }

        exported[index] = handle.Value();
    }

    return true;
}

void ReadMsaaSceneFrame(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                        const rocks::render::RenderHandle (&exported)[MsaaSceneExportCount],
                        MsaaSceneReadback& out) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(out.size.x) * out.size.y;
    const rocks::usize unpacked = out.forwardSamples > 1 ? pixels * out.forwardSamples : 0;
    out.temporalSize = out.size;
    struct Read {
        rocks::Array<rocks::uint8>* bytes;
        rocks::usize size;
    };
    const Read reads[MsaaSceneExportCount] = {
        {&out.color, pixels * 4 * sizeof(rocks::uint16)},
        {&out.depth, pixels * sizeof(float)},
        {&out.velocity, pixels * 2 * sizeof(rocks::uint16)},
        {&out.colorSamples, unpacked * 4 * sizeof(rocks::uint16)},
        {&out.depthSamples, unpacked * sizeof(float)},
        {&out.velocitySamples, unpacked * 2 * sizeof(rocks::uint16)},
        {&out.temporalHistory, pixels * 4 * sizeof(rocks::uint16)}};
    out.present = true;
    for (rocks::uint32 index = 0; index < MsaaSceneExportCount; ++index) {
        const Read& read = reads[index];
        if (read.size == 0) {
            read.bytes->Clear();
            continue;
        }

        auto texture = handles.Texture(exported[index]);
        const bool ok = !exported[index].IsNull() && texture && read.bytes->TryResize(read.size) &&
                        device.ReadTexture(texture.Value(), 0, 0, read.bytes->View()).IsOk();
        if (!ok) {
            printf("    msaa scene %ux: readback %u failed\n", out.requestedSamples, index);
            read.bytes->Clear();
            out.present = false;
        }
    }
}

void CheckMsaaScene(const char* label, const MsaaSceneReadback& single,
                    const MsaaSceneReadback& msaa, MsaaSceneCheck check) noexcept {
    check(single.present && msaa.present, "the MSAA scene runs (1 and 4 samples) read back");
    if (!single.present || !msaa.present) {
        return;
    }

    // (f) Deferred view는 렌더러 표본 수와 무관하게 1표본이고 MSAA 원본이 없다.
    check(single.deferredSamples == 1 && msaa.deferredSamples == 1 && single.deferredWithoutMsaa &&
              msaa.deferredWithoutMsaa,
          "the deferred view stays single sampled in the MSAA run (Forward+ only MSAA)");
    check(single.forwardSamples == 1 && single.temporalSamples == 1,
          "the renderer with one requested sample draws single sampled views");
    // 장치 한계만 건너뛴다. 장치가 받는데 렌더러가 낮추면(셰이더 항목 빠짐 등 — Warning 뒤 1표본)
    // 실패다.
    if (msaa.deviceSamples != MsaaSceneSampleCount) {
        printf("    %s msaa scene: the device supports %u samples for %u requested, checks "
               "skipped\n",
               label, msaa.deviceSamples, msaa.requestedSamples);
        return;
    }

    check(msaa.forwardSamples == MsaaSceneSampleCount,
          "the renderer draws the Forward+ view with the sample count the device supports");
    if (msaa.forwardSamples != MsaaSceneSampleCount) {
        printf("    %s msaa scene: the renderer chose %u samples for %u supported\n", label,
               msaa.forwardSamples, msaa.deviceSamples);
        return;
    }

    if (!msaa.deviceFloatDepth) {
        printf("    %s msaa scene: the device cannot render and sample D32FloatS8Uint, checks "
               "skipped\n",
               label);
        return;
    }

    check(msaa.floatDepth && single.floatDepth,
          "the MSAA scene runs use D32FloatS8Uint scene depth when the device supports it");
    if (!msaa.floatDepth || !single.floatDepth) {
        return;
    }

    check(msaa.temporalSamples == MsaaSceneSampleCount,
          "the TAA view of the MSAA run draws with the renderer sample count");
    const bool sameSize = single.size.x == msaa.size.x && single.size.y == msaa.size.y;
    check(sameSize, "the MSAA scene runs have the same view size");
    if (!sameSize) {
        return;
    }

    const rocks::int32 width = msaa.size.x;
    const rocks::int32 height = msaa.size.y;
    const rocks::uint32 samples = msaa.forwardSamples;
    rocks::uint32 depthMismatches = 0;
    rocks::uint32 velocityMismatches = 0;
    rocks::uint32 colorMismatches = 0;
    float worstResolve = 0.0f;
    rocks::uint32 edgePixels = 0;
    rocks::uint32 interiorPixels = 0;
    rocks::uint32 interiorMismatches = 0;
    rocks::uint32 creasePixels = 0;
    rocks::uint32 antiAliasedPixels = 0;
    double worstInterior = -1.0;
    double worstEdge = -1.0;
    for (rocks::int32 y = 0; y < height; ++y) {
        for (rocks::int32 x = 0; x < width; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
            rocks::LinearColor colors[rocks::render::RendererMaxMsaaSampleCount];
            float depths[rocks::render::RendererMaxMsaaSampleCount] = {};
            for (rocks::uint32 sample = 0; sample < samples; ++sample) {
                const rocks::usize at = pixel * samples + sample;
                colors[sample] = MsaaSceneColor(msaa.colorSamples, at);
                depths[sample] = MsaaSceneFloat(msaa.depthSamples, at);
            }

            // (a) resolve가 CPU 참조와 같다.
            const rocks::render::MsaaDepthVelocity nearest =
                rocks::render::ResolveMsaaDepthVelocity(rocks::Span<const float>(depths, samples),
                                                        {});
            const rocks::usize chosen = pixel * samples + nearest.sample;
            depthMismatches += MsaaSceneFloat(msaa.depth, pixel) != nearest.depth ? 1u : 0u;
            velocityMismatches +=
                MsaaSceneHalfBits(msaa.velocity, pixel * 2) !=
                            MsaaSceneHalfBits(msaa.velocitySamples, chosen * 2) ||
                        MsaaSceneHalfBits(msaa.velocity, pixel * 2 + 1) !=
                            MsaaSceneHalfBits(msaa.velocitySamples, chosen * 2 + 1)
                    ? 1u
                    : 0u;
            const rocks::LinearColor reference = rocks::render::ResolveMsaaColor(
                rocks::Span<const rocks::LinearColor>(colors, samples));
            const rocks::LinearColor resolved = MsaaSceneColor(msaa.color, pixel);
            const float referenceChannels[4] = {reference.r, reference.g, reference.b, reference.a};
            const float resolvedChannels[4] = {resolved.r, resolved.g, resolved.b, resolved.a};
            bool colorMatches = true;
            for (rocks::uint32 channel = 0; channel < 4; ++channel) {
                const float error =
                    rocks::math::Abs(resolvedChannels[channel] - referenceChannels[channel]);
                const float scale =
                    rocks::math::Max(1.0f, rocks::math::Abs(referenceChannels[channel]));
                worstResolve = rocks::math::Max(worstResolve, error / scale);
                colorMatches = colorMatches && error <= MsaaSceneResolveTolerance * scale;
            }

            colorMismatches += colorMatches ? 0u : 1u;
            // (b)·(c)·(d) 표본 view z 비로 가린 내부·가장자리를 1표본 실행과 대조한다.
            const rocks::LinearColor singleColor = MsaaSceneColor(single.color, pixel);
            const MsaaScenePixelKind kind = ClassifyMsaaScenePixel(depths, samples);
            // 깊이는 이어지지만 표본 색이 갈리는 픽셀은 모서리(crease)다(1표본은 한 면, 4표본은
            // 평균).
            bool uniform = true;
            for (rocks::uint32 sample = 1; sample < samples && uniform; ++sample) {
                double ignored = 0.0;
                uniform = MsaaSceneWithinPath(colors[0], colors[sample], ignored);
            }

            if (kind == MsaaScenePixelKind::Interior && !uniform) {
                ++creasePixels;
            } else if (kind == MsaaScenePixelKind::Interior) {
                ++interiorPixels;
                if (!MsaaSceneWithinPath(singleColor, resolved, worstInterior)) {
                    if (interiorMismatches < MsaaSceneMaxPrintedMismatches) {
                        printf("    %s msaa scene interior (%d, %d): 1x %g %g %g depth %.9g, 4x %g "
                               "%g %g\n",
                               label, x, y, static_cast<double>(singleColor.r),
                               static_cast<double>(singleColor.g),
                               static_cast<double>(singleColor.b),
                               static_cast<double>(MsaaSceneFloat(single.depth, pixel)),
                               static_cast<double>(resolved.r), static_cast<double>(resolved.g),
                               static_cast<double>(resolved.b));
                        for (rocks::uint32 sample = 0; sample < samples; ++sample) {
                            printf("      sample %u: depth %.9g, color %g %g %g\n", sample,
                                   static_cast<double>(depths[sample]),
                                   static_cast<double>(colors[sample].r),
                                   static_cast<double>(colors[sample].g),
                                   static_cast<double>(colors[sample].b));
                        }
                    }

                    ++interiorMismatches;
                }
            } else if (kind == MsaaScenePixelKind::Edge) {
                ++edgePixels;
                antiAliasedPixels +=
                    MsaaSceneWithinPath(singleColor, resolved, worstEdge) ? 0u : 1u;
            }
        }
    }

    check(depthMismatches == 0,
          "the MSAA scene resolved depth is the nearest unpacked sample (bit exact)");
    check(velocityMismatches == 0,
          "the MSAA scene resolved velocity comes from the nearest depth sample (bit exact)");
    check(colorMismatches == 0,
          "the MSAA scene resolved color equals the luminance weighted CPU reference (half 1e-3)");
    check(edgePixels >= MsaaSceneMinEdgePixels,
          "the MSAA scene has edge pixels whose samples see different depths");
    check(creasePixels <= MsaaSceneMaxCreasePixels,
          "the MSAA scene has few crease pixels (continuous depth, different sample colors)");
    check(interiorMismatches == 0,
          "MSAA scene interior pixels match the single sample run within the Forward+ path "
          "tolerance");
    check(antiAliasedPixels >= MsaaSceneMinAntiAliasedPixels,
          "MSAA scene edge pixels differ from the single sample run (anti-aliased)");
    // (e) TAA view는 이전 history를 읽었고 새 history가 유한하다.
    bool finite = !msaa.temporalHistory.IsEmpty();
    const rocks::usize halves = msaa.temporalHistory.Size() / sizeof(rocks::uint16);
    for (rocks::usize index = 0; index < halves && finite; ++index) {
        finite =
            rocks::Float16::FromBits(MsaaSceneHalfBits(msaa.temporalHistory, index)).IsFinite();
    }

    check(msaa.temporalFromHistory && finite,
          "the MSAA TAA view reads its history and writes a finite new history");
    printf(
        "    %s msaa scene %ux: resolve depth %u, velocity %u, color %u mismatches (worst %.2e), "
        "%u edge pixels (%u anti-aliased, worst excess %.3f), %u crease pixels, %u interior "
        "pixels (%u mismatches, worst excess %.3f)\n",
        label, samples, depthMismatches, velocityMismatches, colorMismatches,
        static_cast<double>(worstResolve), edgePixels, antiAliasedPixels, worstEdge, creasePixels,
        interiorPixels, interiorMismatches, worstInterior);
    // (g) 프레임 시간(기록만 — 31.9절 RS8b3)이다.
    printf(
        "    %s msaa scene frame ms: 1x lit %.2f, sky+fog %.2f (+%.2f); 4x lit %.2f, sky+fog %.2f "
        "(+%.2f); 4x - 1x lit %.2f\n",
        label, single.litFrameMs, single.skyFogFrameMs, single.skyFogFrameMs - single.litFrameMs,
        msaa.litFrameMs, msaa.skyFogFrameMs, msaa.skyFogFrameMs - msaa.litFrameMs,
        msaa.litFrameMs - single.litFrameMs);
}

} // namespace sandbox
