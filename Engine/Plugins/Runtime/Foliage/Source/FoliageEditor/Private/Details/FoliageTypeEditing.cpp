#include "FoliageTypeEditing.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

namespace rocks {

namespace {

void WarnFoliageTypeEdit(StringView title, const editor::CommandResult& result) noexcept {
    if (!result.IsSuccess()) {
        Log::Warning(LogFoliageEditor, "The foliage types could not be changed ({Title}): {Error}",
                     title, ErrorCodeName(result.error));
    }
}

} // namespace

FoliageTypeEditing::FoliageTypeEditing(Allocator& allocator) noexcept
    : allocator_(allocator), objects_(allocator) {
}

FoliageTypeEditing::~FoliageTypeEditing() noexcept {
    Stop();
}

Result<void> FoliageTypeEditing::Start(editor::AssetEditing& assets) noexcept {
    if (IsStarted()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto document = UniquePtr<FoliageTypeDocument>::TryMake(allocator_, allocator_,
                                                            assets.Editing(), assets.Set());
    auto documents = UniquePtr<editor::EditDocuments>::TryMake(allocator_, allocator_);
    if (!document || !documents) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto started = document.Value()->Start(); !started) {
        return started;
    }

    if (auto registered = documents.Value()->Register(*document.Value()); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    auto commands =
        UniquePtr<editor::EditCommands>::TryMake(allocator_, allocator_, *documents.Value());
    if (!commands) {
        documents.Value()->Unregister(*document.Value());
        return Result<void>::Failure(commands.Error());
    }

    assets_ = &assets;
    document_ = Move(document.Value());
    documents_ = Move(documents.Value());
    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

void FoliageTypeEditing::Stop() noexcept {
    // 명령(열린 끌기를 되돌린다), 문서 등록, 문서의 차례다.
    commands_.Reset();
    if (documents_ != nullptr) {
        documents_->Unregister(*document_);
    }

    documents_.Reset();
    document_.Reset();
    objects_.Clear();
    assets_ = nullptr;
}

Result<Array<FoliageTypeEditing::Entry>>
FoliageTypeEditing::Find(Span<const AssetId> types) const noexcept {
    using Out = Result<Array<Entry>>;
    Array<Entry> entries(allocator_);
    EditorPackageSet& packages = assets_->Set();
    ObjectAccessScope scope(packages.Access());
    for (const AssetId& type : types) {
        const auto package = packages.Open(type);
        if (!package) {
            // 팔레트의 줄이 까닭을 보인다.
            continue;
        }

        const auto object =
            packages.Registry().FindChild(packages.Access(), package.Value(), StringView());
        if (!object) {
            continue;
        }

        if (auto added = entries.TryPushBack({type, package.Value(), object.Value()}); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(Move(entries));
}

bool FoliageTypeEditing::IsShowing(Span<const Entry> entries) const noexcept {
    const Span<const Entry> shown = document_->Entries();
    bool isSame = shown.Size() == entries.Size();
    for (usize index = 0; isSame && index < shown.Size(); ++index) {
        isSame = shown[index] == entries[index];
    }

    return isSame;
}

Result<void> FoliageTypeEditing::Show(Array<Entry>&& entries) noexcept {
    Array<ObjectHandle> objects(allocator_);
    for (const Entry& entry : entries) {
        if (auto added = objects.TryPushBack(entry.object); !added) {
            return added;
        }
    }

    document_->SetEntries(Move(entries));
    objects_ = Move(objects);
    return Result<void>::Success();
}

ui::CheckState FoliageTypeEditing::FlagState(bool FoliageType::* flag) const noexcept {
    usize on = 0;
    usize off = 0;
    EditorPackageSet& packages = assets_->Set();
    for (const ObjectHandle& object : objects_) {
        auto type = packages.Registry().Resolve<FoliageType>(packages.Access(), object);
        const auto value = type ? type.Value().Get() : Result<FoliageType*>::Failure(type.Error());
        if (value) {
            ++(value.Value()->*flag ? on : off);
        }
    }

    return on == 0    ? ui::CheckState::Unchecked
           : off == 0 ? ui::CheckState::Checked
                      : ui::CheckState::Indeterminate;
}

void FoliageTypeEditing::SetFlag(StringView field, bool isOn, StringView title) noexcept {
    if (objects_.IsEmpty() || IsReadOnly()) {
        return;
    }

    EditorPackageSet& packages = assets_->Set();
    PropertyPathBuffer path;
    if (auto found =
            ParsePropertyPath(packages.Registry(), packages.Access(), objects_[0], field, path);
        !found) {
        Log::Error(LogFoliageEditor, "The foliage type has no field {Field}: {Error}", field,
                   ErrorCodeName(found.Error()));
        return;
    }

    FieldValue value(allocator_);
    value.kind = ValueKind::Bool;
    value.boolean = isOn;
    WarnFoliageTypeEdit(title, commands_->SetProperty({.document = document_->Id()}, Objects(),
                                                      path.View(), value, nullptr, title));
}

bool FoliageTypeEditing::CanUndo() const noexcept {
    return document_->History().CanUndo().allowed;
}

bool FoliageTypeEditing::CanRedo() const noexcept {
    return document_->History().CanRedo().allowed;
}

void FoliageTypeEditing::Undo() noexcept {
    WarnFoliageTypeEdit("Undo", commands_->Undo({.document = document_->Id()}));
}

void FoliageTypeEditing::Redo() noexcept {
    WarnFoliageTypeEdit("Redo", commands_->Redo({.document = document_->Id()}));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
