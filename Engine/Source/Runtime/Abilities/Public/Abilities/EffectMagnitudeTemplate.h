#pragma once

#include <Abilities/AttributeMagnitudeTemplate.h>
#include <Abilities/CalculatedMagnitudeTemplate.h>
#include <Abilities/CallerMagnitudeTemplate.h>
#include <Abilities/LeveledMagnitudeTemplate.h>
#include <Core/Variant.h>

namespace rocks {

// EffectMagnitude의 실행 값이다(Docs/Design/Abilities 3.4절). 종류마다 대안 하나다.
using EffectMagnitudeTemplate = Variant<LeveledMagnitudeTemplate, AttributeMagnitudeTemplate,
                                        CallerMagnitudeTemplate, CalculatedMagnitudeTemplate>;

} // namespace rocks
