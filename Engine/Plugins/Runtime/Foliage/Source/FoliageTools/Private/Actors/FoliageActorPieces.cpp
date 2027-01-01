#include <FoliageTools/Actors/FoliageActorPieces.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// 연 조각이다. 재질은 조각의 차례로 이어 둔다.
struct OpenedFoliagePieces {
    Array<ObjectHandle> meshes{FoliageAllocator()};
    Array<ObjectHandle> materials{FoliageAllocator()};
};

template <class Asset>
Result<void> OpenFoliageAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const SoftObjectRef<Asset>& reference, FoliageAssetOpener& opener,
                              Array<ObjectHandle>& out) noexcept {
    ObjectHandle handle;
    if (!reference.IsNull()) {
        auto opened = opener.Open(reference.asset, reference.objectPath.View());
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        handle = opened.Value();
        if (auto typed = registry.Resolve<Asset>(access, handle); !typed) {
            return Result<void>::Failure(typed.Error());
        }
    }

    return out.TryPushBack(handle);
}

Result<OpenedFoliagePieces> OpenFoliagePieces(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              Span<const CapturedFoliagePiece> pieces,
                                              FoliageAssetOpener& opener) noexcept {
    using Out = Result<OpenedFoliagePieces>;
    OpenedFoliagePieces made;
    for (const CapturedFoliagePiece& piece : pieces) {
        if (piece.mesh.IsNull() || piece.transforms.IsEmpty()) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        if (auto opened = OpenFoliageAsset(registry, access, piece.mesh, opener, made.meshes);
            !opened) {
            return Out::Failure(opened.Error());
        }

        for (const SoftObjectRef<MaterialBase>& material : piece.materials) {
            if (auto opened = OpenFoliageAsset(registry, access, material, opener, made.materials);
                !opened) {
                return Out::Failure(opened.Error());
            }
        }
    }

    return Out::Success(Move(made));
}

bool IsSameFoliageTransform(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

bool HoldsFoliagePieces(const FoliageTypeActor& type, Span<const CapturedFoliagePiece> pieces,
                        const OpenedFoliagePieces& opened) noexcept {
    if (type.pieces.Size() != pieces.Size() ||
        type.pieceMaterials.Size() != opened.materials.Size()) {
        return false;
    }

    for (usize index = 0; index < opened.materials.Size(); ++index) {
        if (type.pieceMaterials[index] != opened.materials[index]) {
            return false;
        }
    }

    usize firstMaterial = 0;
    for (usize index = 0; index < pieces.Size(); ++index) {
        const FoliageActorPiece& kept = type.pieces[index];
        const CapturedFoliagePiece& piece = pieces[index];
        if (kept.mesh.Handle() != opened.meshes[index] || kept.firstMaterial != firstMaterial ||
            kept.materialCount != piece.materials.Size() ||
            kept.transforms.Size() != piece.transforms.Size()) {
            return false;
        }

        firstMaterial += piece.materials.Size();
        for (usize at = 0; at < piece.transforms.Size(); ++at) {
            if (!IsSameFoliageTransform(kept.transforms[at], piece.transforms[at])) {
                return false;
            }
        }
    }

    return true;
}

Result<void> WriteFoliagePieces(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle object, FoliageTypeActor& type,
                                Span<const CapturedFoliagePiece> pieces,
                                const OpenedFoliagePieces& opened) noexcept {
    if (auto cleared = registry.ClearElements(access, object, type.pieces); !cleared) {
        return cleared;
    }

    if (auto assigned =
            registry.AssignReferences(access, object, type.pieceMaterials, opened.materials.View());
        !assigned) {
        return assigned;
    }

    usize firstMaterial = 0;
    for (usize index = 0; index < pieces.Size(); ++index) {
        auto added = registry.AddElement(access, object, type.pieces);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        FoliageActorPiece& made = type.pieces[index];
        made.firstMaterial = static_cast<uint32>(firstMaterial);
        made.materialCount = static_cast<uint32>(pieces[index].materials.Size());
        firstMaterial += pieces[index].materials.Size();
        if (auto copied = made.transforms.TryAppend(pieces[index].transforms.View()); !copied) {
            return copied;
        }

        if (auto set = registry.SetElementReference(access, object, type.pieces, index, made.mesh,
                                                    opened.meshes[index]);
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<bool> HasFoliageActorPieces(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle type, Span<const CapturedFoliagePiece> pieces,
                                   FoliageAssetOpener& opener) noexcept {
    using Out = Result<bool>;
    auto opened = OpenFoliagePieces(registry, access, pieces, opener);
    if (!opened) {
        return Out::Failure(opened.Error());
    }

    auto reference = registry.Resolve<FoliageTypeActor>(access, type);
    if (!reference) {
        return Out::Failure(reference.Error());
    }

    auto borrowed = reference.Value().Get();
    return borrowed ? Out::Success(HoldsFoliagePieces(*borrowed.Value(), pieces, opened.Value()))
                    : Out::Failure(borrowed.Error());
}

Result<bool> StoreFoliageActorPieces(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle type, Span<const CapturedFoliagePiece> pieces,
                                     FoliageAssetOpener& opener) noexcept {
    using Out = Result<bool>;
    auto opened = OpenFoliagePieces(registry, access, pieces, opener);
    if (!opened) {
        return Out::Failure(opened.Error());
    }

    auto reference = registry.Resolve<FoliageTypeActor>(access, type);
    if (!reference) {
        return Out::Failure(reference.Error());
    }

    auto borrowed = reference.Value().Get();
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    FoliageTypeActor& asset = *borrowed.Value();
    if (HoldsFoliagePieces(asset, pieces, opened.Value())) {
        return Out::Success(false);
    }

    auto written = WriteFoliagePieces(registry, access, type, asset, pieces, opened.Value());
    if (!written) {
        // 반만 적힌 목록을 남기지 않는다. 비면 표시가 알린다.
        (void)registry.ClearElements(access, type, asset.pieces);
        (void)registry.AssignReferences(access, type, asset.pieceMaterials, {});
        return Out::Failure(written.Error());
    }

    return Out::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
