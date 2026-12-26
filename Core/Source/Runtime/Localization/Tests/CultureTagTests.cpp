#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Localization/CultureTag.h>

// 언어 태그(Docs/Design/Localization 8.2절 — LZ3b): 정규화·별칭, 확장형·비교형, 부모 사슬, 폴더
// 고르기. 기대값은 CLDR 49 표에서 나온다.
using namespace rocks;

namespace culture_tag_tests_file {

// 읽지 못하면 빈 태그다(기대 표기와 비교하는 CHECK가 실패한다).
CultureTag Tag(StringView text) noexcept {
    auto parsed = CultureTag::Parse(text);
    return parsed ? parsed.Value() : CultureTag();
}

ErrorCode ParseError(StringView text) noexcept {
    auto parsed = CultureTag::Parse(text);
    return parsed ? ErrorCode::None : parsed.Error();
}

bool ChainIs(StringView request, Span<const StringView> expected) noexcept {
    auto chain = BuildCultureChain(Tag(request));
    if (!chain || chain.Value().count != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (chain.Value().steps[index].View() != expected[index]) {
            return false;
        }
    }

    return true;
}

TEST(CultureTag_ParseNormalizesCaseSeparatorsAndVariantOrder) {
    CHECK(Tag("ko_kr").View() == StringView("ko-KR"));
    CHECK(Tag("ZH-hans-cn").View() == StringView("zh-Hans-CN"));
    CHECK(Tag("es-419").View() == StringView("es-419"));
    CHECK(Tag("de-CH-1996").View() == StringView("de-CH-1996"));
    CHECK(Tag("SL-ROZAJ-biske-1994").View() == StringView("sl-1994-biske-rozaj"));
    CHECK(Tag("pseudo").View() == StringView("pseudo"));

    const CultureTag full = Tag("ca_latn_es_VALENCIA");
    CHECK(full.View() == StringView("ca-Latn-ES-valencia"));
    CHECK(full.Language() == StringView("ca"));
    CHECK(full.Script() == StringView("Latn"));
    CHECK(full.Region() == StringView("ES"));
    CHECK(full.Variants() == StringView("valencia"));
    CHECK(full.SubtagCount() == 4);

    const CultureTag bare = Tag("fr");
    CHECK(bare.Script().IsEmpty() && bare.Region().IsEmpty() && bare.Variants().IsEmpty());
    CHECK(bare.SubtagCount() == 1);
    const CultureTag empty;
    CHECK(empty.IsEmpty() && empty.View().IsEmpty() && empty.SubtagCount() == 0);
}

TEST(CultureTag_ParseRejectsSyntaxOutsideTheSubset) {
    const StringView invalid[] = {"",
                                  "e",
                                  "engl",
                                  "abcdefghi",
                                  "zh-min",
                                  "zh-abc",
                                  "ar-arz",
                                  "i-default",
                                  "i-mingo",
                                  "i-unknown",
                                  "i-klingon-us",
                                  "en-US-u-ca-gregory",
                                  "en-x-private",
                                  "x-private",
                                  "en-Latn-Latn",
                                  "en-US-Latn",
                                  "en-1996-US",
                                  "de-1996-1996",
                                  "ko-KR-",
                                  "-ko",
                                  "ko--KR",
                                  "en US",
                                  "en-US-abc",
                                  "en-USA",
                                  "\xED\x95\x9C"};
    for (const StringView text : invalid) {
        CHECK(ParseError(text) == ErrorCode::InvalidArgument);
    }
}

TEST(CultureTag_ParseLimitsLength) {
    // 64 byte는 받고 65 byte는 CapacityExceeded다.
    const StringView exact = "de-0123456-aaaaaaaa-bbbbbbbb-cccccccc-dddddddd-eeeeeeee-ffffffff";
    REQUIRE(exact.ByteCount() == MaxCultureTagBytes);
    CHECK(Tag(exact).View() == exact);
    const StringView longer = "de-01234567-aaaaaaaa-bbbbbbbb-cccccccc-dddddddd-eeeeeeee-ffffffff";
    CHECK(ParseError(longer) == ErrorCode::CapacityExceeded);

    // 64 byte 태그를 확장하면 넘친다: 확장·비교형·사슬·폴더 고르기 모두 CapacityExceeded다.
    const CultureTag full = Tag(exact);
    auto expanded = ExpandCultureTag(full);
    CHECK(!expanded && expanded.Error() == ErrorCode::CapacityExceeded);
    auto form = CultureMatchForm(full);
    CHECK(!form && form.Error() == ErrorCode::CapacityExceeded);
    auto chain = BuildCultureChain(full);
    CHECK(!chain && chain.Error() == ErrorCode::CapacityExceeded);
    const CultureTag folders[] = {Tag("de"), full};
    auto selected = SelectCultureFolders(Tag("de-DE"), Span<const CultureTag>(folders));
    CHECK(!selected && selected.Error() == ErrorCode::CapacityExceeded);

    // 별칭이 문자 체계를 더해 64 byte를 넘으면 CapacityExceeded다(sh → sr-Latn).
    const StringView growing = "sh-0123456-aaaaaaaa-bbbbbbbb-cccccccc-dddddddd-eeeeeeee-ffffffff";
    CHECK(ParseError(growing) == ErrorCode::CapacityExceeded);
}

TEST(CultureTag_ParseAppliesCldrAliases) {
    CHECK(Tag("iw").View() == StringView("he"));
    CHECK(Tag("iw-IL").View() == StringView("he-IL"));
    CHECK(Tag("in").View() == StringView("id"));
    CHECK(Tag("tl").View() == StringView("fil"));
    CHECK(Tag("sh").View() == StringView("sr-Latn"));
    // 입력에 있는 문자 체계·지역은 별칭 대체보다 앞선다.
    CHECK(Tag("sh-Cyrl").View() == StringView("sr-Cyrl"));
    CHECK(Tag("sh-RS").View() == StringView("sr-Latn-RS"));
    CHECK(Tag("cnr").View() == StringView("sr-ME"));
    CHECK(Tag("cnr-BA").View() == StringView("sr-BA"));
    CHECK(Tag("en-840").View() == StringView("en-US"));
    CHECK(Tag("my-BU").View() == StringView("my-MM"));
    CHECK(Tag("aar").View() == StringView("aa"));
}

TEST(CultureTag_ParseAppliesMultiSubtagAliases) {
    struct Case {
        StringView input;
        StringView tag;
    };

    const Case cases[] = {
        // 옛 등록 태그(regular grandfathered)와 여러 subtag 별칭. 다른 칸은 남는다.
        {"zh-hakka", "hak"},
        {"zh-Latn-hakka", "hak-Latn"},
        {"zh-guoyu", "zh"},
        {"zh-TW-xiang", "hsn-TW"},
        {"no-bokmal", "nb"},
        {"no-NO-nynorsk", "nn-NO"},
        {"art-lojban", "jbo"},
        {"hy-AM-arevmda", "hyw-AM"},
        {"hy-arevela", "hy"},
        {"sgn-US", "ase"},
        {"sgn-DD", "gsg"},
        {"en-hakka", "en"},
        {"sv-aaland", "sv-AX"},
        {"sv-FI-aaland", "sv-FI"},
        // 한 subtag 별칭 뒤에도 여러 subtag 별칭을 본다.
        {"cmn-guoyu", "zh"},
        {"cmn-hakka", "hak"},
        {"nor-bokmal", "nb"},
        {"sgn-276", "gsg"},
        // 문법 밖 꼴.
        {"zh-yue", "yue"},
        {"zh_YUE_hk", "yue-HK"},
        {"zh-cmn-Hans-CN", "zh-Hans-CN"},
        {"zh-cmn", "zh"},
        {"zh-min-nan", "nan"},
        {"zh-min-nan-TW", "nan-TW"},
        {"sgn-BE-FR", "sfb"},
        {"sgn-ch-de", "sgg"},
        {"en-GB-oed", "en-GB-oxendict"},
        {"no-bok", "nb"},
        {"i-klingon", "tlh"},
        {"I_LUX", "lb"},
        // 앞부분은 subtag 단위로 본다.
        {"zh-yuex", "zh-Yuex"},
        // 문자 체계와 변이형. 같은 변이형이 되면 하나다.
        {"und-Qaai", "und-Zinh"},
        {"el-polytoni", "el-polyton"},
        {"ja-Latn-hepburn-heploc", "ja-Latn-alalc97"},
        {"ja-heploc", "ja-alalc97"},
        {"ja-alalc97-heploc", "ja-alalc97"},
        {"ja-hepburn-heploc-alalc97", "ja-alalc97"},
        // 대체가 여럿인 지역은 언어의 대표 지역, 없으면 첫 값이다.
        {"sr-YU", "sr-RS"},
        {"sr-Latn-CS", "sr-Latn-RS"},
        {"sh-YU", "sr-Latn-RS"},
        {"uk-SU", "uk-UA"},
        {"hy-SU", "hy-AM"},
        {"en-SU", "en-RU"},
        {"cs-200", "cs-CZ"},
        {"sk-200", "sk-SK"},
        {"nl-AN", "nl-CW"},
        {"xx-YU", "xx-RS"},
    };
    for (const Case& test : cases) {
        const CultureTag tag = Tag(test.input);
        CHECK(tag.View() == test.tag);
        // 정규화한 태그를 다시 읽어도 같다.
        CHECK(Tag(tag.View()) == tag);
    }

    // 입력은 한도 안이지만 대체(oed → oxendict)가 길어져 넘으면 CapacityExceeded다.
    const StringView growing = "en-GB-oed-0123456-aaaaaaaa-bbbbbbbb-cccccccc-dddddddd-eeeeeeee";
    REQUIRE(growing.ByteCount() <= MaxCultureTagBytes);
    CHECK(ParseError(growing) == ErrorCode::CapacityExceeded);
}

TEST(CultureTag_RightToLeftFollowsTheScript) {
    for (const StringView culture :
         {StringView("ar"), StringView("he"), StringView("iw"), StringView("fa-IR"),
          StringView("ur"), StringView("ur-Aran"), StringView("yi"), StringView("dv"),
          StringView("az-Arab"), StringView("az-IR"), StringView("pa-PK"), StringView("uz-AF"),
          StringView("syr-Syrj"), StringView("xx-Arab"), StringView("und-Hebr"),
          StringView("ar-0123456-aaaaaaaa-bbbbbbbb-cccccccc-dddddddd-eeeeeeee-ffffffff")}) {
        CHECK(IsRightToLeftCulture(Tag(culture)));
    }

    for (const StringView culture :
         {StringView("en"), StringView("ko"), StringView("ja"), StringView("az"), StringView("pa"),
          StringView("ar-Latn"), StringView("xx"), StringView("pseudo"), StringView("en-XA")}) {
        CHECK(!IsRightToLeftCulture(Tag(culture)));
    }

    CHECK(!IsRightToLeftCulture(CultureTag()));
}

TEST(CultureTag_ExpandFillsLikelySubtags) {
    struct Case {
        StringView input;
        StringView expanded;
        StringView form;
    };

    const Case cases[] = {{"ko", "ko-Kore-KR", "ko-Kore"},
                          {"ko-KR", "ko-Kore-KR", "ko-Kore-KR"},
                          {"zh", "zh-Hans-CN", "zh-Hans"},
                          {"zh-TW", "zh-Hant-TW", "zh-Hant-TW"},
                          {"zh-Hant", "zh-Hant-TW", "zh-Hant"},
                          {"zh-MO", "zh-Hant-MO", "zh-Hant-MO"},
                          {"sr-ME", "sr-Latn-ME", "sr-Latn-ME"},
                          {"es", "es-Latn-ES", "es-Latn"},
                          {"und", "en-Latn-US", "en-Latn"},
                          {"und-TW", "zh-Hant-TW", "zh-Hant-TW"},
                          {"und-Hant-JP", "zh-Hant-JP", "zh-Hant-JP"},
                          {"xx-Latn-US", "xx-Latn-US", "xx-Latn-US"},
                          {"en-ZZ", "en-Latn-US", "en-Latn"},
                          {"en-Qaaa", "en-Qaaa-US", "en-Qaaa"},
                          {"ca-ES-valencia", "ca-Latn-ES-valencia", "ca-Latn-ES-valencia"},
                          {"en-Zzzz", "en-Latn-US", "en-Latn"}};
    for (const Case& entry : cases) {
        const CultureTag tag = Tag(entry.input);
        auto expanded = ExpandCultureTag(tag);
        auto form = CultureMatchForm(tag);
        REQUIRE(expanded && form);
        CHECK(expanded.Value().View() == entry.expanded);
        CHECK(form.Value().View() == entry.form);
    }

    // und-문자로는 찾지 않는다(CLDR 49판 순서 — 표에 없는 언어는 문자 체계가 있어도 Unsupported).
    const StringView unsupported[] = {"xx", "xx-Latn", "xx-Hant", "pseudo", "xx-ZZ"};
    for (const StringView text : unsupported) {
        auto expanded = ExpandCultureTag(Tag(text));
        CHECK(!expanded && expanded.Error() == ErrorCode::Unsupported);
        auto form = CultureMatchForm(Tag(text));
        CHECK(!form && form.Error() == ErrorCode::Unsupported);
    }

    auto empty = ExpandCultureTag(CultureTag());
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
}

TEST(CultureTag_ChainFollowsParentLocalesAndTruncation) {
    const StringView zhTw[] = {"zh-Hant-TW", "zh-Hant"};
    CHECK(ChainIs("zh-TW", zhTw));
    const StringView ptAo[] = {"pt-Latn-AO", "pt-Latn-PT", "pt-Latn"};
    CHECK(ChainIs("pt-AO", ptAo));
    const StringView koKr[] = {"ko-Kore-KR", "ko-Kore"};
    CHECK(ChainIs("ko-KR", koKr));
    CHECK(ChainIs("ko", koKr));
    const StringView esAr[] = {"es-Latn-AR", "es-Latn-419", "es-Latn"};
    CHECK(ChainIs("es-AR", esAr));
    const StringView nbNo[] = {"nb-Latn-NO", "nb-Latn", "no-Latn"};
    CHECK(ChainIs("nb-NO", nbNo));
    const StringView zhMo[] = {"zh-Hant-MO", "zh-Hant-HK", "zh-Hant"};
    CHECK(ChainIs("zh-MO", zhMo));
    const StringView enAu[] = {"en-Latn-AU", "en-Latn-001", "en-Latn"};
    CHECK(ChainIs("en-AU", enAu));
    const StringView srMe[] = {"sr-Latn-ME", "sr-Latn"};
    CHECK(ChainIs("sr-ME", srMe));
    const StringView zh[] = {"zh-Hans-CN", "zh-Hans"};
    CHECK(ChainIs("zh", zh));
    const StringView valencia[] = {"ca-Latn-ES-valencia", "ca-Latn-ES", "ca-Latn"};
    CHECK(ChainIs("ca-ES-valencia", valencia));
    // 문자 체계가 그 언어의 대표가 아니면 짧은 키로 찾지 않는다(hi-Latn-IN은 hi-IN의 parent를 쓰지
    // 않는다). hi-Latn의 parent는 en-IN이다.
    const StringView hiLatn[] = {"hi-Latn-IN", "hi-Latn", "en-Latn-IN", "en-Latn-001", "en-Latn"};
    CHECK(ChainIs("hi-Latn-IN", hiLatn));
}

TEST(CultureTag_ChainDropsVariantsOneByOneWithinTheStepLimit) {
    // 변이형 열 개: 변이형마다 한 단계 + hi-Latn-IN의 다섯 단계 = 15단계(MaxCultureChainSteps 안).
    const CultureTag tag = Tag("hi-Latn-IN-0aaa-1aaa-2aaa-3aaa-4aaa-5aaa-6aaa-7aaa-8aaa-9aaa");
    REQUIRE(!tag.IsEmpty());
    auto chain = BuildCultureChain(tag);
    REQUIRE(chain);
    REQUIRE(chain.Value().count == 15);
    CHECK(chain.Value().count <= MaxCultureChainSteps);
    CHECK(chain.Value().steps[0].View() == tag.View());
    CHECK(chain.Value().steps[1].View() ==
          StringView("hi-Latn-IN-0aaa-1aaa-2aaa-3aaa-4aaa-5aaa-6aaa-7aaa-8aaa"));
    CHECK(chain.Value().steps[9].View() == StringView("hi-Latn-IN-0aaa"));
    CHECK(chain.Value().steps[10].View() == StringView("hi-Latn-IN"));
    CHECK(chain.Value().steps[14].View() == StringView("en-Latn"));

    auto unsupported = BuildCultureChain(Tag("xx"));
    CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
    auto empty = BuildCultureChain(CultureTag());
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
}

TEST(CultureTag_SelectFoldersOrdersByChainThenSpecificity) {
    const CultureTag korean[] = {Tag("ko"), Tag("ko-KR")};
    auto koKr = SelectCultureFolders(Tag("ko-KR"), Span<const CultureTag>(korean));
    REQUIRE(koKr && koKr.Value().count == 2);
    CHECK(koKr.Value().folders[0] == 1 && koKr.Value().folders[1] == 0);
    auto ko = SelectCultureFolders(Tag("ko"), Span<const CultureTag>(korean));
    REQUIRE(ko && ko.Value().count == 2);
    CHECK(ko.Value().folders[0] == 1 && ko.Value().folders[1] == 0);

    // 같은 단계(zh-Hant-TW)에 zh-TW·zh-Hant-TW: subtag가 많은 쪽 먼저. zh(zh-Hans)는 고르지 않는다.
    const CultureTag chinese[] = {Tag("zh"), Tag("zh-Hant"), Tag("zh-TW"), Tag("zh-Hant-TW")};
    auto zhTw = SelectCultureFolders(Tag("zh-TW"), Span<const CultureTag>(chinese));
    REQUIRE(zhTw && zhTw.Value().count == 3);
    CHECK(zhTw.Value().folders[0] == 3);
    CHECK(zhTw.Value().folders[1] == 2);
    CHECK(zhTw.Value().folders[2] == 1);
    auto zhCn = SelectCultureFolders(Tag("zh-CN"), Span<const CultureTag>(chinese));
    REQUIRE(zhCn && zhCn.Value().count == 1);
    CHECK(zhCn.Value().folders[0] == 0);

    // subtag 수가 같으면 정규화 표기의 byte 순이다.
    // zh-TW·und-TW는 비교형이 둘 다 zh-Hant-TW이고 subtag가 둘이다.
    const CultureTag sameCount[] = {Tag("zh-TW"), Tag("und-TW")};
    auto tie = SelectCultureFolders(Tag("zh-TW"), Span<const CultureTag>(sameCount));
    REQUIRE(tie && tie.Value().count == 2);
    CHECK(tie.Value().folders[0] == 1);
    CHECK(tie.Value().folders[1] == 0);

    const CultureTag portuguese[] = {Tag("pt"), Tag("pt-PT"), Tag("pt-BR")};
    auto ptAo = SelectCultureFolders(Tag("pt-AO"), Span<const CultureTag>(portuguese));
    REQUIRE(ptAo && ptAo.Value().count == 2);
    CHECK(ptAo.Value().folders[0] == 1 && ptAo.Value().folders[1] == 0);
    const CultureTag spanish[] = {Tag("es")};
    auto esAr = SelectCultureFolders(Tag("es-AR"), Span<const CultureTag>(spanish));
    REQUIRE(esAr && esAr.Value().count == 1);

    const CultureTag french[] = {Tag("fr")};
    auto none = SelectCultureFolders(Tag("ko-KR"), Span<const CultureTag>(french));
    REQUIRE(none);
    CHECK(none.Value().count == 0);
    auto noFolders = SelectCultureFolders(Tag("ko-KR"), {});
    REQUIRE(noFolders);
    CHECK(noFolders.Value().count == 0);
}

TEST(CultureTag_SelectFoldersRejectsBadInputAndTooManyMatches) {
    const CultureTag duplicate[] = {Tag("ko"), Tag("ko-KR"), Tag("KO")};
    auto repeated = SelectCultureFolders(Tag("ko-KR"), Span<const CultureTag>(duplicate));
    CHECK(!repeated && repeated.Error() == ErrorCode::AlreadyExists);
    const CultureTag withEmpty[] = {Tag("ko"), CultureTag()};
    auto empty = SelectCultureFolders(Tag("ko-KR"), Span<const CultureTag>(withEmpty));
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    const CultureTag unknown[] = {Tag("ko"), Tag("xx")};
    auto unsupported = SelectCultureFolders(Tag("ko-KR"), Span<const CultureTag>(unknown));
    CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
    const CultureTag korean[] = {Tag("ko")};
    auto noRequest = SelectCultureFolders(CultureTag(), Span<const CultureTag>(korean));
    CHECK(!noRequest && noRequest.Error() == ErrorCode::InvalidArgument);

    // 사슬 다섯 단계에 폴더 아홉이 맞는다: MaxTextCultureChain(8)을 넘으면 CapacityExceeded.
    const CultureTag nine[] = {Tag("sl-SI-1994-biske-rozaj"),
                               Tag("sl-Latn-SI-1994-biske-rozaj"),
                               Tag("sl-SI-1994-biske"),
                               Tag("sl-Latn-SI-1994-biske"),
                               Tag("sl-SI-1994"),
                               Tag("sl-Latn-SI-1994"),
                               Tag("sl-SI"),
                               Tag("sl-Latn-SI"),
                               Tag("sl")};
    const CultureTag request = Tag("sl-rozaj-biske-1994");
    auto tooMany = SelectCultureFolders(request, Span<const CultureTag>(nine));
    CHECK(!tooMany && tooMany.Error() == ErrorCode::CapacityExceeded);
    auto eight = SelectCultureFolders(request, Span<const CultureTag>(nine, MaxTextCultureChain));
    REQUIRE(eight && eight.Value().count == MaxTextCultureChain);
    const usize expected[] = {1, 0, 3, 2, 5, 4, 7, 6};
    for (usize index = 0; index < MaxTextCultureChain; ++index) {
        CHECK(eight.Value().folders[index] == expected[index]);
    }
}

} // namespace culture_tag_tests_file
