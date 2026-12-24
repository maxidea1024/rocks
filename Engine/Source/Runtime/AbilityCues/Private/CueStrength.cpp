#include <AbilityCues/CueStrength.h>

namespace rocks {

float CueStrength::At(float magnitude) const noexcept {
    return minimum + (maximum - minimum) * magnitude;
}

} // namespace rocks
