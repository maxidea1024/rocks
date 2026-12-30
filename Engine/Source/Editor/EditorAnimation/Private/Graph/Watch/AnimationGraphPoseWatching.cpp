#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatching.h"

#include "../../EditorAnimationLog.h"
#include "../AnimationGraphPreferences.h"
#include "../Live/AnimationGraphLive.h"
#include "../Live/AnimationGraphLiveControl.h"
#include "../Live/AnimationGraphPoseSource.h"

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewRead.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace animation_graph_pose_watching {

bool IsPoseNode(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                const AnimationGraphCatalog& catalog, Guid id) noexcept {
    const nodegraph::GraphNode* const node = view.FindNode(graph, id);
    const AnimationNodeType* const type = node != nullptr ? catalog.Find(node->type) : nullptr;
    return type != nullptr && IsAnimationPoseSource(type->kind);
}

} // namespace animation_graph_pose_watching

AnimationGraphPoseWatching::AnimationGraphPoseWatching(Allocator& allocator) noexcept
    : allocator_(allocator), watches_(allocator), names_(allocator), reader_(allocator),
      assetName_(allocator) {
}

AnimationGraphPoseWatching::~AnimationGraphPoseWatching() noexcept {
    Stop();
}

Result<void> AnimationGraphPoseWatching::Start(Args&& args) noexcept {
    if (IsStarted()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.model || args.catalog == nullptr || args.names == nullptr || !args.active ||
        args.live == nullptr || args.control == nullptr || args.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto listened = args.model->AddListener(*this); !listened) {
        return listened;
    }

    args_ = Move(args);
    reader_.SetNames(args_.names);
    return Result<void>::Success();
}

void AnimationGraphPoseWatching::Stop() noexcept {
    if (!IsStarted()) {
        return;
    }

    args_.model->RemoveListener(*this);
    args_ = {};
    watches_.Clear();
    names_.Clear();
    reader_.Sync({});
    reader_.SetNames(nullptr);
    isSelectionStale_ = false;
    areNamesStale_ = false;
    wantsRedraw_ = false;
}

void AnimationGraphPoseWatching::Warn(const Result<void>& result,
                                      StringView action) const noexcept {
    if (!result) {
        Log::Warning(LogEditorAnimation, "The pose watches could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

// --- 알림 ---

void AnimationGraphPoseWatching::OnModelChanged(const nodegraph::GraphChangeBatch&, bool) noexcept {
    areNamesStale_ = true;
}

void AnimationGraphPoseWatching::OnModelClosed() noexcept {
    areNamesStale_ = true;
}

void AnimationGraphPoseWatching::SetAssetName(StringView name) noexcept {
    Warn(assetName_.TryAssign(name), "keep the name of the asset");
    areNamesStale_ = true;
}

void AnimationGraphPoseWatching::ChangeTarget(bool hasTarget) noexcept {
    reader_.ChangeTarget(hasTarget);
}

void AnimationGraphPoseWatching::Take(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
                                      const AnimationGraphLiveTaken& taken) noexcept {
    if (IsStarted() && reader_.Read(mesh, role, taken, args_.live->Maps(), watches_.Items())) {
        wantsRedraw_ = true;
    }
}

// --- 맞추기 ---

bool AnimationGraphPoseWatching::NeedsUpdate() const noexcept {
    return IsStarted() &&
           (isSelectionStale_ || wantsRedraw_ || followed_ != FollowsSelection() ||
            readRevision_ != watches_.Revision() || namedRevision_ != watches_.Revision() ||
            (areNamesStale_ && !watches_.Items().IsEmpty()));
}

void AnimationGraphPoseWatching::Update() noexcept {
    if (!NeedsUpdate()) {
        return;
    }

    SyncSelection();
    SyncNames();
    SyncPoses();
    if (wantsRedraw_) {
        wantsRedraw_ = false;
        args_.control->RedrawTarget();
    }
}

void AnimationGraphPoseWatching::SyncSelection() noexcept {
    const bool follows = FollowsSelection();
    if (!isSelectionStale_ && followed_ == follows) {
        return;
    }

    isSelectionStale_ = false;
    followed_ = follows;
    if (!follows) {
        watches_.DropTemporary();
        return;
    }

    Array<Guid> selected(allocator_);
    Result<void> synced = CollectSelected(selected);
    synced = synced ? watches_.Follow(selected.View()) : Move(synced);
    Warn(synced, "follow the selected nodes");
}

void AnimationGraphPoseWatching::SyncNames() noexcept {
    if (!areNamesStale_ && namedRevision_ == watches_.Revision()) {
        return;
    }

    areNamesStale_ = false;
    const SharedPtr<GraphCanvas> canvas = args_.active->canvas.Lock();
    const auto read = args_.model->Read();
    if (!read) {
        Warn(Result<void>::Failure(read.Error()), "read the names of the nodes");
    } else {
        Warn(names_.Read(read.Value(), canvas ? canvas->PinPresenter().Get() : nullptr,
                         assetName_.View(), watches_),
             "read the names of the nodes");
    }

    // 실패해도 문서가 다시 바뀔 때까지 되풀이하지 않는다.
    namedRevision_ = watches_.Revision();
}

void AnimationGraphPoseWatching::SyncPoses() noexcept {
    if (readRevision_ == watches_.Revision()) {
        return;
    }

    readRevision_ = watches_.Revision();
    reader_.Sync(watches_.Items());
    bool isWaiting = false;
    for (const AnimationGraphPoseWatch& watch : watches_.Items()) {
        isWaiting = isWaiting || (watch.isPresent &&
                                  StateOf(watch.node) == AnimationGraphPoseWatchState::Waiting);
    }

    if (!isWaiting) {
        return;
    }

    // 대상이 없거나 지금 볼 수 없으면 다음 Take가 부탁한다.
    (void)args_.control->VisitTarget(AnimationGraphLiveControl::Visitor::CreateLambda(
        [this](SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role) noexcept {
            wantsRedraw_ =
                reader_.Ask(mesh, role, args_.live->Maps(), watches_.Items()) || wantsRedraw_;
        }));
}

// --- 조작 ---

bool AnimationGraphPoseWatching::CanWatch(Guid node) const noexcept {
    const SharedPtr<GraphCanvas> canvas =
        IsStarted() ? args_.active->canvas.Lock() : SharedPtr<GraphCanvas>();
    if (!canvas) {
        return false;
    }

    const auto read = args_.model->Read();
    if (!read) {
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(canvas->Graph());
    return graph != nullptr &&
           animation_graph_pose_watching::IsPoseNode(view, *graph, *args_.catalog, node);
}

Result<void> AnimationGraphPoseWatching::CollectSelected(Array<Guid>& out) const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.active->canvas.Lock();
    if (!canvas) {
        return Result<void>::Success();
    }

    const auto read = args_.model->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(canvas->Graph());
    if (graph == nullptr) {
        return Result<void>::Success();
    }

    for (const Guid& node : canvas->Selection()) {
        if (!animation_graph_pose_watching::IsPoseNode(view, *graph, *args_.catalog, node)) {
            continue;
        }

        if (auto added = out.TryPushBack(Guid(node)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphPoseWatching::CanToggleSelected() const noexcept {
    Array<Guid> selected(allocator_);
    return IsStarted() && CollectSelected(selected) && !selected.IsEmpty();
}

void AnimationGraphPoseWatching::ToggleSelected() noexcept {
    if (!IsStarted()) {
        return;
    }

    // 방금 바뀐 고르기를 먼저 반영해야 무엇이 임시인지 안다.
    SyncSelection();
    Array<Guid> selected(allocator_);
    Result<void> toggled = CollectSelected(selected);
    toggled = toggled ? watches_.Toggle(selected.View(), FollowsSelection()) : Move(toggled);
    Warn(toggled, "be changed");
    Update();
}

bool AnimationGraphPoseWatching::FollowsSelection() const noexcept {
    return IsStarted() && args_.preferences->WatchesSelectedNodes();
}

void AnimationGraphPoseWatching::SetFollowsSelection(bool follows) noexcept {
    if (!IsStarted()) {
        return;
    }

    SyncSelection();
    // 저장하지 못한 까닭은 설정이 로그에 남긴다.
    (void)args_.preferences->SetWatchesSelectedNodes(follows);
    Update();
}

void AnimationGraphPoseWatching::SetVisible(Guid node, bool isVisible) noexcept {
    watches_.SetVisible(node, isVisible);
}

void AnimationGraphPoseWatching::SetColor(Guid node, LinearColor color) noexcept {
    watches_.SetColor(node, color);
}

void AnimationGraphPoseWatching::Remove(Span<const Guid> nodes) noexcept {
    watches_.Remove(nodes);
}

AnimationGraphPoseWatchState AnimationGraphPoseWatching::StateOf(Guid node) const noexcept {
    const AnimationGraphWatchedPose* const pose = reader_.Find(node);
    return pose != nullptr ? pose->state : AnimationGraphPoseWatchState::Waiting;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
