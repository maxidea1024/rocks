#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationRuntime/Composition/AnimationSlotGroups.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

const AnimationBoneMask* AnimationBindContext::FindMask(Name name) const noexcept {
    for (const AnimationBoneMask& mask : mesh_.masks) {
        if (mask.name == name) {
            return &mask;
        }
    }

    return nullptr;
}

const Name* AnimationBindContext::FindSlotGroup(Name slot) const noexcept {
    return FindAnimationSlotGroupName(mesh_.slotGroups, slot);
}

Result<void> AnimationBindContext::AddSlot(Name slot) noexcept {
    for (const Name added : slots_) {
        if (added == slot) {
            return Result<void>::Success();
        }
    }

    return slots_.TryPushBack(slot);
}

Result<void> AnimationBindContext::WarnMissingBone(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingBone, name);
}

Result<void> AnimationBindContext::WarnMissingMask(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingMask, name);
}

Result<void> AnimationBindContext::WarnMissingSlot(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingSlot, name);
}

Result<void> AnimationBindContext::WarnMissingBlendProfile(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingBlendProfile, name);
}

Result<void> AnimationBindContext::Warn(AnimationGraphWarningKind kind, Name name) noexcept {
    AnimationGraphWarning warning;
    warning.kind = kind;
    warning.index = node_;
    warning.name = name;
    return warnings_.TryPushBack(warning);
}

AnimationGraphBinding::~AnimationGraphBinding() noexcept {
    while (boundNodes_ > 0) {
        --boundNodes_;
        const AnimationPoseNode& pose = data_->program->Poses()[boundNodes_];
        const AnimationPoseFunctions& functions = data_->program->PoseFunctions(pose);
        if (functions.unbind != nullptr) {
            functions.unbind(shared_.At(pose.sharedOffset));
        }
    }
}

AnimationPoseNodeData AnimationGraphBinding::NodeData(uint32 node) const noexcept {
    const AnimationPoseNode& pose = data_->program->Poses()[node];
    AnimationPoseNodeData data;
    data.settings = pose.settings;
    if (data_->program->PoseFunctions(pose).sharedSize != 0) {
        data.shared = shared_.At(pose.sharedOffset);
    }

    return data;
}

Result<void> AnimationGraphBinding::Bind(const AnimationGraphMesh& mesh) noexcept {
    if (auto bound = BindClips(mesh); !bound) {
        return bound;
    }

    return BindNodes(mesh);
}

Result<void> AnimationGraphBinding::BindClips(const AnimationGraphMesh& mesh) noexcept {
    Allocator& allocator = warnings_.GetAllocator();
    Array<SharedAnimationClipWarning> clipWarnings(allocator);
    const auto addWarnings = [&](AnimationGraphWarningKind kind, uint32 index) noexcept {
        for (const SharedAnimationClipWarning& clip : clipWarnings) {
            AnimationGraphWarning warning;
            warning.kind = kind;
            warning.index = index;
            warning.clip = clip;
            if (auto added = warnings_.TryPushBack(warning); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };

    if (auto bound =
            BindSharedAnimationClips(*mesh.bones, data_->clips.View(), clips_, clipWarnings);
        !bound) {
        return bound;
    }

    if (auto added = addWarnings(AnimationGraphWarningKind::Clip, 0); !added) {
        return added;
    }

    for (uint32 index = 0; index < data_->blends.Size(); ++index) {
        Array<ClipBinding> bindings(allocator);
        if (auto bound = BindSharedAnimationClips(*mesh.bones, data_->blends[index]->clips.View(),
                                                  bindings, clipWarnings);
            !bound) {
            return bound;
        }

        if (auto added = blends_.TryPushBack(Move(bindings)); !added) {
            return added;
        }

        if (auto added = addWarnings(AnimationGraphWarningKind::BlendClip, index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphBinding::BindNodes(const AnimationGraphMesh& mesh) noexcept {
    const AnimationGraphProgram& program = *data_->program;
    if (auto allocated = shared_.Allocate(program.SharedLayout()); !allocated) {
        return allocated;
    }

    for (const AnimationPoseNode& pose : program.Poses()) {
        const AnimationPoseFunctions& functions = program.PoseFunctions(pose);
        if (functions.bind != nullptr) {
            AnimationBindContext context(mesh, boundNodes_, warnings_, slots_);
            if (auto bound = functions.bind(context, pose.settings, warnings_.GetAllocator(),
                                            shared_.At(pose.sharedOffset));
                !bound) {
                return bound;
            }
        }

        ++boundNodes_;
    }

    return Result<void>::Success();
}

Result<SharedPtr<const AnimationGraphBinding>>
BindAnimationGraph(SharedPtr<const AnimationGraphData> data, const AnimationGraphMesh& mesh,
                   Allocator& allocator) noexcept {
    using Binding = SharedPtr<const AnimationGraphBinding>;
    ROCKS_ASSERT(data && data->program && mesh.bones && mesh.skeletonBones);
    if (!(data->skeleton == mesh.skeleton)) {
        return Result<Binding>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<AnimationGraphBinding>::TryMake(allocator, allocator);
    if (!made) {
        return Result<Binding>::Failure(made.Error());
    }

    AnimationGraphBinding& binding = *made.Value();
    binding.data_ = Move(data);
    binding.bones_ = mesh.bones;
    binding.skeletonBones_ = mesh.skeletonBones;
    if (auto bound = binding.Bind(mesh); !bound) {
        return Result<Binding>::Failure(bound.Error());
    }

    return Result<Binding>::Success(Binding(Move(made.Value())));
}

} // namespace rocks
