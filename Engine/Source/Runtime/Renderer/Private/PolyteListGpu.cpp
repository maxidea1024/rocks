#include <Renderer/PolyteListGpu.h>

#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/SceneGpuFrame.h>

namespace rocks::render {

PolyteListGpu::PolyteListGpu(Allocator& allocator) noexcept
    : culling_(allocator), clusters_(allocator), tessellation_(allocator), allocator_(&allocator) {
    culling_.Dicing().KeepLowered();
}

Result<void> PolyteListGpu::Open(ShaderSet& shaders) noexcept {
    open_ = false;
    if (auto opened = culling_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = arguments_.Open(*allocator_, shaders); !opened) {
        return opened;
    }

    if (auto opened = clusters_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = tessellation_.Open(shaders); !opened) {
        return opened;
    }

    open_ = true;
    return Result<void>::Success();
}

void PolyteListGpu::BeginFrame(const SceneGpuFrame& frame,
                               const PolyteSettings& settings) noexcept {
    if (frame_ == frame.number) {
        return;
    }

    frame_ = frame.number;
    countedCall_ = calls_ > 0 ? (countedCall_ + 1) % calls_ : 0;
    calls_ = 0;
    counted_ = false;
    const PolyteCullCapacity before = culling_.Capacity();
    const float dicing = culling_.Dicing().Scale();
    const uint32 limits[] = {settings.maxPatches, settings.maxMicroTriangles};
    if (dicingRate_ != settings.dicingRate || pixelsPerEdge_ != settings.maxPixelsPerEdge ||
        patchLimits_[0] != limits[0] || patchLimits_[1] != limits[1]) {
        // 설정이 바뀌면 낮춘 배율을 처음부터 다시 정한다.
        culling_.RestartDicing();
        patchLimits_[0] = limits[0];
        patchLimits_[1] = limits[1];
    }

    culling_.Collect(frame.device, tessellation_.FittingSettings(settings));
    // 스트리밍이 낮춘 화질(streamingQuality)은 보지 않는다. 조금씩 자주 바뀌므로 그때마다 캐시를
    // 모두 버리면 자리가 모자란 장면이 더 느려진다.
    // 나누기 배율이 바뀌면 다시 그린다: 목록이 찼거나 상한이 바뀌었다. 낮춘 배율은 설정이 바뀔
    // 때까지 되돌리지 않으므로 자주 일어나지 않는다.
    if (!(before == culling_.Capacity()) || dicing != culling_.Dicing().Scale() ||
        pixelsPerEdge_ != settings.maxPixelsPerEdge || dicingRate_ != settings.dicingRate ||
        tessellates_ != settings.tessellation) {
        ++revision_;
        pixelsPerEdge_ = settings.maxPixelsPerEdge;
        dicingRate_ = settings.dicingRate;
        tessellates_ = settings.tessellation;
    }

    culling_.Request(frame.device, frame.handles, frame.retired);
}

Result<PolyteListOutput> PolyteListGpu::AddLists(const SceneGpuFrame& frame,
                                                 const PolyteSettings& settings,
                                                 const PolyteListInputs& inputs) noexcept {
    using Out = Result<PolyteListOutput>;
    if (!open_ || inputs.meshes == nullptr || inputs.sections.IsNull() || inputs.columns == 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    PolyteCullInputs cull;
    cull.scene = inputs.scene;
    cull.skin = inputs.skin;
    cull.instanceGroups = inputs.instanceGroups;
    cull.instanceCustomData = inputs.instanceCustomData;
    cull.meshes = inputs.meshes;
    cull.candidates = inputs.candidates;
    cull.views = inputs.views;
    cull.virtualShadows = inputs.virtualShadows;
    // 모든 bin을 칸으로 그리는 목록(Radia 카드)은 밀지 않고, 고정 기능으로 그리는 것도 없다.
    if (!inputs.displaced.IsEmpty() && !inputs.everyBin) {
        cull.displacedSections = inputs.sections;
    }

    const auto culled = culling_.AddMain(frame, settings, cull);
    if (!culled) {
        return Out::Failure(culled.Error());
    }

    PolyteListOutput out;
    out.culled = culled.Value();
    countsPost_ = false;
    if (out.culled.IsEmpty()) {
        return Out::Success(out);
    }

    constexpr uint32 NoColumn = 0;
    const Span<const uint32> columns =
        inputs.binColumns.IsEmpty() ? Span<const uint32>(&NoColumn, 1) : inputs.binColumns;
    const auto remap = UploadUintBuffer(frame.graph, columns, "PolyteBinRemap");
    if (!remap) {
        return Out::Failure(remap.Error());
    }

    out.binRemap = remap.Value();
    if (auto added = AddColumns(frame, settings, inputs, out); !added) {
        return Out::Failure(added.Error());
    }

    const bool counted = !counted_ && (inputs.mustCount || calls_ == countedCall_);
    ++calls_;
    counted_ = counted_ || counted;
    // Post가 더하는 것까지 센 뒤에 읽는다. 앞에서 읽으면 Post의 넘침이 용량을 늘리지 못한다.
    countsPost_ = counted && out.culled.needsPost;
    if (counted && !out.culled.needsPost) {
        if (auto added = culling_.AddCounters(frame); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(out);
}

Result<PolyteListOutput> PolyteListGpu::AddPostLists(const SceneGpuFrame& frame,
                                                     const PolyteSettings& settings,
                                                     const PolyteListInputs& inputs,
                                                     const PolyteListOutput& main,
                                                     GraphTextureView currentHzb) noexcept {
    using Out = Result<PolyteListOutput>;
    PolyteListOutput out;
    if (main.IsEmpty() || !main.culled.needsPost) {
        return Out::Success(out);
    }

    if (auto added = culling_.AddPost(frame, currentHzb); !added) {
        return Out::Failure(added.Error());
    }

    out.culled = main.culled;
    out.binRemap = main.binRemap;
    if (auto added = AddColumns(frame, settings, inputs, out); !added) {
        return Out::Failure(added.Error());
    }

    if (countsPost_) {
        countsPost_ = false;
        if (auto added = culling_.AddCounters(frame); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(out);
}

Result<void> PolyteListGpu::AddColumns(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                       const PolyteListInputs& inputs,
                                       PolyteListOutput& out) noexcept {
    // 색을 쓰는 pass는 칸을 더하지 않고 같은 셰이더가 삼각형과 voxel을 가른다(5.8.4절).
    out.hasVoxelColumn = out.culled.hasVoxels && !inputs.everyBin;
    out.columns = inputs.columns + (out.hasVoxelColumn ? 1u : 0u);
    const auto arguments = arguments_.AddArguments(frame, out.culled);
    if (!arguments) {
        return Result<void>::Failure(arguments.Error());
    }

    out.rasterArguments = arguments.Value();
    PolyteMaterialClusterInputs list;
    list.culled = &out.culled;
    list.meshes = inputs.meshes;
    list.sections = inputs.sections;
    list.rasterArguments = arguments.Value();
    list.columns = out.columns;
    list.viewCount = static_cast<uint32>(inputs.views.Size());
    list.binRemap = out.binRemap;
    list.everyBin = inputs.everyBin;
    list.sharedRows = inputs.virtualShadows != nullptr;
    list.voxels = out.culled.hasVoxels;
    const auto clusters = clusters_.AddClusters(frame, list);
    if (!clusters) {
        return Result<void>::Failure(clusters.Error());
    }

    out.clusters = clusters.Value();
    if (!inputs.displaced.IsEmpty()) {
        const auto displaced = tessellation_.AddTessellation(
            frame, settings,
            PolyteTessellateInputs{list, inputs.views, inputs.displaced, inputs.isShadow,
                                   culling_.Dicing().Scale()});
        if (!displaced) {
            return Result<void>::Failure(displaced.Error());
        }

        out.clusters.displaced = displaced.Value();
    }

    return Result<void>::Success();
}

void PolyteListGpu::Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    culling_.Release(device, retired);
    frame_ = NumericLimits<uint64>::Max();
    calls_ = 0;
    open_ = false;
}

} // namespace rocks::render
