#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 번역 목록의 열이다. 값이 곧 헤더에서의 자리다.
enum class TranslationColumn : uint8 {
    State,
    Key,
    Source,
    Translation
};

// 번역 목록의 정렬이다(Docs/Design/Localization 7.10절). 키는 byte 순, 원문과 번역은 화면 언어의
// 순서, 상태는 할 일이 먼저다. 값이 같으면 키 순이다.
struct TranslationSortOrder {
    TranslationColumn column = TranslationColumn::Key;
    // 참이면 전체를 거꾸로 놓는다.
    bool descending = false;

    bool operator==(const TranslationSortOrder&) const noexcept = default;
};

} // namespace rocks::editor
