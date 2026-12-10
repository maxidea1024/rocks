#include <Inspector/FieldHandle.h>

#include "InspectorSource.h"

namespace rocks::editor {

bool FieldHandle::IsValid() const noexcept {
    return source_ != nullptr && source_->FieldOf(key_) != nullptr;
}

const FieldSchema* FieldHandle::Field() const noexcept {
    return source_ != nullptr ? source_->FieldOf(key_) : nullptr;
}

Result<InspectorValueState> FieldHandle::Read(FieldValue& out) const noexcept {
    if (source_ == nullptr) {
        return Result<InspectorValueState>::Failure(ErrorCode::NotFound);
    }

    return source_->ReadField(key_, out);
}

} // namespace rocks::editor
