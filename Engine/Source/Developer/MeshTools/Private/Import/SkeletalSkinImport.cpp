#include <MeshTools/Import/SkeletalSkinImport.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/Import/SkinWeightTransfer.h>

#include <Animation/Skeleton.h>
#include <Animation/SkeletonMerge.h>
#include <AnimationTools/SkeletonMergeApply.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSourceValidation.h>

#include "../SkeletalBoneRemap.h"

// 스킨 메시의 본과 가중치만 바꾸는 데이터 단계다(Docs/Design/MeshEditor 11.3절 3).
namespace rocks {

namespace skeletal_skin_import {
namespace {

// 프로필 속성 이름("SkinWeights-<프로필>")의 처음 용량이다(StringBuilder가 늘린다).
constexpr usize ProfileNameBytes = 128;

Result<void> Reject(SkeletalSkinDiagnostic* problem,
                    const SkeletalSkinDiagnostic& reason) noexcept {
    if (problem != nullptr) {
        *problem = reason;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool HasInfluences(const MeshSource& mesh, StringView name) noexcept {
    const uint32 key = mesh.FindAttribute(MeshElement::Vertex, name);
    return key != MeshNoAttribute && mesh.AttributeInfo(key).type == MeshValueType::BoneInfluences;
}

// 파일의 가중치 속성 name을 메시가 아는지다(기본 가중치이거나 메시 목록에 있는 프로필).
Result<bool> IsKnownWeights(const SkeletalMesh& mesh, NamePool& names, StringView name,
                            Allocator& allocator) noexcept {
    if (NameTextEquals(name, MeshAttributeName::SkinWeights)) {
        return Result<bool>::Success(true);
    }

    for (const SkinWeightProfileInfo& profile : mesh.skinWeightProfiles) {
        auto text = names.Acquire(profile.name);
        if (!text) {
            return Result<bool>::Failure(text.Error());
        }

        StringBuilder<ProfileNameBytes> attribute(allocator);
        if (auto written = attribute.TryAppendFormat("{}{}", MeshAttributeName::SkinWeightsPrefix,
                                                     text.Value().View());
            !written) {
            return Result<bool>::Failure(written.Error());
        }

        if (NameTextEquals(name, attribute.View())) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 메시가 모르는 프로필을 파일에서 지운다(메시 임포트처럼 읽지 않는다).
Result<void> RemoveUnknownProfiles(const SkeletalMesh& mesh, NamePool& names,
                                   MeshSource& file) noexcept {
    for (uint32 attribute = file.AttributeCount(); attribute-- > 0;) {
        const MeshAttributeInfo info = file.AttributeInfo(attribute);
        if (info.type != MeshValueType::BoneInfluences) {
            continue;
        }

        auto known = IsKnownWeights(mesh, names, info.name, file.GetAllocator());
        if (!known) {
            return Result<void>::Failure(known.Error());
        }

        if (!known.Value()) {
            file.RemoveAttribute(attribute);
        }
    }

    return Result<void>::Success();
}

// 옛 본 이름이 새 본에 없는지다. 옛 메시에도 없던 이름은 이번에 잃는 것이 아니다.
bool IsLost(const BoneHierarchy& old, const BoneHierarchy& bones, Name name) noexcept {
    return FindBoneIndex(old, name) != NoParentBone && FindBoneIndex(bones, name) == NoParentBone;
}

Result<void> CheckSocketsAndCloth(const SkeletalMesh& mesh, const BoneHierarchy& bones,
                                  SkeletalSkinDiagnostic* problem) noexcept {
    for (const BoneSocket& socket : mesh.sockets) {
        if (IsLost(mesh.bones, bones, socket.boneName)) {
            return Reject(problem, {.issue = SkeletalSkinIssue::SocketBone,
                                    .bone = socket.boneName,
                                    .owner = socket.name});
        }
    }

    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        const ClothingData& cloth = mesh.clothing[index];
        for (const Name& name : cloth.usedBoneNames) {
            if (IsLost(mesh.bones, bones, name)) {
                return Reject(
                    problem,
                    {.issue = SkeletalSkinIssue::ClothBone, .bone = name, .owner = cloth.name});
            }
        }

        const int32 reference = cloth.referenceBoneIndex;
        if (reference >= 0 && static_cast<usize>(reference) < mesh.bones.bones.Size()) {
            const Name name = mesh.bones.bones[static_cast<usize>(reference)].name;
            if (IsLost(mesh.bones, bones, name)) {
                return Reject(
                    problem,
                    {.issue = SkeletalSkinIssue::ClothBone, .bone = name, .owner = cloth.name});
            }
        }
    }

    return Result<void>::Success();
}

// plan.lods가 메시에서 원본이 있는 LOD와 하나씩 같은 차례로 맞는지다. 하나라도 빠지면 그 LOD의 본
// 번호가 옛 본을 가리킨 채 남는다.
bool MatchesSourceLods(const SkeletalMesh& mesh, const SkeletalSkinPlan& plan) noexcept {
    usize at = 0;
    for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
        if (!source.hasSource && !source.hasBakedSource) {
            continue;
        }

        if (at == plan.lods.Size() || plan.lods[at].lod != lod ||
            plan.lods[at].hasSource != source.hasSource ||
            plan.lods[at].hasBakedSource != source.hasBakedSource) {
            return false;
        }

        ++at;
    }

    return at == plan.lods.Size() && at != 0 && plan.lods[0].lod == 0;
}

Result<void> CheckSkeleton(const Skeleton& skeleton, SkeletalSkinPlan& plan,
                           SkeletalSkinDiagnostic* problem) noexcept {
    BoneMergeResult merged(plan.lods.GetAllocator());
    SkeletonDiagnostic failure;
    if (auto result = MergeBoneHierarchy(skeleton.bones, plan.bones, merged, &failure); !result) {
        // 진단이 없으면 할당 실패다.
        if (failure.code == AssetDiagnosticCode::None) {
            return result;
        }

        const bool ours = failure.code == AssetDiagnosticCode::SkeletonMismatch &&
                          failure.index < plan.bones.bones.Size();
        return Reject(problem, {.issue = SkeletalSkinIssue::SkeletonMismatch,
                                .bone = ours ? plan.bones.bones[failure.index].name : Name{}});
    }

    // 병합은 본 계층만 본다. 더한 본(스켈레톤 본 뒤)은 가상 본과 이름이 겹칠 수 있다.
    for (usize bone = skeleton.bones.bones.Size(); bone < merged.bones.bones.Size(); ++bone) {
        for (const VirtualBone& existing : skeleton.virtualBones) {
            if (existing.name == merged.bones.bones[bone].name) {
                return Reject(problem,
                              {.issue = SkeletalSkinIssue::VirtualBoneName, .bone = existing.name});
            }
        }
    }

    plan.addedBones = merged.addedBones;
    return Result<void>::Success();
}

// mesh의 남는 가중치를 새 본 번호로 고친다.
Result<void> RemapKept(const SkeletalMesh& target, MeshSource& mesh, Span<const int32> map,
                       uint32 lod, SkeletalSkinDiagnostic* problem) noexcept {
    uint32 missing = 0;
    auto remapped = skeletal_mesh_import::RemapInfluences(mesh, map, &missing);
    if (!remapped) {
        return Result<void>::Failure(remapped.Error());
    }

    if (remapped.Value()) {
        return Result<void>::Success();
    }

    // 옛 본 수를 넘는 번호는 저장된 원본이 상한 것이다.
    if (missing >= target.bones.bones.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Reject(problem, {.issue = SkeletalSkinIssue::LodBone,
                            .bone = target.bones.bones[missing].name,
                            .lod = lod});
}

// LOD 0의 원본 하나에 파일의 가중치를 옮긴다. 파일에 없는 프로필은 옛 것을 남긴다.
Result<uint32> ReplaceWeights(const SkeletalMesh& target, const MeshSource& file, MeshSource& mesh,
                              Span<const int32> map, SkeletalSkinDiagnostic* problem) noexcept {
    // 어차피 바뀔 가중치가 없어진 본을 써도 실패하지 않게 먼저 지운다.
    for (uint32 attribute = mesh.AttributeCount(); attribute-- > 0;) {
        const MeshAttributeInfo info = mesh.AttributeInfo(attribute);
        if (info.type == MeshValueType::BoneInfluences && HasInfluences(file, info.name)) {
            mesh.RemoveAttribute(attribute);
        }
    }

    if (auto kept = RemapKept(target, mesh, map, 0, problem); !kept) {
        return Result<uint32>::Failure(kept.Error());
    }

    return TransferSkinWeights(file, mesh);
}

} // namespace
} // namespace skeletal_skin_import

Result<void> PlanSkeletalSkin(const SkeletalMesh& mesh, const Skeleton* skeleton,
                              Span<const SkeletonImportBone> bones, MeshSource& file,
                              NamePool& names, SkeletalSkinPlan& plan,
                              SkeletalSkinDiagnostic* problem) noexcept {
    using namespace skeletal_skin_import;
    if (problem != nullptr) {
        *problem = SkeletalSkinDiagnostic{};
    }

    plan.unmatched = 0;
    plan.addedBones = 0;
    if (!MatchesSourceLods(mesh, plan)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bones.IsEmpty()) {
        return Reject(problem, {.issue = SkeletalSkinIssue::NoBones});
    }

    if (!HasInfluences(file, MeshAttributeName::SkinWeights)) {
        return Reject(problem, {.issue = SkeletalSkinIssue::NoWeights});
    }

    if (file.Count(MeshElement::Triangle) == 0) {
        return Reject(problem, {.issue = SkeletalSkinIssue::NoTriangles});
    }

    Allocator& allocator = plan.lods.GetAllocator();
    SkeletonDiagnostic failure;
    if (auto built =
            skeletal_mesh_import::InternBones(names, bones, allocator, plan.bones, failure);
        !built) {
        // 할당 실패와 이름 intern 실패는 계층의 잘못이 아니다.
        if (failure.code == AssetDiagnosticCode::None) {
            return built;
        }

        const bool known = failure.index < plan.bones.bones.Size();
        return Reject(problem, {.issue = SkeletalSkinIssue::InvalidBones,
                                .bone = known ? plan.bones.bones[failure.index].name : Name{}});
    }

    MeshValidateOptions options;
    options.boneCount = static_cast<uint32>(plan.bones.bones.Size());
    if (auto valid = ValidateMeshSource(file, options); !valid) {
        return Result<void>::Failure(
            valid.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData : valid.Error());
    }

    if (auto known = RemoveUnknownProfiles(mesh, names, file); !known) {
        return known;
    }

    if (auto checked = CheckSocketsAndCloth(mesh, plan.bones, problem); !checked) {
        return checked;
    }

    if (skeleton != nullptr) {
        if (auto checked = CheckSkeleton(*skeleton, plan, problem); !checked) {
            return checked;
        }
    }

    Array<int32> map(allocator);
    auto changed = skeletal_mesh_import::MapBones(mesh.bones, plan.bones, map);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    // 본 번호가 그대로면 LOD 0만 바뀐다.
    while (!changed.Value() && plan.lods.Size() > 1) {
        (void)plan.lods.TryPopBack();
    }

    for (SkeletalSkinLod& lod : plan.lods) {
        for (MeshSource* source : {lod.hasSource ? &lod.source : nullptr,
                                   lod.hasBakedSource ? &lod.bakedSource : nullptr}) {
            if (source == nullptr) {
                continue;
            }

            if (lod.lod != 0) {
                if (auto kept = RemapKept(mesh, *source, map.View(), lod.lod, problem); !kept) {
                    return kept;
                }

                continue;
            }

            auto unmatched = ReplaceWeights(mesh, file, *source, map.View(), problem);
            if (!unmatched) {
                return Result<void>::Failure(unmatched.Error());
            }

            plan.unmatched = math::Max(plan.unmatched, unmatched.Value());
        }
    }

    return Result<void>::Success();
}

namespace skeletal_skin_import {
namespace {

// mesh 하나를 두고 그 bulk를 staged.bulk에 적는다.
Result<void> StageOne(EditorPackageSet& packages, AssetId id, const MeshSource& mesh,
                      NamePool& names, MeshSourceData& data, StagedSkeletalSkin& staged) noexcept {
    if (auto placed = StageMeshSource(packages, id, mesh, names, data); !placed) {
        return placed;
    }

    if (auto reserved = staged.bulk.TryReserve(staged.bulk.Size() + data.attributes.Size() + 1);
        !reserved) {
        UnstageMeshSource(packages, id, data);
        return reserved;
    }

    (void)staged.bulk.TryPushBack(data.topology);
    for (const MeshAttributeRecord& record : data.attributes) {
        (void)staged.bulk.TryPushBack(record.data);
    }

    return Result<void>::Success();
}

} // namespace
} // namespace skeletal_skin_import

Result<void> StageSkeletalSkin(EditorPackageSet& packages, AssetId id, const SkeletalSkinPlan& plan,
                               NamePool& names, StagedSkeletalSkin& out) noexcept {
    using namespace skeletal_skin_import;
    Allocator& allocator = out.lods.GetAllocator();
    StagedSkeletalSkin staged(allocator);
    Result<void> step = staged.lods.TryReserve(plan.lods.Size());
    for (usize index = 0; step && index < plan.lods.Size(); ++index) {
        const SkeletalSkinLod& from = plan.lods[index];
        StagedSkeletalSkinLod lod(allocator);
        lod.lod = from.lod;
        lod.hasSource = from.hasSource;
        lod.hasBakedSource = from.hasBakedSource;
        if (from.hasSource) {
            step = StageOne(packages, id, from.source, names, lod.source, staged);
        }

        if (step && from.hasBakedSource) {
            step = StageOne(packages, id, from.bakedSource, names, lod.bakedSource, staged);
        }

        (void)staged.lods.TryPushBack(Move(lod));
    }

    if (!step) {
        UnstageSkeletalSkin(packages, id, staged);
        return step;
    }

    out = Move(staged);
    return Result<void>::Success();
}

void UnstageSkeletalSkin(EditorPackageSet& packages, AssetId id,
                         const StagedSkeletalSkin& staged) noexcept {
    for (const BulkDataRef& ref : staged.bulk) {
        (void)packages.UnstageBulk(id, ref);
    }
}

Result<void> ApplySkeletalSkin(SkeletalMesh& mesh, Skeleton* skeleton, NamePool& names,
                               SkeletalSkinPlan&& plan, StagedSkeletalSkin& staged,
                               MeshLodImportFile&& file) noexcept {
    if (plan.addedBones != 0 && skeleton == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (staged.lods.Size() != plan.lods.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < staged.lods.Size(); ++index) {
        const StagedSkeletalSkinLod& lod = staged.lods[index];
        if (lod.lod != plan.lods[index].lod || lod.lod >= mesh.sourceLods.Size() ||
            mesh.sourceLods[lod.lod].hasSource != lod.hasSource ||
            mesh.sourceLods[lod.lod].hasBakedSource != lod.hasBakedSource) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (plan.addedBones != 0) {
        Allocator& allocator = plan.lods.GetAllocator();
        BoneMergeResult merged(allocator);
        if (auto applied = MergeBonesIntoSkeleton(*skeleton, plan.bones, {}, merged); !applied) {
            return applied;
        }

        // 이름이 겹치는 것은 계획에서 걸렀다. 남는 것은 전부터 잘못된 스켈레톤이다.
        if (auto valid = ValidateSkeleton(*skeleton, names, allocator); !valid) {
            return valid;
        }
    }

    if (auto remapped =
            skeletal_mesh_import::RemapClothBones(mesh.clothing, mesh.bones, plan.bones);
        !remapped) {
        return remapped;
    }

    mesh.bones = Move(plan.bones);
    for (StagedSkeletalSkinLod& lod : staged.lods) {
        SkeletalMeshSourceLod& target = mesh.sourceLods[lod.lod];
        if (lod.hasSource) {
            target.source = Move(lod.source);
        }

        if (lod.hasBakedSource) {
            target.bakedSource = Move(lod.bakedSource);
        }
    }

    mesh.contentSources.skinWeights = Move(file);
    mesh.contentSources.last = SkeletalMeshContent::SkinWeights;
    return Result<void>::Success();
}

} // namespace rocks
