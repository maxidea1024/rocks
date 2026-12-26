#include "NetCompareReferences.h"

#include <Core/Text/NamePool.h>
#include <NetReplication/NetServerReplication.h>

namespace rocks::net {

Result<NetObjectReference> NetCompareReferences::FindObject(ObjectHandle object,
                                                            bool allowPlaced) noexcept {
    static_assert(sizeof(object.slot) == sizeof(uint32) &&
                      sizeof(object.generation) == sizeof(uint32),
                  "a reference state holds the whole handle");
    if (sender_ != nullptr && !object.IsNull() && sender_->FindReference(object).IsNull()) {
        const auto placed = allowPlaced ? sender_->IsPlaced(object) : Result<bool>::Success(false);
        if (!placed) {
            return Result<NetObjectReference>::Failure(placed.Error());
        }

        sawUnnamed_ = sawUnnamed_ || !placed.Value();
    }

    NetObjectReference reference;
    reference.object.value = object.slot;
    reference.part = object.generation;
    return Result<NetObjectReference>::Success(reference);
}

Result<void> NetCompareReferences::CheckName(Name name) noexcept {
    if (names_ == nullptr) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    const auto text = names_->Acquire(name);
    return text ? Result<void>::Success() : Result<void>::Failure(text.Error());
}

} // namespace rocks::net
