#include <Renderer/PostVisualizeColorGradingGpu.h>

#include "ComputeParametersPass.h"
#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/ColorShaderParameters.h>
#include <RendererShaders/ColorShaderParameters.shaderparams.h>
#include <RendererShaders/ColorShaderTypes.h>

// 색 보정 가시화 pass(Docs/Design/Renderer 51.8.7절 PP5b)다.
namespace rocks::render {

namespace {

using post_pass::CreateTarget;
using post_pass::GroupsOf;
using post_pass::OpenPass;

TraceScopeName ClearCountsPassName("Renderer.ColorScopeClear");
TraceScopeName BinPassName("Renderer.ColorScopeBin");
TraceScopeName DrawPassName("Renderer.ColorScopeDraw");

graphics::PipelineBindingNames BinBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableBuffers[0] = "scopeBinCounts";
    return names;
}

graphics::PipelineBindingNames DrawBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "scopeDrawCounts";
    names.writableTextures[0] = "scopeDrawTarget";
    return names;
}

struct CountsBuffer {
    GraphBuffer buffer;
    GraphBufferView read;
    GraphBufferView write;
};

Result<CountsBuffer> CreateCounts(RenderGraph& graph, const ColorScopeLayout& layout) noexcept {
    using ResultType = Result<CountsBuffer>;
    graphics::BufferDesc desc;
    desc.size = layout.BufferWords() * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, "ColorScopeCounts");
    if (!buffer) {
        return ResultType::Failure(buffer.Error());
    }

    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    view.access = graphics::ViewAccess::Read;
    auto read = graph.CreateBufferView(buffer.Value(), view);
    view.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateBufferView(buffer.Value(), view);
    if (!read || !write) {
        return ResultType::Failure(!read ? read.Error() : write.Error());
    }

    return ResultType::Success(CountsBuffer{buffer.Value(), read.Value(), write.Value()});
}

Result<void> AddClearPass(RenderGraph& graph, GraphBufferView counts) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    uint32* const failed = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.BufferView(counts, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        ClearCountsPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [counts, failed](GraphPassContext& pass) noexcept {
            auto cleared = pass.Commands().ClearWritableBufferView(pass.View(counts), 0u);
            if (!cleared && platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer color grading scopes could not be cleared ({Error}); the "
                           "scopes are undefined this frame",
                           ErrorCodeName(cleared.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<void> OpenColorScopes(Allocator& allocator, ShaderSet& shaders,
                             ColorScopeShaders& out) noexcept {
    auto bin = OpenPass(allocator, shaders, VisualizeColorGradingBinComputeType, 0,
                        shader::ShaderParameterLayoutOf<VisualizeColorGradingBinParameters>(),
                        BinBindingNames());
    if (!bin) {
        return Result<void>::Failure(bin.Error());
    }

    auto draw = OpenPass(allocator, shaders, VisualizeColorGradingDrawComputeType, 0,
                         shader::ShaderParameterLayoutOf<VisualizeColorGradingDrawParameters>(),
                         DrawBindingNames());
    if (!draw) {
        return Result<void>::Failure(draw.Error());
    }

    out.shaderSet = &shaders;
    out.bin = Move(bin.Value());
    out.draw = Move(draw.Value());
    return Result<void>::Success();
}

Result<ColorScopeOutputs> AddColorScopePasses(RenderGraph& graph, PipelineCache& cache,
                                              const ColorScopeShaders& opened,
                                              const ColorScopeInputs& inputs) noexcept {
    using ResultType = Result<ColorScopeOutputs>;
    const ColorScopeLayout& layout = inputs.layout;
    const IntVec2 size = layout.viewSize;
    if (!opened.IsOpen() || inputs.color.IsNull() || size.x <= 0 || size.y <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto counts = CreateCounts(graph, layout);
    if (!counts) {
        return ResultType::Failure(counts.Error());
    }

    if (auto cleared = AddClearPass(graph, counts.Value().write); !cleared) {
        return ResultType::Failure(cleared.Error());
    }

    auto* bin = graph.AllocateParameters<VisualizeColorGradingBinParameters>();
    auto* draw = graph.AllocateParameters<VisualizeColorGradingDrawParameters>();
    auto target =
        CreateTarget(graph, true, size, FloatDisplayFormat, "PostVisualizeColorGradingPixels");
    if (!target || bin == nullptr || draw == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    bin->scopeBinColor.texture = inputs.color;
    bin->scopeBinCounts.view = counts.Value().write;
    VisualizeColorGradingBinConstants binConstants{};
    binConstants.scopeBinSizes = {size.x, size.y, layout.paradeColumns, layout.paradeColumnPixels};
    if (auto added = AddComputeParametersPass(
            graph, cache, *opened.shaderSet, opened.bin.entry, *opened.bin.map, BinBindingNames(),
            bin, &binConstants, GroupsOf(size), BinPassName, "color grading scope counting");
        !added) {
        return ResultType::Failure(added.Error());
    }

    draw->scopeDrawColor.texture = inputs.color;
    draw->scopeDrawCounts.view = counts.Value().read;
    draw->scopeDrawTarget.view = target.Value().write;
    VisualizeColorGradingDrawConstants drawConstants{};
    drawConstants.scopeDrawSizes = {size.x, size.y, layout.paradeColumns, ColorScopeLabelWidth};
    drawConstants.scopeDrawParade = {layout.paradeMin.x, layout.paradeMin.y, layout.paradeSize.x,
                                     layout.paradeSize.y};
    drawConstants.scopeDrawVector = {layout.vectorMin.x, layout.vectorMin.y, layout.vectorSize, 0};
    drawConstants.scopeDrawHistogram = {layout.histogramMin.x, layout.histogramMin.y,
                                        layout.histogramSize.x, layout.histogramSize.y};
    if (auto added =
            AddComputeParametersPass(graph, cache, *opened.shaderSet, opened.draw.entry,
                                     *opened.draw.map, DrawBindingNames(), draw, &drawConstants,
                                     GroupsOf(size), DrawPassName, "color grading scope drawing");
        !added) {
        return ResultType::Failure(added.Error());
    }

    ColorScopeOutputs outputs;
    outputs.color = target.Value().texture;
    outputs.counts = counts.Value().buffer;
    return ResultType::Success(outputs);
}

} // namespace rocks::render
