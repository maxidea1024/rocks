#pragma once

#include "IkRigEditsTestBench.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

// rig의 미리 보기 메시로 쓸 에셋이다(Docs/Design/IkRig 6.15절).
namespace rocks::editor::ik_rig_edits_test_support {

inline constexpr uint64 RigMeshId = 0x9221;

struct TestBone {
    StringView name;
    int32 parent = NoParentBone;
};

// UE4 Mannequin의 몸통과 팔다리다. 손가락과 비틀림 본이 없다.
inline constexpr TestBone MannequinBones[] = {
    {"root"},          {"pelvis", 0},      {"spine_01", 1},   {"spine_02", 2}, {"spine_03", 3},
    {"clavicle_l", 4}, {"upperarm_l", 5},  {"lowerarm_l", 6}, {"hand_l", 7},   {"clavicle_r", 4},
    {"upperarm_r", 9}, {"lowerarm_r", 10}, {"hand_r", 11},    {"neck_01", 4},  {"head", 13},
    {"thigh_l", 1},    {"calf_l", 15},     {"foot_l", 16},    {"ball_l", 17},  {"thigh_r", 1},
    {"calf_r", 19},    {"foot_r", 20},     {"ball_r", 21}};

// 이름이 어느 템플릿에도 없는 뼈대다.
inline constexpr TestBone UnknownBones[] = {{"crate"}, {"lid", 0}};

inline bool AddTestBones(AssetEditsScene& assets, BoneHierarchy& bones,
                         Span<const TestBone> wanted) noexcept {
    bones.bones.Clear();
    bones.referencePose.Clear();
    for (const TestBone& from : wanted) {
        const auto name = assets.env.names.TryIntern(from.name);
        BoneInfo bone(assets.Packages().Registry().ObjectAllocator());
        bone.parentIndex = from.parent;
        if (!name || !bone.exportName.TryAssign(from.name)) {
            return false;
        }

        bone.name = name.Value();
        // 본마다 10cm 위다.
        if (!bones.bones.TryPushBack(Move(bone)) ||
            !bones.referencePose.TryPushBack(
                Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 10.0), Vec3d::One()))) {
            return false;
        }
    }

    return true;
}

// Hero 스켈레톤과 새 메시 RigMeshId에 bones를 넣고, rig의 미리 보기 메시로 적는다.
inline bool UseRigMesh(RigBench& bench, Span<const TestBone> bones) noexcept {
    ObjectRegistry& registry = bench.Packages().Registry();
    const bool isSkeletonReady =
        bench.Change<Skeleton>(bench.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
            skeleton.retargetModes.Clear();
            bool isAdded = AddTestBones(bench, skeleton.bones, bones);
            for (usize index = 0; index < bones.Size(); ++index) {
                isAdded = isAdded &&
                          skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation);
            }

            return isAdded;
        });
    return isSkeletonReady && RegisterMeshTypes(bench.env.modules).IsOk() &&
           bench.Create<SkeletalMesh>("/Game/SK_Hero", RigMeshId) &&
           bench.Change<SkeletalMesh>(
               bench.Asset(RigMeshId),
               [&](SkeletalMesh& mesh) noexcept {
                   return AddTestBones(bench, mesh.bones, bones) &&
                          registry
                              .SetReference(bench.Packages().Access(), bench.Asset(RigMeshId),
                                            mesh.skeleton, bench.Asset(SkeletonId))
                              .IsOk();
               }) &&
           bench.Edits().SetPreviewMesh(FixedId(RigMeshId)).IsOk();
}

} // namespace rocks::editor::ik_rig_edits_test_support
