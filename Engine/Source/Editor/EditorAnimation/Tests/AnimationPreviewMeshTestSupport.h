#pragma once

#include "AnimationBlendEditsTestBench.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

// 미리 보기의 메시 고르기 시험이 함께 쓰는 메시 에셋이다(Docs/Design/AnimationGraph 23.4절).
namespace rocks::editor::animation_preview_mesh_test_support {

using namespace animation_blend_edits_test_support;

inline constexpr uint64 BearId = ExtraId;
inline constexpr uint64 AntId = ExtraId + 1;
inline constexpr uint64 HorseId = ExtraId + 2;
inline constexpr uint64 MissingMeshId = ExtraId + 3;

// 메시의 스켈레톤을 저장하지 않고 바꾼다.
inline bool SetMeshSkeleton(AssetEditsScene& assets, uint64 mesh, uint64 skeleton) noexcept {
    return assets.Change<SkeletalMesh>(assets.Asset(mesh), [&](SkeletalMesh& value) noexcept {
        return assets.Packages()
            .Registry()
            .SetReference(assets.Packages().Access(), assets.Asset(mesh), value.skeleton,
                          assets.Asset(skeleton))
            .IsOk();
    });
}

inline bool MakePreviewMesh(AssetEditsScene& assets, StringView path, uint64 id,
                            uint64 skeleton) noexcept {
    return assets.Create<SkeletalMesh>(path, id) && SetMeshSkeleton(assets, id, skeleton) &&
           assets.Save(id);
}

// Hero 스켈레톤의 메시 둘과 Horse 스켈레톤의 메시 하나다. 만든 순서와 경로의 순서가 다르다.
inline bool MakePreviewMeshes(AssetEditsScene& assets) noexcept {
    return RegisterMeshTypes(assets.env.modules).IsOk() &&
           MakePreviewMesh(assets, "/Game/bear", BearId, SkeletonId) &&
           MakePreviewMesh(assets, "/Game/Ant", AntId, SkeletonId) &&
           MakePreviewMesh(assets, "/Game/Aardvark", HorseId, OtherSkeletonId);
}

// 로드한 시험 메시(SkinnedAssets)의 본 이름이다. arm은 root의 자식이다.
inline constexpr StringView PreviewBoneNames[] = {"root", "arm"};

inline bool AddPreviewBones(AssetEditsScene& assets, BoneHierarchy& bones) noexcept {
    for (const StringView text : PreviewBoneNames) {
        const auto name = assets.env.names.TryIntern(text);
        BoneInfo bone(assets.Packages().Registry().ObjectAllocator());
        bone.parentIndex = bones.bones.IsEmpty() ? NoParentBone : 0;
        if (!name || !bone.exportName.TryAssign(text)) {
            return false;
        }

        bone.name = name.Value();
        if (!bones.bones.TryPushBack(Move(bone)) || !bones.referencePose.TryPushBack(Transform())) {
            return false;
        }
    }

    return true;
}

// 저장하지 않고 메시 에셋에 로드한 메시와 같은 본을 더한다.
inline bool AddMeshBones(AssetEditsScene& assets, uint64 mesh) noexcept {
    return assets.Change<SkeletalMesh>(assets.Asset(mesh), [&assets](SkeletalMesh& value) noexcept {
        return AddPreviewBones(assets, value.bones);
    });
}

} // namespace rocks::editor::animation_preview_mesh_test_support
