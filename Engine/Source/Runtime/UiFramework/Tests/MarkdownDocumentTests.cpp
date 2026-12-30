#include <Core/Memory/LibraryHeap.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>
#include <UiFramework/Private/Text/Markdown/MarkdownTestAccess.h>
#include <UiFramework/Text/Markdown/MarkdownDocument.h>

// 마크다운 문서 모델 시험이다(Docs/Design/UiToolkit 28.2·28.9절 UW4m1): 블록 종류·중첩, 인라인
// 마크업, 이스케이프·주입 차단, 엔티티, 목록(빽빽·순서·작업), 표, 코드 블록(언어·탭), 줄바꿈, 자동
// 링크, 원문 HTML 정책, 그림(아이콘·대체 글·해석기), href 인코딩, slug, BOM·잘못된 UTF-8, 상한,
// 할당 실패.

namespace rocks::ui {

namespace {

// md4c가 표로 받는 열 수 상한이다(TABLE_MAXCOLCOUNT).
constexpr usize MarkdownTestMd4cMaxColumns = 128;
// 같은 제목을 되풀이하는 수다(slug 접미사가 base마다 이어지는지).
constexpr usize MarkdownTestRepeatedHeadings = 300;

struct MarkdownTestDocument {
    SystemAllocator allocator;
    MarkdownDocument document{allocator};

    bool Parse(StringView text) noexcept {
        return static_cast<bool>(document.Parse(text));
    }

    usize Count() const noexcept {
        return document.Blocks().Size();
    }

    const MarkdownBlock& At(usize index) const noexcept {
        return document.Blocks()[index];
    }

    StringView Markup(usize index) const noexcept {
        return document.Markup(At(index));
    }

    StringView Plain(usize index) const noexcept {
        return document.Plain(At(index));
    }

    // kind인 n번째 블록 번호다(없으면 MaxSize).
    usize Find(MarkdownBlockKind kind, usize nth = 0) const noexcept {
        for (usize i = 0; i < Count(); ++i) {
            if (At(i).kind == kind && nth-- == 0) {
                return i;
            }
        }

        return MaxSize;
    }
};

} // namespace

// 제목·문단과 인라인 강조·코드·취소선이 RichText 마크업이 된다.
TEST(UiFramework_MarkdownBlocksAndInlineMarkup) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("# Title\n\nSome *text* and **bold** `code` ~~gone~~.\n\n---\n"));
    REQUIRE(doc.Count() == 3);
    CHECK(doc.At(0).kind == MarkdownBlockKind::Heading && doc.At(0).level == 1);
    CHECK(doc.Markup(0) == "Title" && doc.document.Slug(doc.At(0)) == "title");
    CHECK(doc.At(1).kind == MarkdownBlockKind::Paragraph);
    CHECK(doc.Markup(1) == "Some <Italic>text</> and <Bold>bold</> <Code>code</> <Strike>gone</>.");
    CHECK(doc.Plain(1) == "Some text and bold code gone.");
    CHECK(doc.At(2).kind == MarkdownBlockKind::ThematicBreak);
    CHECK(doc.document.AccessibleText() == "Title\nSome text and bold code gone.");
    REQUIRE(doc.Parse("*`x`*"));
    CHECK(doc.Markup(0) == "<Italic><Code>x</></>");
    REQUIRE(doc.Parse(""));
    CHECK(doc.Count() == 0);
}

// 엔티티·원문 HTML·특수 문자는 풀이 뒤 한 곳에서 이스케이프된다 — RichText 태그를 만들 수 없다.
TEST(UiFramework_MarkdownEscapesEverythingOnce) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("&lt;Bold&gt;x&lt;/&gt; &lt;icon src=&quot;Common/Save&quot;/&gt; 1 < 2 & "
                      "\"q\""));
    CHECK(doc.Plain(0) == "<Bold>x</> <icon src=\"Common/Save\"/> 1 < 2 & \"q\"");
    CHECK(doc.Markup(0) == "&lt;Bold&gt;x&lt;/&gt; &lt;icon src=&quot;Common/Save&quot;/&gt; 1 "
                           "&lt; 2 &amp; &quot;q&quot;");
    // 원문 HTML 태그는 해석하지 않고 글자다.
    REQUIRE(doc.Parse("x <a id=\"y\">z</a>"));
    CHECK(doc.Markup(0) == "x &lt;a id=&quot;y&quot;&gt;z&lt;/a&gt;");
}

// 이름·두 code point·숫자 엔티티, 범위 밖 숫자는 U+FFFD, 8자리·모르는 이름은 글자 그대로다.
TEST(UiFramework_MarkdownDecodesEntities) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("&copy; &ngE; &#65; &#x42; &#0; &#xD800; &#1114112; &#12345678; &bogus;"));
    CHECK(doc.Plain(0) == "\xC2\xA9 \xE2\x89\xA7\xCC\xB8 A B \xEF\xBF\xBD \xEF\xBF\xBD "
                          "\xEF\xBF\xBD &#12345678; &bogus;");
}

// 목록: 빽빽한 항목은 암시 문단(tight), 순서 목록 시작 번호·구분자, 작업 항목, 깊이.
TEST(UiFramework_MarkdownListsAndTasks) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("- a\n- b\n  - c\n\n0) zero\n1) one\n"));
    const usize list = doc.Find(MarkdownBlockKind::List);
    REQUIRE(list != MaxSize);
    CHECK(!doc.At(list).ordered && doc.At(list).tight && doc.At(list).depth == 0);
    const usize first = doc.Find(MarkdownBlockKind::ListItem);
    REQUIRE(first != MaxSize && doc.At(first).parent == list && doc.At(first).depth == 1);
    const usize text = doc.Find(MarkdownBlockKind::Paragraph);
    CHECK(doc.At(text).tight && doc.At(text).parent == first && doc.Markup(text) == "a");
    const usize nested = doc.Find(MarkdownBlockKind::List, 1);
    REQUIRE(nested != MaxSize);
    CHECK(doc.At(nested).depth == 1);
    CHECK(doc.At(doc.Find(MarkdownBlockKind::ListItem, 2)).depth == 2);
    const usize ordered = doc.Find(MarkdownBlockKind::List, 2);
    REQUIRE(ordered != MaxSize);
    CHECK(doc.At(ordered).ordered && doc.At(ordered).start == 0 &&
          doc.At(ordered).delimiter == ')');
    CHECK(doc.At(doc.Find(MarkdownBlockKind::ListItem, 4)).number == 1);

    REQUIRE(doc.Parse("999999999. big\n"));
    CHECK(doc.At(doc.Find(MarkdownBlockKind::ListItem)).number == 999999999);

    REQUIRE(doc.Parse("- [x] done\n- [ ] todo\n\n1. [X] ordered task\n"));
    const usize done = doc.Find(MarkdownBlockKind::ListItem);
    CHECK(doc.At(done).task && doc.At(done).checked);
    CHECK(doc.At(doc.Find(MarkdownBlockKind::ListItem, 1)).task &&
          !doc.At(doc.Find(MarkdownBlockKind::ListItem, 1)).checked);
    const usize orderedTask = doc.Find(MarkdownBlockKind::ListItem, 2);
    CHECK(doc.At(orderedTask).ordered && doc.At(orderedTask).task && doc.At(orderedTask).checked);
}

// 빽빽한 목록 항목의 글 → 코드 → 글은 문단·코드·문단 셋이다(md4c는 P만 생략한다).
TEST(UiFramework_MarkdownTightItemKeepsBlockOrder) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("- a\n  ```\n  x\n  ```\n  b\n"));
    const usize item = doc.Find(MarkdownBlockKind::ListItem);
    REQUIRE(item != MaxSize);
    const usize before = doc.Find(MarkdownBlockKind::Paragraph);
    const usize code = doc.Find(MarkdownBlockKind::CodeBlock);
    const usize after = doc.Find(MarkdownBlockKind::Paragraph, 1);
    REQUIRE(before != MaxSize && code != MaxSize && after != MaxSize);
    CHECK(before < code && code < after);
    CHECK(doc.At(before).parent == item && doc.At(code).parent == item &&
          doc.At(after).parent == item);
    CHECK(doc.Markup(before) == "a" && doc.Markup(code) == "x" && doc.Markup(after) == "b");
}

// 표: 열 수·머리 줄·열 정렬, 셀 부족은 채우고 넘치는 셀은 버린다(md4c).
TEST(UiFramework_MarkdownTables) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("| a | b | c |\n|:--|:-:|--:|\n| 1 | 2 |\n| 3 | 4 | 5 | 6 |\n"));
    const usize table = doc.Find(MarkdownBlockKind::Table);
    REQUIRE(table != MaxSize);
    CHECK(doc.At(table).columns == 3);
    const usize head = doc.Find(MarkdownBlockKind::TableRow);
    CHECK(doc.At(head).header && !doc.At(doc.Find(MarkdownBlockKind::TableRow, 1)).header);
    const MarkdownAlignment expected[] = {MarkdownAlignment::Left, MarkdownAlignment::Center,
                                          MarkdownAlignment::Right};
    for (usize column = 0; column < 3; ++column) {
        const MarkdownBlock& cell = doc.At(doc.Find(MarkdownBlockKind::TableCell, column));
        CHECK(cell.column == column && cell.alignment == expected[column] && cell.header);
    }

    usize cells = 0;
    for (usize i = 0; i < doc.Count(); ++i) {
        cells += doc.At(i).kind == MarkdownBlockKind::TableCell ? 1 : 0;
    }

    CHECK(cells == 9);
    CHECK(doc.Markup(doc.Find(MarkdownBlockKind::TableCell, 5)).IsEmpty());
    CHECK(doc.Markup(doc.Find(MarkdownBlockKind::TableCell, 8)) == "5");

    // 빈 셀, 이스케이프한 \|는 셀 글자다.
    REQUIRE(doc.Parse("| a | b \\| c |\n|---|---|\n| | x |\n"));
    CHECK(doc.Plain(doc.Find(MarkdownBlockKind::TableCell, 1)) == "b | c");
    CHECK(doc.Plain(doc.Find(MarkdownBlockKind::TableCell, 2)).IsEmpty());
    CHECK(doc.Plain(doc.Find(MarkdownBlockKind::TableCell, 3)) == "x");

    // 열이 128개를 넘으면 md4c가 표로 보지 않는다(문단이다).
    StringBuilder<> wide(doc.allocator);
    for (usize i = 0; i < MarkdownTestMd4cMaxColumns + 1; ++i) {
        REQUIRE(wide.TryAppend("|a"));
    }

    REQUIRE(wide.TryAppend("|\n"));
    for (usize i = 0; i < MarkdownTestMd4cMaxColumns + 1; ++i) {
        REQUIRE(wide.TryAppend("|-"));
    }

    REQUIRE(wide.TryAppend("|\n"));
    REQUIRE(doc.Parse(wide.View()));
    CHECK(doc.Find(MarkdownBlockKind::Table) == MaxSize);
    CHECK(doc.Find(MarkdownBlockKind::Paragraph) != MaxSize);
}

// 코드 블록: 언어(md4c lang), md4c가 붙인 끝 줄바꿈은 떼고, 탭은 탭 정지로 펼친다.
TEST(UiFramework_MarkdownCodeBlocks) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("```cpp extra\nint\tx;\n\ty;\n```\n\n    indented\n"));
    const usize fenced = doc.Find(MarkdownBlockKind::CodeBlock);
    REQUIRE(fenced != MaxSize);
    CHECK(doc.document.Language(doc.At(fenced)) == "cpp");
    CHECK(doc.Markup(fenced) == "int x;\n    y;");
    const usize indented = doc.Find(MarkdownBlockKind::CodeBlock, 1);
    REQUIRE(indented != MaxSize);
    CHECK(doc.document.Language(doc.At(indented)).IsEmpty() && doc.Markup(indented) == "indented");
}

// hard break는 강제 줄바꿈, soft break·CRLF는 공백, 연속 공백은 하나다.
TEST(UiFramework_MarkdownBreaksAndWhitespace) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("a  \nb\\\nc\r\nd   e"));
    CHECK(doc.Plain(0) == "a\nb\nc d e");
}

// 자동 링크는 링크가 되고(www는 http://, 전자우편은 mailto:), href 속 엔티티는 풀려 다시
// 이스케이프된다. 비ASCII·공백은 percent-encoding, 빈 href는 글만이다.
TEST(UiFramework_MarkdownLinks) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("see https://example.com/x and www.example.org and me@example.com"));
    const StringView markup = doc.Markup(0);
    CHECK(markup.Contains("<a href=\"https://example.com/x\">https://example.com/x</>",
                          StringComparison::CaseSensitive));
    CHECK(markup.Contains("<a href=\"http://www.example.org\">", StringComparison::CaseSensitive));
    CHECK(markup.Contains("<a href=\"mailto:me@example.com\">", StringComparison::CaseSensitive));
    REQUIRE(doc.Parse("[x](https://e.com/?a=1&amp;b=2) [y](<https://e.com/a b>) "
                      "[z](https://e.com/\xED\x95\x9C) [w]() [v](https://e.com/50%25)"));
    CHECK(doc.Markup(0) == "<a href=\"https://e.com/?a=1&amp;b=2\">x</> "
                           "<a href=\"https://e.com/a%20b\">y</> "
                           "<a href=\"https://e.com/%ED%95%9C\">z</> w "
                           "<a href=\"https://e.com/50%25\">v</>");
}

// 원문 HTML: 주석은 숨기고(여러 줄 블록 포함), <br>은 강제 줄바꿈, 그 밖은 글자다.
TEST(UiFramework_MarkdownHtmlPolicy) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("a<!-- hidden -->b<br>c <span>x</span>"));
    CHECK(doc.Plain(0) == "ab\nc <span>x</span>");
    CHECK(!doc.Markup(0).Contains("hidden", StringComparison::CaseSensitive));
    REQUIRE(doc.Parse("<!--\nmulti\nline\n-->\n\ntext\n"));
    REQUIRE(doc.Count() == 1);
    CHECK(doc.Markup(0) == "text");
}

// 그림: icon: 스킴은 아이콘(alt는 평문 — 안쪽 강조를 버린다), 잘못된 경로·다른 그림은 Muted alt,
// 해석기가 있으면 그 마크업, 링크 속 그림도 된다.
TEST(UiFramework_MarkdownImages) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("![set *x*](icon:Common/Settings) ![bad](icon:../x) ![pic](pic.png)"));
    CHECK(doc.Markup(0) == "<icon src=\"Common/Settings\" alt=\"set x\"/> <Muted>bad</> "
                           "<Muted>pic</>");
    CHECK(doc.Plain(0) == "set x bad pic");
    REQUIRE(doc.Parse("[![a](icon:Common/Info)](https://e.com)"));
    CHECK(doc.Markup(0) == "<a href=\"https://e.com\"><icon src=\"Common/Info\" alt=\"a\"/></>");
    doc.document.SetImageResolver(MarkdownDocument::ImageResolver::CreateLambda(
        [](StringView src, StringView, String& markup) noexcept {
            return src == "pic.png" && static_cast<bool>(markup.TryAssign("<mdimage/>"));
        }));
    REQUIRE(doc.Parse("![pic](pic.png) ![other](other.png)"));
    CHECK(doc.Markup(0) == "<mdimage/> <Muted>other</>");

    // src 속 엔티티는 풀고, 그림 안 그림의 alt는 평문으로 이어진다.
    REQUIRE(
        doc.Parse("![x](icon:Common&#47;Save) ![a ![b](icon:Common/Info) c](icon:Common/Info)"));
    CHECK(doc.Markup(0) == "<icon src=\"Common/Save\" alt=\"x\"/> "
                           "<icon src=\"Common/Info\" alt=\"a b c\"/>");
}

// slug: 소문자·문장부호·기호 제거(유니코드 포함), 중복 접미사, 접미사 충돌, percent-encoding 찾기.
TEST(UiFramework_MarkdownHeadingSlugs) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("# Hello World\n# Hello World\n# Hello World-1\n# \xEB\xA7\x81\xED\x81\xAC"
                      "\xC2\xB7\xEC\x84\xA0\xED\x83\x9D\n# \xC3\x9Cn\xC3\xAF"
                      "code Title!\n"));
    REQUIRE(doc.Count() == 5);
    CHECK(doc.document.Slug(doc.At(0)) == "hello-world");
    CHECK(doc.document.Slug(doc.At(1)) == "hello-world-1");
    CHECK(doc.document.Slug(doc.At(2)) == "hello-world-1-1");
    CHECK(doc.document.Slug(doc.At(3)) == "\xEB\xA7\x81\xED\x81\xAC\xEC\x84\xA0\xED\x83\x9D");
    CHECK(doc.document.Slug(doc.At(4)) == "\xC3\xBCn\xC3\xAF"
                                          "code-title");
    CHECK(doc.document.FindHeading("hello-world-1") == 1);
    CHECK(doc.document.FindHeading("%C3%BCn%C3%AFcode-title") == 4);
    CHECK(doc.document.FindHeading("missing") == MarkdownDocument::NoParent);

    // 그림 문자(emoji)는 지운다(둘레 공백은 각각 '-'). 같은 제목이 많아도 접미사가 이어진다.
    REQUIRE(doc.Parse("# Hi \xF0\x9F\x98\x80 there\n"));
    CHECK(doc.document.Slug(doc.At(0)) == "hi--there");
    StringBuilder<> same(doc.allocator);
    for (usize i = 0; i < MarkdownTestRepeatedHeadings; ++i) {
        REQUIRE(same.TryAppend("# A\n"));
    }

    REQUIRE(doc.Parse(same.View()));
    CHECK(doc.document.Slug(doc.At(0)) == "a");
    CHECK(doc.document.Slug(doc.At(MarkdownTestRepeatedHeadings - 1)) == "a-299");
}

// BOM은 떼고, 잘못된 UTF-8·크기 초과는 InvalidArgument이며 앞 문서를 둔다.
TEST(UiFramework_MarkdownInputChecks) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("\xEF\xBB\xBF# T"));
    CHECK(doc.Count() == 1 && doc.At(0).kind == MarkdownBlockKind::Heading);
    CHECK(doc.document.Parse("bad \xFF").Error() == ErrorCode::InvalidArgument);
    CHECK(doc.Count() == 1);

    // 원문 상한은 MaxMarkdownBytes다(같으면 받고 넘으면 InvalidArgument).
    StringBuilder<> big(doc.allocator);
    REQUIRE(big.TryAppendRepeated('a', MarkdownDocument::MaxMarkdownBytes));
    REQUIRE(doc.Parse(big.View()));
    REQUIRE(big.TryAppend("a"));
    CHECK(doc.document.Parse(big.View()).Error() == ErrorCode::InvalidArgument);
}

// 상한: 블록 수를 넘으면 더 만들지 않고 끝에 "…" 문단, 깊이는 상한에서 멈춘다.
TEST(UiFramework_MarkdownLimits) {
    MarkdownTestDocument doc;
    StringBuilder<> many(doc.allocator);
    for (usize i = 0; i < MarkdownDocument::MaxMarkdownBlocks + 10; ++i) {
        REQUIRE(many.TryAppend("a\n\n"));
    }

    REQUIRE(doc.Parse(many.View()));
    CHECK(doc.document.IsTruncated());
    CHECK(doc.Count() == MarkdownDocument::MaxMarkdownBlocks + 1);
    CHECK(doc.Plain(doc.Count() - 1) == "\xE2\x80\xA6");

    StringBuilder<> deep(doc.allocator);
    REQUIRE(deep.TryAppendRepeated('>', 30));
    REQUIRE(deep.TryAppend(" x"));
    REQUIRE(doc.Parse(deep.View()));
    CHECK(!doc.document.IsTruncated());
    const usize text = doc.Find(MarkdownBlockKind::Paragraph);
    REQUIRE(text != MaxSize);
    CHECK(doc.At(text).depth == MarkdownDocument::MaxMarkdownDepth);

    // 표 셀 상한을 넘는 표도 잘리고 셀은 상한을 넘지 않는다.
    StringBuilder<> cells(doc.allocator);
    REQUIRE(cells.TryAppend("| a | b | c | d |\n|---|---|---|---|\n"));
    for (usize i = 0; i < MarkdownDocument::MaxMarkdownTableCells / 4 + 10; ++i) {
        REQUIRE(cells.TryAppend("| 1 | 2 | 3 | 4 |\n"));
    }

    REQUIRE(doc.Parse(cells.View()));
    CHECK(doc.document.IsTruncated());
    usize count = 0;
    for (usize i = 0; i < doc.Count(); ++i) {
        count += doc.At(i).kind == MarkdownBlockKind::TableCell ? 1 : 0;
    }

    CHECK(count <= MarkdownDocument::MaxMarkdownTableCells);
    CHECK(doc.document.AccessibleText().EndsWith("\xE2\x80\xA6"));
}

// 파서 할당이 실패하면 OutOfMemory이고 앞 문서를 두며, 파서 메모리가 남지 않는다.
TEST(UiFramework_MarkdownAllocationFailure) {
    MarkdownTestDocument doc;
    REQUIRE(doc.Parse("# Kept"));
    const usize live = LibraryHeapLiveBlocks();
    for (usize allowed = 0; allowed < 4; ++allowed) {
        detail::MarkdownTestAccess::FailAllocationsAfter(allowed);
        const auto parsed =
            doc.document.Parse("# A\n\n- b\n- c\n\n| x | y |\n|---|---|\n| 1 | 2 |\n");
        detail::MarkdownTestAccess::ClearFaults();
        if (parsed) {
            break;
        }

        CHECK(parsed.Error() == ErrorCode::OutOfMemory);
        CHECK(doc.Count() == 1 && doc.Markup(0) == "Kept");
        CHECK(LibraryHeapLiveBlocks() == live);
    }
}

} // namespace rocks::ui
