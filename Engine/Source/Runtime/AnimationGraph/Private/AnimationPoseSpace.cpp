#include <AnimationGraph/AnimationPoseSpace.h>

namespace rocks {

namespace animation_pose_space {

bool AreAllPoses(Span<const AnimationPoseSpace> inputs) noexcept {
    for (const AnimationPoseSpace input : inputs) {
        if (input != AnimationPoseSpace::Pose) {
            return false;
        }
    }

    return true;
}

} // namespace animation_pose_space

Optional<AnimationPoseSpace> ResolveAnimationPoseSpace(AnimationPoseRule rule,
                                                       Span<const AnimationPoseSpace> inputs,
                                                       AnimationPoseSpace asset) noexcept {
    using Space = AnimationPoseSpace;
    const auto mismatch = Optional<Space>();
    switch (rule) {
    case AnimationPoseRule::Pose:
        return animation_pose_space::AreAllPoses(inputs) ? Optional<Space>(Space::Pose) : mismatch;
    case AnimationPoseRule::AnyAdditive:
        return inputs.IsEmpty() ? Optional<Space>(Space::AnyAdditive) : mismatch;
    case AnimationPoseRule::Asset:
        return inputs.IsEmpty() ? Optional<Space>(asset) : mismatch;
    case AnimationPoseRule::SameAsInputs: {
        if (inputs.IsEmpty()) {
            return mismatch;
        }

        Space result = inputs[0];
        for (const Space input : inputs) {
            const bool eitherAny = (input == Space::AnyAdditive && result != Space::Pose) ||
                                   (result == Space::AnyAdditive && input != Space::Pose);
            if (input != result && !eitherAny) {
                return mismatch;
            }

            result = result == Space::AnyAdditive ? input : result;
        }

        return Optional<Space>(result);
    }
    case AnimationPoseRule::ApplyAdditive:
        for (usize index = 0; index < inputs.Size(); ++index) {
            if ((inputs[index] == Space::Pose) != (index == 0)) {
                return mismatch;
            }
        }

        return inputs.IsEmpty() ? mismatch : Optional<Space>(Space::Pose);
    case AnimationPoseRule::MakeLocalAdditive:
        return animation_pose_space::AreAllPoses(inputs) ? Optional<Space>(Space::LocalAdditive)
                                                         : mismatch;
    case AnimationPoseRule::MakeMeshAdditive:
        return animation_pose_space::AreAllPoses(inputs) ? Optional<Space>(Space::MeshAdditive)
                                                         : mismatch;
    }

    return mismatch;
}

} // namespace rocks
