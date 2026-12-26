#include "ImageAtomic64SelfTest.h"
#include "SandboxShaders.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/FrameArena.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <stdio.h>

// 본문은 rocks 안 이름 공간에 둔다(유니티 묶음 모호성 — PixelStorageSelfTest.cpp와 같다).
namespace rocks::image_atomic64_self_test {

namespace {

uint32 atomicFailures = 0;
const char* atomicBackendName = "";

void AtomicCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++atomicFailures;
        printf("  [FAIL] %s 64-bit image: %s\n", atomicBackendName, what);
    }
}

// 대상 한 변(ImageAtomic64.rsf의 그룹 크기)과 결과 slice 수(아래 word, 위 word)다.
constexpr uint32 AtomicExtent = 4;
constexpr uint32 AtomicTexels = AtomicExtent * AtomicExtent;
constexpr uint32 AtomicSlices = 2;
// 아래 word의 기준(1000 - 픽셀 번호)이다.
constexpr uint32 LowBase = 1000;

TraceScopeName AtomicClearPass("SelfTest.ImageAtomic64Clear");
TraceScopeName AtomicMarkPass("SelfTest.ImageAtomic64Mark");
TraceScopeName AtomicReadPass("SelfTest.ImageAtomic64Read");

// 쓴 픽셀이 texel에 남긴 픽셀 번호다. (0, 0)에는 모든 픽셀이 쓰므로 번호가 가장 큰 것이 남는다.
uint32 AtomicWinner(uint32 texel) noexcept {
    return texel == 0 ? AtomicTexels - 1 : texel;
}

struct AtomicPipelines {
    graphics::PipelineHandle clear;
    graphics::PipelineHandle mark;
    graphics::PipelineHandle read;
};

bool CreateAtomicPipelines(graphics::Device& device, AtomicPipelines& out) noexcept {
    graphics::ComputePipelineDesc clearDesc;
    clearDesc.bindings.writableTextures[0] = "Values";
    graphics::ComputePipelineDesc readDesc;
    readDesc.bindings.writableTextures[0] = "Words";
    graphics::PipelineDesc markDesc;
    markDesc.colorFormats[0] = graphics::PixelFormat::R8Unorm;
    markDesc.blend[0].writeMask = graphics::ColorWriteMask::None;
    markDesc.bindings.writableTextures[0] = "Values";
    auto clear = ::sandbox::shaders::CreateComputePipeline(
        device, ::sandbox::shaders::ImageAtomic64ClearCS, clearDesc);
    auto mark = ::sandbox::shaders::CreateGraphicsPipeline(device, ::sandbox::shaders::FullScreenVS,
                                                           ::sandbox::shaders::ImageAtomic64MarkPS,
                                                           markDesc);
    auto read = ::sandbox::shaders::CreateComputePipeline(
        device, ::sandbox::shaders::ImageAtomic64ReadCS, readDesc);
    out.clear = clear ? clear.Value() : graphics::PipelineHandle{};
    out.mark = mark ? mark.Value() : graphics::PipelineHandle{};
    out.read = read ? read.Value() : graphics::PipelineHandle{};
    AtomicCheck(clear && mark && read, "the pipelines are created");
    if (!clear || !mark || !read) {
        printf("    device error: %.*s\n", static_cast<int>(device.LastError().ByteCount()),
               device.LastError().Data());
        return false;
    }

    return true;
}

void RetireAtomicPipelines(graphics::Device& device, const AtomicPipelines& pipelines) noexcept {
    for (const graphics::PipelineHandle handle :
         {pipelines.clear, pipelines.mark, pipelines.read}) {
        if (!handle.IsNull()) {
            device.Retire(handle);
        }
    }
}

bool AddAtomicPasses(render::RenderGraph& graph, const AtomicPipelines& pipelines,
                     render::GraphTexture& wordsOut) noexcept {
    graphics::TextureDesc targetDesc;
    targetDesc.width = AtomicExtent;
    targetDesc.height = AtomicExtent;
    targetDesc.format = graphics::PixelFormat::R8Unorm;
    targetDesc.usage = graphics::TextureUsage::RenderTarget;
    graphics::TextureDesc valuesDesc = targetDesc;
    valuesDesc.format = graphics::PixelFormat::R64Uint;
    valuesDesc.usage = graphics::TextureUsage::Storage;
    graphics::TextureDesc wordsDesc = valuesDesc;
    wordsDesc.dimension = graphics::TextureDimension::Texture3D;
    wordsDesc.depth = AtomicSlices;
    wordsDesc.format = graphics::PixelFormat::R32Uint;
    auto target = graph.CreateTexture(targetDesc, "ImageAtomic64Target");
    auto values = graph.CreateTexture(valuesDesc, "ImageAtomic64Values");
    auto words = graph.CreateTexture(wordsDesc, "ImageAtomic64Words");
    if (!target || !values || !words) {
        return false;
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.mipCount = 1;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto valuesWrite = graph.CreateTextureView(values.Value(), writeDesc);
    auto wordsWrite = graph.CreateTextureView(words.Value(), writeDesc);
    if (!valuesWrite || !wordsWrite) {
        return false;
    }

    const render::GraphTextureView valuesView = valuesWrite.Value();
    const render::GraphTextureView wordsView = wordsWrite.Value();
    const render::GraphTexture written = values.Value();
    render::GraphPassAccesses clearAccesses(graph);
    clearAccesses.TextureView(valuesView, graphics::ResourceAccess::UavCompute);
    render::GraphPassAccesses markAccesses(graph);
    markAccesses.TextureView(valuesView, graphics::ResourceAccess::UavGraphics)
        .RenderTarget(target.Value());
    render::GraphPassAccesses readAccesses(graph);
    readAccesses.Texture(written, graphics::ResourceAccess::SrvCompute)
        .TextureView(wordsView, graphics::ResourceAccess::UavCompute);
    const graphics::PipelineHandle clear = pipelines.clear;
    const graphics::PipelineHandle mark = pipelines.mark;
    const graphics::PipelineHandle read = pipelines.read;
    // 텍스처 slot은 형식마다 다르다(Vulkan은 모든 자원이 한 번호를 나눠 쓴다).
    const uint32 writtenSlot =
        ::sandbox::shaders::TextureSlot(::sandbox::shaders::ImageAtomic64ReadCS, "Written");
    wordsOut = words.Value();
    return graph
               .AddPass(AtomicClearPass, render::GraphPassKind::Compute,
                        render::GraphPassFlags::None, clearAccesses,
                        [clear, valuesView](render::GraphPassContext& pass) noexcept {
                            graphics::CommandContext& commands = pass.Commands();
                            commands.SetPipeline(clear);
                            commands.SetWritableTexture(0, pass.View(valuesView));
                            commands.Dispatch(1, 1);
                        })
               .IsOk() &&
           graph
               .AddPass(AtomicMarkPass, render::GraphPassKind::Raster, render::GraphPassFlags::None,
                        markAccesses,
                        [mark, valuesView](render::GraphPassContext& pass) noexcept {
                            graphics::CommandContext& commands = pass.Commands();
                            commands.SetPipeline(mark);
                            commands.SetWritableTexture(0, pass.View(valuesView));
                            render::DrawFullscreenTriangle(commands);
                        })
               .IsOk() &&
           graph
               .AddPass(AtomicReadPass, render::GraphPassKind::Compute,
                        render::GraphPassFlags::None, readAccesses,
                        [read, written, writtenSlot,
                         wordsView](render::GraphPassContext& pass) noexcept {
                            graphics::CommandContext& commands = pass.Commands();
                            commands.SetPipeline(read);
                            commands.SetTexture(graphics::ShaderStage::Compute, writtenSlot,
                                                pass.Texture(written));
                            commands.SetWritableTexture(0, pass.View(wordsView));
                            commands.Dispatch(1, 1);
                        })
               .IsOk();
}

uint32 CountAtomicMismatches(Span<const uint32> words) noexcept {
    uint32 mismatches = 0;
    for (uint32 texel = 0; texel < AtomicTexels; ++texel) {
        const uint32 winner = AtomicWinner(texel);
        const uint32 low = words[texel];
        const uint32 high = words[AtomicTexels + texel];
        if (low == LowBase - winner && high == winner + 1) {
            continue;
        }

        if (mismatches == 0) {
            printf("    first mismatch at texel %u = (%u, %u), expected (%u, %u)\n", texel, high,
                   low, winner + 1, LowBase - winner);
        }

        ++mismatches;
    }

    return mismatches;
}

void RunAtomicMarks(graphics::Device& device, Allocator& allocator) noexcept {
    AtomicPipelines pipelines;
    if (!CreateAtomicPipelines(device, pipelines)) {
        RetireAtomicPipelines(device, pipelines);
        return;
    }

    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::RenderHandle exported;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        render::GraphTexture words;
        const bool added = AddAtomicPasses(graph, pipelines, words);
        auto handle = added ? graph.ExportTexture(words)
                            : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        exported = handle ? handle.Value() : render::RenderHandle{};
        auto executed =
            handle ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        AtomicCheck(executed.IsOk(), "the graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }
    }

    AtomicCheck(device.WaitIdle().IsOk(), "the device finishes the graph");
    constexpr usize WordCount = static_cast<usize>(AtomicTexels) * AtomicSlices;
    Array<uint8> bytes(allocator);
    Array<uint32> values(allocator);
    bool read = false;
    if (!exported.IsNull()) {
        auto texture = handles.Texture(exported);
        read = texture && bytes.TryResize(WordCount * sizeof(uint32)) &&
               values.TryResize(WordCount) &&
               device.ReadTexture(texture.Value(), 0, 0, bytes.View()).IsOk();
        auto begun = handles.BeginRetire(exported);
        if (begun) {
            render::ReleaseRetiredResource(device, exported, begun.Value());
        }
    }

    AtomicCheck(read, "the split words read back");
    if (read) {
        platform::MemoryCopy(values.Data(), bytes.Data(), WordCount * sizeof(uint32));
        const uint32 mismatches = CountAtomicMismatches(values.View());
        AtomicCheck(mismatches == 0, "every texel holds the largest 64-bit value written to it");
        printf("    %s 64-bit image: %u texels, %u mismatches\n", atomicBackendName, AtomicTexels,
               mismatches);
    }

    AtomicCheck(device.WaitIdle().IsOk(), "wait idle");
    if (!exported.IsNull()) {
        AtomicCheck(handles.Remove(exported).IsOk(), "the exported handle is removed");
    }

    RetireAtomicPipelines(device, pipelines);
}

} // namespace

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    atomicFailures = 0;
    atomicBackendName = name;
    const uint64 validationBefore = device.ValidationErrorCount();
    const graphics::Backend backend = device.Info().backend;
    const graphics::DeviceCaps& caps = device.Caps();
    if ((backend != graphics::Backend::D3D12 && backend != graphics::Backend::Vulkan) ||
        !caps.features.atomic64 || !caps.features.pixelStores) {
        printf("    %s 64-bit image: not supported by the device, checks skipped\n", name);
        return atomicFailures;
    }

    const graphics::PixelFormatCaps wanted = graphics::PixelFormatCaps::Sampled |
                                             graphics::PixelFormatCaps::StorageWrite |
                                             graphics::PixelFormatCaps::StorageAtomic;
    const bool usable = graphics::HasPixelFormatCaps(
        device.GetPixelFormatCaps(graphics::PixelFormat::R64Uint), wanted);
    AtomicCheck(usable, "a device with 64-bit atomics samples, writes and updates R64Uint");
    if (usable) {
        RunAtomicMarks(device, allocator);
    }

    AtomicCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return atomicFailures;
}

} // namespace rocks::image_atomic64_self_test

namespace sandbox {

rocks::uint32 RunImageAtomic64Checks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator) noexcept {
    return rocks::image_atomic64_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox
