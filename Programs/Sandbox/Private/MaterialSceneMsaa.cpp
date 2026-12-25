#include "MaterialSceneMsaa.h"
#include "SceneVelocityReadback.h"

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
// 분리 반투명 여섯(28.4.2절 RS5c3 — 1표본 실행만, MsaaSceneReadback 순)이다.
constexpr rocks::uint32 MsaaSceneTranslucencyExport = MsaaSceneHistoryExport + 1;
constexpr rocks::uint32 MsaaSceneTranslucencyCount = 6;
static_assert(MsaaSceneExportCount == MsaaSceneTranslucencyExport + MsaaSceneTranslucencyCount,
              "the MSAA scene exports are the single sample outputs, the unpacks, the history and "
              "the separated translucency");
// 분리 반투명 항목이 있다고 보는 최소 차이와 합성 항등식 허용(half 저장 — 절대 + 상대)이다.
constexpr double MsaaSceneTranslucencyEpsilon = 1.0e-3;
// 반투명 경계 판정의 분리 색 대비다(3 × 3 안 채널 폭 — plane 안쪽의 안개·조명 기울기보다 크고,
// plane 경계·겹침 경계의 계단보다 작다).
constexpr double MsaaSceneTranslucentBoundaryContrast = 0.05;
constexpr double MsaaSceneComposeTolerance = 2.0e-3;
constexpr double MsaaSceneComposeRelativeTolerance = 2.0e-3;
// AfterMotionBlur plane(M_TranslucentAfterMotionBlur opacity 0.5)의 분리 색 α(배경 가시도 1 −
// opacity)다.
constexpr double MsaaSceneAfterMotionBlurAlpha = 0.5;
// 비공허 하한이다(28.4.2절 — plane 내부 256, 가려진 내부·표본별 가장자리 64).
constexpr rocks::uint32 MsaaSceneMinTranslucentPixels = 256;
constexpr rocks::uint32 MsaaSceneMinTranslucentEdgePixels = 64;
// 불투명이 plane보다 앞에 있다고 보는 장치 깊이 비(reversed-Z — 장면 깊이 / plane 깊이)다.
constexpr double MsaaSceneOccludedDepthRatio = 1.01;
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

// 분리 색 texel에 반투명 항목(α < 1 − ε 또는 색 > ε)이 있는가다.
bool MsaaSceneHasTranslucency(const rocks::LinearColor& separated) noexcept {
    return separated.a < 1.0 - MsaaSceneTranslucencyEpsilon ||
           rocks::math::Max(separated.r, rocks::math::Max(separated.g, separated.b)) >
               MsaaSceneTranslucencyEpsilon;
}

// 1표본 실행 분리 버퍼(AfterDOF 색·AfterDOF 투과·AfterMotionBlur 색)가 (x, y) 3 × 3 안에서
// 갈리는가다(반투명 plane 경계·겹침 경계 — 표본별 가장자리 판정). 어느 분리 버퍼의 한 채널이라도
// 3 × 3 폭이 대비보다 크면 경계다. Modulate plane은 투과 버퍼에만 그려진다. plane 한가운데
// 아래의 불투명 crease는 분리 버퍼가 고르므로 세지 않는다.
bool MsaaSceneTranslucentBoundary(const MsaaSceneReadback& single, rocks::int32 x,
                                  rocks::int32 y) noexcept {
    const rocks::Array<rocks::uint8>* buffers[] = {&single.afterDofColor, &single.afterDofModulate,
                                                   &single.afterMotionBlurColor};
    for (const rocks::Array<rocks::uint8>* buffer : buffers) {
        float low[4] = {1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f};
        float high[4] = {-1.0e30f, -1.0e30f, -1.0e30f, -1.0e30f};
        for (rocks::int32 dy = -1; dy <= 1; ++dy) {
            for (rocks::int32 dx = -1; dx <= 1; ++dx) {
                const rocks::int32 nx = x + dx;
                const rocks::int32 ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= single.size.x || ny >= single.size.y) {
                    continue;
                }

                const rocks::LinearColor color =
                    MsaaSceneColor(*buffer, static_cast<rocks::usize>(ny) * single.size.x + nx);
                const float channels[4] = {color.r, color.g, color.b, color.a};
                for (rocks::uint32 channel = 0; channel < 4; ++channel) {
                    low[channel] = rocks::math::Min(low[channel], channels[channel]);
                    high[channel] = rocks::math::Max(high[channel], channels[channel]);
                }
            }
        }

        for (rocks::uint32 channel = 0; channel < 4; ++channel) {
            if (high[channel] - low[channel] > MsaaSceneTranslucentBoundaryContrast) {
                return true;
            }
        }
    }

    return false;
}

// 합성 항등식 out = before · a + C(rgb)와 out.a = before.a · a를 한 texel에서 본다.
bool MsaaSceneComposes(const rocks::LinearColor& before, const rocks::LinearColor& separated,
                       const rocks::LinearColor& composed) noexcept {
    const double expected[4] = {before.r * separated.a + separated.r,
                                before.g * separated.a + separated.g,
                                before.b * separated.a + separated.b, before.a * separated.a};
    const double actual[4] = {composed.r, composed.g, composed.b, composed.a};
    for (rocks::uint32 channel = 0; channel < 4; ++channel) {
        if (!(rocks::math::Abs(actual[channel] - expected[channel]) <=
              MsaaSceneComposeTolerance +
                  MsaaSceneComposeRelativeTolerance * rocks::math::Abs(expected[channel]))) {
            return false;
        }
    }

    return true;
}

// 1표본 실행의 AfterMotionBlur 대조(28.4.2절 RS5c3)다: Forward+ view(TAA 아님)는 장면 색 단계에서
// 합성하고(출력 = 앞 · a + C), plane 내부(3 × 3 모두 CPU plane 위)의 분리 색은 α = 1 − opacity,
// 색 > 0이며 그중 불투명 뒤(깊이 시험 없음)도 있다. TAA view는 TAA 뒤에 합성한다(합성 = history ·
// a + C) — 그래프에 그 pass가 하나다.
void CheckMsaaSceneAfterMotionBlur(const char* label, const MsaaSceneReadback& single,
                                   MsaaSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(single.size.x) * single.size.y;
    const rocks::usize bytes = pixels * 4 * sizeof(rocks::uint16);
    const bool read =
        single.afterDofColor.Size() == bytes && single.afterMotionBlurColor.Size() == bytes &&
        single.beforeAfterMotionBlur.Size() == bytes &&
        single.temporalAfterMotionBlurColor.Size() == bytes &&
        single.temporalComposed.Size() == bytes && single.temporalHistory.Size() == bytes &&
        single.afterMotionBlurPlaneDepth.Size() == pixels && single.depth.Size() == bytes / 2;
    check(read, "the single sample MSAA scene run reads back its separated translucency");
    if (!read) {
        return;
    }

    rocks::uint32 composeMismatches = 0;
    rocks::uint32 temporalMismatches = 0;
    rocks::uint32 temporalCovered = 0;
    rocks::uint32 interior = 0;
    rocks::uint32 interiorMismatches = 0;
    rocks::uint32 occluded = 0;
    for (rocks::int32 y = 0; y < single.size.y; ++y) {
        for (rocks::int32 x = 0; x < single.size.x; ++x) {
            const rocks::usize pixel = static_cast<rocks::usize>(y) * single.size.x + x;
            const rocks::LinearColor separated = MsaaSceneColor(single.afterMotionBlurColor, pixel);
            composeMismatches +=
                MsaaSceneComposes(MsaaSceneColor(single.beforeAfterMotionBlur, pixel), separated,
                                  MsaaSceneColor(single.color, pixel))
                    ? 0u
                    : 1u;
            const rocks::LinearColor temporal =
                MsaaSceneColor(single.temporalAfterMotionBlurColor, pixel);
            temporalMismatches +=
                MsaaSceneComposes(MsaaSceneColor(single.temporalHistory, pixel), temporal,
                                  MsaaSceneColor(single.temporalComposed, pixel))
                    ? 0u
                    : 1u;
            temporalCovered += MsaaSceneHasTranslucency(temporal) ? 1u : 0u;
            bool inside = true;
            for (rocks::int32 dy = -1; dy <= 1 && inside; ++dy) {
                for (rocks::int32 dx = -1; dx <= 1 && inside; ++dx) {
                    const rocks::int32 nx = x + dx;
                    const rocks::int32 ny = y + dy;
                    inside = nx >= 0 && ny >= 0 && nx < single.size.x && ny < single.size.y &&
                             single.afterMotionBlurPlaneDepth[static_cast<rocks::usize>(ny) *
                                                                  single.size.x +
                                                              nx] > 0.0f;
                }
            }

            if (!inside) {
                continue;
            }

            ++interior;
            // 색은 CPU 값과 대조하지 않는다(안개·AP 포함 — 28.4.2.1절). 대신 emissive (0.1, 0.6,
            // 0.3)의 채널 순서 g > b > r를 본다.
            const bool matches =
                rocks::math::Abs(separated.a - MsaaSceneAfterMotionBlurAlpha) <=
                    MsaaSceneComposeTolerance &&
                rocks::math::Min(separated.r, rocks::math::Min(separated.g, separated.b)) >
                    MsaaSceneTranslucencyEpsilon &&
                separated.g > separated.b && separated.b > separated.r;
            interiorMismatches += matches ? 0u : 1u;
            const double planeDepth = single.afterMotionBlurPlaneDepth[pixel];
            occluded += matches && MsaaSceneFloat(single.depth, pixel) >
                                       planeDepth * MsaaSceneOccludedDepthRatio
                            ? 1u
                            : 0u;
        }
    }

    check(composeMismatches == 0,
          "the non TAA view composes After Motion Blur translucency over the scene color");
    check(interior >= MsaaSceneMinTranslucentPixels && interiorMismatches == 0,
          "the After Motion Blur plane interior has the material separated alpha and color");
    // 장면 깊이를 float로 읽을 때만 가림을 센다(아니면 MSAA 대조도 건너뛴다).
    if (single.floatDepth) {
        check(occluded >= MsaaSceneMinTranslucentEdgePixels,
              "After Motion Blur translucency draws behind opaque geometry (no depth test)");
    }

    check(temporalMismatches == 0 && temporalCovered >= MsaaSceneMinTranslucentPixels,
          "the TAA view composes After Motion Blur translucency over the new history");
    check(single.postComposePasses == 1,
          "only the single sample TAA view composes After Motion Blur translucency after TAA");
    printf("    %s msaa scene after motion blur: %u / %u compose mismatches (scene, TAA), %u TAA "
           "covered, %u interior (%u mismatches, %u occluded), %u post compose passes\n",
           label, composeMismatches, temporalMismatches, temporalCovered, interior,
           interiorMismatches, occluded, single.postComposePasses);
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
                          const rocks::IntVec2& size, rocks::graphics::Backend backend,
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
        // 원본의 형식 그대로 펼친다(OpenGL ES는 xy만 있다).
        const rocks::graphics::PixelFormat velocityFormat =
            rocks::render::RendererSceneVelocityFormatOf(backend);
        const rocks::graphics::PixelFormat formats[MsaaSceneUnpackCount] = {
            rocks::render::RendererSceneColorFormat, rocks::graphics::PixelFormat::R32Float,
            velocityFormat};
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
    // 1표본 실행의 분리 반투명(28.4.2절 RS5c3)이다. MSAA 원본은 읽지 않는다(표본별 합성은 위 색
    // unpack이 본다).
    if (forward.sampleCount == 1) {
        const rocks::render::GraphTexture translucency[MsaaSceneTranslucencyCount] = {
            forward.translucencyAfterDofColor,         forward.translucencyAfterDofModulate,
            forward.translucencyAfterMotionBlurColor,  forward.sceneColorBeforeAfterMotionBlur,
            temporal.translucencyAfterMotionBlurColor, temporal.postTranslucencyComposed};
        for (rocks::uint32 index = 0; index < MsaaSceneTranslucencyCount; ++index) {
            if (translucency[index].IsNull()) {
                printf("    msaa scene: the single sample run has no separated translucency %u\n",
                       index);
                return false;
            }

            textures[MsaaSceneTranslucencyExport + index] = translucency[index];
        }
    }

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
    const rocks::usize translucency =
        out.forwardSamples == 1 ? pixels * 4 * sizeof(rocks::uint16) : 0;
    out.temporalSize = out.size;
    struct Read {
        rocks::Array<rocks::uint8>* bytes;
        rocks::usize size;
    };
    const Read reads[MsaaSceneExportCount] = {
        {&out.color, pixels * 4 * sizeof(rocks::uint16)},
        {&out.depth, pixels * sizeof(float)},
        {&out.velocity, pixels * SceneVelocityPixelBytes(device)},
        {&out.colorSamples, unpacked * 4 * sizeof(rocks::uint16)},
        {&out.depthSamples, unpacked * sizeof(float)},
        {&out.velocitySamples, unpacked * SceneVelocityPixelBytes(device)},
        {&out.temporalHistory, pixels * 4 * sizeof(rocks::uint16)},
        {&out.afterDofColor, translucency},
        {&out.afterDofModulate, translucency},
        {&out.afterMotionBlurColor, translucency},
        {&out.beforeAfterMotionBlur, translucency},
        {&out.temporalAfterMotionBlurColor, translucency},
        {&out.temporalComposed, translucency}};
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

    // 비교는 화면 이동(xy)만 본다.
    const rocks::graphics::PixelFormat velocityFormat =
        rocks::render::RendererSceneVelocityFormatOf(device.Info().backend);
    out.present = KeepVelocityMotion(velocityFormat, out.velocity) &&
                  KeepVelocityMotion(velocityFormat, out.velocitySamples) && out.present;
}

void CheckMsaaScene(const char* label, const MsaaSceneReadback& single,
                    const MsaaSceneReadback& msaa, MsaaSceneCheck check) noexcept {
    check(single.present && msaa.present, "the MSAA scene runs (1 and 4 samples) read back");
    if (!single.present || !msaa.present) {
        return;
    }

    CheckMsaaSceneAfterMotionBlur(label, single, check);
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
    // 분리 반투명(28.4.2절 RS5c3): 깊이가 이어지는데 표본 색이 갈리는 픽셀 가운데 1표본 실행 분리
    // 색이 3 × 3 안에 있는 것(반투명 plane 가장자리 — 표본별 합성)과, 대조한 내부 가운데 AfterDOF
    // plane이 덮은 픽셀이다.
    const rocks::usize translucencyBytes =
        static_cast<rocks::usize>(width) * height * 4 * sizeof(rocks::uint16);
    const bool translucencyRead = single.afterDofColor.Size() == translucencyBytes &&
                                  single.afterDofModulate.Size() == translucencyBytes &&
                                  single.afterMotionBlurColor.Size() == translucencyBytes;
    rocks::uint32 translucentEdgePixels = 0;
    rocks::uint32 afterDofInteriorPixels = 0;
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

            if (kind == MsaaScenePixelKind::Interior && !uniform && translucencyRead &&
                MsaaSceneTranslucentBoundary(single, x, y)) {
                ++translucentEdgePixels;
            } else if (kind == MsaaScenePixelKind::Interior && !uniform) {
                ++creasePixels;
            } else if (kind == MsaaScenePixelKind::Interior) {
                ++interiorPixels;
                afterDofInteriorPixels +=
                    translucencyRead && MsaaSceneColor(single.afterDofColor, pixel).a <
                                            1.0 - MsaaSceneTranslucencyEpsilon
                        ? 1u
                        : 0u;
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
    // 분리 반투명(28.4.2절 RS5c3): 표본별 합성이 plane 가장자리 표본을 가르고, 내부 대조가 AfterDOF
    // plane을 덮으며, MSAA TAA view는 AfterMotionBlur를 TAA 앞(장면 색 단계)에서 합성한다.
    check(translucentEdgePixels >= MsaaSceneMinTranslucentEdgePixels,
          "MSAA scene translucent plane edges keep per sample separated composition");
    check(afterDofInteriorPixels >= MsaaSceneMinTranslucentPixels,
          "MSAA scene interior pixels compared with the single sample run cover After DOF planes");
    check(msaa.postComposePasses == 0,
          "the MSAA TAA view composes After Motion Blur translucency before TAA");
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
        "pixels (%u mismatches, worst excess %.3f, %u after DOF), %u translucent edge pixels\n",
        label, samples, depthMismatches, velocityMismatches, colorMismatches,
        static_cast<double>(worstResolve), edgePixels, antiAliasedPixels, worstEdge, creasePixels,
        interiorPixels, interiorMismatches, worstInterior, afterDofInteriorPixels,
        translucentEdgePixels);
    // (g) 프레임 시간(기록만 — 31.9절 RS8b3)이다.
    printf(
        "    %s msaa scene frame ms: 1x lit %.2f, sky+fog %.2f (+%.2f); 4x lit %.2f, sky+fog %.2f "
        "(+%.2f); 4x - 1x lit %.2f\n",
        label, single.litFrameMs, single.skyFogFrameMs, single.skyFogFrameMs - single.litFrameMs,
        msaa.litFrameMs, msaa.skyFogFrameMs, msaa.skyFogFrameMs - msaa.litFrameMs,
        msaa.litFrameMs - single.litFrameMs);
}

} // namespace sandbox
