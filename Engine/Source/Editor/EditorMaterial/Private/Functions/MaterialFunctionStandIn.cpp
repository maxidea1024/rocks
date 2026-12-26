#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionStandIn.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/DeriveGuid.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 임시 머티리얼의 id를 만드는 값이다. 화면에 보이는 사본의 id와 달라야 함께 있을 수 있다.
constexpr StringView FunctionStandInDomain = "rocks.material-function-stand-in";

} // namespace

Result<ObjectHandle> MaterialFunctionStandIn::Refresh() noexcept {
    using Out = Result<ObjectHandle>;
    if (material_.Object().IsNull()) {
        const AssetId id{DeriveGuid(FunctionStandInDomain, sources_.asset.value, Guid{})};
        if (auto made = material_.Make(id, GeneratedType<Material>::Id()); !made) {
            return Out::Failure(made.Error());
        }
    }

    EditorPackageSet& packages = sources_.packages;
    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, sources_.applied, sources_.asset);
    const MaterialCookGatherContext gather{.registry = &packages.Registry(),
                                           .access = packages.Access(),
                                           .opener = &opener,
                                           .nodes = &sources_.catalog.Nodes()};
    if (auto filled = BuildFunctionPreviewMaterial(gather, sources_.function, material_.Object());
        !filled) {
        return Out::Failure(filled.Error());
    }

    return Out::Success(material_.Object());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
