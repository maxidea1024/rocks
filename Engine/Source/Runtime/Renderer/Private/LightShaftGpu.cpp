#include <Renderer/LightShaftGpu.h>

#include "SlottedComputeGpu.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 광선 축 pass다(Docs/Design/Renderer 40.5g절 LS1b — UE LightShaftRendering.cpp).
namespace rocks::render {

namespace {

TraceScopeName LightShaftDownsamplePassName("Renderer.LightShaftDownsample");
TraceScopeName LightShaftPrefilterPassName("Renderer.LightShaftPrefilter");
TraceScopeName LightShaftBlurPassName("Renderer.LightShaftBlur");
TraceScopeName LightShaftFinishPassName("Renderer.LightShaftFinishOcclusion");
TraceScopeName LightShaftApplyPassName("Renderer.LightShaftBloom");
TraceScopeName LightShaftTemporalPassName("Renderer.LightShaftTemporalAA");

// 결과 형식이다(UE PF_FloatRGB — 형식 넷 렌더 타깃이 보장되는 RGBA16Float, 40.5g절 주의).
constexpr graphics::PixelFormat LightShaftFormat = graphics::PixelFormat::RGBA16Float;
// 1×1 흰색 texel(half 1.0 = 0x3C00 넷)이다.
constexpr uint16 LightShaftHalfOne = 0x3C00;
// TAA 셰이더 cut 표지 bit(PostTemporalAAConstants::history.w — Upscaler와 같은 값)다.
constexpr uint32 LightShaftTemporalFlagCut = 1;

// pass 람다가 값으로 잡는 기록이다.
struct LightShaftRecord {
    explicit LightShaftRecord(const SharedConstantBindings& source) noexcept : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const LightShaftPassParameters* parameters = nullptr;
    LightShaftConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    const char* what = nullptr;
    uint32* failures = nullptr;
};

// 한 PS pass의 출력·읽기 자원이다.
struct LightShaftDraw {
    const FullscreenPixelShader* pixel = nullptr;
    const char* what = nullptr;
    TraceScopeName* name = nullptr;
    GraphTexture target;
    // 출력 사각형(픽셀)이다.
    IntVec2 outputMin;
    IntVec2 outputSize;
    bool additive = false;
    GraphTexture sceneDepth;
    GraphTexture sceneColor;
    GraphTexture source;
    float passIndex = 0.0f;
};

LightShaftConstants MakeLightShaftConstants(const LightShaftInputs& inputs) noexcept {
    const LightShaftParameters& p = inputs.parameters;
    const auto f = [](double value) noexcept { return static_cast<float>(value); };
    LightShaftConstants constants{};
    constants.originAndScales = {f(p.blurOrigin.x), f(p.blurOrigin.y),
                                 f(p.inverseOcclusionDepthRange), f(p.bloomScale)};
    constants.aspectRatio = {f(p.aspectRatio.x), f(p.aspectRatio.y), f(p.aspectRatio.z),
                             f(p.aspectRatio.w)};
    constants.uvMinMax = {f(p.uvMinMax.x), f(p.uvMinMax.y), f(p.uvMinMax.z), f(p.uvMinMax.w)};
    constants.bloomTintAndThreshold = {f(p.bloomTint.x), f(p.bloomTint.y), f(p.bloomTint.z),
                                       f(p.bloomThreshold)};
    constants.controls = {f(p.bloomMaxBrightness), f(p.occlusionMaskDarkness),
                          inputs.firstPassDistance, 0.0f};
    constants.sceneRect = {
        static_cast<float>(inputs.viewRectMin.x), static_cast<float>(inputs.viewRectMin.y),
        static_cast<float>(inputs.renderSize.x), static_cast<float>(inputs.renderSize.y)};
    return constants;
}

Result<GraphTexture> CreateLightShaftTarget(RenderGraph& graph, IntVec2 extent,
                                            const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = LightShaftFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    return graph.CreateTexture(desc, name);
}

Result<void> AddLightShaftDraw(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                               const LightShaftShaders& opened, const LightShaftInputs& inputs,
                               const LightShaftDraw& draw) noexcept {
    auto request = FullscreenPipelineRequest(
        shaders, draw.pixel->entry, draw.additive ? RendererSceneColorFormat : LightShaftFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.drawConstantBytes = sizeof(LightShaftConstants);
    if (draw.additive) {
        // 장면 색 rgb에 더한다(UE TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_One>).
        graphics::ColorTargetBlend blend;
        blend.enable = true;
        blend.sourceColor = graphics::BlendFactor::One;
        blend.destinationColor = graphics::BlendFactor::One;
        blend.sourceAlpha = graphics::BlendFactor::Zero;
        blend.destinationAlpha = graphics::BlendFactor::One;
        blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                          graphics::ColorWriteMask::Blue;
        SetBlend(pipeline.state, blend);
    }

    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer light shaft {Pass} pipeline could not be created: {Error}", draw.what,
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    LightShaftPassParameters* parameters = graph.AllocateParameters<LightShaftPassParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphColorTarget color;
    color.texture = draw.target;
    color.load = draw.additive ? GraphLoadAction::Load : GraphLoadAction::DontCare;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color);
    if (!draw.sceneDepth.IsNull()) {
        parameters->sceneDepth.texture = draw.sceneDepth;
        accesses.Texture(draw.sceneDepth, graphics::ResourceAccess::SrvGraphics);
    }

    if (!draw.sceneColor.IsNull()) {
        parameters->sceneColor.texture = draw.sceneColor;
        accesses.Texture(draw.sceneColor, graphics::ResourceAccess::SrvGraphics);
    }

    if (!draw.source.IsNull()) {
        parameters->lightShaftSource.texture = draw.source;
        parameters->lightShaftSource.sampler = SamplerOverride::Of(LightShaftSampler());
        accesses.Texture(draw.source, graphics::ResourceAccess::SrvGraphics);
    }

    LightShaftRecord record(*inputs.bindings);
    record.slotMap = draw.pixel->slotMap;
    record.resourceMap = draw.pixel->resourceMap.Get();
    record.parameters = parameters;
    record.constants = MakeLightShaftConstants(inputs);
    record.constants.controls.w = draw.passIndex;
    record.constants.outputRect = {
        static_cast<float>(draw.outputMin.x), static_cast<float>(draw.outputMin.y),
        1.0f / static_cast<float>(draw.outputSize.x), 1.0f / static_cast<float>(draw.outputSize.y)};
    record.viewport = graphics::Viewport{static_cast<float>(draw.outputMin.x),
                                         static_cast<float>(draw.outputMin.y),
                                         static_cast<float>(draw.outputSize.x),
                                         static_cast<float>(draw.outputSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(draw.outputMin.x), static_cast<uint32>(draw.outputMin.y),
        static_cast<uint32>(draw.outputSize.x), static_cast<uint32>(draw.outputSize.y)};
    record.pipeline = handle.Value();
    record.what = draw.what;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        *draw.name, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            const bool constants =
                commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
            const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                               pass.SetParameters(*record.resourceMap, record.parameters) &&
                               constants;
            if (!bound) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer light shaft {Pass} could not bind its constants or "
                               "resources; the pass draws nothing",
                               record.what);
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

bool LightShaftInputsUsable(const LightShaftShaders& opened, const LightShaftInputs& inputs,
                            bool bloom) noexcept {
    return opened.IsOpen() && inputs.bindings != nullptr && inputs.parameters.visible &&
           inputs.parameters.extent.x > 0 && inputs.parameters.extent.y > 0 &&
           inputs.renderSize.x > 0 && inputs.renderSize.y > 0 && !inputs.sceneDepth.IsNull() &&
           (!bloom || !inputs.sceneColor.IsNull());
}

// 광선 축 TAA다(40.5h절 LS1c — UE AddTemporalAAPass ETAAPassConfig::LightShaft). 다운샘플 결과를
// history와 섞은 새 텍스처(다음 프레임 history)를 돌려준다.
Result<GraphTexture> AddLightShaftTemporal(RenderGraph& graph, const LightShaftInputs& inputs,
                                           GraphTexture source) noexcept {
    const TemporalUpscalerShaders& shaders = *inputs.temporal;
    const IntVec2 extent = inputs.parameters.extent;
    const bool history = !inputs.history.IsNull();
    if (history && (inputs.historySize.x <= 0 || inputs.historySize.y <= 0)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = LightShaftFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto output = graph.CreateTexture(desc, "LightShaftTemporalAA");
    if (!output) {
        return output;
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(output.Value(), writeDesc);
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    // history가 없으면 cut 표지로 현재 값만 쓴다(자리에는 다운샘플 결과를 묶는다 — 읽어도 섞이지
    // 않는다).
    const GraphTexture historyTexture = history ? inputs.history : source;
    const IntVec2 historySize = history ? inputs.historySize : extent;
    PostTemporalAAConstants constants{};
    constants.clipToPrevClip = ToShaderMatrix(history ? inputs.clipToPrevClip : Mat4d::Identity());
    constants.inputRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, inputs.renderSize.x,
                           inputs.renderSize.y};
    constants.extents = {extent.x, extent.y, extent.x, extent.y};
    constants.jitterExposure = {static_cast<float>(inputs.jitter.x),
                                static_cast<float>(inputs.jitter.y), 0.0f, 1.0f};
    constants.history = {static_cast<float>(historySize.x), static_cast<float>(historySize.y), 1.0f,
                         static_cast<float>(history ? 0u : LightShaftTemporalFlagCut)};
    const ComputeGroupCount groups =
        GroupCountFor(desc.width, desc.height, PostTemporalAAGroupSide, PostTemporalAAGroupSide);
    const GraphTextureView target = write.Value();
    const GraphTexture depth = inputs.sceneDepth;
    GraphPassAccesses accesses(graph);
    accesses.Texture(source, graphics::ResourceAccess::SrvCompute)
        .Texture(depth, graphics::ResourceAccess::SrvCompute);
    if (history) {
        accesses.Texture(historyTexture, graphics::ResourceAccess::SrvCompute);
    }

    accesses.TextureView(target, graphics::ResourceAccess::UavCompute);
    auto pass = graph.AddPass(
        LightShaftTemporalPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [shaders, source, depth, historyTexture, target, constants,
         groups](GraphPassContext& context) noexcept {
            graphics::CommandContext& commands = context.Commands();
            commands.SetPipeline(shaders.pipeline.pipeline);
            commands.SetTexture(graphics::ShaderStage::Compute, shaders.sceneColorSlot,
                                context.Texture(source));
            commands.SetTexture(graphics::ShaderStage::Compute, shaders.depthSlot,
                                context.Texture(depth));
            commands.SetTexture(graphics::ShaderStage::Compute, shaders.historySlot,
                                context.Texture(historyTexture));
            commands.SetWritableTexture(shaders.pipeline.writes[0], context.View(target));
            if (!SetSlottedConstants(commands, shaders.pipeline, constants)) {
                Log::Error(LogRenderer, "Renderer light shaft temporal AA constants could not be "
                                        "set; the pass is skipped");
                return;
            }

            commands.Dispatch(groups.x, groups.y, groups.z);
        });
    if (!pass) {
        return Result<GraphTexture>::Failure(pass.Error());
    }

    if (inputs.temporalResult != nullptr) {
        *inputs.temporalResult = output.Value();
    }

    return output;
}

// bloom 다운샘플 결과를 가로·세로로 한 번씩 편다(40.5g절 — 방사 흐림이 texel 하나하나를 화면의 네모
// 격자로 키우지 않게 한다. UE에는 없다).
Result<GraphTexture> AddLightShaftPrefilter(RenderGraph& graph, PipelineCache& cache,
                                            ShaderSet& shaders, const LightShaftShaders& opened,
                                            const LightShaftInputs& inputs,
                                            GraphTexture source) noexcept {
    GraphTexture current = source;
    for (uint32 axis = 0; axis < 2; ++axis) {
        auto target =
            CreateLightShaftTarget(graph, inputs.parameters.extent, "LightShaftPrefilter");
        if (!target) {
            return target;
        }

        LightShaftDraw draw;
        draw.pixel = &opened.prefilter;
        draw.what = "bloom prefilter";
        draw.name = &LightShaftPrefilterPassName;
        draw.target = target.Value();
        draw.outputSize = inputs.parameters.extent;
        draw.source = current;
        draw.passIndex = static_cast<float>(axis);
        if (auto added = AddLightShaftDraw(graph, cache, shaders, opened, inputs, draw); !added) {
            return Result<GraphTexture>::Failure(added.Error());
        }

        current = target.Value();
    }

    return Result<GraphTexture>::Success(current);
}

// 다운샘플 결과를 pass 수만큼 흐린다(UE AddRadialBlurPass).
Result<GraphTexture> AddLightShaftBlur(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const LightShaftShaders& opened,
                                       const LightShaftInputs& inputs,
                                       GraphTexture source) noexcept {
    GraphTexture current = source;
    for (uint32 passIndex = 0; passIndex < inputs.blurPasses; ++passIndex) {
        auto target = CreateLightShaftTarget(graph, inputs.parameters.extent, "LightShaftBlur");
        if (!target) {
            return target;
        }

        LightShaftDraw draw;
        draw.pixel = &opened.blur;
        draw.what = "radial blur";
        draw.name = &LightShaftBlurPassName;
        draw.target = target.Value();
        draw.outputSize = inputs.parameters.extent;
        draw.source = current;
        draw.passIndex = static_cast<float>(passIndex);
        if (auto added = AddLightShaftDraw(graph, cache, shaders, opened, inputs, draw); !added) {
            return Result<GraphTexture>::Failure(added.Error());
        }

        current = target.Value();
    }

    return Result<GraphTexture>::Success(current);
}

Result<void> OpenLightShaftPixel(Allocator& allocator, ShaderSet& shaders,
                                 const SharedConstantSlotTable& slots, uint32 vertexEntry,
                                 shader::ShaderTypeName type, const char* what,
                                 FullscreenPixelShader& out) noexcept {
    auto pixel = shaders.FindEntry(type.hash, shader::NoVertexInputType);
    if (!pixel) {
        Log::Error(LogRenderer,
                   "Renderer light shaft {Pass} shader is not in the engine shader set: {Error}",
                   what, ErrorCodeName(pixel.Error()));
        return Result<void>::Failure(pixel.Error());
    }

    return OpenFullscreenPixelShader(allocator, shaders, slots, vertexEntry, pixel.Value(),
                                     shader::ShaderParameterLayoutOf<LightShaftPassParameters>(),
                                     graphics::PipelineBindingNames{}, what, out);
}

} // namespace

graphics::SamplerDesc LightShaftSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<void> OpenLightShafts(Allocator& allocator, ShaderSet& shaders,
                             const SharedConstantSlotTable& slots,
                             LightShaftShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer light shafts need FullscreenTriangleVertex in the engine shader set: "
                   "{Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    LightShaftShaders opened;
    opened.vertexEntry = vertex.Value();
    struct Entry {
        shader::ShaderTypeName type;
        const char* what;
        FullscreenPixelShader* out;
    };
    const Entry entries[] = {
        {LightShaftDownsampleOcclusionPixelType, "occlusion downsample",
         &opened.downsampleOcclusion},
        {LightShaftDownsampleBloomPixelType, "bloom downsample", &opened.downsampleBloom},
        {LightShaftPrefilterPixelType, "bloom prefilter", &opened.prefilter},
        {LightShaftBlurPixelType, "radial blur", &opened.blur},
        {LightShaftFinishOcclusionPixelType, "occlusion finish", &opened.finishOcclusion},
        {LightShaftApplyPixelType, "bloom apply", &opened.apply}};
    for (const Entry& entry : entries) {
        if (auto built = OpenLightShaftPixel(allocator, shaders, slots, opened.vertexEntry,
                                             entry.type, entry.what, *entry.out);
            !built) {
            return built;
        }
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> CreateLightShaftWhite(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = LightShaftFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "LightShaftOcclusionWhite");
    if (!texture) {
        return texture;
    }

    const uint16 white[4] = {LightShaftHalfOne, LightShaftHalfOne, LightShaftHalfOne,
                             LightShaftHalfOne};
    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(white), sizeof(white)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<GraphTexture> AddLightShaftOcclusionPasses(RenderGraph& graph, PipelineCache& cache,
                                                  ShaderSet& shaders,
                                                  const LightShaftShaders& opened,
                                                  const LightShaftInputs& inputs) noexcept {
    if (!LightShaftInputsUsable(opened, inputs, false)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto downsampled =
        CreateLightShaftTarget(graph, inputs.parameters.extent, "LightShaftDownsample");
    if (!downsampled) {
        return downsampled;
    }

    LightShaftDraw draw;
    draw.pixel = &opened.downsampleOcclusion;
    draw.what = "occlusion downsample";
    draw.name = &LightShaftDownsamplePassName;
    draw.target = downsampled.Value();
    draw.outputSize = inputs.parameters.extent;
    draw.sceneDepth = inputs.sceneDepth;
    if (auto added = AddLightShaftDraw(graph, cache, shaders, opened, inputs, draw); !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    // TAA는 다운샘플 뒤, 흐림 앞이다(UE AddLightShaftSetupPass).
    GraphTexture setup = downsampled.Value();
    if (inputs.temporal != nullptr) {
        auto temporal = AddLightShaftTemporal(graph, inputs, setup);
        if (!temporal) {
            return temporal;
        }

        setup = temporal.Value();
    }

    auto blurred = AddLightShaftBlur(graph, cache, shaders, opened, inputs, setup);
    if (!blurred) {
        return blurred;
    }

    auto finished = CreateLightShaftTarget(graph, inputs.parameters.extent, "LightShaftOcclusion");
    if (!finished) {
        return finished;
    }

    LightShaftDraw finish;
    finish.pixel = &opened.finishOcclusion;
    finish.what = "occlusion finish";
    finish.name = &LightShaftFinishPassName;
    finish.target = finished.Value();
    finish.outputSize = inputs.parameters.extent;
    finish.source = blurred.Value();
    if (auto added = AddLightShaftDraw(graph, cache, shaders, opened, inputs, finish); !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return finished;
}

Result<void> AddLightShaftBloomPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const LightShaftShaders& opened,
                                      const LightShaftInputs& inputs) noexcept {
    if (!LightShaftInputsUsable(opened, inputs, true)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto downsampled =
        CreateLightShaftTarget(graph, inputs.parameters.extent, "LightShaftDownsample");
    if (!downsampled) {
        return Result<void>::Failure(downsampled.Error());
    }

    LightShaftDraw draw;
    draw.pixel = &opened.downsampleBloom;
    draw.what = "bloom downsample";
    draw.name = &LightShaftDownsamplePassName;
    draw.target = downsampled.Value();
    draw.outputSize = inputs.parameters.extent;
    draw.sceneDepth = inputs.sceneDepth;
    draw.sceneColor = inputs.sceneColor;
    if (auto added = AddLightShaftDraw(graph, cache, shaders, opened, inputs, draw); !added) {
        return added;
    }

    auto prefiltered =
        AddLightShaftPrefilter(graph, cache, shaders, opened, inputs, downsampled.Value());
    if (!prefiltered) {
        return Result<void>::Failure(prefiltered.Error());
    }

    GraphTexture setup = prefiltered.Value();
    if (inputs.temporal != nullptr) {
        auto temporal = AddLightShaftTemporal(graph, inputs, setup);
        if (!temporal) {
            return Result<void>::Failure(temporal.Error());
        }

        setup = temporal.Value();
    }

    auto blurred = AddLightShaftBlur(graph, cache, shaders, opened, inputs, setup);
    if (!blurred) {
        return Result<void>::Failure(blurred.Error());
    }

    LightShaftDraw apply;
    apply.pixel = &opened.apply;
    apply.what = "bloom apply";
    apply.name = &LightShaftApplyPassName;
    apply.target = inputs.bloomTarget.IsNull() ? inputs.sceneColor : inputs.bloomTarget;
    apply.outputMin = inputs.viewRectMin;
    apply.outputSize = inputs.renderSize;
    apply.additive = true;
    apply.source = blurred.Value();
    return AddLightShaftDraw(graph, cache, shaders, opened, inputs, apply);
}

} // namespace rocks::render
