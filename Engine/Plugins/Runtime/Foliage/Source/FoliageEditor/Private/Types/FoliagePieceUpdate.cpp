#include "FoliagePieceUpdate.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageTypeOpener.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <FoliageTools/Actors/FoliageActorPieces.h>
#include <FoliageTools/Actors/FoliageActorProbe.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// 편집기의 패키지 집합에서 연다. 연 패키지는 집합이 쥔다.
class PackageAssetOpener final : public FoliageAssetOpener {
public:
    explicit PackageAssetOpener(EditorPackageSet& packages) noexcept : packages_(packages) {
    }

    Result<ObjectHandle> Open(const AssetId& asset, StringView path) noexcept override {
        auto package = packages_.Open(asset);
        if (!package) {
            return package;
        }

        return packages_.Registry().FindChild(packages_.Access(), package.Value(), path);
    }

private:
    EditorPackageSet& packages_;
};

} // namespace

Result<bool> UpdateFoliagePieces(World& world, EditorPackageSet& packages,
                                 editor::TransactionHistory& history,
                                 const FoliageOpenType& source) noexcept {
    using Out = Result<bool>;
    ObjectRegistry& registry = *source.registry;
    ObjectAccessScope scope(registry.OwnerAccess());
    ClassRef<Actor> actorClass;
    auto read = WithOpenFoliageType<FoliageTypeActor>(
        source, [&actorClass](const FoliageTypeActor& type) noexcept {
            actorClass = type.staticMeshOnly ? type.actorClass : ClassRef<Actor>();
            return Result<void>::Success();
        });
    if (!read || actorClass.IsNull()) {
        return read ? Out::Success(false) : Out::Failure(read.Error());
    }

    auto probe = FoliageActorProbe::Begin(world, actorClass);
    if (!probe) {
        return Out::Failure(probe.Error());
    }

    auto pieces = probe.Value().CapturePieces();
    if (!pieces) {
        return Out::Failure(pieces.Error());
    }

    PackageAssetOpener opener(packages);
    const Span<const CapturedFoliagePiece> captured = pieces.Value().View();
    auto isSame =
        HasFoliageActorPieces(registry, registry.OwnerAccess(), source.asset, captured, opener);
    if (!isSame || isSame.Value()) {
        return isSame ? Out::Success(false) : Out::Failure(isSame.Error());
    }

    const auto store = [&]() noexcept -> Result<void> {
        auto stored = StoreFoliageActorPieces(registry, registry.OwnerAccess(), source.asset,
                                              captured, opener);
        return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
    };
    auto recorded = editor::EditRecorded(history, packages, FoliagePieceUpdateTitle,
                                         Span<const ObjectHandle>(&source.asset, 1),
                                         editor::RecordedWrite::CreateLambda(store));
    return recorded ? Out::Success(true) : Out::Failure(recorded.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
