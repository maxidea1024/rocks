#include <Renderer/DebugPrintGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/PipelineState.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/DebugPrintLayout.h>

#include "ComputeParametersPass.h"

// 셰이더 print pass다(Docs/Design/Renderer 52.12절 TLV7b1).
namespace rocks::render {

namespace {

TraceScopeName DebugPrintClearPassName("Renderer.DebugPrintClear");
TraceScopeName DebugPrintExpandPassName("Renderer.DebugPrintExpand");
TraceScopeName DebugPrintArgsPassName("Renderer.DebugPrintArgs");
TraceScopeName DebugPrintDrawPassName("Renderer.DebugPrintDraw");

// 간접 그리기 셋(선·삼각형·glyph — DebugPrintArgs.rsf 순서)이다.
constexpr uint32 DebugPrintDrawCount = 3;

graphics::PipelineBindingNames DebugPrintWriteNames(const char* writable) noexcept {
    graphics::PipelineBindingNames names;
    names.writableBuffers[0] = writable;
    return names;
}

graphics::PipelineBindingNames DebugPrintArgsNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "printArgsEntries";
    names.writableBuffers[0] = "printArgsTarget";
    return names;
}

graphics::PipelineBindingNames DebugPrintReadNames(const char* entries) noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = entries;
    return names;
}

constexpr char ClearEntriesName[] = "printClearEntries";
constexpr char ExpandEntriesName[] = "printExpandEntries";
constexpr char PrimitiveEntriesName[] = "printEntries";
constexpr char TextEntriesName[] = "printTextEntries";

// pass 람다가 값으로 잡는 그리기 기록이다. 파이프라인은 선·삼각형·글자 순서다.
struct DebugPrintDrawRecord {
    graphics::PipelineHandle pipelines[DebugPrintDrawCount];
    const ShaderResourceMap* primitiveMap = nullptr;
    const ShaderResourceMap* textMap = nullptr;
    const DebugPrintPrimitiveParameters* primitive = nullptr;
    const DebugPrintTextParameters* text = nullptr;
    DebugPrintPrimitiveConstants constants{};
    GraphBuffer arguments;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32* failures = nullptr;
};

void ExecuteDebugPrintDraw(GraphPassContext& pass, const DebugPrintDrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (uint32 index = 0; index < DebugPrintDrawCount; ++index) {
        const bool text = index == DebugPrintDrawCount - 1;
        commands.SetPipeline(record.pipelines[index]);
        commands.SetViewport(record.viewport);
        commands.SetScissor(record.scissor);
        bool bound = false;
        if (text) {
            bound = pass.SetParameters(*record.textMap, record.text).IsOk();
        } else {
            DebugPrintPrimitiveConstants constants = record.constants;
            constants.printDraw.z = static_cast<float>(index == 0 ? DebugPrintPrimitiveLine
                                                                  : DebugPrintPrimitiveTriangle);
            bound = pass.SetParameters(*record.primitiveMap, record.primitive).IsOk() &&
                    commands.SetDrawConstants(graphics::DrawConstantBytes(constants)).IsOk();
        }

        if (!bound) {
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer, "Renderer debug print draw could not bind its resources; "
                                        "the shader print output is not drawn");
            }

            return;
        }

        commands.DrawIndirect(pass.Buffer(record.arguments),
                              index * sizeof(graphics::DrawIndirectArguments));
    }
}

} // namespace

Result<void> OpenDebugPrint(Allocator& allocator, ShaderSet& shaders,
                            DebugPrintShaders& out) noexcept {
    DebugPrintShaders opened;
    struct Entry {
        shader::ShaderTypeName type;
        uint32* entry;
    };
    const Entry entries[] = {{DebugPrintClearComputeType, &opened.clearEntry},
                             {DebugPrintExpandComputeType, &opened.expandEntry},
                             {DebugPrintArgsComputeType, &opened.argsEntry},
                             {DebugPrintPrimitiveVertexType, &opened.primitiveVertexEntry},
                             {DebugPrintPrimitivePixelType, &opened.primitivePixelEntry},
                             {DebugPrintTextVertexType, &opened.textVertexEntry},
                             {DebugPrintTextPixelType, &opened.textPixelEntry}};
    for (const Entry& entry : entries) {
        auto found = shaders.FindEntry(entry.type.hash, shader::NoVertexInputType);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        *entry.entry = found.Value();
    }

    const auto build = [&](const shader::ShaderParameterLayout& layout, uint32 first, uint32 second,
                           const graphics::PipelineBindingNames& names,
                           UniquePtr<ShaderResourceMap>& map) noexcept -> Result<void> {
        const shader::ShaderBindingLayout* stages[] = {
            shaders.BindingLayout(first),
            second != NoShaderSetEntry ? shaders.BindingLayout(second) : nullptr};
        const char* reason = nullptr;
        auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
        if (!built) {
            Log::Error(LogRenderer, "Renderer debug print resource map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        map = Move(owned.Value());
        return Result<void>::Success();
    };
    if (auto built =
            build(shader::ShaderParameterLayoutOf<DebugPrintClearParameters>(), opened.clearEntry,
                  NoShaderSetEntry, DebugPrintWriteNames(ClearEntriesName), opened.clearMap);
        !built) {
        return built;
    }

    if (auto built =
            build(shader::ShaderParameterLayoutOf<DebugPrintExpandParameters>(), opened.expandEntry,
                  NoShaderSetEntry, DebugPrintWriteNames(ExpandEntriesName), opened.expandMap);
        !built) {
        return built;
    }

    if (auto built =
            build(shader::ShaderParameterLayoutOf<DebugPrintArgsParameters>(), opened.argsEntry,
                  NoShaderSetEntry, DebugPrintArgsNames(), opened.argsMap);
        !built) {
        return built;
    }

    if (auto built = build(shader::ShaderParameterLayoutOf<DebugPrintPrimitiveParameters>(),
                           opened.primitiveVertexEntry, opened.primitivePixelEntry,
                           DebugPrintReadNames(PrimitiveEntriesName), opened.primitiveMap);
        !built) {
        return built;
    }

    if (auto built = build(shader::ShaderParameterLayoutOf<DebugPrintTextParameters>(),
                           opened.textVertexEntry, opened.textPixelEntry,
                           DebugPrintReadNames(TextEntriesName), opened.textMap);
        !built) {
        return built;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<DebugPrintBuffers>
AddDebugPrintClearPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const DebugPrintShaders& opened, const DebugPrintSettings& settings,
                       const DebugPrintRequest& request, const IntVec2& outputSize,
                       uint32 maxTexelElements) noexcept {
    using ResultType = Result<DebugPrintBuffers>;
    if (!opened.IsOpen() || outputSize.x <= 0 || outputSize.y <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    DebugPrintBuffers buffers;
    buffers.layout = MakeDebugPrintLayout(settings, request, maxTexelElements);
    buffers.drawOccludedLines = settings.drawOccludedLines;
    graphics::BufferDesc desc;
    desc.size = uint64{buffers.layout.WordCount()} * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    auto entries = graph.CreateBuffer(desc, "DebugPrint.Entries");
    if (!entries) {
        return ResultType::Failure(entries.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.kind = graphics::BufferViewKind::Raw;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateBufferView(entries.Value(), viewDesc);
    viewDesc.access = graphics::ViewAccess::Read;
    auto readRaw = graph.CreateBufferView(entries.Value(), viewDesc);
    graphics::BufferViewDesc typedDesc;
    typedDesc.format = graphics::PixelFormat::R32Uint;
    auto readTyped = graph.CreateBufferView(entries.Value(), typedDesc);
    if (!write || !readRaw || !readTyped) {
        return ResultType::Failure(!write     ? write.Error()
                                   : !readRaw ? readRaw.Error()
                                              : readTyped.Error());
    }

    buffers.entries = entries.Value();
    buffers.write = write.Value();
    buffers.readRaw = readRaw.Value();
    buffers.readTyped = readTyped.Value();

    auto* parameters = graph.AllocateParameters<DebugPrintClearParameters>();
    if (parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    parameters->printClearEntries.view = buffers.write;
    const Vec2 fontSize = DebugPrintFontSize(settings, outputSize);
    const Vec2 fontSpacing = DebugPrintFontSpacing(settings, outputSize);
    DebugPrintClearConstants constants{};
    constants.clearResolution = {static_cast<uint32>(outputSize.x),
                                 static_cast<uint32>(outputSize.y), 0u, 0u};
    constants.clearFont = {fontSize.x, fontSize.y, fontSpacing.x, fontSpacing.y};
    constants.clearLimits = {buffers.layout.maxCharacters, buffers.layout.maxLines,
                             buffers.layout.maxTriangles, buffers.layout.MaxGlyphs()};
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.clearEntry, *opened.clearMap,
            DebugPrintWriteNames(ClearEntriesName), parameters, &constants,
            ComputeGroupCount{1, 1, 1}, DebugPrintClearPassName, "debug print clear");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(buffers);
}

Result<void> AddDebugPrintDrawPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const DebugPrintShaders& opened,
                                     const DebugPrintBuffers& buffers,
                                     const DebugPrintDrawInputs& inputs) noexcept {
    if (!opened.IsOpen() || buffers.IsNull() || inputs.sceneDepth.IsNull() ||
        inputs.swapChain.IsNull() == inputs.outputTexture.IsNull() || inputs.outputSize.x <= 0 ||
        inputs.outputSize.y <= 0 || inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 숫자 펼치기다. 문자 칸이 없으면 dispatch가 비어 pass를 넣지 않는다.
    if (buffers.layout.maxCharacters != 0) {
        auto* expand = graph.AllocateParameters<DebugPrintExpandParameters>();
        if (expand == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        expand->printExpandEntries.view = buffers.write;
        const uint32 groups = (buffers.layout.maxCharacters + DebugPrintExpandGroupSize - 1) /
                              DebugPrintExpandGroupSize;
        if (auto added = AddComputeParametersPass(
                graph, cache, shaders, opened.expandEntry, *opened.expandMap,
                DebugPrintWriteNames(ExpandEntriesName), expand,
                static_cast<const NoComputeRootConstants*>(nullptr),
                ComputeGroupCount{groups, 1, 1}, DebugPrintExpandPassName, "debug print expand");
            !added) {
            return added;
        }
    }

    graphics::BufferDesc argumentsDesc;
    argumentsDesc.size = DebugPrintDrawCount * sizeof(graphics::DrawIndirectArguments);
    argumentsDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                          graphics::BufferUsage::Indirect;
    auto arguments = graph.CreateBuffer(argumentsDesc, "DebugPrint.IndirectArgs");
    if (!arguments) {
        return Result<void>::Failure(arguments.Error());
    }

    graphics::BufferViewDesc argumentsViewDesc;
    argumentsViewDesc.format = graphics::PixelFormat::R32Uint;
    argumentsViewDesc.access = graphics::ViewAccess::ReadWrite;
    auto argumentsWrite = graph.CreateBufferView(arguments.Value(), argumentsViewDesc);
    auto font = AddMiniFontTexture(graph);
    if (!argumentsWrite || !font) {
        return Result<void>::Failure(!argumentsWrite ? argumentsWrite.Error() : font.Error());
    }

    auto* args = graph.AllocateParameters<DebugPrintArgsParameters>();
    auto* primitive = graph.AllocateParameters<DebugPrintPrimitiveParameters>();
    auto* text = graph.AllocateParameters<DebugPrintTextParameters>();
    if (args == nullptr || primitive == nullptr || text == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    args->printArgsEntries.view = buffers.readRaw;
    args->printArgsTarget.view = argumentsWrite.Value();
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.argsEntry, *opened.argsMap, DebugPrintArgsNames(), args,
            static_cast<const NoComputeRootConstants*>(nullptr), ComputeGroupCount{1, 1, 1},
            DebugPrintArgsPassName, "debug print indirect arguments");
        !added) {
        return added;
    }

    primitive->printEntries.view = buffers.readTyped;
    primitive->printSceneDepth.texture = inputs.sceneDepth;
    text->printTextEntries.view = buffers.readTyped;
    text->printTextFont.texture = font.Value();

    DebugPrintDrawRecord record;
    // 색은 미리 곱한 알파로 섞고 대상 알파는 그대로 둔다(UE One·InverseSourceAlpha, Zero·One).
    graphics::ColorTargetBlend blend = PremultipliedAlphaBlend();
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    for (uint32 index = 0; index < DebugPrintDrawCount; ++index) {
        const bool isText = index == DebugPrintDrawCount - 1;
        GraphicsPipelineRequest request;
        request.set = &shaders;
        request.vertexEntry = isText ? opened.textVertexEntry : opened.primitiveVertexEntry;
        request.pixelEntry = isText ? opened.textPixelEntry : opened.primitivePixelEntry;
        request.state.topology = index == 0 ? graphics::PrimitiveTopology::LineList
                                            : graphics::PrimitiveTopology::TriangleList;
        request.state.colorTargetCount = 1;
        request.state.colorFormats[0] = inputs.outputFormat;
        SetBlend(request.state, blend);
        request.state.raster.cullMode = graphics::CullMode::None;
        request.state.drawConstantBytes = isText ? 0 : sizeof(DebugPrintPrimitiveConstants);
        request.state.bindings =
            DebugPrintReadNames(isText ? TextEntriesName : PrimitiveEntriesName);
        auto pipeline = cache.FindOrCreate(request);
        if (!pipeline) {
            Log::Error(LogRenderer,
                       "Renderer debug print draw pipeline could not be created: {Error}",
                       ErrorCodeName(pipeline.Error()));
            return Result<void>::Failure(pipeline.Error());
        }

        record.pipelines[index] = pipeline.Value();
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    record.primitiveMap = opened.primitiveMap.Get();
    record.textMap = opened.textMap.Get();
    record.primitive = primitive;
    record.text = text;
    record.constants.printToClip = inputs.translatedWorldToClip;
    record.constants.printOutputRect = {inputs.outputRectMin.x, inputs.outputRectMin.y,
                                        inputs.outputSize.x, inputs.outputSize.y};
    record.constants.printSceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y,
                                       inputs.renderSize.x, inputs.renderSize.y};
    record.constants.printDraw = {inputs.sceneDepthJitter.x, inputs.sceneDepthJitter.y, 0.0f,
                                  buffers.drawOccludedLines ? 1.0f : 0.0f};
    record.arguments = arguments.Value();
    record.viewport = graphics::Viewport{static_cast<float>(inputs.outputRectMin.x),
                                         static_cast<float>(inputs.outputRectMin.y),
                                         static_cast<float>(inputs.outputSize.x),
                                         static_cast<float>(inputs.outputSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.outputRectMin.x), static_cast<uint32>(inputs.outputRectMin.y),
        static_cast<uint32>(inputs.outputSize.x), static_cast<uint32>(inputs.outputSize.y)};
    record.failures = failures.Value();

    GraphPassAccesses accesses(graph);
    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, GraphLoadAction::Load);
    } else {
        GraphColorTarget color;
        color.texture = inputs.outputTexture;
        color.load = GraphLoadAction::Load;
        accesses.ColorTarget(color);
    }

    // 두 파라미터 구조체가 같은 항목 view를 읽으므로 접근은 손으로 한 번씩 선언한다.
    accesses.BufferView(buffers.readTyped, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.sceneDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(font.Value(), graphics::ResourceAccess::SrvGraphics)
        .Buffer(arguments.Value(), graphics::ResourceAccess::IndirectArgs);
    auto added = graph.AddPass(
        DebugPrintDrawPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteDebugPrintDraw(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
