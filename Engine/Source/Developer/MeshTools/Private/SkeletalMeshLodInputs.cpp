#include "SkeletalMeshLodInputs.h"

#include <AssetNugget/NuggetReflected.h>
#include <Mesh/MeshBuildSettings.generated.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

#include "MeshCookCommon.h"

namespace rocks::mesh_cook {

Result<void> CopyBones(const BoneHierarchy& source, BoneHierarchy& out) noexcept {
    out.bones.Clear();
    out.referencePose.Clear();
    if (auto reserved = out.bones.TryReserve(source.bones.Size()); !reserved) {
        return reserved;
    }

    for (const BoneInfo& bone : source.bones) {
        BoneInfo copy(out.bones.GetAllocator());
        copy.name = bone.name;
        copy.parentIndex = bone.parentIndex;
        (void)out.bones.TryPushBack(Move(copy));
    }

    return out.referencePose.TryAppend(source.referencePose.View());
}

Result<void> WriteBonesKey(NuggetKeyWriter& writer, NamePool& names,
                           const BoneHierarchy& bones) noexcept {
    writer.WriteList(bones.bones.Size());
    for (usize index = 0; index < bones.bones.Size(); ++index) {
        const BoneInfo& bone = bones.bones[index];
        auto name = names.Acquire(bone.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        writer.WriteString(name.Value().View());
        writer.WriteI64(bone.parentIndex);
        WriteTransformKey(writer, bones.referencePose[index]);
    }

    return Result<void>::Success();
}

Result<void> WriteSkeletalLodInputKey(NuggetKeyWriter& writer, const CookContext& context,
                                      NamePool& names, const SkeletalMesh& mesh,
                                      const SkeletalLodPlan& plan, uint32 reduceFrom) noexcept {
    auto lease = context.registry->Types().AcquireValueType(
        GeneratedType<SkinnedMeshBuildSettings>::Id(), TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const SkeletalLodBuildChoice& choice = plan.choice;
    writer.WriteBool(choice.baked);
    if (!choice.emptyBase) {
        if (auto written = WriteSourceKey(writer, names, *choice.data); !written) {
            return written;
        }
    }

    SkinnedMeshBuildSettings keyed = choice.settings;
    const reflection_text::AssignmentTarget target = reflection_text::AssignmentTarget::Value(
        *context.registry, context.access, lease.Value(), &keyed, *context.allocator);
    if (auto written = WriteReflected(writer, target); !written) {
        return written;
    }

    WriteSectionKey(writer, mesh.sectionInfo.View(), choice.sectionLod, choice.SectionCount());
    WriteSkeletalLodKey(writer, plan, mesh.bones, reduceFrom);
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
