#include <Renderer/RendererVirtualShadowsGpu.h>

#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/ShadowViewConstants.h>
#include <Renderer/VirtualShadowScreen.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>

#include "RadiaLightingPasses.h"
#include "VirtualShadowMaskLights.h"

namespace rocks::render {

RendererVirtualShadowsGpu::ViewBlocks::ViewBlocks(Allocator& allocator) noexcept
    : view(allocator, shader::ShaderParameterLayoutOf<ViewConstants>(),
           ConstantBlockLifetime::PerFrame),
      shadowDepth(allocator, shader::ShaderParameterLayoutOf<ShadowDepthConstants>(),
                  ConstantBlockLifetime::PerFrame) {
}

RendererVirtualShadowsGpu::RendererVirtualShadowsGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), polyte_(allocator), maskLights_(allocator), scenes_(allocator) {
}

Result<void> RendererVirtualShadowsGpu::Open(ShaderSet& shaders,
                                             const SharedConstantSlotTable& slots) noexcept {
    open_ = false;
    scene_ = nullptr;
    slots_ = &slots;
    request_ = VirtualShadowRequestShaders{};
    mask_ = VirtualShadowMaskShaders{};
    visualize_ = VirtualShadowVisualizeShaders{};
    if (auto opened = polyte_.Open(shaders, slots); !opened) {
        return opened;
    }

    if (auto opened = OpenVirtualShadowRequest(*allocator_, shaders, slots, request_); !opened) {
        return opened;
    }

    if (auto opened = OpenVirtualShadowMask(*allocator_, shaders, slots, mask_); !opened) {
        return opened;
    }

    if (auto opened = OpenVirtualShadowVisualize(*allocator_, shaders, slots, visualize_);
        !opened) {
        return opened;
    }

    for (UniquePtr<SceneEntry>& entry : scenes_) {
        if (auto opened = entry->pages.Open(shaders); !opened) {
            return opened;
        }

        if (auto opened = entry->meshes.Open(shaders); !opened) {
            return opened;
        }
    }

    open_ = true;
    return Result<void>::Success();
}

void RendererVirtualShadowsGpu::ReleaseEntry(graphics::Device& device, SceneEntry& entry,
                                             Array<RenderHandle>& retired) noexcept {
    entry.pages.Release(device, retired);
    entry.meshes.Release(device, retired);
    for (UniquePtr<ViewBlocks>& blocks : entry.blocks) {
        blocks->view.Release(device);
        blocks->shadowDepth.Release(device);
    }
}

Result<RendererVirtualShadowsGpu::SceneEntry*>
RendererVirtualShadowsGpu::EntryFor(ShaderSet& shaders, RenderSceneId scene) noexcept {
    using Out = Result<SceneEntry*>;
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->scene == scene) {
            return Out::Success(entry.Get());
        }
    }

    auto made = UniquePtr<SceneEntry>::TryMake(*allocator_, *allocator_, scene);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto opened = made.Value()->pages.Open(shaders); !opened) {
        return Out::Failure(opened.Error());
    }

    if (auto opened = made.Value()->meshes.Open(shaders); !opened) {
        return Out::Failure(opened.Error());
    }

    if (auto pushed = scenes_.TryPushBack(Move(made.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(scenes_.Last().Get());
}

void RendererVirtualShadowsGpu::ReleaseIdle(const SceneGpuFrame& frame) noexcept {
    for (usize index = scenes_.Size(); index > 0; --index) {
        SceneEntry& entry = *scenes_[index - 1];
        if (frame.number > entry.lastFrame + VirtualShadowIdleFrames) {
            ReleaseEntry(frame.device, entry, frame.retired);
            (void)scenes_.TryRemoveAt(index - 1);
        }
    }
}

Result<void>
RendererVirtualShadowsGpu::BeginFrame(const SceneGpuFrame& frame,
                                      const VirtualShadowFrameInputs& inputs) noexcept {
    scene_ = nullptr;
    nextView_ = 0;
    viewOpen_ = false;
    ReleaseIdle(frame);
    if (inputs.shadows == nullptr || inputs.shadows->Maps() == nullptr) {
        return Result<void>::Success();
    }

    Result<void> opened = OpenFrame(frame, inputs);
    if (!opened) {
        scene_ = nullptr;
    }

    return opened;
}

Result<void> RendererVirtualShadowsGpu::OpenFrame(const SceneGpuFrame& frame,
                                                  const VirtualShadowFrameInputs& inputs) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = EntryFor(frame.shaders, inputs.scene);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    SceneEntry& entry = *found.Value();
    entry.lastFrame = frame.number;
    for (UniquePtr<ViewBlocks>& blocks : entry.blocks) {
        blocks->view.Release(frame.device);
        blocks->shadowDepth.Release(frame.device);
    }

    const uint32 viewCount = static_cast<uint32>(inputs.shadows->ViewCount());
    entry.pages.Collect(frame.device);
    entry.pages.RequestReadback(frame);
    entry.meshes.Collect(frame.device);
    entry.meshes.RequestReadback(frame);
    polyte_.BeginFrame(frame, inputs.polyte);
    VirtualShadowPagesInputs pages;
    pages.maps = inputs.shadows->Maps();
    pages.viewCount = viewCount;
    const VirtualShadowSettings& settings = inputs.shadows->Settings();
    pages.poolPages = settings.maxPages;
    pages.maxPageAge = settings.maxPageAge;
    pages.frame = static_cast<uint32>(frame.number);
    pages.scans = inputs.scans;
    pages.invalidations = inputs.shadows->Invalidations();
    pages.invalidateOnLodDelta = settings.invalidateOnLodDelta;
    pages.polyteRevision = inputs.polyteRevision;
    // 지난 그래프는 이미 실행됐다. 빠진 것이 무엇인지 알 수 없으므로 모두 다시 그린다.
    const bool failed = platform::AtomicExchange(&entry.drawFailures, 0u) != 0;
    const PolyteDrawSettings polyteDraws{
        inputs.polyte.maxPixelsPerEdge, inputs.polyte.minPixelsPerEdgeHardware,
        inputs.polyte.dicingRate,       polyte_.Culling().Dicing().Scale(),
        inputs.polyte.computeRaster,    inputs.polyte.tessellation};
    const bool changed = !(polyteDraws == entry.polyteDraws);
    pages.redrawAll = failed || changed || !settings.cache;
    pages.occlusion = settings.occlusion;
    pages.poolBias = static_cast<float>(inputs.shadows->PoolBias());
    if (auto begun = entry.pages.BeginFrame(frame, pages); !begun) {
        return begun;
    }

    entry.polyteDraws = polyteDraws;

    if (auto begun = entry.meshes.BeginFrame(frame, viewCount); !begun) {
        return begun;
    }

    inputs_ = inputs;
    scene_ = &entry;
    return Result<void>::Success();
}

Result<RendererVirtualShadowsGpu::ViewBlocks*>
RendererVirtualShadowsGpu::CommitBlocks(graphics::Device& device, const RenderViewResult& view,
                                        uint32 number) noexcept {
    using Out = Result<ViewBlocks*>;
    Array<UniquePtr<ViewBlocks>>& blocks = scene_->blocks;
    while (blocks.Size() <= number) {
        auto made = UniquePtr<ViewBlocks>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Out::Failure(made.Error());
        }

        if (!made.Value()->view.Initialize() || !made.Value()->shadowDepth.Initialize() ||
            !blocks.TryPushBack(Move(made.Value()))) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    ViewBlocks& out = *blocks[number];
    ViewConstants constants;
    MakeVirtualShadowViewConstants(view.view, view.constants, constants);
    // 머티리얼 셰이더에 대상이 풀임을 알린다.
    ShadowDepthConstants shadowDepth{};
    shadowDepth.shadowPool = shader::ShaderUint4{1u, 0u, 0u, 0u};
    if (auto set = out.view.SetStruct(constants); !set) {
        return Out::Failure(set.Error());
    }

    if (auto committed = out.view.Commit(device); !committed) {
        return Out::Failure(committed.Error());
    }

    if (auto set = out.shadowDepth.SetStruct(shadowDepth); !set) {
        return Out::Failure(set.Error());
    }

    if (auto committed = out.shadowDepth.Commit(device); !committed) {
        return Out::Failure(committed.Error());
    }

    return Out::Success(&out);
}

Result<VirtualShadowPoolTarget>
RendererVirtualShadowsGpu::BeginView(const SceneGpuFrame& frame,
                                     const VirtualShadowViewInputs& inputs) noexcept {
    using Out = Result<VirtualShadowPoolTarget>;
    if (scene_ == nullptr || viewOpen_ || nextView_ >= inputs_.shadows->ViewCount() ||
        inputs.view == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const RendererVirtualShadows& shadows = *inputs_.shadows;
    auto pages = scene_->pages.BeginView(
        frame, nextView_, VirtualShadowScreenOf(inputs.view->view, shadows.Settings()));
    if (!pages) {
        return Out::Failure(pages.Error());
    }

    if (!inputs.depth.IsNull()) {
        VirtualShadowRequestInputs request;
        request.pages = pages.Value();
        request.bindings = inputs.bindings;
        request.lightData = inputs.lightData;
        request.lightGrid = inputs.lightGrid;
        request.depth = inputs.depth;
        request.gbufferA = inputs.gbufferA;
        request.gbufferB = inputs.gbufferB;
        request.waterDepth = inputs.waterDepth;
        request.renderSize = inputs.view->view.renderSize;
        request.includeCoarseOnly = inputs.includeCoarseOnly;
        if (auto added = AddVirtualShadowRequestPass(frame.graph, frame.cache, frame.shaders,
                                                     request_, request);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    if (auto finished = scene_->pages.FinishView(frame, shadows.View(nextView_).marks.View(),
                                                 shadows.View(nextView_).cells.View());
        !finished) {
        return Out::Failure(finished.Error());
    }

    auto blocks = CommitBlocks(frame.device, *inputs.view, nextView_);
    if (!blocks) {
        return Out::Failure(blocks.Error());
    }

    RenderGraph& graph = frame.graph;
    auto bindings = graph.Arena().TryNew<SharedConstantBindings>(*slots_);
    auto* const pool = graph.AllocateParameters<VirtualShadowDrawParameters>();
    if (!bindings || pool == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    SharedConstantBindings& bound = *bindings.Value();
    if (!bound.Bind("View", &blocks.Value()->view) || !bound.Bind("Scene", inputs.sceneConstants) ||
        !bound.Bind("ShadowDepth", &blocks.Value()->shadowDepth)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureViewDesc depthsDesc;
    depthsDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
    depthsDesc.mipCount = 1;
    depthsDesc.access = graphics::ViewAccess::ReadWrite;
    auto depths = graph.CreateTextureView(pages.Value().depths, depthsDesc);
    if (!depths) {
        return Out::Failure(depths.Error());
    }

    radia_lighting::GraphViews views(graph);
    pool->virtualShadowMaps.view = pages.Value().maps;
    pool->virtualShadowTable.view = views.Read(pages.Value().table);
    pool->virtualShadowDepths.view = depths.Value();
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    target_ = VirtualShadowPoolTarget{pages.Value(), &bound, pool, &scene_->drawFailures};
    viewOpen_ = true;
    return Out::Success(target_);
}

Result<VirtualShadowMeshList> RendererVirtualShadowsGpu::AddMeshes(
    const SceneGpuFrame& frame, Span<const VirtualShadowMeshTemplate> templates,
    GraphBufferView scene, GraphBufferView instanceGroups) noexcept {
    if (scene_ == nullptr || !viewOpen_) {
        return Result<VirtualShadowMeshList>::Failure(ErrorCode::InvalidArgument);
    }

    const VirtualShadowViewFrame& view = inputs_.shadows->View(nextView_);
    VirtualShadowMeshViewInputs meshes;
    meshes.draws = view.draws.View();
    meshes.templates = templates;
    meshes.scene = scene;
    meshes.instanceGroups = instanceGroups;
    meshes.pages = &target_.pages;
    meshes.poolPages = inputs_.shadows->Settings().maxPages;
    meshes.camera = view.draws.Camera();
    meshes.scans = inputs_.scans;
    return scene_->meshes.AddView(frame, meshes);
}

Result<void> RendererVirtualShadowsGpu::AddPolyte(const SceneGpuFrame& frame,
                                                  PolyteVirtualShadowDrawInputs inputs) noexcept {
    if (scene_ == nullptr || !viewOpen_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    inputs.maps = inputs_.shadows->Maps();
    inputs.pages = &target_.pages;
    inputs.pageManager = &scene_->pages;
    inputs.poolPages = inputs_.shadows->Settings().maxPages;
    inputs.notesLodPending = inputs_.shadows->Settings().invalidateOnLodDelta;
    inputs.lights = inputs_.shadows->View(nextView_).polyteLights.View();
    inputs.bindings = target_.bindings;
    inputs.failures = target_.failures;
    return polyte_.AddDraws(frame, inputs_.polyte, inputs);
}

Result<void> RendererVirtualShadowsGpu::EndView(const SceneGpuFrame& frame) noexcept {
    if (scene_ == nullptr || !viewOpen_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    viewOpen_ = false;
    if (auto merged = scene_->pages.MergeView(frame); !merged) {
        return merged;
    }

    if (++nextView_ < inputs_.shadows->ViewCount()) {
        return Result<void>::Success();
    }

    if (auto ended = scene_->pages.EndFrame(frame); !ended) {
        return ended;
    }

    return scene_->meshes.EndFrame(frame);
}

Result<VirtualShadowMaskTargets> RendererVirtualShadowsGpu::AddMasks(
    const SceneGpuFrame& frame, const RenderViewResult& view, const RenderLightTable& lights,
    const VirtualShadowSettings& settings, VirtualShadowMaskInputs inputs) noexcept {
    using Out = Result<VirtualShadowMaskTargets>;
    auto hasLocal = SelectVirtualShadowMaskLights(view.lights, lights, view.lightGrid, maskLights_);
    if (!hasLocal) {
        return Out::Failure(hasLocal.Error());
    }

    if (settings.directionalRays.rays > 0) {
        inputs.directionalLights = maskLights_.View();
        inputs.directional = settings.directionalRays;
    }

    if (settings.localRays.rays > 0 && hasLocal.Value()) {
        inputs.local = settings.localRays;
    } else {
        inputs.lightGrid = GraphBufferView{};
    }

    if (inputs.directionalLights.IsEmpty() && inputs.lightGrid.IsNull()) {
        return Out::Success(VirtualShadowMaskTargets{});
    }

    inputs.renderSize = view.view.renderSize;
    inputs.screenRayLength = settings.screenRayLength;
    // 시간 누적이 있는 화면만 잡음을 옮긴다(10.3절).
    inputs.noiseFrame =
        view.constants.temporalAaParams.y > 1.0f ? view.constants.stateFrameIndex : 0u;
    return AddVirtualShadowMaskPasses(frame.graph, frame.cache, frame.shaders, mask_, inputs);
}

const RendererVirtualShadowsGpu::SceneEntry*
RendererVirtualShadowsGpu::Find(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->scene == scene) {
            return entry.Get();
        }
    }

    return nullptr;
}

VirtualShadowPageStats RendererVirtualShadowsGpu::StatsOf(RenderSceneId scene) const noexcept {
    const SceneEntry* const entry = Find(scene);
    return entry != nullptr ? entry->pages.Stats() : VirtualShadowPageStats{};
}

VirtualShadowHiddenStats RendererVirtualShadowsGpu::HiddenOf(RenderSceneId scene) const noexcept {
    const SceneEntry* const entry = Find(scene);
    if (entry == nullptr) {
        return {};
    }

    const PolyteCullCounters& polyte = polyte_.Culling().Counters();
    return VirtualShadowHiddenStats{polyte.hiddenInstances, polyte.hiddenNodes,
                                    polyte.hiddenClusters, entry->meshes.HiddenItems()};
}

void RendererVirtualShadowsGpu::RemoveScene(graphics::Device& device, RenderSceneId scene,
                                            Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->scene == scene) {
            scene_ = nullptr;
            ReleaseEntry(device, *scenes_[index], retired);
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

void RendererVirtualShadowsGpu::Release(graphics::Device& device,
                                        Array<RenderHandle>& retired) noexcept {
    scene_ = nullptr;
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        ReleaseEntry(device, *entry, retired);
    }

    scenes_.Clear();
    polyte_.Release(device, retired);
}

} // namespace rocks::render
