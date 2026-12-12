#include "GraphPatchStep.h"

namespace rocks::editor::detail {

GraphPatchStep::GraphPatchStep(GraphEditSession& session, nodegraph::GraphPatch&& patch) noexcept
    : session_(session), patch_(Move(patch)), epoch_(session.HistoryEpoch()) {
}

Result<void> GraphPatchStep::Revert() noexcept {
    auto held = session_.Hold();
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    return session_.Mutator().Undo(GraphBackendSource, patch_);
}

Result<void> GraphPatchStep::CheckApply() const noexcept {
    // 낡은 단계는 쓰기 전에 거부한다(등록표 변경 뒤 기록부를 아직 비우지 못함 — 8.7절). 그 뒤에
    // 기록한 단계는 막지 않는다.
    if (epoch_ != session_.HistoryEpoch()) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (session_.IsBroken()) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (session_.InteractionOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

Result<void> GraphPatchStep::Apply(bool toRedoSide) noexcept {
    changed_ = false;
    if (toRedoSide == redoSide_) {
        return Result<void>::Success();
    }

    auto held = session_.Hold();
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    nodegraph::GraphMutator& mutator = session_.Mutator();
    auto applied = toRedoSide ? mutator.Undo(GraphBackendSource, patch_)
                              : mutator.Redo(GraphBackendSource, patch_);
    if (!applied) {
        return applied;
    }

    redoSide_ = toRedoSide;
    changed_ = true;
    return Result<void>::Success();
}

usize GraphPatchStep::AppendChanged(Array<ObjectHandle>& revived,
                                    Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_ ? 1 : 0;
}

bool GraphPatchStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

void GraphPatchStep::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    visitor.Visit(session_.GetObject());
}

} // namespace rocks::editor::detail
