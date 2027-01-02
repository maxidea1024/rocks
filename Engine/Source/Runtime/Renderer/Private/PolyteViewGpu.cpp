#include <Renderer/PolyteViewGpu.h>

#include <Base/InitializerList.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SceneTableBuffer.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <TraceCapture/TraceCounter.h>

namespace rocks::render {

namespace polyte_view {

// 나눈 작은 삼각형 가운데 보이지 않는 몫이다(Docs/Design/Polyte 9.4.3절).
TraceCounter DicedCounter{"polyte.dicing.triangles", TraceCounterKind::Integer};
TraceCounter HiddenCounter{"polyte.dicing.hidden_triangles", TraceCounterKind::Integer};
TraceCounter HiddenPatchCounter{"polyte.dicing.hidden_patches", TraceCounterKind::Integer};
TraceCounter EmptyCounter{"polyte.dicing.empty_triangles", TraceCounterKind::Integer};
TraceCounter PatchCounter{"polyte.dicing.patches", TraceCounterKind::Integer};
TraceCounter FlatCounter{"polyte.dicing.flat_triangles", TraceCounterKind::Integer};
TraceCounter ScaleCounter{"polyte.dicing.scale", TraceCounterKind::Float};
TraceCounter SizeCounters[] = {
    TraceCounter{"polyte.dicing.patches_1", TraceCounterKind::Integer},
    TraceCounter{"polyte.dicing.patches_2", TraceCounterKind::Integer},
    TraceCounter{"polyte.dicing.patches_4", TraceCounterKind::Integer},
    TraceCounter{"polyte.dicing.patches_8", TraceCounterKind::Integer},
};

void ReportDicing(const PolyteCullCounters& counters, float scale) noexcept {
    DicedCounter.Set(int64{counters.dicedTriangles});
    HiddenCounter.Set(int64{counters.hiddenMicroTriangles});
    HiddenPatchCounter.Set(int64{counters.hiddenPatches});
    EmptyCounter.Set(int64{counters.emptyMicroTriangles});
    PatchCounter.Set(int64{counters.patches});
    FlatCounter.Set(int64{counters.flatMicroTriangles});
    ScaleCounter.SetFloat(double{scale});
    static_assert(sizeof(SizeCounters) / sizeof(SizeCounters[0]) ==
                  sizeof(counters.patchSizes) / sizeof(uint32));
    for (usize size = 0; size < sizeof(counters.patchSizes) / sizeof(uint32); ++size) {
        SizeCounters[size].Set(int64{counters.patchSizes[size]});
    }
}

PolyteCullView CullViewOf(const PolyteViewInputs& inputs) noexcept {
    const IntVec2 hzbSize = HzbSizeFor(inputs.renderSize);
    PolyteCullView view = MakePolyteCullView(*inputs.view, inputs.forward, inputs.renderSize);
    for (PolyteCullCamera* const camera : {&view.current, &view.previous}) {
        camera->hzbSize = hzbSize;
        camera->hzbMips = HzbMipCountFor(hzbSize);
    }

    view.occlusion = !inputs.previousHzb.IsNull();
    view.primary = true;
    return view;
}

} // namespace polyte_view

Result<GraphBufferView> UploadPolyteSections(const SceneGpuFrame& frame, Allocator& allocator,
                                             SceneTableBuffer& buffer,
                                             PolyteSectionTable& table) noexcept {
    const Span<const uint32> states = table.States();
    if (states.IsEmpty()) {
        return Result<GraphBufferView>::Success(GraphBufferView{});
    }

    SceneTableContents contents;
    contents.bytes = AsBytes(states);
    contents.dirty = table.DirtyRanges();
    contents.strideBytes = sizeof(uint32);
    contents.format = graphics::PixelFormat::R32Uint;
    contents.name = PolyteSectionsLabel;
    if (auto updated = buffer.Update(frame, allocator, contents); !updated) {
        return Result<GraphBufferView>::Failure(updated.Error());
    }

    table.MarkUploaded();
    return buffer.Import(frame, contents);
}

PolyteViewGpu::PolyteViewGpu(Allocator& allocator) noexcept
    : culling_(allocator), raster_(allocator), materialClusters_(allocator),
      tessellation_(allocator), patchSplitter_(allocator), exporter_(allocator),
      shading_(allocator), visualizer_(allocator) {
}

Result<void> PolyteViewGpu::Open(ShaderSet& shaders) noexcept {
    open_ = false;
    if (auto opened = culling_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = raster_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = materialClusters_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = tessellation_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = patchSplitter_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = exporter_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = shading_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = visualizer_.Open(shaders); !opened) {
        return opened;
    }

    open_ = true;
    opened_ = true;
    return Result<void>::Success();
}

void PolyteViewGpu::BeginFrame(const SceneGpuFrame& frame,
                               const PolyteSettings& settings) noexcept {
    if (frame_ == frame.number) {
        return;
    }

    frame_ = frame.number;
    countedView_ = views_ > 0 ? (countedView_ + 1) % views_ : 0;
    views_ = 0;
    culling_.Collect(frame.device, tessellation_.FittingSettings(settings));
    if (settings.dicingStatistics) {
        polyte_view::ReportDicing(culling_.Counters(), culling_.Dicing().Scale());
    }

    culling_.Request(frame.device, frame.handles, frame.retired);
}

Result<PolyteViewOutput> PolyteViewGpu::AddMain(const SceneGpuFrame& frame,
                                                const PolyteSettings& settings,
                                                const PolyteViewInputs& inputs) noexcept {
    using Out = Result<PolyteViewOutput>;
    if (!open_ || inputs.meshes == nullptr || inputs.view == nullptr || inputs.sections.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const PolyteCullView view = polyte_view::CullViewOf(inputs);
    PolyteCullInputs cull;
    cull.scene = inputs.scene;
    cull.skin = inputs.skin;
    cull.instanceGroups = inputs.instanceGroups;
    cull.instanceCustomData = inputs.instanceCustomData;
    cull.meshes = inputs.meshes;
    cull.candidates = inputs.candidates;
    cull.views = Span<const PolyteCullView>(&view, 1);
    cull.previousHzb = inputs.previousHzb;
    // 머티리얼이 래스터하는 섹션이 없으면 고를 것도 없다.
    if (inputs.materialRaster.add != nullptr) {
        cull.sections = inputs.sections;
    }

    auto culled = culling_.AddMain(frame, settings, cull);
    if (!culled) {
        return Out::Failure(culled.Error());
    }

    auto target = raster_.CreateTarget(frame, inputs.renderSize);
    if (!target) {
        return Out::Failure(target.Error());
    }

    PolyteViewOutput drawn;
    drawn.culled = culled.Value();
    drawn.visibility = target.Value();
    RasterPhase phase;
    phase.hzb = drawn.culled.needsPost ? inputs.previousHzb : GraphTextureView();
    if (auto added = AddRaster(frame, settings, inputs, drawn, phase); !added) {
        return Out::Failure(added.Error());
    }

    drawn.displaced = phase.pieces;
    drawn.occludedPatches = phase.occluded;
    if (!drawn.culled.needsPost) {
        if (auto added = AddCounters(frame); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(drawn);
}

Result<void> PolyteViewGpu::AddPost(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                    const PolyteViewInputs& inputs, const PolyteViewOutput& drawn,
                                    GraphTextureView currentHzb) noexcept {
    if (!drawn.culled.needsPost) {
        return Result<void>::Success();
    }

    if (auto added = culling_.AddPost(frame, currentHzb); !added) {
        return added;
    }

    RasterPhase phase;
    phase.hzb = currentHzb;
    phase.isPost = true;
    if (auto added = AddRaster(frame, settings, inputs, drawn, phase); !added) {
        return added;
    }

    if (auto added = tessellation_.AddStatistics(frame, drawn.displaced, currentHzb); !added) {
        return added;
    }

    return AddCounters(frame);
}

Result<void> PolyteViewGpu::AddVelocity(const SceneGpuFrame& frame, const PolyteViewInputs& inputs,
                                        const PolyteViewOutput& drawn, GraphTexture velocity,
                                        graphics::PixelFormat format) noexcept {
    PolyteVelocityInputs exported;
    exported.culled = &drawn.culled;
    exported.meshes = inputs.meshes;
    exported.sections = inputs.sections;
    exported.view = inputs.view;
    exported.depth = inputs.depth;
    exported.velocity = velocity;
    exported.velocityFormat = format;
    return exporter_.AddVelocity(frame, drawn.visibility, exported);
}

Result<PolyteShadingOutput> PolyteViewGpu::AddShadingTiles(const SceneGpuFrame& frame,
                                                           const PolyteViewInputs& inputs,
                                                           const PolyteViewOutput& drawn,
                                                           Span<const PolyteShadingBin> bins,
                                                           IntVec2 bufferSize) const noexcept {
    PolyteShadingInputs shaded;
    shaded.drawn = &drawn;
    shaded.meshes = inputs.meshes;
    shaded.sections = inputs.sections;
    shaded.depth = &inputs.depth;
    shaded.bufferSize = bufferSize;
    shaded.bins = bins;
    return shading_.AddTiles(frame, shaded);
}

void PolyteViewGpu::Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    culling_.Release(device, retired);
    frame_ = NumericLimits<uint64>::Max();
    views_ = 0;
    open_ = false;
}

Result<void> PolyteViewGpu::AddRaster(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                      const PolyteViewInputs& inputs, const PolyteViewOutput& drawn,
                                      RasterPhase& phase) noexcept {
    PolyteRasterInputs raster;
    raster.culled = &drawn.culled;
    raster.meshes = inputs.meshes;
    raster.sections = inputs.sections;
    raster.depth = inputs.depth.texture;
    raster.depthOrigin = inputs.depth.origin;
    raster.depthFormat = inputs.depth.format;
    raster.clearDepth = !phase.isPost;
    const auto arguments = raster_.AddRaster(frame, raster, drawn.visibility);
    if (!arguments) {
        return Result<void>::Failure(arguments.Error());
    }

    if (inputs.materialRaster.add != nullptr) {
        if (auto added =
                AddMaterialRaster(frame, settings, inputs, drawn, arguments.Value(), phase);
            !added) {
            return added;
        }
    }

    return exporter_.AddDepth(frame, drawn.visibility, inputs.depth);
}

Result<void>
PolyteViewGpu::AddMaterialRaster(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                 const PolyteViewInputs& inputs, const PolyteViewOutput& drawn,
                                 GraphBuffer rasterArguments, RasterPhase& phase) noexcept {
    PolyteMaterialClusterInputs material;
    material.culled = &drawn.culled;
    material.meshes = inputs.meshes;
    material.sections = inputs.sections;
    material.rasterArguments = rasterArguments;
    material.binLimit = inputs.binLimit;
    const bool hasDisplaced = !inputs.displaced.IsEmpty();
    // 변위는 compute로 그린다(13.1절). 장치가 못 하거나 끈 설정이면 나눠서 하드웨어로 그린다.
    material.computeDisplaced = hasDisplaced && settings.computeRaster && patchSplitter_.IsOpen();
    const auto clusters = materialClusters_.AddClusters(frame, material);
    if (!clusters) {
        return Result<void>::Failure(clusters.Error());
    }

    PolyteMaterialClusterOutput lists = clusters.Value();
    if (lists.IsEmpty()) {
        return Result<void>::Success();
    }

    const PolyteCullView view = polyte_view::CullViewOf(inputs);
    PolyteTessellateInputs displaced{material, Span<const PolyteCullView>(&view, 1),
                                     inputs.displaced, false, 1.0f};
    if (material.computeDisplaced) {
        if (phase.isPost) {
            // Main의 Begin이 비었으면 Post에도 그릴 것이 없다.
            lists.patches = drawn.occludedPatches;
        } else {
            const auto patches = patchSplitter_.Begin(frame, settings, displaced);
            if (!patches) {
                return Result<void>::Failure(patches.Error());
            }

            lists.patches = patches.Value();
            phase.occluded = lists.patches.ForPost();
        }
    } else if (hasDisplaced) {
        displaced.dicingQuality = culling_.Dicing().Scale();
        const auto pieces = tessellation_.AddTessellation(frame, settings, displaced);
        if (!pieces) {
            return Result<void>::Failure(pieces.Error());
        }

        lists.displaced = pieces.Value();
        phase.pieces = pieces.Value();
    }

    const PolyteMaterialRasterHook& hook = inputs.materialRaster;
    auto added = hook.add(hook.user, drawn, lists, PolyteMaterialRasterStage::Clusters);
    if (added && material.computeDisplaced) {
        added = patchSplitter_.AddSplits(frame, displaced, lists.patches, phase.hzb);
        if (added) {
            added = hook.add(hook.user, drawn, lists, PolyteMaterialRasterStage::Patches);
        }
    }

    return added;
}

Result<void> PolyteViewGpu::AddCounters(const SceneGpuFrame& frame) noexcept {
    const bool counted = views_ == countedView_;
    ++views_;
    return counted ? culling_.AddCounters(frame) : Result<void>::Success();
}

} // namespace rocks::render
