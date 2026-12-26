#include "SkeletalMeshLodBuild.h"

#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshTools/MeshSectionEditing.h>
#include <MeshTools/SkinnedMeshBones.h>
#include <MeshTools/SkinnedMeshReduction.h>

// 스킨 메시 원본 LOD 하나 만들기(Docs/Design/MeshAnimationAssets 6.8.3절).
namespace rocks::mesh_cook {

namespace {

namespace skeletal_mesh_lod_build {

// 기준 LOD의 섹션 가운데 lod를 만들 때 빼는 것을 고른다.
Result<void> FindDroppedSections(const SkeletalMesh& mesh, uint32 lod,
                                 const SkeletalLodBuildChoice& choice, Array<uint8>& out) noexcept {
    const uint32 sections = choice.data->polygonGroupCount;
    if (auto reserved = out.TryReserve(sections); !reserved) {
        return reserved;
    }

    bool drops = false;
    for (uint32 section = 0; section < sections; ++section) {
        const bool dropped = DropsSection(mesh, lod, choice, section);
        drops = drops || dropped;
        (void)out.TryPushBack(dropped ? uint8{1} : uint8{0});
    }

    if (!drops) {
        out.Clear();
    }

    return Result<void>::Success();
}

// 빌드가 만든 값은 늘 맞으므로 남는 원인은 설정이다.
Result<void> Fail(ErrorCode error, MeshDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = MeshDiagnostic{};
        failure->error = error;
        failure->code = error == ErrorCode::InvalidArgument ? AssetDiagnosticCode::InvalidSetting
                                                            : AssetDiagnosticCode::None;
    }

    return Result<void>::Failure(error);
}

Result<void> Reduce(const SkeletalLodBuildArgs& args, const SkinnedMeshBuildResult& base,
                    SkinnedMeshBuildResult& out, MeshDiagnostic* failure) noexcept {
    SkinnedMeshReductionInput input;
    input.base = &base;
    input.settings = args.plan->reduction;
    input.priorityBones = args.plan->priorityBones.View();
    input.priorityWeight = args.plan->priorityWeight;
    input.droppedSections = args.plan->droppedSections.View();
    input.scratch = args.scratch;
    auto reduced = ReduceSkinnedMeshLod(input, out);
    return reduced ? Result<void>::Success() : Fail(reduced.Error(), failure);
}

Result<void> Build(const SkeletalLodBuildArgs& args, SkinnedMeshBuildResult& out,
                   MeshDiagnostic* failure) noexcept {
    const SkeletalLodPlan& plan = *args.plan;
    if (plan.choice.reduceFrom != MeshNoIndex) {
        if (args.base == nullptr) {
            return Fail(ErrorCode::InvalidArgument, failure);
        }

        if (auto reduced = Reduce(args, *args.base, out, failure); !reduced) {
            return reduced;
        }

        // 기준이 뺀 본은 필요 본에 다시 들어간다(6.8.2절 4). 뺄 본은 자기 목록만 쓴다.
        const usize bones = args.bones->bones.Size();
        if (auto resized = out.requiredBones.TryResize(bones); !resized) {
            return Fail(resized.Error(), failure);
        }

        for (usize bone = 0; bone < bones; ++bone) {
            out.requiredBones[bone] = static_cast<uint16>(bone);
        }

        Array<MeshBuildSection>& sections = out.mesh.sections;
        for (usize index = 0; index < sections.Size() && index < args.sectionInfo.Size(); ++index) {
            const MeshBuildSectionInfo& info = args.sectionInfo[index];
            sections[index].castShadow = info.castShadow;
            if (info.materialIndex != MeshNoIndex) {
                sections[index].materialIndex = info.materialIndex;
            }
        }

        return Result<void>::Success();
    }

    SkinnedMeshBuildInput build;
    build.source = args.source;
    build.bones = args.bones;
    build.settings = plan.choice.settings;
    build.slotNames = args.slotNames;
    build.sectionInfo = args.sectionInfo;
    build.scratch = args.scratch;
    if (!plan.choice.reduces) {
        return BuildSkinnedMeshLod(build, out, failure);
    }

    SkinnedMeshBuildResult full(out.influences.GetAllocator());
    if (auto built = BuildSkinnedMeshLod(build, full, failure); !built) {
        return built;
    }

    if (auto reduced = Reduce(args, full, out, failure); !reduced) {
        return reduced;
    }

    out.mesh.warnings = Move(full.mesh.warnings);
    return Result<void>::Success();
}

} // namespace skeletal_mesh_lod_build

} // namespace

bool IsSectionDropped(const MeshSectionInfo& info, uint32 lod) noexcept {
    return info.disabled ||
           (info.generateUpToLodIndex != -1 && info.generateUpToLodIndex < static_cast<int32>(lod));
}

bool DropsSection(const SkeletalMesh& mesh, uint32 lod, const SkeletalLodBuildChoice& choice,
                  uint32 section) noexcept {
    const uint32 from = choice.reduceFrom == MeshNoIndex
                            ? choice.sectionLod
                            : ChooseSkeletalLodBuild(mesh, choice.reduceFrom).sectionLod;
    return IsSectionDropped(ChooseSectionInfo(mesh.sectionInfo.View(), from, section).info, lod);
}

Result<void> ReadSkeletalLodPlan(const SkeletalMesh& mesh, uint32 lod,
                                 SkeletalLodPlan& out) noexcept {
    const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    out.choice = ChooseSkeletalLodBuild(mesh, lod);
    out.reduction = source.reduction;
    out.priorityWeight = source.weightOfPrioritization;
    out.droppedSections.Clear();
    out.priorityBones.Clear();
    out.bonesToRemove.Clear();
    out.clothBones.Clear();
    if (!out.choice.hasInput) {
        return Result<void>::Success();
    }

    if (out.choice.reduces) {
        if (auto found = skeletal_mesh_lod_build::FindDroppedSections(mesh, lod, out.choice,
                                                                      out.droppedSections);
            !found) {
            return found;
        }

        for (const Name& name : source.bonesToPrioritize) {
            const int32 bone = FindBoneIndex(mesh.bones, name);
            if (bone < 0) {
                continue;
            }

            if (auto pushed = out.priorityBones.TryPushBack(static_cast<uint16>(bone)); !pushed) {
                return Result<void>::Failure(pushed.Error());
            }
        }
    }

    for (const Name& name : source.bonesToRemove) {
        if (FindBoneIndex(mesh.bones, name) < 0) {
            continue;
        }

        if (auto pushed = out.bonesToRemove.TryPushBack(name); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    return Result<void>::Success();
}

void WriteSkeletalLodKey(NuggetKeyWriter& writer, const SkeletalLodPlan& plan,
                         const BoneHierarchy& bones, uint32 reduceFrom) noexcept {
    writer.WriteBool(plan.choice.reduces);
    if (plan.choice.reduces) {
        const SkeletalMeshReductionSettings& reduction = plan.reduction;
        writer.WriteU32(reduceFrom);
        writer.WriteU32(SkinnedMeshReductionVersion);
        writer.WriteU32(static_cast<uint32>(reduction.terminationCriterion));
        writer.WriteF32(reduction.percentTriangles);
        writer.WriteF32(reduction.percentVertices);
        writer.WriteU32(reduction.maxTriangles);
        writer.WriteU32(reduction.maxVertices);
        writer.WriteU32(reduction.maxTrianglesFromPercent);
        writer.WriteU32(reduction.maxVerticesFromPercent);
        writer.WriteBool(reduction.remapMorphTargets);
        writer.WriteI64(reduction.maxBonesPerVertex);
        writer.WriteBool(reduction.enforceBoneBoundaries);
        writer.WriteBool(reduction.mergeCoincidentVertexBones);
        writer.WriteBool(reduction.lockEdges);
        writer.WriteBool(reduction.lockColorBoundaries);
        writer.WriteF32(plan.priorityWeight);
        writer.WriteList(plan.priorityBones.Size());
        for (const uint16 bone : plan.priorityBones) {
            writer.WriteU32(bone);
        }

        writer.WriteList(plan.droppedSections.Size());
        for (const uint8 dropped : plan.droppedSections) {
            writer.WriteBool(dropped != 0);
        }
    }

    writer.WriteList(plan.bonesToRemove.Size());
    for (const Name& name : plan.bonesToRemove) {
        writer.WriteI64(FindBoneIndex(bones, name));
    }

    // 뺄 본이 없으면 필요 본은 늘 전체다.
    if (!plan.bonesToRemove.IsEmpty()) {
        writer.WriteU32(SkinnedMeshBonesVersion);
        writer.WriteList(plan.clothBones.Size());
        for (const uint16 bone : plan.clothBones) {
            writer.WriteU32(bone);
        }
    }
}

Result<void> BuildSkeletalLod(const SkeletalLodBuildArgs& args, SkinnedMeshBuildResult& out,
                              MeshDiagnostic* failure) noexcept {
    SkinnedMeshBuildResult built(out.influences.GetAllocator());
    if (auto done = skeletal_mesh_lod_build::Build(args, built, failure); !done) {
        return done;
    }

    if (!args.plan->bonesToRemove.IsEmpty()) {
        auto removed = RemoveSkinnedMeshBones(*args.bones, args.plan->bonesToRemove.View(),
                                              args.plan->clothBones.View(), built, args.scratch);
        if (!removed) {
            return skeletal_mesh_lod_build::Fail(removed.Error(), failure);
        }
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
