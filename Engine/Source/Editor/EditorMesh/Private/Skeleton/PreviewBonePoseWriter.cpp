#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PreviewBonePoseWriter.h"

#include "SkeletonBonePose.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <SkeletonView/SkinnedBoneNames.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

PreviewBonePoseWriter::PreviewBonePoseWriter(Allocator& allocator,
                                             const SharedPtr<SkeletonBonePose>& pose,
                                             NamePool& names, Delegate<bool()>&& paused) noexcept
    : allocator_(allocator), pose_(pose), names_(names), paused_(Move(paused)), bones_(allocator) {
}

Result<bool> PreviewBonePoseWriter::Write(SkeletalMeshComponent& component) noexcept {
    const SkinnedMeshShared* const mesh = component.LoadedSkinnedMesh();
    if (mesh == nullptr) {
        return Result<bool>::Success(false);
    }

    const bool paused = paused_.IsBound() && paused_.Execute();
    const uint64 revision = pose_->Revision();
    if (written_ && paused == writtenPaused_ && revision == writtenRevision_ &&
        mesh->generation == writtenGeneration_ &&
        component.PreviewBoneOffsets().Size() == writtenCount_) {
        return Result<bool>::Success(false);
    }

    const Span<const PreviewBoneOffset> wanted =
        paused ? Span<const PreviewBoneOffset>() : pose_->Offsets();
    Array<PreviewBoneOffset> offsets(allocator_);
    if (!wanted.IsEmpty()) {
        auto ready = ReadBones(*mesh);
        if (ready) {
            ready = offsets.TryReserve(wanted.Size());
        }

        if (!ready) {
            return Result<bool>::Failure(ready.Error());
        }
    }

    for (const PreviewBoneOffset& offset : wanted) {
        if (const uint32* const bone = bones_.Find(offset.bone)) {
            (void)offsets.TryPushBack(
                {.bone = mesh->bones.BoneName(*bone), .offset = offset.offset});
        }
    }

    // 넣은 적도 넣을 것도 없으면 자세를 다시 구하지 않는다.
    const bool changes = !offsets.IsEmpty() || !component.PreviewBoneOffsets().IsEmpty();
    if (changes) {
        const Array<PreviewBoneOffset>& next = offsets;
        if (auto set = component.SetPreviewBoneOffsets(next.View()); !set) {
            return Result<bool>::Failure(set.Error());
        }
    }

    written_ = true;
    writtenPaused_ = paused;
    writtenRevision_ = revision;
    writtenGeneration_ = mesh->generation;
    writtenCount_ = offsets.Size();
    return Result<bool>::Success(changes);
}

Result<void> PreviewBonePoseWriter::ReadBones(const SkinnedMeshShared& mesh) noexcept {
    if (bonesRead_ && bonesGeneration_ == mesh.generation) {
        return Result<void>::Success();
    }

    bonesRead_ = false;
    bones_.Clear();
    // 가상 본은 자세를 받지 않는다.
    const uint32 count = mesh.bones.RawBoneCount();
    if (auto reserved = bones_.Reserve(count); !reserved) {
        return reserved;
    }

    for (uint32 bone = 0; bone < count; ++bone) {
        const auto name = FindSkinnedBoneName(mesh, bone, names_);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!name.Value().IsNone()) {
            if (const auto added = bones_.FindOrAdd(name.Value(), bone); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    bonesGeneration_ = mesh.generation;
    bonesRead_ = true;
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
