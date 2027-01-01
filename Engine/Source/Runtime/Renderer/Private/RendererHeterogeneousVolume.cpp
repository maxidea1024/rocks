#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/HeterogeneousVolumeAvsm.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/HeterogeneousVolumeShadowGpu.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RowCustomPrimitiveData.h>
#include <Renderer/SkyAtmosphereGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "PostPassHelpers.h"
#include "RendererHeterogeneousVolumeShared.h"
#include "RendererMaterialDraw.h"

// 이종 볼륨 pass다(Docs/Design/Renderer 47.5b절 HV2 — UE
// HeterogeneousVolumesLiveShadingPipeline.cpp RenderWithTransmittanceVolumePipeline,
// HeterogeneousVolumes.cpp Composite). 휘도 타깃(축소 배율로 줄인 크기 — 47.5d절 HV5)을 (0, 0, 0,
// 1)로 지우고 가까운 볼륨부터 머티리얼 단일 산란 CS를 하나씩 돌린 뒤(앞 볼륨의 투과율이 뒤 볼륨의
// 시작 투과율이다) 업샘플·필터 CS가 늘리고 합성 PS가 장면 색에 섞는다. holdout 볼륨은 holdout
// 타깃에 쓰고 두 번째 합성 PS가 장면 alpha에 더한다.
namespace rocks::render {

namespace {

TraceScopeName HeterogeneousVolumeClearPassName("Renderer.HeterogeneousVolumeClear");
TraceScopeName HeterogeneousVolumePassName("Renderer.HeterogeneousVolume");
TraceScopeName HeterogeneousVolumeCachePassName("Renderer.HeterogeneousVolumeLightingCache");
TraceScopeName
    HeterogeneousVolumeAmbientOcclusionPassName("Renderer.HeterogeneousVolumeAmbientOcclusion");
TraceScopeName HeterogeneousVolumeIndirectPassName("Renderer.HeterogeneousVolumeIndirect");
TraceScopeName
    HeterogeneousVolumeCacheClearPassName("Renderer.HeterogeneousVolumeLightingCacheClear");
TraceScopeName HeterogeneousVolumeComposePassName("Renderer.HeterogeneousVolumeCompose");
TraceScopeName HeterogeneousVolumeHoldoutClearPassName("Renderer.HeterogeneousVolumeHoldoutClear");
TraceScopeName
    HeterogeneousVolumeHoldoutComposePassName("Renderer.HeterogeneousVolumeHoldoutCompose");
TraceScopeName HeterogeneousVolumeUpsamplePassName("Renderer.HeterogeneousVolumeUpsample");
TraceScopeName HeterogeneousVolumeFilterPassName("Renderer.HeterogeneousVolumeFilter");
TraceScopeName HeterogeneousVolumeShadowClearPassName("Renderer.HeterogeneousVolumeShadowClear");
TraceScopeName HeterogeneousVolumeShadowMapPassName("Renderer.HeterogeneousVolumeShadowMap");
TraceScopeName HeterogeneousVolumeAvsmClearPassName("Renderer.HeterogeneousVolumeAvsmClear");
TraceScopeName
    HeterogeneousVolumeAvsmShadowMapPassName("Renderer.HeterogeneousVolumeAvsmShadowMap");
TraceScopeName HeterogeneousVolumeAvsmCombinePassName("Renderer.HeterogeneousVolumeAvsmCombine");
TraceScopeName HeterogeneousVolumeAvsmCompressPassName("Renderer.HeterogeneousVolumeAvsmCompress");
TraceScopeName
    HeterogeneousVolumeBeerCameraClearPassName("Renderer.HeterogeneousVolumeBeerCameraClear");
TraceScopeName HeterogeneousVolumeBeerToAvsmPassName("Renderer.HeterogeneousVolumeBeerToAvsm");
TraceScopeName HeterogeneousVolumeBakePassName("Renderer.HeterogeneousVolumeBake");
TraceScopeName
    HeterogeneousVolumePreshadedCachePassName("Renderer.HeterogeneousVolumePreshadedLightingCache");
TraceScopeName HeterogeneousVolumePreshadedPassName("Renderer.HeterogeneousVolumePreshaded");

// 휘도 타깃 형식이다(UE PF_FloatRGBA — rgb 휘도 × 노출 전 배율, a 회색 투과율).
constexpr graphics::PixelFormat HeterogeneousVolumeRadianceFormat =
    graphics::PixelFormat::RGBA16Float;
// holdout 타깃 형식이다(47.5d절 HV5 — UE PF_R8, 결정: storage 읽기·쓰기가 장치마다 되는 R32Float).
constexpr graphics::PixelFormat HeterogeneousVolumeHoldoutFormat = graphics::PixelFormat::R32Float;

} // namespace

// 단일 산란 CS의 파이프라인 이름 표다: 메시 pass 이름에서 skin slot을 광원 번호 목록으로
// 바꾸고(CS는 정점 입력이 없어 skin을 읽지 않는다 — 구름 추적 CS와 같은 방식) 쓰기 slot 0이 휘도
// 타깃이다.
graphics::PipelineBindingNames HeterogeneousVolumeBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[SkinDataSlot] = HeterogeneousVolumeLightsName;
    names.writableTextures[0] = HeterogeneousVolumeRadianceOutputName;
    // holdout 타깃·장면 velocity다(47.5d절 HV5 — 쓰지 않는 view는 1×1).
    names.writableTextures[1] = HeterogeneousVolumeHoldoutOutputName;
    names.writableTextures[2] = HeterogeneousVolumeVelocityOutputName;
    // Beer 카메라 텍스처다(47.5e절 HV6c1 — hvLights.z가 0이면 쓰지 않는 1×1).
    names.writableTextures[3] = HeterogeneousVolumeBeerCameraOutputName;
    return names;
}

namespace {

// 조명 캐시 CS의 이름 표다(47.5c절 HV3 — 단일 산란과 같고 쓰기 slot 0이 캐시 3D 텍스처).
graphics::PipelineBindingNames HeterogeneousVolumeCacheBindingNames() noexcept {
    graphics::PipelineBindingNames names = HeterogeneousVolumeBindingNames();
    names.writableTextures[0] = HeterogeneousVolumeLightingCacheOutputName;
    names.writableTextures[1] = {};
    names.writableTextures[2] = {};
    names.writableTextures[3] = {};
    return names;
}

// 굽기 CS의 이름 표다(47.5f절 HV7a — 단일 산란과 같고 쓰기 slot 0·1·2가 소멸·발광·albedo 3D
// 텍스처).
graphics::PipelineBindingNames HeterogeneousVolumeBakeBindingNames() noexcept {
    graphics::PipelineBindingNames names = HeterogeneousVolumeBindingNames();
    names.writableTextures[0] = HeterogeneousVolumeBakeExtinctionOutputName;
    names.writableTextures[1] = HeterogeneousVolumeBakeEmissionOutputName;
    names.writableTextures[2] = HeterogeneousVolumeBakeAlbedoOutputName;
    names.writableTextures[3] = {};
    return names;
}

// MaterialGpu::heterogeneousVolumeBakeConstants 칸 수와 같다.
static_assert(HeterogeneousVolumeBakeFormatCount == 3,
              "MaterialGpu holds one bake shader per HeterogeneousVolumeBakeFormat");

// 구운 텍스처 형식의 굽기 퍼뮤테이션이다(47.5f절 HV7a — HeterogeneousVolumePreshadingFormat의
// 값만 온다).
HeterogeneousVolumeBakeFormat
HeterogeneousVolumeBakeFormatOf(graphics::PixelFormat format) noexcept {
    switch (format) {
    case graphics::PixelFormat::R16Float:
        return HeterogeneousVolumeBakeFormat::R16Float;
    case graphics::PixelFormat::RGBA16Float:
        return HeterogeneousVolumeBakeFormat::Rgba16Float;
    default:
        return HeterogeneousVolumeBakeFormat::R11G11B10Float;
    }
}

// 쓰기 slot 1·2·3이다(없으면 null — 47.5f절 HV7a의 굽기 CS는 발광·albedo, 단일 산란 CS는
// holdout·velocity·Beer 카메라 텍스처).
struct HeterogeneousVolumeWrites {
    GraphTextureView slot1;
    GraphTextureView slot2;
    GraphTextureView slot3;
};

// Beer 그림자 맵 CS의 이름 표다(47.5e절 HV6a — 단일 산란과 같고 쓰기 slot 0·1이 RGBA16Float·
// RGBA32Float 맵 배열).
graphics::PipelineBindingNames HeterogeneousVolumeShadowBindingNames() noexcept {
    graphics::PipelineBindingNames names = HeterogeneousVolumeBindingNames();
    names.writableTextures[0] = HeterogeneousVolumeShadowMapOutputName;
    names.writableTextures[1] = HeterogeneousVolumeShadowMapOutput32Name;
    names.writableTextures[2] = {};
    names.writableTextures[3] = {};
    return names;
}

// AVSM 그림자 맵 CS의 이름 표다(47.5e절 HV6b — 단일 산란과 같고 쓰기 텍스처 없이 쓰기 버퍼 slot 0이
// linked list다. 쓰기 텍스처와 쓰기 버퍼는 slot 번호 공간이 같다).
graphics::PipelineBindingNames HeterogeneousVolumeAvsmShadowBindingNames() noexcept {
    graphics::PipelineBindingNames names = HeterogeneousVolumeBindingNames();
    names.writableTextures[0] = {};
    names.writableTextures[1] = {};
    names.writableTextures[2] = {};
    names.writableTextures[3] = {};
    names.writableBuffers[0] = HeterogeneousVolumeAvsmLinkedListOutputName;
    return names;
}

// AVSM 합치기·압축 CS의 이름 표다(47.5e절 HV6b — list 입력 둘, 쓰기 버퍼 하나).
graphics::PipelineBindingNames HeterogeneousVolumeAvsmBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = HeterogeneousVolumeAvsmListInput0Name;
    names.bufferViews[1] = HeterogeneousVolumeAvsmListInput1Name;
    names.writableBuffers[0] = HeterogeneousVolumeAvsmOutputName;
    return names;
}

// holdout 합성 섞기다(47.5d절 HV5 — UE SurfaceOpacity + VolumeOpacity: alpha만 One·One).
constexpr graphics::ColorTargetBlend HeterogeneousVolumeHoldoutComposeBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::Zero;
    blend.destinationColor = graphics::BlendFactor::One;
    blend.sourceAlpha = graphics::BlendFactor::One;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Alpha;
    return blend;
}

// 합성 섞기다(UE RWColor.rgb = Radiance + Color × T, RWColor.a = Color.a × T — One·SrcAlpha,
// 알파 Zero·SrcAlpha).
constexpr graphics::ColorTargetBlend HeterogeneousVolumeComposeBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::SourceAlpha;
    return blend;
}

// 볼륨 하나의 dispatch다(그래프 arena).
struct HeterogeneousVolumeRecord {
    explicit HeterogeneousVolumeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const ShaderBindingMap* constantMap = nullptr;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    HeterogeneousVolumeConstants constants{};
    GraphTextureView output;
    // 쓰기 slot 1·2·3이다: 단일 산란 CS는 holdout·velocity(47.5d절 HV5)·Beer 카메라 텍스처(47.5e절
    // HV6c1), 그림자 맵 CS는 RGBA32Float 맵 배열(47.5e절 HV6a — slot 1만), 캐시 CS는 null이다.
    GraphTextureView write1;
    GraphTextureView write2;
    GraphTextureView write3;
    // 쓰기 버퍼 slot 0이다(AVSM 그림자 맵 CS의 linked list — 47.5e절 HV6b, 그때 output은 null).
    GraphBufferView outputBuffer;
    uint32 groupsX = 0;
    uint32 groupsY = 0;
    uint32 groupsZ = 1;
    uint32* failures = nullptr;
};

void ExecuteHeterogeneousVolume(GraphPassContext& pass,
                                const HeterogeneousVolumeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const MaterialDraw& material = *record.material;
    const MeshDrawConstants draw{};
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(&record.constants),
                                  sizeof(record.constants));
    // 실패한 첫 묶기를 남긴다(원인을 모르면 고칠 수 없다).
    const char* failed = nullptr;
    if (!record.bindings.Apply(commands, material.slotMap)) {
        failed = "shared constants";
    } else if (!pass.SetParameters(*material.resourceMap, record.parameters)) {
        failed = "scene resources";
    } else if (!BindMaterial(pass, material)) {
        failed = "material constants or textures";
    } else if (!commands.SetDrawConstants(graphics::DrawConstantBytes(draw))) {
        failed = "draw constants";
    } else {
        for (const ShaderConstantPlacement& placement : record.constantMap->Placements()) {
            if (!commands.SetConstantData(ShaderStageOfBit(placement.stage), placement.slot,
                                          bytes)) {
                failed = "volume constants";
                break;
            }
        }
    }

    if (failed != nullptr) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 타깃은 지운 "볼륨 없음" 값이다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume could not bind its {What}; the volume is "
                       "not drawn this frame",
                       failed);
        }

        return;
    }

    if (!record.output.IsNull()) {
        commands.SetWritableTexture(0, pass.View(record.output));
    }

    if (!record.outputBuffer.IsNull()) {
        commands.SetWritableBufferView(0, pass.View(record.outputBuffer));
    }

    if (!record.write1.IsNull()) {
        commands.SetWritableTexture(1, pass.View(record.write1));
    }

    if (!record.write2.IsNull()) {
        commands.SetWritableTexture(2, pass.View(record.write2));
    }

    if (!record.write3.IsNull()) {
        commands.SetWritableTexture(3, pass.View(record.write3));
    }

    commands.Dispatch(record.groupsX, record.groupsY, record.groupsZ);
}

// 합성 pass 기록이다.
struct HeterogeneousVolumeComposeRecord {
    explicit HeterogeneousVolumeComposeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const HeterogeneousVolumeComposeParameters* parameters = nullptr;
    HeterogeneousVolumeComposeConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

void ExecuteHeterogeneousVolumeCompose(GraphPassContext& pass,
                                       const HeterogeneousVolumeComposeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    const char* failed = nullptr;
    if (!record.bindings.Apply(commands, record.slotMap)) {
        failed = "shared constants";
    } else if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
        failed = "resources";
    } else if (!commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        failed = "draw constants";
    }

    if (failed != nullptr) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume compose could not bind its {What}; the "
                       "volumes are not composed this frame",
                       failed);
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

// 휘도·holdout 형식이 storage 읽기·쓰기(UE typed UAV load)를, velocity 형식이 storage 쓰기를
// 갖는가다 (47.5d절 HV5 — 단일 산란 CS가 셋을 늘 묶는다).
bool HeterogeneousVolumeStorageReadWrite(graphics::Device& device) noexcept {
    const graphics::PixelFormatCaps readWrite =
        graphics::PixelFormatCaps::StorageRead | graphics::PixelFormatCaps::StorageWrite;
    return graphics::HasPixelFormatCaps(
               device.GetPixelFormatCaps(HeterogeneousVolumeRadianceFormat), readWrite) &&
           graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(HeterogeneousVolumeHoldoutFormat),
                                        readWrite) &&
           graphics::HasPixelFormatCaps(
               device.GetPixelFormatCaps(RendererSceneVelocityFormatOf(device.Info().backend)),
               graphics::PixelFormatCaps::StorageWrite);
}

// 업샘플·필터 CS 한 번의 기록이다(47.5d절 HV5).
struct HeterogeneousVolumeUpsampleRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const HeterogeneousVolumeUpsampleParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    HeterogeneousVolumeUpsampleConstants constants{};
    uint32 groupsX = 0;
    uint32 groupsY = 0;
    uint32* failures = nullptr;
};

graphics::PipelineBindingNames HeterogeneousVolumeUpsampleBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = HeterogeneousVolumeUpsampleTargetName;
    return names;
}

// 업샘플 또는 필터 CS 하나를 넣는다: source를 읽어 target(사각형 rect 크기만큼)에 쓴다.
Result<void> AddHeterogeneousVolumeUpsampleDispatch(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
    const ShaderResourceMap& resourceMap, GraphTexture source, GraphTexture target,
    const HeterogeneousVolumeUpsampleConstants& constants, TraceScopeName& name) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.drawConstantBytes = sizeof(HeterogeneousVolumeUpsampleConstants);
    request.state.bindings = HeterogeneousVolumeUpsampleBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume upsample pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(target, writeDesc);
    auto* parameters = graph.AllocateParameters<HeterogeneousVolumeUpsampleParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!write || parameters == nullptr || !failures) {
        return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->heterogeneousVolumeUpsampleSource.texture = source;
    parameters->heterogeneousVolumeUpsampleTarget.view = write.Value();
    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<HeterogeneousVolumeUpsampleParameters>(), parameters,
            &resourceMap);
        !collected) {
        return collected;
    }

    HeterogeneousVolumeUpsampleRecord record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants = constants;
    const uint32 group = HeterogeneousVolumeGroupSize;
    record.groupsX = (static_cast<uint32>(constants.rect.z) + group - 1) / group;
    record.groupsY = (static_cast<uint32>(constants.rect.w) + group - 1) / group;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 결과는 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer heterogeneous volume upsample could not bind its "
                               "resources; the volumes are undefined this frame");
                }

                return;
            }

            commands.Dispatch(record.groupsX, record.groupsY, 1);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<HeterogeneousVolumeUintBuffer>
CreateHeterogeneousVolumeUintBuffer(RenderGraph& graph, uint64 count, const char* name) noexcept {
    using ResultType = Result<HeterogeneousVolumeUintBuffer>;
    graphics::BufferDesc desc;
    desc.size = (count > 0 ? count : 1) * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return ResultType::Failure(buffer.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::R32Uint;
    viewDesc.access = graphics::ViewAccess::Read;
    auto read = graph.CreateBufferView(buffer.Value(), viewDesc);
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateBufferView(buffer.Value(), viewDesc);
    if (!read || !write) {
        return ResultType::Failure(!read ? read.Error() : write.Error());
    }

    return ResultType::Success(HeterogeneousVolumeUintBuffer{read.Value(), write.Value()});
}

namespace {

// AVSM view 버퍼를 0(노드 0개 — 어느 거리에서 읽어도 투과율 1)으로 지우는 pass다. 실패하면
// 그래프마다 Error 한 번이다.
Result<void> AddHeterogeneousVolumeAvsmClear(RenderGraph& graph, GraphBufferView target) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    uint32* failed = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.BufferView(target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        HeterogeneousVolumeAvsmClearPassName, GraphPassKind::Compute, GraphPassFlags::None,
        accesses, [target, failed](GraphPassContext& pass) noexcept {
            auto cleared = pass.Commands().ClearWritableBufferView(pass.View(target), 0u);
            if (!cleared && platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer heterogeneous volume adaptive shadow map buffer could not be "
                           "cleared ({Error}); its contents are undefined this frame",
                           ErrorCodeName(cleared.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// AVSM 합치기·압축 CS 한 번의 기록이다(47.5e절 HV6b).
struct HeterogeneousVolumeAvsmRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const HeterogeneousVolumeAvsmParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    HeterogeneousVolumeAvsmConstants constants{};
    uint32 groupsX = 0;
    uint32 groupsY = 0;
    uint32 faces = 0;
    uint32* failures = nullptr;
};

// 합치기·압축·Beer 변환 CS 하나를 넣는다: input0(·input1 — 압축은 null)이나 Beer 카메라
// 텍스처(변환만 — 나머지는 null)를 읽어 output에 쓴다. 맵 픽셀마다 스레드 하나((⌈w/8⌉, ⌈h/8⌉,
// n) 묶음)다.
Result<void> AddHeterogeneousVolumeAvsmDispatch(RenderGraph& graph, PipelineCache& cache,
                                                ShaderSet& shaders, uint32 entry,
                                                const ShaderResourceMap& resourceMap,
                                                GraphBufferView input0, GraphBufferView input1,
                                                GraphTexture beerInput, GraphBufferView output,
                                                const HeterogeneousVolumeAvsmConstants& constants,
                                                TraceScopeName& name) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.drawConstantBytes = sizeof(HeterogeneousVolumeAvsmConstants);
    request.state.bindings = HeterogeneousVolumeAvsmBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume adaptive shadow map pipeline could not be "
                   "created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto* parameters = graph.AllocateParameters<HeterogeneousVolumeAvsmParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->heterogeneousVolumeAvsmListInput0.view = input0;
    parameters->heterogeneousVolumeAvsmListInput1.view = input1;
    parameters->heterogeneousVolumeAvsmOutput.view = output;
    parameters->heterogeneousVolumeBeerCameraInput.texture = beerInput;
    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<HeterogeneousVolumeAvsmParameters>(), parameters,
            &resourceMap);
        !collected) {
        return collected;
    }

    HeterogeneousVolumeAvsmRecord record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants = constants;
    record.groupsX =
        (constants.avsmMap.x + HeterogeneousVolumeGroupSize - 1) / HeterogeneousVolumeGroupSize;
    record.groupsY =
        (constants.avsmMap.y + HeterogeneousVolumeGroupSize - 1) / HeterogeneousVolumeGroupSize;
    record.faces = constants.avsmMap.z;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 결과는 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer heterogeneous volume adaptive shadow map pass could not "
                               "bind its resources; the shadows are undefined this frame");
                }

                return;
            }

            commands.Dispatch(record.groupsX, record.groupsY, record.faces);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// 업샘플 반복이다(47.5d절 HV5 — UE CompositeHeterogeneousVolumes :1598–1677). 단계마다 이번 배율
// i로 축소 사각형 ceil(render ÷ f)·min ceil(view min ÷ f)를 i배 한 사각형에 업샘플하고, 필터 방식이
// 0이 아니면 같은 크기 새 텍스처에 거른다. 마지막 텍스처를 돌려준다.
Result<GraphTexture> AddHeterogeneousVolumeUpsamplePasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const HeterogeneousVolumeUpsampleShaders& upsample, const RenderView& view,
    const HeterogeneousVolumeSettings& settings, GraphTexture source, IntVec2 sourceSize,
    int32 factor, const HeterogeneousVolumeUpsamplePlan& plan) noexcept {
    using ResultType = Result<GraphTexture>;
    const int32 upsampleMode = HeterogeneousVolumeUpsampleMode(settings);
    const int32 filterMode = HeterogeneousVolumeFilterMode(settings);
    const int32 filterWidth = HeterogeneousVolumeFilterWidth(settings);
    GraphTexture current = source;
    IntVec2 currentSize = sourceSize;
    int32 remaining = factor;
    for (uint32 index = 0; index < plan.stepCount; ++index) {
        const int32 step = plan.steps[index];
        const IntVec2 scaledRect = HeterogeneousVolumeDownsampledSize(view.renderSize, remaining);
        const IntVec2 scaledMin = HeterogeneousVolumeDownsampledSize(view.viewRectMin, remaining);
        const IntVec2 size(currentSize.x * step, currentSize.y * step);
        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(size.x);
        desc.height = static_cast<uint32>(size.y);
        desc.format = HeterogeneousVolumeRadianceFormat;
        desc.usage = graphics::TextureUsage::Storage;
        auto upsampled = graph.CreateTexture(desc, "HeterogeneousVolumeUpsample");
        if (!upsampled) {
            return ResultType::Failure(upsampled.Error());
        }

        HeterogeneousVolumeUpsampleConstants constants{};
        constants.rect = {scaledMin.x * step, scaledMin.y * step, scaledRect.x * step,
                          scaledRect.y * step};
        constants.controls = {step, upsampleMode, 0, 0};
        constants.extent = {size.x, size.y, currentSize.x, currentSize.y};
        if (auto added = AddHeterogeneousVolumeUpsampleDispatch(
                graph, cache, shaders, upsample.upsampleEntry, *upsample.upsampleMap, current,
                upsampled.Value(), constants, HeterogeneousVolumeUpsamplePassName);
            !added) {
            return ResultType::Failure(added.Error());
        }

        current = upsampled.Value();
        if (filterMode != 0) {
            auto filtered = graph.CreateTexture(desc, "HeterogeneousVolumeFilter");
            if (!filtered) {
                return ResultType::Failure(filtered.Error());
            }

            constants.controls = {1, filterMode, filterWidth, 0};
            constants.extent = {size.x, size.y, size.x, size.y};
            if (auto added = AddHeterogeneousVolumeUpsampleDispatch(
                    graph, cache, shaders, upsample.filterEntry, *upsample.filterMap, current,
                    filtered.Value(), constants, HeterogeneousVolumeFilterPassName);
                !added) {
                return ResultType::Failure(added.Error());
            }

            current = filtered.Value();
        }

        currentSize = size;
        remaining /= step;
    }

    return ResultType::Success(current);
}

// 조명 캐시(47.5c절 HV3)나 가림 볼륨(47.5h절 HV4)의 3D 텍스처다(휘도 타깃과 같은 RGBA16Float, mip
// 하나).
Result<GraphTexture> CreateHeterogeneousVolumeCache(RenderGraph& graph, const IntVec3& size,
                                                    const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.depth = static_cast<uint32>(size.z);
    desc.format = HeterogeneousVolumeRadianceFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

// 쓰기 텍스처 clear 기록이다(캐시 — UE AddClearUAVPass Black, 그림자 맵 배열 — 47.5e절 clear 값).
struct HeterogeneousVolumeTextureClearRecord {
    graphics::Device* device = nullptr;
    ShaderSet* shaders = nullptr;
    PipelineCache* cache = nullptr;
    GraphTextureView target;
    WritableTextureRegion region;
    ClearValue value = ClearValue::Float(0.0f, 0.0f, 0.0f, 0.0f);
    const char* what = nullptr;
    uint32* failures = nullptr;
};

// target(크기 size — 배열은 z가 층 수)을 value로 지우는 pass다. 실패하면 그래프마다 Error 한
// 번(what이 대상 이름)이다.
Result<void> AddHeterogeneousVolumeTextureClear(RenderGraph& graph, graphics::Device& device,
                                                ShaderSet& shaders, PipelineCache& cache,
                                                GraphTextureView target, const IntVec3& size,
                                                const ClearValue& value, TraceScopeName& name,
                                                const char* what) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    HeterogeneousVolumeTextureClearRecord record;
    record.device = &device;
    record.shaders = &shaders;
    record.cache = &cache;
    record.target = target;
    record.region.width = static_cast<uint32>(size.x);
    record.region.height = static_cast<uint32>(size.y);
    record.region.depth = static_cast<uint32>(size.z);
    record.value = value;
    record.what = what;
    record.failures = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.TextureView(target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            auto cleared = ClearWritableTexture(*record.device, pass.Commands(), *record.shaders,
                                                *record.cache, pass.View(record.target),
                                                record.value, record.region);
            if (!cleared && platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer heterogeneous volume {What} could not be cleared ({Error}); "
                           "its contents are undefined this frame",
                           record.what, ErrorCodeName(cleared.Error()));
            }
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

// 캐시 CS 묶음 수다(올림 — UE DivideAndRoundUp(·, 4)).
uint32 HeterogeneousVolumeCacheGroups(int32 size) noexcept {
    const uint32 group = static_cast<uint32>(HeterogeneousVolumeLightingCacheGroupSize);
    return (static_cast<uint32>(size) + group - 1) / group;
}

} // namespace

uint32 HeterogeneousVolumeGroups(int32 size) noexcept {
    return (static_cast<uint32>(size) + HeterogeneousVolumeGroupSize - 1) /
           HeterogeneousVolumeGroupSize;
}

// 컴포넌트의 값을 dispatch 상수에 넣는다(58.5절). 메시 행과 같은 규칙으로 비유한 값을 0으로 바꾼다.
void FillHeterogeneousVolumeCustomData(const RenderHeterogeneousVolumeDesc& desc,
                                       HeterogeneousVolumeConstants& constants) noexcept {
    static_assert(sizeof(constants.hvCustomPrimitiveData) == sizeof(desc.customPrimitiveData),
                  "The dispatch constants must hold every custom primitive data value");
    RowCustomPrimitiveData data;
    data.Reset(Span<const float>(desc.customPrimitiveData, RenderMaxCustomPrimitiveData), 0);
    const Span<const float> values = data.Current();
    const auto valueAt = [&values](usize index) noexcept {
        return index < values.Size() ? values[index] : 0.0f;
    };
    for (usize first = 0; first < RenderMaxCustomPrimitiveData; first += 4) {
        constants.hvCustomPrimitiveData[first / 4] = {valueAt(first), valueAt(first + 1),
                                                      valueAt(first + 2), valueAt(first + 3)};
    }
}

HeterogeneousVolumeConstants MakeHeterogeneousVolumeConstants(
    const HeterogeneousVolumeViewItem& item, const HeterogeneousVolumeSettings& settings,
    const RenderView& view, HeterogeneousVolumeLightingCache mode,
    const HeterogeneousVolumeDispatchFlags& flags, bool holdout) noexcept {
    HeterogeneousVolumeConstants constants{};
    const RenderHeterogeneousVolumeDesc& desc = item.desc;
    // A × B는 A를 먼저 적용한다(instance → local → world → translated world).
    const Mat4d instanceToWorld = desc.instanceToLocal * desc.localToWorld;
    const Mat4d toTranslated = instanceToWorld * Mat4d::Translation(-view.cameraLocation);
    constants.hvLocalToTranslated = ToShaderMatrix(toTranslated);
    // 역행렬이 없으면(크기 0 축) 호출자가 그 볼륨을 건너뛴다.
    auto inverse = toTranslated.TryInverse();
    constants.hvTranslatedToLocal = ToShaderMatrix(inverse ? inverse.Value() : Mat4d::Identity());
    const Vec3d origin = instanceToWorld.GetTranslation();
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    SplitDoubleFloat(origin, high, low);
    Mat4d relative = instanceToWorld;
    relative.m[12] = origin.x - static_cast<double>(high.x);
    relative.m[13] = origin.y - static_cast<double>(high.y);
    relative.m[14] = origin.z - static_cast<double>(high.z);
    constants.hvLocalToRelative = ToShaderMatrix(relative);
    constants.hvPositionHigh = {high.x, high.y, high.z, 0.0f};
    constants.hvBoundsOrigin = {desc.localBoundsOrigin.x, desc.localBoundsOrigin.y,
                                desc.localBoundsOrigin.z, settings.maxTraceDistance};
    const int32 maxSteps = settings.maxStepCount > 0 ? settings.maxStepCount : 1;
    constants.hvBoundsExtent = {desc.localBoundsExtent.x, desc.localBoundsExtent.y,
                                desc.localBoundsExtent.z, static_cast<float>(maxSteps)};
    constants.hvResolution = {static_cast<float>(desc.voxelResolution.x),
                              static_cast<float>(desc.voxelResolution.y),
                              static_cast<float>(desc.voxelResolution.z), 0.0f};
    // CLOD 계수(47.5d절 HV5 — UE StepFactor·ShadowStepFactor × CalcLODFactor(LOD, bias))다.
    const float lodFactor = HeterogeneousVolumeLodFactor(item.lod.lod, item.lod.bias);
    constants.hvSteps = {settings.stepSize, desc.stepFactor * lodFactor, settings.shadowStepSize,
                         desc.shadowStepFactor * lodFactor};
    constants.hvLights = {item.lightOffset, item.lightCount, 0u, 0u};
    // 캐시 없음·발광과 투과율 적용이 기본이다(47.5c절 — 호출자가 pass마다 바꾼다).
    constants.hvLightingCache = {0.0f, 0.0f, 0.0f, 0.0f};
    constants.hvCacheVoxelMin = {0u, 0u, 0u, static_cast<uint32>(mode)};
    constants.hvCacheVoxelMax = {0u, 0u, 0u, 1u};
    constants.hvShadow = {settings.maxShadowTraceDistance, 0.0f, 0.0f, 0.0f};
    // 안개 배수(47.5d절 HV5 — UE가 광원마다 pass를 돌고 pass마다 같은 안개 몫을 더한다): 방식 0은
    // 광원 수, 방식 1은 dispatch마다 광원 하나(없으면 0), 방식 2는 1이다.
    float fogMultiplier = 1.0f;
    if (mode == HeterogeneousVolumeLightingCache::Off) {
        fogMultiplier = static_cast<float>(item.lightCount);
    } else if (mode == HeterogeneousVolumeLightingCache::Transmittance) {
        fogMultiplier = item.lightCount > 0 ? 1.0f : 0.0f;
    }

    constants.hvFog = {fogMultiplier,
                       static_cast<float>(HeterogeneousVolumeFogInscatteringMode(settings)),
                       settings.heightFog ? 1.0f : 0.0f, settings.volumetricFog ? 1.0f : 0.0f};
    constants.hvView = {static_cast<uint32>(flags.downsampleFactor), settings.jitter ? 1u : 0u,
                        holdout ? 1u : 0u, flags.offline ? 1u : 0u};
    constants.hvFeatures = {flags.velocity ? 1u : 0u,
                            static_cast<uint32>(math::Clamp(settings.stochasticFiltering, 0, 3)),
                            0u, 0u};
    FillHeterogeneousVolumeCustomData(desc, constants);
    return constants;
}

Result<void> OpenHeterogeneousVolumeUpsample(Allocator& allocator, ShaderSet& shaders,
                                             HeterogeneousVolumeUpsampleShaders& out) noexcept {
    auto upsampleEntry =
        shaders.FindEntry(HeterogeneousVolumeUpsampleComputeType.hash, shader::NoVertexInputType);
    auto filterEntry =
        shaders.FindEntry(HeterogeneousVolumeFilterComputeType.hash, shader::NoVertexInputType);
    if (!upsampleEntry || !filterEntry) {
        return Result<void>::Failure(!upsampleEntry ? upsampleEntry.Error() : filterEntry.Error());
    }

    HeterogeneousVolumeUpsampleShaders opened;
    const auto build = [&](uint32 entry, const shader::ShaderTypeName& type,
                           UniquePtr<ShaderResourceMap>& map) noexcept -> Result<void> {
        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry)};
        const char* reason = nullptr;
        auto built = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<HeterogeneousVolumeUpsampleParameters>(),
            stages, HeterogeneousVolumeUpsampleBindingNames(), &reason);
        if (!built) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume {Type} resource map failed: {Reason}",
                       type.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        map = Move(owned.Value());
        return Result<void>::Success();
    };
    if (auto built = build(upsampleEntry.Value(), HeterogeneousVolumeUpsampleComputeType,
                           opened.upsampleMap);
        !built) {
        return built;
    }

    if (auto built =
            build(filterEntry.Value(), HeterogeneousVolumeFilterComputeType, opened.filterMap);
        !built) {
        return built;
    }

    opened.upsampleEntry = upsampleEntry.Value();
    opened.filterEntry = filterEntry.Value();
    out = Move(opened);
    return Result<void>::Success();
}

Result<void> OpenHeterogeneousVolumeAvsm(Allocator& allocator, ShaderSet& shaders,
                                         HeterogeneousVolumeAvsmShaders& out) noexcept {
    auto combineEntry = shaders.FindEntry(HeterogeneousVolumeAvsmCombineComputeType.hash,
                                          shader::NoVertexInputType);
    auto compressEntry = shaders.FindEntry(HeterogeneousVolumeAvsmCompressComputeType.hash,
                                           shader::NoVertexInputType);
    auto beerToAvsmEntry =
        shaders.FindEntry(HeterogeneousVolumeBeerToAvsmComputeType.hash, shader::NoVertexInputType);
    if (!combineEntry || !compressEntry || !beerToAvsmEntry) {
        return Result<void>::Failure(!combineEntry    ? combineEntry.Error()
                                     : !compressEntry ? compressEntry.Error()
                                                      : beerToAvsmEntry.Error());
    }

    HeterogeneousVolumeAvsmShaders opened;
    const auto build = [&](uint32 entry, const shader::ShaderTypeName& type,
                           UniquePtr<ShaderResourceMap>& map) noexcept -> Result<void> {
        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry)};
        const char* reason = nullptr;
        auto built = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<HeterogeneousVolumeAvsmParameters>(), stages,
            HeterogeneousVolumeAvsmBindingNames(), &reason);
        if (!built) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume {Type} resource map failed: {Reason}",
                       type.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        map = Move(owned.Value());
        return Result<void>::Success();
    };
    if (auto built = build(combineEntry.Value(), HeterogeneousVolumeAvsmCombineComputeType,
                           opened.combineMap);
        !built) {
        return built;
    }

    if (auto built = build(compressEntry.Value(), HeterogeneousVolumeAvsmCompressComputeType,
                           opened.compressMap);
        !built) {
        return built;
    }

    if (auto built = build(beerToAvsmEntry.Value(), HeterogeneousVolumeBeerToAvsmComputeType,
                           opened.beerToAvsmMap);
        !built) {
        return built;
    }

    opened.combineEntry = combineEntry.Value();
    opened.compressEntry = compressEntry.Value();
    opened.beerToAvsmEntry = beerToAvsmEntry.Value();
    out = Move(opened);
    return Result<void>::Success();
}

const RendererGpu::HeterogeneousVolumePreshadedShaders*
RendererGpu::OpenHeterogeneousVolumePreshaded() noexcept {
    if (shaders_ == nullptr) {
        return nullptr;
    }

    if (heterogeneousVolumePreshaded_ != nullptr &&
        heterogeneousVolumePreshaded_->set == shaders_ &&
        heterogeneousVolumePreshaded_->epoch == engineEpoch_) {
        return heterogeneousVolumePreshaded_.Get();
    }

    heterogeneousVolumePreshaded_ = UniquePtr<HeterogeneousVolumePreshadedShaders>{};
    auto cacheEntry = shaders_->FindEntry(HeterogeneousVolumePreshadedLightingCacheComputeType.hash,
                                          shader::NoVertexInputType);
    auto scatterEntry = shaders_->FindEntry(
        HeterogeneousVolumePreshadedSingleScatteringComputeType.hash, shader::NoVertexInputType);
    if (!cacheEntry || !scatterEntry) {
        return nullptr;
    }

    auto created =
        UniquePtr<HeterogeneousVolumePreshadedShaders>::TryMake(*allocator_, *allocator_);
    if (!created) {
        return nullptr;
    }

    // 머티리얼 텍스처 없는 compute pass로 연다(머티리얼 상수·공유 샘플러 자리는 없음이다).
    const auto open = [this](uint32 entry, const graphics::PipelineBindingNames& names,
                             MaterialPassShaders& pass, ShaderBindingMap& constants) noexcept {
        if (!OpenMaterialComputePass(*shaders_, entry, names, 0, pass)) {
            return false;
        }

        const shader::ShaderBindingLayout* stages[] = {shaders_->BindingLayout(entry)};
        const char* reason = nullptr;
        auto map = ShaderBindingMap::Build(
            shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), stages, &reason);
        if (!map) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume preshaded constant map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return false;
        }

        constants = map.Value();
        return true;
    };
    HeterogeneousVolumePreshadedShaders& shaders = *created.Value();
    if (!open(cacheEntry.Value(), HeterogeneousVolumeCacheBindingNames(), shaders.cache,
              shaders.cacheConstants) ||
        !open(scatterEntry.Value(), HeterogeneousVolumeBindingNames(), shaders.scatter,
              shaders.scatterConstants)) {
        return nullptr;
    }

    shaders.set = shaders_;
    shaders.epoch = engineEpoch_;
    heterogeneousVolumePreshaded_ = Move(created.Value());
    return heterogeneousVolumePreshaded_.Get();
}

bool RendererGpu::HeterogeneousVolumeVelocityStorage(graphics::Device& device,
                                                     const RenderViewResult& view) const noexcept {
    return !view.heterogeneousVolumes.volumes.IsEmpty() &&
           HeterogeneousVolumeWritesVelocity(renderer_->GetHeterogeneousVolumeSettings()) &&
           graphics::HasPixelFormatCaps(
               device.GetPixelFormatCaps(RendererSceneVelocityFormatOf(device.Info().backend)),
               graphics::PixelFormatCaps::StorageWrite);
}

const char* RendererGpu::PrepareHeterogeneousVolumePass(const RenderMaterial& material,
                                                        uint32 textureCount,
                                                        MaterialGpu& entry) noexcept {
    if (!HeterogeneousVolumePassNeeded(material.traits)) {
        return nullptr;
    }

    // CS는 형식이 compute·typed UAV load를 컴파일했을 때만 있다(GLES는 없다 — 그리려는 view가
    // 볼륨마다 알린다).
    auto compute = project_->FindMaterialEntry(material.bundleId,
                                               HeterogeneousVolumeSingleScatteringComputeType.hash,
                                               shader::NoVertexInputType);
    auto cacheCompute = project_->FindMaterialEntry(
        material.bundleId, HeterogeneousVolumeLightingCacheComputeType.hash,
        shader::NoVertexInputType);
    // 둘은 같은 형식 조건으로 함께 쿠킹된다(옛 쿠킹이면 캐시 CS가 없다 — 그리려는 view가 알린다).
    if (!compute || !cacheCompute) {
        return nullptr;
    }

    if (!OpenMaterialComputePass(*project_, compute.Value(), HeterogeneousVolumeBindingNames(),
                                 textureCount, entry.heterogeneousVolume)) {
        return "heterogeneous volume binding maps could not be built";
    }

    const shader::ShaderBindingLayout* stages[] = {project_->BindingLayout(compute.Value())};
    const char* reason = nullptr;
    auto map = ShaderBindingMap::Build(
        shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), stages, &reason);
    if (!map) {
        Log::Error(LogRenderer, "Renderer heterogeneous volume constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return "the heterogeneous volume constant map could not be built";
    }

    entry.heterogeneousVolumeConstants = map.Value();
    if (!OpenMaterialComputePass(*project_, cacheCompute.Value(),
                                 HeterogeneousVolumeCacheBindingNames(), textureCount,
                                 entry.heterogeneousVolumeCache)) {
        return "heterogeneous volume lighting cache binding maps could not be built";
    }

    const shader::ShaderBindingLayout* cacheStages[] = {
        project_->BindingLayout(cacheCompute.Value())};
    auto cacheMap = ShaderBindingMap::Build(
        shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), cacheStages, &reason);
    if (!cacheMap) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume lighting cache constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return "the heterogeneous volume lighting cache constant map could not be built";
    }

    entry.heterogeneousVolumeCacheConstants = cacheMap.Value();
    entry.hasHeterogeneousVolume = true;
    // preshading 굽기 CS(47.5f절 HV7a — 같은 형식 조건, 형식 퍼뮤테이션마다)다. 옛 쿠킹이면 없다
    // (preshading을 켠 view가 머티리얼마다 알린다).
    entry.heterogeneousVolumeBakeMask = 0;
    MaterialPassShaders* bakes[HeterogeneousVolumeBakeFormatCount] = {
        &entry.heterogeneousVolumeBakeR16, &entry.heterogeneousVolumeBakeR11G11B10,
        &entry.heterogeneousVolumeBakeRgba16};
    for (uint32 format = 0; format < HeterogeneousVolumeBakeFormatCount; ++format) {
        auto bake = project_->FindMaterialEntry(material.bundleId,
                                                HeterogeneousVolumeBakeMaterialComputeType.hash,
                                                shader::NoVertexInputType, format);
        if (!bake) {
            continue;
        }

        if (!OpenMaterialComputePass(*project_, bake.Value(), HeterogeneousVolumeBakeBindingNames(),
                                     textureCount, *bakes[format])) {
            return "heterogeneous volume bake binding maps could not be built";
        }

        const shader::ShaderBindingLayout* bakeStages[] = {project_->BindingLayout(bake.Value())};
        auto bakeMap = ShaderBindingMap::Build(
            shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), bakeStages, &reason);
        if (!bakeMap) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume bake constant map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return "the heterogeneous volume bake constant map could not be built";
        }

        entry.heterogeneousVolumeBakeConstants[format] = bakeMap.Value();
        entry.heterogeneousVolumeBakeMask |= 1u << format;
    }

    // Beer 그림자 맵 CS(47.5e절 HV6a — 같은 형식 조건)다. 옛 쿠킹이면 없다(그림자 pass가
    // 머티리얼마다 알린다 — 볼륨은 그대로 그린다).
    entry.hasHeterogeneousVolumeShadow = false;
    entry.hasHeterogeneousVolumeGridRasterize = false;
    auto shadowCompute = project_->FindMaterialEntry(
        material.bundleId, HeterogeneousVolumeShadowMapComputeType.hash, shader::NoVertexInputType);
    if (!shadowCompute) {
        return nullptr;
    }

    if (!OpenMaterialComputePass(*project_, shadowCompute.Value(),
                                 HeterogeneousVolumeShadowBindingNames(), textureCount,
                                 entry.heterogeneousVolumeShadow)) {
        return "heterogeneous volume shadow map binding maps could not be built";
    }

    const shader::ShaderBindingLayout* shadowStages[] = {
        project_->BindingLayout(shadowCompute.Value())};
    auto shadowMap = ShaderBindingMap::Build(
        shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), shadowStages, &reason);
    if (!shadowMap) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume shadow map constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return "the heterogeneous volume shadow map constant map could not be built";
    }

    entry.heterogeneousVolumeShadowConstants = shadowMap.Value();
    entry.hasHeterogeneousVolumeShadow = true;
    // AVSM 그림자 맵 CS(47.5e절 HV6b — 같은 형식 조건)다. 옛 쿠킹이면 없다.
    entry.hasHeterogeneousVolumeAvsmShadow = false;
    auto avsmCompute = project_->FindMaterialEntry(material.bundleId,
                                                   HeterogeneousVolumeAvsmShadowMapComputeType.hash,
                                                   shader::NoVertexInputType);
    if (!avsmCompute) {
        return nullptr;
    }

    if (!OpenMaterialComputePass(*project_, avsmCompute.Value(),
                                 HeterogeneousVolumeAvsmShadowBindingNames(), textureCount,
                                 entry.heterogeneousVolumeAvsmShadow)) {
        return "heterogeneous volume adaptive shadow map binding maps could not be built";
    }

    const shader::ShaderBindingLayout* avsmStages[] = {
        project_->BindingLayout(avsmCompute.Value())};
    auto avsmMap = ShaderBindingMap::Build(
        shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), avsmStages, &reason);
    if (!avsmMap) {
        Log::Error(
            LogRenderer,
            "Renderer heterogeneous volume adaptive shadow map constant map failed: {Reason}",
            reason != nullptr ? reason : "no reason");
        return "the heterogeneous volume adaptive shadow map constant map could not be built";
    }

    entry.heterogeneousVolumeAvsmShadowConstants = avsmMap.Value();
    entry.hasHeterogeneousVolumeAvsmShadow = true;
    // voxel 격자 래스터 CS(47.5f절 HV7b1 — 같은 형식 조건)다. 옛 쿠킹이면 없다(격자를 만드는 view가
    // 머티리얼마다 알린다 — 그 볼륨은 격자에 없다).
    auto gridCompute = project_->FindMaterialEntry(
        material.bundleId, HeterogeneousVolumeVoxelGridRasterizeComputeType.hash,
        shader::NoVertexInputType);
    if (!gridCompute) {
        return nullptr;
    }

    if (!OpenMaterialComputePass(*project_, gridCompute.Value(),
                                 HeterogeneousVolumeVoxelGridBindingNames(), textureCount,
                                 entry.heterogeneousVolumeGridRasterize)) {
        return "heterogeneous volume voxel grid binding maps could not be built";
    }

    const shader::ShaderBindingLayout* gridStages[] = {
        project_->BindingLayout(gridCompute.Value())};
    auto gridMap = ShaderBindingMap::Build(
        shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), gridStages, &reason);
    if (!gridMap) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume voxel grid constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return "the heterogeneous volume voxel grid constant map could not be built";
    }

    entry.heterogeneousVolumeGridRasterizeConstants = gridMap.Value();
    entry.hasHeterogeneousVolumeGridRasterize = true;
    return nullptr;
}

Result<HeterogeneousVolumeOutputs> RendererGpu::AddHeterogeneousVolumePasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures, const RenderViewResult& view,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    const HeterogeneousVolumeInputs& inputs) noexcept {
    using ResultType = Result<HeterogeneousVolumeOutputs>;
    const HeterogeneousVolumeView& volumes = view.heterogeneousVolumes;
    if (volumes.volumes.IsEmpty()) {
        return ResultType::Success(HeterogeneousVolumeOutputs{});
    }

    if (inputs.sceneDepth.IsNull() || inputs.lightData.IsNull() || inputs.shadowAtlas.IsNull() ||
        inputs.virtualShadows.pages.IsNull() || inputs.distantSkyLightLut.IsNull() ||
        inputs.volumetricFogIntegrated.IsNull() || inputs.shadows.maps.IsNull() ||
        inputs.shadows.avsm.IsNull() || inputs.indirectVolume.IsNull() ||
        inputs.indirectGrid.IsNull() ||
        (view.heterogeneousVolumeShadows.cameraRecordOffset >= 0 &&
         inputs.shadows.avsmWrite.IsNull())) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 장치가 휘도 타깃을 읽고 쓰지 못하면(UE DoesPlatformSupportHeterogeneousVolumes) 그리지
    // 않는다.
    if (!HeterogeneousVolumeStorageReadWrite(device)) {
        if (!heterogeneousVolumeUnsupportedReported_) {
            heterogeneousVolumeUnsupportedReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer heterogeneous volumes need RGBA16Float and R32Float storage "
                         "read and write and RG16Float storage write; the volumes are not drawn "
                         "(reported once)");
        }

        return ResultType::Success(HeterogeneousVolumeOutputs{});
    }

    // 파란 잡음 시스템 텍스처(RenderBase 11.6절 — jitter·오프라인 화면 jitter)다. 머티리얼 문맥이
    // 있으면 늘 있다.
    if (systemTextures_.blueNoise.IsNull()) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    auto blueNoise =
        ImportTextureOnce(device, handles, graph, importedTextures, systemTextures_.blueNoise);
    if (!blueNoise) {
        return ResultType::Failure(blueNoise.Error());
    }

    // 광원 번호 목록(볼륨마다 (시작, 수) — 비면 0 하나)이다.
    const uint32 noLights[] = {0u};
    const Span<const uint32> lightIndices =
        volumes.lightIndices.IsEmpty()
            ? Span<const uint32>(noLights, 1)
            : Span<const uint32>(volumes.lightIndices.Data(), volumes.lightIndices.Size());
    auto lights = UploadUintBuffer(graph, lightIndices, "HeterogeneousVolumeLights");
    if (!lights) {
        return ResultType::Failure(lights.Error());
    }

    // 축소 배율 f(47.5d절 HV5)다: 타깃 크기 = ceil((render 크기 + view min) ÷ f)다.
    const HeterogeneousVolumeSettings& settings = renderer_->GetHeterogeneousVolumeSettings();
    HeterogeneousVolumeDispatchFlags flags;
    flags.downsampleFactor = HeterogeneousVolumeDownsampleFactor(settings);
    flags.offline = HeterogeneousVolumeOfflineRender(settings, view.view);
    flags.velocity = !inputs.velocity.IsNull();
    // 격자 디버그 보기(47.5f절 HV7b2 — 끔 −1)는 볼륨 pass를 대신한다(holdout·velocity·Beer 카메라
    // 텍스처를 쓰지 않는다).
    const int32 debugMode = HeterogeneousVolumeVoxelGridDebugMode(settings);
    if (debugMode >= 0 && inputs.voxelGrid == nullptr) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 targetSize = HeterogeneousVolumeDownsampledSize(
        IntVec2(view.view.renderSize.x + view.view.viewRectMin.x,
                view.view.renderSize.y + view.view.viewRectMin.y),
        flags.downsampleFactor);
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(targetSize.x);
    desc.height = static_cast<uint32>(targetSize.y);
    desc.format = HeterogeneousVolumeRadianceFormat;
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto radiance = graph.CreateTexture(desc, "HeterogeneousVolumeRadiance");
    if (!radiance) {
        return ResultType::Failure(radiance.Error());
    }

    // 지우는 pass다(clear 값만 — 그리지 않는다).
    const auto addClear = [&graph](GraphTexture texture, const graphics::ClearColor& color,
                                   TraceScopeName& name) noexcept -> Result<void> {
        GraphPassAccesses clearAccesses(graph);
        GraphColorTarget target;
        target.texture = texture;
        target.load = GraphLoadAction::Clear;
        target.clear = color;
        clearAccesses.ColorTarget(target);
        auto added = graph.AddPass(name, GraphPassKind::Raster, GraphPassFlags::None, clearAccesses,
                                   [](GraphPassContext&) noexcept {});
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    };
    // (0, 0, 0, 1)로 지운다(UE FLinearColor::Black — 볼륨 없음 = 장면 그대로). 묶기가 실패해
    // dispatch하지 않아도 합성이 장면을 그대로 둔다.
    if (auto cleared = addClear(radiance.Value(), graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f},
                                HeterogeneousVolumeClearPassName);
        !cleared) {
        return ResultType::Failure(cleared.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto output = graph.CreateTextureView(radiance.Value(), writeDesc);
    if (!output) {
        return ResultType::Failure(output.Error());
    }

    // holdout(47.5d절 HV5 — UE bHoldout ∧ View.bPrimitiveAlphaHoldoutEnabled)이다. holdout 볼륨이
    // 있고 view가 primitive alpha holdout이면 휘도 타깃 크기 R32Float를 0으로 지우고, 아니면 쓰지
    // 않는 1×1을 묶는다.
    const uint32 viewFlags = view.constants.viewFlags;
    const bool propagateAlpha = (viewFlags & ViewFlagPropagateAlpha) != 0u;
    const bool primitiveHoldout = (viewFlags & ViewFlagPrimitiveAlphaHoldout) != 0u;
    bool anyHoldout = false;
    for (const HeterogeneousVolumeViewItem& item : volumes.volumes) {
        anyHoldout = anyHoldout || HeterogeneousVolumeIsHoldout(item.desc, propagateAlpha);
    }

    anyHoldout = anyHoldout && debugMode < 0;

    HeterogeneousVolumeOutputs result;
    result.holdoutFactor = flags.downsampleFactor;
    graphics::TextureDesc holdoutDesc;
    holdoutDesc.width = 1;
    holdoutDesc.height = 1;
    holdoutDesc.format = HeterogeneousVolumeHoldoutFormat;
    holdoutDesc.usage = graphics::TextureUsage::Storage;
    if (primitiveHoldout && anyHoldout) {
        holdoutDesc.width = desc.width;
        holdoutDesc.height = desc.height;
        holdoutDesc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    }

    auto holdoutTexture = graph.CreateTexture(holdoutDesc, "HeterogeneousVolumeHoldout");
    if (!holdoutTexture) {
        return ResultType::Failure(holdoutTexture.Error());
    }

    if (primitiveHoldout && anyHoldout) {
        if (auto cleared =
                addClear(holdoutTexture.Value(), graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f},
                         HeterogeneousVolumeHoldoutClearPassName);
            !cleared) {
            return ResultType::Failure(cleared.Error());
        }

        result.holdout = holdoutTexture.Value();
    }

    auto holdoutWrite = graph.CreateTextureView(holdoutTexture.Value(), writeDesc);
    if (!holdoutWrite) {
        return ResultType::Failure(holdoutWrite.Error());
    }

    // velocity(47.5d절 HV5)는 장면 velocity, 쓰지 않으면 1×1이다.
    GraphTexture velocityTexture = inputs.velocity;
    if (velocityTexture.IsNull()) {
        graphics::TextureDesc velocityDesc;
        velocityDesc.width = 1;
        velocityDesc.height = 1;
        velocityDesc.format = sceneVelocityFormat_;
        velocityDesc.usage = graphics::TextureUsage::Storage;
        auto dummy = graph.CreateTexture(velocityDesc, "HeterogeneousVolumeVelocityUnused");
        if (!dummy) {
            return ResultType::Failure(dummy.Error());
        }

        velocityTexture = dummy.Value();
    }

    auto velocityWrite = graph.CreateTextureView(velocityTexture, writeDesc);
    if (!velocityWrite) {
        return ResultType::Failure(velocityWrite.Error());
    }

    // Beer 카메라 텍스처(47.5e절 HV6c1 — UE bCreateBeerShadowMap)다. 카메라 기록이 있고 변환 CS가
    // 열렸으면 휘도 타깃 크기 RGBA16Float를 (최대 추적 거리, 0, 1, 1 — 무효)로 지우고 단일 산란
    // dispatch가 hvLights.z = 1로 쓴다. 아니면 쓰지 않는 1×1이다.
    const int32 cameraRecord = view.heterogeneousVolumeShadows.cameraRecordOffset;
    bool beerCamera =
        debugMode < 0 && cameraRecord >= 0 && !view.heterogeneousVolumeShadows.camera.avsm;
    // 겹친 볼륨(47.5e절 HV6c2 — UE USE_CAMERA_AVSM)이면 단일 산란이 AVSM 카메라 맵 투과율을 읽는다
    // (hvLights.w = 카메라 기록 위치 + 1). 카메라 맵이 없으면(Warning이 이미 났다) 행진한다.
    const uint32 overlapRecord = HeterogeneousVolumeOverlappingVolumes(settings) &&
                                         cameraRecord >= 0 &&
                                         view.heterogeneousVolumeShadows.camera.avsm
                                     ? static_cast<uint32>(cameraRecord) + 1u
                                     : 0u;
    if (beerCamera && !heterogeneousVolumeAvsm_.IsOpen()) {
        beerCamera = false;
        if (!heterogeneousVolumeAvsmMissingReported_) {
            heterogeneousVolumeAvsmMissingReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer heterogeneous volume adaptive shadow maps need the combine, "
                         "compress and Beer conversion compute shaders (recook the engine "
                         "shaders); heterogeneous volumes cast no shadows and are not "
                         "composited with translucency (reported once)");
        }
    }

    graphics::TextureDesc beerDesc;
    beerDesc.width = beerCamera ? desc.width : 1u;
    beerDesc.height = beerCamera ? desc.height : 1u;
    beerDesc.format = HeterogeneousVolumeRadianceFormat;
    beerDesc.usage = graphics::TextureUsage::Storage;
    auto beerTexture = graph.CreateTexture(beerDesc, "HeterogeneousVolumeBeerCamera");
    if (!beerTexture) {
        return ResultType::Failure(beerTexture.Error());
    }

    auto beerWrite = graph.CreateTextureView(beerTexture.Value(), writeDesc);
    if (!beerWrite) {
        return ResultType::Failure(beerWrite.Error());
    }

    if (beerCamera) {
        if (auto cleared = AddHeterogeneousVolumeTextureClear(
                graph, device, *shaders_, cache, beerWrite.Value(),
                IntVec3(static_cast<int32>(desc.width), static_cast<int32>(desc.height), 1),
                ClearValue::Float(settings.maxTraceDistance, 0.0f, 1.0f, 1.0f),
                HeterogeneousVolumeBeerCameraClearPassName, "Beer camera map");
            !cleared) {
            return ResultType::Failure(cleared.Error());
        }
    }

    const graphics::ResourceAccess srv = graphics::ResourceAccess::SrvCompute;
    // 캐시를 읽지 않는 pass가 묶는 1×1×1 볼륨이다(셰이더가 읽지 않는다).
    auto emptyVolume = AddSkyAtmosphereEmptyVolume(graph);
    if (!emptyVolume) {
        return ResultType::Failure(emptyVolume.Error());
    }

    if (debugMode >= 0) {
        if (auto added = AddHeterogeneousVolumeVoxelGridDebug(
                device, handles, graph, cache, importedTextures, view, sceneParameters, bindings,
                blueNoise.Value(), inputs.sceneDepth, output.Value(), debugMode,
                flags.downsampleFactor, *inputs.voxelGrid);
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    const Span<const HeterogeneousVolumeViewItem> drawn(
        volumes.volumes.Data(), debugMode >= 0 ? 0u : volumes.volumes.Size());
    for (const HeterogeneousVolumeViewItem& item : drawn) {
        MaterialGpu* material = PrepareMaterial(device, item.material);
        if (material == nullptr || !material->hasHeterogeneousVolume) {
            // 준비 실패는 PrepareMaterial이 revision마다 알린다. CS가 없으면 여기서 한 번 알린다
            // (Volume 영역이 아니거나 형식이 CS를 쿠킹하지 않음 — UE는 기본 머티리얼로 바꾸지만
            // 조용히 대체하지 않는다, 47.2절).
            if (material != nullptr && !material->heterogeneousVolumeFailureReported) {
                material->heterogeneousVolumeFailureReported = true;
                Log::Warning(LogRenderer,
                             "Render material {Index}:{Generation} has no heterogeneous volume "
                             "shader (not a Volume material or the format has no compute "
                             "path); the heterogeneous volume is not drawn",
                             item.material.slot.index, item.material.slot.generation);
            }

            continue;
        }

        // 크기 0 축이라 역행렬이 없으면 그리지 않는다(빈 볼륨).
        const Mat4d toTranslated = item.desc.instanceToLocal * item.desc.localToWorld *
                                   Mat4d::Translation(-view.view.cameraLocation);
        if (!toTranslated.TryInverse()) {
            continue;
        }

        // 머티리얼 텍스처를 한 번 들인다(캐시·단일 산란 pass가 함께 읽는다).
        auto imported = graph.Arena().TryNewArray<GraphTexture>(material->textures.Size() + 1);
        if (!imported) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        bool recorded = true;
        for (usize index = 0; index < material->textures.Size(); ++index) {
            // 페이지로 나뉜 텍스처의 slot은 dispatch마다 AppendMaterialPagedTextureBindings가
            // 묶는다(48.10절 4).
            if (material->textures[index].IsNull()) {
                continue;
            }

            auto texture = ImportMaterialTexture(device, handles, graph, importedTextures,
                                                 *material, index, material->textures[index]);
            if (!texture) {
                recorded = false;
                break;
            }

            imported.Value()[index] = texture.Value();
        }

        // 조명 캐시(47.5c절 HV3 — 방식이 켜졌으면 볼륨마다 3D RGBA16Float, 검정에서 시작)다.
        const HeterogeneousVolumeLightingCache mode =
            HeterogeneousVolumeLightingCacheMode(settings);
        const IntVec3 cacheSize = item.cacheResolution;
        GraphTexture cacheTexture = emptyVolume.Value();
        GraphTextureView cacheWrite;
        if (recorded && mode != HeterogeneousVolumeLightingCache::Off) {
            auto created = CreateHeterogeneousVolumeCache(graph, cacheSize,
                                                          "HeterogeneousVolumeLightingCache");
            if (!created) {
                return ResultType::Failure(created.Error());
            }

            cacheTexture = created.Value();
            auto write = graph.CreateTextureView(cacheTexture, writeDesc);
            if (!write) {
                return ResultType::Failure(write.Error());
            }

            cacheWrite = write.Value();
            auto cleared = AddHeterogeneousVolumeTextureClear(
                graph, device, *shaders_, cache, cacheWrite, cacheSize,
                ClearValue::Float(0.0f, 0.0f, 0.0f, 0.0f), HeterogeneousVolumeCacheClearPassName,
                "lighting cache");
            if (!cleared) {
                return ResultType::Failure(cleared.Error());
            }
        }

        // preshading의 구운 텍스처다(47.5f절 HV7a — 굽기 뒤 preshaded CS가 읽는다, 그 밖의 CS는
        // 빈 볼륨을 묶는다).
        GraphTexture preshadedExtinction = emptyVolume.Value();
        GraphTexture preshadedEmission = emptyVolume.Value();
        GraphTexture preshadedAlbedo = emptyVolume.Value();
        // 가림 볼륨이다(47.5h절 HV4 — 만들기 전과 없는 볼륨은 빈 볼륨이고 셰이더가 읽지 않는다).
        GraphTexture ambientOcclusion = emptyVolume.Value();
        // 한 dispatch를 기록한다. 파이프라인을 만들지 못하면 recorded가 거짓이 된다. writes는 쓰기
        // slot 1·2·3이다. engine이면 머티리얼 텍스처가 없는 preshaded 엔진 CS(47.5f절 HV7a)이고,
        // camera면 live 단일 산란 CS라 Beer 카메라·겹친 볼륨 상수(47.5e절 HV6c1·HV6c2)를 넣는다.
        const auto addDispatch =
            [&](const MaterialPassShaders& shaders, const graphics::PipelineBindingNames& names,
                const ShaderBindingMap& constantMap, const HeterogeneousVolumeConstants& constants,
                GraphTextureView output, const HeterogeneousVolumeWrites& writes,
                GraphTexture cacheRead, uint32 groupsX, uint32 groupsY, uint32 groupsZ,
                TraceScopeName& name, bool engine, bool camera) noexcept -> Result<void> {
            ComputePipelineRequest request;
            request.set = shaders.computeSet;
            request.computeEntry = shaders.computeEntry;
            request.state.drawConstantBytes = sizeof(MeshDrawConstants);
            request.state.bindings = names;
            auto pipeline = cache.FindOrCreate(request);
            if (!pipeline) {
                recorded = false;
                return Result<void>::Success();
            }

            auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
            const usize materialTextureCount = engine ? 0 : material->textures.Size();
            auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
                MaterialTextureBindingCapacity(materialTextureCount));
            auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
                MaterialPagedTextureBindingCapacity(materialTextureCount));
            auto* parameters = graph.AllocateParameters<MeshPassParameters>();
            auto failures = graph.Arena().TryNew<uint32>(0u);
            if (!drawMaterial || !textureBindings || !pagedBindings || parameters == nullptr ||
                !failures) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            GraphPassAccesses accesses(graph);
            uint32 textureCount = 0;
            for (usize index = 0; index < materialTextureCount; ++index) {
                if (material->textures[index].IsNull()) {
                    continue;
                }

                accesses.Texture(imported.Value()[index], srv);
                for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                    const uint32 bindSlot =
                        shaders.textureSlots[index * MaterialStageCount + stage];
                    if (bindSlot != NoMaterialBindingSlot) {
                        textureBindings.Value()[textureCount++] =
                            MaterialTextureBinding{MaterialBindStage(shaders.compute, stage),
                                                   bindSlot, imported.Value()[index]};
                    }
                }
            }

            // 장면 파라미터를 복사해 장면 깊이·광원 데이터·그림자 atlas·광원 번호 목록·캐시와 안개
            // 자원·파란 잡음(47.5d절 HV5)을 바꾼다.
            *parameters = sceneParameters;
            parameters->sceneDepth.texture = inputs.sceneDepth;
            parameters->forwardLight.lightData.view = inputs.lightData;
            parameters->forwardLight.shadowAtlas.texture = inputs.shadowAtlas;
            parameters->forwardLight.virtualShadowPages.view = inputs.virtualShadows.pages;
            parameters->forwardLight.virtualShadowPool.texture = inputs.virtualShadows.pool;
            DeclareVirtualShadowReads(inputs.virtualShadows, srv, accesses);
            parameters->heterogeneousVolumeLights.view = lights.Value();
            parameters->heterogeneousVolumeLightingCache.texture = cacheRead;
            parameters->skyDistantLightLut.texture = inputs.distantSkyLightLut;
            parameters->volumetricFogIntegrated.texture = inputs.volumetricFogIntegrated;
            parameters->systemTextures.blueNoise.texture = blueNoise.Value();
            // 간접광 볼륨과 가림 볼륨(47.5h절 HV4)이다.
            parameters->forwardLight.indirectIrradiance.texture = inputs.indirectVolume;
            parameters->forwardLight.indirectIrradiance.sampler =
                post_pass::BilinearSampler(graphics::AddressMode::Clamp);
            parameters->forwardLight.radiaTranslucency.view = inputs.indirectGrid;
            parameters->heterogeneousVolumeAmbientOcclusion.texture = ambientOcclusion;
            accesses.Texture(inputs.indirectVolume, srv)
                .BufferView(inputs.indirectGrid, srv)
                .Texture(ambientOcclusion, srv);
            // 자기 그림자 그림자 맵(47.5e절 HV6b — hvFeatures.z가 꺼져 있으면 읽지 않는다)이다.
            parameters->heterogeneousVolumeShadowMaps.texture = inputs.shadows.maps;
            parameters->heterogeneousVolumeShadowMaps.sampler =
                SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
            parameters->heterogeneousVolumeShadowAvsm.view = inputs.shadows.avsm;
            accesses.Texture(inputs.shadows.maps, srv).BufferView(inputs.shadows.avsm, srv);
            // 구운 텍스처(47.5f절 HV7a — 하드웨어 삼선형 clamp, preshaded CS만 읽는다)다.
            const SamplerOverride bakedSampler =
                SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
            parameters->heterogeneousVolumePreshadedExtinction.texture = preshadedExtinction;
            parameters->heterogeneousVolumePreshadedExtinction.sampler = bakedSampler;
            parameters->heterogeneousVolumePreshadedEmission.texture = preshadedEmission;
            parameters->heterogeneousVolumePreshadedEmission.sampler = bakedSampler;
            parameters->heterogeneousVolumePreshadedAlbedo.texture = preshadedAlbedo;
            parameters->heterogeneousVolumePreshadedAlbedo.sampler = bakedSampler;
            accesses.Texture(preshadedExtinction, srv)
                .Texture(preshadedEmission, srv)
                .Texture(preshadedAlbedo, srv);
            accesses.Texture(inputs.sceneDepth, srv)
                .BufferView(inputs.lightData, srv)
                .Texture(inputs.shadowAtlas, srv)
                .BufferView(lights.Value(), srv)
                .Texture(cacheRead, srv)
                .Texture(inputs.distantSkyLightLut, srv)
                .Texture(inputs.volumetricFogIntegrated, srv)
                .Texture(blueNoise.Value(), srv);
            if (!sceneParameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
                accesses.Texture(sceneParameters.systemTextures.perlinNoiseGradient.texture, srv)
                    .Texture(sceneParameters.systemTextures.perlinNoise3D.texture, srv);
            }

            // 머티리얼 공급이 GPU Scene 읽기를 include한다 — 메시 pass처럼 장면 buffer를 선언한다.
            const GraphBufferView sceneBuffers[] = {
                sceneParameters.sceneResources.instanceData.view,
                sceneParameters.sceneResources.instanceIndices.view,
                sceneParameters.sceneResources.skinData.view,
                sceneParameters.sceneResources.morphDeltas.view,
                sceneParameters.sceneResources.clothVertices.view};
            for (const GraphBufferView buffer : sceneBuffers) {
                if (!buffer.IsNull()) {
                    accesses.BufferView(buffer, srv);
                }
            }

            accesses.TextureView(output, graphics::ResourceAccess::UavCompute);
            const GraphTextureView writeViews[] = {writes.slot1, writes.slot2, writes.slot3};
            for (const GraphTextureView write : writeViews) {
                if (!write.IsNull()) {
                    accesses.TextureView(write, graphics::ResourceAccess::UavCompute);
                }
            }

            MaterialDraw& bound = *drawMaterial.Value();
            bound.compute = shaders.compute;
            bound.slotMap = shaders.slotMap;
            bound.resourceMap = shaders.resourceMap.Get();
            bound.textureSamplerSlots = shaders.textureSamplerSlots.View();
            bound.constants = material->constants;
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                bound.constantSlots[stage] = shaders.constantSlots[stage];
                bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
                bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
            }

            // SVT는 desc 프레임이다(47.5g절 1 — 음수는 uint32로 범위 밖이라 없음 binding).
            uint32 pagedTextureCount = 0;
            if (!engine) {
                const uint32 svtFrame = static_cast<uint32>(item.desc.sparseVolumeTextureFrame);
                if (auto appended = AppendMaterialPagedTextureBindings(
                        graph, accesses, srv, *material, shaders, svtFrame,
                        textureBindings.Value().Data(), textureCount, pagedBindings.Value().Data(),
                        pagedTextureCount, nullptr);
                    !appended) {
                    return appended;
                }
            }

            bound.textures = textureBindings.Value().Data();
            bound.textureCount = textureCount;
            bound.pagedTextures = pagedBindings.Value().Data();
            bound.pagedTextureCount = pagedTextureCount;
            HeterogeneousVolumeRecord record(bindings);
            record.pipeline = pipeline.Value();
            record.material = drawMaterial.Value();
            record.constantMap = &constantMap;
            record.parameters = parameters;
            record.constants = constants;
            record.output = output;
            record.write1 = writes.slot1;
            record.write2 = writes.slot2;
            record.write3 = writes.slot3;
            if (camera) {
                // Beer 카메라 텍스처를 쓰는가(47.5e절 HV6c1 — hvLights.z)와 겹친 볼륨의 카메라
                // 기록(HV6c2 — hvLights.w)이다.
                record.constants.hvLights.z = beerCamera ? 1u : 0u;
                record.constants.hvLights.w = overlapRecord;
            }

            record.groupsX = groupsX;
            record.groupsY = groupsY;
            record.groupsZ = groupsZ;
            record.failures = failures.Value();
            if (auto added =
                    graph.AddPass(name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                                  [record](GraphPassContext& pass) noexcept {
                                      ExecuteHeterogeneousVolume(pass, record);
                                  });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            return Result<void>::Success();
        };

        // holdout 볼륨(47.5d절 HV5)이다 — view가 primitive alpha holdout일 때만 휘도 대신 holdout에
        // 쓴다.
        const bool holdout =
            primitiveHoldout && HeterogeneousVolumeIsHoldout(item.desc, propagateAlpha);
        HeterogeneousVolumeConstants base =
            MakeHeterogeneousVolumeConstants(item, settings, view.view, mode, flags, holdout);
        // 자기 그림자를 그림자 맵에서 읽는다(47.5e절 HV6b — UE
        // UseAdaptiveVolumetricShadowMapForSelfShadowing: 설정 ∧ 그림자 ∧ castShadow). 표본 방식은
        // UE GetAVSMSampleMode(M > 16이면 Quality 이진 탐색 2, 아니면 Performance 2단 벡터 1)다.
        if (settings.lightingCacheUseAvsm && settings.shadows && item.desc.castShadow) {
            base.hvFeatures.z = 1u;
            base.hvFeatures.w = HeterogeneousVolumeAvsmSampleCount(settings) > 16 ? 2u : 1u;
        }

        const float shadowBias = HeterogeneousVolumeShadowBias(item.desc, cacheSize);
        const auto withCache = [&](HeterogeneousVolumeConstants constants, float bias) noexcept {
            constants.hvLightingCache = {static_cast<float>(cacheSize.x),
                                         static_cast<float>(cacheSize.y),
                                         static_cast<float>(cacheSize.z), bias};
            return constants;
        };
        // 광원 하나(목록 자리 slot)의 캐시 CS다(범위가 dispatch되지 않으면 건너뛴다 — UE :1012).
        const auto addCachePass = [&](uint32 slot) noexcept -> Result<void> {
            const HeterogeneousVolumeVoxelRange& range = volumes.lightRanges[slot];
            if (!HeterogeneousVolumeLightingCacheDispatches(range)) {
                return Result<void>::Success();
            }

            HeterogeneousVolumeConstants constants = withCache(base, shadowBias);
            constants.hvLights = {slot, 1u, 0u, 0u};
            constants.hvCacheVoxelMin = {
                static_cast<uint32>(range.min.x), static_cast<uint32>(range.min.y),
                static_cast<uint32>(range.min.z), static_cast<uint32>(mode)};
            constants.hvCacheVoxelMax = {static_cast<uint32>(range.max.x),
                                         static_cast<uint32>(range.max.y),
                                         static_cast<uint32>(range.max.z), 1u};
            const auto groups = [](int32 low, int32 high) noexcept {
                return HeterogeneousVolumeCacheGroups(high - low + 1);
            };
            return addDispatch(
                material->heterogeneousVolumeCache, HeterogeneousVolumeCacheBindingNames(),
                material->heterogeneousVolumeCacheConstants, constants, cacheWrite,
                HeterogeneousVolumeWrites{}, emptyVolume.Value(), groups(range.min.x, range.max.x),
                groups(range.min.y, range.max.y), groups(range.min.z, range.max.z),
                HeterogeneousVolumeCachePassName, false, false);
        };
        // 간접광(47.5h절 HV4)이다. 조명 캐시가 in-scattering이면 광원 뒤의 pass 하나가 캐시에
        // 더하고(inCache), 아니면 단일 산란이 표본마다 더한다.
        const HeterogeneousVolumeIndirectLighting indirectMode =
            inputs.indirectPresent && !HeterogeneousVolumeIsHoldout(item.desc, propagateAlpha)
                ? HeterogeneousVolumeIndirectLightingMode(settings)
                : HeterogeneousVolumeIndirectLighting::Off;
        const bool indirect = indirectMode != HeterogeneousVolumeIndirectLighting::Off;
        const bool indirectInCache =
            indirectMode == HeterogeneousVolumeIndirectLighting::LightingCache &&
            mode == HeterogeneousVolumeLightingCache::Inscattering;
        const HeterogeneousVolumeAmbientOcclusionRays occlusionRays =
            HeterogeneousVolumeAmbientOcclusionRaysOf(settings);
        const IntVec3 occlusionSize =
            HeterogeneousVolumeAmbientOcclusionResolution(item.desc, settings, item.lod.lod);
        base.hvIndirect = {0.0f, indirect && settings.ambientOcclusion ? 1.0f : 0.0f,
                           static_cast<float>(occlusionRays.count.x),
                           static_cast<float>(occlusionRays.count.y)};
        base.hvAmbientOcclusion = {static_cast<float>(occlusionSize.x),
                                   static_cast<float>(occlusionSize.y),
                                   static_cast<float>(occlusionSize.z), occlusionRays.distance};
        const auto withIndirect = [&](HeterogeneousVolumeConstants constants) noexcept {
            constants.hvIndirect.x = settings.indirectLighting;
            return constants;
        };
        // 캐시 CS로 크기 size의 볼륨 전체를 한 번 채운다.
        const auto addVolumePass = [&](const MaterialPassShaders& shaders,
                                       const ShaderBindingMap& constantMap,
                                       HeterogeneousVolumeConstants constants, const IntVec3& size,
                                       uint32 cacheMode, GraphTextureView target,
                                       TraceScopeName& name, bool engine) noexcept -> Result<void> {
            constants.hvLightingCache = {static_cast<float>(size.x), static_cast<float>(size.y),
                                         static_cast<float>(size.z), 0.0f};
            constants.hvLights = {item.lightOffset, 0u, 0u, 0u};
            constants.hvCacheVoxelMin = {0u, 0u, 0u, cacheMode};
            constants.hvCacheVoxelMax = {static_cast<uint32>(size.x - 1),
                                         static_cast<uint32>(size.y - 1),
                                         static_cast<uint32>(size.z - 1), 1u};
            return addDispatch(shaders, HeterogeneousVolumeCacheBindingNames(), constantMap,
                               constants, target, HeterogeneousVolumeWrites{}, emptyVolume.Value(),
                               HeterogeneousVolumeCacheGroups(size.x),
                               HeterogeneousVolumeCacheGroups(size.y),
                               HeterogeneousVolumeCacheGroups(size.z), name, engine, false);
        };
        // 가림 볼륨을 만든다(간접광과 가림이 켜졌을 때만).
        const auto addAmbientOcclusion =
            [&](const MaterialPassShaders& shaders, const ShaderBindingMap& constantMap,
                HeterogeneousVolumeConstants constants, bool engine) noexcept -> Result<void> {
            if (!recorded || !indirect || !settings.ambientOcclusion) {
                return Result<void>::Success();
            }

            auto created = CreateHeterogeneousVolumeCache(graph, occlusionSize,
                                                          "HeterogeneousVolumeAmbientOcclusion");
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            auto write = graph.CreateTextureView(created.Value(), writeDesc);
            if (!write) {
                return Result<void>::Failure(write.Error());
            }

            constants.hvBoundsExtent.w = static_cast<float>(occlusionRays.maxStepCount);
            if (auto added =
                    addVolumePass(shaders, constantMap, constants, occlusionSize,
                                  HeterogeneousVolumeAmbientOcclusionCacheMode, write.Value(),
                                  HeterogeneousVolumeAmbientOcclusionPassName, engine);
                !added) {
                return added;
            }

            ambientOcclusion = created.Value();
            return Result<void>::Success();
        };
        // 스레드 범위는 ceil(render 크기 ÷ f)다(47.5d절 HV5 — UE GetScaledViewRect).
        const IntVec2 scaledRect =
            HeterogeneousVolumeDownsampledSize(view.view.renderSize, flags.downsampleFactor);
        const uint32 groupsX = HeterogeneousVolumeGroups(scaledRect.x);
        const uint32 groupsY = HeterogeneousVolumeGroups(scaledRect.y);
        const HeterogeneousVolumeWrites scatterWrites{holdoutWrite.Value(), velocityWrite.Value(),
                                                      beerWrite.Value()};
        const auto addScatterPass = [&](const HeterogeneousVolumeConstants& constants,
                                        GraphTexture cacheRead) noexcept {
            return addDispatch(material->heterogeneousVolume, HeterogeneousVolumeBindingNames(),
                               material->heterogeneousVolumeConstants, constants, output.Value(),
                               scatterWrites, cacheRead, groupsX, groupsY, 1u,
                               HeterogeneousVolumePassName, false, true);
        };
        // preshading(47.5f절 HV7a — UE RenderWithPreshading)이다: 머티리얼을 굽기 해상도의 3D
        // 텍스처 셋에 굽고, in-scattering이고 holdout이 아니면 광원마다 캐시 전체를 preshaded 캐시
        // CS로 더한 뒤 preshaded 단일 산란 하나가 구운 텍스처를 행진한다. 장치 형식이나 셰이더가
        // 없으면 그 볼륨을 그리지 않는다(조용히 live로 바꾸지 않는다).
        const auto addPreshading = [&]() noexcept -> Result<void> {
            const graphics::PixelFormat bakeFormat = HeterogeneousVolumePreshadingFormat(settings);
            const uint32 bakeIndex =
                static_cast<uint32>(HeterogeneousVolumeBakeFormatOf(bakeFormat));
            const bool bakeSupported = graphics::HasPixelFormatCaps(
                device.GetPixelFormatCaps(bakeFormat), graphics::PixelFormatCaps::Texture3D |
                                                           graphics::PixelFormatCaps::Filterable |
                                                           graphics::PixelFormatCaps::StorageWrite);
            const MaterialPassShaders* bakes[HeterogeneousVolumeBakeFormatCount] = {
                &material->heterogeneousVolumeBakeR16, &material->heterogeneousVolumeBakeR11G11B10,
                &material->heterogeneousVolumeBakeRgba16};
            const MaterialPassShaders* bake =
                (material->heterogeneousVolumeBakeMask & (1u << bakeIndex)) != 0 ? bakes[bakeIndex]
                                                                                 : nullptr;
            const HeterogeneousVolumePreshadedShaders* preshaded =
                OpenHeterogeneousVolumePreshaded();
            if (!bakeSupported || bake == nullptr || preshaded == nullptr) {
                if (!material->heterogeneousVolumePreshadingReported) {
                    material->heterogeneousVolumePreshadingReported = true;
                    Log::Warning(LogRenderer,
                                 "Render material {Index}:{Generation} heterogeneous volume "
                                 "preshading {Reason}; the heterogeneous volume is not drawn",
                                 item.material.slot.index, item.material.slot.generation,
                                 !bakeSupported
                                     ? "needs storage writes and filtered 3D sampling for the "
                                       "preshading pixel format"
                                     : "shaders are missing (recook the shaders)");
                }

                return Result<void>::Success();
            }

            if (mode == HeterogeneousVolumeLightingCache::Off &&
                !heterogeneousVolumePreshadingCacheReported_) {
                heterogeneousVolumePreshadingCacheReported_ = true;
                Log::Warning(LogRenderer,
                             "Renderer heterogeneous volume preshading needs a lighting cache "
                             "(render.heterogeneous_volumes.lighting_cache is 0); preshaded "
                             "volumes get no direct light");
            }

            // 굽기(UE FHeterogeneousVolumesBakeMaterialCS)다. 모든 voxel을 쓰므로 지우지 않는다.
            const IntVec3 bakeSize =
                HeterogeneousVolumePreshadingResolution(item.desc, settings, item.lod);
            const char* bakedNames[] = {"HeterogeneousVolumePreshadedExtinction",
                                        "HeterogeneousVolumePreshadedEmission",
                                        "HeterogeneousVolumePreshadedAlbedo"};
            GraphTexture baked[3];
            GraphTextureView bakedWrite[3];
            for (uint32 index = 0; index < 3; ++index) {
                graphics::TextureDesc bakedDesc;
                bakedDesc.dimension = graphics::TextureDimension::Texture3D;
                bakedDesc.width = static_cast<uint32>(bakeSize.x);
                bakedDesc.height = static_cast<uint32>(bakeSize.y);
                bakedDesc.depth = static_cast<uint32>(bakeSize.z);
                bakedDesc.format = bakeFormat;
                bakedDesc.usage = graphics::TextureUsage::Storage;
                auto created = graph.CreateTexture(bakedDesc, bakedNames[index]);
                if (!created) {
                    return Result<void>::Failure(created.Error());
                }

                auto write = graph.CreateTextureView(created.Value(), writeDesc);
                if (!write) {
                    return Result<void>::Failure(write.Error());
                }

                baked[index] = created.Value();
                bakedWrite[index] = write.Value();
            }

            HeterogeneousVolumeConstants preshadedBase = base;
            preshadedBase.hvResolution = {static_cast<float>(bakeSize.x),
                                          static_cast<float>(bakeSize.y),
                                          static_cast<float>(bakeSize.z), 0.0f};
            // 오프라인 렌더·velocity·holdout 출력은 preshading에 없다(UE PreshadingUtils.ush).
            preshadedBase.hvView.z = 0u;
            preshadedBase.hvView.w = 0u;
            preshadedBase.hvFeatures.x = 0u;
            if (auto added = addDispatch(
                    *bake, HeterogeneousVolumeBakeBindingNames(),
                    material->heterogeneousVolumeBakeConstants[bakeIndex], preshadedBase,
                    bakedWrite[0], HeterogeneousVolumeWrites{bakedWrite[1], bakedWrite[2], {}},
                    emptyVolume.Value(), HeterogeneousVolumeCacheGroups(bakeSize.x),
                    HeterogeneousVolumeCacheGroups(bakeSize.y),
                    HeterogeneousVolumeCacheGroups(bakeSize.z), HeterogeneousVolumeBakePassName,
                    false, false);
                !added || !recorded) {
                return added;
            }

            preshadedExtinction = baked[0];
            preshadedEmission = baked[1];
            preshadedAlbedo = baked[2];
            if (auto added = addAmbientOcclusion(preshaded->cache, preshaded->cacheConstants,
                                                 preshadedBase, true);
                !added || !recorded) {
                return added;
            }

            // 조명 캐시(UE RenderLightingCacheWithPreshadingCS)다: 캐시 전체, 광원 bounds로 자르지
            // 않는다. 방식 1의 투과율 캐시는 단일 산란이 읽지 않으므로 돌리지 않는다.
            const bool inscattering = mode == HeterogeneousVolumeLightingCache::Inscattering;
            if (inscattering && !HeterogeneousVolumeIsHoldout(item.desc, propagateAlpha)) {
                for (uint32 slot = item.lightOffset;
                     recorded && slot < item.lightOffset + item.lightCount; ++slot) {
                    HeterogeneousVolumeConstants constants = withCache(preshadedBase, shadowBias);
                    constants.hvLights = {slot, 1u, 0u, 0u};
                    constants.hvCacheVoxelMin = {0u, 0u, 0u, static_cast<uint32>(mode)};
                    constants.hvCacheVoxelMax = {static_cast<uint32>(cacheSize.x - 1),
                                                 static_cast<uint32>(cacheSize.y - 1),
                                                 static_cast<uint32>(cacheSize.z - 1), 1u};
                    if (auto added =
                            addDispatch(preshaded->cache, HeterogeneousVolumeCacheBindingNames(),
                                        preshaded->cacheConstants, constants, cacheWrite,
                                        HeterogeneousVolumeWrites{}, emptyVolume.Value(),
                                        HeterogeneousVolumeCacheGroups(cacheSize.x),
                                        HeterogeneousVolumeCacheGroups(cacheSize.y),
                                        HeterogeneousVolumeCacheGroups(cacheSize.z),
                                        HeterogeneousVolumePreshadedCachePassName, true, false);
                        !added) {
                        return added;
                    }
                }

                if (recorded && indirectInCache) {
                    if (auto added = addVolumePass(preshaded->cache, preshaded->cacheConstants,
                                                   withIndirect(preshadedBase), cacheSize,
                                                   static_cast<uint32>(mode), cacheWrite,
                                                   HeterogeneousVolumeIndirectPassName, true);
                        !added) {
                        return added;
                    }
                }
            }

            if (!recorded) {
                return Result<void>::Success();
            }

            // 단일 산란(UE RenderSingleScatteringWithPreshadingCS)이다: 광원 목록 없이 한 번,
            // 안개는 양끝 선형·height fog·볼륨 안개 켬, 배수 1이다.
            HeterogeneousVolumeConstants constants =
                inscattering ? withCache(preshadedBase, 0.0f) : preshadedBase;
            constants.hvLights = {item.lightOffset, 0u, 0u, 0u};
            constants.hvCacheVoxelMin.w = inscattering ? static_cast<uint32>(mode) : 0u;
            constants.hvCacheVoxelMax.w = 1u;
            constants.hvFog = {
                1.0f, static_cast<float>(HeterogeneousVolumeFogInscattering::LinearApproximation),
                1.0f, 1.0f};
            if (indirect && !indirectInCache) {
                constants = withIndirect(constants);
            }

            return addDispatch(preshaded->scatter, HeterogeneousVolumeBindingNames(),
                               preshaded->scatterConstants, constants, output.Value(),
                               scatterWrites, inscattering ? cacheTexture : emptyVolume.Value(),
                               groupsX, groupsY, 1u, HeterogeneousVolumePreshadedPassName, true,
                               false);
        };

        if (recorded && !settings.preshading) {
            if (auto added =
                    addAmbientOcclusion(material->heterogeneousVolumeCache,
                                        material->heterogeneousVolumeCacheConstants, base, false);
                !added) {
                return ResultType::Failure(added.Error());
            }
        }

        // 단일 산란이 표본마다 간접광을 더하는 볼륨의 상수다.
        const HeterogeneousVolumeConstants scatterBase =
            indirect && !indirectInCache ? withIndirect(base) : base;
        if (recorded && settings.preshading) {
            if (auto added = addPreshading(); !added) {
                return ResultType::Failure(added.Error());
            }
        } else if (recorded && mode == HeterogeneousVolumeLightingCache::Inscattering) {
            // UE RenderWithInscatteringVolumePipeline: holdout이 아니면(UE IsHoldout — alpha 전파 ∧
            // 볼륨 holdout, 47.5d절 HV5) 광원마다 캐시를 더하고(:1661–1715), 단일 산란 하나가
            // 캐시를 읽는다(그림자 bias 0 — 행진하지 않는다).
            if (!HeterogeneousVolumeIsHoldout(item.desc, propagateAlpha)) {
                for (uint32 slot = item.lightOffset;
                     recorded && slot < item.lightOffset + item.lightCount; ++slot) {
                    if (auto added = addCachePass(slot); !added) {
                        return ResultType::Failure(added.Error());
                    }
                }

                if (recorded && indirectInCache) {
                    if (auto added =
                            addVolumePass(material->heterogeneousVolumeCache,
                                          material->heterogeneousVolumeCacheConstants,
                                          withIndirect(base), cacheSize, static_cast<uint32>(mode),
                                          cacheWrite, HeterogeneousVolumeIndirectPassName, false);
                        !added) {
                        return ResultType::Failure(added.Error());
                    }
                }
            }

            if (recorded) {
                if (auto added = addScatterPass(withCache(scatterBase, 0.0f), cacheTexture);
                    !added) {
                    return ResultType::Failure(added.Error());
                }
            }
        } else if (recorded && mode == HeterogeneousVolumeLightingCache::Transmittance) {
            // UE RenderWithTransmittanceVolumePipeline(:1488–1636): 광원마다(없으면 한 번) 볼륨
            // 그림자 광원이면 투과율 캐시를 채우고 그 광원의 단일 산란을 돌린다. 발광·투과율은
            // 마지막만 쓴다.
            const uint32 passes = math::Max(item.lightCount, 1u);
            for (uint32 pass = 0; recorded && pass < passes; ++pass) {
                HeterogeneousVolumeConstants constants = scatterBase;
                constants.hvCacheVoxelMax.w = pass + 1 == passes ? 1u : 0u;
                GraphTexture cacheRead = emptyVolume.Value();
                if (item.lightCount > 0) {
                    const uint32 slot = item.lightOffset + pass;
                    constants.hvLights = {slot, 1u, 0u, 0u};
                    if (volumes.lightVolumetricShadows[slot] != 0) {
                        if (auto added = addCachePass(slot); !added) {
                            return ResultType::Failure(added.Error());
                        }

                        constants = withCache(constants, shadowBias);
                        cacheRead = cacheTexture;
                    }
                } else {
                    constants.hvLights = {item.lightOffset, 0u, 0u, 0u};
                }

                if (recorded) {
                    if (auto added = addScatterPass(constants, cacheRead); !added) {
                        return ResultType::Failure(added.Error());
                    }
                }
            }
        } else if (recorded) {
            if (auto added = addScatterPass(scatterBase, emptyVolume.Value()); !added) {
                return ResultType::Failure(added.Error());
            }
        }

        if (!recorded && !material->recordFailureReported) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} heterogeneous volume could not be "
                       "recorded{Link}; the heterogeneous volume is not drawn",
                       item.material.slot.index, item.material.slot.generation,
                       cache.LastLinkFailure());
            material->recordFailureReported = true;
        }
    }

    // Beer 카메라 텍스처를 view AVSM 버퍼의 카메라 구역(시작 R = 광원 구역 원소 수)으로
    // 바꾼다(47.5e절 HV6c1 — UE ConvertBeerLawShadowMapToVolumetricShadowMapCS). 텍셀은 카메라 맵
    // 픽셀 + view min ÷ f다(단일 산란이 쓴 자리).
    if (beerCamera) {
        const HeterogeneousVolumeCameraMapSetup& camera = view.heterogeneousVolumeShadows.camera;
        const uint64 region =
            HeterogeneousVolumeAvsmLightRegionElements(view.heterogeneousVolumeShadows);
        const uint32 offsetX =
            static_cast<uint32>(view.view.viewRectMin.x / flags.downsampleFactor);
        const uint32 offsetY =
            static_cast<uint32>(view.view.viewRectMin.y / flags.downsampleFactor);
        HeterogeneousVolumeAvsmConstants beerConstants{};
        beerConstants.avsmMap = {static_cast<uint32>(camera.width),
                                 static_cast<uint32>(camera.height), 1u,
                                 HeterogeneousVolumeBeerCameraSampleCount};
        beerConstants.avsmControl = {
            0u, static_cast<uint32>(region),
            static_cast<uint32>(region + 4ull * static_cast<uint64>(camera.width) *
                                             static_cast<uint64>(camera.height)),
            (offsetX & 0xFFFFu) | ((offsetY & 0xFFFFu) << 16u)};
        if (auto added = AddHeterogeneousVolumeAvsmDispatch(
                graph, cache, *shaders_, heterogeneousVolumeAvsm_.beerToAvsmEntry,
                *heterogeneousVolumeAvsm_.beerToAvsmMap, GraphBufferView{}, GraphBufferView{},
                beerTexture.Value(), inputs.shadows.avsmWrite, beerConstants,
                HeterogeneousVolumeBeerToAvsmPassName);
            !added) {
            return ResultType::Failure(added.Error());
        }

        result.cameraRecord = cameraRecord;
    }

    // 합성 PS가 늘 묶는 카메라 맵 자원이다(기록이 없으면 읽지 않는다).
    result.cameraComposite = settings.translucencyComposite;
    result.sceneDepth = inputs.sceneDepth;
    result.lightData = inputs.lightData;
    result.avsm = inputs.shadows.avsm;
    // 업샘플·필터(47.5d절 HV5)다. CS가 없으면(옛 쿠킹) Error 한 번 — 합성이 남은 배율로 최근접으로
    // 읽는다.
    result.radiance = radiance.Value();
    result.radianceFactor = flags.downsampleFactor;
    const HeterogeneousVolumeUpsamplePlan plan = HeterogeneousVolumeUpsampleSteps(
        flags.downsampleFactor, HeterogeneousVolumeUpsampleMode(settings));
    if (plan.stepCount > 0) {
        if (!heterogeneousVolumeUpsample_.IsOpen()) {
            if (!heterogeneousVolumeUpsampleMissingReported_) {
                heterogeneousVolumeUpsampleMissingReported_ = true;
                Log::Error(LogRenderer,
                           "Renderer heterogeneous volume upsample shaders are missing from the "
                           "engine shader set (stale cook); the volumes are composed without "
                           "upsampling");
            }
        } else {
            auto upsampled = AddHeterogeneousVolumeUpsamplePasses(
                graph, cache, *shaders_, heterogeneousVolumeUpsample_, view.view, settings,
                radiance.Value(), targetSize, flags.downsampleFactor, plan);
            if (!upsampled) {
                return ResultType::Failure(upsampled.Error());
            }

            result.radiance = upsampled.Value();
            result.radianceFactor = plan.residualFactor;
        }
    }

    return ResultType::Success(result);
}

Result<void> RendererGpu::AddHeterogeneousVolumeComposePass(
    RenderGraph& graph, PipelineCache& cache, GraphTexture sceneColor,
    const HeterogeneousVolumeOutputs& volumes, const RenderView& view,
    const SharedConstantBindings& bindings) noexcept {
    const GraphTexture radiance = volumes.radiance;
    if (sceneColor.IsNull() || radiance.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔진 집합이 옛 쿠킹이면 열리지 않았다 — 한 번 알리고 그리지 않는다.
    if (!heterogeneousVolumeCompose_.IsOpen()) {
        if (!heterogeneousVolumeComposeMissingReported_) {
            heterogeneousVolumeComposeMissingReported_ = true;
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume compose shader is missing from the engine "
                       "shader set (stale cook); the volumes are not composed");
        }

        return Result<void>::Success();
    }

    auto request = FullscreenPipelineRequest(*shaders_, heterogeneousVolumeCompose_.entry,
                                             RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    // PS 하나를 장면 색에 그린다(휘도 합성과 holdout alpha 합성이 같은 모양이다).
    const auto addCompose = [&](const FullscreenPixelShader& pixel,
                                const graphics::ColorTargetBlend& blend, TraceScopeName& name,
                                const char* what) noexcept -> Result<void> {
        auto request = FullscreenPipelineRequest(*shaders_, pixel.entry, RendererSceneColorFormat);
        if (!request) {
            return Result<void>::Failure(request.Error());
        }

        GraphicsPipelineRequest pipeline = request.Value();
        pipeline.vertexEntry = heterogeneousVolumeVertexEntry_;
        pipeline.state.drawConstantBytes = sizeof(HeterogeneousVolumeComposeConstants);
        pipeline.state.bindings = HeterogeneousVolumeComposeBindingNames();
        SetBlend(pipeline.state, blend);
        auto handle = cache.FindOrCreate(pipeline);
        if (!handle) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume {What} pipeline could not be "
                       "created: {Error}",
                       what, ErrorCodeName(handle.Error()));
            return Result<void>::Failure(handle.Error());
        }

        auto* parameters = graph.AllocateParameters<HeterogeneousVolumeComposeParameters>();
        auto failures = graph.Arena().TryNew<uint32>(0u);
        if (parameters == nullptr || !failures) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->heterogeneousVolumeRadiance.texture = radiance;
        parameters->heterogeneousVolumeHoldout.texture = volumes.holdout;
        GraphColorTarget color;
        color.texture = sceneColor;
        color.load = GraphLoadAction::Load;
        GraphPassAccesses accesses(graph);
        accesses.ColorTarget(color).Texture(radiance, graphics::ResourceAccess::SrvGraphics);
        if (!volumes.holdout.IsNull()) {
            accesses.Texture(volumes.holdout, graphics::ResourceAccess::SrvGraphics);
        }

        // 반투명 합성 카메라 맵(47.5e절 HV6c1)이다 — 기록이 없으면 셰이더가 읽지 않지만 늘
        // 묶는다.
        if (volumes.sceneDepth.IsNull() || volumes.lightData.IsNull() || volumes.avsm.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        parameters->heterogeneousVolumeSceneDepth.texture = volumes.sceneDepth;
        parameters->heterogeneousVolumeComposeLightData.view = volumes.lightData;
        parameters->heterogeneousVolumeShadowAvsm.view = volumes.avsm;
        accesses.Texture(volumes.sceneDepth, graphics::ResourceAccess::SrvGraphics)
            .BufferView(volumes.lightData, graphics::ResourceAccess::SrvGraphics)
            .BufferView(volumes.avsm, graphics::ResourceAccess::SrvGraphics);

        HeterogeneousVolumeComposeRecord record(bindings);
        record.slotMap = pixel.slotMap;
        record.resourceMap = pixel.resourceMap.Get();
        record.parameters = parameters;
        // 휘도는 남은 배율, holdout은 처음 축소 배율로 읽는다(47.5d절 HV5).
        record.constants.factors = {math::Max(volumes.radianceFactor, 1),
                                    math::Max(volumes.holdoutFactor, 1), volumes.cameraRecord,
                                    volumes.cameraComposite ? 1 : 0};
        record.viewport = graphics::Viewport{static_cast<float>(view.viewRectMin.x),
                                             static_cast<float>(view.viewRectMin.y),
                                             static_cast<float>(view.renderSize.x),
                                             static_cast<float>(view.renderSize.y),
                                             0.0f,
                                             1.0f};
        record.scissor = graphics::ScissorRect{
            static_cast<uint32>(view.viewRectMin.x), static_cast<uint32>(view.viewRectMin.y),
            static_cast<uint32>(view.renderSize.x), static_cast<uint32>(view.renderSize.y)};
        record.pipeline = handle.Value();
        record.failures = failures.Value();
        auto added = graph.AddPass(name, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                                   [record](GraphPassContext& pass) noexcept {
                                       ExecuteHeterogeneousVolumeCompose(pass, record);
                                   });
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    };

    if (auto composed = addCompose(heterogeneousVolumeCompose_, HeterogeneousVolumeComposeBlend(),
                                   HeterogeneousVolumeComposePassName, "compose");
        !composed) {
        return composed;
    }

    if (volumes.holdout.IsNull()) {
        return Result<void>::Success();
    }

    // holdout alpha 합성(47.5d절 HV5)이다. 옛 쿠킹이면 한 번 알리고 alpha를 더하지 않는다.
    if (!heterogeneousVolumeHoldoutCompose_.IsOpen()) {
        if (!heterogeneousVolumeHoldoutMissingReported_) {
            heterogeneousVolumeHoldoutMissingReported_ = true;
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume holdout compose shader is missing from the "
                       "engine shader set (stale cook); holdout volumes do not write alpha");
        }

        return Result<void>::Success();
    }

    return addCompose(heterogeneousVolumeHoldoutCompose_, HeterogeneousVolumeHoldoutComposeBlend(),
                      HeterogeneousVolumeHoldoutComposePassName, "holdout compose");
}

graphics::PipelineBindingNames HeterogeneousVolumeComposeBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = HeterogeneousVolumeComposeLightDataName;
    names.bufferViews[1] = HeterogeneousVolumeShadowAvsmName;
    return names;
}

Result<HeterogeneousVolumeShadowResources> RendererGpu::AddHeterogeneousVolumeShadowPasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures, const RenderViewResult& view,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    GraphBufferView lightData, GraphTexture sceneDepth,
    HeterogeneousVolumeVoxelGridResources& voxelGrid) noexcept {
    using ResultType = Result<HeterogeneousVolumeShadowResources>;
    const HeterogeneousVolumeShadowView& shadows = view.heterogeneousVolumeShadows;
    // 쓰지 않는 쪽과 그림자 맵 CS가 묶는 빈 자원이다(47.5e절 HV6b — 그림자 맵 CS는 자기 맵을 읽지
    // 않는다).
    auto emptyMaps = CreateHeterogeneousVolumeShadowMapEmpty(graph);
    auto emptyAvsm = CreateHeterogeneousVolumeShadowAvsmEmpty(graph);
    if (!emptyMaps || !emptyAvsm) {
        return ResultType::Failure(!emptyMaps ? emptyMaps.Error() : emptyAvsm.Error());
    }

    HeterogeneousVolumeShadowResources resources;
    resources.maps = emptyMaps.Value();
    resources.avsm = emptyAvsm.Value();
    uint32 layers = 0;
    for (const HeterogeneousVolumeShadowMap& map : shadows.maps) {
        layers += map.recorded ? 1u : 0u;
    }

    bool lightMaps = layers > 0 && shadows.maxFaces > 0 && shadows.resolution > 0;
    // AVSM 카메라 맵(47.5e절 HV6c2)은 기록이 붙고 시전 볼륨이 있으면 그림자 CS로, 격자 카메라
    // 맵(47.5f절 HV7b1)이면 격자 그림자 CS로 만든다.
    bool cameraMap = shadows.cameraRecordOffset >= 0 && shadows.camera.avsm &&
                     (shadows.cameraCasterCount > 0 || shadows.cameraGrid);
    // view AVSM 버퍼(광원 구역 — indirection 4·r²·Σn 뒤 표본 r²·Σn·S, 그 뒤 반투명 합성 카메라
    // 구역 w·h·(4 + S(M_cam)) — 47.5e절 HV6b·HV6c1·HV6c2)를 0(노드 0개 — 투과율 1)으로 지운다.
    // 표본이 빠진 맵(CS 없음·합치기·압축 없음)도 투과율 1이다. 카메라 구역은 AVSM 카메라 맵이면
    // 아래에서, Beer 카메라 맵이면 이종 볼륨 pass가 채운다.
    if ((lightMaps && shadows.avsm) || shadows.cameraRecordOffset >= 0) {
        auto buffer = CreateHeterogeneousVolumeUintBuffer(
            graph, HeterogeneousVolumeAvsmViewElements(shadows), "HeterogeneousVolumeShadowAvsm");
        if (!buffer) {
            return ResultType::Failure(buffer.Error());
        }

        if (auto cleared = AddHeterogeneousVolumeAvsmClear(graph, buffer.Value().write); !cleared) {
            return ResultType::Failure(cleared.Error());
        }

        resources.avsm = buffer.Value().read;
        resources.avsmWrite = buffer.Value().write;
    }

    if (!lightMaps && !cameraMap) {
        return ResultType::Success(resources);
    }

    if (lightData.IsNull() || (cameraMap && sceneDepth.IsNull())) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 파란 잡음 시스템 텍스처(jitter·오프라인 화면 jitter)다. 머티리얼 문맥이 있으면 늘 있다.
    if (systemTextures_.blueNoise.IsNull()) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    auto blueNoise =
        ImportTextureOnce(device, handles, graph, importedTextures, systemTextures_.blueNoise);
    if (!blueNoise) {
        return ResultType::Failure(blueNoise.Error());
    }

    const int32 resolution = shadows.resolution;
    const bool avsm = shadows.avsm;
    const HeterogeneousVolumeSettings& settings = renderer_->GetHeterogeneousVolumeSettings();
    const uint32 pixels = static_cast<uint32>(resolution) * static_cast<uint32>(resolution);
    const uint32 maxSampleCount = shadows.maxSampleCount;
    const bool compression = settings.shadowUseAvsmCompression;
    GraphTextureView write16;
    GraphTextureView write32;
    const GraphBufferView avsmWrite = resources.avsmWrite;
    const uint64 stride = HeterogeneousVolumeAvsmSampleStride(maxSampleCount);
    bool precision32 = false;
    // 합치기·압축 CS가 없으면(옛 쿠킹) AVSM 광원 맵·카메라 맵을 만들지 않는다(Warning 한 번 —
    // Beer 광원 맵은 그대로 만든다).
    if (((lightMaps && avsm) || cameraMap) && !heterogeneousVolumeAvsm_.IsOpen()) {
        if (!heterogeneousVolumeAvsmMissingReported_) {
            heterogeneousVolumeAvsmMissingReported_ = true;
            Log::Warning(
                LogRenderer,
                "Renderer heterogeneous volume adaptive shadow maps need the combine, "
                "compress and Beer conversion compute shaders (recook the engine shaders); "
                "heterogeneous volumes cast no shadows and are not composited with "
                "translucency (reported once)");
        }

        lightMaps = lightMaps && !avsm;
        cameraMap = false;
    }

    // 격자 맵(47.5f절 HV7b1)은 장면 렌더의 GPU 격자를 읽는다(처음 그리는 view가 만든다). 만들지
    // 못했으면(빈 격자·엔진 CS 없음·장치 상한 — 만들기가 알린다) 격자 맵을 그리지 않는다(view
    // 버퍼는 지운 값 — 투과율 1).
    const bool gridLights = lightMaps && shadows.voxelGrid;
    const bool gridCamera = cameraMap && shadows.cameraGrid;
    if ((gridLights || gridCamera) && !voxelGrid.built) {
        if (auto built = AddHeterogeneousVolumeVoxelGridPasses(
                device, handles, graph, cache, importedTextures, view, sceneParameters, bindings,
                blueNoise.Value(), renderer_->GetHeterogeneousVolumeVoxelGrid(),
                view.constants.stateFrameIndex, voxelGrid);
            !built) {
            return ResultType::Failure(built.Error());
        }
    }

    if (voxelGrid.top.IsNull()) {
        lightMaps = lightMaps && !gridLights;
        cameraMap = cameraMap && !gridCamera;
    }

    if (lightMaps && !avsm) {
        // 장치(47.5e절): 맵 형식의 storage 읽고 쓰기(CS가 EXPAND로 합친다)와 선형 필터(표본)가
        // 필요하다.
        const graphics::PixelFormatCaps needed =
            graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Filterable |
            graphics::PixelFormatCaps::StorageRead | graphics::PixelFormatCaps::StorageWrite;
        const auto supports = [&device](graphics::PixelFormat format) noexcept {
            return graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format), needed);
        };
        precision32 = shadows.precision32;
        if (precision32 && !supports(HeterogeneousVolumeShadowMapFormat32)) {
            if (!heterogeneousVolumeShadow32Reported_) {
                heterogeneousVolumeShadow32Reported_ = true;
                Log::Warning(LogRenderer,
                             "Renderer heterogeneous volume shadow maps need RGBA32Float storage "
                             "read and write and filtering for precision 1; they are drawn in "
                             "RGBA16Float (reported once)");
            }

            precision32 = false;
        }

        if (!precision32 && !supports(HeterogeneousVolumeShadowMapFormat)) {
            if (!heterogeneousVolumeShadowUnsupportedReported_) {
                heterogeneousVolumeShadowUnsupportedReported_ = true;
                Log::Warning(LogRenderer,
                             "Renderer heterogeneous volume shadow maps need RGBA16Float storage "
                             "read and write and filtering; heterogeneous volumes cast no shadows "
                             "(reported once)");
            }

            lightMaps = false;
        }
    }

    if (lightMaps && !avsm) {
        // 맵 배열(폭 r × 최대 면 수, 높이 r, 층 = 맵 수)과 쓰지 않는 쪽 형식의 1×1×1이다.
        graphics::TextureDesc desc;
        desc.dimension = graphics::TextureDimension::Texture2DArray;
        desc.width = static_cast<uint32>(resolution) * shadows.maxFaces;
        desc.height = static_cast<uint32>(resolution);
        desc.arraySize = layers;
        desc.format =
            precision32 ? HeterogeneousVolumeShadowMapFormat32 : HeterogeneousVolumeShadowMapFormat;
        desc.usage = graphics::TextureUsage::Storage;
        auto maps = graph.CreateTexture(desc, "HeterogeneousVolumeShadowMaps");
        if (!maps) {
            return ResultType::Failure(maps.Error());
        }

        graphics::TextureDesc unusedDesc = desc;
        unusedDesc.width = 1;
        unusedDesc.height = 1;
        unusedDesc.arraySize = 1;
        unusedDesc.format =
            precision32 ? HeterogeneousVolumeShadowMapFormat : HeterogeneousVolumeShadowMapFormat32;
        unusedDesc.usage = graphics::TextureUsage::Storage;
        auto unused = graph.CreateTexture(unusedDesc, "HeterogeneousVolumeShadowMapsUnused");
        if (!unused) {
            return ResultType::Failure(unused.Error());
        }

        graphics::TextureViewDesc writeDesc;
        writeDesc.access = graphics::ViewAccess::ReadWrite;
        auto mapWrite = graph.CreateTextureView(maps.Value(), writeDesc);
        auto unusedWrite = graph.CreateTextureView(unused.Value(), writeDesc);
        if (!mapWrite || !unusedWrite) {
            return ResultType::Failure(!mapWrite ? mapWrite.Error() : unusedWrite.Error());
        }

        // clear 값은 무효(투과율 1)다 — dispatch가 빠진 텍셀도 그림자를 만들지 않는다(47.5e절).
        if (auto cleared = AddHeterogeneousVolumeTextureClear(
                graph, device, *shaders_, cache, mapWrite.Value(),
                IntVec3(static_cast<int32>(desc.width), resolution, static_cast<int32>(layers)),
                ClearValue::Float(HeterogeneousVolumeShadowClearDistance, 0.0f, 1.0f, 1.0f),
                HeterogeneousVolumeShadowClearPassName, "shadow maps");
            !cleared) {
            return ResultType::Failure(cleared.Error());
        }

        resources.maps = maps.Value();
        write16 = precision32 ? unusedWrite.Value() : mapWrite.Value();
        write32 = precision32 ? mapWrite.Value() : unusedWrite.Value();
    }

    HeterogeneousVolumeDispatchFlags flags;
    flags.offline = HeterogeneousVolumeOfflineRender(settings, view.view);
    const graphics::ResourceAccess srv = graphics::ResourceAccess::SrvCompute;
    // 시전 볼륨 하나의 그림자 맵 CS dispatch다(47.5e절 HV6a·HV6b·HV6c2): 기록 recordOffset의 맵
    // (Beer 배열 층 layer, 또는 AVSM)을 (⌈w/8⌉, ⌈h/8⌉, 면 수)로 쓰고, AVSM이면 새 list(원소
    // listElements)를 만들어 그 읽기 view를 돌려준다(그리지 않았으면 null). 카메라 기록이면 장면
    // 깊이를 묶고 hvView.x = 카메라 축소 배율, hvLights.z = 장면 깊이 자르기 0/1이다.
    const auto addCaster = [&](const HeterogeneousVolumeShadowCaster& caster, bool avsmMap,
                               uint32 recordOffset, float traceDistance, uint32 layer, uint32 width,
                               uint32 height, uint32 faces, uint64 listElements,
                               bool camera) noexcept -> Result<GraphBufferView> {
        using CasterResult = Result<GraphBufferView>;
        MaterialPassShaders* shadowShaders = nullptr;
        const ShaderBindingMap* constantMap = nullptr;
        MaterialGpu* material = PrepareMaterial(device, caster.material);
        const bool hasShader = material != nullptr && material->hasHeterogeneousVolume &&
                               (avsmMap ? material->hasHeterogeneousVolumeAvsmShadow
                                        : material->hasHeterogeneousVolumeShadow);
        if (hasShader) {
            shadowShaders = avsmMap ? &material->heterogeneousVolumeAvsmShadow
                                    : &material->heterogeneousVolumeShadow;
            constantMap = avsmMap ? &material->heterogeneousVolumeAvsmShadowConstants
                                  : &material->heterogeneousVolumeShadowConstants;
        } else if (material != nullptr && !material->heterogeneousVolumeShadowFailureReported) {
            // 준비 실패는 PrepareMaterial이 revision마다 알린다. CS가 없으면 여기서 한 번
            // 알린다 (조용히 그림자를 빼지 않는다).
            material->heterogeneousVolumeShadowFailureReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no heterogeneous volume "
                         "{Kind} shadow map shader (not a Volume material, no compute path or a "
                         "stale cook); the volume is left out of heterogeneous volume shadow and "
                         "camera maps",
                         caster.material.slot.index, caster.material.slot.generation,
                         avsmMap ? "adaptive" : "Beer");
        }

        if (shadowShaders == nullptr) {
            return CasterResult::Success(GraphBufferView{});
        }

        // 크기 0 축이라 역행렬이 없으면 그리지 않는다(빈 볼륨).
        const Mat4d toTranslated = caster.desc.instanceToLocal * caster.desc.localToWorld *
                                   Mat4d::Translation(-view.view.cameraLocation);
        if (!toTranslated.TryInverse()) {
            return CasterResult::Success(GraphBufferView{});
        }

        ComputePipelineRequest request;
        request.set = shadowShaders->computeSet;
        request.computeEntry = shadowShaders->computeEntry;
        request.state.drawConstantBytes = sizeof(MeshDrawConstants);
        request.state.bindings = avsmMap ? HeterogeneousVolumeAvsmShadowBindingNames()
                                         : HeterogeneousVolumeShadowBindingNames();
        auto pipeline = cache.FindOrCreate(request);
        auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
        auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
            MaterialTextureBindingCapacity(material->textures.Size()));
        auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
            MaterialPagedTextureBindingCapacity(material->textures.Size()));
        auto* parameters = graph.AllocateParameters<MeshPassParameters>();
        auto failures = graph.Arena().TryNew<uint32>(0u);
        if (!drawMaterial || !textureBindings || !pagedBindings || parameters == nullptr ||
            !failures) {
            return CasterResult::Failure(ErrorCode::OutOfMemory);
        }

        GraphPassAccesses accesses(graph);
        bool recorded = static_cast<bool>(pipeline);
        uint32 textureCount = 0;
        for (usize slot = 0; recorded && slot < material->textures.Size(); ++slot) {
            // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가
            // 묶는다(48.10절 4).
            if (material->textures[slot].IsNull()) {
                continue;
            }

            auto texture = ImportMaterialTexture(device, handles, graph, importedTextures,
                                                 *material, slot, material->textures[slot]);
            if (!texture) {
                recorded = false;
                break;
            }

            accesses.Texture(texture.Value(), srv);
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                const uint32 bindSlot =
                    shadowShaders->textureSlots[slot * MaterialStageCount + stage];
                if (bindSlot != NoMaterialBindingSlot) {
                    textureBindings.Value()[textureCount++] =
                        MaterialTextureBinding{MaterialBindStage(shadowShaders->compute, stage),
                                               bindSlot, texture.Value()};
                }
            }
        }

        // SVT는 desc 프레임이다(47.5g절 1 — 음수는 uint32로 범위 밖이라 없음 binding).
        uint32 pagedTextureCount = 0;
        const uint32 svtFrame = static_cast<uint32>(caster.desc.sparseVolumeTextureFrame);
        recorded = recorded && AppendMaterialPagedTextureBindings(
                                   graph, accesses, srv, *material, *shadowShaders, svtFrame,
                                   textureBindings.Value().Data(), textureCount,
                                   pagedBindings.Value().Data(), pagedTextureCount, nullptr)
                                   .IsOk();
        if (!recorded) {
            if (!material->recordFailureReported) {
                material->recordFailureReported = true;
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} heterogeneous volume shadow "
                           "map could not be recorded{Link}; the volume is left out of "
                           "heterogeneous volume shadow and camera maps",
                           caster.material.slot.index, caster.material.slot.generation,
                           cache.LastLinkFailure());
            }

            return CasterResult::Success(GraphBufferView{});
        }

        // AVSM list(시전 볼륨마다 원소 2·w·h·n·M — 47.5e절 HV6b)다.
        HeterogeneousVolumeUintBuffer list;
        if (avsmMap) {
            auto created = CreateHeterogeneousVolumeUintBuffer(graph, listElements,
                                                               "HeterogeneousVolumeAvsmLinkedList");
            if (!created) {
                return CasterResult::Failure(created.Error());
            }

            list = created.Value();
        }

        // 장면 파라미터를 복사해 기록이 붙은 광원 데이터·파란 잡음·빈 그림자 자원(카메라 맵은
        // 장면 깊이도)을 바꾼다.
        *parameters = sceneParameters;
        parameters->forwardLight.lightData.view = lightData;
        parameters->systemTextures.blueNoise.texture = blueNoise.Value();
        parameters->heterogeneousVolumeShadowMaps.texture = emptyMaps.Value();
        parameters->heterogeneousVolumeShadowMaps.sampler =
            SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
        parameters->heterogeneousVolumeShadowAvsm.view = emptyAvsm.Value();
        accesses.BufferView(lightData, srv)
            .Texture(blueNoise.Value(), srv)
            .Texture(emptyMaps.Value(), srv)
            .BufferView(emptyAvsm.Value(), srv);
        if (camera) {
            parameters->sceneDepth.texture = sceneDepth;
            accesses.Texture(sceneDepth, srv);
        }

        if (!sceneParameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses.Texture(sceneParameters.systemTextures.perlinNoiseGradient.texture, srv)
                .Texture(sceneParameters.systemTextures.perlinNoise3D.texture, srv);
        }

        const GraphBufferView sceneBuffers[] = {sceneParameters.sceneResources.instanceData.view,
                                                sceneParameters.sceneResources.instanceIndices.view,
                                                sceneParameters.sceneResources.skinData.view,
                                                sceneParameters.sceneResources.morphDeltas.view,
                                                sceneParameters.sceneResources.clothVertices.view};
        for (const GraphBufferView buffer : sceneBuffers) {
            if (!buffer.IsNull()) {
                accesses.BufferView(buffer, srv);
            }
        }

        if (avsmMap) {
            accesses.BufferView(list.write, graphics::ResourceAccess::UavCompute);
        } else {
            accesses.TextureView(write16, graphics::ResourceAccess::UavCompute)
                .TextureView(write32, graphics::ResourceAccess::UavCompute);
        }

        MaterialDraw& bound = *drawMaterial.Value();
        bound.compute = shadowShaders->compute;
        bound.slotMap = shadowShaders->slotMap;
        bound.resourceMap = shadowShaders->resourceMap.Get();
        bound.textureSamplerSlots = shadowShaders->textureSamplerSlots.View();
        bound.constants = material->constants;
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            bound.constantSlots[stage] = shadowShaders->constantSlots[stage];
            bound.sharedWrapSlots[stage] = shadowShaders->sharedWrapSlots[stage];
            bound.sharedClampSlots[stage] = shadowShaders->sharedClampSlots[stage];
        }

        bound.textures = textureBindings.Value().Data();
        bound.textureCount = textureCount;
        bound.pagedTextures = pagedBindings.Value().Data();
        bound.pagedTextureCount = pagedTextureCount;
        // 볼륨 상수(47.5e절): 그림자 step 계수에 LOD 계수(cascade 맵은 1)를 곱하고, hvShadow =
        // Beer (맵 추적 거리, 기록 위치, 층, 32-bit)·AVSM (맵 추적 거리, 기록 위치, 절대·상대
        // 오차 문턱), AVSM hvFeatures.z = 압축이다. 광원 목록·안개는 쓰지 않는다.
        HeterogeneousVolumeViewItem item;
        item.row = caster.row;
        item.material = caster.material;
        item.desc = caster.desc;
        item.worldBounds = caster.worldBounds;
        HeterogeneousVolumeConstants constants = MakeHeterogeneousVolumeConstants(
            item, settings, view.view, HeterogeneousVolumeLightingCache::Off, flags, false);
        constants.hvSteps = {settings.stepSize, caster.desc.stepFactor, settings.shadowStepSize,
                             caster.desc.shadowStepFactor * caster.lodFactor};
        constants.hvLights = {0u, 0u, 0u, 0u};
        constants.hvFog = {0.0f, 0.0f, 0.0f, 0.0f};
        if (avsmMap) {
            constants.hvShadow = {traceDistance, static_cast<float>(recordOffset),
                                  math::Max(settings.shadowAbsoluteErrorThreshold, 0.0f),
                                  math::Max(settings.shadowRelativeErrorThreshold, 0.0f)};
            constants.hvFeatures.z = compression ? 1u : 0u;
        } else {
            constants.hvShadow = {traceDistance, static_cast<float>(recordOffset),
                                  static_cast<float>(layer), precision32 ? 1.0f : 0.0f};
        }

        // 카메라 맵(47.5e절 HV6c2): 장면 깊이 view 픽셀 = 텍셀 × 카메라 축소 배율 + view min이다.
        if (camera) {
            constants.hvView.x = static_cast<uint32>(math::Max(shadows.camera.downsampleFactor, 1));
            constants.hvLights.z = settings.shadowUseCameraSceneDepth ? 1u : 0u;
        }

        HeterogeneousVolumeRecord record(bindings);
        record.pipeline = pipeline.Value();
        record.material = drawMaterial.Value();
        record.constantMap = constantMap;
        record.parameters = parameters;
        record.constants = constants;
        if (avsmMap) {
            record.outputBuffer = list.write;
        } else {
            record.output = write16;
            record.write1 = write32;
        }

        record.groupsX = HeterogeneousVolumeGroups(static_cast<int32>(width));
        record.groupsY = HeterogeneousVolumeGroups(static_cast<int32>(height));
        record.groupsZ = faces;
        record.failures = failures.Value();
        TraceScopeName& passName = avsmMap ? HeterogeneousVolumeAvsmShadowMapPassName
                                           : HeterogeneousVolumeShadowMapPassName;
        if (auto added =
                graph.AddPass(passName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                              [record](GraphPassContext& pass) noexcept {
                                  ExecuteHeterogeneousVolume(pass, record);
                              });
            !added) {
            return CasterResult::Failure(added.Error());
        }

        return CasterResult::Success(avsmMap ? list.read : GraphBufferView{});
    };
    // 맵 하나의 시전 볼륨들([casterOffset, casterOffset + casterCount))을 그린다. AVSM이면 둘째
    // 볼륨부터 앞 list와 합치고(UE CombineVolumetricShadowMapsCS — 순서대로) 압축 CS가 view
    // 버퍼에 쓴다(UE CompressVolumetricShadowMapCS — list가 없으면 0 그대로). 격자 맵(grid —
    // 47.5f절 HV7b1, 늘 AVSM·시전 볼륨 없음)은 격자 그림자 CS의 list 하나를 압축한다.
    const auto addMap = [&](uint32 casterOffset, uint32 casterCount, bool avsmMap,
                            uint32 recordOffset, float traceDistance, uint32 layer, uint32 width,
                            uint32 height, uint32 faces, uint32 sampleCount,
                            const HeterogeneousVolumeAvsmConstants& avsmConstants, bool camera,
                            bool grid) noexcept -> Result<void> {
        const uint64 listElements = 2ull * width * height * faces * sampleCount;
        // list는 typed buffer다(47.5e절 — 장치 상한). 넘으면 이 맵은 그리지 않는다(압축 버퍼가 0
        // 그대로라 그림자 없음 — Warning 한 번, 맵 해상도·표본 수를 낮추면 맞는다).
        const uint64 elementLimit = device.Caps().limits.texelBufferElements;
        if ((avsmMap || grid) && listElements > elementLimit) {
            if (!heterogeneousVolumeAvsmListTooLargeReported_) {
                heterogeneousVolumeAvsmListTooLargeReported_ = true;
                Log::Warning(LogRenderer,
                             "Renderer heterogeneous volume adaptive shadow map of {Width}x"
                             "{Height}x{Faces} with {Samples} samples needs a list of "
                             "{Elements} elements, more than the device typed buffer of "
                             "{Limit}; that map casts no shadows (lower the shadow "
                             "resolution or the sample count)",
                             width, height, faces, sampleCount, listElements, elementLimit);
            }

            return Result<void>::Success();
        }

        GraphBufferView merged;
        if (grid) {
            auto list = AddHeterogeneousVolumeVoxelGridShadowMap(
                graph, cache, view, voxelGrid, lightData, blueNoise.Value(), recordOffset, width,
                height, faces, listElements, traceDistance);
            if (!list) {
                return Result<void>::Failure(list.Error());
            }

            merged = list.Value();
        }

        for (uint32 index = casterOffset; index < casterOffset + casterCount; ++index) {
            auto list = addCaster(shadows.casters[index], avsmMap, recordOffset, traceDistance,
                                  layer, width, height, faces, listElements, camera);
            if (!list) {
                return Result<void>::Failure(list.Error());
            }

            if (!avsmMap || list.Value().IsNull()) {
                continue;
            }

            if (merged.IsNull()) {
                merged = list.Value();
                continue;
            }

            auto combined = CreateHeterogeneousVolumeUintBuffer(
                graph, listElements, "HeterogeneousVolumeAvsmCombinedList");
            if (!combined) {
                return Result<void>::Failure(combined.Error());
            }

            if (auto added = AddHeterogeneousVolumeAvsmDispatch(
                    graph, cache, *shaders_, heterogeneousVolumeAvsm_.combineEntry,
                    *heterogeneousVolumeAvsm_.combineMap, merged, list.Value(), GraphTexture{},
                    combined.Value().write, avsmConstants, HeterogeneousVolumeAvsmCombinePassName);
                !added) {
                return added;
            }

            merged = combined.Value().read;
        }

        if (avsmMap && !merged.IsNull()) {
            if (auto added = AddHeterogeneousVolumeAvsmDispatch(
                    graph, cache, *shaders_, heterogeneousVolumeAvsm_.compressEntry,
                    *heterogeneousVolumeAvsm_.compressMap, merged, GraphBufferView{},
                    GraphTexture{}, avsmWrite, avsmConstants,
                    HeterogeneousVolumeAvsmCompressPassName);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };

    for (const HeterogeneousVolumeShadowMap& map : shadows.maps) {
        if (!lightMaps) {
            break;
        }

        if (!map.recorded) {
            continue;
        }

        // 맵 상수(47.5e절 HV6c1 배치)는 (r, r, n, M)과 (압축, indirection 시작 4·r²·s, 표본 시작
        // 4·r²·Σn + r²·s·S, 0)이다.
        HeterogeneousVolumeAvsmConstants avsmConstants{};
        avsmConstants.avsmMap = {static_cast<uint32>(resolution), static_cast<uint32>(resolution),
                                 map.setup.faceCount, maxSampleCount};
        avsmConstants.avsmControl = {
            compression ? 1u : 0u, static_cast<uint32>(4ull * pixels * map.faceSlot),
            static_cast<uint32>(4ull * pixels * shadows.faceSlotCount +
                                static_cast<uint64>(pixels) * map.faceSlot * stride),
            0u};
        if (auto added = addMap(map.casterOffset, map.casterCount, avsm, map.recordOffset,
                                static_cast<float>(map.setup.maxTraceDistance), map.layer,
                                static_cast<uint32>(resolution), static_cast<uint32>(resolution),
                                map.setup.faceCount, maxSampleCount, avsmConstants, false,
                                shadows.voxelGrid);
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    // AVSM 카메라 맵(47.5e절 HV6c2 — UE RenderAdaptiveVolumetricCameraMapWithLiveShading): 카메라
    // 구역(시작 R = 광원 구역 원소 수)에 (w, h, 1, M_cam)으로 쓴다. 추적 거리는 최대 추적 거리다
    // (그림자 추적 거리가 아니다).
    if (cameraMap) {
        const HeterogeneousVolumeCameraMapSetup& camera = shadows.camera;
        const uint32 width = static_cast<uint32>(camera.width);
        const uint32 height = static_cast<uint32>(camera.height);
        const uint64 region = HeterogeneousVolumeAvsmLightRegionElements(shadows);
        HeterogeneousVolumeAvsmConstants cameraConstants{};
        cameraConstants.avsmMap = {width, height, 1u, camera.maxSampleCount};
        cameraConstants.avsmControl = {compression ? 1u : 0u, static_cast<uint32>(region),
                                       static_cast<uint32>(region + 4ull * width * height), 0u};
        if (auto added = addMap(shadows.cameraCasterOffset, shadows.cameraCasterCount, true,
                                static_cast<uint32>(shadows.cameraRecordOffset),
                                settings.maxTraceDistance, 0u, width, height, 1u,
                                camera.maxSampleCount, cameraConstants, true, shadows.cameraGrid);
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    return ResultType::Success(resources);
}

} // namespace rocks::render
