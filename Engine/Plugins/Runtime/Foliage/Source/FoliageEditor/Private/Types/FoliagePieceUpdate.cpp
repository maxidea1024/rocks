#include "FoliagePieceUpdate.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageTypeOpener.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Foliage/FoliageAllocator.h>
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

// 다시 적을 타입 하나다.
struct StalePieces {
    ObjectHandle type;
    Array<CapturedFoliagePiece> pieces{FoliageAllocator()};
};

// source의 클래스에서 뽑는다. 에셋과 다르면 참이고 out에 담는다.
Result<bool> CaptureStalePieces(World& world, const FoliageOpenType& source,
                                FoliageAssetOpener& opener,
                                Array<CapturedFoliagePiece>& out) noexcept {
    using Out = Result<bool>;
    ObjectRegistry& registry = *source.registry;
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

    out = Move(pieces.Value());
    const auto isSame =
        HasFoliageActorPieces(registry, registry.OwnerAccess(), source.asset,
                              static_cast<const Array<CapturedFoliagePiece>&>(out).View(), opener);
    return isSame ? Out::Success(!isSame.Value()) : Out::Failure(isSame.Error());
}

} // namespace

Result<bool> AreFoliagePiecesStale(World& world, EditorPackageSet& packages,
                                   const FoliageOpenType& source) noexcept {
    ObjectAccessScope scope(source.registry->OwnerAccess());
    PackageAssetOpener opener(packages);
    Array<CapturedFoliagePiece> pieces(FoliageAllocator());
    return CaptureStalePieces(world, source, opener, pieces);
}

Result<usize> UpdateFoliagePieces(World& world, EditorPackageSet& packages,
                                  editor::TransactionHistory& history,
                                  Span<const FoliageOpenType> sources) noexcept {
    using Out = Result<usize>;
    ObjectRegistry& registry = packages.Registry();
    ObjectAccessScope scope(registry.OwnerAccess());
    PackageAssetOpener opener(packages);
    Array<StalePieces> stale(FoliageAllocator());
    Array<ObjectHandle> types(FoliageAllocator());
    for (const FoliageOpenType& source : sources) {
        StalePieces found{.type = source.asset};
        const auto isStale = CaptureStalePieces(world, source, opener, found.pieces);
        if (!isStale) {
            return Out::Failure(isStale.Error());
        }

        if (!isStale.Value()) {
            continue;
        }

        auto kept = types.TryPushBack(found.type);
        kept = kept ? stale.TryPushBack(Move(found)) : Move(kept);
        if (!kept) {
            return Out::Failure(kept.Error());
        }
    }

    if (stale.IsEmpty()) {
        return Out::Success(0);
    }

    const auto store = [&]() noexcept -> Result<void> {
        for (const StalePieces& each : stale) {
            const auto stored = StoreFoliageActorPieces(registry, registry.OwnerAccess(), each.type,
                                                        each.pieces.View(), opener);
            if (!stored) {
                return Result<void>::Failure(stored.Error());
            }
        }

        return Result<void>::Success();
    };
    const auto recorded =
        editor::EditRecorded(history, packages, FoliagePieceUpdateTitle,
                             static_cast<const Array<ObjectHandle>&>(types).View(),
                             editor::RecordedWrite::CreateLambda(store));
    return recorded ? Out::Success(stale.Size()) : Out::Failure(recorded.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
