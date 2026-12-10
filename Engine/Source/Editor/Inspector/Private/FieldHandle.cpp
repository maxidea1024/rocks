#include <Inspector/FieldHandle.h>

#include "InspectorSource.h"

namespace rocks::editor {

namespace {

Result<CommandResult> NoSource() noexcept {
    return Result<CommandResult>::Failure(ErrorCode::NotFound);
}

} // namespace

bool FieldHandle::IsValid() const noexcept {
    return source_ != nullptr && source_->FieldOf(key_) != nullptr;
}

const FieldSchema* FieldHandle::Field() const noexcept {
    return source_ != nullptr ? source_->FieldOf(key_) : nullptr;
}

bool FieldHandle::IsEditable() const noexcept {
    return source_ != nullptr && source_->CanWrite(key_);
}

Result<InspectorValueState> FieldHandle::Read(FieldValue& out) const noexcept {
    if (source_ == nullptr) {
        return Result<InspectorValueState>::Failure(ErrorCode::NotFound);
    }

    return source_->ReadField(key_, out);
}

Result<CommandResult> FieldHandle::Set(const FieldValue& value) const noexcept {
    return source_ != nullptr ? source_->WriteField(key_, value) : NoSource();
}

Result<CommandResult> FieldHandle::BeginDrag() const noexcept {
    return source_ != nullptr ? source_->BeginDrag(key_) : NoSource();
}

Result<CommandResult> FieldHandle::UpdateDrag(const FieldValue& value) const noexcept {
    return source_ != nullptr ? source_->StepDrag(key_, value, false) : NoSource();
}

Result<CommandResult> FieldHandle::CommitDrag(const FieldValue& value) const noexcept {
    return source_ != nullptr ? source_->StepDrag(key_, value, true) : NoSource();
}

Result<CommandResult> FieldHandle::CancelDrag() const noexcept {
    return source_ != nullptr ? source_->CancelDrag(key_) : NoSource();
}

bool FieldHandle::IsDragging() const noexcept {
    return source_ != nullptr && source_->DragKey() == key_ && key_ != 0;
}

} // namespace rocks::editor
