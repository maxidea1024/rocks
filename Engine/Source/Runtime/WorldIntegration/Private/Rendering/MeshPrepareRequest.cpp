#include <WorldIntegration/Rendering/MeshPrepareRequest.h>

#include <Core/Move.h>

namespace rocks {

namespace {

// 끝난 준비를 이만큼 쥐고 있으면 다시 요청한다. 렌더러가 놓기 전이어야 한다.
constexpr uint32 PrepareRenewFrames = static_cast<uint32>(render::RenderMeshPrepareKeepFrames / 4);

} // namespace

void MeshPrepareRequest::Settle() noexcept {
    // 한 번 끝나면 다시 기다리지 않는다. 그 뒤의 요청은 준비한 것을 붙잡을 뿐이다.
    isDone_ = isDone_ || (prepare_ && prepare_->State() != render::RenderRequestState::Waiting);
    doneFrames_ += isDone_ ? 1u : 0u;
}

void MeshPrepareRequest::Mark(bool isWanted) noexcept {
    isInFlight_ =
        isWanted && (isDone_ ? doneFrames_ - renewedFrames_ >= PrepareRenewFrames : !prepare_);
}

Result<void> MeshPrepareRequest::Build(Allocator& allocator, render::RenderInstanceId row,
                                       render::RenderMeshId mesh,
                                       Span<const render::RenderMaterialId> sectionMaterials,
                                       render::RenderInstanceMeshPrepare& out) noexcept {
    auto prepare = SharedPtr<render::RenderMeshPrepare>::TryMake(allocator);
    if (!prepare) {
        return Result<void>::Failure(prepare.Error());
    }

    auto source = SharedPtr<render::RenderMeshPrepareSource>::TryMake(allocator, prepare.Value());
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    out.id = row;
    out.mesh = mesh;
    out.sectionMaterials = sectionMaterials;
    out.source = Move(source.Value());
    // 준비한 것을 붙잡던 앞 요청은 새 요청이 대신한다.
    if (prepare_) {
        prepare_->Cancel();
    }

    prepare_ = Move(prepare.Value());
    return Result<void>::Success();
}

void MeshPrepareRequest::Commit(bool accepted) noexcept {
    if (isInFlight_ && accepted) {
        renewedFrames_ = doneFrames_;
    } else if (isInFlight_ && prepare_) {
        // 렌더러가 받지 못한 요청이다. 다음 packet에 새로 싣는다. packet을 만들다 실패했으면
        // 렌더러가 아직 쥐고 있는 앞 요청일 수 있으므로 거두고 놓는다.
        prepare_->Cancel();
        prepare_.Reset();
    }

    isInFlight_ = false;
}

void MeshPrepareRequest::Cancel() noexcept {
    if (prepare_) {
        prepare_->Cancel();
        prepare_.Reset();
    }

    isInFlight_ = false;
    isDone_ = false;
    doneFrames_ = 0;
    renewedFrames_ = 0;
}

} // namespace rocks
