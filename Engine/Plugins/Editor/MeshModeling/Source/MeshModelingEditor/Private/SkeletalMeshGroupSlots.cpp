#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshGroupSlots.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/MeshEditorHost.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/MeshSectionEditing.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 슬롯마다의 임포트 이름을 베낀다(이름이 없으면 빈 글).
Result<void> CopySlotNames(const SkeletalMesh& mesh, NamePool& names, Array<String>& out) noexcept {
    for (usize index = 0; index < mesh.materialSlots.Size(); ++index) {
        const MeshMaterialSlot& slot = mesh.materialSlots[index];
        String text(out.GetAllocator());
        if (!slot.importedSlotName.IsNone()) {
            auto lease = names.Acquire(slot.importedSlotName);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (auto assigned = text.TryAssign(lease.Value().View()); !assigned) {
                return assigned;
            }
        }

        if (auto added = out.TryPushBack(Move(text)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FindGroupSlots(const MeshEditorHost& host, uint32 lod, const MeshSource& source,
                            Array<uint32>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    TransactionHistory& history = host.Document().History();
    ObjectRegistry& registry = history.Registry();
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto resolved = registry.Resolve<SkeletalMesh>(history.Access(), host.Mesh());
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    auto pointer = resolved.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const SkeletalMesh& mesh = *pointer.Value();
    if (lod >= mesh.sourceLods.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<StringView> groups(allocator);
    if (auto read = ReadGroupSlotNames(source, groups); !read) {
        return read;
    }

    Array<String> slotNames(allocator);
    if (auto copied = CopySlotNames(mesh, *names, slotNames); !copied) {
        return copied;
    }

    Array<StringView> slotViews(allocator);
    for (const String& name : slotNames) {
        if (auto added = slotViews.TryPushBack(name.View()); !added) {
            return added;
        }
    }

    Array<SectionSlot> sections(allocator);
    if (auto found = ResolveSectionSlots(groups.View(), slotViews.View(), mesh.sectionInfo.View(),
                                         SkeletalMeshSectionLod(mesh, lod),
                                         mesh.sourceLods[lod].lodMaterialMap.View(), sections);
        !found) {
        return found;
    }

    for (const SectionSlot& section : sections) {
        if (auto added = out.TryPushBack(section.slot); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
