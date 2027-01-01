#include "FoliageTypeCreation.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

constexpr StringView NewMeshTypeName = "NewFoliageType";
constexpr StringView NewActorTypeName = "NewActorFoliageType";

} // namespace

TypeId FoliageTypeClassOf(FoliageTypeKind kind) noexcept {
    return kind == FoliageTypeKind::Actor ? ObjectTypeIdOf<FoliageTypeActor>()
                                          : ObjectTypeIdOf<FoliageTypeStaticMesh>();
}

StringView NewFoliageTypeName(FoliageTypeKind kind) noexcept {
    return kind == FoliageTypeKind::Actor ? NewActorTypeName : NewMeshTypeName;
}

Result<AssetId> CreateFoliageType(editor::EditorAssetSession& session,
                                  const FoliageTypeCreateArgs& args) noexcept {
    EditorPackageSet& packages = session.Packages();
    ObjectHandle source;
    if (!args.mesh.IsNull()) {
        // 만드는 동안에는 다른 패키지를 열 수 없다.
        const auto package = packages.Open(args.mesh);
        const auto object = package ? packages.Registry().FindChild(packages.Access(),
                                                                    package.Value(), StringView())
                                    : Result<ObjectHandle>::Failure(package.Error());
        if (!object) {
            Log::Error(LogFoliageEditor, "'{Path}' could not open its mesh {Mesh} ({Error})",
                       args.path, args.mesh, ErrorCodeName(object.Error()));
            return Result<AssetId>::Failure(object.Error());
        }

        source = object.Value();
    }

    const auto fill = [source](const editor::AssetCreateInitArgs& made) noexcept -> Result<void> {
        if (source.IsNull()) {
            return Result<void>::Success();
        }

        ObjectRegistry& registry = made.packages.Registry();
        const ObjectAccessContext access = made.packages.Access();
        return editor::WriteObject<FoliageTypeStaticMesh>(
            registry, access, made.object, [&](FoliageTypeStaticMesh& type) noexcept {
                return registry.SetReference(access, made.object, type.mesh, source);
            });
    };
    editor::AssetOperationReport report(FoliageAllocator());
    const auto created = session.CreateAsset(args.path, FoliageTypeClassOf(args.kind),
                                             editor::AssetCreateInitializer::CreateLambda(fill),
                                             report, args.choice);
    if (!created) {
        Log::Error(LogFoliageEditor, "'{Path}' could not be created ({Error}, {Diagnostic})",
                   args.path, ErrorCodeName(created.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        return Result<AssetId>::Failure(created.Error());
    }

    return Result<AssetId>::Success(report.id);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
