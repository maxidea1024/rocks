#include "ControlRigNodeShared.h"

#include "ControlRigMeshBones.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <ControlRig/ControlRigData.h>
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
const char* ProblemOf(const ControlRigData& rig, uint32 index,
                      AnimationRigVariableType type) noexcept {
    if (index == RigProgram::NoIndex) {
        return "the control rig has no such variable";
    }

    const ControlRigModuleRig::Variable variable = rig.Variable(index);
    if (!variable.isPublic) {
        return "the variable of the control rig is not public";
    }

    if (rig.ReceivesValue(index)) {
        return "the variable of the control rig gets its value from another variable";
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
    auto made = detail::MakeMeshRigBones(context.Bones(), context.CurveNames(), allocator_);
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
        uint32 index = rig_->FindVariable(pin.name);
        const char* const problem = control_rig_node_shared::ProblemOf(*rig_, index, pin.type);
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
