#include <Renderer/TerrainVoxelsGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// VoxelConeTracing 지형 voxel화 pass다(Docs/Design/Renderer 45.2.12절 TNR1d3c).
namespace rocks::render {

namespace {

TraceScopeName VoxelizeTerrainPassName("Renderer.VoxelizeTerrain");
// 쓰기 자원 이름(VoxelizeTerrainParameters 멤버 — HLSL 이름)이다.
constexpr char VoxelizeTerrainAtlasName[] = "voxelBrickAtlas";
// group 한 변의 스레드 수(셰이더 numthreads — 스레드마다 LOD 칸 하나)다.
constexpr uint32 VoxelizeTerrainGroupSide = 8;

graphics::PipelineBindingNames VoxelizeTerrainBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = VoxelizeTerrainAtlasName;
    return names;
}

// 조각 하나의 dispatch다.
struct VoxelizeTerrainCommand {
    VoxelizeTerrainConstants constants{};
    const VoxelizeTerrainParameters* parameters = nullptr;
    ComputeGroupCount groups;
};

// pass 람다가 값으로 잡는 기록이다.
struct VoxelizeTerrainRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    graphics::PipelineHandle pipeline;
    const VoxelizeTerrainCommand* commands = nullptr;
    usize commandCount = 0;
    uint32* failures = nullptr;
};

void ExecuteVoxelizeTerrain(GraphPassContext& pass, const VoxelizeTerrainRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    for (usize index = 0; index < record.commandCount; ++index) {
        const VoxelizeTerrainCommand& command = record.commands[index];
        const bool bound =
            commands.SetDrawConstants(graphics::DrawConstantBytes(command.constants)).IsOk() &&
            pass.SetParameters(*record.resourceMap, command.parameters).IsOk();
        if (!bound) {
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer, "Renderer terrain voxelization could not bind its "
                                        "constants or resources; those terrain voxels are "
                                        "missing until their pages are voxelized again");
            }

            continue;
        }

        commands.Dispatch(command.groups.x, command.groups.y, command.groups.z);
    }
}

shader::ShaderFloat4 VoxelizeTerrainRow(const Vec4d& row) noexcept {
    return {static_cast<float>(row.x), static_cast<float>(row.y), static_cast<float>(row.z),
            static_cast<float>(row.w)};
}

VoxelizeTerrainConstants MakeVoxelizeTerrainConstants(const TerrainVoxelPatch& patch) noexcept {
    VoxelizeTerrainConstants constants{};
    constants.localToVoxel0 = VoxelizeTerrainRow(patch.localToVoxel.rows[0]);
    constants.localToVoxel1 = VoxelizeTerrainRow(patch.localToVoxel.rows[1]);
    constants.localToVoxel2 = VoxelizeTerrainRow(patch.localToVoxel.rows[2]);
    constants.placement = {patch.subsectionOrigin.x, patch.subsectionOrigin.y, patch.quadSize,
                           patch.quadSize};
    constants.texelScaleBias = {patch.texelScale.x, patch.texelScale.y, patch.texelBias.x,
                                patch.texelBias.y};
    constants.quads = {
        static_cast<uint32>(patch.firstQuad.x), static_cast<uint32>(patch.firstQuad.y),
        static_cast<uint32>(patch.quadCount.x), static_cast<uint32>(patch.quadCount.y)};
    constants.brick = {static_cast<uint32>(patch.brickOrigin.x),
                       static_cast<uint32>(patch.brickOrigin.y),
                       static_cast<uint32>(patch.brickOrigin.z), patch.mip};
    return constants;
}

uint32 VoxelizeTerrainGroups(int32 quads) noexcept {
    return (static_cast<uint32>(quads) + VoxelizeTerrainGroupSide - 1) / VoxelizeTerrainGroupSide;
}

} // namespace

Result<void> OpenVoxelizeTerrain(Allocator& allocator, ShaderSet& shaders,
                                 VoxelizeTerrainShaders& out) noexcept {
    const shader::ShaderTypeName& type = VoxelizeTerrainOpacityComputeType;
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType);
    if (!entry) {
        if (entry.Error() != ErrorCode::NotFound) {
            Log::Error(LogRenderer, "Renderer voxel {Type} entry failed: {Error}", type.name,
                       ErrorCodeName(entry.Error()));
        }

        return Result<void>::Failure(entry.Error());
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<VoxelizeTerrainParameters>(), stages,
        VoxelizeTerrainBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer voxel {Type} resource map failed: {Reason}", type.name,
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

Result<void> AddVoxelizeTerrainPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const VoxelizeTerrainShaders& opened, GraphTexture atlas,
                                    Span<const TerrainVoxelDraw> draws,
                                    uint32* bindFailures) noexcept {
    bool valid = opened.entry != NoShaderSetEntry && !atlas.IsNull() && !draws.IsEmpty() &&
                 bindFailures != nullptr;
    for (const TerrainVoxelDraw& draw : draws) {
        valid = valid && !draw.heightmap.IsNull();
    }

    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entry;
    request.state.bindings = VoxelizeTerrainBindingNames();
    request.state.drawConstantBytes = sizeof(VoxelizeTerrainConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer terrain voxelization pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(atlas, writeDesc);
    auto commands = graph.Arena().TryNewArray<VoxelizeTerrainCommand>(draws.Size());
    if (!write || !commands) {
        return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    for (usize index = 0; index < draws.Size(); ++index) {
        const TerrainVoxelDraw& draw = draws[index];
        VoxelizeTerrainCommand& command = commands.Value()[index];
        // 같은 heightmap을 읽는 조각은 파라미터 하나를 함께 쓴다(heightmap 하나를 여러 component가
        // 나눠 갖는다).
        for (usize before = 0; before < index && command.parameters == nullptr; ++before) {
            if (draws[before].heightmap == draw.heightmap) {
                command.parameters = commands.Value()[before].parameters;
            }
        }

        if (command.parameters == nullptr) {
            VoxelizeTerrainParameters* parameters =
                graph.AllocateParameters<VoxelizeTerrainParameters>();
            if (parameters == nullptr) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            parameters->voxelTerrainHeightmap.texture = draw.heightmap;
            parameters->voxelBrickAtlas.view = write.Value();
            accesses.Texture(draw.heightmap, graphics::ResourceAccess::SrvCompute);
            command.parameters = parameters;
        }

        command.constants = MakeVoxelizeTerrainConstants(draw.patch);
        command.groups = ComputeGroupCount{VoxelizeTerrainGroups(draw.patch.quadCount.x),
                                           VoxelizeTerrainGroups(draw.patch.quadCount.y), 1u};
    }

    VoxelizeTerrainRecord record;
    record.resourceMap = opened.resources.Get();
    record.pipeline = pipeline.Value();
    record.commands = commands.Value().Data();
    record.commandCount = draws.Size();
    record.failures = bindFailures;
    auto added = graph.AddPass(
        VoxelizeTerrainPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVoxelizeTerrain(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
