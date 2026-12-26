#include "NetCompareReferences.h"

#include <Core/Text/NamePool.h>
#include <NetReplication/NetServerReplication.h>

namespace rocks::net {

NetObjectReference NetCompareReferences::FindObject(ObjectHandle object) noexcept {
    static_assert(sizeof(object.slot) == sizeof(uint32) &&
                      sizeof(object.generation) == sizeof(uint32),
                  "a reference state holds the whole handle");
    if (sender_ != nullptr && !object.IsNull() && sender_->FindReference(object).IsNull()) {
        sawUnnamed_ = true;
    }

    NetObjectReference reference;
    reference.object.value = object.slot;
    reference.part = object.generation;
    return reference;
}

Result<void> NetCompareReferences::CheckName(Name name) noexcept {
    if (names_ == nullptr) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    const auto text = names_->Acquire(name);
    return text ? Result<void>::Success() : Result<void>::Failure(text.Error());
}

} // namespace rocks::net
