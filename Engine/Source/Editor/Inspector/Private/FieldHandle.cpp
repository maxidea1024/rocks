#include <Inspector/FieldHandle.h>

#include "InspectorSource.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Element.h>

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

Result<void> FieldHandle::PathMetas(Array<const FieldEditorMeta*>& out) const noexcept {
    out.Clear();
    return source_ != nullptr ? source_->PathMetasOf(key_, out)
                              : Result<void>::Failure(ErrorCode::NotFound);
}

Optional<InspectorSliderRange> FieldHandle::RowSliderRange() const noexcept {
    return source_ != nullptr ? source_->RowSliderRange(key_) : Optional<InspectorSliderRange>{};
}

bool FieldHandle::RowAcceptsAsset(AssetId asset) const noexcept {
    return source_ == nullptr || source_->RowAcceptsAsset(key_, asset);
}

ValueType FieldHandle::Type() const noexcept {
    return source_ != nullptr ? source_->TypeOf(key_) : ValueType{};
}

Result<CommandResult> FieldHandle::EditContainer(ContainerOp op) const noexcept {
    return source_ != nullptr ? source_->EditContainer(key_, op) : NoSource();
}

Result<InspectorShape> FieldHandle::Shape() const noexcept {
    if (source_ == nullptr) {
        return Result<InspectorShape>::Failure(ErrorCode::NotFound);
    }

    return source_->ShapeOf(key_);
}

Result<uint32> FieldHandle::PropertyBagCount() const noexcept {
    if (source_ == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    return source_->PropertyBagCountOf(key_);
}

Result<CommandResult> FieldHandle::SetOptional(bool set) const noexcept {
    return source_ != nullptr ? source_->SetOptional(key_, set) : NoSource();
}

Result<CommandResult> FieldHandle::SetInstancedType(TypeId type) const noexcept {
    return source_ != nullptr ? source_->SetInstancedType(key_, type) : NoSource();
}

Result<void> FieldHandle::PlatformChoices(Array<String>& out) const noexcept {
    if (source_ == nullptr) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->PlatformChoices(key_, out);
}

bool FieldHandle::CanAddPlatform() const noexcept {
    return source_ != nullptr && source_->CanAddPlatform(key_);
}

bool FieldHandle::CanRemovePlatform() const noexcept {
    return source_ != nullptr && source_->CanRemovePlatform(key_);
}

Result<CommandResult> FieldHandle::AddPlatform(StringView platform) const noexcept {
    return source_ != nullptr ? source_->AddPlatform(key_, platform) : NoSource();
}

Result<CommandResult> FieldHandle::RemovePlatform() const noexcept {
    return source_ != nullptr ? source_->RemovePlatform(key_) : NoSource();
}

Result<void> FieldHandle::StructChoices(Array<InspectorTypeChoice>& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->StructChoices(key_, out);
}

Result<void> FieldHandle::ClassChoices(Array<InspectorTypeChoice>& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->ClassChoices(key_, out);
}

Result<Text> FieldHandle::ClassName(TypeId type) const noexcept {
    if (source_ == nullptr) {
        return Result<Text>::Failure(ErrorCode::NotFound);
    }

    return source_->ClassName(key_, type);
}

Result<void> FieldHandle::ValueOptions(Array<String>& out) const noexcept {
    if (source_ == nullptr) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->ValueOptions(key_, out);
}

Result<InspectorReferenceValue> FieldHandle::ReadReference() const noexcept {
    if (source_ == nullptr) {
        return Result<InspectorReferenceValue>::Failure(ErrorCode::NotFound);
    }

    return source_->ReadReference(key_);
}

Result<CommandResult> FieldHandle::SetReference(ObjectHandle object) const noexcept {
    return source_ != nullptr ? source_->WriteReference(key_, object) : NoSource();
}

bool FieldHandle::OffersSuggestions() const noexcept {
    return source_ != nullptr && source_->SuggestionsOf(key_) != nullptr;
}

Result<void> FieldHandle::Suggestions(Array<String>& out) const noexcept {
    out.Clear();
    const FieldSchema* field = Field();
    if (field == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const FieldSuggestions* suggestions = source_->SuggestionsOf(key_);
    return suggestions != nullptr ? suggestions->List(field->id, out)
                                  : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> FieldHandle::ObjectChoices(Array<InspectorObjectChoice>& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->ObjectChoices(key_, out);
}

Result<ObjectHandle> FieldHandle::SelectedObject() const noexcept {
    if (source_ == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return source_->SelectedObject(key_);
}

Result<CommandResult> FieldHandle::SelectReferenced() const noexcept {
    if (source_ == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    return source_->SelectReferenced(key_);
}

Result<void> FieldHandle::AssetChoices(Array<InspectorAssetChoice>& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->AssetChoices(key_, out);
}

Result<AssetId> FieldHandle::SelectedAsset() const noexcept {
    if (source_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    return source_->SelectedAsset(key_);
}

Result<void> FieldHandle::BrowseToAsset() const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->BrowseToAsset(key_);
}

bool FieldHandle::PicksAssets() const noexcept {
    return source_ != nullptr && source_->PicksAssets(key_);
}

Result<AssetId> FieldHandle::AssetOfObject(ObjectHandle object,
                                           bool& representative) const noexcept {
    representative = false;
    if (source_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    return source_->AssetOfObject(key_, object, representative);
}

Result<ObjectHandle> FieldHandle::OpenAssetObject(AssetId asset) const noexcept {
    if (source_ == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return source_->OpenAssetObject(key_, asset);
}

Result<bool> FieldHandle::AcceptsAsset(AssetId asset) const noexcept {
    if (source_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    return source_->AcceptsAsset(key_, asset);
}

Result<void> FieldHandle::AssetDisplayName(AssetId asset, String& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->AssetDisplayName(key_, asset, out);
}

Result<void> FieldHandle::AssetReference(String& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->AssetReference(key_, out);
}

Result<AssetId> FieldHandle::ParseAsset(StringView text) const noexcept {
    if (source_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    return source_->ParseAsset(key_, text);
}

bool FieldHandle::CanEditAsset() const noexcept {
    return source_ != nullptr && source_->CanEditAsset(key_);
}

Result<void> FieldHandle::EditAsset() const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->EditAsset(key_);
}

InspectorAssetContext FieldHandle::AssetContext() const noexcept {
    return source_ != nullptr ? source_->AssetContext() : InspectorAssetContext{};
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

Result<void> FieldHandle::ReadEach(Array<FieldValue>& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->ReadEachField(key_, out);
}

Result<InspectorValueState> FieldHandle::ReadTarget(StringView path,
                                                    FieldValue& out) const noexcept {
    if (source_ == nullptr) {
        return Result<InspectorValueState>::Failure(ErrorCode::NotFound);
    }

    return source_->ReadTarget(key_, path, out);
}

PropertyPath FieldHandle::Path() const noexcept {
    return source_ != nullptr ? source_->PathOf(key_) : PropertyPath{};
}

Span<const ObjectHandle> FieldHandle::Targets() const noexcept {
    return source_ != nullptr ? source_->TargetsOfRow(key_) : Span<const ObjectHandle>{};
}

bool FieldHandle::HasTargetOfType(TypeId type) const noexcept {
    return source_ != nullptr && source_->HasTargetOfType(key_, type);
}

bool FieldHandle::CanEditTargets() const noexcept {
    return !Targets().IsEmpty() && source_->CanEdit();
}

Result<CommandResult>
FieldHandle::EditTargets(Span<const Guid> fields,
                         const Delegate<Result<bool>(ObjectHandle, uint32)>& apply,
                         StringView title) const noexcept {
    return source_ != nullptr ? source_->EditTargets(key_, fields, apply, title) : NoSource();
}

Result<CommandResult> FieldHandle::SetText(Span<const TextEditRequest> requests) const noexcept {
    return source_ != nullptr ? source_->WriteText(key_, requests) : NoSource();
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

Result<CommandResult> FieldHandle::SetRotationAxis(InspectorRotationAxis axis,
                                                   double degrees) const noexcept {
    return source_ != nullptr ? source_->SetRotationAxis(key_, axis, degrees) : NoSource();
}

Result<void>
FieldHandle::ReadRotationAxes(Optional<double> (&out)[InspectorRotationAxisCount]) const noexcept {
    return source_ != nullptr ? source_->ReadRotationAxes(key_, out)
                              : Result<void>::Failure(ErrorCode::NotFound);
}

Result<CommandResult> FieldHandle::BeginRotationDrag() const noexcept {
    return source_ != nullptr ? source_->BeginRotationDrag(key_) : NoSource();
}

Result<CommandResult> FieldHandle::UpdateRotationDrag(InspectorRotationAxis axis,
                                                      double degrees) const noexcept {
    return source_ != nullptr ? source_->StepRotationDrag(key_, axis, degrees, false) : NoSource();
}

Result<CommandResult> FieldHandle::CommitRotationDrag(InspectorRotationAxis axis,
                                                      double degrees) const noexcept {
    return source_ != nullptr ? source_->StepRotationDrag(key_, axis, degrees, true) : NoSource();
}

FieldHandle FieldHandle::Child(StringView member) const noexcept {
    if (source_ == nullptr) {
        return FieldHandle{};
    }

    const uint64 key = source_->MemberKey(key_, member);
    return key != 0 ? FieldHandle(*source_, key) : FieldHandle{};
}

FieldHandle FieldHandle::Parent() const noexcept {
    const uint64 key = source_ != nullptr ? source_->ParentKey(key_) : 0;
    return key != 0 ? FieldHandle(*source_, key) : FieldHandle{};
}

Result<void> FieldHandle::SetCompanion(UniquePtr<InspectorRowCompanion> companion) const noexcept {
    return source_ != nullptr ? source_->SetCompanion(key_, Move(companion))
                              : Result<void>::Failure(ErrorCode::NotFound);
}

InspectorRowCompanion* FieldHandle::Companion() const noexcept {
    return source_ != nullptr ? source_->Companion(key_) : nullptr;
}

uint32 FieldHandle::TargetCount() const noexcept {
    return source_ != nullptr ? source_->TargetCount(key_) : 0;
}

Result<void> FieldHandle::SuggestAssetPath(StringView suffix, String& folder,
                                           String& name) const noexcept {
    return source_ != nullptr ? source_->SuggestAssetPath(key_, suffix, folder, name)
                              : Result<void>::Failure(ErrorCode::NotFound);
}

Result<SharedPtr<ui::Element>> FieldHandle::MakeCell(Allocator& allocator) const noexcept {
    ui::PropertyGridItem item;
    if (source_ == nullptr || !source_->Describe(key_, item)) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    return source_->MakeValueElement(item, allocator);
}

Result<CommandResult>
FieldHandle::SetMembers(Span<const InspectorMemberValue> values) const noexcept {
    return source_ != nullptr ? source_->WriteMembers(key_, values) : NoSource();
}

Result<void> FieldHandle::VisitMember(StringView member, TypeId type,
                                      const InspectorMemberVisitor& visitor) const noexcept {
    return source_ != nullptr ? source_->VisitMember(key_, member, type, visitor)
                              : Result<void>::Failure(ErrorCode::NotFound);
}

Result<CommandResult> FieldHandle::EditMember(StringView member, TypeId type,
                                              const InspectorMemberEditor& editor,
                                              StringView title) const noexcept {
    return source_ != nullptr ? source_->EditMember(key_, member, type, editor, title) : NoSource();
}

Result<CommandResult> FieldHandle::BeginEdit(StringView title) const noexcept {
    return source_ != nullptr ? source_->BeginMemberEdit(key_, title) : NoSource();
}

Result<CommandResult> FieldHandle::EndEdit(bool keep) const noexcept {
    return source_ != nullptr ? source_->EndMemberEdit(key_, keep) : NoSource();
}

Result<TypeLease> FieldHandle::AcquireEnum() const noexcept {
    if (source_ == nullptr) {
        return Result<TypeLease>::Failure(ErrorCode::NotFound);
    }

    return source_->AcquireEnum(key_);
}

Result<Name> FieldHandle::MakeName(StringView text) const noexcept {
    if (source_ == nullptr) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    return source_->MakeName(key_, text);
}

Result<void> FieldHandle::NameText(Name name, String& out) const noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return source_->NameText(key_, name, out);
}

} // namespace rocks::editor
