#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EntryFontFile.h"

#include "EditedFontFiles.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<SharedPtr<const EditedFontFile>>
OpenFontFaceFile(EditorPackageSet& packages, EditedFontFiles& files, ObjectHandle face) noexcept {
    using Opened = Result<SharedPtr<const EditedFontFile>>;
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    BulkDataRef source;
    {
        auto borrowed = registry.Resolve<FontFace>(access, face);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<FontFace*>::Failure(borrowed.Error());
        if (!value) {
            return Opened::Failure(value.Error());
        }

        source = value.Value()->sourceData;
    }

    const auto package = registry.GetOutermost(access, face);
    const EditorPackageInfo* const info =
        package ? packages.FindByPackage(package.Value()) : nullptr;
    return info != nullptr ? files.Open(packages, info->id, source)
                           : Opened::Failure(ErrorCode::NotFound);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
