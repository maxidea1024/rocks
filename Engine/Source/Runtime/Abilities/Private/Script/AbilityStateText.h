#pragma once

#include <Abilities/Save/AbilitySaveState.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::detail {

// 상태와 AbilityStateData의 글 사이의 변환이다(Docs/Design/Abilities 10.3절).
struct ROCKS_ABILITIES_API AbilityStateText {
    // 오류: 할당 실패, Record의 크기 한도를 넘으면 CapacityExceeded. 실패하면 out은 그대로다.
    static Result<void> Write(World& world, const AbilitySaveState& state, String& out) noexcept;

    // 오류: 글이 깨졌으면 CorruptData, 더 새로운 형식이면 Unsupported, 할당 실패.
    static Result<AbilitySaveState> Read(World& world, StringView text) noexcept;
};

} // namespace rocks::detail
