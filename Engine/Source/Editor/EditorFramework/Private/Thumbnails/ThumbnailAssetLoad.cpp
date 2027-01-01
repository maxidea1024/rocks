#include <EditorFramework/Thumbnails/ThumbnailAssetLoad.h>

#include <Core/Move.h>

namespace rocks::editor {

Result<void> ThumbnailAssetLoad::Start(Allocator& allocator, AssetManager& assets, AssetId asset,
                                       TypeId type) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto state = SharedPtr<State>::TryMake(allocator);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    AssetRequest request;
    request.id = asset;
    request.expectedType = type;
    auto ticket = assets.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    auto callback = AssetReadyCallback::TryCreate(
        allocator,
        [state = state.Value()](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (lease) {
                state->lease = Move(lease.Value());
            } else {
                state->error = lease.Error();
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto listened = assets.OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !listened) {
        return listened;
    }

    state_ = Move(state.Value());
    ticket_ = Move(ticket.Value());
    return Result<void>::Success();
}

Result<bool> ThumbnailAssetLoad::IsLoaded() const noexcept {
    if (!state_) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    if (state_->error != ErrorCode::None) {
        return Result<bool>::Failure(state_->error);
    }

    return Result<bool>::Success(state_->lease.IsValid());
}

} // namespace rocks::editor
