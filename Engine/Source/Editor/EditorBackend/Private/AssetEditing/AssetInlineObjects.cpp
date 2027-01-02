#include "AssetInlineObjects.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetSubobjectEdits.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/InlineObjects/InlineObjectInitializers.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor::detail {

AssetInlineObjects::AssetInlineObjects(TransactionHistory& history,
                                       EditorPackageSet& packages) noexcept
    : history_(history), packages_(packages) {
}

Result<ObjectHandle> AssetInlineObjects::Create(ObjectHandle outer, Guid field, TypeId type,
                                                StringView name) noexcept {
    auto made = NewAssetSubobjectRecorded(history_, packages_, outer, type, name, {outer, field});
    if (!made) {
        return made;
    }

    return Initialize({made.Value(), outer, field}, false);
}

Result<ObjectHandle> AssetInlineObjects::Duplicate(ObjectHandle source, Guid field,
                                                   StringView name) noexcept {
    auto outer = history_.Registry().GetOuter(history_.Access(), source);
    if (!outer) {
        return outer;
    }

    auto made =
        DuplicateAssetSubobjectRecorded(history_, packages_, source, name, {outer.Value(), field});
    if (!made) {
        return made;
    }

    return Initialize({made.Value(), outer.Value(), field}, true);
}

Result<ObjectHandle> AssetInlineObjects::Initialize(const InlineObjectRemoval& created,
                                                    bool duplicated) noexcept {
    if (initializers_ == nullptr) {
        return Result<ObjectHandle>::Success(created.object);
    }

    const InlineObjectInitializerArgs args{.registry = history_.Registry(),
                                           .access = history_.Access(),
                                           .object = created.object,
                                           .duplicated = duplicated};
    auto done = initializers_->Run(args);
    if (done) {
        return Result<ObjectHandle>::Success(created.object);
    }

    if (auto removed = Destroy(Span<const InlineObjectRemoval>(&created, 1)); !removed) {
        Log::Warning(LogEditorBackend,
                     "New inline object #{Slot} could not be initialized and could not be deleted "
                     "({Error}); it stays until the edit is undone",
                     created.object.slot, ErrorCodeName(removed.Error()));
    }

    return Result<ObjectHandle>::Failure(done.Error());
}

Result<void> AssetInlineObjects::Destroy(Span<const InlineObjectRemoval> objects) noexcept {
    Array<AssetSubobjectRemoval> removals(history_.GetAllocator());
    if (auto reserved = removals.TryReserve(objects.Size()); !reserved) {
        return reserved;
    }

    for (const InlineObjectRemoval& removal : objects) {
        (void)removals.TryPushBack( // 예약했다
            {removal.object, {removal.holder, removal.field}});
    }

    return DestroyAssetSubobjectsRecorded(history_, packages_, removals.View());
}

} // namespace rocks::editor::detail
