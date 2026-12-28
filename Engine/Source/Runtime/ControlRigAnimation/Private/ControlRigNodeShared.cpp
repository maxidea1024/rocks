#include "ControlRigNodeShared.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <ControlRig/ControlRigBone.h>
#include <ControlRig/RigProgram.h>
#include <ControlRigAnimation/ControlRigNodeAsset.h>
#include <Core/Move.h>

namespace rocks {

namespace control_rig_node_shared {

constexpr bool IsSameType(AnimationRigVariableType pin, RigValueType variable) noexcept {
    return static_cast<uint8>(pin) == static_cast<uint8>(variable);
}

static_assert(IsSameType(AnimationRigVariableType::Bool, RigValueType::Bool) &&
              IsSameType(AnimationRigVariableType::Int, RigValueType::Int) &&
              IsSameType(AnimationRigVariableType::Float, RigValueType::Float) &&
              IsSameType(AnimationRigVariableType::Name, RigValueType::Name) &&
              IsSameType(AnimationRigVariableType::Vec2, RigValueType::Vec2) &&
              IsSameType(AnimationRigVariableType::Vec3, RigValueType::Vec3) &&
              IsSameType(AnimationRigVariableType::Rotator, RigValueType::Rotator) &&
              IsSameType(AnimationRigVariableType::Quaternion, RigValueType::Quaternion) &&
              IsSameType(AnimationRigVariableType::Transform, RigValueType::Transform));

// 핀을 쓸 수 없는 까닭이다. 쓸 수 있으면 nullptr이다.
const char* ProblemOf(const RigProgram& program, uint32 index,
                      AnimationRigVariableType type) noexcept {
    if (index == RigProgram::NoIndex) {
        return "the control rig has no such variable";
    }

    const RigProgram::Variable& variable = program.Variables()[index];
    if (!variable.isPublic) {
        return "the variable of the control rig is not public";
    }

    return variable.isArray || !IsSameType(type, variable.type)
               ? "the variable of the control rig has another type"
               : nullptr;
}

} // namespace control_rig_node_shared

Result<void> ControlRigNodeShared::Bind(AnimationBindContext& context,
                                        const ControlRigNodeSettings& settings) noexcept {
    const ControlRigNodeAsset* const asset = context.NodeAsset<ControlRigNodeAsset>(settings.rig);
    if (asset == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!asset->Rig()) {
        return context.WarnProblem("the control rig cannot be run; the node passes its input "
                                   "through");
    }

    rig_ = asset->Rig();
    if (auto made = MakeBones(context); !made) {
        if (made.Error() == ErrorCode::OutOfMemory) {
            return made;
        }

        rig_ = {};
        return context.WarnProblem("the skeleton of the mesh cannot be used by a control rig; the "
                                   "node passes its input through");
    }

    if (auto warned = WarnMissingBones(context); !warned) {
        return warned;
    }

    return FindVariables(context, settings);
}

Result<void> ControlRigNodeShared::MakeBones(AnimationBindContext& context) noexcept {
    const PoseSkeleton& bones = context.Bones();
    Array<ControlRigBone> list(allocator_);
    if (auto reserved = list.TryReserve(bones.BoneCount() + bones.Sockets().Size()); !reserved) {
        return reserved;
    }

    const Span<const Transform3f> reference = bones.ReferenceLocal();
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        const ControlRigBone entry{bones.BoneName(bone), bones.ParentIndex(bone),
                                   reference[bone].ToTransform3d(), false};
        if (auto added = list.TryPushBack(entry); !added) {
            return added;
        }
    }

    for (const PoseSocket& socket : bones.Sockets()) {
        // 본이 없는 소켓은 메시를 읽을 때 알렸다.
        if (socket.bone < 0) {
            continue;
        }

        const ControlRigBone entry{socket.name, socket.bone, socket.local.ToTransform3d(), true};
        if (auto added = list.TryPushBack(entry); !added) {
            return added;
        }
    }

    auto made = ControlRigBones::Create(list.View(), context.CurveNames(), allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    bones_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> ControlRigNodeShared::WarnMissingBones(AnimationBindContext& context) const noexcept {
    for (const uint32 element : rig_->skeletonBones) {
        const Name name = rig_->hierarchy.Key(element).name;
        if (bones_->Find(name) != ControlRigBones::NoBone) {
            continue;
        }

        if (auto warned = context.WarnMissingBone(name); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigNodeShared::FindVariables(AnimationBindContext& context,
                                                 const ControlRigNodeSettings& settings) noexcept {
    for (const RigVariablePinSettings& pin : settings.variables) {
        uint32 index = rig_->program->FindVariable(pin.name);
        const char* const problem =
            control_rig_node_shared::ProblemOf(*rig_->program, index, pin.type);
        if (problem != nullptr) {
            index = RigProgram::NoIndex;
            if (auto warned = context.WarnProblem(problem, pin.name); !warned) {
                return warned;
            }
        }

        if (auto added = variables_.TryPushBack(index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
