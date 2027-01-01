#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 유니코드 블록(UCD Blocks.txt)의 이름과 구간이다(UE FUnicodeBlockRange 대응).
//
// 언제 쓰나: 사람이 문자 구간을 이름으로 고르게 할 때. 예: 글꼴 편집기의 문자 구간 콤보.
// 문자가 어느 문자 체계의 것인지는 블록이 아니라 GetScript(Core/Text/Unicode.h)로 본다. 한 문자
// 체계가 여러 블록에 흩어져 있고, 한 블록에 여러 문자 체계가 섞이기도 한다.
//
// 사용 예:
//   for (const UnicodeBlock& block : UnicodeBlocks()) { AddOption(block.name); }
//   const UnicodeBlock* hangul = FindUnicodeBlock(0xAC00, 0xD7AF);   // "Hangul Syllables"
//
// 데이터: Unicode 18.0.0 UCD에서 생성한 표(Private/Text/UnicodeBlockTable.generated.h). 설계:
// Docs/Design/CoreDataFoundations.ko.md 1.7절.
namespace rocks {

// 블록 하나다. first와 last를 모두 포함한다. name은 정적 수명이고 유니코드의 공식 영어 이름이라
// 번역하지 않는다. 구간에는 아직 할당되지 않은 코드 포인트도 들어 있다.
struct UnicodeBlock {
    StringView name;
    char32_t first = 0;
    char32_t last = 0;
};

// 모든 블록이다. first의 오름차순이고 서로 겹치지 않는다(블록에 들지 않는 코드 포인트도 있다).
// 정적 수명이다.
ROCKS_CORE_API Span<const UnicodeBlock> UnicodeBlocks() noexcept;

// 처음과 끝이 모두 같은 블록이다. 없으면 null이다. 한쪽만 같은 구간은 찾지 않는다.
// 예: FindUnicodeBlock(0x0000, 0x007F)->name == "Basic Latin", FindUnicodeBlock(0x0020, 0x007F)는
// null.
ROCKS_CORE_API const UnicodeBlock* FindUnicodeBlock(char32_t first, char32_t last) noexcept;

} // namespace rocks
