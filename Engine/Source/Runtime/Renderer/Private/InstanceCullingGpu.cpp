#include <Renderer/InstanceCullingGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

TraceScopeName InstanceCullPassName("Renderer.InstanceOcclusionCull");
TraceScopeName InstanceListSelectPassName("Renderer.InstanceListSelect");
TraceScopeName InstanceListWritePassName("Renderer.InstanceListWrite");
TraceScopeName IndirectArgsBuildPassName("Renderer.IndirectArgsBuild");
// 한 dispatch가 묶는 읽기 버퍼 view 수 상한(파이프라인 이름 slot)이다.
constexpr uint32 MaxCullingReads = 4;

// CS 하나의 dispatch다(pass 람다가 값으로 잡는다).
struct CullingDispatch {
    graphics::PipelineHandle pipeline;
    GraphBufferView reads[MaxCullingReads];
    uint32 readCount = 0;
    GraphBufferView write;
    bool hasTexture = false;
    uint32 textureSlot = 0;
    GraphTextureView texture;
    bool cull = false;
    InstanceCullConstants cullConstants;
    InstanceListConstants listConstants;
    ComputeGroupCount groups;
};

void ExecuteCulling(GraphPassContext& pass, const CullingDispatch& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    for (uint32 index = 0; index < dispatch.readCount; ++index) {
        commands.SetBufferView(index, pass.View(dispatch.reads[index]));
    }

    commands.SetWritableBufferView(0, pass.View(dispatch.write));
    if (dispatch.hasTexture) {
        commands.SetTexture(graphics::ShaderStage::Compute, dispatch.textureSlot,
                            pass.View(dispatch.texture));
    }

    const Result<void> set =
        dispatch.cull
            ? commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.cullConstants))
            : commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.listConstants));
    if (!set) {
        Log::Error(LogRenderer, "Renderer instance culling constants could not be set; the "
                                "dispatch is skipped");
        return;
    }

    commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
}

Result<void> AddCullingDispatch(RenderGraph& graph, TraceScopeName& name,
                                const CullingDispatch& dispatch) noexcept {
    GraphPassAccesses accesses(graph);
    for (uint32 index = 0; index < dispatch.readCount; ++index) {
        accesses.BufferView(dispatch.reads[index], graphics::ResourceAccess::SrvCompute);
    }

    accesses.BufferView(dispatch.write, graphics::ResourceAccess::UavCompute);
    if (dispatch.hasTexture) {
        accesses.TextureView(dispatch.texture, graphics::ResourceAccess::SrvCompute);
    }

    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [dispatch](GraphPassContext& pass) noexcept { ExecuteCulling(pass, dispatch); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<graphics::PipelineHandle> CreateCullingPipeline(ShaderSet& shaders, PipelineCache& cache,
                                                       const shader::ShaderTypeName& type,
                                                       uint32 constantBytes,
                                                       Span<const char* const> reads,
                                                       const char* write) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, 0);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer instance culling shader {Type} is missing from the engine shader "
                   "set: {Error}",
                   type.name, ErrorCodeName(entry.Error()));
        return Result<graphics::PipelineHandle>::Failure(entry.Error());
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry.Value();
    request.state.drawConstantBytes = constantBytes;
    for (usize index = 0; index < reads.Size(); ++index) {
        request.state.bindings.bufferViews[index] = reads[index];
    }

    request.state.bindings.writableBuffers[0] = write;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer instance culling pipeline {Type} could not be created: {Error}",
                   type.name, ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

} // namespace

Result<GraphBufferView> UploadUint4Buffer(RenderGraph& graph,
                                          Span<const shader::ShaderUint4> values,
                                          const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = values.Size() * sizeof(shader::ShaderUint4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Result<GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()), desc.size));
        !uploaded) {
        return Result<GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::RGBA32Uint;
    return graph.CreateBufferView(buffer.Value(), viewDesc);
}

Result<GraphBufferView> UploadFloat4Buffer(RenderGraph& graph,
                                           Span<const shader::ShaderFloat4> values,
                                           const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = values.Size() * sizeof(shader::ShaderFloat4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Result<GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()), desc.size));
        !uploaded) {
        return Result<GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::RGBA32Float;
    return graph.CreateBufferView(buffer.Value(), viewDesc);
}

Result<GraphBufferView> UploadUintBuffer(RenderGraph& graph, Span<const uint32> values,
                                         const char* name) noexcept {
    const uint32 zero = 0;
    const Span<const uint32> upload = values.IsEmpty() ? Span<const uint32>(&zero, 1) : values;
    graphics::BufferDesc desc;
    desc.size = upload.Size() * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Result<GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(upload.Data()), desc.size));
        !uploaded) {
        return Result<GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::R32Uint;
    return graph.CreateBufferView(buffer.Value(), viewDesc);
}

Result<void> PrepareInstanceCullingPipelines(ShaderSet& shaders, PipelineCache& cache,
                                             InstanceCullingPipelines& out) noexcept {
    if (out.ready) {
        return Result<void>::Success();
    }

    auto cullEntry =
        shaders.FindEntry(InstanceOcclusionCullComputeType.hash, shader::NoVertexInputType, 0);
    const shader::ShaderBindingLayout* layout =
        cullEntry ? shaders.BindingLayout(cullEntry.Value()) : nullptr;
    auto hzbSlot = layout != nullptr ? graphics::FindTextureSlot(*layout, InstanceCullHzbName)
                                     : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!hzbSlot) {
        Log::Error(LogRenderer,
                   "Renderer instance culling shader has no HZB texture binding: {Error}",
                   ErrorCodeName(hzbSlot.Error()));
        return Result<void>::Failure(hzbSlot.Error());
    }

    const char* const cullReads[] = {InstanceCullSceneDataName, InstanceCullCandidatesName,
                                     InstanceCullViewName, InstanceCullGroupsName};
    const char* const selectReads[] = {InstanceListCandidatesName, InstanceListFlagsName};
    const char* const writeReads[] = {InstanceListIndicesName, InstanceListBatchStartsName,
                                      InstanceListSelectionName, InstanceListPrefixName};
    const char* const argsReads[] = {IndirectArgsTemplatesName, IndirectArgsSelectionName,
                                     IndirectArgsPrefixName};
    auto cull =
        CreateCullingPipeline(shaders, cache, InstanceOcclusionCullComputeType,
                              sizeof(InstanceCullConstants), cullReads, InstanceCullFlagsName);
    auto select =
        CreateCullingPipeline(shaders, cache, InstanceListSelectComputeType,
                              sizeof(InstanceListConstants), selectReads, InstanceListSelectedName);
    auto write =
        CreateCullingPipeline(shaders, cache, InstanceListWriteComputeType,
                              sizeof(InstanceListConstants), writeReads, InstanceListOutputName);
    auto args =
        CreateCullingPipeline(shaders, cache, IndirectArgsBuildComputeType,
                              sizeof(InstanceListConstants), argsReads, IndirectArgsOutputName);
    if (!cull || !select || !write || !args) {
        return Result<void>::Failure(!cull     ? cull.Error()
                                     : !select ? select.Error()
                                     : !write  ? write.Error()
                                               : args.Error());
    }

    out.cull = cull.Value();
    out.select = select.Value();
    out.write = write.Value();
    out.args = args.Value();
    out.hzbSlot = hzbSlot.Value();
    out.ready = true;
    return Result<void>::Success();
}

Result<void> AddInstanceCullPass(RenderGraph& graph, const InstanceCullingPipelines& pipelines,
                                 const InstanceCullingInputs& inputs, uint32 phase,
                                 Span<const shader::ShaderFloat4> viewRows, GraphTextureView hzb,
                                 InstanceCullConstants constants) noexcept {
    if (inputs.candidateCount == 0) {
        return Result<void>::Success();
    }

    auto view = UploadFloat4Buffer(graph, viewRows, "InstanceCullView");
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    CullingDispatch dispatch;
    dispatch.pipeline = pipelines.cull;
    dispatch.reads[0] = inputs.sceneData;
    dispatch.reads[1] = inputs.cullCandidates;
    dispatch.reads[2] = view.Value();
    dispatch.reads[3] = inputs.instanceGroups;
    dispatch.readCount = 4;
    dispatch.write = inputs.flags.write;
    dispatch.hasTexture = true;
    dispatch.textureSlot = pipelines.hzbSlot;
    dispatch.texture = hzb;
    dispatch.cull = true;
    dispatch.cullConstants = constants;
    dispatch.cullConstants.counts.x = inputs.candidateCount;
    dispatch.cullConstants.counts.y = phase;
    dispatch.groups = WrapGroupCount(GroupsFor(inputs.candidateCount, InstanceCullGroupSize));
    return AddCullingDispatch(graph, InstanceCullPassName, dispatch);
}

Result<InstanceList> AddInstanceListPasses(RenderGraph& graph,
                                           const InstanceCullingPipelines& pipelines,
                                           const LightGridPipelines& scan,
                                           const InstanceCullingInputs& inputs, uint32 mask,
                                           uint32 group, const char* name) noexcept {
    InstanceList out;
    // 항목이 없으면 그릴 것도 없다: 새 버퍼 없이 CPU 목록 view를 그대로 둔다(쓰지 않은 버퍼를 읽는
    // pass를 만들지 않는다).
    if (inputs.entryCount == 0) {
        out.listRead = inputs.indices;
        return Result<InstanceList>::Success(out);
    }

    auto list = CreateUintBuffer(graph, inputs.totalIndices, name);
    if (!list) {
        return Result<InstanceList>::Failure(list.Error());
    }

    out.list = list.Value().buffer;
    out.listRead = list.Value().read;

    InstanceListConstants constants;
    constants.counts = {inputs.entryBegin, inputs.entryCount, mask, group};
    // 1. 선택(0·1).
    auto selected = CreateUintBuffer(graph, inputs.entryCount, "InstanceListSelected");
    if (!selected) {
        return Result<InstanceList>::Failure(selected.Error());
    }

    CullingDispatch select;
    select.pipeline = pipelines.select;
    select.reads[0] = inputs.entryCandidates;
    select.reads[1] = inputs.flags.read;
    select.readCount = 2;
    select.write = selected.Value().write;
    select.listConstants = constants;
    select.groups = WrapGroupCount(GroupsFor(inputs.entryCount, InstanceListGroupSize));
    if (auto added = AddCullingDispatch(graph, InstanceListSelectPassName, select); !added) {
        return Result<InstanceList>::Failure(added.Error());
    }

    // 2. 배타 scan.
    auto prefix =
        AddExclusiveScanPasses(graph, scan, selected.Value().read, inputs.entryCount, name);
    if (!prefix) {
        return Result<InstanceList>::Failure(prefix.Error());
    }

    // 3. 묶음 offset 그대로 쓰기.
    CullingDispatch write;
    write.pipeline = pipelines.write;
    write.reads[0] = inputs.indices;
    write.reads[1] = inputs.batchStarts;
    write.reads[2] = selected.Value().read;
    write.reads[3] = prefix.Value().read;
    write.readCount = 4;
    write.write = list.Value().write;
    write.listConstants = constants;
    write.groups = select.groups;
    if (auto added = AddCullingDispatch(graph, InstanceListWritePassName, write); !added) {
        return Result<InstanceList>::Failure(added.Error());
    }

    out.selection = selected.Value().read;
    out.prefix = prefix.Value().read;
    out.empty = false;
    return Result<InstanceList>::Success(out);
}

Result<GraphBuffer> AddIndirectArgsPass(RenderGraph& graph,
                                        const InstanceCullingPipelines& pipelines,
                                        const InstanceCullingInputs& inputs,
                                        const InstanceList& list,
                                        Span<const uint32> templates) noexcept {
    const uint32 drawCount = static_cast<uint32>(templates.Size() / IndirectArgsTemplateUints);
    // 그리기가 없으면 인자 버퍼도 없다(null — 쓰지 않은 버퍼를 읽는 pass를 만들지 않는다).
    if (drawCount == 0 || list.empty) {
        return Result<GraphBuffer>::Success(GraphBuffer{});
    }

    graphics::BufferDesc argsDesc;
    argsDesc.size = static_cast<uint64>(drawCount) * IndirectArgsUints * sizeof(uint32);
    argsDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                     graphics::BufferUsage::Indirect;
    auto args = graph.CreateBuffer(argsDesc, "IndirectArgs");
    if (!args) {
        return args;
    }

    auto templateView = UploadUintBuffer(graph, templates, "IndirectArgsTemplates");
    graphics::BufferViewDesc argsView;
    argsView.format = graphics::PixelFormat::R32Uint;
    argsView.access = graphics::ViewAccess::ReadWrite;
    auto argsWrite = graph.CreateBufferView(args.Value(), argsView);
    if (!templateView || !argsWrite) {
        return Result<GraphBuffer>::Failure(!templateView ? templateView.Error()
                                                          : argsWrite.Error());
    }

    CullingDispatch build;
    build.pipeline = pipelines.args;
    build.reads[0] = templateView.Value();
    build.reads[1] = list.selection;
    build.reads[2] = list.prefix;
    build.readCount = 3;
    build.write = argsWrite.Value();
    build.listConstants.counts = {inputs.entryBegin, inputs.entryCount, 0u, 0u};
    build.listConstants.draws = {drawCount, 0u, 0u, 0u};
    build.groups = WrapGroupCount(GroupsFor(drawCount, IndirectArgsGroupSize));
    if (auto added = AddCullingDispatch(graph, IndirectArgsBuildPassName, build); !added) {
        return Result<GraphBuffer>::Failure(added.Error());
    }

    return args;
}

} // namespace rocks::render
