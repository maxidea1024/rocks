#include <Abilities/EffectExecutionContext.h>
#include <Core/Math/RandomStream.h>

namespace rocks {

float EffectExecutionContext::RandomFloat() const noexcept {
    return random_.NextFloat01();
}

} // namespace rocks
