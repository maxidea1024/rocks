#include <Renderer/AmbientOcclusionGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 화면 AO pass다(Docs/Design/Renderer 30.4절 RS7c1).
namespace rocks::render {

namespace {

TraceScopeName AmbientOcclusionSetupPassName("Renderer.AmbientOcclusionSetup");
TraceScopeName AmbientOcclusionPassName("Renderer.AmbientOcclusion");
// CS 번호(AmbientOcclusionShaders 배열 순)다.
constexpr uint32 SetupIndex = 0;
constexpr uint32 PassIndex = 1;
constexpr shader::ShaderTypeName AmbientOcclusionTypes[AmbientOcclusionShaders::Count] = {
    AmbientOcclusionSetupComputeType, AmbientOcclusionComputeType};
constexpr const char* AmbientOcclusionTargets[AmbientOcclusionShaders::Count] = {
    AmbientOcclusionSetupTargetName, AmbientOcclusionTargetName};
constexpr uint32 AmbientOcclusionConstantBytes[AmbientOcclusionShaders::Count] = {
    sizeof(AmbientOcclusionSetupConstants), sizeof(AmbientOcclusionPassConstants)};
// 무작위 텍스처 texel byte(RG8)다.
constexpr usize RandomTexelBytes = 2;

graphics::PipelineBindingNames AmbientOcclusionBindingNames(uint32 index) noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = AmbientOcclusionTargets[index];
    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct AmbientOcclusionRecord {
    explicit AmbientOcclusionRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const AmbientOcclusionParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    AmbientOcclusionSetupConstants setup{};
    AmbientOcclusionPassConstants pass{};
    bool setupPass = false;
    uint32* failures = nullptr;
};

// 묶고 dispatch한다. 묶기 실패는 그래프마다 Error 한 번이고 그 pass는 아무것도 하지 않는다.
void ExecuteAmbientOcclusion(GraphPassContext& pass,
                             const AmbientOcclusionRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const bool constants =
        (record.setupPass ? commands.SetDrawConstants(graphics::DrawConstantBytes(record.setup))
                          : commands.SetDrawConstants(graphics::DrawConstantBytes(record.pass)))
            .IsOk();
    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters) && constants;
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer ambient occlusion {Pass} could not bind its constants or "
                       "resources; the pass does nothing",
                       record.setupPass ? "setup" : "step");
        }

        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

// 같은 텍스처를 두 번 선언하지 않게 모은다.
struct ReadSet {
    GraphTexture textures[8];
    uint32 count = 0;

    void Add(GraphTexture texture) noexcept {
        if (texture.IsNull()) {
            return;
        }

        for (uint32 index = 0; index < count; ++index) {
            if (textures[index] == texture) {
                return;
            }
        }

        textures[count++] = texture;
    }
};

Result<graphics::PipelineHandle> AmbientOcclusionPipeline(PipelineCache& cache, ShaderSet& shaders,
                                                          const AmbientOcclusionShaders& opened,
                                                          uint32 index) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = AmbientOcclusionBindingNames(index);
    request.state.drawConstantBytes = AmbientOcclusionConstantBytes[index];
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer ambient occlusion {Pass} pipeline could not be created: {Error}",
                   index == SetupIndex ? "setup" : "step", ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

Result<GraphTexture> CreateStorageTexture(RenderGraph& graph, IntVec2 extent,
                                          graphics::PixelFormat format, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

// pass 하나를 넣는다(reads는 읽기 텍스처, target은 쓰기 대상).
Result<void> AddAmbientOcclusionPass(RenderGraph& graph, const AmbientOcclusionShaders& opened,
                                     uint32 index, graphics::PipelineHandle pipeline,
                                     const ReadSet& reads, GraphTexture target,
                                     AmbientOcclusionParameters* parameters,
                                     const AmbientOcclusionRecord& base) noexcept {
    graphics::TextureViewDesc writeDesc;
    writeDesc.mipCount = 1;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(target, writeDesc);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!write || !failures) {
        return Result<void>::Failure(!write ? write.Error() : failures.Error());
    }

    if (index == SetupIndex) {
        parameters->setupTarget.view = write.Value();
    } else {
        parameters->aoTarget.view = write.Value();
    }

    GraphPassAccesses accesses(graph);
    for (uint32 read = 0; read < reads.count; ++read) {
        accesses.Texture(reads.textures[read], graphics::ResourceAccess::SrvCompute);
    }

    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    AmbientOcclusionRecord record = base;
    record.slotMap = opened.slotMaps[index];
    record.resourceMap = opened.resources[index].Get();
    record.parameters = parameters;
    record.pipeline = pipeline;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        index == SetupIndex ? AmbientOcclusionSetupPassName : AmbientOcclusionPassName,
        GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteAmbientOcclusion(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

AmbientOcclusionSetupConstants
ToShader(const AmbientOcclusionSetupParameters& parameters) noexcept {
    AmbientOcclusionSetupConstants constants;
    constants.inputRect = {parameters.inputRectMin.x, parameters.inputRectMin.y,
                           parameters.inputRectSize.x, parameters.inputRectSize.y};
    constants.outputRect = {parameters.outputRectMin.x, parameters.outputRectMin.y,
                            parameters.outputRectSize.x, parameters.outputRectSize.y};
    constants.extents = {parameters.inputExtentInverse.x, parameters.inputExtentInverse.y,
                         parameters.thresholdInverse, 0.0f};
    constants.bufferUv = {parameters.bufferUvMax.x, parameters.bufferUvMax.y, 0.0f, 0.0f};
    return constants;
}

AmbientOcclusionPassConstants ToShader(const AmbientOcclusionPassParameters& parameters) noexcept {
    AmbientOcclusionPassConstants constants;
    constants.params0 = {parameters.power, parameters.bias, parameters.intensity,
                         parameters.fadeMul};
    constants.params1 = {parameters.uvToRandom.x, parameters.uvToRandom.y, parameters.radius,
                         parameters.ratio};
    constants.params2 = {parameters.scaleToFullRes, parameters.depthFar,
                         parameters.scaleRadiusInWorldSpace, parameters.lerpFactor};
    constants.params3 = {parameters.temporalOffset.x, parameters.temporalOffset.y,
                         parameters.fadeAdd, parameters.invTanHalfFov};
    constants.hzbRemap = {parameters.hzbScale.x, parameters.hzbScale.y, parameters.hzbBias.x,
                          parameters.hzbBias.y};
    constants.rect = {parameters.rectMin.x, parameters.rectMin.y, parameters.rectSize.x,
                      parameters.rectSize.y};
    constants.downsampledRect = {parameters.downsampledMin.x, parameters.downsampledMin.y,
                                 parameters.downsampledMax.x, parameters.downsampledMax.y};
    constants.flags = {parameters.shaderQuality, parameters.setupAsInput ? 1u : 0u,
                       parameters.upsample ? 1u : 0u, parameters.depthBounds ? 1u : 0u};
    return constants;
}

// step·final의 dispatch 그룹이다(절대 짝수 좌표에 맞춘 사각형을 덮는다 — quad blur).
ComputeGroupCount PassGroups(const AmbientOcclusionPassParameters& parameters) noexcept {
    const int32 minX = parameters.rectMin.x & ~1;
    const int32 minY = parameters.rectMin.y & ~1;
    const int32 maxX = (parameters.rectMin.x + parameters.rectSize.x + 1) & ~1;
    const int32 maxY = (parameters.rectMin.y + parameters.rectSize.y + 1) & ~1;
    return GroupCountFor(static_cast<uint32>(maxX - minX), static_cast<uint32>(maxY - minY),
                         AmbientOcclusionGroupSide, AmbientOcclusionGroupSide);
}

} // namespace

Result<void> OpenAmbientOcclusion(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  AmbientOcclusionShaders& out) noexcept {
    const char* reason = nullptr;
    for (uint32 index = 0; index < AmbientOcclusionShaders::Count; ++index) {
        auto entry =
            shaders.FindEntry(AmbientOcclusionTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            // 첫 CS부터 없으면 Deferred를 쿠킹하지 않은 집합이다(Deferred 조명과 같이 알린다).
            if (index == SetupIndex && entry.Error() == ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            Log::Error(LogRenderer,
                       "Renderer ambient occlusion needs {Type} in the engine shader set (recook "
                       "the engine shaders): {Error}",
                       AmbientOcclusionTypes[index].name, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer ambient occlusion {Type} shared constant map failed: {Reason}",
                       AmbientOcclusionTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<AmbientOcclusionParameters>(), stages,
            AmbientOcclusionBindingNames(index), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer,
                       "Renderer ambient occlusion {Type} resource map failed: {Reason}",
                       AmbientOcclusionTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        out.entries[index] = entry.Value();
        out.slotMaps[index] = slotMap.Value();
        out.resources[index] = Move(owned.Value());
    }

    return Result<void>::Success();
}

Result<GraphTexture> CreateAmbientOcclusionRandomTexture(RenderGraph& graph,
                                                         Span<const uint8> data) noexcept {
    constexpr usize Bytes = static_cast<usize>(AmbientOcclusionRandomSize) *
                            AmbientOcclusionRandomSize * RandomTexelBytes;
    if (data.Size() < Bytes) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(AmbientOcclusionRandomSize);
    desc.height = static_cast<uint32>(AmbientOcclusionRandomSize);
    desc.format = graphics::PixelFormat::RG8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "AmbientOcclusionRandom");
    if (!texture) {
        return texture;
    }

    if (auto uploaded =
            graph.UploadTexture(texture.Value(), 0, Span<const uint8>(data.Data(), Bytes));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<GraphTexture> CreateAmbientOcclusionWhiteTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "AmbientOcclusionWhite");
    if (!texture) {
        return texture;
    }

    const uint8 white[4] = {255, 255, 255, 255};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(white, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<AmbientOcclusionOutputs>
AddAmbientOcclusionPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const AmbientOcclusionShaders& opened,
                          const AmbientOcclusionInputs& inputs) noexcept {
    const AmbientOcclusionPlan& plan = inputs.plan;
    if (inputs.bindings == nullptr || inputs.post == nullptr || plan.config.levels <= 0 ||
        plan.config.levels > AmbientOcclusionMaxLevels || inputs.white.IsNull() ||
        inputs.randomNormals.IsNull()) {
        Log::Error(LogRenderer, "Renderer ambient occlusion inputs are invalid (bindings, post "
                                "settings, plan levels or fallback textures); no AO is drawn");
        return Result<AmbientOcclusionOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    auto setupPipeline = AmbientOcclusionPipeline(cache, shaders, opened, SetupIndex);
    auto passPipeline = AmbientOcclusionPipeline(cache, shaders, opened, PassIndex);
    if (!setupPipeline || !passPipeline) {
        return Result<AmbientOcclusionOutputs>::Failure(!setupPipeline ? setupPipeline.Error()
                                                                       : passPipeline.Error());
    }

    const PostSettings& post = *inputs.post;
    const uint32 quality = plan.config.shaderQuality;
    AmbientOcclusionOutputs outputs;
    const auto addSetup = [&](uint32 level,
                              const AmbientOcclusionViewport& input) noexcept -> Result<void> {
        const AmbientOcclusionViewport& output = plan.setup[level];
        auto texture =
            CreateStorageTexture(graph, output.extent, graphics::PixelFormat::RGBA16Float,
                                 level == 0 ? "AmbientOcclusionSetup1" : "AmbientOcclusionSetup2");
        AmbientOcclusionParameters* parameters =
            graph.AllocateParameters<AmbientOcclusionParameters>();
        if (!texture || parameters == nullptr) {
            return Result<void>::Failure(!texture ? texture.Error() : ErrorCode::OutOfMemory);
        }

        parameters->sceneDepth.texture = inputs.depth;
        parameters->gbufferA.texture = inputs.gbufferA;
        ReadSet reads;
        reads.Add(inputs.depth);
        reads.Add(inputs.gbufferA);
        AmbientOcclusionRecord record(*inputs.bindings);
        record.setupPass = true;
        const AmbientOcclusionSetupParameters values =
            ComputeAmbientOcclusionSetupParameters(post, input, output, plan.scene);
        record.setup = ToShader(values);
        record.groups = GroupCountFor(static_cast<uint32>(values.outputRectSize.x),
                                      static_cast<uint32>(values.outputRectSize.y),
                                      AmbientOcclusionGroupSide, AmbientOcclusionGroupSide);
        if (auto added = AddAmbientOcclusionPass(graph, opened, SetupIndex, setupPipeline.Value(),
                                                 reads, texture.Value(), parameters, record);
            !added) {
            return added;
        }

        outputs.setup[level] = texture.Value();
        return Result<void>::Success();
    };
    // step·final 하나다. setupInput·normals·downsampled가 null이면 흰 텍스처를 묶는다(셰이더는
    // flags로 읽지 않는다).
    const auto addPass = [&](const AmbientOcclusionViewport& viewport, GraphTexture setupInput,
                             GraphTexture normals, GraphTexture downsampled,
                             const AmbientOcclusionViewport* downsampledViewport, bool setupAsInput,
                             const char* name) noexcept -> Result<GraphTexture> {
        auto texture =
            CreateStorageTexture(graph, viewport.extent, graphics::PixelFormat::RGBA8Unorm, name);
        AmbientOcclusionParameters* parameters =
            graph.AllocateParameters<AmbientOcclusionParameters>();
        if (!texture || parameters == nullptr) {
            return Result<GraphTexture>::Failure(!texture ? texture.Error()
                                                          : ErrorCode::OutOfMemory);
        }

        const GraphTexture setupBound = setupInput.IsNull() ? inputs.white : setupInput;
        const GraphTexture normalsBound = normals.IsNull() ? inputs.white : normals;
        const GraphTexture downsampledBound = downsampled.IsNull() ? inputs.white : downsampled;
        parameters->sceneDepth.texture = inputs.depth;
        parameters->gbufferA.texture = inputs.gbufferA;
        parameters->hzb.texture = inputs.hzbFurthest;
        parameters->setupInput.texture = setupBound;
        parameters->normalsInput.texture = normalsBound;
        parameters->downsampledAo.texture = downsampledBound;
        parameters->randomNormals.texture = inputs.randomNormals;
        ReadSet reads;
        reads.Add(inputs.depth);
        reads.Add(inputs.gbufferA);
        reads.Add(inputs.hzbFurthest);
        reads.Add(setupBound);
        reads.Add(normalsBound);
        reads.Add(downsampledBound);
        reads.Add(inputs.randomNormals);
        AmbientOcclusionRecord record(*inputs.bindings);
        const AmbientOcclusionPassParameters values = ComputeAmbientOcclusionPassParameters(
            post, inputs.view, quality, viewport, plan.scene, downsampledViewport, setupAsInput,
            !setupAsInput && plan.depthBounds);
        record.pass = ToShader(values);
        record.groups = PassGroups(values);
        if (auto added = AddAmbientOcclusionPass(graph, opened, PassIndex, passPipeline.Value(),
                                                 reads, texture.Value(), parameters, record);
            !added) {
            return Result<GraphTexture>::Failure(added.Error());
        }

        return texture;
    };

    if (plan.config.levels >= 2) {
        if (auto added = addSetup(0, plan.scene); !added) {
            return Result<AmbientOcclusionOutputs>::Failure(added.Error());
        }

        if (plan.config.levels >= 3) {
            if (auto added = addSetup(1, plan.setup[0]); !added) {
                return Result<AmbientOcclusionOutputs>::Failure(added.Error());
            }

            auto step = addPass(plan.setup[1], outputs.setup[1], outputs.setup[1], GraphTexture{},
                                nullptr, true, "AmbientOcclusionStep2");
            if (!step) {
                return Result<AmbientOcclusionOutputs>::Failure(step.Error());
            }

            outputs.step[1] = step.Value();
        }

        auto step = addPass(plan.setup[0], outputs.setup[0], outputs.setup[0], outputs.step[1],
                            plan.config.levels >= 3 ? &plan.setup[1] : nullptr, true,
                            "AmbientOcclusionStep1");
        if (!step) {
            return Result<AmbientOcclusionOutputs>::Failure(step.Error());
        }

        outputs.step[0] = step.Value();
    }

    auto final = addPass(plan.scene, GraphTexture{}, outputs.setup[0], outputs.step[0],
                         plan.config.levels >= 2 ? &plan.setup[0] : nullptr, false,
                         "ScreenAmbientOcclusion");
    if (!final) {
        return Result<AmbientOcclusionOutputs>::Failure(final.Error());
    }

    outputs.screen = final.Value();
    return Result<AmbientOcclusionOutputs>::Success(outputs);
}

} // namespace rocks::render
