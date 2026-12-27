#include "AnimationCallMatch.h"

#include <AnimationGraph/AnimationGraphProgram.h>

namespace rocks {

AnimationLayerResult MatchAnimationCall(const AnimationGraphProgram& called,
                                        const AnimationCallSettings& call) noexcept {
    for (const AnimationInputPoseNode& input : called.InputPoses()) {
        bool given = false;
        for (const Name name : call.inputs) {
            given = given || name == input.name;
        }

        if (!given) {
            return {AnimationLayerStatus::ExtraInput, input.name};
        }
    }

    for (const AnimationCallValue& value : call.parameters) {
        const uint32 parameter = called.FindParameter(value.name);
        if (parameter == called.Parameters().Size()) {
            return {AnimationLayerStatus::MissingParameter, value.name};
        }

        if (called.Parameters()[parameter].type != value.type) {
            return {AnimationLayerStatus::ParameterType, value.name};
        }
    }

    return AnimationLayerResult();
}

} // namespace rocks
