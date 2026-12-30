#include <MeshTools/MeshAssemblyBuilder.h>

#include <Core/Math/MathUtility.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>

#include "StaticMeshCookAssembly.h"

namespace rocks {

namespace {

namespace mesh_assembly_builder {

// 부품에서 읽은 슬롯 하나다. 메시를 고치는 동안 부품을 빌릴 수 없어 옮겨 둔다.
struct PartSlot {
    Name slotName;
    Name importedSlotName;
    ObjectHandle material{};
    ObjectHandle overlayMaterial{};
};

template <class Fn>
Result<void> Edit(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle mesh,
                  Fn&& fn) noexcept {
    auto borrowed = registry.ResolveForWrite<StaticMesh>(access, mesh);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? fn(*value.Value()) : Result<void>::Failure(value.Error());
}

Result<void> ReadSlots(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle part, Array<PartSlot>& out) noexcept {
    auto borrowed = registry.Resolve<StaticMesh>(access, part);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const StructRefArray<MeshMaterialSlot>& slots = value.Value()->materialSlots;
    if (auto reserved = out.TryReserve(slots.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < slots.Size(); ++index) {
        const MeshMaterialSlot& slot = slots[index];
        PartSlot copy;
        copy.slotName = slot.slotName;
        copy.importedSlotName = slot.importedSlotName;
        copy.material = slot.material.Handle();
        copy.overlayMaterial = slot.overlayMaterial.Handle();
        (void)out.TryPushBack(copy);
    }

    return Result<void>::Success();
}

// 부품의 index번 슬롯에 맞는 메시 슬롯이다. 없으면 슬롯 수다.
usize FindSlot(const StaticMesh& mesh, const PartSlot& slot, usize index,
               MeshAssemblySlotMerge merge) noexcept {
    const usize count = mesh.materialSlots.Size();
    if (merge == MeshAssemblySlotMerge::SameIndex) {
        return math::Min(index, count);
    }

    for (usize at = 0; at < count; ++at) {
        const MeshMaterialSlot& other = mesh.materialSlots[at];
        const bool same = merge == MeshAssemblySlotMerge::SameSlotName
                              ? other.slotName == slot.slotName
                              : other.material.Handle() == slot.material &&
                                    other.overlayMaterial.Handle() == slot.overlayMaterial;
        if (same) {
            return at;
        }
    }

    return count;
}

Result<void> AddSlot(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle owner, StaticMesh& mesh, const PartSlot& slot) noexcept {
    const usize index = mesh.materialSlots.Size();
    if (auto added = registry.AddElement(access, owner, mesh.materialSlots); !added) {
        return Result<void>::Failure(added.Error());
    }

    MeshMaterialSlot& created = mesh.materialSlots[index];
    created.slotName = slot.slotName;
    created.importedSlotName = slot.importedSlotName;
    if (auto set = registry.SetElementReference(access, owner, mesh.materialSlots, index,
                                                created.material, slot.material);
        !set) {
        return set;
    }

    return registry.SetElementReference(access, owner, mesh.materialSlots, index,
                                        created.overlayMaterial, slot.overlayMaterial);
}

bool SameSlots(Span<const int32> left, Span<const int32> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace mesh_assembly_builder

} // namespace

Result<int32> MeshAssemblyBuilder::AddPart(ObjectHandle part,
                                           MeshAssemblySlotMerge merge) noexcept {
    using namespace mesh_assembly_builder;
    if (part.IsNull() || part == mesh_) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = registry_.ObjectAllocator();
    Array<PartSlot> slots(allocator);
    if (auto read = ReadSlots(registry_, access_, part, slots); !read) {
        return Result<int32>::Failure(read.Error());
    }

    int32 number = 0;
    auto edited = Edit(registry_, access_, mesh_, [&](StaticMesh& mesh) noexcept -> Result<void> {
        Array<int32> mapped(allocator);
        if (auto reserved = mapped.TryReserve(slots.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < slots.Size(); ++index) {
            const usize found = FindSlot(mesh, slots[index], index, merge);
            if (found == mesh.materialSlots.Size()) {
                if (auto added = AddSlot(registry_, access_, mesh_, mesh, slots[index]); !added) {
                    return added;
                }
            }

            (void)mapped.TryPushBack(static_cast<int32>(found));
        }

        StructRefArray<MeshAssemblyPart>& parts = mesh.assembly.parts;
        for (usize index = 0; index < parts.Size(); ++index) {
            if (parts[index].staticMesh.Handle() == part &&
                SameSlots(parts[index].materialSlots.View(), mapped.View())) {
                number = static_cast<int32>(index);
                return Result<void>::Success();
            }
        }

        const usize index = parts.Size();
        if (auto added = registry_.AddElement(access_, mesh_, parts); !added) {
            return Result<void>::Failure(added.Error());
        }

        number = static_cast<int32>(index);
        parts[index].materialSlots = Move(mapped);
        return registry_.SetElementReference(access_, mesh_, parts, index, parts[index].staticMesh,
                                             part);
    });
    return edited ? Result<int32>::Success(number) : Result<int32>::Failure(edited.Error());
}

Result<void> MeshAssemblyBuilder::AddAttachment(int32 part, const Transform& transform) noexcept {
    if (!mesh_cook::IsMeshAssemblyTransformValid(transform)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return mesh_assembly_builder::Edit(
        registry_, access_, mesh_, [&](StaticMesh& mesh) noexcept -> Result<void> {
            if (part < 0 || static_cast<usize>(part) >= mesh.assembly.parts.Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            MeshAssemblyAttachment attachment(registry_.ObjectAllocator());
            attachment.part = part;
            attachment.transform = transform;
            return mesh.assembly.attachments.TryPushBack(Move(attachment));
        });
}

} // namespace rocks
