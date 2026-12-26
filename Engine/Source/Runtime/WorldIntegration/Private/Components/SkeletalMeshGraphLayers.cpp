#include "SkeletalMeshGraphPlayback.h"

#include "SkinnedMeshNameText.h"

#include <AnimationGraph/AnimationCallSettings.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationLayerResult.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

// 게임이 고른 레이어를 인스턴스에 넣는다(Docs/Design/AnimationGraph 19.8절). 로드를 부탁하는 것은
// 컴포넌트다(SkeletalMeshAnimationLayerApi.cpp).
namespace rocks {

namespace skeletal_mesh_graph_layers {

constexpr LogCategory LogSkeletalMeshGraphLayers{"WorldIntegration.SkeletalMeshGraphLayers"};

bool IsAccepted(const Result<AnimationLayerResult>& put) noexcept {
    return put && put.Value().IsAccepted();
}

bool IsMissing(const Result<AnimationLayerResult>& put) noexcept {
    return put && put.Value().status == AnimationLayerStatus::NotFound;
}

void ReportRejected(AssetId main, const SkinnedMeshShared& mesh,
                    const SkeletalMeshAnimationLayer& layer,
                    const Result<AnimationLayerResult>& put) noexcept {
    const char* const reason =
        put ? AnimationLayerStatusName(put.Value().status) : ErrorCodeName(put.Error());
    if (put && !put.Value().name.IsNone()) {
        Log::Warning(LogSkeletalMeshGraphLayers,
                     "Animation graph {Asset} layer {Layer} does not play graph {Graph}: {Reason} "
                     "({Name})",
                     main, MeshNameText(mesh, layer.path).View(), layer.graph, reason,
                     MeshNameText(mesh, put.Value().name).View());
        return;
    }

    Log::Warning(LogSkeletalMeshGraphLayers,
                 "Animation graph {Asset} layer {Layer} does not play graph {Graph}: {Reason}",
                 main, MeshNameText(mesh, layer.path).View(), layer.graph, reason);
}

// 자료만 보고 path의 Layer 노드가 있을 수 있는지다. 오류: 없음 NotFound.
Result<void> CheckPath(const AnimationGraphData& main, Name path, StringView root) noexcept {
    auto target = ResolveAnimationPath(main, path, root);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().passesLayer) {
        return Result<void>::Success();
    }

    for (const AnimationCallNode& call : target.Value().graph->program->Calls()) {
        if (call.settings->isLayer && call.settings->name == target.Value().name) {
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace skeletal_mesh_graph_layers

Result<void>
SkeletalMeshGraphPlayback::ChooseLayers(Span<const SkeletalMeshLayerChange> changes) noexcept {
    for (usize index = 0; data_ && index < changes.Size(); ++index) {
        // 지금 그래프에 없어도, 기억해 둔 것은 되돌릴 수 있다.
        const Name path = changes[index].path;
        if (changes[index].graph.IsNull() &&
            (layers_.Find(path, false) != nullptr || layers_.Find(path, true) != nullptr)) {
            continue;
        }

        if (auto exists = skeletal_mesh_graph_layers::CheckPath(*data_, path, PathRoot());
            !exists) {
            return exists;
        }
    }

    return layers_.Choose(changes);
}

bool SkeletalMeshGraphPlayback::SetLayerData(
    Name path, AssetId graph, SharedPtr<const AnimationGraphShared> data,
    const SharedPtr<const SkinnedMeshShared>& mesh,
    Span<const AnimationGraphParameterValue> initial) noexcept {
    ROCKS_ASSERT(data && !graph.IsNull());
    SkeletalMeshAnimationLayer* const waiting = layers_.Find(path, false);
    if (waiting != nullptr && waiting->graph == graph) {
        waiting->SetData(Move(data));
        return true;
    }

    SkeletalMeshAnimationLayer* const shown = layers_.Find(path, true);
    if (shown == nullptr || shown->graph != graph) {
        return false;
    }

    if (!IsPlaying()) {
        shown->SetData(Move(data));
        return true;
    }

    if (shown->data == data || shown->rejectedData == data) {
        return true;
    }

    // 새 판이다. 맞지 않으면 옛 판으로 계속 재생한다. 바깥의 새 판이 뒤따라올 수 있으므로 기억해
    // 둔다.
    SharedPtr<const AnimationGraphBinding> binding;
    const auto put = PutLayer(mesh, path, data, binding);
    if (!skeletal_mesh_graph_layers::IsAccepted(put) &&
        !skeletal_mesh_graph_layers::IsMissing(put)) {
        skeletal_mesh_graph_layers::ReportRejected(asset_, *mesh, *shown, put);
        shown->rejectedData = Move(data);
        shown->rejectedBinding = Move(binding);
        return true;
    }

    shown->SetData(Move(data), Move(binding));
    ReapplyLayers(mesh);
    ApplyPathParameters(*mesh, initial);
    return true;
}

void SkeletalMeshGraphPlayback::PlaceLayers(
    const SharedPtr<const SkinnedMeshShared>& mesh,
    Span<const AnimationGraphParameterValue> initial) noexcept {
    if (PlaceWaitingLayers(mesh)) {
        ApplyPathParameters(*mesh, initial);
    }
}

bool SkeletalMeshGraphPlayback::PlaceWaitingLayers(
    const SharedPtr<const SkinnedMeshShared>& mesh) noexcept {
    using namespace skeletal_mesh_graph_layers;
    layers_.SortByDepth(data_->program->Names());
    layers_.MarkBlocked(&data_->program->Names());
    bool hasPlaced = false;
    // 로드가 끝난 묶음이 여럿이면 묶음과 상관없이 바깥부터 넣는다.
    while (SkeletalMeshAnimationLayer* const layer = layers_.FirstReady()) {
        const auto put = PutLayer(mesh, layer->path, layer->data, layer->binding);
        // 레이어 안의 레이어는 바깥이 바뀌면 생길 수 있다. 되돌리는 것은 없으면 그만이다.
        const bool canWait = IsMissing(put) && (layer->graph.IsNull() || PassesLayer(layer->path));
        if (IsAccepted(put)) {
            layer->wasPlaced = true;
            layer->isRejectionReported = false;
        } else if (!canWait && !layer->isRejectionReported) {
            layer->isRejectionReported = true;
            ReportRejected(asset_, *mesh, *layer, put);
        }

        if (!IsAccepted(put) && !canWait && !layer->wasPlaced) {
            layers_.Remove(*layer);
            continue;
        }

        layers_.Show(*layer);
        hasPlaced = true;
    }

    // 바깥 레이어를 바꿨으면 그 안의 것도 새로 생겼다.
    if (hasPlaced) {
        ReapplyLayers(mesh);
    }

    return hasPlaced;
}

void SkeletalMeshGraphPlayback::ReapplyLayers(
    const SharedPtr<const SkinnedMeshShared>& mesh) noexcept {
    using namespace skeletal_mesh_graph_layers;
    layers_.SortByDepth(data_->program->Names());
    for (usize index = 0; index < layers_.All().Size();) {
        SkeletalMeshAnimationLayer& layer = layers_.All()[index];
        if (!layer.isShown) {
            ++index;
            continue;
        }

        // 거부됐던 새 판이 바뀐 바깥에는 맞을 수 있다.
        if (layer.rejectedData &&
            IsAccepted(PutLayer(mesh, layer.path, layer.rejectedData, layer.rejectedBinding))) {
            layer.SetData(Move(layer.rejectedData), Move(layer.rejectedBinding));
        }

        // 이미 들어 있으면 무동작이다.
        const auto put = PutLayer(mesh, layer.path, layer.data, layer.binding);
        if (IsAccepted(put)) {
            layer.wasPlaced = true;
            layer.isRejectionReported = false;
            ++index;
            continue;
        }

        if (IsMissing(put) && PassesLayer(layer.path)) {
            ++index;
            continue;
        }

        if (!layer.isRejectionReported) {
            layer.isRejectionReported = true;
            ReportRejected(asset_, *mesh, layer, put);
        }

        if (layer.wasPlaced) {
            ++index;
        } else {
            layers_.Remove(layer);
        }
    }
}

Result<AnimationLayerResult>
SkeletalMeshGraphPlayback::PutLayer(const SharedPtr<const SkinnedMeshShared>& mesh, Name path,
                                    const SharedPtr<const AnimationGraphShared>& data,
                                    SharedPtr<const AnimationGraphBinding>& binding) noexcept {
    using Put = Result<AnimationLayerResult>;
    AnimationGraphInstance& instance = Instance();
    if (data) {
        // 넣을 곳이 없는 것을 연결하면 경고만 되풀이한다.
        const auto exists = instance.HasLayer(path);
        if (!exists) {
            return Put::Failure(exists.Error());
        }

        if (!exists.Value()) {
            return Put::Success(AnimationLayerResult{AnimationLayerStatus::NotFound, Name()});
        }

        if (!(data->skeleton == mesh->skeleton)) {
            return Put::Success(AnimationLayerResult{AnimationLayerStatus::Skeleton, Name()});
        }

        auto found = FindBinding(data, mesh);
        if (!found) {
            return Put::Failure(found.Error());
        }

        binding = Move(found.Value());
        // 이 레이어가 낸 이벤트의 클립은 물러난 뒤에도 찾을 수 있어야 한다.
        if (auto kept = KeepLayerClips(data); !kept) {
            return Put::Failure(kept.Error());
        }
    }

    const AnimationGraphBinding* const running = instance.FindGraph(path);
    const bool changes =
        !binding || running == nullptr || !(running->SharedData() == binding->SharedData());
    auto put = instance.SetLayer(path, binding);
    if (skeletal_mesh_graph_layers::IsAccepted(put) && changes) {
        layersWaiting_ = true;
    }

    return put;
}

bool SkeletalMeshGraphPlayback::PassesLayer(Name path) const noexcept {
    const auto target = ResolveAnimationPath(*data_, path, PathRoot());
    return target && target.Value().passesLayer;
}

bool SkeletalMeshGraphPlayback::IsLayerWaitingAround(Name path) const noexcept {
    for (const SkeletalMeshAnimationLayer& layer : layers_.All()) {
        if (!layer.isShown && IsInsideAnimationPath(data_->program->Names(), path, layer.path)) {
            return true;
        }
    }

    return false;
}

bool SkeletalMeshGraphPlayback::HasPendingLayers() const noexcept {
    for (const SkeletalMeshAnimationLayer& layer : layers_.All()) {
        if (layer.IsPending()) {
            return true;
        }
    }

    return false;
}

bool SkeletalMeshGraphPlayback::IsLayerPending(Name path) const noexcept {
    layers_.MarkBlocked(data_ ? &data_->program->Names() : nullptr);
    const SkeletalMeshAnimationLayer* const waiting = layers_.Find(path, false);
    return waiting != nullptr && waiting->isBlocked;
}

AssetId SkeletalMeshGraphPlayback::ChosenLayer(Name path) const noexcept {
    if (const SkeletalMeshAnimationLayer* const waiting = layers_.Find(path, false)) {
        return waiting->graph;
    }

    const SkeletalMeshAnimationLayer* const shown = layers_.Find(path, true);
    return shown != nullptr ? shown->graph : AssetId{};
}

// --- 이벤트의 클립 ---

Result<void> SkeletalMeshGraphPlayback::KeepLayerClips(
    const SharedPtr<const AnimationGraphShared>& data) noexcept {
    const AnimationGraphData* const added = data.Get();
    const usize count = layerClips_ ? layerClips_->graphs.Size() : 0;
    for (usize index = 0; index < count; ++index) {
        if (layerClips_->graphs[index].Get() == added) {
            return Result<void>::Success();
        }
    }

    // 이벤트를 내고 있는 쪽이 옛 목록을 쥘 수 있으므로 새로 만든다.
    auto made = SharedPtr<SkeletalMeshLayerClips>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Array<SharedPtr<const AnimationGraphData>>& graphs = made.Value()->graphs;
    if (auto reserved = graphs.TryReserve(count + 1); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        (void)graphs.TryPushBack(layerClips_->graphs[index]);
    }

    (void)graphs.TryPushBack(SharedPtr<const AnimationGraphData>(data, added));
    layerClips_ = Move(made.Value());
    return Result<void>::Success();
}

void SkeletalMeshGraphPlayback::OnEventsSent() noexcept {
    if (!IsPlaying()) {
        return;
    }

    Instance().ReleaseRetiredLayers();
    // 끼우기를 기다리는 동안에는 옛 레이어가 아직 이벤트를 낸다.
    if (!layerClips_ || layersWaiting_) {
        return;
    }

    const auto isUsed = [&](const AnimationGraphData* graph) noexcept {
        for (const SkeletalMeshAnimationLayer& layer : layers_.All()) {
            if (layer.isShown && layer.data.Get() == graph) {
                return true;
            }
        }

        return false;
    };
    usize used = 0;
    for (const SharedPtr<const AnimationGraphData>& graph : layerClips_->graphs) {
        used += isUsed(graph.Get()) ? 1 : 0;
    }

    if (used == layerClips_->graphs.Size()) {
        return;
    }

    if (used == 0) {
        layerClips_ = nullptr;
        return;
    }

    // 만들지 못하면 옛 목록을 그대로 쓴다.
    auto made = SharedPtr<SkeletalMeshLayerClips>::TryMake(allocator_, allocator_);
    if (!made || !made.Value()->graphs.TryReserve(used)) {
        return;
    }

    for (const SharedPtr<const AnimationGraphData>& graph : layerClips_->graphs) {
        if (isUsed(graph.Get())) {
            (void)made.Value()->graphs.TryPushBack(graph);
        }
    }

    layerClips_ = Move(made.Value());
}

} // namespace rocks
