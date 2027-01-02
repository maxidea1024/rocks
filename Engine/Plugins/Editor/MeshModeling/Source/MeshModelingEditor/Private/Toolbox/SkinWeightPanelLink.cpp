#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkinWeightPanelLink.h"

#include "../MeshModelingEditorLog.h"
#include "../SkeletalMeshModeling.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/MeshEditorHost.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::editor {

SkinWeightPanelLink::SkinWeightPanelLink(Allocator& allocator,
                                         SharedPtr<SkeletalMeshModelingLink> link) noexcept
    : allocator_(allocator), link_(Move(link)) {
}

SkinWeightPanelLink::~SkinWeightPanelLink() noexcept = default;
SkinWeightPanelLink::SkinWeightPanelLink(const SkinWeightPanelLink&) noexcept = default;

ObjectHandle SkinWeightPanelLink::SettingsHandle() const noexcept {
    return link_->modeling == nullptr ? ObjectHandle{}
                                      : link_->modeling->Editing().Session().Settings();
}

EditSkinWeightsToolSettings* SkinWeightPanelLink::Settings() const noexcept {
    if (link_->modeling == nullptr) {
        return nullptr;
    }

    ObjectRegistry& objects = link_->modeling->Host().Document().History().Registry();
    auto borrowed =
        objects.Resolve<EditSkinWeightsToolSettings>(objects.OwnerAccess(), SettingsHandle());
    auto settings = borrowed ? borrowed.Value().Get()
                             : Result<EditSkinWeightsToolSettings*>::Failure(borrowed.Error());
    return settings ? settings.Value() : nullptr;
}

EditSkinWeightsActions* SkinWeightPanelLink::Actions() const noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    return settings == nullptr ? nullptr : settings->actions;
}

void SkinWeightPanelLink::SetEnum(StringView field, TypeId type, uint64 value) const noexcept {
    FieldValue chosen(allocator_);
    chosen.kind = ValueKind::Enum;
    chosen.signedInteger = static_cast<int64>(value);
    chosen.type = type;
    Set(field, chosen);
}

void SkinWeightPanelLink::SetNumber(StringView field, double value) const noexcept {
    FieldValue number(allocator_);
    number.kind = ValueKind::Float32;
    number.float32 = static_cast<float>(value);
    Set(field, number);
}

void SkinWeightPanelLink::SetInteger(StringView field, int64 value) const noexcept {
    FieldValue number(allocator_);
    number.kind = ValueKind::Int32;
    number.signedInteger = value;
    Set(field, number);
}

void SkinWeightPanelLink::Set(StringView field, const FieldValue& value) const noexcept {
    if (Settings() == nullptr) {
        return;
    }

    MeshEditorHost& host = link_->modeling->Host();
    const TransactionHistory& history = host.Document().History();
    const ObjectHandle targets[] = {SettingsHandle()};
    PropertyPathBuffer path;
    if (auto parsed =
            ParsePropertyPath(history.Registry(), history.Access(), targets[0], field, path);
        !parsed) {
        Log::Warning(LogMeshModelingEditor, "The tool setting {Field} was not found: {Error}",
                     field, ErrorCodeName(parsed.Error()));
        return;
    }

    const CommandResult result = host.Commands().SetProperty({.document = host.Document().Id()},
                                                             targets, path.View(), value);
    if (!result.IsSuccess()) {
        Log::Warning(LogMeshModelingEditor,
                     "The tool setting {Field} was not changed: {Status} ({Error})", field,
                     CommandStatusName(result.status), ErrorCodeName(result.error));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
