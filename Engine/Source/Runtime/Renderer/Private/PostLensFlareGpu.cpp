#include <Renderer/PostLensFlareGpu.h>

#include "ComputeParametersPass.h"
#include "PostLensFlarePasses.h"
#include "PostMath.h"
#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/PipelineState.h>
#include <GraphicsTypes/IndexFormat.h>
#include <Platform/Atomics.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderData/PostSettings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostLens.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/LensShaderParameters.shaderparams.h>

// lens flare pass(Docs/Design/Renderer 51.7.4절 PP4b)다.
namespace rocks::render {

namespace {

using post_math::PercentToFraction;
using post_pass::BilinearSampler;
using post_pass::CreateTarget;
using post_pass::GroupsOf;
using post_pass::OpenPass;

TraceScopeName LensFlareBlurPassName("Renderer.LensFlareBlur");
TraceScopeName LensFlareCompositePassName("Renderer.LensFlareComposite");

// 흐린 그림은 화면을 반으로 줄인 것이라 상의 배율은 2, 넓이는 ¼이다(UE GuardBandScale).
constexpr float GuardScale = 2.0f;
constexpr float GuardAreaInverse = 1.0f / (GuardScale * GuardScale);
// texel마다 사각형을 그리는 Rocks가 texel 넷 가운데 하나만 그리는 UE와 평균 밝기를 맞추는
// 배율이다(51.7.4절 이름 있는 차이).
constexpr float QuadShare = 0.25f;
// 보케 폭 안에 들어가는 칸 수의 목표다(51.7.4절 개정 838). 늘리면 결과가 texel마다 그린 것에 더
// 가깝고 채우는 픽셀이 제곱으로 는다.
constexpr float CellsPerBokeh = 12.0f;
// 이보다 작은 배율의 상은 점이라 그리지 않는다.
constexpr float MinFlareScale = 1.0e-4f;
// half의 최댓값이다.
constexpr float MaxHalf = 65504.0f;

graphics::PipelineBindingNames CompositeBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "lensFlareCompositeTarget";
    return names;
}

uint32 ClampedHalfBits(float value) noexcept {
    return platform::PlatformMath::FloatToHalf(math::Clamp(value, -MaxHalf, MaxHalf));
}

// pass 람다가 값으로 잡는 보케 그리기 기록이다.
struct FlareBlurRecord {
    graphics::PipelineHandle pipeline;
    const ShaderResourceMap* map = nullptr;
    const LensFlareBlurParameters* parameters = nullptr;
    LensFlareBlurConstants constants{};
    GraphBuffer indices;
    uint32 instanceCount = 0;
    IntVec2 size;
    uint32* failures = nullptr;
};

void ExecuteFlareBlur(GraphPassContext& pass, const FlareBlurRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(graphics::Viewport{0.0f, 0.0f, static_cast<float>(record.size.x),
                                            static_cast<float>(record.size.y), 0.0f, 1.0f});
    commands.SetScissor(graphics::ScissorRect{0, 0, static_cast<uint32>(record.size.x),
                                              static_cast<uint32>(record.size.y)});
    if (!pass.SetParameters(*record.map, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer lens flare blur could not bind its resources; the "
                                    "view is drawn without lens flares this frame");
        }

        return;
    }

    commands.SetIndexBuffer(pass.Buffer(record.indices), graphics::IndexFormat::UInt16, 0);
    commands.DrawIndexed(post_pass::InstanceIndexCount, record.instanceCount);
}

Result<graphics::PipelineHandle> FindFlareBlurPipeline(PipelineCache& cache, ShaderSet& shaders,
                                                       const PostLensShaders& opened) noexcept {
    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry = opened.lensFlareBlurVertexEntry;
    request.pixelEntry = opened.lensFlareBlur.entry;
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = LensFlareBlurFormat;
    request.state.depthStencil = DepthDisabled();
    SetBlend(request.state, AdditiveBlend());
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(LensFlareBlurConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer lens flare blur pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

// 밝은 texel을 칸으로 묶어 칸마다 보케 하나를 더해 그린다.
Result<GraphTexture> AddFlareBlurPass(RenderGraph& graph, PipelineCache& cache,
                                      const PostSettings& settings, const PostLensInputs& lens,
                                      const LensFlareInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    const PostLensShaders& opened = *lens.shaders;
    PostLensTexture bokeh = lens.lensFlareBokeh;
    if (!bokeh.Present()) {
        auto builtin = AddBuiltinLensFlareBokeh(graph);
        if (!builtin) {
            return ResultType::Failure(builtin.Error());
        }

        bokeh = builtin.Value();
    }

    FlareBlurRecord record;
    auto pipeline = FindFlareBlurPipeline(cache, *lens.shaderSet, opened);
    if (!pipeline) {
        return ResultType::Failure(pipeline.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.sourceSize.x);
    desc.height = static_cast<uint32>(inputs.sourceSize.y);
    desc.format = LensFlareBlurFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, "LensFlareBlur");
    auto indices = post_pass::CreateQuadIndexBuffer(graph, "LensFlareIndices");
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<LensFlareBlurParameters>();
    if (!target || !indices || !failures || parameters == nullptr) {
        return ResultType::Failure(!target     ? target.Error()
                                   : !indices  ? indices.Error()
                                   : !failures ? failures.Error()
                                               : ErrorCode::OutOfMemory);
    }

    parameters->lensFlareBlurInput.texture = inputs.source;
    parameters->lensFlareBokeh.texture = bokeh.texture;
    parameters->lensFlareBokeh.sampler = BilinearSampler(graphics::AddressMode::Clamp);
    record.pipeline = pipeline.Value();
    record.map = opened.lensFlareBlur.map.Get();
    record.parameters = parameters;
    record.constants = MakeLensFlareBlurConstants(settings.lens, inputs.sourceSize, bokeh);
    const IntVec2 cells = LensFlareCellCount(inputs.sourceSize, record.constants.flareBlurSize.z);
    const uint32 quads = static_cast<uint32>(cells.x) * static_cast<uint32>(cells.y);
    record.indices = indices.Value();
    record.instanceCount = (quads + post_pass::QuadsPerInstance - 1) / post_pass::QuadsPerInstance;
    record.size = inputs.sourceSize;
    record.failures = failures.Value();

    GraphPassAccesses accesses(graph);
    GraphColorTarget colorTarget;
    colorTarget.texture = target.Value();
    colorTarget.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
    accesses.ColorTarget(colorTarget)
        .Buffer(indices.Value(), graphics::ResourceAccess::VertexOrIndex);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<LensFlareBlurParameters>(), parameters, record.map);
        !collected) {
        return ResultType::Failure(collected.Error());
    }

    auto added = graph.AddPass(
        LensFlareBlurPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteFlareBlur(pass, record); });
    return added ? ResultType::Success(target.Value()) : ResultType::Failure(added.Error());
}

} // namespace

Result<void> OpenLensFlarePasses(Allocator& allocator, ShaderSet& shaders,
                                 PostLensShaders& out) noexcept {
    auto vertex = shaders.FindEntry(LensFlareBlurVertexType.hash, shader::NoVertexInputType, 0);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto blur = OpenPass(allocator, shaders, LensFlareBlurPixelType, 0,
                         shader::ShaderParameterLayoutOf<LensFlareBlurParameters>(),
                         graphics::PipelineBindingNames(), vertex.Value());
    if (!blur) {
        return Result<void>::Failure(blur.Error());
    }

    auto composite = OpenPass(allocator, shaders, LensFlareCompositeComputeType, 0,
                              shader::ShaderParameterLayoutOf<LensFlareCompositeParameters>(),
                              CompositeBindingNames());
    if (!composite) {
        return Result<void>::Failure(composite.Error());
    }

    out.lensFlareBlurVertexEntry = vertex.Value();
    out.lensFlareBlur = Move(blur.Value());
    out.lensFlareComposite = Move(composite.Value());
    return Result<void>::Success();
}

Result<PostLensTexture> AddBuiltinLensFlareBokeh(RenderGraph& graph) noexcept {
    using ResultType = Result<PostLensTexture>;
    auto pixels = graph.Arena().TryNewArray<uint8>(BuiltinBokehBytes);
    if (!pixels) {
        return ResultType::Failure(pixels.Error());
    }

    (void)MakeBuiltinLensFlareBokeh(pixels.Value());
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(BuiltinBokehSize);
    desc.height = static_cast<uint32>(BuiltinBokehSize);
    desc.mipLevels = BuiltinBokehMips;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "BuiltinLensFlareBokeh");
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    usize offset = 0;
    for (uint32 mip = 0; mip < BuiltinBokehMips; ++mip) {
        const usize side = static_cast<usize>(BuiltinBokehSize) >> mip;
        const usize bytes = side * side * 4;
        if (auto uploaded = graph.UploadTexture(
                texture.Value(), mip, Span<const uint8>(pixels.Value().Data() + offset, bytes));
            !uploaded) {
            return ResultType::Failure(uploaded.Error());
        }

        offset += bytes;
    }

    PostLensTexture result;
    result.texture = texture.Value();
    result.size = IntVec2(BuiltinBokehSize, BuiltinBokehSize);
    result.mips = BuiltinBokehMips;
    return ResultType::Success(result);
}

int32 LensFlareCellSize(float bokehWidth) noexcept {
    return math::Max(static_cast<int32>(bokehWidth / CellsPerBokeh), 1);
}

IntVec2 LensFlareCellCount(IntVec2 size, int32 cellSize) noexcept {
    return IntVec2((size.x + cellSize - 1) / cellSize, (size.y + cellSize - 1) / cellSize);
}

LensFlareBlurConstants MakeLensFlareBlurConstants(const PostLensSettings& lens, IntVec2 size,
                                                  const PostLensTexture& bokeh) noexcept {
    const float kernel = lens.lensFlareBokehSize * PercentToFraction * static_cast<float>(size.x);
    const double texels = static_cast<double>(math::Max(bokeh.size.x, bokeh.size.y)) /
                          math::Max(static_cast<double>(kernel), 1.0);
    LensFlareBlurConstants constants{};
    const int32 cellSize = LensFlareCellSize(kernel);
    constants.flareBlurSize = {size.x, size.y, cellSize, LensFlareCellCount(size, cellSize).x};
    constants.flareBlurShape = {kernel, lens.lensFlareThreshold,
                                QuadShare / math::Max(kernel * kernel, 1.0f),
                                static_cast<float>(NearestMip(texels, bokeh.mips))};
    return constants;
}

LensFlareCompositeConstants MakeLensFlareCompositeConstants(const PostLensSettings& lens,
                                                            float bloomIntensity, IntVec2 size,
                                                            bool hasBloom) noexcept {
    constexpr float PositionScale = static_cast<float>(PostLensSettings::LensFlareCount - 1);
    LensFlareCompositeConstants constants{};
    constants.flareCompositeSize = {size.x, size.y, hasBloom ? 1 : 0, 0};
    const float brightness = lens.lensFlareIntensity * bloomIntensity * GuardAreaInverse;
    constants.flareColor = {lens.lensFlareTint[0] * brightness, lens.lensFlareTint[1] * brightness,
                            lens.lensFlareTint[2] * brightness, 0.0f};
    float inverse[PostLensSettings::LensFlareCount];
    uint32 redGreen[PostLensSettings::LensFlareCount];
    uint32 blue[PostLensSettings::LensFlareCount];
    for (uint32 index = 0; index < PostLensSettings::LensFlareCount; ++index) {
        const LensFlareTint& flare = lens.lensFlareTints[index];
        const float scale = (flare.position * PositionScale - PositionScale * 0.5f) * GuardScale;
        const bool drawn = math::Abs(scale) >= MinFlareScale;
        inverse[index] = drawn ? 1.0f / scale : 1.0f;
        redGreen[index] =
            drawn ? ClampedHalfBits(flare.color[0]) | (ClampedHalfBits(flare.color[1]) << 16u) : 0u;
        blue[index] = drawn ? ClampedHalfBits(flare.color[2]) : 0u;
    }

    constants.flareInverseScales0 = {inverse[0], inverse[1], inverse[2], inverse[3]};
    constants.flareInverseScales1 = {inverse[4], inverse[5], inverse[6], inverse[7]};
    constants.flareTintsRg0 = {redGreen[0], redGreen[1], redGreen[2], redGreen[3]};
    constants.flareTintsRg1 = {redGreen[4], redGreen[5], redGreen[6], redGreen[7]};
    constants.flareTintsB = {blue[0] | (blue[1] << 16u), blue[2] | (blue[3] << 16u),
                             blue[4] | (blue[5] << 16u), blue[6] | (blue[7] << 16u)};
    return constants;
}

Result<LensFlareOutputs> AddLensFlarePasses(RenderGraph& graph, PipelineCache& cache,
                                            const PostSettings& settings,
                                            const PostLensInputs& lens,
                                            const LensFlareInputs& inputs) noexcept {
    using ResultType = Result<LensFlareOutputs>;
    if (lens.shaders == nullptr || !lens.shaders->IsOpen() || lens.shaderSet == nullptr ||
        inputs.source.IsNull() || inputs.sourceSize.x <= 0 || inputs.sourceSize.y <= 0 ||
        inputs.outputSize.x <= 0 || inputs.outputSize.y <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto blur = AddFlareBlurPass(graph, cache, settings, lens, inputs);
    if (!blur) {
        return ResultType::Failure(blur.Error());
    }

    auto target =
        CreateTarget(graph, true, inputs.outputSize, PostBloomFormat, "LensFlareComposite");
    auto* parameters = graph.AllocateParameters<LensFlareCompositeParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    const bool hasBloom = !inputs.bloom.IsNull();
    // bloom이 없으면 셰이더가 읽지 않는 자리다.
    parameters->lensFlareCompositeBloom.texture = hasBloom ? inputs.bloom : inputs.source;
    parameters->lensFlareCompositeBlur.texture = blur.Value();
    parameters->lensFlareCompositeBlur.sampler = BilinearSampler(graphics::AddressMode::Clamp);
    parameters->lensFlareCompositeTarget.view = target.Value().write;
    const LensFlareCompositeConstants constants = MakeLensFlareCompositeConstants(
        settings.lens, settings.bloomIntensity, inputs.outputSize, hasBloom);
    const PostShaderPass& pass = lens.shaders->lensFlareComposite;
    if (auto added = AddComputeParametersPass(graph, cache, *lens.shaderSet, pass.entry, *pass.map,
                                              CompositeBindingNames(), parameters, &constants,
                                              GroupsOf(inputs.outputSize),
                                              LensFlareCompositePassName, "lens flare composite");
        !added) {
        return ResultType::Failure(added.Error());
    }

    LensFlareOutputs outputs;
    outputs.blur = blur.Value();
    outputs.color = target.Value().texture;
    return ResultType::Success(outputs);
}

} // namespace rocks::render
