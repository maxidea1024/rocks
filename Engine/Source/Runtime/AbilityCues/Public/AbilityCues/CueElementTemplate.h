#pragma once

#include <AbilityCues/CueConditionTemplate.h>
#include <AbilityCues/CuePlacementTemplate.h>
#include <AbilityCues/CueRuntimeElement.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>

namespace rocks {

// 연출 에셋의 항목 하나의 실행 값이다(Docs/Design/Abilities 8.4절).
struct CueElementTemplate {
    // 비면 에셋의 것을 쓴다.
    Optional<CueConditionTemplate> condition{};
    Optional<CuePlacementTemplate> placement{};
    UniquePtr<CueRuntimeElement> runtime{};
};

} // namespace rocks
