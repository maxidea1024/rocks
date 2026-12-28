#include <Renderer/VoxelConeTracingGpu.h>

#include "EngineComputeDispatch.h"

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
TraceScopeName VoxelAmbientOcclusionPassName("Renderer.VoxelAmbientOcclusion");
TraceScopeName VoxelAmbientOcclusionUpsamplePassName("Renderer.VoxelAmbientOcclusionUpsample");
TraceScopeName VoxelTranslucencyVolumePassName("Renderer.VoxelTranslucencyVolume");
TraceScopeName VoxelGatherMaterialPassName("Renderer.VoxelGatherMaterial");
TraceScopeName VoxelInjectLightPassName("Renderer.VoxelInjectLight");
constexpr char VoxelRadianceTargetName[] = "voxelRadianceAtlas";
constexpr char VoxelLightsName[] = "voxelLights";
// 광원 하나의 float4 수(셰이더 VoxelInjectLightFloat4s)다.
constexpr usize VoxelInjectLightFloat4s = 4;
// 태양 그림자 맵 한 단계의 float4 수(셰이더 VoxelInjectSunLevelFloat4s — 36.6e절 BW5e)다.
constexpr usize VoxelInjectSunLevelFloat4s = 4;
// 모으기 CS 자원 이름(VoxelGatherParameters 쓰기 멤버)이다.
constexpr const char* VoxelGatherTargetNames[VoxelMaterialAtlasCount] = {
    "voxelAlbedoAtlas", "voxelNormalAtlas", "voxelEmissiveAtlas"};
constexpr uint32 VoxelGatherGroupsPerAxis = VoxelBrickSize / 4;
// voxel AO 자원 이름(VoxelAmbientOcclusionParameters 멤버)·group 한 변·법선 출처 표지다.
constexpr char VoxelOcclusionTargetName[] = "voxelOcclusionTarget";
constexpr char VoxelLevelsName[] = "voxelLevels";
constexpr uint32 VoxelAmbientOcclusionGroupSide = 8;
constexpr uint32 VoxelNormalFromGBuffer = 0;
constexpr uint32 VoxelNormalFromDepth = 1;
// 단계 표의 단계당 float 수(float4 둘)다.
constexpr usize VoxelLevelFloats = 8;
// voxel AO grid.w의 6방향 표본 비트(36.6d절 BW5d — 비트 0은 법선 출처)다.
constexpr uint32 VoxelDirectionalFlag = 2;
// voxel AO grid.w의 반 해상도 비트와 대표 픽셀 자리(x·y)의 첫 비트(36.7.6절 VC8d)다.
constexpr uint32 VoxelHalfTraceFlag = 4;
constexpr uint32 VoxelHalfTraceJitterShift = 3;
// 장면 velocity를 묶었다는 표지다(셰이더 VoxelSceneVelocityFlag — 비트 3·4는 위 자리다).
constexpr uint32 VoxelSceneVelocityFlag = 32;
// voxel AO 단계 표 뒤 시간 필터 행(clipToPrevClip float4 넷 + history 사각형 float4 — 36.4e절
// VC7b)의 float 수다.
constexpr usize VoxelTemporalTableFloats = 20;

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
constexpr char VoxelInstancesName[] = "voxelInstances";
constexpr char VoxelBrickAtlasName[] = "voxelBrickAtlas";

// clear CS 그룹(4³ 스레드 — brick 16³)과 voxel화 CS 그룹 크기(삼각형 64개)다.
constexpr uint32 VoxelClearGroupsPerAxis = VoxelBrickSize / 4;
constexpr uint32 VoxelizeThreadsPerGroup = 64;
// voxel화 dispatch 하나의 (인스턴스, 삼각형) 짝 상한(그룹 축 한도 × 그룹 크기)이다.
constexpr uint64 VoxelizeWorkPerDispatch =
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
        names.bufferViews[2] = VoxelInstancesName;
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

shader::ShaderUint4 BrickOriginConstant(const IntVec3& origin) noexcept {
    return {static_cast<uint32>(origin.x), static_cast<uint32>(origin.y),
            static_cast<uint32>(origin.z), 0u};
}

// section이 그리는 (인스턴스, 삼각형) 짝의 수다.
uint64 VoxelizeWork(const VoxelizeSection& section) noexcept {
    return static_cast<uint64>(section.triangleCount) * section.instanceCount;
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

graphics::PipelineBindingNames VoxelAmbientOcclusionBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VoxelLevelsName;
    names.writableTextures[0] = VoxelOcclusionTargetName;
    names.writableTextures[1] = "voxelIrradianceTarget";
    names.writableTextures[2] = "voxelSpecularTarget";
    names.writableTextures[3] = "voxelDepthTarget";
    return names;
}

// voxel AO pass 람다가 값으로 잡는 기록이다.
struct VoxelAmbientOcclusionRecord {
    explicit VoxelAmbientOcclusionRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const VoxelAmbientOcclusionParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    VoxelAmbientOcclusionConstants constants{};
    ComputeGroupCount groups;
    uint32* failures = nullptr;
};

// 화면 크기(픽셀)를 덮는 8×8 그룹 수다.
ComputeGroupCount VoxelScreenGroups(const IntVec2& size) noexcept {
    constexpr uint32 Side = VoxelAmbientOcclusionGroupSide;
    return ComputeGroupCount{(static_cast<uint32>(size.x) + Side - 1) / Side,
                             (static_cast<uint32>(size.y) + Side - 1) / Side, 1u};
}

void ExecuteVoxelAmbientOcclusion(GraphPassContext& pass,
                                  const VoxelAmbientOcclusionRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const bool constants =
        commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters).IsOk() &&
                       constants;
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer voxel ambient occlusion could not bind its constants "
                                    "or resources; this frame's screen AO is undefined");
        }

        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

graphics::PipelineBindingNames VoxelGatherBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
        names.writableTextures[index] = VoxelGatherTargetNames[index];
    }

    return names;
}

// 모으기 dispatch 하나다.
struct VoxelGatherCommand {
    VoxelGatherConstants constants{};
};

struct VoxelGatherRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const VoxelGatherParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    const VoxelGatherCommand* commands = nullptr;
    usize commandCount = 0;
    uint32* failures = nullptr;
};

void ExecuteVoxelGather(GraphPassContext& pass, const VoxelGatherRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    if (!pass.SetParameters(*record.resourceMap, record.parameters).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer voxel material gather could not bind its resources; "
                                    "those voxel material bricks are undefined this frame");
        }

        return;
    }

    for (usize index = 0; index < record.commandCount; ++index) {
        if (!commands
                 .SetDrawConstants(graphics::DrawConstantBytes(record.commands[index].constants))
                 .IsOk()) {
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer, "Renderer voxel material gather constants could not be "
                                        "set; that brick is skipped");
            }

            continue;
        }

        commands.Dispatch(VoxelGatherGroupsPerAxis, VoxelGatherGroupsPerAxis,
                          VoxelGatherGroupsPerAxis);
    }
}

graphics::PipelineBindingNames VoxelInjectBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VoxelLevelsName;
    names.bufferViews[1] = VoxelLightsName;
    names.writableTextures[0] = VoxelRadianceTargetName;
    return names;
}

struct VoxelInjectRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const VoxelInjectParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    const VoxelInjectConstants* commands = nullptr;
    usize commandCount = 0;
    uint32* failures = nullptr;
};

void ExecuteVoxelInject(GraphPassContext& pass, const VoxelInjectRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    if (!pass.SetParameters(*record.resourceMap, record.parameters).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer voxel light injection could not bind its resources; "
                                    "this frame's voxel radiance is undefined");
        }

        return;
    }

    for (usize index = 0; index < record.commandCount; ++index) {
        if (!commands.SetDrawConstants(graphics::DrawConstantBytes(record.commands[index]))
                 .IsOk()) {
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer, "Renderer voxel light injection constants could not be "
                                        "set; that brick is skipped");
            }

            continue;
        }

        commands.Dispatch(VoxelGatherGroupsPerAxis, VoxelGatherGroupsPerAxis,
                          VoxelGatherGroupsPerAxis);
    }
}

} // namespace

Result<void> OpenVoxelInject(Allocator& allocator, ShaderSet& shaders,
                             VoxelInjectShaders& out) noexcept {
    // bounce 전파 entry(36.4c절 VC5)는 주입과 같은 원문이다 — 없으면(옛 쿠킹) 전파 없이 그린다.
    if (auto bounce = shaders.FindEntry(VoxelBounceComputeType.hash, shader::NoVertexInputType);
        bounce) {
        const char* bounceReason = nullptr;
        const shader::ShaderBindingLayout* bounceStages[] = {shaders.BindingLayout(bounce.Value())};
        auto bounceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<VoxelInjectParameters>(), bounceStages,
            VoxelInjectBindingNames(), &bounceReason);
        if (!bounceMap) {
            Log::Error(LogRenderer, "Renderer voxel bounce resource map failed: {Reason}",
                       bounceReason != nullptr ? bounceReason : "no reason");
            return Result<void>::Failure(bounceMap.Error());
        }

        auto ownedBounce =
            UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(bounceMap.Value()));
        if (!ownedBounce) {
            return Result<void>::Failure(ownedBounce.Error());
        }

        out.bounceEntry = bounce.Value();
        out.bounceResources = Move(ownedBounce.Value());
    } else if (bounce.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(bounce.Error());
    }

    auto entry = shaders.FindEntry(VoxelInjectLightComputeType.hash, shader::NoVertexInputType);
    if (!entry) {
        if (entry.Error() != ErrorCode::NotFound) {
            Log::Error(LogRenderer, "Renderer voxel light injection entry failed: {Error}",
                       ErrorCodeName(entry.Error()));
        }

        return Result<void>::Failure(entry.Error());
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<VoxelInjectParameters>(), stages,
        VoxelInjectBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer voxel light injection resource map failed: {Reason}",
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

Result<GraphTexture> AddVoxelInjectLightPass(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders, const VoxelInjectShaders& opened,
                                             const VoxelInjectInputs& inputs) noexcept {
    const bool bounce = !inputs.previousRadiance.IsNull();
    bool valid = (bounce ? opened.bounceEntry : opened.entry) != NoShaderSetEntry &&
                 (!bounce || !inputs.directRadiance.IsNull()) && inputs.clipmap != nullptr &&
                 !inputs.opacity.IsNull() && !inputs.pageTable.IsNull() &&
                 !inputs.sunDepth.IsNull() && !inputs.bricks.IsEmpty() &&
                 inputs.bindFailures != nullptr;
    for (const GraphTexture& material : inputs.materials) {
        valid = valid && !material.IsNull();
    }

    if (!valid) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = bounce ? opened.bounceEntry : opened.entry;
    request.state.bindings = VoxelInjectBindingNames();
    request.state.drawConstantBytes = sizeof(VoxelInjectConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer voxel light injection pipeline could not be created: "
                   "{Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<GraphTexture>::Failure(pipeline.Error());
    }

    // 단계 표·광원 표(RGBA32Float typed)다. 광원 표 뒤에 태양 그림자 머리(태양 광원 번호, 단계
    // 마스크, 0, 0)와 단계마다 float4 넷(안쪽 clip x·y·z 식, 타일 — 36.6e절 BW5e)을 붙이고, 그 뒤에
    // brick마다 닿는 광원 목록(float 단위로 수, 번호…)을 float4 경계에 맞춰 붙인다(36.7.7절).
    // 전파는 광원을 읽지 않는다.
    const VoxelConeTracingSettings& settings = inputs.settings;
    const usize levelFloats = static_cast<usize>(settings.levels) * VoxelLevelFloats;
    const usize sunFloat4s = 1 + static_cast<usize>(settings.levels) * VoxelInjectSunLevelFloat4s;
    const usize listStart = inputs.lights.Size() * VoxelInjectLightFloat4s + sunFloat4s;
    const auto eachLight = [&](const VoxelInjectBrick& brick, auto&& visit) noexcept {
        const double pageSize = VoxelPageSizeOfLevel(settings, brick.level);
        const Vec3d min(brick.page.x * pageSize, brick.page.y * pageSize, brick.page.z * pageSize);
        const Vec3d max = min + Vec3d(pageSize, pageSize, pageSize);
        for (usize light = 0; light < inputs.lights.Size(); ++light) {
            if (VoxelLightReaches(inputs.lights[light], min, max)) {
                visit(light);
            }
        }
    };
    auto listOffsets = graph.Arena().TryNewArray<usize>(inputs.bricks.Size());
    if (!listOffsets) {
        return Result<GraphTexture>::Failure(listOffsets.Error());
    }

    usize lightFloat4s = listStart;
    for (usize index = 0; index < inputs.bricks.Size(); ++index) {
        listOffsets.Value()[index] = lightFloat4s;
        if (bounce) {
            continue;
        }

        usize count = 0;
        eachLight(inputs.bricks[index], [&count](usize) noexcept { ++count; });
        lightFloat4s += (1 + count + 3) / 4;
    }

    const usize lightFloats = lightFloat4s * 4;
    auto levelValues = graph.Arena().TryNewArray<float>(levelFloats);
    auto lightValues = graph.Arena().TryNewArray<float>(lightFloats);
    if (!levelValues || !lightValues ||
        !FillVoxelLevelTable(*inputs.clipmap, inputs.camera, levelValues.Value())) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < lightFloats; ++index) {
        lightValues.Value()[index] = 0.0f;
    }

    for (usize index = 0; index < inputs.lights.Size(); ++index) {
        const VoxelInjectLight& light = inputs.lights[index];
        float* row = lightValues.Value().Data() + index * VoxelInjectLightFloat4s * 4;
        const Vec3d translated = light.position - inputs.camera;
        const float values[16] = {
            static_cast<float>(translated.x),       static_cast<float>(translated.y),
            static_cast<float>(translated.z),       static_cast<float>(light.kind),
            static_cast<float>(light.direction.x),  static_cast<float>(light.direction.y),
            static_cast<float>(light.direction.z),  static_cast<float>(light.invRadius),
            static_cast<float>(light.color.x),      static_cast<float>(light.color.y),
            static_cast<float>(light.color.z),      static_cast<float>(light.falloffExponent),
            static_cast<float>(light.cosOuterCone), static_cast<float>(light.invCosConeDifference),
            static_cast<float>(light.distanceBias), 0.0f};
        for (usize value = 0; value < 16; ++value) {
            row[value] = values[value];
        }
    }

    float* sun = lightValues.Value().Data() + inputs.lights.Size() * VoxelInjectLightFloat4s * 4;
    uint32 sunMask = 0;
    for (uint32 level = 0; level < settings.levels && level < inputs.sunLevels.Size(); ++level) {
        const VoxelSunLevel& map = inputs.sunLevels[level];
        if (map.resolution == 0) {
            continue;
        }

        sunMask |= 1u << level;
        float* row = sun + (1 + static_cast<usize>(level) * VoxelInjectSunLevelFloat4s) * 4;
        // 행 벡터 clip = p·M의 열 j가 clip 성분 j의 식(p, 1)·열이다.
        for (int32 column = 0; column < 3; ++column) {
            for (int32 component = 0; component < 4; ++component) {
                row[column * 4 + component] = static_cast<float>(map.toClip.At(component, column));
            }
        }

        row[12] = static_cast<float>(map.innerX);
        row[13] = static_cast<float>(map.innerY);
        row[14] = static_cast<float>(map.resolution);
        row[15] = static_cast<float>(map.texelSize);
    }

    sun[0] = static_cast<float>(inputs.sunLightIndex);
    sun[1] = static_cast<float>(sunMask);
    for (usize index = 0; !bounce && index < inputs.bricks.Size(); ++index) {
        float* list = lightValues.Value().Data() + listOffsets.Value()[index] * 4;
        usize count = 0;
        eachLight(inputs.bricks[index],
                  [&](usize light) noexcept { list[++count] = static_cast<float>(light); });
        list[0] = static_cast<float>(count);
    }

    const auto uploadTable = [&](Span<float> values,
                                 const char* name) noexcept -> Result<GraphBufferView> {
        graphics::BufferDesc desc;
        desc.size = values.Size() * sizeof(float);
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

        graphics::BufferViewDesc view;
        view.format = graphics::PixelFormat::RGBA32Float;
        return graph.CreateBufferView(buffer.Value(), view);
    };
    auto levels = uploadTable(levelValues.Value(), "VoxelInjectLevels");
    auto lights = uploadTable(lightValues.Value(), "VoxelInjectLights");
    graphics::TextureDesc radianceDesc = VoxelBrickAtlasDesc(settings);
    radianceDesc.format = VoxelRadianceFormat;
    auto radiance = inputs.destination.IsNull()
                        ? graph.CreateTexture(radianceDesc,
                                              bounce ? "VoxelBounceRadiance" : "VoxelRadianceAtlas")
                        : Result<GraphTexture>::Success(inputs.destination);
    if (!levels || !lights || !radiance) {
        return Result<GraphTexture>::Failure(!levels   ? levels.Error()
                                             : !lights ? lights.Error()
                                                       : radiance.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(radiance.Value(), writeDesc);
    VoxelInjectParameters* parameters = graph.AllocateParameters<VoxelInjectParameters>();
    auto commands = graph.Arena().TryNewArray<VoxelInjectConstants>(inputs.bricks.Size());
    if (!write || parameters == nullptr || !commands) {
        return Result<GraphTexture>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->voxelBrickAtlasRead.texture = inputs.opacity;
    parameters->voxelAlbedoRead.texture = inputs.materials[VoxelAlbedoAtlas];
    parameters->voxelNormalRead.texture = inputs.materials[VoxelNormalAtlas];
    parameters->voxelEmissiveRead.texture = inputs.materials[VoxelEmissiveAtlas];
    parameters->voxelPageTable.texture = inputs.pageTable;
    parameters->voxelLevels.view = levels.Value();
    parameters->voxelLights.view = lights.Value();
    parameters->voxelRadianceAtlas.view = write.Value();
    // 주입 entry도 radiance 읽기 자리를 묶는다(cone 함수가 같은 원문 — 값은 쓰지 않는다).
    parameters->voxelRadianceRead.texture = bounce ? inputs.previousRadiance : inputs.opacity;
    parameters->voxelDirectRadianceRead.texture = bounce ? inputs.directRadiance : inputs.opacity;
    parameters->voxelSunDepth.texture = inputs.sunDepth;
    for (usize index = 0; index < inputs.bricks.Size(); ++index) {
        const VoxelInjectBrick& brick = inputs.bricks[index];
        const IntVec3 origin = VoxelBrickOrigin(settings, brick.brick);
        const double pageSize = VoxelPageSizeOfLevel(settings, brick.level);
        VoxelInjectConstants& constants = commands.Value()[index];
        constants.grid = {settings.levels, settings.pagesPerAxis, settings.brickPoolResolution,
                          static_cast<uint32>(inputs.lights.Size())};
        constants.trace = {settings.minVoxelSize, settings.coneMaxLength,
                           settings.injectionMultiplier, settings.emissiveMultiplier};
        constants.brick = {static_cast<uint32>(origin.x), static_cast<uint32>(origin.y),
                           static_cast<uint32>(origin.z), brick.level};
        constants.pageMin = {static_cast<float>(brick.page.x * pageSize - inputs.camera.x),
                             static_cast<float>(brick.page.y * pageSize - inputs.camera.y),
                             static_cast<float>(brick.page.z * pageSize - inputs.camera.z),
                             static_cast<float>(listOffsets.Value()[index])};
    }

    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.opacity, graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.materials[0], graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.materials[1], graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.materials[2], graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.pageTable, graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.sunDepth, graphics::ResourceAccess::SrvCompute)
        .BufferView(levels.Value(), graphics::ResourceAccess::SrvCompute)
        .BufferView(lights.Value(), graphics::ResourceAccess::SrvCompute)
        .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    if (bounce) {
        accesses.Texture(inputs.previousRadiance, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.directRadiance, graphics::ResourceAccess::SrvCompute);
    }

    VoxelInjectRecord record;
    record.resourceMap = bounce ? opened.bounceResources.Get() : opened.resources.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.commands = commands.Value().Data();
    record.commandCount = inputs.bricks.Size();
    record.failures = inputs.bindFailures;
    auto added = graph.AddPass(
        VoxelInjectLightPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVoxelInject(pass, record); });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return radiance;
}

graphics::TextureDesc VoxelMaterialAtlasDesc(const VoxelConeTracingSettings& settings,
                                             uint32 index) noexcept {
    graphics::TextureDesc desc = VoxelBrickAtlasDesc(settings);
    desc.format = VoxelMaterialAtlasFormats[index < VoxelMaterialAtlasCount ? index : 0];
    return desc;
}

Result<void> OpenVoxelGather(Allocator& allocator, ShaderSet& shaders,
                             VoxelGatherShaders& out) noexcept {
    auto entry = shaders.FindEntry(VoxelGatherMaterialComputeType.hash, shader::NoVertexInputType);
    if (!entry) {
        if (entry.Error() != ErrorCode::NotFound) {
            Log::Error(LogRenderer, "Renderer voxel material gather entry failed: {Error}",
                       ErrorCodeName(entry.Error()));
        }

        return Result<void>::Failure(entry.Error());
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<VoxelGatherParameters>(), stages,
        VoxelGatherBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer voxel material gather resource map failed: {Reason}",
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

Result<void> AddVoxelGatherMaterialPass(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const VoxelGatherShaders& opened,
                                        const GraphTexture (&slices)[3], GraphTexture opacity,
                                        const GraphTexture (&materials)[VoxelMaterialAtlasCount],
                                        Span<const IntVec3> brickOrigins,
                                        uint32* bindFailures) noexcept {
    bool valid = opened.entry != NoShaderSetEntry && !opacity.IsNull() && !brickOrigins.IsEmpty() &&
                 bindFailures != nullptr;
    for (uint32 index = 0; index < 3; ++index) {
        valid = valid && !slices[index].IsNull() && !materials[index].IsNull();
    }

    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entry;
    request.state.bindings = VoxelGatherBindingNames();
    request.state.drawConstantBytes = sizeof(VoxelGatherConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer voxel material gather pipeline could not be created: "
                   "{Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    VoxelGatherParameters* parameters = graph.AllocateParameters<VoxelGatherParameters>();
    auto commands = graph.Arena().TryNewArray<VoxelGatherCommand>(brickOrigins.Size());
    if (parameters == nullptr || !commands) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    parameters->voxelSliceBaseColor.texture = slices[0];
    parameters->voxelSliceNormal.texture = slices[1];
    parameters->voxelSliceEmissive.texture = slices[2];
    parameters->voxelOpacityRead.texture = opacity;
    accesses.Texture(slices[0], graphics::ResourceAccess::SrvCompute)
        .Texture(slices[1], graphics::ResourceAccess::SrvCompute)
        .Texture(slices[2], graphics::ResourceAccess::SrvCompute)
        .Texture(opacity, graphics::ResourceAccess::SrvCompute);
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>* rgba8Targets[] =
        {&parameters->voxelAlbedoAtlas, &parameters->voxelNormalAtlas};
    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
        auto write = graph.CreateTextureView(materials[index], writeDesc);
        if (!write) {
            return Result<void>::Failure(write.Error());
        }

        accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        if (index < 2) {
            rgba8Targets[index]->view = write.Value();
        } else {
            parameters->voxelEmissiveAtlas.view = write.Value();
        }
    }

    for (usize index = 0; index < brickOrigins.Size(); ++index) {
        const IntVec3& origin = brickOrigins[index];
        commands.Value()[index].constants.brick = {
            static_cast<uint32>(origin.x), static_cast<uint32>(origin.y),
            static_cast<uint32>(origin.z), static_cast<uint32>(index)};
    }

    VoxelGatherRecord record;
    record.resourceMap = opened.resources.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.commands = commands.Value().Data();
    record.commandCount = brickOrigins.Size();
    record.failures = bindFailures;
    auto added = graph.AddPass(
        VoxelGatherMaterialPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVoxelGather(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

bool FillVoxelLevelTable(const VoxelClipmap& clipmap, const Vec3d& cameraLocation,
                         Span<float> out) noexcept {
    const VoxelConeTracingSettings& settings = clipmap.Settings();
    if (out.Size() != static_cast<usize>(settings.levels) * VoxelLevelFloats) {
        return false;
    }

    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    const auto wrap = [pages](int32 value) noexcept {
        const int32 r = value % pages;
        return r < 0 ? r + pages : r;
    };
    for (uint32 level = 0; level < settings.levels; ++level) {
        const double pageSize = VoxelPageSizeOfLevel(settings, level);
        const IntVec3 origin = clipmap.WindowOrigin(level);
        float* row = out.Data() + static_cast<usize>(level) * VoxelLevelFloats;
        row[0] = static_cast<float>(origin.x * pageSize - cameraLocation.x);
        row[1] = static_cast<float>(origin.y * pageSize - cameraLocation.y);
        row[2] = static_cast<float>(origin.z * pageSize - cameraLocation.z);
        row[3] = static_cast<float>(VoxelSizeOfLevel(settings, level));
        row[4] = static_cast<float>(wrap(origin.x));
        row[5] = static_cast<float>(wrap(origin.y));
        row[6] = static_cast<float>(wrap(origin.z));
        row[7] = static_cast<float>(pageSize);
    }

    return true;
}

namespace {

// voxel AO 원문의 CS 하나(추적·키우기)를 연다. label은 로그의 이름이다.
Result<void> OpenVoxelAmbientOcclusionEntry(Allocator& allocator, ShaderSet& shaders,
                                            const SharedConstantSlotTable& slots,
                                            shader::ShaderTypeName type, const char* label,
                                            uint32& outEntry, SharedConstantSlotMap& outSlotMap,
                                            UniquePtr<ShaderResourceMap>& outResources) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType);
    if (!entry) {
        if (entry.Error() != ErrorCode::NotFound) {
            Log::Error(LogRenderer, "Renderer {Shader} entry failed: {Error}", label,
                       ErrorCodeName(entry.Error()));
        }

        return Result<void>::Failure(entry.Error());
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer {Shader} shared constant map failed: {Reason}", label,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<VoxelAmbientOcclusionParameters>(), stages,
        VoxelAmbientOcclusionBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer {Shader} resource map failed: {Reason}", label,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    outEntry = entry.Value();
    outSlotMap = slotMap.Value();
    outResources = Move(owned.Value());
    return Result<void>::Success();
}

} // namespace

Result<void> OpenVoxelAmbientOcclusion(Allocator& allocator, ShaderSet& shaders,
                                       const SharedConstantSlotTable& slots,
                                       VoxelAmbientOcclusionShaders& out) noexcept {
    // 키우는 CS(36.7.6절 VC8d)가 없으면(옛 쿠킹) 화면 해상도로 추적한다.
    if (auto upsample = OpenVoxelAmbientOcclusionEntry(
            allocator, shaders, slots, VoxelAmbientOcclusionUpsampleComputeType,
            "voxel ambient occlusion upsample", out.upsampleEntry, out.upsampleSlotMap,
            out.upsampleResources);
        !upsample && upsample.Error() != ErrorCode::NotFound) {
        return upsample;
    }

    return OpenVoxelAmbientOcclusionEntry(
        allocator, shaders, slots, VoxelAmbientOcclusionComputeType, "voxel ambient occlusion",
        out.entry, out.slotMap, out.resources);
}

namespace {

// 반 해상도 추적 결과다(36.7.6절 VC8d).
struct VoxelHalfTrace {
    GraphTexture lighting;
    GraphTexture specular;
    GraphTexture depth;
};

// 반 해상도 결과를 키우는 pass를 넣는다. source는 추적 pass의 기록(상수·그룹 — 화면 크기로
// 바꾼다)과 파라미터, outputs의 occlusion·irradiance·specular는 화면 크기 대상이다.
Result<void> AddVoxelUpsamplePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const VoxelAmbientOcclusionShaders& opened,
                                  const VoxelAmbientOcclusionInputs& inputs,
                                  const VoxelAmbientOcclusionRecord& source,
                                  const VoxelHalfTrace& traced,
                                  const VoxelAmbientOcclusionOutputs& outputs) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.upsampleEntry;
    request.state.bindings = VoxelAmbientOcclusionBindingNames();
    request.state.drawConstantBytes = sizeof(VoxelAmbientOcclusionConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer voxel ambient occlusion upsample pipeline could not be created: "
                   "{Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto occlusionWrite = graph.CreateTextureView(outputs.occlusion, writeDesc);
    auto irradianceWrite = graph.CreateTextureView(outputs.irradiance, writeDesc);
    auto specularWrite = graph.CreateTextureView(outputs.specular, writeDesc);
    auto* parameters = graph.AllocateParameters<VoxelAmbientOcclusionParameters>();
    if (!occlusionWrite || !irradianceWrite || !specularWrite || parameters == nullptr) {
        return Result<void>::Failure(!occlusionWrite    ? occlusionWrite.Error()
                                     : !irradianceWrite ? irradianceWrite.Error()
                                     : !specularWrite   ? specularWrite.Error()
                                                        : ErrorCode::OutOfMemory);
    }

    *parameters = *source.parameters;
    parameters->voxelOcclusionTarget.view = occlusionWrite.Value();
    parameters->voxelIrradianceTarget.view = irradianceWrite.Value();
    parameters->voxelSpecularTarget.view = specularWrite.Value();
    parameters->voxelHistoryLighting.texture = traced.lighting;
    parameters->voxelHistorySpecular.texture = traced.specular;
    parameters->voxelHistoryDepth.texture = traced.depth;
    parameters->voxelDepthTarget = {};
    // 확대 pass는 속도를 읽지 않는다. 이 pass가 선언한 GBufferA를 자리에 둔다.
    parameters->voxelSceneVelocity.texture = parameters->voxelGBufferA.texture;

    VoxelAmbientOcclusionRecord record = source;
    record.slotMap = opened.upsampleSlotMap;
    record.resourceMap = opened.upsampleResources.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.groups = VoxelScreenGroups(inputs.renderSize);
    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.depth, graphics::ResourceAccess::SrvCompute)
        .Texture(parameters->voxelGBufferA.texture, graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.inputOcclusion, graphics::ResourceAccess::SrvCompute)
        .Texture(traced.lighting, graphics::ResourceAccess::SrvCompute)
        .Texture(traced.specular, graphics::ResourceAccess::SrvCompute)
        .Texture(traced.depth, graphics::ResourceAccess::SrvCompute)
        .TextureView(occlusionWrite.Value(), graphics::ResourceAccess::UavCompute)
        .TextureView(irradianceWrite.Value(), graphics::ResourceAccess::UavCompute)
        .TextureView(specularWrite.Value(), graphics::ResourceAccess::UavCompute);
    auto added =
        graph.AddPass(VoxelAmbientOcclusionUpsamplePassName, GraphPassKind::Compute,
                      GraphPassFlags::None, accesses, [record](GraphPassContext& pass) noexcept {
                          ExecuteVoxelAmbientOcclusion(pass, record);
                      });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<VoxelAmbientOcclusionOutputs>
AddVoxelAmbientOcclusionPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const VoxelAmbientOcclusionShaders& opened,
                             const VoxelAmbientOcclusionInputs& inputs) noexcept {
    if (opened.entry == NoShaderSetEntry || inputs.clipmap == nullptr ||
        inputs.bindings == nullptr || inputs.bindFailures == nullptr || inputs.depth.IsNull() ||
        inputs.white.IsNull() || inputs.inputOcclusion.IsNull() || inputs.pageTable.IsNull() ||
        inputs.extent.x <= 0 || inputs.extent.y <= 0 || inputs.renderSize.x <= 0 ||
        inputs.renderSize.y <= 0) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entry;
    request.state.bindings = VoxelAmbientOcclusionBindingNames();
    request.state.drawConstantBytes = sizeof(VoxelAmbientOcclusionConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer voxel ambient occlusion pipeline could not be created: "
                   "{Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<VoxelAmbientOcclusionOutputs>::Failure(pipeline.Error());
    }

    // 반 해상도(36.7.6절 VC8d)면 추적 대상과 history가 반 크기다.
    const bool halfTrace = inputs.halfResolution && opened.upsampleEntry != NoShaderSetEntry;
    const IntVec2 traceExtent = halfTrace ? VoxelHalfTraceSize(inputs.extent) : inputs.extent;
    // 점유가 없으면 atlas 자리에 빈 1×1×1을 묶는다(페이지 표가 모두 brick 없음이라 읽지 않는다).
    GraphTexture atlas = inputs.atlas;
    if (atlas.IsNull()) {
        graphics::TextureDesc emptyDesc;
        emptyDesc.dimension = graphics::TextureDimension::Texture3D;
        emptyDesc.width = 1;
        emptyDesc.height = 1;
        emptyDesc.format = VoxelBrickAtlasFormat;
        emptyDesc.usage = graphics::TextureUsage::Sampled;
        auto empty = graph.CreateTexture(emptyDesc, "VoxelBrickAtlasEmpty");
        const uint8 zero[4] = {};
        if (!empty) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(empty.Error());
        }

        if (auto uploaded = graph.UploadTexture(empty.Value(), 0, Span<const uint8>(zero, 4));
            !uploaded) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(uploaded.Error());
        }

        atlas = empty.Value();
    }

    // 단계 표(RGBA32Float typed)와 그 뒤 시간 필터 행(36.4e절 VC7b — clipToPrevClip 행 넷, history
    // 사각형)이다.
    const usize levelOnlyFloats = static_cast<usize>(inputs.settings.levels) * VoxelLevelFloats;
    const usize levelFloats = levelOnlyFloats + VoxelTemporalTableFloats;
    auto levelValues = graph.Arena().TryNewArray<float>(levelFloats);
    if (!levelValues ||
        !FillVoxelLevelTable(*inputs.clipmap, inputs.cameraLocation,
                             Span<float>(levelValues.Value().Data(), levelOnlyFloats))) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(
            !levelValues ? levelValues.Error() : ErrorCode::InvalidArgument);
    }

    float* temporalRows = levelValues.Value().Data() + levelOnlyFloats;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            temporalRows[row * 4 + column] =
                static_cast<float>(inputs.clipToPrevClip.At(row, column));
        }
    }

    // 반 해상도 history는 view 사각형을 (0, 0)부터 반 크기로 담는다.
    const float historyScale = halfTrace ? 0.5f : 1.0f;
    temporalRows[16] = halfTrace ? 0.0f : static_cast<float>(inputs.historyRectMin.x);
    temporalRows[17] = halfTrace ? 0.0f : static_cast<float>(inputs.historyRectMin.y);
    temporalRows[18] = static_cast<float>(inputs.historyRectSize.x) * historyScale;
    temporalRows[19] = static_cast<float>(inputs.historyRectSize.y) * historyScale;

    graphics::BufferDesc levelDesc;
    levelDesc.size = levelFloats * sizeof(float);
    levelDesc.usage = graphics::BufferUsage::ShaderRead;
    auto levels = graph.CreateBuffer(levelDesc, "VoxelLevels");
    if (!levels) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(levels.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            levels.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(levelValues.Value().Data()),
                              levelDesc.size));
        !uploaded) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc levelView;
    levelView.format = graphics::PixelFormat::RGBA32Float;
    auto levelsRead = graph.CreateBufferView(levels.Value(), levelView);
    graphics::TextureDesc outputDesc;
    outputDesc.width = static_cast<uint32>(inputs.extent.x);
    outputDesc.height = static_cast<uint32>(inputs.extent.y);
    outputDesc.format = graphics::PixelFormat::RGBA8Unorm;
    // AO decal stage가 색 대상으로 붙일 수 있다(30.5절 RS7d4 — 화면 AO와 같은 용도).
    outputDesc.usage = graphics::TextureUsage::Storage | graphics::TextureUsage::RenderTarget;
    auto output = graph.CreateTexture(outputDesc, "VoxelAmbientOcclusion");
    if (!levelsRead || !output) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(!levelsRead ? levelsRead.Error()
                                                                         : output.Error());
    }

    // 화면 irradiance(36.4b절 VC4c)와 radiance 자리(없으면 1×1×1 0)다.
    graphics::TextureDesc irradianceDesc;
    irradianceDesc.width = static_cast<uint32>(traceExtent.x);
    irradianceDesc.height = static_cast<uint32>(traceExtent.y);
    irradianceDesc.format = graphics::PixelFormat::RGBA16Float;
    irradianceDesc.usage = graphics::TextureUsage::Storage;
    auto irradiance = graph.CreateTexture(irradianceDesc, "VoxelIrradiance");
    // 반사를 추적하지 않으면(모드 0·1 — 36.6a절 BW5a) 반사 대상은 1×1이다(셰이더가 쓰지 않고
    // history 반사도 읽지 않는다 — Deferred 조명은 크기로 잘라 읽는다).
    const bool traceRadiance = inputs.traceRadiance && !inputs.radiance.IsNull();
    const bool traceSpecular = inputs.traceSpecular && !inputs.gbufferB.IsNull() && traceRadiance;
    graphics::TextureDesc specularDesc = irradianceDesc;
    if (!traceSpecular) {
        specularDesc.width = 1;
        specularDesc.height = 1;
    }

    auto specular = graph.CreateTexture(specularDesc, "VoxelSpecular");
    // 이번 device Z(36.4e절 VC7b — 다음 프레임 history)다.
    graphics::TextureDesc depthDesc = irradianceDesc;
    depthDesc.format = graphics::PixelFormat::R32Float;
    auto depthCopy = graph.CreateTexture(depthDesc, "VoxelTemporalDepth");
    if (!irradiance || !specular || !depthCopy) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(
            !irradiance ? irradiance.Error() : (!specular ? specular.Error() : depthCopy.Error()));
    }

    // history 자리다(시간 필터가 섞지 않으면 1×1 0 — 읽지 않는다).
    const bool temporal = inputs.temporal && !inputs.historyLighting.IsNull() &&
                          !inputs.historySpecular.IsNull() && !inputs.historyDepth.IsNull();
    GraphTexture historyLighting = inputs.historyLighting;
    GraphTexture historySpecular = inputs.historySpecular;
    GraphTexture historyDepth = inputs.historyDepth;
    if (!temporal) {
        auto black = CreateVoxelIrradianceBlack(graph);
        graphics::TextureDesc zeroDesc;
        zeroDesc.width = 1;
        zeroDesc.height = 1;
        zeroDesc.format = graphics::PixelFormat::R32Float;
        zeroDesc.usage = graphics::TextureUsage::Sampled;
        auto zero = graph.CreateTexture(zeroDesc, "VoxelTemporalDepthEmpty");
        const uint8 zeroBytes[4] = {};
        if (!black || !zero) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(!black ? black.Error()
                                                                        : zero.Error());
        }

        if (auto uploaded = graph.UploadTexture(zero.Value(), 0, Span<const uint8>(zeroBytes, 4));
            !uploaded) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(uploaded.Error());
        }

        historyLighting = black.Value();
        historySpecular = black.Value();
        historyDepth = zero.Value();
    }

    GraphTexture radiance = inputs.radiance;
    if (radiance.IsNull()) {
        graphics::TextureDesc emptyDesc;
        emptyDesc.dimension = graphics::TextureDimension::Texture3D;
        emptyDesc.width = 1;
        emptyDesc.height = 1;
        emptyDesc.format = VoxelRadianceFormat;
        emptyDesc.usage = graphics::TextureUsage::Sampled;
        auto empty = graph.CreateTexture(emptyDesc, "VoxelRadianceEmpty");
        const uint8 zero[8] = {};
        if (!empty) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(empty.Error());
        }

        if (auto uploaded = graph.UploadTexture(empty.Value(), 0, Span<const uint8>(zero, 8));
            !uploaded) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(uploaded.Error());
        }

        radiance = empty.Value();
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    // 반 해상도면 화면 AO는 키우는 pass가 쓰고 추적 pass에는 1×1 자리를 묶는다.
    GraphTexture tracedOcclusion = output.Value();
    if (halfTrace) {
        graphics::TextureDesc unusedDesc = outputDesc;
        unusedDesc.width = 1;
        unusedDesc.height = 1;
        auto unused = graph.CreateTexture(unusedDesc, "VoxelHalfTraceUnusedOcclusion");
        if (!unused) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(unused.Error());
        }

        tracedOcclusion = unused.Value();
    }

    auto write = graph.CreateTextureView(tracedOcclusion, writeDesc);
    auto irradianceWrite = graph.CreateTextureView(irradiance.Value(), writeDesc);
    auto specularWrite = graph.CreateTextureView(specular.Value(), writeDesc);
    auto depthWrite = graph.CreateTextureView(depthCopy.Value(), writeDesc);
    if (!irradianceWrite || !specularWrite || !depthWrite) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(
            !irradianceWrite ? irradianceWrite.Error()
                             : (!specularWrite ? specularWrite.Error() : depthWrite.Error()));
    }
    VoxelAmbientOcclusionParameters* parameters =
        graph.AllocateParameters<VoxelAmbientOcclusionParameters>();
    if (!write || parameters == nullptr) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(!write ? write.Error()
                                                                    : ErrorCode::OutOfMemory);
    }

    const bool gbuffer = !inputs.gbufferA.IsNull();
    parameters->voxelSceneDepth.texture = inputs.depth;
    parameters->voxelGBufferA.texture = gbuffer ? inputs.gbufferA : inputs.white;
    parameters->voxelInputOcclusion.texture = inputs.inputOcclusion;
    parameters->voxelBrickAtlasRead.texture = atlas;
    parameters->voxelPageTable.texture = inputs.pageTable;
    parameters->voxelLevels.view = levelsRead.Value();
    parameters->voxelOcclusionTarget.view = write.Value();
    parameters->voxelRadianceRead.texture = radiance;
    // 6방향 텍스처(36.6d절 BW5d — 끄면 radiance 자리)다.
    const bool directional =
        inputs.directional && !inputs.directionalOdd.IsNull() && !inputs.directionalEven.IsNull();
    parameters->voxelDirectionalOdd.texture = directional ? inputs.directionalOdd : radiance;
    parameters->voxelDirectionalEven.texture = directional ? inputs.directionalEven : radiance;
    parameters->voxelIrradianceTarget.view = irradianceWrite.Value();
    parameters->voxelGBufferB.texture = inputs.gbufferB.IsNull() ? inputs.white : inputs.gbufferB;
    parameters->voxelSpecularTarget.view = specularWrite.Value();
    parameters->voxelHistoryLighting.texture = historyLighting;
    parameters->voxelHistorySpecular.texture = historySpecular;
    parameters->voxelHistoryDepth.texture = historyDepth;
    parameters->voxelDepthTarget.view = depthWrite.Value();
    const bool sceneVelocity = temporal && !inputs.velocity.IsNull();
    // 속도 버퍼가 없으면 이 pass가 이미 선언한 GBufferA를 자리에 둔다.
    parameters->voxelSceneVelocity.texture =
        sceneVelocity ? inputs.velocity : parameters->voxelGBufferA.texture;

    VoxelAmbientOcclusionRecord record(*inputs.bindings);
    record.slotMap = opened.slotMap;
    record.resourceMap = opened.resources.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants.grid = {inputs.settings.levels, inputs.settings.pagesPerAxis,
                             inputs.settings.brickPoolResolution,
                             (gbuffer ? VoxelNormalFromGBuffer : VoxelNormalFromDepth) |
                                 (directional ? VoxelDirectionalFlag : 0u) |
                                 (sceneVelocity ? VoxelSceneVelocityFlag : 0u)};
    if (halfTrace) {
        const uint32 jitter = static_cast<uint32>(inputs.traceJitter.x & 1) |
                              (static_cast<uint32>(inputs.traceJitter.y & 1) << 1);
        record.constants.grid.w |= VoxelHalfTraceFlag | (jitter << VoxelHalfTraceJitterShift);
    }

    record.constants.trace = {inputs.settings.minVoxelSize, inputs.settings.coneMaxLength,
                              static_cast<float>(VoxelConeDistanceFalloff),
                              inputs.settings.ssaoAmount};
    record.constants.viewRect = {
        static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    record.constants.options = {traceRadiance ? 1u : 0u, traceSpecular ? 1u : 0u, 0u,
                                temporal ? 1u : 0u};
    record.constants.shading = {inputs.settings.specularAmplifier,
                                static_cast<float>(platform::PlatformMath::Cos(inputs.rotation)),
                                static_cast<float>(platform::PlatformMath::Sin(inputs.rotation)),
                                static_cast<float>(VoxelTemporalBlend)};
    record.groups =
        VoxelScreenGroups(halfTrace ? VoxelHalfTraceSize(inputs.renderSize) : inputs.renderSize);
    record.failures = inputs.bindFailures;
    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.depth, graphics::ResourceAccess::SrvCompute)
        .Texture(parameters->voxelGBufferA.texture, graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.inputOcclusion, graphics::ResourceAccess::SrvCompute)
        .Texture(atlas, graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.pageTable, graphics::ResourceAccess::SrvCompute)
        .BufferView(levelsRead.Value(), graphics::ResourceAccess::SrvCompute)
        .TextureView(write.Value(), graphics::ResourceAccess::UavCompute)
        .Texture(radiance, graphics::ResourceAccess::SrvCompute)
        .TextureView(irradianceWrite.Value(), graphics::ResourceAccess::UavCompute)
        .Texture(parameters->voxelGBufferB.texture, graphics::ResourceAccess::SrvCompute)
        .TextureView(specularWrite.Value(), graphics::ResourceAccess::UavCompute)
        .Texture(historyLighting, graphics::ResourceAccess::SrvCompute)
        .Texture(historyDepth, graphics::ResourceAccess::SrvCompute)
        .TextureView(depthWrite.Value(), graphics::ResourceAccess::UavCompute);
    if (historySpecular != historyLighting) {
        accesses.Texture(historySpecular, graphics::ResourceAccess::SrvCompute);
    }

    if (sceneVelocity) {
        accesses.Texture(inputs.velocity, graphics::ResourceAccess::SrvCompute);
    }

    if (directional) {
        accesses.Texture(inputs.directionalOdd, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.directionalEven, graphics::ResourceAccess::SrvCompute);
    }

    auto added = graph.AddPass(
        VoxelAmbientOcclusionPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVoxelAmbientOcclusion(pass, record); });
    if (!added) {
        return Result<VoxelAmbientOcclusionOutputs>::Failure(added.Error());
    }

    VoxelAmbientOcclusionOutputs outputs;
    outputs.occlusion = output.Value();
    outputs.irradiance = irradiance.Value();
    outputs.specular = specular.Value();
    outputs.historyLighting = irradiance.Value();
    outputs.historySpecular = specular.Value();
    outputs.depth = depthCopy.Value();
    if (halfTrace) {
        irradianceDesc.width = static_cast<uint32>(inputs.extent.x);
        irradianceDesc.height = static_cast<uint32>(inputs.extent.y);
        auto fullIrradiance = graph.CreateTexture(irradianceDesc, "VoxelIrradianceUpsampled");
        if (!fullIrradiance) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(fullIrradiance.Error());
        }

        // 반사를 추적하지 않으면 출력 반사도 1×1이다(추적 pass의 1×1은 읽기로 묶인다).
        if (traceSpecular) {
            specularDesc = irradianceDesc;
        }

        auto fullSpecular = graph.CreateTexture(specularDesc, "VoxelSpecularUpsampled");
        if (!fullSpecular) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(fullSpecular.Error());
        }

        outputs.irradiance = fullIrradiance.Value();
        outputs.specular = fullSpecular.Value();
        const VoxelHalfTrace traced{irradiance.Value(), specular.Value(), depthCopy.Value()};
        if (auto upsampled = AddVoxelUpsamplePass(graph, cache, shaders, opened, inputs, record,
                                                  traced, outputs);
            !upsampled) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(upsampled.Error());
        }
    }

    // 반투명 GI 볼륨(36.4e절 VC7a)은 같은 pipeline의 볼륨 모드(options.z = 격자 X) dispatch다.
    // AO·반사 대상은 쓰지 않는 1×1 자리다.
    const IntVec2 grid = VoxelTranslucencyGridSize(inputs.renderSize);
    if (inputs.translucencyVolume && traceRadiance && grid.x > 0 && grid.y > 0) {
        graphics::TextureDesc volumeDesc;
        volumeDesc.width = static_cast<uint32>(grid.x) * VoxelTranslucencySliceCount;
        volumeDesc.height = static_cast<uint32>(grid.y);
        volumeDesc.format = graphics::PixelFormat::RGBA16Float;
        volumeDesc.usage = graphics::TextureUsage::Storage;
        graphics::TextureDesc unusedDesc;
        unusedDesc.width = 1;
        unusedDesc.height = 1;
        unusedDesc.format = graphics::PixelFormat::RGBA8Unorm;
        unusedDesc.usage = graphics::TextureUsage::Storage;
        graphics::TextureDesc unusedHalfDesc = unusedDesc;
        unusedHalfDesc.format = graphics::PixelFormat::RGBA16Float;
        auto volume = graph.CreateTexture(volumeDesc, "VoxelTranslucencyVolume");
        auto unusedOcclusion = graph.CreateTexture(unusedDesc, "VoxelTranslucencyUnusedOcclusion");
        auto unusedSpecular =
            graph.CreateTexture(unusedHalfDesc, "VoxelTranslucencyUnusedSpecular");
        graphics::TextureDesc unusedDepthDesc = unusedDesc;
        unusedDepthDesc.format = graphics::PixelFormat::R32Float;
        auto unusedDepth = graph.CreateTexture(unusedDepthDesc, "VoxelTranslucencyUnusedDepth");
        if (!volume || !unusedOcclusion || !unusedSpecular || !unusedDepth) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(
                !volume            ? volume.Error()
                : !unusedOcclusion ? unusedOcclusion.Error()
                : !unusedSpecular  ? unusedSpecular.Error()
                                   : unusedDepth.Error());
        }

        auto volumeWrite = graph.CreateTextureView(volume.Value(), writeDesc);
        auto occlusionWrite = graph.CreateTextureView(unusedOcclusion.Value(), writeDesc);
        auto unusedSpecularWrite = graph.CreateTextureView(unusedSpecular.Value(), writeDesc);
        auto unusedDepthWrite = graph.CreateTextureView(unusedDepth.Value(), writeDesc);
        VoxelAmbientOcclusionParameters* volumeParameters =
            graph.AllocateParameters<VoxelAmbientOcclusionParameters>();
        if (!volumeWrite || !occlusionWrite || !unusedSpecularWrite || !unusedDepthWrite ||
            volumeParameters == nullptr) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(
                !volumeWrite           ? volumeWrite.Error()
                : !occlusionWrite      ? occlusionWrite.Error()
                : !unusedSpecularWrite ? unusedSpecularWrite.Error()
                                       : ErrorCode::OutOfMemory);
        }

        *volumeParameters = *parameters;
        volumeParameters->voxelOcclusionTarget.view = occlusionWrite.Value();
        volumeParameters->voxelIrradianceTarget.view = volumeWrite.Value();
        volumeParameters->voxelSpecularTarget.view = unusedSpecularWrite.Value();
        volumeParameters->voxelDepthTarget.view = unusedDepthWrite.Value();
        // 조명 볼륨은 history를 쓰지 않아 속도도 읽지 않는다. 선언한 GBufferA를 자리에 둔다.
        volumeParameters->voxelSceneVelocity.texture = parameters->voxelGBufferA.texture;
        VoxelAmbientOcclusionRecord volumeRecord = record;
        volumeRecord.parameters = volumeParameters;
        volumeRecord.constants.viewRect = {0u, 0u, volumeDesc.width, volumeDesc.height};
        volumeRecord.constants.options = {1u, 0u, static_cast<uint32>(grid.x), 0u};
        volumeRecord.groups =
            ComputeGroupCount{(volumeDesc.width + VoxelAmbientOcclusionGroupSide - 1) /
                                  VoxelAmbientOcclusionGroupSide,
                              (volumeDesc.height + VoxelAmbientOcclusionGroupSide - 1) /
                                  VoxelAmbientOcclusionGroupSide,
                              1u};
        GraphPassAccesses volumeAccesses(graph);
        volumeAccesses.Texture(inputs.depth, graphics::ResourceAccess::SrvCompute)
            .Texture(parameters->voxelGBufferA.texture, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.inputOcclusion, graphics::ResourceAccess::SrvCompute)
            .Texture(atlas, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.pageTable, graphics::ResourceAccess::SrvCompute)
            .BufferView(levelsRead.Value(), graphics::ResourceAccess::SrvCompute)
            .TextureView(occlusionWrite.Value(), graphics::ResourceAccess::UavCompute)
            .Texture(radiance, graphics::ResourceAccess::SrvCompute)
            .TextureView(volumeWrite.Value(), graphics::ResourceAccess::UavCompute)
            .Texture(parameters->voxelGBufferB.texture, graphics::ResourceAccess::SrvCompute)
            .TextureView(unusedSpecularWrite.Value(), graphics::ResourceAccess::UavCompute)
            .Texture(historyLighting, graphics::ResourceAccess::SrvCompute)
            .Texture(historyDepth, graphics::ResourceAccess::SrvCompute)
            .TextureView(unusedDepthWrite.Value(), graphics::ResourceAccess::UavCompute);
        if (historySpecular != historyLighting) {
            volumeAccesses.Texture(historySpecular, graphics::ResourceAccess::SrvCompute);
        }

        if (directional) {
            volumeAccesses.Texture(inputs.directionalOdd, graphics::ResourceAccess::SrvCompute)
                .Texture(inputs.directionalEven, graphics::ResourceAccess::SrvCompute);
        }

        auto volumeAdded = graph.AddPass(VoxelTranslucencyVolumePassName, GraphPassKind::Compute,
                                         GraphPassFlags::None, volumeAccesses,
                                         [volumeRecord](GraphPassContext& pass) noexcept {
                                             ExecuteVoxelAmbientOcclusion(pass, volumeRecord);
                                         });
        if (!volumeAdded) {
            return Result<VoxelAmbientOcclusionOutputs>::Failure(volumeAdded.Error());
        }

        outputs.translucencyVolume = volume.Value();
    }

    return Result<VoxelAmbientOcclusionOutputs>::Success(outputs);
}

Result<GraphTexture> CreateVoxelIrradianceBlack(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RGBA16Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "VoxelIrradianceBlack");
    if (!texture) {
        return texture;
    }

    const uint8 black[8] = {};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(black, 8));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

bool VoxelConeTracingDeviceSupported(const graphics::Device& device) noexcept {
    const graphics::PixelFormatCaps atlas = device.GetPixelFormatCaps(VoxelBrickAtlasFormat);
    const graphics::PixelFormatCaps table = device.GetPixelFormatCaps(VoxelPageTableFormat);
    // 재질 emissive atlas·slice 대상(RGBA16Float — storage 쓰기·렌더 타깃)이다(36.4b절 VC4a).
    const graphics::PixelFormatCaps half =
        device.GetPixelFormatCaps(graphics::PixelFormat::RGBA16Float);
    return device.Caps().features.computeShaders &&
           graphics::HasPixelFormatCaps(half, graphics::PixelFormatCaps::Sampled |
                                                  graphics::PixelFormatCaps::StorageWrite |
                                                  graphics::PixelFormatCaps::RenderTarget) &&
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
                                    Span<const VoxelizeInstance> instances,
                                    uint32* bindFailures) noexcept {
    if (opened.entries[VoxelOpacityIndex] == NoShaderSetEntry || atlas.IsNull() ||
        sections.IsEmpty() || bindFailures == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // dispatch 수(짝의 상한마다 하나 — 빈 section은 건너뛴다)를 먼저 센다.
    usize commandCount = 0;
    for (const VoxelizeSection& section : sections) {
        if ((section.indexBytes != VoxelIndexBytes16 && section.indexBytes != VoxelIndexBytes32) ||
            section.positionStride < VoxelPositionBytes || section.vertices.IsNull() ||
            section.indices.IsNull() || section.positionOffset > VoxelMaxConstantOffset ||
            section.indexOffset > VoxelMaxConstantOffset ||
            section.firstInstance > instances.Size() ||
            section.instanceCount > instances.Size() - section.firstInstance) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        commandCount += static_cast<usize>((VoxelizeWork(section) + VoxelizeWorkPerDispatch - 1) /
                                           VoxelizeWorkPerDispatch);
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
    auto matrices = engine_compute::UploadRawBuffer(graph, engine_compute::BytesOf(instances),
                                                    "VoxelInstances");
    if (!write || !commands || !views || !matrices) {
        return Result<void>::Failure(!write      ? write.Error()
                                     : !matrices ? matrices.Error()
                                                 : ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute)
        .BufferView(matrices.Value(), graphics::ResourceAccess::SrvCompute);
    usize viewCount = 0;
    usize written = 0;
    const VoxelizeSection* previous = nullptr;
    VoxelizeParameters* parameters = nullptr;
    for (const VoxelizeSection& section : sections) {
        const uint64 work = VoxelizeWork(section);
        if (work == 0) {
            continue;
        }

        // 같은 메시의 section은 이어서 온다. 자원 묶음을 나눠 쓴다.
        if (previous == nullptr || previous->vertices != section.vertices ||
            previous->indices != section.indices) {
            auto positions = RawViewOnce(graph, views.Value(), viewCount, section.vertices);
            auto indices = RawViewOnce(graph, views.Value(), viewCount, section.indices);
            parameters = graph.AllocateParameters<VoxelizeParameters>();
            if (!positions || !indices || parameters == nullptr) {
                return Result<void>::Failure(!positions ? positions.Error()
                                             : !indices ? indices.Error()
                                                        : ErrorCode::OutOfMemory);
            }

            parameters->voxelPositions.view = positions.Value();
            parameters->voxelIndices.view = indices.Value();
            parameters->voxelInstances.view = matrices.Value();
            parameters->voxelBrickAtlas.view = write.Value();
            previous = &section;
        }

        VoxelizeConstants constants{};
        constants.mesh = {static_cast<uint32>(section.positionOffset), section.positionStride,
                          static_cast<uint32>(section.indexOffset), section.indexBytes};
        constants.brick = BrickOriginConstant(section.brickOrigin);
        for (uint64 first = 0; first < work; first += VoxelizeWorkPerDispatch) {
            const uint32 count =
                static_cast<uint32>(math::Min(VoxelizeWorkPerDispatch, work - first));
            VoxelizeCommand& command = commands.Value()[written++];
            command.constants = constants;
            command.constants.range = {section.firstIndex, section.triangleCount,
                                       section.firstInstance +
                                           static_cast<uint32>(first / section.triangleCount),
                                       static_cast<uint32>(first % section.triangleCount)};
            command.constants.brick.w = count;
            command.parameters = parameters;
            command.groups = ComputeGroupCount{
                (count + VoxelizeThreadsPerGroup - 1) / VoxelizeThreadsPerGroup, 1u, 1u};
        }
    }

    for (usize index = 0; index < viewCount; ++index) {
        accesses.BufferView(views.Value()[index].view, graphics::ResourceAccess::SrvCompute);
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
