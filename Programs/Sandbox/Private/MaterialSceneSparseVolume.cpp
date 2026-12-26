#include "MaterialSceneSparseVolume.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Error.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/MaterialReferenceTables.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/RenderSparseVolumeTextureStream.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Task/WorkerScheduler.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>
#include <stdio.h>

namespace sandbox {

namespace {

constexpr rocks::render::RenderSceneId SceneSvId{80, 1, 0};
constexpr rocks::render::RenderSparseVolumeTextureId SceneSvTextureId{rocks::SlotHandle{0, 1}};
constexpr rocks::render::RenderMaterialId SceneSvMaterialId{rocks::SlotHandle{0, 1}};
constexpr rocks::render::RenderMaterialId SceneSvDefaultMaterialId{rocks::SlotHandle{1, 1}};
constexpr rocks::uint64 SceneSvFirstFrame = 1;
// 요청한 tile이 모두 상주할 때까지 그리는 프레임 수 상한이다. 요청이 blocking이라 SVT가 활성이 된
// 다음 갱신에서 읽기가 끝난다. 이 수를 넘으면 스트리밍이 멈춘 것이다.
constexpr rocks::uint32 SceneSvMaximumFrames = 8;
// 이미 상주한 에셋의 준비 callback을 받을 때까지의 Pump 수 상한이다.
constexpr rocks::uint32 SceneSvMaximumPumps = 8;
constexpr rocks::usize SceneSvColorBytes = 8;
constexpr char SceneSvLoadSite[] = "MaterialSceneSparseVolume";

// 장면의 에셋이다(TestContent — 고정 id).
enum class SceneSvMaterial : rocks::uint8 {
    Sequence,
    HalfMip,
    Parameter,
    Count
};

enum class SceneSvTexture : rocks::uint8 {
    Sequence,
    Static,
    Count
};

constexpr rocks::usize SceneSvMaterialCount = static_cast<rocks::usize>(SceneSvMaterial::Count);
constexpr rocks::usize SceneSvTextureCount = static_cast<rocks::usize>(SceneSvTexture::Count);
constexpr const char* SceneSvMaterialAssets[SceneSvMaterialCount] = {
    // /Game/Materials/M_SparseVolume, M_SparseVolumeMip, M_SparseVolumeParameter
    "a0985337-7169-4d26-9640-33ced15361f6", "351105d5-4579-407e-921a-6adad025b4ac",
    "d488ddea-6db5-4f9f-b80d-a56f26fd3770"};
constexpr const char* SceneSvTextureAssets[SceneSvTextureCount] = {
    // /Game/Volumes/SVT_SceneBlocks, SVT_SceneBlocksStatic
    "8ae2eb32-71bd-4b60-bb8f-92b9b0bac901", "ccba4997-805e-4190-bde0-9b5302415fb3"};

SceneSvMaterial SceneSvMaterialOf(SparseVolumeSceneMode mode) noexcept {
    switch (mode) {
    case SparseVolumeSceneMode::HalfMip:
        return SceneSvMaterial::HalfMip;
    case SparseVolumeSceneMode::Parameter:
        return SceneSvMaterial::Parameter;
    default:
        return SceneSvMaterial::Sequence;
    }
}

SceneSvTexture SceneSvTextureOf(SceneSvMaterial material) noexcept {
    return material == SceneSvMaterial::Parameter ? SceneSvTexture::Static
                                                  : SceneSvTexture::Sequence;
}

// run이 스트리밍 요청을 싣는가다.
bool SceneSvStreams(SparseVolumeSceneMode mode) noexcept {
    return mode != SparseVolumeSceneMode::NoVolume && mode != SparseVolumeSceneMode::RootOnly;
}

struct SceneSvContent {
    explicit SceneSvContent(rocks::Allocator& allocator) noexcept : leases(allocator) {
    }

    rocks::Array<rocks::AssetLease> leases;
    const rocks::Material* materials[SceneSvMaterialCount] = {};
    rocks::render::RenderSparseVolumeTextureDesc textures[SceneSvTextureCount];
    rocks::AssetId textureAssets[SceneSvTextureCount];
};

void SceneSvRetire(const SparseVolumeSceneContext& context,
                   rocks::render::RenderHandle handle) noexcept {
    if (handle.IsNull()) {
        return;
    }

    auto retired = context.handles.BeginRetire(handle);
    context.check(retired.IsOk() && !retired.Value().deferred,
                  "scene SVT handles retire without leases");
    if (retired) {
        rocks::render::ReleaseRetiredResource(context.device, handle, retired.Value());
        context.check(context.removals.TryPushBack(handle).IsOk(),
                      "scene SVT records a retired handle");
    }
}

// 에셋 하나를 끝까지 읽고 그 객체를 준다. 실패는 원인을 찍고 거짓이다.
bool SceneSvLoad(const SparseVolumeSceneContext& context, rocks::AssetId id, rocks::TypeId type,
                 SceneSvContent& content, rocks::ObjectHandle& object) noexcept {
    rocks::AssetRequest request;
    request.id = id;
    request.expectedType = type;
    auto lease = context.assets.LoadBlocking(request, SceneSvLoadSite);
    if (!lease || !content.leases.TryPushBack(rocks::Move(lease.Value()))) {
        printf("    scene SVT asset was not loaded from the cook (%s)\n",
               lease ? "out of memory" : rocks::ErrorCodeName(lease.Error()));
        return false;
    }

    return context.assets
        .With(content.leases[content.leases.Size() - 1],
              [&object](rocks::ObjectHandle loaded) noexcept { object = loaded; })
        .IsOk();
}

// SVT 둘과 머티리얼 셋을 읽고, 머티리얼마다 참조가 그 SVT 하나인지 본다.
bool SceneSvLoadContent(const SparseVolumeSceneContext& context, SceneSvContent& content) noexcept {
    if (!content.leases.TryReserve(SceneSvMaterialCount + SceneSvTextureCount)) {
        return false;
    }

    rocks::ObjectHandle textures[SceneSvTextureCount];
    for (rocks::usize index = 0; index < SceneSvTextureCount; ++index) {
        content.textureAssets[index] =
            rocks::AssetId::TryParse(SceneSvTextureAssets[index]).Value();
        if (!SceneSvLoad(context, content.textureAssets[index],
                         rocks::GeneratedType<rocks::SparseVolumeTexture>::Id(), content,
                         textures[index])) {
            return false;
        }
    }

    for (rocks::usize index = 0; index < SceneSvMaterialCount; ++index) {
        rocks::ObjectHandle object;
        if (!SceneSvLoad(context, rocks::AssetId::TryParse(SceneSvMaterialAssets[index]).Value(),
                         rocks::GeneratedType<rocks::Material>::Id(), content, object)) {
            return false;
        }

        const rocks::ObjectHandle expected = textures[static_cast<rocks::usize>(
            SceneSvTextureOf(static_cast<SceneSvMaterial>(index)))];
        bool resolved = false;
        const bool opened =
            context.assets
                .With(content.leases[content.leases.Size() - 1],
                      [&](rocks::ObjectHandle) noexcept {
                          rocks::ObjectRegistry& registry = context.assets.Registry();
                          const rocks::ObjectAccessContext access = registry.OwnerAccess();
                          auto material = registry.Resolve<rocks::Material>(access, object);
                          auto value =
                              material ? material.Value().Get()
                                       : rocks::Result<rocks::Material*>::Failure(material.Error());
                          rocks::MaterialReferenceTables tables(context.allocator);
                          resolved = value.IsOk() &&
                                     rocks::ResolveMaterialReferenceTables(registry, access, object,
                                                                           tables)
                                         .IsOk() &&
                                     tables.sparseVolumeTextures.Size() == 1 &&
                                     tables.sparseVolumeTextures[0] == expected;
                          content.materials[index] = value ? value.Value() : nullptr;
                      })
                .IsOk();
        if (!opened || !resolved) {
            printf("    scene SVT material %zu does not reference its volume\n", index);
            return false;
        }
    }

    return true;
}

// 게임과 같은 desc(root만 상주, 나머지는 sidecar 스트리밍)를 캐시로 만든다.
bool SceneSvBuildTextures(const SparseVolumeSceneContext& context,
                          rocks::SparseVolumeTextureRenderCache& cache,
                          SceneSvContent& content) noexcept {
    for (const rocks::AssetId asset : content.textureAssets) {
        if (!cache.Acquire(asset)) {
            return false;
        }
    }

    for (rocks::usize index = 0; index < SceneSvTextureCount; ++index) {
        rocks::SparseVolumeTextureRenderInfo info;
        for (rocks::uint32 pump = 0; pump < SceneSvMaximumPumps; ++pump) {
            if (!cache.Find(content.textureAssets[index], info) ||
                info.state != rocks::SparseVolumeTextureRenderState::Loading) {
                break;
            }

            if (!context.assets.Pump()) {
                return false;
            }

            (void)cache.Update();
            (void)cache.Find(content.textureAssets[index], info);
        }

        if (info.state != rocks::SparseVolumeTextureRenderState::Ready || info.desc == nullptr) {
            printf("    scene SVT volume %zu is %s (%s)\n", index,
                   rocks::SparseVolumeTextureRenderStateName(info.state),
                   rocks::ErrorCodeName(info.error));
            return false;
        }

        // CPU 참조가 전제하는 모양이다(프레임 0의 mip 수, 시퀀스와 정적 에셋의 프레임 수).
        const rocks::usize frames = index == static_cast<rocks::usize>(SceneSvTexture::Sequence)
                                        ? SparseVolumeSceneSequenceFrames
                                        : 1;
        if (info.desc->frames.Size() != frames ||
            info.desc->frames[0].mips.Size() != SparseVolumeSceneMipCount) {
            printf(
                "    scene SVT volume %zu has %zu frames, not the %zu frames with %d mips of its "
                "source\n",
                index, info.desc->frames.Size(), frames, SparseVolumeSceneMipCount);
            return false;
        }

        content.textures[index] = *info.desc;
    }

    return true;
}

rocks::render::RenderMaterialDesc SceneSvMaterialDesc(const rocks::Material& material) noexcept {
    rocks::render::RenderMaterialDesc desc;
    desc.parameters = material.parameters.View();
    desc.artifacts = material.artifacts.View();
    desc.formatArtifacts = material.formatArtifacts.View();
    desc.referencedTextureCount = static_cast<rocks::uint32>(material.referencedTextures.Size());
    desc.parameterCollectionCount =
        static_cast<rocks::uint32>(material.parameterCollections.Size());
    return desc;
}

// run이 읽는 tile의 상주 상태다. 요청을 싣는 run은 그 프레임의 모든 mip을 본다: page table은 조상
// page까지 상주해야 그 page를 가리킨다. 요청이 없는 run은 root mip만 본다.
enum class SceneSvResidency : rocks::uint8 {
    Waiting,
    Ready,
    Failed
};

SceneSvResidency SceneSvResidencyOf(const rocks::render::SparseVolumeTextureStreaming& streaming,
                                    const rocks::render::RenderSparseVolumeTextureDesc& desc,
                                    SparseVolumeSceneMode mode) noexcept {
    const rocks::usize frame = static_cast<rocks::usize>(SparseVolumeSceneFrame(mode));
    if (!streaming.IsActive(SceneSvTextureId.slot.index)) {
        return SceneSvResidency::Waiting;
    }

    // 시퀀스 끝을 넘은 프레임은 읽을 tile이 없다.
    if (frame >= desc.frames.Size()) {
        return SceneSvResidency::Ready;
    }

    const rocks::render::RenderSparseVolumeTextureFrameDesc& data = desc.frames[frame];
    const rocks::usize firstMip = SceneSvStreams(mode) ? 0 : data.mips.Size() - 1;
    for (rocks::usize mip = firstMip; mip < data.mips.Size(); ++mip) {
        const rocks::render::RenderSparseVolumeMipPages& pages = data.mips[mip];
        for (rocks::uint32 page = 0; page < pages.pageCount; ++page) {
            const rocks::uint32 tile = data.tileIndices[pages.pageOffset + page];
            const rocks::uint32 frameIndex = static_cast<rocks::uint32>(frame);
            if (streaming.IsTileFailed(SceneSvTextureId.slot.index, frameIndex, tile)) {
                return SceneSvResidency::Failed;
            }

            if (!streaming.IsTileResident(SceneSvTextureId.slot.index, frameIndex, tile)) {
                return SceneSvResidency::Waiting;
            }
        }
    }

    return SceneSvResidency::Ready;
}

// RootOnly run에서 root 밖 tile이 하나도 올라오지 않았는가다.
bool SceneSvOnlyRootResident(const rocks::render::SparseVolumeTextureStreaming& streaming,
                             const rocks::render::RenderSparseVolumeTextureDesc& desc) noexcept {
    const rocks::render::RenderSparseVolumeTextureFrameDesc& data = desc.frames[0];
    const rocks::uint32 tiles = static_cast<rocks::uint32>(data.voxelCountsA.Size());
    for (rocks::uint32 tile = data.firstStreamingTile; tile < tiles; ++tile) {
        if (streaming.IsTileResident(SceneSvTextureId.slot.index, 0, tile)) {
            return false;
        }
    }

    return data.firstStreamingTile > 0 && data.firstStreamingTile < tiles;
}

// 한 run을 그린다. 요청한 tile이 모두 상주한 프레임의 장면 색을 읽는다.
void SceneSvRun(const SparseVolumeSceneContext& context, const SceneSvContent& content,
                rocks::SparseVolumeTextureRenderCache& textureCache, SparseVolumeSceneMode mode,
                SparseVolumeSceneReadback& out) noexcept {
    namespace render = rocks::render;
    rocks::Allocator& allocator = context.allocator;
    out.mode = mode;
    out.size = rocks::IntVec2(SparseVolumeSceneSize, SparseVolumeSceneSize);
    render::GraphResourcePool pool(allocator, context.device);
    rocks::FrameArena arena(allocator);
    render::PipelineCache pipelines(allocator, context.device);
    rocks::WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 16;
    desc.maxLightGridEntries = context.device.Caps().limits.texelBufferElements;
    // CPU 참조와 같은 step이다.
    desc.heterogeneousVolume.jitter = false;
    desc.heterogeneousVolume.continuousLod = false;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.screenSpaceReflectionQuality = 0;
    gpuDesc.builtinResources = context.builtins;
    gpuDesc.depthPrepass = true;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened =
        gpu.Open(context.engineShaders, &context.projectShaders, context.sharedConstantSlots)
            .IsOk() &&
        gpu.InstallMaterialContext(context.handles).IsOk();
    context.check(opened, "the scene SVT renderer opens with its material context");

    const SceneSvMaterial material = SceneSvMaterialOf(mode);
    const rocks::usize texture = static_cast<rocks::usize>(SceneSvTextureOf(material));
    const render::RenderSparseVolumeTextureAdd textureAdd{SceneSvTextureId,
                                                          content.textures[texture]};
    render::RenderMaterialAdd materialAdds[2];
    materialAdds[0].id = SceneSvMaterialId;
    materialAdds[0].desc =
        SceneSvMaterialDesc(*content.materials[static_cast<rocks::usize>(material)]);
    materialAdds[0].desc.sparseVolumeTextures =
        rocks::Span<const render::RenderSparseVolumeTextureId>(&SceneSvTextureId, 1);
    materialAdds[0].desc.referencedSparseVolumeTextureCount = 1;
    materialAdds[1].id = SceneSvDefaultMaterialId;
    materialAdds[1].desc = SceneSvMaterialDesc(context.engineDefaultMaterial);
    const render::RenderHeterogeneousVolumeAdd volume{
        render::RenderHeterogeneousVolumeId{rocks::SlotHandle{0, 1}},
        SparseVolumeSceneVolume(SceneSvMaterialId, mode)};
    render::RenderSparseVolumeTextureRequest request;
    request.id = SceneSvTextureId;
    request.frame = static_cast<float>(SparseVolumeSceneFrame(mode));
    // HalfMip도 mip 0을 요청한다. 소수 mip 요청은 mip 0 page의 일부만 읽는다(48.9절 2).
    request.mip = 0.0f;
    request.flags = render::RenderSparseVolumeTextureRequestBlocking;

    render::ViewDesc view;
    view.id = render::ViewId{rocks::SlotHandle{0, 1}};
    view.cameraLocation = rocks::Vec3d(SparseVolumeSceneCameraX, 0.0, 0.0);
    view.renderSize = out.size;
    view.bufferSize = out.size;
    view.renderPath = render::RenderPath::Deferred;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;

    bool running = opened;
    bool drawn = false;
    for (rocks::uint32 index = 0; running && !drawn && index < SceneSvMaximumFrames; ++index) {
        const rocks::uint64 frame = SceneSvFirstFrame + index;
        render::RendererFramePacket packet;
        packet.scene = SceneSvId;
        packet.views = rocks::Span<const render::ViewDesc>(&view, 1);
        if (index == 0) {
            packet.changes.sparseVolumeTextureAdds =
                rocks::Span<const render::RenderSparseVolumeTextureAdd>(&textureAdd, 1);
            packet.changes.materialAdds =
                rocks::Span<const render::RenderMaterialAdd>(materialAdds, 2);
            packet.changes.engineDefaultMaterial = SceneSvDefaultMaterialId;
            if (mode != SparseVolumeSceneMode::NoVolume) {
                packet.changes.heterogeneousVolumeAdds =
                    rocks::Span<const render::RenderHeterogeneousVolumeAdd>(&volume, 1);
            }

            // 렌더러는 추가를 거부해도 소스를 놓으므로 참조는 부르기 전에 한 번만 더한다.
            textureCache.NoteAddSent(content.textureAssets[texture]);
        }

        if (SceneSvStreams(mode)) {
            packet.changes.sparseVolumeTextureRequests =
                rocks::Span<const render::RenderSparseVolumeTextureRequest>(&request, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &context.device;
        graphDesc.handles = &context.handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        rocks::Array<rocks::render::RenderHandle> frameRetired(allocator);
        rocks::render::RenderHandle exported;
        {
            render::RenderGraph graph(graphDesc);
            rocks::Array<render::RendererSceneOutput> outputs(allocator);
            running = renderer.ApplyFrame(packet, frame).IsOk() &&
                      gpu.UploadScene(context.device, context.handles, SceneSvId).IsOk() &&
                      gpu.AddScenePasses(context.device, context.handles, graph, pipelines,
                                         SceneSvId, outputs, frameRetired)
                          .IsOk() &&
                      outputs.Size() == 1 && !outputs[0].sceneColor.IsNull();
            context.check(running, "scene SVT applies, uploads and adds the scene passes");
            // 이 그래프가 기록한 올리기는 볼륨 pass 앞이므로, 지금 상주면 이 프레임이 읽는다.
            const SceneSvResidency residency =
                running ? SceneSvResidencyOf(renderer.SparseVolumeTextureStreamingManager(),
                                             textureAdd.desc, mode)
                        : SceneSvResidency::Failed;
            if (running && residency == SceneSvResidency::Failed) {
                context.check(false, "scene SVT tiles stream without a read failure");
                running = false;
            }

            if (running && residency == SceneSvResidency::Ready) {
                context.check(
                    mode != SparseVolumeSceneMode::RootOnly ||
                        SceneSvOnlyRootResident(renderer.SparseVolumeTextureStreamingManager(),
                                                textureAdd.desc),
                    "scene SVT keeps only the root tile without a streaming request");
                out.view = renderer.Views()[0].view;
                auto handle = graph.ExportTexture(outputs[0].sceneColor);
                running = handle.IsOk();
                exported = handle ? handle.Value() : rocks::render::RenderHandle{};
                context.check(running, "scene SVT output exports");
                drawn = running;
            }

            if (running) {
                auto executed = graph.Execute();
                running = executed.IsOk();
                context.check(running, "the scene SVT graph executes");
                if (!executed) {
                    printf("    graph error: %.*s\n",
                           static_cast<int>(graph.LastError().ByteCount()),
                           graph.LastError().Data());
                }
            }
        }

        context.check(context.device.WaitIdle().IsOk(), "the device finishes the scene SVT frame");
        if (running && drawn) {
            const rocks::usize bytes =
                static_cast<rocks::usize>(out.size.x) * out.size.y * SceneSvColorBytes;
            auto color = context.handles.Texture(exported);
            out.present = color && out.color.TryResize(bytes) &&
                          context.device.ReadTexture(color.Value(), 0, 0, out.color.View()).IsOk();
            context.check(out.present, "scene SVT output reads back");
        }

        SceneSvRetire(context, exported);
        for (const rocks::render::RenderHandle handle : frameRetired) {
            SceneSvRetire(context, handle);
        }
    }

    if (running && !drawn) {
        char what[160];
        snprintf(what, sizeof(what), "scene SVT %s tiles are resident within %u frames",
                 SparseVolumeSceneModeName(mode), SceneSvMaximumFrames);
        context.check(false, what);
    }

    rocks::Array<rocks::render::RenderHandle> closed(allocator);
    gpu.Close(context.device, closed);
    for (const rocks::render::RenderHandle handle : closed) {
        SceneSvRetire(context, handle);
    }
}

} // namespace

void RunSparseVolumeScene(const SparseVolumeSceneContext& context) noexcept {
    SceneSvContent content(context.allocator);
    const bool loaded = SceneSvLoadContent(context, content);
    context.check(loaded, "scene SVT materials and volumes load from the cook");
    if (!loaded) {
        return;
    }

    rocks::SparseVolumeTextureRenderCache cache(context.allocator, context.assets);
    const bool built = SceneSvBuildTextures(context, cache, content);
    context.check(built, "scene SVT volumes decode into render descriptions");
    if (built) {
        rocks::Array<SparseVolumeSceneReadback> runs(context.allocator);
        bool allocated = runs.TryReserve(SparseVolumeSceneRunCount).IsOk();
        for (rocks::uint32 index = 0; allocated && index < SparseVolumeSceneRunCount; ++index) {
            allocated = runs.TryEmplaceBack(context.allocator).IsOk();
            if (allocated) {
                SceneSvRun(context, content, cache, static_cast<SparseVolumeSceneMode>(index),
                           runs[index]);
            }
        }

        context.check(allocated, "scene SVT readbacks fit in memory");
        CheckSparseVolumeScene(runs, context.check);
    }

    cache.Shutdown();
    // 캐시는 이 함수에서 사라지므로 캐시를 가리키는 준비 callback을 그 전에 모두 돌려받는다.
    // Shutdown이 티켓을 놓았으니 아직 끝나지 않은 요청도 이 Pump 하나가 취소로 끝내고 부른다.
    context.check(context.assets.Pump().IsOk(), "scene SVT returns its asset callbacks");
}

} // namespace sandbox
