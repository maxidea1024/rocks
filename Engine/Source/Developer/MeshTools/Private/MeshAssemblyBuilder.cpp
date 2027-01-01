#include <MeshTools/MeshAssemblyBuilder.h>

#include <Core/Math/MathUtility.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>

#include "MeshAssemblyPlacement.h"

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

// 메시가 스킨 메시인지다. 오류: 메시가 아니면 TypeMismatch, 객체 접근 오류.
Result<bool> IsSkeletal(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle mesh) noexcept {
    auto type = registry.AcquireType(access, mesh);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    const bool skeletal = type.Value().Id() == TypeIdOf<SkeletalMesh>();
    return skeletal || type.Value().Id() == TypeIdOf<StaticMesh>()
               ? Result<bool>::Success(skeletal)
               : Result<bool>::Failure(ErrorCode::TypeMismatch);
}

template <class T, class Fn>
Result<void> EditAs(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle mesh,
                    Fn&& fn) noexcept {
    auto borrowed = registry.ResolveForWrite<T>(access, mesh);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? fn(*value.Value()) : Result<void>::Failure(value.Error());
}

// 메시를 쓰려고 빌려 fn(StaticMesh&)나 fn(SkeletalMesh&)를 부른다.
template <class Fn>
Result<void> Edit(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle mesh,
                  bool skeletal, Fn&& fn) noexcept {
    return skeletal ? EditAs<SkeletalMesh>(registry, access, mesh, fn)
                    : EditAs<StaticMesh>(registry, access, mesh, fn);
}

template <class T>
Result<void> ReadSlotsAs(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle part, Array<PartSlot>& out) noexcept {
    auto borrowed = registry.Resolve<T>(access, part);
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
usize FindSlot(const StructRefArray<MeshMaterialSlot>& slots, const PartSlot& slot, usize index,
               MeshAssemblySlotMerge merge) noexcept {
    const usize count = slots.Size();
    if (merge == MeshAssemblySlotMerge::SameIndex) {
        return math::Min(index, count);
    }

    for (usize at = 0; at < count; ++at) {
        const MeshMaterialSlot& other = slots[at];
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
                     ObjectHandle owner, StructRefArray<MeshMaterialSlot>& slots,
                     const PartSlot& slot) noexcept {
    const usize index = slots.Size();
    if (auto added = registry.AddElement(access, owner, slots); !added) {
        return Result<void>::Failure(added.Error());
    }

    MeshMaterialSlot& created = slots[index];
    created.slotName = slot.slotName;
    created.importedSlotName = slot.importedSlotName;
    if (auto set = registry.SetElementReference(access, owner, slots, index, created.material,
                                                slot.material);
        !set) {
        return set;
    }

    return registry.SetElementReference(access, owner, slots, index, created.overlayMaterial,
                                        slot.overlayMaterial);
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

// 붙임을 더한다. 오류: 없는 부품 번호 NotFound, 할당 실패.
Result<void> Attach(MeshAssemblyAttachment&& attachment, MeshAssembly& assembly) noexcept {
    if (attachment.part < 0 || static_cast<usize>(attachment.part) >= assembly.parts.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return assembly.attachments.TryPushBack(Move(attachment));
}

} // namespace mesh_assembly_builder

} // namespace

Result<int32> MeshAssemblyBuilder::AddPart(ObjectHandle part,
                                           MeshAssemblySlotMerge merge) noexcept {
    using namespace mesh_assembly_builder;
    if (part.IsNull() || part == mesh_) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    auto skeletal = IsSkeletal(registry_, access_, mesh_);
    if (!skeletal) {
        return Result<int32>::Failure(skeletal.Error());
    }

    auto skeletalPart = IsSkeletal(registry_, access_, part);
    if (!skeletalPart) {
        return Result<int32>::Failure(skeletalPart.Error());
    }

    if (skeletalPart.Value() && !skeletal.Value()) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = registry_.ObjectAllocator();
    Array<PartSlot> slots(allocator);
    auto read = skeletalPart.Value() ? ReadSlotsAs<SkeletalMesh>(registry_, access_, part, slots)
                                     : ReadSlotsAs<StaticMesh>(registry_, access_, part, slots);
    if (!read) {
        return Result<int32>::Failure(read.Error());
    }

    int32 number = 0;
    const auto edit = [&](auto& mesh) noexcept -> Result<void> {
        Array<int32> mapped(allocator);
        if (auto reserved = mapped.TryReserve(slots.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < slots.Size(); ++index) {
            const usize found = FindSlot(mesh.materialSlots, slots[index], index, merge);
            if (found == mesh.materialSlots.Size()) {
                if (auto added =
                        AddSlot(registry_, access_, mesh_, mesh.materialSlots, slots[index]);
                    !added) {
                    return added;
                }
            }

            (void)mapped.TryPushBack(static_cast<int32>(found));
        }

        StructRefArray<MeshAssemblyPart>& parts = mesh.assembly.parts;
        for (usize index = 0; index < parts.Size(); ++index) {
            const ObjectHandle other = skeletalPart.Value() ? parts[index].skeletalMesh.Handle()
                                                            : parts[index].staticMesh.Handle();
            if (other == part && SameSlots(parts[index].materialSlots.View(), mapped.View())) {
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
        return skeletalPart.Value() ? registry_.SetElementReference(access_, mesh_, parts, index,
                                                                    parts[index].skeletalMesh, part)
                                    : registry_.SetElementReference(access_, mesh_, parts, index,
                                                                    parts[index].staticMesh, part);
    };
    auto edited = Edit(registry_, access_, mesh_, skeletal.Value(), edit);
    return edited ? Result<int32>::Success(number) : Result<int32>::Failure(edited.Error());
}

Result<void> MeshAssemblyBuilder::AddAttachment(int32 part, const Transform& transform) noexcept {
    using namespace mesh_assembly_builder;
    if (!mesh_cook::IsMeshAssemblyTransformValid(transform)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto skeletal = IsSkeletal(registry_, access_, mesh_);
    if (!skeletal) {
        return Result<void>::Failure(skeletal.Error());
    }

    if (skeletal.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return EditAs<StaticMesh>(registry_, access_, mesh_, [&](StaticMesh& mesh) noexcept {
        MeshAssemblyAttachment attachment(registry_.ObjectAllocator());
        attachment.part = part;
        attachment.transform = transform;
        return Attach(Move(attachment), mesh.assembly);
    });
}

Result<void> MeshAssemblyBuilder::AddAttachment(int32 part, const Transform& transform,
                                                MeshAssemblySpace space,
                                                Span<const MeshAssemblyBone> bones) noexcept {
    using namespace mesh_assembly_builder;
    if (!mesh_cook::IsMeshAssemblyTransformValid(transform)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto skeletal = IsSkeletal(registry_, access_, mesh_);
    if (!skeletal) {
        return Result<void>::Failure(skeletal.Error());
    }

    if (!skeletal.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return EditAs<SkeletalMesh>(
        registry_, access_, mesh_, [&](SkeletalMesh& mesh) noexcept -> Result<void> {
            if (mesh_cook::FindMeshAssemblyBonesProblem(mesh.bones, bones) != nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            MeshAssemblyAttachment attachment(registry_.ObjectAllocator());
            attachment.part = part;
            attachment.transform = transform;
            attachment.space = space;
            if (auto copied = attachment.bones.TryAppend(bones); !copied) {
                return copied;
            }

            return Attach(Move(attachment), mesh.assembly);
        });
}

} // namespace rocks
