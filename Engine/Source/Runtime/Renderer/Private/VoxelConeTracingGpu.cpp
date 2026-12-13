#include <Renderer/VoxelConeTracingGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// VoxelConeTracing voxel화 pass다(Docs/Design/Renderer 36.5절 VC2b).
namespace rocks::render {

namespace {

TraceScopeName VoxelClearBricksPassName("Renderer.VoxelClearBricks");
TraceScopeName VoxelizeOpacityPassName("Renderer.VoxelizeOpacity");

// CS 번호(VoxelizeShaders 배열 순)다.
constexpr uint32 VoxelClearIndex = 0;
constexpr uint32 VoxelOpacityIndex = 1;
static_assert(VoxelOpacityIndex + 1 == VoxelizeShaders::Count, "the opacity CS is the last one");
constexpr shader::ShaderTypeName VoxelizeTypes[VoxelizeShaders::Count] = {
    VoxelClearBrickComputeType, VoxelizeOpacityComputeType};
constexpr const char* VoxelizeLabels[VoxelizeShaders::Count] = {"brick clear", "opacity"};

// 자원 이름(VoxelizeParameters 멤버 — HLSL 이름)이다.
constexpr char VoxelPositionsName[] = "voxelPositions";
constexpr char VoxelIndicesName[] = "voxelIndices";
constexpr char VoxelBrickAtlasName[] = "voxelBrickAtlas";

// clear CS 그룹(4³ 스레드 — brick 16³)과 voxel화 CS 그룹 크기(삼각형 64개)다.
constexpr uint32 VoxelClearGroupsPerAxis = VoxelBrickSize / 4;
constexpr uint32 VoxelizeThreadsPerGroup = 64;
// voxel화 dispatch 하나의 삼각형 상한(그룹 축 한도 × 그룹 크기)이다.
constexpr uint64 VoxelizeTrianglesPerDispatch =
    static_cast<uint64>(MaxWrappedGroupsPerAxis) * VoxelizeThreadsPerGroup;
// 위치 stream 최소 stride(float3)와 index 크기다.
constexpr uint32 VoxelPositionBytes = 12;
constexpr uint32 VoxelIndexBytes16 = 2;
constexpr uint32 VoxelIndexBytes32 = 4;
// 상수의 byte offset은 32 bit다(raw view 주소).
constexpr uint64 VoxelMaxConstantOffset = 0xFFFF'FFFFull;

graphics::PipelineBindingNames VoxelizeBindingNames(uint32 index) noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = VoxelBrickAtlasName;
    if (index == VoxelOpacityIndex) {
        names.bufferViews[0] = VoxelPositionsName;
        names.bufferViews[1] = VoxelIndicesName;
    }

    return names;
}

Result<graphics::PipelineHandle> VoxelizePipeline(PipelineCache& cache, ShaderSet& shaders,
                                                  const VoxelizeShaders& opened,
                                                  uint32 index) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = VoxelizeBindingNames(index);
    request.state.drawConstantBytes = sizeof(VoxelizeConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer voxel {Pass} pipeline could not be created: {Error}",
                   VoxelizeLabels[index], ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

// dispatch 하나다(상수·자원·그룹 수).
struct VoxelizeCommand {
    VoxelizeConstants constants{};
    const VoxelizeParameters* parameters = nullptr;
    ComputeGroupCount groups;
};

// pass 람다가 값으로 잡는 기록이다.
struct VoxelizeRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    graphics::PipelineHandle pipeline;
    const VoxelizeCommand* commands = nullptr;
    usize commandCount = 0;
    uint32 index = VoxelClearIndex;
    uint32* failures = nullptr;
};

// 묶고 dispatch한다. 묶기 실패는 그래프마다 Error 한 번이고 그 dispatch는 건너뛴다.
void ExecuteVoxelize(GraphPassContext& pass, const VoxelizeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    for (usize index = 0; index < record.commandCount; ++index) {
        const VoxelizeCommand& command = record.commands[index];
        const bool bound =
            commands.SetDrawConstants(graphics::DrawConstantBytes(command.constants)).IsOk() &&
            pass.SetParameters(*record.resourceMap, command.parameters).IsOk();
        if (!bound) {
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer voxel {Pass} could not bind its constants or resources; "
                           "those voxel bricks are undefined this frame",
                           VoxelizeLabels[record.index]);
            }

            continue;
        }

        commands.Dispatch(command.groups.x, command.groups.y, command.groups.z);
    }
}

shader::ShaderFloat4 ToShaderFloat4(const Vec4d& row) noexcept {
    return {static_cast<float>(row.x), static_cast<float>(row.y), static_cast<float>(row.z),
            static_cast<float>(row.w)};
}

shader::ShaderUint4 BrickOriginConstant(const IntVec3& origin) noexcept {
    return {static_cast<uint32>(origin.x), static_cast<uint32>(origin.y),
            static_cast<uint32>(origin.z), 0u};
}

// 같은 그래프 버퍼의 raw 읽기 view는 한 pass 안에서 한 번 만든다.
struct VoxelRawView {
    GraphBuffer buffer;
    GraphBufferView view;
};

Result<GraphBufferView> RawViewOnce(RenderGraph& graph, Span<VoxelRawView> views, usize& count,
                                    GraphBuffer buffer) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (views[index].buffer == buffer) {
            return Result<GraphBufferView>::Success(views[index].view);
        }
    }

    graphics::BufferViewDesc desc;
    desc.kind = graphics::BufferViewKind::Raw;
    desc.access = graphics::ViewAccess::Read;
    auto view = graph.CreateBufferView(buffer, desc);
    if (!view) {
        return view;
    }

    // 자리는 호출자가 section마다 둘씩 잡았다.
    views[count++] = VoxelRawView{buffer, view.Value()};
    return view;
}

} // namespace

bool VoxelConeTracingDeviceSupported(const graphics::Device& device) noexcept {
    const graphics::PixelFormatCaps atlas = device.GetPixelFormatCaps(VoxelBrickAtlasFormat);
    const graphics::PixelFormatCaps table = device.GetPixelFormatCaps(VoxelPageTableFormat);
    return device.Caps().features.computeShaders &&
           graphics::HasPixelFormatCaps(atlas, graphics::PixelFormatCaps::Sampled |
                                                   graphics::PixelFormatCaps::StorageWrite) &&
           graphics::HasPixelFormatCaps(table, graphics::PixelFormatCaps::Sampled);
}

graphics::TextureDesc VoxelBrickAtlasDesc(const VoxelConeTracingSettings& settings) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = settings.brickPoolResolution;
    desc.height = settings.brickPoolResolution;
    desc.depth = settings.brickPoolResolution;
    desc.format = VoxelBrickAtlasFormat;
    // Storage는 셰이더 읽기(SRV)도 포함한다(다른 용도 비트와 묶지 않는다).
    desc.usage = graphics::TextureUsage::Storage;
    return desc;
}

graphics::TextureDesc VoxelPageTableDesc(const VoxelConeTracingSettings& settings) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = settings.pagesPerAxis;
    desc.height = settings.pagesPerAxis;
    desc.depth = settings.pagesPerAxis * settings.levels;
    desc.format = VoxelPageTableFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    return desc;
}

Result<void> OpenVoxelize(Allocator& allocator, ShaderSet& shaders, VoxelizeShaders& out) noexcept {
    const char* reason = nullptr;
    for (uint32 index = 0; index < VoxelizeShaders::Count; ++index) {
        auto entry = shaders.FindEntry(VoxelizeTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            if (entry.Error() != ErrorCode::NotFound) {
                Log::Error(LogRenderer, "Renderer voxel {Type} entry failed: {Error}",
                           VoxelizeTypes[index].name, ErrorCodeName(entry.Error()));
            }

            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<VoxelizeParameters>(), stages,
            VoxelizeBindingNames(index), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer, "Renderer voxel {Type} resource map failed: {Reason}",
                       VoxelizeTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        out.entries[index] = entry.Value();
        out.resources[index] = Move(owned.Value());
    }

    return Result<void>::Success();
}

Result<void> AddVoxelClearBricksPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const VoxelizeShaders& opened, GraphTexture atlas,
                                     Span<const IntVec3> brickOrigins,
                                     uint32* bindFailures) noexcept {
    if (opened.entries[VoxelClearIndex] == NoShaderSetEntry || atlas.IsNull() ||
        brickOrigins.IsEmpty() || bindFailures == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = VoxelizePipeline(cache, shaders, opened, VoxelClearIndex);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(atlas, writeDesc);
    VoxelizeParameters* parameters = graph.AllocateParameters<VoxelizeParameters>();
    auto commands = graph.Arena().TryNewArray<VoxelizeCommand>(brickOrigins.Size());
    if (!write || parameters == nullptr || !commands) {
        return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->voxelBrickAtlas.view = write.Value();
    for (usize index = 0; index < brickOrigins.Size(); ++index) {
        VoxelizeCommand& command = commands.Value()[index];
        command.constants.brick = BrickOriginConstant(brickOrigins[index]);
        command.parameters = parameters;
        command.groups = ComputeGroupCount{VoxelClearGroupsPerAxis, VoxelClearGroupsPerAxis,
                                           VoxelClearGroupsPerAxis};
    }

    VoxelizeRecord record;
    record.resourceMap = opened.resources[VoxelClearIndex].Get();
    record.pipeline = pipeline.Value();
    record.commands = commands.Value().Data();
    record.commandCount = brickOrigins.Size();
    record.index = VoxelClearIndex;
    record.failures = bindFailures;
    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        VoxelClearBricksPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVoxelize(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AddVoxelizeOpacityPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const VoxelizeShaders& opened, GraphTexture atlas,
                                    Span<const VoxelizeSection> sections,
                                    uint32* bindFailures) noexcept {
    if (opened.entries[VoxelOpacityIndex] == NoShaderSetEntry || atlas.IsNull() ||
        sections.IsEmpty() || bindFailures == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // dispatch 수(삼각형 상한마다 하나 — 빈 section은 건너뛴다)를 먼저 센다.
    usize commandCount = 0;
    for (const VoxelizeSection& section : sections) {
        if ((section.indexBytes != VoxelIndexBytes16 && section.indexBytes != VoxelIndexBytes32) ||
            section.positionStride < VoxelPositionBytes || section.vertices.IsNull() ||
            section.indices.IsNull() || section.positionOffset > VoxelMaxConstantOffset ||
            section.indexOffset > VoxelMaxConstantOffset) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        commandCount += static_cast<usize>(
            (static_cast<uint64>(section.triangleCount) + VoxelizeTrianglesPerDispatch - 1) /
            VoxelizeTrianglesPerDispatch);
    }

    if (commandCount == 0) {
        return Result<void>::Success();
    }

    auto pipeline = VoxelizePipeline(cache, shaders, opened, VoxelOpacityIndex);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(atlas, writeDesc);
    auto commands = graph.Arena().TryNewArray<VoxelizeCommand>(commandCount);
    auto views = graph.Arena().TryNewArray<VoxelRawView>(sections.Size() * 2);
    if (!write || !commands || !views) {
        return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    usize viewCount = 0;
    usize written = 0;
    for (const VoxelizeSection& section : sections) {
        if (section.triangleCount == 0) {
            continue;
        }

        auto positions = RawViewOnce(graph, views.Value(), viewCount, section.vertices);
        auto indices = RawViewOnce(graph, views.Value(), viewCount, section.indices);
        VoxelizeParameters* parameters = graph.AllocateParameters<VoxelizeParameters>();
        if (!positions || !indices || parameters == nullptr) {
            return Result<void>::Failure(!positions ? positions.Error()
                                         : !indices ? indices.Error()
                                                    : ErrorCode::OutOfMemory);
        }

        accesses.BufferView(positions.Value(), graphics::ResourceAccess::SrvCompute)
            .BufferView(indices.Value(), graphics::ResourceAccess::SrvCompute);
        parameters->voxelPositions.view = positions.Value();
        parameters->voxelIndices.view = indices.Value();
        parameters->voxelBrickAtlas.view = write.Value();
        VoxelizeConstants constants{};
        constants.localToVoxel0 = ToShaderFloat4(section.localToVoxel.rows[0]);
        constants.localToVoxel1 = ToShaderFloat4(section.localToVoxel.rows[1]);
        constants.localToVoxel2 = ToShaderFloat4(section.localToVoxel.rows[2]);
        constants.mesh = {static_cast<uint32>(section.positionOffset), section.positionStride,
                          static_cast<uint32>(section.indexOffset), section.indexBytes};
        constants.brick = BrickOriginConstant(section.brickOrigin);
        for (uint64 first = 0; first < section.triangleCount;
             first += VoxelizeTrianglesPerDispatch) {
            const uint32 count = static_cast<uint32>(
                math::Min(VoxelizeTrianglesPerDispatch, section.triangleCount - first));
            VoxelizeCommand& command = commands.Value()[written++];
            command.constants = constants;
            command.constants.range = {section.firstIndex + static_cast<uint32>(first * 3), count,
                                       0u, 0u};
            command.parameters = parameters;
            command.groups = ComputeGroupCount{
                (count + VoxelizeThreadsPerGroup - 1) / VoxelizeThreadsPerGroup, 1u, 1u};
        }
    }

    VoxelizeRecord record;
    record.resourceMap = opened.resources[VoxelOpacityIndex].Get();
    record.pipeline = pipeline.Value();
    record.commands = commands.Value().Data();
    record.commandCount = written;
    record.index = VoxelOpacityIndex;
    record.failures = bindFailures;
    auto added = graph.AddPass(
        VoxelizeOpacityPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVoxelize(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
