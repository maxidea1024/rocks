#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>
#include <TextLayout/IdentifierBreaks.h>

// 식별자 줄바꿈 자리의 시험이다(UE FCamelCaseBreakIterator와 같은 자리 — PopulateBreakPointsArray).
namespace identifier_breaks_tests_file {

using namespace rocks;

// value를 나눌 수 있는 자리마다 '|'를 넣은 글이 expected인가다.
bool SplitsInto(StringView value, StringView expected) noexcept {
    SystemAllocator allocator;
    String split(allocator);
    for (usize at = 0; at < value.ByteCount(); ++at) {
        if (text::IsIdentifierBreak(value, at) && !split.TryAppend("|")) {
            return false;
        }

        if (!split.TryAppend(value.SliceBytes(at, 1))) {
            return false;
        }
    }

    return split.View() == expected;
}

TEST(TextLayout_IdentifierBreaks) {
    CHECK(SplitsInto("StaticMesh", "Static|Mesh"));
    CHECK(SplitsInto("ICUBreakIterator", "ICU|Break|Iterator"));
    CHECK(SplitsInto("M_Rock_Ext", "M|_|Rock|_|Ext"));
    CHECK(SplitsInto("lowercase", "lowercase"));
    CHECK(SplitsInto("UPPER", "UPPER"));
    // 숫자는 붙어 있는 글자와 한 단어다.
    CHECK(SplitsInto("D3D11Func", "D3D11|Func"));
    CHECK(SplitsInto("Vector2dToString", "Vector2d|To|String"));
    CHECK(SplitsInto("Rock01", "Rock01"));
    // 공백 옆은 보통 줄바꿈 규칙이 정한다.
    CHECK(SplitsInto("My Mesh", "My Mesh"));
    CHECK(SplitsInto("Rock(1)", "Rock|(|1|)"));
    CHECK(SplitsInto("", ""));
}

TEST(TextLayout_IdentifierBreaksOutsideAscii) {
    // 돌담Rock_돌: 한글 음절은 세 byte다.
    constexpr StringView Name = "\xEB\x8F\x8C\xEB\x8B\xB4Rock_\xEB\x8F\x8C";
    CHECK(!text::IsIdentifierBreak(Name, 3));
    CHECK(text::IsIdentifierBreak(Name, 6));
    CHECK(text::IsIdentifierBreak(Name, 10) && text::IsIdentifierBreak(Name, 11));
    CHECK(!text::IsIdentifierBreak(Name, 0));
    CHECK(!text::IsIdentifierBreak(Name, Name.ByteCount()));
    CHECK(!text::IsIdentifierBreak(Name, Name.ByteCount() + 1));
}

} // namespace identifier_breaks_tests_file
