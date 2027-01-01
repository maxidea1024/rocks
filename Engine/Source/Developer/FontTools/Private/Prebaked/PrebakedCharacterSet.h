#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Font/PrebakedFontImportOptions.h>

// 미리 구운 글꼴에 넣을 문자를 고른다(Docs/Design/Font 16.4절).
namespace rocks::prebaked_font {

// 글꼴에 없는 문자를 그리는 자리다. 고르지 않아도 늘 굽는다.
inline constexpr uint32 MissingCharacter = 0x7F;

struct CharacterSet {
    explicit CharacterSet(Allocator& allocator) noexcept : codePoints(allocator), named(allocator) {
    }

    // 구울 문자다. MissingCharacter도 들어 있다. 오름차순이고 겹치지 않는다.
    Array<uint32> codePoints;
    // 그 가운데 사용자가 이름을 대고 고른 것(characters와 문자 파일)이다. 글꼴에 없으면 알린다.
    // 구간에는 글꼴이 갖지 않는 문자가 늘 있어 넣지 않는다. 순서는 위와 같다.
    Array<uint32> named;
};

// options와 문자 파일 files에서 문자를 고른다. 까닭은 로그에 적는다. 오류: 뒤집히거나 유니코드를
// 벗어난 구간 InvalidArgument, UTF-8이 아닌 글 CorruptData, 할당 실패.
ROCKS_FONTTOOLS_API Result<void> SelectCharacters(const PrebakedFontImportOptions& options,
                                                  Span<const AssetImportSource> files,
                                                  CharacterSet& out) noexcept;

// 뒤집히지 않았고 유니코드 안인 구간인지다.
bool IsValidCodePointRange(const FontCodePointRange& range) noexcept;

// 글자가 없으면 사용자에게 알릴 문자인지다. 제어 문자와 서식 문자는 글꼴에 없는 것이 보통이다.
ROCKS_FONTTOOLS_API bool IsExpectedInFont(uint32 codePoint) noexcept;

// 그렸는데 잉크가 없어도 되는 문자인지다(공백류, 제어 문자, 서식 문자).
ROCKS_FONTTOOLS_API bool MayBeBlank(uint32 codePoint) noexcept;

} // namespace rocks::prebaked_font
