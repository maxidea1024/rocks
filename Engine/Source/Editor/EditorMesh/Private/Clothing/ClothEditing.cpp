#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothEditing.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "Paint/ClothPaintMesh.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/ClothEditSettings.generated.h>
#include <EditorMesh/ClothEditSettings.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/Clothing/ClothPaintOps.h>
#include <MeshTools/Clothing/ClothPaintTopology.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/SkeletalMeshBakePose.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClothEditFailedText =
    Loc("MeshEditor.Cloth.EditFailed", "The clothing data could not be changed.");

constexpr TextLiteral ClothCreateFailedText = Loc(
    "MeshEditor.Cloth.CreateFailed", "The clothing data could not be created from the section.");

constexpr TextLiteral ClothCopyFailedText =
    Loc("MeshEditor.Cloth.CopyFailed", "The clothing data could not be copied from the asset.");
constexpr TextLiteral ClothCopyNoneText =
    Loc("MeshEditor.Cloth.CopyNone", "The selected skeletal mesh has no clothing data.");
constexpr TextLiteral ClothBudgetText =
    Loc("MeshEditor.Cloth.LodVertexBudget",
        "This cloth LOD has {Excess} more vertices than what is budgeted on this project "
        "(current={Current}, budget={Budget})");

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

// 마스크 값을 모든 정점에서 한 번 고르게 한 것을 out에 쓴다.
Result<void> SmoothedMaskValues(Allocator& allocator, const ClothingLod& lod,
                                const ClothWeightMap& mask, float strength,
                                Array<float>& out) noexcept {
    const uint32 vertexCount = static_cast<uint32>(lod.simMesh.positions.Size());
    ClothPaintTopology topology(allocator);
    if (auto built = topology.Build(lod.simMesh.indices.View(), vertexCount); !built) {
        return built;
    }

    Array<uint32> vertices(allocator);
    if (auto reserved = vertices.TryReserve(vertexCount); !reserved) {
        return reserved;
    }

    for (uint32 vertex = 0; vertex < vertexCount; ++vertex) {
        if (auto added = vertices.TryPushBack(vertex); !added) {
            return added;
        }
    }

    if (auto reserved = out.TryReserve(mask.values.Size()); !reserved) {
        return reserved;
    }

    for (const float value : mask.values) {
        if (auto added = out.TryPushBack(value); !added) {
            return added;
        }
    }

    return SmoothClothVertices(topology, vertices.View(), strength,
                               Span<float>(out.Data(), out.Size()));
}

// 데이터 함수의 답을 바꿈 여부로 옮긴다.
Result<bool> ChangedIfOk(const Result<void>& result) noexcept {
    return result ? Result<bool>::Success(true) : Result<bool>::Failure(result.Error());
}

// 마스크 값을 values로 바꾼다. 값이 같으면 거짓이다(기록하지 않는다).
Result<bool> WriteMaskValues(SkeletalMesh& mesh, const ClothEditContext& context, uint32 cloth,
                             uint32 lod, uint32 mask, Span<const float> values) noexcept {
    // 값 수가 정점 수와 다르면 같은 값이어도 실패다(SetClothMaskValues가 검사한다).
    const ClothWeightMap* map = FindClothMask(mesh, cloth, lod, mask);
    if (map != nullptr &&
        values.Size() == mesh.clothing[cloth].lods[lod].simMesh.positions.Size() &&
        SameValues(map->values.View(), values)) {
        return Result<bool>::Success(false);
    }

    return ChangedIfOk(SetClothMaskValues(mesh, context, cloth, lod, mask, values));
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
        lod.hasColors = !source.simMesh.colors.IsEmpty();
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
                       AssetEditorWindow* window, EditorPackageSet* packages,
                       const config::ConfigContext* settings) noexcept {
    target_.Set(MeshEditorKind::Skeletal, document, commands, mesh);
    document_ = &document;
    window_ = window;
    packages_ = packages;
    settings_ = settings;
}

void ClothEditing::Reset() noexcept {
    target_.Reset();
    document_ = nullptr;
    window_ = nullptr;
    packages_ = nullptr;
    settings_ = nullptr;
}

bool ClothEditing::CanEdit() const noexcept {
    return target_.IsSet() && target_.CanEdit();
}

AssetId ClothEditing::Asset() const noexcept {
    const AssetDocument* asset = document_ != nullptr ? document_->AsAssetDocument() : nullptr;
    return asset != nullptr ? asset->GetAssetId() : AssetId{};
}

int32 ClothEditing::VertexBudget() const noexcept {
    const auto* settings =
        settings_ != nullptr ? static_cast<const ClothEditSettings*>(
                                   settings_->FindSettings(GeneratedType<ClothEditSettings>::Id()))
                             : nullptr;
    return settings != nullptr ? settings->lodVertexBudget : 0;
}

void ClothEditing::ReportBudget(Span<const MeshDiagnostic> warnings) noexcept {
    for (const MeshDiagnostic& warning : warnings) {
        if (warning.issue != MeshIssue::ClothLodVertexBudget) {
            continue;
        }

        const uint32 budget = static_cast<uint32>(warning.count);
        const uint32 excess = warning.index - budget;
        Log::Warning(LogEditorMesh,
                     "The cloth LOD has {Excess} more vertices than the project budget "
                     "(current {Current}, budget {Budget})",
                     excess, warning.index, budget);
        ShowMeshInfo(allocator_, window_,
                     ClothBudgetText.Format(
                         {{"Excess", excess}, {"Current", warning.index}, {"Budget", budget}}),
                     true);
    }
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

Result<void> ClothEditing::ReadPaintMesh(uint32 cloth, uint32 lod, uint32 mask,
                                         ClothPaintMesh& out) const noexcept {
    auto read = target_.Visit(
        false, MeshVisitor::CreateLambda([cloth, lod, mask,
                                          &out](const MeshView& view) noexcept -> Result<bool> {
            const ClothWeightMap* map = FindClothMask(*view.skeletalMesh, cloth, lod, mask);
            if (map == nullptr) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            const auto copied = out.Assign(view.skeletalMesh->clothing[cloth].lods[lod], *map);
            return copied ? Result<bool>::Success(false) : Result<bool>::Failure(copied.Error());
        }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> ClothEditing::AppendBoundSections(uint32 cloth, uint32 meshLod,
                                               Array<uint32>& out) const noexcept {
    auto read = target_.Visit(
        false, MeshVisitor::CreateLambda(
                   [cloth, meshLod, &out](const MeshView& view) noexcept -> Result<bool> {
                       const auto& lods = view.skeletalMesh->sourceLods;
                       if (meshLod >= lods.Size()) {
                           return Result<bool>::Success(false);
                       }

                       for (const SkeletalMeshClothBinding& binding : lods[meshLod].clothBindings) {
                           if (binding.dataIndex != cloth) {
                               continue;
                           }

                           if (auto added = out.TryPushBack(binding.section); !added) {
                               return Result<bool>::Failure(added.Error());
                           }
                       }

                       return Result<bool>::Success(false);
                   }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

void ClothEditing::NotifyFailed() noexcept {
    ShowMeshNotice(allocator_, window_, Text(ClothEditFailedText));
}

void ClothEditing::NotifyCopyFailed() noexcept {
    ShowMeshNotice(allocator_, window_, Text(ClothCopyFailedText));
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
        ShowMeshNotice(allocator_, window_, Text(failed));
    }

    return edited.IsOk();
}

bool ClothEditing::ReadBakePoses(uint32 lod, SkeletalMeshBakePoses& out) noexcept {
    const AssetDocument* asset = document_ != nullptr ? document_->AsAssetDocument() : nullptr;
    if (asset == nullptr || packages_ == nullptr) {
        return false;
    }

    // 클립은 읽을 때만 필요하다. 여기서 연 것은 읽은 뒤 닫는다.
    Array<AssetId> before(allocator_);
    if (auto collected = packages_->CollectOpen(before); !collected) {
        Log::Warning(LogEditorMesh, "The open packages could not be listed: {Error}",
                     ErrorCodeName(collected.Error()));
        return false;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(*packages_, opens);
    const ObjectAccessContext access = packages_->Access();
    SkeletalMeshBakePoseInput input;
    input.registry = &packages_->Registry();
    input.access = &access;
    input.mesh = target_.Mesh();
    input.asset = asset->GetAssetId();
    input.package = asset->Package();
    input.bulk = opener.BulkSource(input.asset);
    input.dependencies = &opener;
    input.lod = lod;
    AssetDiagnostic failure;
    const auto read = ReadSkeletalMeshBakePoses(input, out, &failure);
    if (!read) {
        Log::Warning(LogEditorMesh,
                     "The bake poses of the mesh could not be read: {Error} ({Code}, {Asset})",
                     ErrorCodeName(read.Error()), AssetDiagnosticName(failure.code),
                     failure.related.value);
    }

    if (auto closed = packages_->CloseTemporary(before.View()); !closed) {
        Log::Warning(LogEditorMesh,
                     "The packages opened to read the bake poses could not be closed: {Error}",
                     ErrorCodeName(closed.Error()));
    }

    return read.IsOk();
}

Optional<uint32> ClothEditing::CreateFromSection(StringView title, uint32 lod, uint32 section,
                                                 const ClothMake& make) noexcept {
    // 클립 패키지를 열 수 있으므로 메시를 빌리기 전에 읽는다. 읽지 못해도 pose를 굽지 않는
    // LOD에서는 만들 수 있다. 필요한 LOD면 만들기가 실패한다(LOD 번호가 밖일 때의 진단도 만들기가
    // 낸다).
    SkeletalMeshBakePoses poses(allocator_);
    const SkeletalMeshBakePoses* const bakePoses = ReadBakePoses(lod, poses) ? &poses : nullptr;
    uint32 made = 0;
    MeshDiagnostic failure;
    Array<MeshDiagnostic> warnings(allocator_);
    const bool created = EditWith(
        title, ClothCreateFields, ClothCreateFailedText,
        ClothChange::CreateLambda([this, &make, &made, &failure, &warnings, bakePoses](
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
            source.warnings = &warnings;
            source.bakePoses = bakePoses;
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

    for (const MeshDiagnostic& warning : warnings) {
        if (warning.issue == MeshIssue::ClothEditBakePose) {
            Log::Warning(
                LogEditorMesh,
                "LOD {Lod} removes bones without its bake pose because the skeleton of the "
                "animation differs from the mesh",
                warning.index);
        }
    }

    ReportBudget(warnings.View());
    return made;
}

Optional<uint32> ClothEditing::CreateCloth(const NewCloth& settings) noexcept {
    return CreateFromSection(
        "Create Clothing Data from Section", settings.lod, settings.section,
        ClothMake::CreateLambda([this, &settings](SkeletalMesh& mesh,
                                                  const ClothEditContext& context,
                                                  MeshDiagnostic* failure) noexcept {
            ClothFromSectionSettings source;
            source.name = settings.name;
            source.removeFromMesh = settings.removeFromMesh;
            source.physicsAsset = settings.physicsAsset;
            source.vertexBudget = VertexBudget();
            return CreateClothFromSection(mesh, context, settings.lod, settings.section, source,
                                          failure);
        }));
}

Optional<uint32> ClothEditing::CreateClothLod(const NewClothLod& settings) noexcept {
    return CreateFromSection(
        "Create Clothing LOD from Section", settings.lod, settings.section,
        ClothMake::CreateLambda([this, &settings](SkeletalMesh& mesh,
                                                  const ClothEditContext& context,
                                                  MeshDiagnostic* failure) noexcept {
            ClothLodFromSectionSettings source;
            source.dataIndex = settings.cloth;
            source.clothLod = settings.clothLod;
            source.remapMasks = settings.remapMasks;
            source.removeFromMesh = settings.removeFromMesh;
            source.vertexBudget = VertexBudget();
            return CreateClothLodFromSection(mesh, context, settings.lod, settings.section, source,
                                             failure);
        }));
}

Optional<uint32> ClothEditing::CopyClothFrom(ObjectHandle source) noexcept {
    uint32 added = 0;
    MeshDiagnostic failure;
    Array<MeshDiagnostic> warnings(allocator_);
    const bool copied = EditWith(
        "Creating clothing asset from another asset.", Span<const StringView>(ClothEditFields, 1),
        ClothCopyFailedText,
        ClothChange::CreateLambda(
            [source, &added, &failure, &warnings](
                SkeletalMesh& mesh, const ClothEditContext& context) noexcept -> Result<bool> {
                if (source == context.mesh) {
                    return Result<bool>::Failure(ErrorCode::InvalidArgument);
                }

                auto borrowed = context.registry->Resolve<SkeletalMesh>(*context.access, source);
                if (!borrowed) {
                    return Result<bool>::Failure(borrowed.Error());
                }

                auto pointer = borrowed.Value().Get();
                if (!pointer) {
                    return Result<bool>::Failure(pointer.Error());
                }

                ClothEditContext target = context;
                target.warnings = &warnings;
                auto count = rocks::CopyClothFrom(mesh, target, *pointer.Value(), &failure);
                if (!count) {
                    return Result<bool>::Failure(count.Error());
                }

                added = count.Value();
                return Result<bool>::Success(added > 0);
            }));
    if (!copied) {
        if (failure.issue != MeshIssue::None) {
            Log::Warning(LogEditorMesh,
                         "The clothing could not be copied from another mesh: {Issue} ({Index})",
                         StringView(MeshIssueName(failure.issue)), failure.index);
        }

        return {};
    }

    for (const MeshDiagnostic& warning : warnings) {
        Log::Warning(LogEditorMesh,
                     "{Count} bones of the copied clothing {Cloth} are not in this mesh; the root "
                     "bone is used instead",
                     warning.count, warning.index);
    }

    if (added == 0) {
        ShowMeshInfo(allocator_, window_, Text(ClothCopyNoneText), false);
    }

    return added;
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

bool ClothEditing::RebuildMasks(uint32 cloth) noexcept {
    MeshDiagnostic failure;
    const bool rebuilt =
        Edit("Rebuild Asset Parameter Masks", false,
             ClothChange::CreateLambda(
                 [cloth, &failure](SkeletalMesh& mesh, const ClothEditContext& context) noexcept {
                     return ChangedIfOk(RebuildClothMasks(mesh, context, cloth, &failure));
                 }));
    // 명령의 오류는 MeshEditTarget이 남긴다. 여기서는 메시 쪽 까닭이다.
    if (!rebuilt && failure.issue != MeshIssue::None) {
        Log::Warning(LogEditorMesh,
                     "The masks of clothing {Cloth} could not be rebuilt: {Issue} ({Index})", cloth,
                     StringView(MeshIssueName(failure.issue)), failure.index);
    }

    return rebuilt;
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

bool ClothEditing::CopyMaskFromVertexColor(uint32 cloth, uint32 lod, uint32 mask,
                                           ClothColorChannel channel, float scale) noexcept {
    Allocator* allocator = &allocator_;
    MeshDiagnostic failure;
    const bool done =
        Edit("Copy From Vertex Color", false,
             ClothChange::CreateLambda(
                 [allocator, cloth, lod, mask, channel, scale, &failure](
                     SkeletalMesh& mesh, const ClothEditContext& context) noexcept -> Result<bool> {
                     const ClothWeightMap* map = FindClothMask(mesh, cloth, lod, mask);
                     Array<float> before(*allocator);
                     if (map != nullptr) {
                         if (auto kept = before.TryAppend(map->values.View()); !kept) {
                             return Result<bool>::Failure(kept.Error());
                         }
                     }

                     if (auto copied = CopyClothMaskFromVertexColor(mesh, context, cloth, lod, mask,
                                                                    channel, scale, &failure);
                         !copied) {
                         return Result<bool>::Failure(copied.Error());
                     }

                     return Result<bool>::Success(!SameValues(map->values.View(), before.View()));
                 }));
    if (!done && failure.issue != MeshIssue::None) {
        Log::Warning(LogEditorMesh,
                     "The vertex colors of clothing {Cloth} LOD {Lod} could not be copied to mask "
                     "{Mask}: {Issue} ({Index})",
                     cloth, lod, mask, StringView(MeshIssueName(failure.issue)), failure.index);
    }

    return done;
}

bool ClothEditing::SmoothMask(uint32 cloth, uint32 lod, uint32 mask, float strength) noexcept {
    Allocator* allocator = &allocator_;
    return Edit("Painting Cloth Property Values", false,
                ClothChange::CreateLambda(
                    [allocator, cloth, lod, mask,
                     strength](SkeletalMesh& mesh, const ClothEditContext& context) noexcept {
                        const ClothWeightMap* map = FindClothMask(mesh, cloth, lod, mask);
                        if (map == nullptr) {
                            return Result<bool>::Failure(ErrorCode::InvalidArgument);
                        }

                        Array<float> values(*allocator);
                        if (auto smoothed = SmoothedMaskValues(
                                *allocator, mesh.clothing[cloth].lods[lod], *map, strength, values);
                            !smoothed) {
                            return Result<bool>::Failure(smoothed.Error());
                        }

                        return WriteMaskValues(mesh, context, cloth, lod, mask, values.View());
                    }));
}

bool ClothEditing::SetMaskValues(uint32 cloth, uint32 lod, uint32 mask, StringView title,
                                 Span<const float> values) noexcept {
    return Edit(title, false,
                ClothChange::CreateLambda(
                    [cloth, lod, mask, values](SkeletalMesh& mesh,
                                               const ClothEditContext& context) noexcept {
                        return WriteMaskValues(mesh, context, cloth, lod, mask, values);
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
