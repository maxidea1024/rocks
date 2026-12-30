#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonState.h"
#include "MeshDetailsTestSupport.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

// 에셋이 있는 Skeleton 탭 시험의 재료다(Docs/Design/MeshEditor 17.3·17.4절).
namespace mesh_skeleton_test {

using namespace rocks;
using namespace mesh_details_test;
using editor::NoSkeletonItem;
using editor::SkeletonItemKind;
using editor::SkeletonItemRef;
using editor::SkeletonState;

constexpr uint64 BodySkeletonId = 7421;

// 본 하나의 이름과 부모 번호다.
struct RigBone {
    StringView name;
    int32 parent = NoParentBone;
};

// Body 메시의 본은 root → spine → hand이고, 스켈레톤에는 root 아래 tail이 하나 더 있다. 스켈레톤에
// 가상 본 "VB hand"(spine → hand)와 소켓 "Grip"(hand)·"Back"(spine), 메시에 소켓 "Grip"(hand)이
// 있다.
struct SkeletonScene {
    // sessionAllocator는 에셋 세션이 쓰는 allocator다(null이면 시험대의 것).
    explicit SkeletonScene(Allocator* sessionAllocator = nullptr) noexcept
        : scene(sessionAllocator) {
        if (!scene.ready ||
            !scene.Create("/Game/BodySkeleton", ObjectTypeIdOf<Skeleton>(), BodySkeletonId)) {
            return;
        }

        skeleton = RepresentativeOf(scene.assets.session.Packages(), BodySkeletonId);
        ready = Change<Skeleton>(skeleton,
                                 [this](Skeleton& value) noexcept {
                                     constexpr RigBone bones[] = {
                                         {"root"}, {"tail", 0}, {"spine", 0}, {"hand", 2}};
                                     return Fill(value.bones, bones) &&
                                            value.retargetModes.TryResize(4).IsOk() &&
                                            AddVirtual(value, "VB hand", "spine", "hand") &&
                                            AddSocket(value.sockets, "Grip", "hand") &&
                                            AddSocket(value.sockets, "Back", "spine");
                                 }) &&
                Change<SkeletalMesh>(scene.body, [this](SkeletalMesh& mesh) noexcept {
                    constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"hand", 1}};
                    return Fill(mesh.bones, bones) && AddSocket(mesh.sockets, "Grip", "hand") &&
                           scene.Registry()
                               .SetReference(scene.Access(), scene.body, mesh.skeleton, skeleton)
                               .IsOk();
                });
    }

    bool Fill(BoneHierarchy& out, Span<const RigBone> bones) noexcept {
        out.bones.Clear();
        out.referencePose.Clear();
        for (const RigBone& spec : bones) {
            BoneInfo bone(scene.Registry().ObjectAllocator());
            bone.name = scene.Intern(spec.name);
            bone.parentIndex = spec.parent;
            if (!bone.exportName.TryAssign(spec.name) || !out.bones.TryPushBack(Move(bone)) ||
                !out.referencePose.TryPushBack(Transform())) {
                return false;
            }
        }

        return true;
    }

    // 스켈레톤의 본마다의 retargeting 방식이 차례까지 modes와 같은지다.
    bool HasModes(Span<const BoneTranslationRetarget> modes) noexcept {
        auto borrowed = scene.Registry().Resolve<Skeleton>(scene.Access(), skeleton);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        bool same = value && value.Value()->retargetModes.Size() == modes.Size();
        for (usize bone = 0; same && bone < modes.Size(); ++bone) {
            same = value.Value()->retargetModes[bone] == modes[bone];
        }

        return same;
    }

    bool AddVirtual(Skeleton& value, StringView name, StringView source,
                    StringView target) noexcept {
        VirtualBone bone;
        bone.name = scene.Intern(name);
        bone.sourceBone = scene.Intern(source);
        bone.targetBone = scene.Intern(target);
        return value.virtualBones.TryPushBack(bone).IsOk();
    }

    bool AddSocket(Array<BoneSocket>& sockets, StringView name, StringView bone) noexcept {
        BoneSocket socket;
        socket.name = scene.Intern(name);
        socket.boneName = scene.Intern(bone);
        return sockets.TryPushBack(socket).IsOk();
    }

    // object를 기록 없이 fn(값)으로 고친다.
    template <class T, class Fn>
    bool Change(ObjectHandle object, Fn&& fn) noexcept {
        auto borrowed = scene.Registry().ResolveForWrite<T>(scene.Access(), object);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // object를 실행 취소 기록 하나로 고친다.
    template <class T, class Fn>
    bool Edit(ObjectHandle object, Fn&& fn) noexcept {
        return editor::EditRecorded(scene.bodyDoc->History(), scene.assets.session.Packages(),
                                    "Edit Skeleton Test", Span<const ObjectHandle>(&object, 1),
                                    editor::RecordedWrite::CreateLambda([&]() noexcept {
                                        return Change<T>(object, fn)
                                                   ? Result<void>::Success()
                                                   : Result<void>::Failure(ErrorCode::OutOfMemory);
                                    }))
            .IsOk();
    }

    bool Undo() noexcept {
        return scene.bodyDoc->History().Undo().IsOk();
    }

    bool Redo() noexcept {
        return scene.bodyDoc->History().Redo().IsOk();
    }

    SkeletonItemRef Ref(SkeletonItemKind kind, StringView name) noexcept {
        return {.kind = kind, .name = scene.Intern(name)};
    }

    // 항목의 번호다(없으면 NoSkeletonItem).
    uint32 Find(const SkeletonState& state, SkeletonItemKind kind, StringView name) noexcept {
        return state.Model().Find(Ref(kind, name));
    }

    Scene scene;
    ObjectHandle skeleton;
    bool ready = false;
};

} // namespace mesh_skeleton_test

#endif
