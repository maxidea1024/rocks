#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLive.h"

#include "../../EditorAnimationLog.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphChange.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

AnimationGraphLive::AnimationGraphLive(Allocator& allocator) noexcept
    : maps_(allocator), names_(allocator), blends_(allocator), plan_(allocator),
      values_(allocator, plan_, names_), trace_(allocator), shown_(allocator), pending_(allocator) {
}

AnimationGraphLive::~AnimationGraphLive() noexcept {
    Stop();
}

Result<void> AnimationGraphLive::Start(const SharedPtr<GraphViewModel>& model,
                                       const AnimationGraphCatalog& catalog) noexcept {
    if (!model) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (model_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listened = model->AddListener(*this); !listened) {
        return listened;
    }

    model_ = model;
    catalog_ = &catalog;
    return Result<void>::Success();
}

void AnimationGraphLive::Stop() noexcept {
    if (model_) {
        model_->RemoveListener(*this);
        model_.Reset();
    }

    catalog_ = nullptr;
    maps_.Clear();
    trace_.Clear();
    shown_.Clear();
    pending_.Clear();
    hasPending_ = false;
    ClearValues();
    names_.Clear();
    blends_.Clear();
}

void AnimationGraphLive::ChangeTarget(bool hasTarget) noexcept {
    hasTarget_ = hasTarget;
    expectsChange_ = false;
    isForced_ = false;
    pending_.Clear();
    hasPending_ = true;
    // 화면의 자료에 있는 이름의 번호는 앞 대상의 것이다.
    shown_.Clear();
    ClearValues();
    names_.Clear();
}

AnimationGraphLiveTaken AnimationGraphLive::Take(const SkeletalMeshComponent& mesh,
                                                 SkeletalMeshGraphRole role,
                                                 const AnimationGraphTracedPlace& place) noexcept {
    AnimationGraphLiveTaken seen;
    if (!model_ || !hasTarget_) {
        return seen;
    }

    ++takeCount_;
    bool areBlendsChanged = false;
    Result<void> taken = mesh.CollectAnimationTrace(role, trace_);
    if (taken) {
        // 자리에 없으면 비운다.
        const uint32 graph = place.Find(trace_);
        taken = pending_.Read(trace_, graph, names_);
        const auto blends = blends_.Read(graph == NoAnimationGraphLiveIndex
                                             ? Span<const SharedPtr<const AnimationBlendData>>()
                                             : trace_.graphs[graph].binding->Data().blends.View());
        areBlendsChanged = !blends || blends.Value();
        if (taken && !blends) {
            taken = Result<void>::Failure(blends.Error());
        }

        if (pending_.isValid) {
            seen = {.isRunning = true,
                    .path = pending_.path,
                    .program = pending_.program,
                    .names = &trace_.graphs[graph].binding->Data().program->Names()};
        }
    } else {
        pending_.Clear();
    }

    // 연결의 포인터를 다음 프레임까지 두지 않는다.
    trace_.Clear();
    const ErrorCode error = taken ? ErrorCode::None : taken.Error();
    if (error != takeError_ && error != ErrorCode::None && error != ErrorCode::NotReady) {
        Log::Warning(LogEditorAnimation,
                     "The running state of the animation graph could not be read ({Error})",
                     ErrorCodeName(error));
    }

    takeError_ = error;
    // 다음 Update 전에 다시 모으기도 한다. 앞의 까닭을 잊지 않는다.
    isForced_ = isForced_ || areBlendsChanged || expectsChange_;
    expectsChange_ = false;
    hasPending_ = isForced_ || !(pending_ == shown_);
    return seen;
}

bool AnimationGraphLive::NeedsUpdate() const noexcept {
    return hasPending_ || isDocumentTouched_ || seenMap_ != maps_.LastVersion();
}

void AnimationGraphLive::Update() noexcept {
    if (!NeedsUpdate()) {
        return;
    }

    if (hasPending_) {
        AnimationGraphLiveFrame before(Move(shown_));
        shown_ = Move(pending_);
        pending_ = Move(before);
        hasPending_ = false;
        isForced_ = false;
        shownTake_ = takeCount_;
    }

    ++frameRevision_;
    isDocumentTouched_ = false;
    seenMap_ = maps_.LastVersion();
    if (!shown_.isValid || isModelClosed_ || !Prepare()) {
        ClearValues();
        return;
    }

    const auto updated = values_.Update(shown_);
    const ErrorCode error = updated ? ErrorCode::None : updated.Error();
    if (error != valuesError_ && error != ErrorCode::None) {
        Log::Warning(LogEditorAnimation,
                     "The running state of the animation graph could not be shown ({Error})",
                     ErrorCodeName(error));
    }

    valuesError_ = error;
    if (!updated) {
        ClearValues();
        return;
    }

    isShowing_ = true;
    revision_ += updated.Value() ? 1 : 0;
}

const AnimationGraphSourceMap* AnimationGraphLive::ShownMap() const noexcept {
    const AnimationGraphMaps::Known* const known =
        isShowing_ ? maps_.Find(shown_.program) : nullptr;
    return known != nullptr ? &known->map : nullptr;
}

Optional<uint32> AnimationGraphLive::FindPose(Guid node) const noexcept {
    const uint32 found = isShowing_ ? plan_.Find(node) : AnimationGraphLivePlan::NoIndex;
    if (found == AnimationGraphLivePlan::NoIndex ||
        plan_.Nodes()[found].kind != AnimationGraphLivePlan::NodeKind::Pose) {
        return {};
    }

    return Optional<uint32>(plan_.Nodes()[found].index);
}

const AnimationGraphLiveFrame::Playback*
AnimationGraphLive::FindPlayback(Guid node) const noexcept {
    const Optional<uint32> pose = FindPose(node);
    if (!pose || *pose >= shown_.poses.Size()) {
        return nullptr;
    }

    const uint32 playback = shown_.poses[*pose].playback;
    return playback != NoAnimationGraphLiveIndex ? &shown_.playbacks[playback] : nullptr;
}

Optional<AnimationGraphLive::State> AnimationGraphLive::FindState(Guid node) const noexcept {
    const uint32 found = isShowing_ ? plan_.Find(node) : AnimationGraphLivePlan::NoIndex;
    if (found == AnimationGraphLivePlan::NoIndex ||
        plan_.Nodes()[found].kind != AnimationGraphLivePlan::NodeKind::State) {
        return {};
    }

    const uint32 state = plan_.StateNumber(found);
    return state != AnimationGraphLivePlan::NoIndex
               ? Optional<State>(State{.machine = plan_.Nodes()[found].index, .state = state})
               : Optional<State>();
}

SharedPtr<AnimationGraphLiveBlend> AnimationGraphLive::FindBlend(Guid node) const noexcept {
    const AnimationGraphSourceMap* const map = ShownMap();
    const Optional<uint32> pose = FindPose(node);
    if (map == nullptr || !pose || *pose >= map->blends.Size() || !map->blends[*pose]) {
        return {};
    }

    return blends_.Find(*map->blends[*pose]);
}

bool AnimationGraphLive::Prepare() noexcept {
    const AnimationGraphMaps::Known* const known = maps_.Find(shown_.program);
    if (known == nullptr) {
        return false;
    }

    if (planned_ == known->version && !isPlanStale_) {
        return true;
    }

    // 값은 준비물의 순서로 있다.
    ClearValues();
    const auto read = model_->Read();
    const ErrorCode error = read ? ErrorCode::None : read.Error();
    if (error != readError_ && error != ErrorCode::None) {
        Log::Warning(
            LogEditorAnimation,
            "The animation graph could not be read for showing the running state ({Error})",
            ErrorCodeName(error));
    }

    readError_ = error;
    if (!read) {
        // 문서가 다시 바뀌지 않아도 다음 Update가 다시 읽는다.
        isPlanStale_ = true;
        isDocumentTouched_ = true;
        return false;
    }

    // 실패해도 같은 문서와 표로 프레임마다 다시 만들지 않는다. 준비물이 비어 모든 노드가 평소
    // 모양이다.
    planned_ = known->version;
    ++planRevision_;
    isPlanStale_ = false;
    if (auto built = plan_.Build(read.Value().View(), *catalog_, known->map); !built) {
        Log::Warning(LogEditorAnimation,
                     "The nodes of the animation graph could not be matched with the running "
                     "program ({Error})",
                     ErrorCodeName(built.Error()));
    }

    return true;
}

void AnimationGraphLive::ClearValues() noexcept {
    isShowing_ = false;
    revision_ += values_.Clear() ? 1 : 0;
}

void AnimationGraphLive::OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool) noexcept {
    // 노드의 자리만 바뀐 것은 상관없다.
    if (batch.semanticTouched || batch.cause == nodegraph::GraphChangeCause::Registry ||
        batch.cause == nodegraph::GraphChangeCause::Reload) {
        isPlanStale_ = true;
        isDocumentTouched_ = true;
    }
}

void AnimationGraphLive::OnModelClosed() noexcept {
    isModelClosed_ = true;
    isDocumentTouched_ = true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
