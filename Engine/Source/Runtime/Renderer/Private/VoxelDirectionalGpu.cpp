#include <Renderer/VoxelConeTracingGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// VoxelConeTracing 6방향 축소 pass다(Docs/Design/Renderer 36.6d절 BW5d — C11 9절, CPU 짝
// BuildVoxelDirectionalReference). 단계 1부터 차례로 단계마다 dispatch 하나를 넣는다. 단계 k는 자기
// 홀짝 텍스처에 쓰고 단계 k − 1(≥ 1)은 다른 텍스처를 읽는다.
namespace rocks::render {

namespace {

TraceScopeName VoxelReduceDirectionalPassName("Renderer.VoxelReduceDirectional");
constexpr uint32 VoxelReduceGroupSide = 4;
constexpr uint32 VoxelReduceLevelFloats = 8;

graphics::PipelineBindingNames VoxelReduceBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "voxelLevels";
    names.writableTextures[0] = "voxelDirectionalTarget";
    return names;
}

struct VoxelReduceRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const VoxelReduceParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    VoxelReduceConstants constants{};
    ComputeGroupCount groups;
    uint32* failures = nullptr;
};

void ExecuteVoxelReduce(GraphPassContext& pass, const VoxelReduceRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    if (!pass.SetParameters(*record.resourceMap, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer voxel directional reduction could not bind its "
                                    "resources; this frame's directional voxel values are "
                                    "undefined");
        }

        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

// 단계 level(≥ 1)의 홀짝 slab 번호다(홀수 단계 (k − 1) ÷ 2, 짝수 단계 k ÷ 2 − 1).
uint32 VoxelDirectionalSlab(uint32 level) noexcept {
    return (level & 1u) != 0 ? (level - 1) / 2 : level / 2 - 1;
}

} // namespace

graphics::TextureDesc VoxelDirectionalDesc(const VoxelConeTracingSettings& settings,
                                           bool odd) noexcept {
    const uint32 size = VoxelDirectionalRegionSize(settings);
    const uint32 slabs =
        odd ? math::Max(1u, settings.levels / 2) : math::Max(1u, (settings.levels - 1) / 2);
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = size;
    desc.height = size;
    desc.depth = size * VoxelDirectionalFaceCount * slabs;
    desc.format = VoxelRadianceFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return desc;
}

Result<void> OpenVoxelReduce(Allocator& allocator, ShaderSet& shaders,
                             VoxelReduceShaders& out) noexcept {
    auto entry =
        shaders.FindEntry(VoxelReduceDirectionalComputeType.hash, shader::NoVertexInputType);
    if (!entry) {
        if (entry.Error() != ErrorCode::NotFound) {
            Log::Error(LogRenderer, "Renderer voxel directional reduction entry failed: {Error}",
                       ErrorCodeName(entry.Error()));
        }

        return Result<void>::Failure(entry.Error());
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<VoxelReduceParameters>(), stages,
        VoxelReduceBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer,
                   "Renderer voxel directional reduction resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    out.entry = entry.Value();
    out.resources = Move(owned.Value());
    return Result<void>::Success();
}

Result<void> AddVoxelReduceDirectionalPasses(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders, const VoxelReduceShaders& opened,
                                             const VoxelReduceInputs& inputs) noexcept {
    const VoxelConeTracingSettings& settings = inputs.settings;
    if (opened.entry == NoShaderSetEntry || inputs.clipmap == nullptr || inputs.opacity.IsNull() ||
        inputs.pageTable.IsNull() || inputs.radiance.IsNull() || inputs.odd.IsNull() ||
        inputs.even.IsNull() || inputs.bindFailures == nullptr || settings.levels < 2) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entry;
    request.state.bindings = VoxelReduceBindingNames();
    request.state.drawConstantBytes = sizeof(VoxelReduceConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer voxel directional reduction pipeline could not be "
                   "created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    const usize levelFloats = static_cast<usize>(settings.levels) * VoxelReduceLevelFloats;
    auto levelValues = graph.Arena().TryNewArray<float>(levelFloats);
    if (!levelValues || !FillVoxelLevelTable(*inputs.clipmap, inputs.camera, levelValues.Value())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    graphics::BufferDesc bufferDesc;
    bufferDesc.size = levelFloats * sizeof(float);
    bufferDesc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(bufferDesc, "VoxelReduceLevels");
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(levelValues.Value().Data()),
                              bufferDesc.size));
        !uploaded) {
        return uploaded;
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::RGBA32Float;
    auto levels = graph.CreateBufferView(buffer.Value(), viewDesc);
    if (!levels) {
        return Result<void>::Failure(levels.Error());
    }

    const uint32 size = VoxelDirectionalRegionSize(settings);
    const int32 pagesToVoxels = static_cast<int32>(VoxelBrickSize);
    const int32 regionVoxelsPerPage = static_cast<int32>(VoxelDirectionalVoxelsPerPage);
    for (uint32 level = 1; level < settings.levels; ++level) {
        const bool odd = (level & 1u) != 0;
        const GraphTexture target = odd ? inputs.odd : inputs.even;
        const GraphTexture lower = odd ? inputs.even : inputs.odd;
        const bool childDirectional = level >= 2;
        graphics::TextureViewDesc writeDesc;
        writeDesc.access = graphics::ViewAccess::ReadWrite;
        auto write = graph.CreateTextureView(target, writeDesc);
        VoxelReduceParameters* parameters = graph.AllocateParameters<VoxelReduceParameters>();
        if (!write || parameters == nullptr) {
            return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
        }

        parameters->voxelBrickAtlasRead.texture = inputs.opacity;
        parameters->voxelPageTable.texture = inputs.pageTable;
        parameters->voxelLevels.view = levels.Value();
        parameters->voxelRadianceRead.texture = inputs.radiance;
        // 단계 1은 아래 방향 값을 읽지 않는다(radiance를 자리로 묶는다).
        parameters->voxelDirectionalRead.texture = childDirectional ? lower : inputs.radiance;
        parameters->voxelDirectionalTarget.view = write.Value();
        GraphPassAccesses accesses(graph);
        accesses.Texture(inputs.opacity, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.pageTable, graphics::ResourceAccess::SrvCompute)
            .BufferView(levels.Value(), graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.radiance, graphics::ResourceAccess::SrvCompute)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        if (childDirectional) {
            accesses.Texture(lower, graphics::ResourceAccess::SrvCompute);
        }

        VoxelReduceRecord record;
        record.resourceMap = opened.resources.Get();
        record.parameters = parameters;
        record.pipeline = pipeline.Value();
        record.failures = inputs.bindFailures;
        const IntVec3 window = inputs.clipmap->WindowOrigin(level - 1);
        const IntVec3 lowerWindow =
            childDirectional ? inputs.clipmap->WindowOrigin(level - 2) : IntVec3(0, 0, 0);
        record.constants.grid = {settings.levels, settings.pagesPerAxis,
                                 settings.brickPoolResolution, size};
        record.constants.level = {level, childDirectional ? 1u : 0u,
                                  childDirectional ? VoxelDirectionalSlab(level - 1) *
                                                         VoxelDirectionalFaceCount * size
                                                   : 0u,
                                  VoxelDirectionalSlab(level) * VoxelDirectionalFaceCount * size};
        record.constants.childOffset = {
            window.x * pagesToVoxels - lowerWindow.x * regionVoxelsPerPage,
            window.y * pagesToVoxels - lowerWindow.y * regionVoxelsPerPage,
            window.z * pagesToVoxels - lowerWindow.z * regionVoxelsPerPage, 0};
        record.groups = ComputeGroupCount{
            (size + VoxelReduceGroupSide - 1) / VoxelReduceGroupSide,
            (size + VoxelReduceGroupSide - 1) / VoxelReduceGroupSide,
            (size * VoxelDirectionalFaceCount + VoxelReduceGroupSide - 1) / VoxelReduceGroupSide};
        if (auto added = graph.AddPass(
                VoxelReduceDirectionalPassName, GraphPassKind::Compute, GraphPassFlags::None,
                accesses,
                [record](GraphPassContext& pass) noexcept { ExecuteVoxelReduce(pass, record); });
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
