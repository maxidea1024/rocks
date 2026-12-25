#include <AnimationGraph/AnimationPoseSpace.h>

namespace rocks {

Optional<AnimationPoseSpace> ResolveAnimationPoseSpace(AnimationPoseRule rule,
                                                       Span<const AnimationPoseSpace> inputs,
                                                       AnimationPoseSpace asset) noexcept {
    using Space = AnimationPoseSpace;
    const auto mismatch = Optional<Space>();
    switch (rule) {
    case AnimationPoseRule::Pose:
        for (const Space input : inputs) {
            if (input != Space::Pose) {
                return mismatch;
            }
        }

        return Optional<Space>(Space::Pose);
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
    }

    return mismatch;
}

} // namespace rocks
