#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/Markdown/MarkdownDocument.h>

// pseudo 언어로 푼 Markdown 문구를 md4c로 다시 읽어도 블록 구조가 원문과 같은지 본다(Docs/Design/
// Localization 8.5절 "LZ3g 구현 규칙" — 대괄호는 첫 줄 블록 표지 뒤, 링크 주소·URL은 그대로, 끝
// 펜스·표 행 뒤는 빈 줄 뒤 새 문단). 출시 빌드는 pseudo 문맥이 없으므로 시험하지 않는다(런타임
// IsReleaseBuild).
namespace markdown_pseudo_tests_file {

using namespace rocks;
using namespace rocks::ui;

namespace {

// 원문과 pseudo로 푼 글이다.
struct PseudoMarkdown {
    ResolvedText source;
    ResolvedText pseudo;
};

bool ResolveBoth(const Text& text, PseudoMarkdown& out) {
    auto pseudo = TextContextSnapshot::Create(CultureTag::Parse("pseudo").Value(), {});
    CHECK(pseudo);
    if (!pseudo) {
        return false;
    }

    auto source = ResolveText(text, TextContextSnapshot::Source());
    auto shown = ResolveText(text, pseudo.Value());
    CHECK(source);
    CHECK(shown);
    if (!source || !shown) {
        return false;
    }

    out.source = Move(source.Value());
    out.pseudo = Move(shown.Value());
    return true;
}

// 두 블록의 구조(종류·부모·깊이·제목 수준·목록·작업·표 머리·열)가 같은지다.
bool SameShape(const MarkdownBlock& left, const MarkdownBlock& right) {
    return left.kind == right.kind && left.parent == right.parent && left.depth == right.depth &&
           left.level == right.level && left.ordered == right.ordered && left.task == right.task &&
           left.checked == right.checked && left.header == right.header &&
           left.columns == right.columns;
}

bool Contains(StringView text, StringView part) {
    for (usize index = 0; index + part.ByteCount() <= text.ByteCount(); ++index) {
        if (text.SliceBytes(index, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(MarkdownPseudo_BlocksLinksAndUrlsSurvive) {
    if (IsReleaseBuild) {
        return;
    }

    PseudoMarkdown text;
    REQUIRE(ResolveBoth(Loc("MarkdownPseudoTest.Document",
                            "## Notes\n\nSome *text* with a [link](https://rocks.dev/guide) and "
                            "www.rocks.dev here.\n\n| A | B |\n|---|---|\n| x | y |\n\n> Quote\n\n"
                            "- one\n- [ ] task\n\n1. first"),
                        text));

    SystemAllocator allocator;
    MarkdownDocument source(allocator);
    MarkdownDocument pseudo(allocator);
    REQUIRE(source.Parse(text.source.value.View()));
    REQUIRE(pseudo.Parse(text.pseudo.value.View()));
    REQUIRE(source.Blocks().Size() == pseudo.Blocks().Size());
    for (usize index = 0; index < source.Blocks().Size(); ++index) {
        CHECK(SameShape(source.Blocks()[index], pseudo.Blocks()[index]));
    }

    // 제목은 대괄호로 시작하고, 링크 주소와 자동 링크 주소는 그대로이며, 채움 ~ 가 취소선이 되지
    // 않는다.
    const MarkdownBlock& heading = pseudo.Blocks()[0];
    REQUIRE(heading.kind == MarkdownBlockKind::Heading);
    CHECK(heading.level == 2);
    CHECK(pseudo.Plain(heading).ByteCount() > 0 && pseudo.Plain(heading).Data()[0] == '[');
    bool link = false;
    bool url = false;
    bool strike = false;
    for (const MarkdownBlock& block : pseudo.Blocks()) {
        link = link || Contains(pseudo.Markup(block), "href=\"https://rocks.dev/guide\"");
        url = url || Contains(pseudo.Markup(block), "www.rocks.dev");
        strike = strike || Contains(pseudo.Markup(block), "<Strike>");
    }

    CHECK(link);
    CHECK(url);
    CHECK(!strike);
}

// 끝 코드 펜스·표 행 뒤의 대괄호는 빈 줄 뒤 새 문단이라 코드 블록·표가 그대로 닫힌다(블록은 문단
// 하나만 더 있다).
TEST(MarkdownPseudo_TrailingFenceAndTableStayClosed) {
    if (IsReleaseBuild) {
        return;
    }

    const Text documents[] = {
        Loc("MarkdownPseudoTest.Fence", "Run:\n\n```cpp\nmake\n```\n"),
        Loc("MarkdownPseudoTest.Table", "Keys:\n\n| A | B |\n|---|---|\n| x | y |")};
    const MarkdownBlockKind lastKinds[] = {MarkdownBlockKind::CodeBlock,
                                           MarkdownBlockKind::TableCell};
    static_assert(sizeof(lastKinds) / sizeof(lastKinds[0]) ==
                  sizeof(documents) / sizeof(documents[0]));
    for (usize document = 0; document < sizeof(documents) / sizeof(documents[0]); ++document) {
        PseudoMarkdown text;
        REQUIRE(ResolveBoth(documents[document], text));

        SystemAllocator allocator;
        MarkdownDocument source(allocator);
        MarkdownDocument pseudo(allocator);
        REQUIRE(source.Parse(text.source.value.View()));
        REQUIRE(pseudo.Parse(text.pseudo.value.View()));
        const usize count = source.Blocks().Size();
        REQUIRE(count > 0);
        REQUIRE(pseudo.Blocks().Size() == count + 1);
        for (usize index = 0; index < count; ++index) {
            CHECK(SameShape(source.Blocks()[index], pseudo.Blocks()[index]));
        }

        CHECK(pseudo.Blocks()[count - 1].kind == lastKinds[document]);
        const MarkdownBlock& tail = pseudo.Blocks()[count];
        CHECK(tail.kind == MarkdownBlockKind::Paragraph);
        CHECK(tail.parent == MarkdownDocument::NoParent);
        CHECK(pseudo.Plain(tail).ByteCount() > 0 && pseudo.Plain(tail).Data()[0] == '!');
    }
}

// 첫 줄이 코드 펜스면 [ 가 빈 줄 앞 문단이라 코드 블록이 그대로 열리고 닫힌다(블록은 앞에 문단
// 하나만 더 있다 — 모두 맨 위 블록이라 종류만 비교한다).
TEST(MarkdownPseudo_LeadingFenceStaysOpenedAndClosed) {
    if (IsReleaseBuild) {
        return;
    }

    PseudoMarkdown text;
    REQUIRE(ResolveBoth(Loc("MarkdownPseudoTest.LeadingFence", "```cpp\nmake\n```\n\nDone"), text));
    SystemAllocator allocator;
    MarkdownDocument source(allocator);
    MarkdownDocument pseudo(allocator);
    REQUIRE(source.Parse(text.source.value.View()));
    REQUIRE(pseudo.Parse(text.pseudo.value.View()));
    const usize count = source.Blocks().Size();
    REQUIRE(pseudo.Blocks().Size() == count + 1);
    const MarkdownBlock& head = pseudo.Blocks()[0];
    CHECK(head.kind == MarkdownBlockKind::Paragraph);
    CHECK(pseudo.Plain(head) == StringView("["));
    for (usize index = 0; index < count; ++index) {
        CHECK(source.Blocks()[index].kind == pseudo.Blocks()[index + 1].kind);
    }

    CHECK(pseudo.Language(pseudo.Blocks()[1]) == StringView("cpp"));
}

// 같은 문단의 두 문구 채움이 취소선으로 짝지어지지 않는다(채움은 ~ 가 아니라 ! 다).
TEST(MarkdownPseudo_TwoUnitsInAParagraphDoNotStrike) {
    if (IsReleaseBuild) {
        return;
    }

    PseudoMarkdown text;
    REQUIRE(ResolveBoth(Text::Format(Loc("MarkdownPseudoTest.Pair", "{A}, {B}."),
                                     {{"A", Loc("MarkdownPseudoTest.Save", "Save")},
                                      {"B", Loc("MarkdownPseudoTest.Open", "Open")}}),
                        text));
    SystemAllocator allocator;
    MarkdownDocument pseudo(allocator);
    REQUIRE(pseudo.Parse(text.pseudo.value.View()));
    REQUIRE(pseudo.Blocks().Size() == 1);
    CHECK(!Contains(pseudo.Markup(pseudo.Blocks()[0]), "<Strike>"));
}

} // namespace markdown_pseudo_tests_file
