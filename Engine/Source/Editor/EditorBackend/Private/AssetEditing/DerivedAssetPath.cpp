#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/DerivedAssetPath.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks::editor {

Result<void> SuggestDerivedAssetPath(EditorAssetSession& session, AssetId source, StringView suffix,
                                     String& folder, String& name) noexcept {
    auto entry = session.Service().Index().FindById(source);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    Allocator& allocator = folder.GetAllocator();
    auto path = ParseLogicalPath(allocator, entry.Value()->path.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    const bool isEditable =
        IsEditableContentMount(session.Layout(), session.Layout().MountOf(path.Value()));
    String wanted(allocator);
    Result<void> built = folder.TryAssign(isEditable ? path.Value().Directory() : GameMount);
    for (const StringView part : {folder.View(), StringView("/"), path.Value().Name(), suffix}) {
        if (built) {
            built = wanted.TryAppend(part);
        }
    }

    if (!built) {
        return built;
    }

    String free(allocator);
    AssetOperationReport report(allocator);
    if (auto found = session.FindFreePath(wanted.View(), {}, free, report); !found) {
        return found;
    }

    auto chosen = ParseLogicalPath(allocator, free.View());
    return chosen ? name.TryAssign(chosen.Value().Name()) : Result<void>::Failure(chosen.Error());
}

} // namespace rocks::editor
