#include "QueuedAbilityCue.h"

#include <AbilityCues/CuePlayContext.h>

namespace rocks {

AbilityCueEvent CuePlayContext::Event() const noexcept {
    return cue_.event;
}

tags::TagId CuePlayContext::Tag() const noexcept {
    return cue_.tag;
}

AssetId CuePlayContext::Cue() const noexcept {
    return asset_;
}

ObjectHandle CuePlayContext::Component() const noexcept {
    return cue_.component;
}

ObjectHandle CuePlayContext::Target() const noexcept {
    return cue_.target;
}

const AbilityCueParameters& CuePlayContext::Parameters() const noexcept {
    return cue_.parameters;
}

} // namespace rocks
