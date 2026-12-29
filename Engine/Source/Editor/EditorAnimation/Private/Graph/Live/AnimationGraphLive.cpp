#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLive.h"

#include "../../EditorAnimationLog.h"

#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphChange.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

AnimationGraphLive::AnimationGraphLive(Allocator& allocator) noexcept
    : maps_(allocator), names_(allocator), plan_(allocator), values_(allocator, plan_, names_),
      trace_(allocator), shown_(allocator), pending_(allocator) {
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
}

void AnimationGraphLive::Take(const SkeletalMeshComponent& mesh,
                              SkeletalMeshGraphRole role) noexcept {
    if (!model_) {
        return;
    }

    Result<void> taken = mesh.CollectAnimationTrace(role, trace_);
    if (taken) {
        // 창의 미리 보기는 이 그래프를 가장 바깥에서 재생한다.
        taken = pending_.Read(trace_, 0, names_);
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
    hasPending_ = !(pending_ == shown_);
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
    }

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

    revision_ += updated.Value() ? 1 : 0;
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
