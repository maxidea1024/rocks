#include <EditorBackend/AssetEditing/EditableContent.h>

#include <EditorBackend/EditorBackendLog.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

Result<bool> MarkReadOnlyContent(EditorPackageSet& set, AssetId id) noexcept {
    const EditorPackageInfo* info = set.Find(id);
    if (info == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    if (IsEditableContentMount(set.Layout(), info->mount)) {
        return Result<bool>::Success(false);
    }

    if (info->writeProtected) {
        return Result<bool>::Success(true);
    }

    if (info->dirty) {
        Log::Warning(LogEditorBackend,
                     "The package {Id} is in read-only content and has unsaved changes that "
                     "cannot be saved",
                     id);
    }

    if (auto marked = set.MarkWriteProtected(id); !marked) {
        return Result<bool>::Failure(marked.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::editor
