#include "FontFaceSource.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<BulkDataRef> ReadFontFaceSource(const EditDocument& document, ObjectHandle face) noexcept {
    const TransactionHistory& history = document.History();
    auto borrowed = history.Registry().Resolve<FontFace>(history.Access(), face);
    auto asset = borrowed ? borrowed.Value().Get() : Result<FontFace*>::Failure(borrowed.Error());
    return asset ? Result<BulkDataRef>::Success(asset.Value()->sourceData)
                 : Result<BulkDataRef>::Failure(asset.Error());
}

} // namespace rocks::editor
