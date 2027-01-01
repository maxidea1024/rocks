#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Core/Text/UnicodeBlocks.h>
#include <Font/FontCodePointRange.h>

namespace rocks::editor {

// 문자 구간 칸의 블록 목록이다(Docs/Design/Font 17.5절). Unicode 블록을 이름순으로 둔다. 패널
// 하나가 만들어 모든 칸이 함께 쓴다.
//
// 사용 예:
//   CharacterBlockChoices blocks(allocator);
//   if (auto built = blocks.Build(); !built) { return built; }
//   (void)combo->SetOptions(blocks.Names(), blocks.IndexOf(range));
class CharacterBlockChoices final {
public:
    explicit CharacterBlockChoices(Allocator& allocator) noexcept;

    // 목록을 만든다. 오류: 할당 실패.
    Result<void> Build() noexcept;

    // 이름순 이름이다.
    Span<const StringView> Names() const noexcept {
        return names_.View();
    }

    // index 번째 블록의 구간이다.
    FontCodePointRange RangeAt(usize index) const noexcept;

    // 처음과 끝이 range와 모두 같은 블록의 번호다. 없으면 -1이다(칸은 "Custom"을 보인다).
    int32 IndexOf(const FontCodePointRange& range) const noexcept;

private:
    Array<const UnicodeBlock*> blocks_;
    Array<StringView> names_;
};

// 구간의 툴팁이다. 예: "Hangul Syllables (0xac00 - 0xd7a3)". 이름이 없으면 구간만 쓴다. 오류: 할당
// 실패.
Result<void> WriteCharacterRangeToolTip(StringView block, const FontCodePointRange& range,
                                        String& out) noexcept;

} // namespace rocks::editor
