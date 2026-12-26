#include "GameFeatureLoad.h"

namespace rocks::detail {

void GameFeatureLoad::NoteFailure(ErrorCode failure, const AssetDiagnostic& reason) noexcept {
    if (error == ErrorCode::None) {
        error = failure;
        diagnostic = reason;
    }
}

Result<AssetReadyCallback> GameFeatureLoad::Expect(const SharedPtr<GameFeatureLoad>& load,
                                                   Allocator& allocator,
                                                   AssetLease GameFeatureLoad::* target) noexcept {
    return AssetReadyCallback::TryCreate(
        allocator,
        [load, target](Result<AssetLease> lease, const AssetDiagnostic& reason) noexcept {
            --load->remaining;
            if (!lease) {
                load->NoteFailure(lease.Error(), reason);
                return;
            }

            if (target != nullptr) {
                load.Get()->*target = Move(lease.Value());
                return;
            }

            if (auto kept = load->extras.TryPushBack(Move(lease.Value())); !kept) {
                load->NoteFailure(kept.Error(), AssetDiagnostic{});
            }
        });
}

Result<PrimaryReadyCallback> GameFeatureLoad::ExpectAssets(const SharedPtr<GameFeatureLoad>& load,
                                                           Allocator& allocator) noexcept {
    return PrimaryReadyCallback::TryCreate(
        allocator, [load](Result<PrimaryAssetLease> lease, const AssetDiagnostic& reason) noexcept {
            --load->remaining;
            if (lease) {
                load->assets = Move(lease.Value());
            } else {
                load->NoteFailure(lease.Error(), reason);
            }
        });
}

} // namespace rocks::detail
