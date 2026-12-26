#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonModel.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 순수한 Skeleton 모델·거르기·고르기 시험의 재료다(Docs/Design/MeshEditor 17.3절).
namespace rocks::skeleton_model_test {

using editor::SkeletonModel;

// 본 하나의 이름과 부모 번호다.
struct BoneSpec {
    StringView name;
    int32 parent = NoParentBone;
};

// 메시의 본과 소켓, 스켈레톤을 저마다 채우고 모델을 만든다.
struct ModelRig {
    explicit ModelRig(Allocator& owner) noexcept
        : allocator(owner), names(owner), mesh(owner), meshSockets(owner), skeleton(owner),
          model(owner) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
    }

    Name Of(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBones(Span<const BoneSpec> specs, BoneHierarchy& out) noexcept {
        for (const BoneSpec& spec : specs) {
            BoneInfo bone(allocator);
            bone.name = Of(spec.name);
            bone.parentIndex = spec.parent;
            if (!out.bones.TryPushBack(Move(bone)) || !out.referencePose.TryPushBack(Transform())) {
                return false;
            }
        }

        return true;
    }

    template <usize Count>
    bool MeshBones(const BoneSpec (&bones)[Count]) noexcept {
        return AddBones(bones, mesh);
    }

    template <usize Count>
    bool SkeletonBones(const BoneSpec (&bones)[Count]) noexcept {
        hasSkeleton = true;
        return AddBones(bones, skeleton.bones);
    }

    bool AddVirtual(StringView name, StringView source, StringView target) noexcept {
        VirtualBone bone;
        bone.name = Of(name);
        bone.sourceBone = Of(source);
        bone.targetBone = Of(target);
        return skeleton.virtualBones.TryPushBack(bone).IsOk();
    }

    bool AddSocket(Array<BoneSocket>& sockets, StringView name, StringView bone) noexcept {
        BoneSocket socket;
        socket.name = Of(name);
        socket.boneName = Of(bone);
        return sockets.TryPushBack(socket).IsOk();
    }

    Result<void> Build(SkeletonModel& out) noexcept {
        const Array<BoneSocket>& sockets = meshSockets;
        return out.Build({.meshBones = &mesh,
                          .meshSockets = sockets.View(),
                          .skeleton = hasSkeleton ? &skeleton : nullptr,
                          .names = &names});
    }

    uint32 Bone(StringView name) noexcept {
        return model.Find({.kind = editor::SkeletonItemKind::Bone, .name = Of(name)});
    }

    Allocator& allocator;
    NamePool names;
    BoneHierarchy mesh;
    Array<BoneSocket> meshSockets;
    Skeleton skeleton;
    SkeletonModel model;
    bool hasSkeleton = false;
    bool ready = false;
};

// 항목들의 이름을 공백으로 이은 글이다.
inline String NamesOf(Allocator& allocator, const editor::SkeletonModel& model,
                      Span<const uint32> items) noexcept {
    String text(allocator);
    for (const uint32 item : items) {
        if (!text.IsEmpty()) {
            (void)text.TryAppend(" ");
        }

        (void)text.TryAppend(model.TextOf(item));
    }

    return text;
}

} // namespace rocks::skeleton_model_test

#endif
