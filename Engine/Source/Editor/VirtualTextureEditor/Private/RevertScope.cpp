#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RevertScope.h"

#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>

namespace rocks::editor {

bool RevertScope(TransactionHistory& history, TransactionScope& scope, StringView title) noexcept {
    const bool isReverted = CancelFailedEdit(history, scope.Id(), title);
    if (history.OpenId() != scope.Id()) {
        scope.Abandon();
    }

    return isReverted;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
