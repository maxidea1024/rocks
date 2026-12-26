#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sparks가 갖고 다니는 능력 체계의 상태다(Docs/Design/Abilities 10.3절).
// AbilitySystemComponent의 SaveState가 주고 RestoreState가 받는다. C++는 AbilitySaveState를 쓴다.
//
// 사용 예(Sparks):
//   class HeroSave : SaveData {
//       @save var Powers: AbilityStateData;
//   }
ROCKS_STRUCT(ScriptType)
struct AbilityStateData {
    ROCKS_GENERATED_BODY()

    explicit AbilityStateData(Allocator& allocator) noexcept : data(allocator) {
    }

    // 상태를 적은 글이다. 고치지 않는다. 비면 상태가 없다.
    ROCKS_PROPERTY(ScriptWritable) String data;
};

} // namespace rocks
