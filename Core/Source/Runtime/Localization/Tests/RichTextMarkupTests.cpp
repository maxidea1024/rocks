#include <Core/Memory/SystemAllocator.h>
#include <Localization/RichTextMarkup.h>
#include <TestSupport/Test.h>

// 리치 텍스트 마크업 시험이다(Docs/Design/UiToolkit 27.2절 UW4r3): 범위·자체 닫힘·</>·</Name>·중첩,
// 이스케이프, 잘못된 마크업은 글자 그대로, 줄을 넘는 범위.

using namespace rocks;
namespace rich_text_markup_tests_file {

TEST(RichTextMarkup_ParsesRangesSelfClosingAndNesting) {
    SystemAllocator allocator;
    RichTextMarkup markup(allocator);
    REQUIRE(markup.Parse("a<b>x<i k=\"v\">y</>z</b><icon src=\"S\" size=\"16\"/>\nw"));
    CHECK(markup.Plain() == "axyz\nw");
    const auto tags = markup.Tags();
    REQUIRE(tags.Size() == 3);
    CHECK(markup.Name(tags[0]) == "b" && tags[0].begin == 1 && tags[0].end == 4);
    CHECK(tags[0].parent == RichTextMarkup::NoParent);
    CHECK(markup.Name(tags[1]) == "i" && tags[1].begin == 2 && tags[1].end == 3);
    CHECK(tags[1].parent == 0 && markup.FindAttribute(tags[1], "k") == Optional<StringView>("v"));
    CHECK(markup.Name(tags[2]) == "icon" && tags[2].selfClosing && tags[2].begin == 4);
    CHECK(markup.FindAttribute(tags[2], "size") == Optional<StringView>("16"));
    CHECK(!markup.FindAttribute(tags[2], "alt"));
    // 범위는 줄을 넘어도 된다.
    REQUIRE(markup.Parse("<b>one\ntwo</>"));
    CHECK(markup.Plain() == "one\ntwo" && markup.Tags()[0].end == 7);
}

TEST(RichTextMarkup_UnescapesBodyAndAttributes) {
    SystemAllocator allocator;
    RichTextMarkup markup(allocator);
    REQUIRE(markup.Parse("&lt;tag&gt; &amp; &quot; &nbsp; <a href=\"x&amp;y&quot;\">z</>"));
    CHECK(markup.Plain() == "<tag> & \" &nbsp; z");
    CHECK(markup.FindAttribute(markup.Tags()[0], "href") == Optional<StringView>("x&y\""));
}

TEST(RichTextMarkup_KeepsMalformedTagsAsText) {
    SystemAllocator allocator;
    RichTextMarkup markup(allocator);
    // > 없는 <, 속성 문법 오류(값 없음·작은따옴표·속성 사이 공백 없음), 짝 없는 닫음.
    const StringView cases[] = {"a < b", "<b x>t</>", "<b x='1'>t</>", "<b x=\"1\"y=\"2\">t</>",
                                "t</>",  "t</b>"};
    for (const StringView input : cases) {
        REQUIRE(markup.Parse(input));
        CHECK(markup.Plain() == input && markup.Tags().IsEmpty());
    }

    // 탭 구분은 허용한다.
    REQUIRE(markup.Parse("<b\tx=\"1\">t</>"));
    CHECK(markup.Plain() == "t" && markup.Tags().Size() == 1);
    // 끝까지 닫히지 않은 여는 태그는 글자다.
    REQUIRE(markup.Parse("<b>open"));
    CHECK(markup.Plain() == "<b>open" && markup.Tags().IsEmpty());
    // </b>는 가장 안쪽이 b일 때만 닫는다: <b><i>x</b></i> → </b>는 글자, i가 닫히고 b는 글자.
    REQUIRE(markup.Parse("<b><i>x</b></i>"));
    CHECK(markup.Plain() == "<b>x</b>");
    REQUIRE(markup.Tags().Size() == 1);
    CHECK(markup.Name(markup.Tags()[0]) == "i" && markup.Tags()[0].begin == 3 &&
          markup.Tags()[0].end == 8);
    // 이름 있는 닫는 태그.
    REQUIRE(markup.Parse("<Warn>w</Warn>"));
    CHECK(markup.Plain() == "w" && markup.Tags().Size() == 1);
    // 잘못된 UTF-8은 실패이고 앞 결과를 둔다.
    CHECK(markup.Parse(StringView("\xFF", 1)).Error() == ErrorCode::InvalidArgument);
    CHECK(markup.Plain() == "w");
}

} // namespace rich_text_markup_tests_file
