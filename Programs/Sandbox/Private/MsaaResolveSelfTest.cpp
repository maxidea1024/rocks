#include "MsaaResolveSelfTest.h"
#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/ShaderBindings.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/MsaaResolve.h>
#include <Renderer/MsaaResolveGpu.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>
#include <string.h>

// RS8a MSAA resolve·표본 펼치기 self-test다(Docs/Design/Renderer 31.7절).
// 본문은 rocks 안 이름 공간에 둔다(namespace 범위 using 없이 rocks 이름을 쓰고, 다른 Sandbox 파일의
// using namespace rocks 탐색에 들어가지 않는다 — 유니티 묶음 모호성).
namespace rocks::msaa_resolve_self_test {

namespace {

uint32 msaaFailures = 0;
const char* msaaBackendName = "";

void MsaaCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++msaaFailures;
        printf("  [FAIL] %s msaa resolve: %s\n", msaaBackendName, what);
    }
}

// 대상 크기와 resolve 사각형(밖은 clear 값으로 남는지 본다)이다.
// 패턴의 velocity 형식이다. resolve 셰이더는 네 성분을 그대로 옮기므로 xy만 보면 된다(장면 형식은
// 장면 self-test가 본다).
constexpr graphics::PixelFormat PatternVelocityFormat = graphics::PixelFormat::RG16Float;
constexpr int32 PatternWidth = 16;
constexpr int32 PatternHeight = 8;
constexpr IntVec2 ResolveMin(2, 1);
constexpr IntVec2 ResolveSize(12, 6);
// 색 resolve 허용(31.7절 — half 저장 상대 1e-3)이다.
constexpr float ColorRelativeTolerance = 1.0e-3f;
// D24 깊이 양자화 1단계(2^24 − 1)다.
constexpr double Unorm24Step = 1.0 / 16777215.0;
// 패턴 종류 수(MsaaPattern.rsf)와 깊이 분모다.
constexpr uint32 PatternKindCount = 4;
constexpr float PatternDepthDenominator = 128.0f;
// 종류 3에서 같은 최댓값 깊이를 갖는 앞 표본 수다(2x에도 있게 0·1 — 번호가 작은 표본 규칙).
constexpr uint32 PatternTieSampleCount = 2;

TraceScopeName PatternPassName("SelfTest.MsaaPattern");
TraceScopeName DepthCopyPassName("SelfTest.MsaaDepthCopy");
TraceScopeName ColorCopyPassName("SelfTest.MsaaColorCopy");

// 표본 하나의 패턴 값이다(MsaaPattern.rsf PatternPS 거울).
struct PatternSample {
    LinearColor color;
    render::MsaaVelocity velocity;
    float depth = 0.0f;
};

PatternSample MakePatternSample(uint32 x, uint32 y, uint32 sample) noexcept {
    const uint32 base = (x % 8u) + 8u * (y % 8u);
    const uint32 kind = (x + y) % PatternKindCount;
    const uint32 key = kind == 0u ? 0u : sample;
    uint32 depthStep = base + 1u;
    if (kind == 1u) {
        depthStep = (sample & 1u) == 0u ? base + 64u : base + 1u;
    } else if (kind == 2u) {
        depthStep = base + 1u + 16u * sample;
    } else if (kind == 3u) {
        depthStep = sample < PatternTieSampleCount ? base + 40u : base + 2u;
    }

    PatternSample out;
    out.color =
        LinearColor(static_cast<float>(base + 16u * key) / 16.0f,
                    static_cast<float>(63u - base + 8u * key) / 32.0f,
                    static_cast<float>(key * key + 1u) / 4.0f, static_cast<float>(key + 1u) / 8.0f);
    out.velocity.x = (static_cast<float>(base) - 32.0f + 4.0f * static_cast<float>(key)) / 64.0f;
    out.velocity.y = (static_cast<float>(key) - 2.0f) / 32.0f;
    out.depth = static_cast<float>(depthStep) / PatternDepthDenominator;
    return out;
}

float Half(const uint16* texels, usize index) noexcept {
    return platform::PlatformMath::HalfToFloat(texels[index]);
}

bool InsideResolve(int32 x, int32 y) noexcept {
    return x >= ResolveMin.x && y >= ResolveMin.y && x < ResolveMin.x + ResolveSize.x &&
           y < ResolveMin.y + ResolveSize.y;
}

struct MsaaRig {
    MsaaRig(graphics::Device& device, Allocator& allocator) noexcept
        : device(device), allocator(allocator), handles(allocator), pool(allocator, device),
          arena(allocator), cache(allocator, device) {
    }

    graphics::Device& device;
    Allocator& allocator;
    render::RenderHandleTable handles;
    render::GraphResourcePool pool;
    FrameArena arena;
    render::PipelineCache cache;
    // Retire한 handle이다(GPU 완료 뒤 Remove한다).
    Array<render::RenderHandle> removals{allocator};
    uint64 frame = 0;
};

// 그래프 출력 텍스처를 읽어 handle을 회수한다(GPU 완료 뒤).
bool ReadExported(MsaaRig& rig, render::RenderHandle handle, Array<uint8>& out,
                  usize bytes) noexcept {
    auto texture = rig.handles.Texture(handle);
    const bool read =
        texture && out.TryResize(bytes) &&
        rig.device.ReadTexture(texture.Value(), 0, 0, Span<uint8>(out.Data(), bytes)).IsOk();
    auto begun = rig.handles.BeginRetire(handle);
    if (begun) {
        render::ReleaseRetiredResource(rig.device, handle, begun.Value());
        (void)rig.removals.TryPushBack(handle);
    }

    return read;
}

graphics::PixelFormat PickDepthFormat(graphics::Device& device, uint32 samples) noexcept {
    constexpr graphics::PixelFormatCaps Needed =
        graphics::PixelFormatCaps::DepthStencil | graphics::PixelFormatCaps::Sampled;
    for (const graphics::PixelFormat format : render::RendererSceneDepthFormats) {
        if (graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format), Needed) &&
            (device.GetPixelFormatSampleCounts(format) & graphics::SampleCountBit(samples)) != 0) {
            return format;
        }
    }

    return graphics::PixelFormat::Unknown;
}

// 표본 수 하나의 그래프(패턴 → resolve·펼치기 → readback)를 돌려 대조한다. 장치가 그 수를 받지
// 않아 건너뛰면 false다.
bool RunSampleCount(MsaaRig& rig, render::ShaderSet& set, const render::MsaaResolveShaders& opened,
                    uint32 samples) noexcept {
    graphics::Device& device = rig.device;
    const graphics::PixelFormat depthFormat = PickDepthFormat(device, samples);
    const render::MsaaFormatSampleCounts formats[] = {
        {render::RendererSceneColorFormat,
         device.GetPixelFormatSampleCounts(render::RendererSceneColorFormat)},
        {PatternVelocityFormat, device.GetPixelFormatSampleCounts(PatternVelocityFormat)},
        {depthFormat, depthFormat == graphics::PixelFormat::Unknown
                          ? 0u
                          : device.GetPixelFormatSampleCounts(depthFormat)}};
    const render::MsaaSampleCountChoice choice =
        render::ChooseMsaaSampleCount(samples, formats, device.Caps().features.sampleRateShading);
    if (choice.sampleCount != samples) {
        printf("    %s msaa resolve %ux: not supported (%s%s), checks skipped\n", msaaBackendName,
               samples, choice.sampleRateShadingMissing ? "no sample rate shading" : "format ",
               choice.sampleRateShadingMissing ? ""
                                               : graphics::PixelFormatName(choice.limitingFormat));
        return false;
    }

    graphics::PipelineDesc patternDesc;
    patternDesc.colorTargetCount = 2;
    patternDesc.colorFormats[0] = render::RendererSceneColorFormat;
    patternDesc.colorFormats[1] = PatternVelocityFormat;
    render::SetBlend(patternDesc, render::OpaqueBlend());
    patternDesc.raster = render::NoCull();
    patternDesc.depthFormat = depthFormat;
    patternDesc.depthStencil.depthTest = true;
    patternDesc.depthStencil.depthWrite = true;
    patternDesc.depthStencil.depthCompare = graphics::CompareFunction::Always;
    patternDesc.sampleCount = samples;
    auto pattern = ::sandbox::shaders::CreateGraphicsPipeline(
        device, ::sandbox::shaders::FullScreenVS, ::sandbox::shaders::MsaaPatternPS, patternDesc);
    auto copyEntry = set.FindEntry(render::CopyDepthToColorPixelType.hash);
    auto copyRequest = copyEntry
                           ? render::FullscreenPipelineRequest(set, copyEntry.Value(),
                                                               graphics::PixelFormat::R32Float)
                           : Result<render::GraphicsPipelineRequest>::Failure(copyEntry.Error());
    const shader::ShaderBindingLayout* copyLayout =
        copyEntry ? set.BindingLayout(copyEntry.Value()) : nullptr;
    auto copySlot = copyLayout != nullptr
                        ? graphics::FindTextureSlot(*copyLayout, render::CopyDepthSourceName)
                        : Result<uint32>::Failure(ErrorCode::NotFound);
    MsaaCheck(pattern && copyRequest && copySlot,
              "the pattern pipeline and the depth copy shader are ready");
    if (!pattern || !copyRequest || !copySlot) {
        if (!pattern) {
            printf("    device error: %.*s\n", static_cast<int>(device.LastError().ByteCount()),
                   device.LastError().Data());
        } else {
            device.Retire(pattern.Value());
        }

        return true;
    }

    render::RenderHandle exported[6] = {};
    bool ok = true;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &rig.handles;
        graphDesc.pool = &rig.pool;
        graphDesc.arena = &rig.arena;
        graphDesc.frame = ++rig.frame;
        render::RenderGraph graph(graphDesc);
        graphics::TextureDesc desc;
        desc.width = PatternWidth;
        desc.height = PatternHeight;
        desc.usage = graphics::TextureUsage::RenderTarget;
        desc.sampleCount = samples;
        desc.format = render::RendererSceneColorFormat;
        auto color = graph.CreateTexture(desc, "MsaaPatternColor");
        // 색 MSAA 복사본이다(Device::CopyTexture 표본별 복사 — 펼치기는 이것을 읽는다).
        auto colorCopy = graph.CreateTexture(desc, "MsaaPatternColorCopy");
        desc.format = PatternVelocityFormat;
        auto velocity = graph.CreateTexture(desc, "MsaaPatternVelocity");
        desc.format = depthFormat;
        desc.usage = graphics::TextureUsage::DepthStencil;
        auto depth = graph.CreateTexture(desc, "MsaaPatternDepth");
        desc.sampleCount = 1;
        auto depthResolved = graph.CreateTexture(desc, "MsaaResolvedDepth");
        desc.usage = graphics::TextureUsage::RenderTarget;
        desc.format = render::RendererSceneColorFormat;
        auto colorResolved = graph.CreateTexture(desc, "MsaaResolvedColor");
        desc.format = PatternVelocityFormat;
        auto velocityResolved = graph.CreateTexture(desc, "MsaaResolvedVelocity");
        desc.format = graphics::PixelFormat::R32Float;
        auto depthCopy = graph.CreateTexture(desc, "MsaaResolvedDepthCopy");
        ok = color && colorCopy && velocity && depth && depthResolved && colorResolved &&
             velocityResolved && depthCopy;
        if (ok) {
            render::GraphPassAccesses accesses(graph);
            render::GraphColorTarget colorTarget;
            colorTarget.texture = color.Value();
            render::GraphColorTarget velocityTarget;
            velocityTarget.texture = velocity.Value();
            render::GraphDepthTarget depthTarget;
            depthTarget.texture = depth.Value();
            accesses.ColorTarget(colorTarget).ColorTarget(velocityTarget).DepthTarget(depthTarget);
            const graphics::PipelineHandle pipeline = pattern.Value();
            ok = graph
                     .AddPass(PatternPassName, render::GraphPassKind::Raster,
                              render::GraphPassFlags::None, accesses,
                              [pipeline](render::GraphPassContext& pass) noexcept {
                                  pass.Commands().SetPipeline(pipeline);
                                  render::DrawFullscreenTriangle(pass.Commands());
                              })
                     .IsOk();
        }

        // 기록 함수가 복사 결과를 남기는 자리다(그래프 arena — Execute 뒤에 읽는다).
        auto copiedSlot = graph.Arena().TryNew<bool>(false);
        bool* const copied = copiedSlot ? copiedSlot.Value() : nullptr;
        ok = ok && copied != nullptr;
        if (ok) {
            render::GraphPassAccesses accesses(graph);
            const render::GraphTexture from = color.Value();
            const render::GraphTexture to = colorCopy.Value();
            accesses.Texture(from, graphics::ResourceAccess::CopySource)
                .Texture(to, graphics::ResourceAccess::CopyDestination);
            ok = graph
                     .AddPass(ColorCopyPassName, render::GraphPassKind::Copy,
                              render::GraphPassFlags::None, accesses,
                              [from, to, copied](render::GraphPassContext& pass) noexcept {
                                  *copied = pass.Commands()
                                                .CopyTexture(pass.Texture(to), pass.Texture(from))
                                                .IsOk();
                              })
                     .IsOk();
        }

        render::MsaaResolveInputs inputs;
        inputs.sampleCount = samples;
        inputs.viewRectMin = ResolveMin;
        inputs.renderSize = ResolveSize;
        if (ok) {
            inputs.colorSource = color.Value();
            inputs.colorTarget = colorResolved.Value();
            inputs.depthSource = depth.Value();
            inputs.depthTarget = depthResolved.Value();
            inputs.depthFormat = depthFormat;
            inputs.velocitySource = velocity.Value();
            inputs.velocityTarget = velocityResolved.Value();
            ok = render::AddMsaaResolvePasses(graph, rig.cache, set, opened, inputs).IsOk();
            MsaaCheck(ok, "the resolve passes are added");
        }

        render::GraphTexture unpacked[3] = {};
        const render::GraphTexture sources[3] = {ok ? colorCopy.Value() : render::GraphTexture{},
                                                 ok ? velocity.Value() : render::GraphTexture{},
                                                 ok ? depth.Value() : render::GraphTexture{}};
        const graphics::PixelFormat unpackFormats[3] = {render::RendererSceneColorFormat,
                                                        PatternVelocityFormat,
                                                        graphics::PixelFormat::R32Float};
        for (uint32 index = 0; ok && index < 3; ++index) {
            render::MsaaUnpackInputs unpack;
            unpack.source = sources[index];
            unpack.sampleCount = samples;
            unpack.size = IntVec2(PatternWidth, PatternHeight);
            unpack.depth = index == 2;
            unpack.targetFormat = unpackFormats[index];
            auto added = render::AddMsaaUnpackPass(graph, rig.cache, set, opened, unpack);
            ok = added.IsOk();
            unpacked[index] = added ? added.Value() : render::GraphTexture{};
        }

        MsaaCheck(ok, "the unpack passes are added");
        if (ok) {
            render::GraphPassAccesses accesses(graph);
            accesses.Texture(depthResolved.Value(), graphics::ResourceAccess::SrvGraphics);
            render::GraphColorTarget copyTarget;
            copyTarget.texture = depthCopy.Value();
            copyTarget.load = render::GraphLoadAction::DontCare;
            accesses.ColorTarget(copyTarget);
            const render::GraphTexture source = depthResolved.Value();
            const uint32 slot = copySlot.Value();
            ok = graph
                     .AddFullscreenPass(DepthCopyPassName, render::GraphPassFlags::None, accesses,
                                        rig.cache, copyRequest.Value(),
                                        [=](render::GraphPassContext& pass) noexcept {
                                            pass.Commands().SetTexture(graphics::ShaderStage::Pixel,
                                                                       slot, pass.Texture(source));
                                        })
                     .IsOk();
        }

        const render::GraphTexture outputs[6] = {
            unpacked[0],
            unpacked[1],
            unpacked[2],
            ok ? colorResolved.Value() : render::GraphTexture{},
            ok ? velocityResolved.Value() : render::GraphTexture{},
            ok ? depthCopy.Value() : render::GraphTexture{}};
        for (uint32 index = 0; ok && index < 6; ++index) {
            auto handle = graph.ExportTexture(outputs[index]);
            ok = handle.IsOk();
            exported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        MsaaCheck(executed.IsOk(), "the MSAA resolve graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
        MsaaCheck(!ok || (copied != nullptr && *copied),
                  "the MSAA color copies sample by sample (same sample count)");
    }

    MsaaCheck(device.WaitIdle().IsOk(), "the device finishes the MSAA resolve graph");
    device.Retire(pattern.Value());
    const usize unpackedTexels = static_cast<usize>(PatternWidth) * samples * PatternHeight;
    const usize texels = static_cast<usize>(PatternWidth) * PatternHeight;
    Array<uint8> unpackedColor(rig.allocator);
    Array<uint8> unpackedVelocity(rig.allocator);
    Array<uint8> unpackedDepth(rig.allocator);
    Array<uint8> resolvedColor(rig.allocator);
    Array<uint8> resolvedVelocity(rig.allocator);
    Array<uint8> resolvedDepth(rig.allocator);
    Array<uint8>* const reads[6] = {&unpackedColor, &unpackedVelocity, &unpackedDepth,
                                    &resolvedColor, &resolvedVelocity, &resolvedDepth};
    const usize bytes[6] = {unpackedTexels * 8, unpackedTexels * 4, unpackedTexels * 4,
                            texels * 8,         texels * 4,         texels * 4};
    for (uint32 index = 0; index < 6; ++index) {
        if (!exported[index].IsNull()) {
            ok = ReadExported(rig, exported[index], *reads[index], bytes[index]) && ok;
        }
    }

    MsaaCheck(ok, "the MSAA resolve outputs read back");
    if (!ok) {
        return true;
    }

    const auto* unpackedColorHalves = reinterpret_cast<const uint16*>(unpackedColor.Data());
    const auto* unpackedVelocityHalves = reinterpret_cast<const uint16*>(unpackedVelocity.Data());
    const auto* unpackedDepths = reinterpret_cast<const float*>(unpackedDepth.Data());
    const auto* resolvedColorHalves = reinterpret_cast<const uint16*>(resolvedColor.Data());
    const auto* resolvedVelocityHalves = reinterpret_cast<const uint16*>(resolvedVelocity.Data());
    const auto* resolvedDepths = reinterpret_cast<const float*>(resolvedDepth.Data());
    const bool unorm24 = depthFormat == graphics::PixelFormat::D24UnormS8Uint;
    uint32 unpackMismatches = 0;
    uint32 depthMismatches = 0;
    uint32 velocityMismatches = 0;
    uint32 colorMismatches = 0;
    uint32 outsideMismatches = 0;
    uint32 mixedPixels = 0;
    uint32 tiePixels = 0;
    float worstColor = 0.0f;
    // 색 resolve 대상은 그래프 기본 clear(graphics::ClearColor 기본값)로 시작한다.
    const graphics::ClearColor graphClear;
    const LinearColor clearColor(graphClear.r, graphClear.g, graphClear.b, graphClear.a);
    for (int32 y = 0; y < PatternHeight; ++y) {
        for (int32 x = 0; x < PatternWidth; ++x) {
            LinearColor colors[render::RendererMaxMsaaSampleCount];
            render::MsaaVelocity velocities[render::RendererMaxMsaaSampleCount];
            float depths[render::RendererMaxMsaaSampleCount] = {};
            for (uint32 sample = 0; sample < samples; ++sample) {
                const usize at = static_cast<usize>(y) * PatternWidth * samples +
                                 static_cast<usize>(x) * samples + sample;
                colors[sample] = LinearColor(
                    Half(unpackedColorHalves, at * 4), Half(unpackedColorHalves, at * 4 + 1),
                    Half(unpackedColorHalves, at * 4 + 2), Half(unpackedColorHalves, at * 4 + 3));
                velocities[sample].x = Half(unpackedVelocityHalves, at * 2);
                velocities[sample].y = Half(unpackedVelocityHalves, at * 2 + 1);
                depths[sample] = unpackedDepths[at];
                const PatternSample expected =
                    MakePatternSample(static_cast<uint32>(x), static_cast<uint32>(y), sample);
                const bool depthMatches = unorm24 ? math::Abs(static_cast<double>(depths[sample]) -
                                                              expected.depth) <= Unorm24Step
                                                  : depths[sample] == expected.depth;
                if (!(colors[sample] == expected.color) ||
                    velocities[sample].x != expected.velocity.x ||
                    velocities[sample].y != expected.velocity.y || !depthMatches) {
                    ++unpackMismatches;
                }
            }

            const render::MsaaDepthVelocity nearest = render::ResolveMsaaDepthVelocity(
                Span<const float>(depths, samples),
                Span<const render::MsaaVelocity>(velocities, samples));
            const uint32 kind = static_cast<uint32>(x + y) % PatternKindCount;
            mixedPixels += kind != 0 ? 1u : 0u;
            // 같은 최댓값 깊이 표본이 둘 이상이고 velocity가 서로 다른 픽셀이다(펼친 표본으로 센다
            // — 고른 표본 번호가 velocity로 드러난다).
            uint32 nearestSamples = 0;
            bool nearestVelocitiesDiffer = false;
            for (uint32 sample = 0; sample < samples; ++sample) {
                if (depths[sample] == nearest.depth) {
                    nearestVelocitiesDiffer = nearestVelocitiesDiffer ||
                                              velocities[sample].x != nearest.velocity.x ||
                                              velocities[sample].y != nearest.velocity.y;
                    ++nearestSamples;
                }
            }

            tiePixels += nearestSamples > 1 && nearestVelocitiesDiffer ? 1u : 0u;
            const usize pixel = static_cast<usize>(y) * PatternWidth + static_cast<usize>(x);
            const float gpuVelocityX = Half(resolvedVelocityHalves, pixel * 2);
            const float gpuVelocityY = Half(resolvedVelocityHalves, pixel * 2 + 1);
            const LinearColor gpuColor(
                Half(resolvedColorHalves, pixel * 4), Half(resolvedColorHalves, pixel * 4 + 1),
                Half(resolvedColorHalves, pixel * 4 + 2), Half(resolvedColorHalves, pixel * 4 + 3));
            if (!InsideResolve(x, y)) {
                if (resolvedDepths[pixel] != 0.0f || !(gpuColor == clearColor) ||
                    gpuVelocityX != render::RendererVelocityNotWrittenMarker ||
                    gpuVelocityY != 0.0f) {
                    if (outsideMismatches == 0) {
                        printf("    first outside mismatch (%d, %d): depth %g, color %g %g %g %g, "
                               "velocity %g %g\n",
                               x, y, static_cast<double>(resolvedDepths[pixel]),
                               static_cast<double>(gpuColor.r), static_cast<double>(gpuColor.g),
                               static_cast<double>(gpuColor.b), static_cast<double>(gpuColor.a),
                               static_cast<double>(gpuVelocityX),
                               static_cast<double>(gpuVelocityY));
                    }

                    ++outsideMismatches;
                }

                continue;
            }

            depthMismatches += resolvedDepths[pixel] != nearest.depth ? 1u : 0u;
            velocityMismatches +=
                gpuVelocityX != nearest.velocity.x || gpuVelocityY != nearest.velocity.y ? 1u : 0u;
            const LinearColor reference =
                render::ResolveMsaaColor(Span<const LinearColor>(colors, samples));
            const float referenceChannels[4] = {reference.r, reference.g, reference.b, reference.a};
            const float gpuChannels[4] = {gpuColor.r, gpuColor.g, gpuColor.b, gpuColor.a};
            bool colorMatches = true;
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float error = math::Abs(gpuChannels[channel] - referenceChannels[channel]);
                const float scale = math::Max(1.0f, math::Abs(referenceChannels[channel]));
                worstColor = math::Max(worstColor, error / scale);
                colorMatches = colorMatches && error <= ColorRelativeTolerance * scale;
            }

            colorMismatches += colorMatches ? 0u : 1u;
        }
    }

    MsaaCheck(unpackMismatches == 0,
              "unpacked samples (color through the MSAA copy) equal the pattern values");
    MsaaCheck(depthMismatches == 0,
              "resolved depth is the nearest sample of the CPU reference (bit exact)");
    MsaaCheck(velocityMismatches == 0,
              "resolved velocity comes from the nearest depth sample (bit exact)");
    MsaaCheck(colorMismatches == 0,
              "resolved color equals the luminance weighted CPU reference (half 1e-3)");
    MsaaCheck(outsideMismatches == 0, "pixels outside the resolve rectangle keep the clear values");
    MsaaCheck(mixedPixels > 0 && tiePixels > 0,
              "the pattern has mixed pixels and pixels whose nearest depth is shared by samples "
              "with different velocities");
    printf("    %s msaa resolve %ux (%s): unpack %u, depth %u, velocity %u, color %u (worst %.2e), "
           "outside %u mismatches, %u mixed and %u tie pixels\n",
           msaaBackendName, samples, graphics::PixelFormatName(depthFormat), unpackMismatches,
           depthMismatches, velocityMismatches, colorMismatches, static_cast<double>(worstColor),
           outsideMismatches, mixedPixels, tiePixels);
    return true;
}

} // namespace

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    msaaFailures = 0;
    msaaBackendName = name;
    render::ShaderSet* set = ::sandbox::shaders::ActiveSet();
    if (set == nullptr) {
        MsaaCheck(false, "the active engine shader set is ready");
        return msaaFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        MsaaRig rig(device, allocator);
        render::MsaaResolveShaders opened;
        const bool opens = render::OpenMsaaResolve(*set, opened).IsOk();
        MsaaCheck(opens, "the MSAA resolve shaders open in the engine shader set");
        bool ranFour = false;
        if (opens) {
            const uint32 counts[] = {2, 4};
            for (const uint32 samples : counts) {
                const bool ran = RunSampleCount(rig, *set, opened, samples);
                ranFour = ranFour || (ran && samples == 4);
            }
        }

        // 장치 판정: 4를 받는 장치는 4, 1은 늘 1이다(낮추면 Warning — 로그로 남는다). 운영 판정은
        // 이 시험 형식(색·velocity·깊이)에 굴절 형식까지 보므로 굴절 형식만 4표본을 못 하는
        // 장치에서는 이 단언이 실패한다 — 그 차이를 드러내는 것이 의도다(운영 판정을 검증한다).
        const graphics::PixelFormat depthFormat = PickDepthFormat(device, 4);
        const uint32 selected = render::SelectMsaaSampleCount(
            device,
            depthFormat == graphics::PixelFormat::Unknown ? render::RendererSceneDepthFormats[0]
                                                          : depthFormat,
            4);
        MsaaCheck(render::SelectMsaaSampleCount(device, depthFormat, 1) == 1,
                  "one requested sample stays one");
        printf("    %s msaa resolve: render.msaa_count 4 selects %u samples (sample rate shading "
               "%s)\n",
               name, selected, device.Caps().features.sampleRateShading ? "yes" : "no");
        MsaaCheck(!ranFour || selected == 4,
                  "a device that resolves 4x MSAA selects 4 samples for render.msaa_count 4");
        MsaaCheck(device.WaitIdle().IsOk(), "wait idle");
        for (const render::RenderHandle handle : rig.removals) {
            MsaaCheck(rig.handles.Remove(handle).IsOk(),
                      "retired handles are removed after GPU completion");
        }

        MsaaCheck(rig.handles.Count() == 0, "the handle table is empty after the MSAA checks");
    }

    MsaaCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return msaaFailures;
}

} // namespace rocks::msaa_resolve_self_test

namespace sandbox {

rocks::uint32 RunMsaaResolveChecks(const char* name, rocks::graphics::Device& device,
                                   rocks::Allocator& allocator) noexcept {
    return rocks::msaa_resolve_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox
