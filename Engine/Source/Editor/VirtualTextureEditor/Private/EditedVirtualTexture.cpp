// 저장하지 않은 편집까지 본 가상 텍스처의 값(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditedVirtualTexture.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

namespace rocks::editor {

Result<RuntimeVirtualTextureValues> ReadEditedVirtualTexture(EditorPackageSet& packages,
                                                             AssetId texture) noexcept {
    using ValuesResult = Result<RuntimeVirtualTextureValues>;
    auto package = packages.Open(texture);
    if (!package) {
        return ValuesResult::Failure(package.Error());
    }

    const ObjectAccessContext access = packages.Access();
    ObjectAccessScope scope(access);
    auto object = packages.Registry().FindChild(access, package.Value(), StringView());
    if (!object) {
        return ValuesResult::Failure(object.Error());
    }

    auto borrowed = packages.Registry().Resolve<RuntimeVirtualTexture>(access, object.Value());
    if (!borrowed) {
        return ValuesResult::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ValuesResult::Failure(value.Error());
    }

    const RuntimeVirtualTextureValues values = value.Value()->Values();
    return CheckRuntimeVirtualTexture(values) == RuntimeVirtualTextureIssue::None
               ? ValuesResult::Success(values)
               : ValuesResult::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
