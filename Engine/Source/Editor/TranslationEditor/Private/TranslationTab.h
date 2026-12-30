#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 번역 목록의 탭이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙" — UE Translation Editor의
// Untranslated·Needs Review·Completed와 모두 보기). 값이 곧 탭의 자리다.
enum class TranslationTab : uint8 {
    All,
    // 번역이 없다.
    Untranslated,
    // 확인 필요, 낡음, 확정 전, 거부다.
    NeedsReview,
    // 번역함과 검수함이다.
    Completed
};

inline constexpr usize TranslationTabCount = 4;

} // namespace rocks::editor
