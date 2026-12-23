#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothEditing.h"

#include "../EditorMeshLog.h"
#include "ClothNotice.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClothEditFailedText =
    Loc("MeshEditor.Cloth.EditFailed", "The clothing data could not be changed.");

constexpr TextLiteral ClothCreateFailedText = Loc(
    "MeshEditor.Cloth.CreateFailed", "The clothing data could not be created from the section.");

// 고치는 필드다. 천 묶음은 LOD(sourceLods)에도 있다.
constexpr StringView ClothEditFields[] = {"clothing", "sourceLods"};
// 만들기가 고치는 필드다. 메시에서 뺄 섹션은 섹션 정보에 적는다.
constexpr StringView ClothCreateFields[] = {"clothing", "sectionInfo"};

ClothingLod* FindClothLod(SkeletalMesh& mesh, uint32 cloth, uint32 lod) noexcept {
    if (cloth >= mesh.clothing.Size() || lod >= mesh.clothing[cloth].lods.Size()) {
        return nullptr;
    }

    return &mesh.clothing[cloth].lods[lod];
}

const ClothWeightMap* FindClothMask(SkeletalMesh& mesh, uint32 cloth, uint32 lod,
                                    uint32 mask) noexcept {
    const ClothingLod* data = FindClothLod(mesh, cloth, lod);
    return data != nullptr && mask < data->weightMaps.Size() ? &data->weightMaps[mask] : nullptr;
}

bool SameValues(Span<const float> a, Span<const float> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

// 데이터 함수의 답을 바꿈 여부로 옮긴다.
Result<bool> ChangedIfOk(const Result<void>& result) noexcept {
    return result ? Result<bool>::Success(true) : Result<bool>::Failure(result.Error());
}

Result<void> CopyCloth(Allocator& allocator, const ClothingData& data,
                       Array<ClothSnapshot::Cloth>& out) noexcept {
    ClothSnapshot::Cloth cloth(allocator);
    cloth.name = data.name;
    for (const ClothingLod& source : data.lods) {
        ClothSnapshot::Lod lod(allocator);
        lod.deformer = {.useMultipleInfluences = source.useMultipleInfluences,
                        .skinningKernelRadius = source.skinningKernelRadius,
                        .smoothTransition = source.smoothTransition};
        for (const ClothWeightMap& mask : source.weightMaps) {
            if (auto added = lod.masks.TryPushBack(
                    {.name = mask.name, .target = mask.target, .enabled = mask.enabled});
                !added) {
                return added;
            }
        }

        if (auto added = cloth.lods.TryPushBack(Move(lod)); !added) {
            return added;
        }
    }

    return out.TryPushBack(Move(cloth));
}

} // namespace

ClothEditing::ClothEditing(Allocator& allocator) noexcept : allocator_(allocator) {
}

void ClothEditing::Set(EditDocument& document, EditCommands& commands, ObjectHandle mesh,
                       AssetEditorWindow* window) noexcept {
    target_.Set(MeshEditorKind::Skeletal, document, commands, mesh);
    document_ = &document;
    window_ = window;
}

void ClothEditing::Reset() noexcept {
    target_.Reset();
    document_ = nullptr;
    window_ = nullptr;
}

bool ClothEditing::CanEdit() const noexcept {
    return target_.IsSet() && target_.CanEdit();
}

NamePool* ClothEditing::Names() const noexcept {
    return document_ != nullptr ? document_->History().Registry().Names() : nullptr;
}

Result<void> ClothEditing::Read(ClothSnapshot& out) const noexcept {
    Allocator* allocator = &allocator_;
    auto read = target_.Visit(
        false,
        MeshVisitor::CreateLambda([allocator, &out](const MeshView& view) noexcept -> Result<bool> {
            for (usize cloth = 0; cloth < view.skeletalMesh->clothing.Size(); ++cloth) {
                if (auto copied =
                        CopyCloth(*allocator, view.skeletalMesh->clothing[cloth], out.cloths);
                    !copied) {
                    return Result<bool>::Failure(copied.Error());
                }
            }

            return Result<bool>::Success(false);
        }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

bool ClothEditing::Edit(StringView title, bool bindings, const ClothChange& change) noexcept {
    return EditWith(title, Span<const StringView>(ClothEditFields, bindings ? 2 : 1),
                    ClothEditFailedText, change);
}

bool ClothEditing::EditWith(StringView title, Span<const StringView> fields,
                            const TextLiteral& failed, const ClothChange& change) noexcept {
    if (document_ == nullptr) {
        return false;
    }

    ClothEditContext context;
    context.registry = &document_->History().Registry();
    context.access = &document_->History().Access();
    context.mesh = target_.Mesh();
    context.names = context.registry->Names();
    const auto edited =
        target_.Edit(fields, title,
                     MeshVisitor::CreateLambda([&context, &change](const MeshView& view) noexcept {
                         return change.Execute(*view.skeletalMesh, context);
                     }));
    // 로그는 MeshEditTarget이 남긴다.
    if (!edited) {
        ShowClothNotice(allocator_, window_, Text(failed));
    }

    return edited.IsOk();
}

Optional<uint32> ClothEditing::CreateFromSection(StringView title, uint32 lod, uint32 section,
                                                 const ClothMake& make) noexcept {
    uint32 made = 0;
    MeshDiagnostic failure;
    const bool created = EditWith(
        title, ClothCreateFields, ClothCreateFailedText,
        ClothChange::CreateLambda([this, &make, &made, &failure](
                                      SkeletalMesh& mesh,
                                      const ClothEditContext& context) noexcept -> Result<bool> {
            const AssetDocument* asset = document_->AsAssetDocument();
            if (asset == nullptr) {
                return Result<bool>::Failure(ErrorCode::NotReady);
            }

            auto package = context.registry->Resolve<Package>(*context.access, asset->Package());
            if (!package) {
                return Result<bool>::Failure(package.Error());
            }

            auto pointer = package.Value().Get();
            if (!pointer) {
                return Result<bool>::Failure(pointer.Error());
            }

            ClothEditContext source = context;
            source.package = pointer.Value();
            auto index = make.Execute(mesh, source, &failure);
            if (!index) {
                return Result<bool>::Failure(index.Error());
            }

            made = index.Value();
            return Result<bool>::Success(true);
        }));
    if (!created) {
        // 명령의 오류는 MeshEditTarget이 남긴다. 여기서는 섹션과 메시 쪽 까닭이다.
        Log::Warning(LogEditorMesh,
                     "The clothing could not be made from section {Section} of LOD {Lod}: {Issue} "
                     "({Index})",
                     section, lod, StringView(MeshIssueName(failure.issue)), failure.index);
        return {};
    }

    return made;
}

Optional<uint32> ClothEditing::CreateCloth(const NewCloth& settings) noexcept {
    return CreateFromSection(
        "Create Clothing Data from Section", settings.lod, settings.section,
        ClothMake::CreateLambda([&settings](SkeletalMesh& mesh, const ClothEditContext& context,
                                            MeshDiagnostic* failure) noexcept {
            ClothFromSectionSettings source;
            source.name = settings.name;
            source.removeFromMesh = settings.removeFromMesh;
            source.physicsAsset = settings.physicsAsset;
            return CreateClothFromSection(mesh, context, settings.lod, settings.section, source,
                                          failure);
        }));
}

Optional<uint32> ClothEditing::CreateClothLod(const NewClothLod& settings) noexcept {
    return CreateFromSection(
        "Create Clothing LOD from Section", settings.lod, settings.section,
        ClothMake::CreateLambda([&settings](SkeletalMesh& mesh, const ClothEditContext& context,
                                            MeshDiagnostic* failure) noexcept {
            return CreateClothLodFromSection(mesh, context, settings.lod, settings.section,
                                             settings.cloth, settings.clothLod,
                                             settings.removeFromMesh, 0, failure);
        }));
}

bool ClothEditing::DeleteCloth(uint32 cloth) noexcept {
    return Edit("Delete Clothing Data.", true,
                ClothChange::CreateLambda(
                    [cloth](SkeletalMesh& mesh, const ClothEditContext& context) noexcept {
                        return ChangedIfOk(rocks::DeleteCloth(mesh, context, cloth));
                    }));
}

bool ClothEditing::RenameCloth(uint32 cloth, StringView name) noexcept {
    return Edit("Rename Clothing Data.", false,
                ClothChange::CreateLambda(
                    [cloth, name](SkeletalMesh& mesh,
                                  const ClothEditContext& context) noexcept -> Result<bool> {
                        const Name before =
                            cloth < mesh.clothing.Size() ? mesh.clothing[cloth].name : Name{};
                        auto renamed = rocks::RenameCloth(mesh, context, cloth, name);
                        return renamed ? Result<bool>::Success(renamed.Value() != before)
                                       : Result<bool>::Failure(renamed.Error());
                    }));
}

bool ClothEditing::DeleteLastLod(uint32 cloth) noexcept {
    return Edit("Delete the last Clothing Data LOD.", true,
                ClothChange::CreateLambda(
                    [cloth](SkeletalMesh& mesh, const ClothEditContext& context) noexcept {
                        return ChangedIfOk(DeleteLastClothLod(mesh, context, cloth));
                    }));
}

Optional<uint32> ClothEditing::AddMask(uint32 cloth, uint32 lod) noexcept {
    uint32 mask = 0;
    const bool added =
        Edit("Add a Mask", false,
             ClothChange::CreateLambda(
                 [cloth, lod, &mask](SkeletalMesh& mesh,
                                     const ClothEditContext& context) noexcept -> Result<bool> {
                     auto made = AddClothMask(mesh, context, cloth, lod);
                     if (!made) {
                         return Result<bool>::Failure(made.Error());
                     }

                     mask = made.Value();
                     return Result<bool>::Success(true);
                 }));
    return added ? Optional<uint32>(mask) : Optional<uint32>{};
}

bool ClothEditing::DeleteMask(uint32 cloth, uint32 lod, uint32 mask) noexcept {
    return Edit(
        "Delete clothing parameter mask.", false,
        ClothChange::CreateLambda(
            [cloth, lod, mask](SkeletalMesh& mesh, const ClothEditContext& context) noexcept {
                return ChangedIfOk(DeleteClothMask(mesh, context, cloth, lod, mask));
            }));
}

bool ClothEditing::RenameMask(uint32 cloth, uint32 lod, uint32 mask, StringView name) noexcept {
    return Edit(
        "Rename Mask", false,
        ClothChange::CreateLambda([cloth, lod, mask,
                                   name](SkeletalMesh& mesh,
                                         const ClothEditContext& context) noexcept -> Result<bool> {
            const ClothWeightMap* map = FindClothMask(mesh, cloth, lod, mask);
            const Name before = map != nullptr ? map->name : Name{};
            if (auto renamed = RenameClothMask(mesh, context, cloth, lod, mask, name); !renamed) {
                return Result<bool>::Failure(renamed.Error());
            }

            return Result<bool>::Success(map->name != before);
        }));
}

bool ClothEditing::SetMaskTarget(uint32 cloth, uint32 lod, uint32 mask,
                                 ClothWeightTarget target) noexcept {
    return Edit("Set clothing parameter mask target.", false,
                ClothChange::CreateLambda([cloth, lod, mask,
                                           target](SkeletalMesh& mesh,
                                                   const ClothEditContext& context) noexcept {
                    const ClothWeightMap* map = FindClothMask(mesh, cloth, lod, mask);
                    if (map != nullptr && map->target == target) {
                        return Result<bool>::Success(false);
                    }

                    return ChangedIfOk(SetClothMaskTarget(mesh, context, cloth, lod, mask, target));
                }));
}

bool ClothEditing::SetMaskEnabled(uint32 cloth, uint32 lod, uint32 mask, bool enabled) noexcept {
    return Edit("Enable Mask", false,
                ClothChange::CreateLambda(
                    [cloth, lod, mask, enabled](SkeletalMesh& mesh,
                                                const ClothEditContext& context) noexcept {
                        const ClothWeightMap* map = FindClothMask(mesh, cloth, lod, mask);
                        if (map != nullptr && map->enabled == enabled) {
                            return Result<bool>::Success(false);
                        }

                        return ChangedIfOk(
                            SetClothMaskEnabled(mesh, context, cloth, lod, mask, enabled));
                    }));
}

bool ClothEditing::CopyMask(uint32 cloth, uint32 lod, uint32 from, uint32 to) noexcept {
    return Edit(
        "Copy Mask.", false,
        ClothChange::CreateLambda(
            [cloth, lod, from, to](SkeletalMesh& mesh, const ClothEditContext& context) noexcept {
                const ClothWeightMap* source = FindClothMask(mesh, cloth, lod, from);
                const ClothWeightMap* target = FindClothMask(mesh, cloth, lod, to);
                if (source != nullptr && target != nullptr &&
                    SameValues(source->values.View(), target->values.View())) {
                    return Result<bool>::Success(false);
                }

                return ChangedIfOk(CopyClothMask(mesh, context, cloth, lod, from, to));
            }));
}

bool ClothEditing::SetDeformer(uint32 cloth, uint32 lod,
                               const ClothSnapshot::Deformer& deformer) noexcept {
    return Edit("Set Mesh Proxy Deformer", false,
                ClothChange::CreateLambda(
                    [cloth, lod, deformer](SkeletalMesh& mesh, const ClothEditContext&) noexcept {
                        ClothingLod* data = FindClothLod(mesh, cloth, lod);
                        if (data == nullptr) {
                            return Result<bool>::Failure(ErrorCode::InvalidArgument);
                        }

                        const ClothSnapshot::Deformer before{
                            .useMultipleInfluences = data->useMultipleInfluences,
                            .skinningKernelRadius = data->skinningKernelRadius,
                            .smoothTransition = data->smoothTransition};
                        data->useMultipleInfluences = deformer.useMultipleInfluences;
                        data->skinningKernelRadius = deformer.skinningKernelRadius;
                        data->smoothTransition = deformer.smoothTransition;
                        return Result<bool>::Success(!(before == deformer));
                    }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
