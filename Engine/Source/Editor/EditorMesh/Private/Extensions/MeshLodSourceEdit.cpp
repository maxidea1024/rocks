#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshLodSourceEdit.h"

#include "../EditorMeshLog.h"
#include "../MeshEditTarget.h"
#include "../MeshFileImport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/Import/SkeletalMeshLodImport.h>
#include <MeshTools/MeshSectionEditing.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr StringView ApplyTitle = "Apply Mesh";

// LOD lod의 원본 값이다(없으면 null). 객체가 바뀌기 전까지 유효하다.
Result<const MeshSourceData*> FindLodSource(const MeshEditTarget& target, uint32 lod) noexcept {
    const MeshSourceData* data = nullptr;
    auto found = target.Visit(
        false, MeshVisitor::CreateLambda([lod, &data](const MeshView& view) noexcept {
            if (view.skeletalMesh != nullptr && lod < view.skeletalMesh->sourceLods.Size() &&
                view.skeletalMesh->sourceLods[lod].hasSource) {
                data = &view.skeletalMesh->sourceLods[lod].source;
            }

            return Result<bool>::Success(false);
        }));
    return found ? Result<const MeshSourceData*>::Success(data)
                 : Result<const MeshSourceData*>::Failure(found.Error());
}

// 파일로 넣은 morph 가운데 source에 남은 것을 kept에 담는다. 나머지의 파일 기록은 지운다.
Result<void> CollectKeptMorphs(const MeshEditTarget& target, NamePool& names, uint32 lod,
                               const MeshSource& source, Array<Name>& kept) noexcept {
    auto read = target.Visit(
        false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
            String attribute(kept.GetAllocator());
            for (const SkeletalMeshMorphFile& file :
                 view.skeletalMesh->sourceLods[lod].morphFiles) {
                auto lease = names.Acquire(file.morph);
                if (!lease) {
                    return Result<bool>::Failure(lease.Error());
                }

                if (!attribute.TryAssign(MeshAttributeName::MorphPrefix) ||
                    !attribute.TryAppend(lease.Value().View())) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }

                if (source.FindAttribute(MeshElement::Vertex, attribute.View()) ==
                    MeshNoAttribute) {
                    continue;
                }

                if (auto added = kept.TryPushBack(file.morph); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }

            return Result<bool>::Success(false);
        }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> Write(MeshEditTarget& target, EditDocument& document, EditorAssetSession& assets,
                   uint32 lod, const MeshSource& source) noexcept {
    TransactionHistory& history = document.History();
    ObjectRegistry& registry = history.Registry();
    AssetDocument* const asset = document.AsAssetDocument();
    NamePool* const names = registry.Names();
    if (asset == nullptr || names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = history.GetAllocator();
    MeshSource previous(allocator);
    bool hasPrevious = false;
    Array<String> previousNames(allocator);
    if (auto read = ReadMeshLod(target, lod, PreviousSourceUse::Required, previous, hasPrevious,
                                previousNames);
        !read) {
        return read;
    }

    if (!hasPrevious) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<StringView> previousGroups(allocator);
    Array<StringView> groups(allocator);
    Array<Name> kept(allocator);
    auto done = ViewNames(previousNames.View(), previousGroups);
    if (done) {
        done = ReadGroupSlotNames(source, groups);
    }

    if (done) {
        done = CollectKeptMorphs(target, *names, lod, source, kept);
    }

    if (!done) {
        return done;
    }

    // 메시가 가질 값이므로 객체 저장소에서 만든다.
    Allocator& objects = registry.ObjectAllocator();
    MeshLodImportInput input{.source = MeshSourceData(objects),
                             .groups = groups.View(),
                             .previousGroups = previousGroups.View(),
                             .file = MeshLodImportFile(objects),
                             .keptMorphs = kept.View()};
    EditorPackageSet& packages = assets.Packages();
    const AssetId id = asset->GetAssetId();
    if (auto staged = StageMeshSource(packages, id, source, *names, input.source); !staged) {
        return staged;
    }

    MeshSourceData refs(allocator);
    if (auto copied = CopyMeshSourceRefs(input.source, refs); !copied) {
        UnstageMeshSource(packages, id, input.source);
        return copied;
    }

    const ObjectHandle mesh = target.Mesh();
    const MeshLodImportContext context{registry, history.Access(), mesh, *names};
    Array<LostClothBinding> lost(allocator);
    const auto apply = MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
        auto edited =
            EditSkeletalMeshLodSource(*view.skeletalMesh, context, lod, Move(input), lost);
        return edited ? Result<bool>::Success(true) : Result<bool>::Failure(edited.Error());
    });
    bool reverted = false;
    done = EditInsideTransaction(history, packages, ApplyTitle, Span<const ObjectHandle>(&mesh, 1),
                                 RecordedWrite::CreateLambda([&target, &apply]() noexcept {
                                     auto visited = target.Visit(true, apply);
                                     return visited ? Result<void>::Success()
                                                    : Result<void>::Failure(visited.Error());
                                 }),
                                 &reverted);
    if (!done) {
        // 되돌리지 못했으면 메시가 새 원본을 가리킬 수 있으므로 bulk를 남긴다.
        if (reverted) {
            UnstageMeshSource(packages, id, refs);
        }

        return done;
    }

    WarnUnboundCloths(allocator, target, *names, lost.View());
    return Result<void>::Success();
}

} // namespace

bool CanEditLodSource(const MeshEditTarget& target, uint32 lod) noexcept {
    if (!target.CanEdit()) {
        return false;
    }

    auto found = FindLodSource(target, lod);
    return found && found.Value() != nullptr;
}

uint32 CountSourceLods(const MeshEditTarget& target) noexcept {
    uint32 count = 0;
    auto read =
        target.Visit(false, MeshVisitor::CreateLambda([&count](const MeshView& view) noexcept {
                         if (view.skeletalMesh != nullptr) {
                             count = static_cast<uint32>(view.skeletalMesh->sourceLods.Size());
                         }

                         return Result<bool>::Success(false);
                     }));
    return read ? count : 0;
}

Result<void> ReadLodSource(const MeshEditTarget& target, uint32 lod, MeshSource& source) noexcept {
    // 원본 열기는 Borrow 밖이다(패키지 읽기가 같은 Registry를 쓴다).
    auto found = FindLodSource(target, lod);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    return found.Value() != nullptr ? target.LoadSource(*found.Value(), source)
                                    : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> WriteLodSource(MeshEditTarget& target, EditDocument& document,
                            EditorAssetSession& assets, uint32 lod,
                            const MeshSource& source) noexcept {
    auto done = target.CanEdit() ? Write(target, document, assets, lod, source)
                                 : Result<void>::Failure(ErrorCode::PermissionDenied);
    if (!done) {
        Log::Error(LogEditorMesh, "The edited mesh could not be written to LOD {Lod} ({Error})",
                   lod, ErrorCodeName(done.Error()));
    }

    return done;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
