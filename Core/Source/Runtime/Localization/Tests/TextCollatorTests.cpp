#include "CollationExamples.generated.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>
#include <Localization/CultureTag.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextCollator.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 언어별 정렬 비교 시험이다(Docs/Design/Localization 5.11절, 10장 정렬 비교 행). 루트 순서는 CLDR의
// 순서 시험 자료, 언어 순서는 생성기가 규칙에서 뽑은 이웃 쌍(CollationExamples.generated.h)이
// 기준이다.
using namespace rocks;

namespace text_collator_tests_file {

namespace {

constexpr char ConformancePath[] = "Core/Source/ThirdParty/CldrCollation/cldr-49.0.0/common/uca/"
                                   "CollationTest_CLDR_NON_IGNORABLE_SHORT.txt";
constexpr uint32 FirstSurrogate = 0xD800;
constexpr uint32 LastSurrogate = 0xDFFF;
constexpr uint32 MergeSeparator = 0xFFFE;
constexpr usize MinConformanceLines = 200000;

constexpr TextCompareLevel Levels[] = {TextCompareLevel::Primary, TextCompareLevel::Secondary,
                                       TextCompareLevel::Tertiary, TextCompareLevel::Identical};

TextCollator CollatorOf(StringView culture) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        platform::Fatal("The test culture is not valid");
    }

    return TextCollator::Find(tag.Value());
}

int Sign(int value) noexcept {
    if (value == 0) {
        return 0;
    }

    return value < 0 ? -1 : 1;
}

// Compare와 키가 같은 답을 내는지 보고 그 답을 돌려준다.
int Order(const TextCollator& order, StringView left, StringView right,
          TextCompareLevel level) noexcept {
    SystemAllocator allocator;
    Array<uint8> leftKey(allocator);
    Array<uint8> rightKey(allocator);
    if (!order.TryMakeSortKey(left, level, leftKey) ||
        !order.TryMakeSortKey(right, level, rightKey)) {
        platform::Fatal("The test sort key could not be made");
    }

    const int compared = order.Compare(left, right, level);
    CHECK(Sign(compared) == Sign(TextCollator::CompareSortKeys(leftKey.View(), rightKey.View())));
    CHECK(Sign(order.Compare(right, left, level)) == -Sign(compared));
    return Sign(compared);
}

int Order(const TextCollator& order, StringView left, StringView right) noexcept {
    return Order(order, left, right, TextCompareLevel::Tertiary);
}

// texts가 적힌 차례대로 정렬되는지다(셋째 수준, 이웃과 견준다).
template <usize Count>
bool Ascending(const TextCollator& order, const StringView (&texts)[Count]) noexcept {
    for (usize index = 1; index < Count; ++index) {
        if (Order(order, texts[index - 1], texts[index]) >= 0) {
            printf("  %.*s is not before %.*s\n", static_cast<int>(texts[index - 1].ByteCount()),
                   texts[index - 1].Data(), static_cast<int>(texts[index].ByteCount()),
                   texts[index].Data());
            return false;
        }
    }

    return true;
}

// 짝 없는 surrogate는 UTF-8로 쓸 수 없다. U+FFFE는 ICU가 여러 정렬 키를 잇는 구분자로 써서 코드
// 포인트 순서와 다른 자리에 놓는데, TextCollator에는 그 기능이 없다.
bool IsUsablePoint(uint32 point) noexcept {
    return (point < FirstSurrogate || point > LastSurrogate) && point != MergeSeparator;
}

bool ReadConformance(Array<char>& out) noexcept {
    platform::File file;
    uint64 size = 0;
    if (!file.Open(platform::PhysicalFileSystem(), ConformancePath,
                   platform::CStringLength(ConformancePath),
                   platform::FileOpenMode::ReadExisting) ||
        !file.Size(size) || !out.TryResize(static_cast<usize>(size))) {
        printf("cannot read %s (run tests from the repository root)\n", ConformancePath);
        return false;
    }

    const auto read = file.ReadExact(out.Data(), out.Size());
    return read.status && static_cast<bool>(file.Close());
}

// 재현되는 난수다(xorshift).
struct Random {
    uint32 state;

    uint32 Below(uint32 limit) noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state % limit;
    }
};

// 부호·축약·한글·한자·무시 글자가 섞이는 조각들이다.
constexpr StringView Pieces[] = {
    "a",      "A",      "b",      "c",      "h",      "l",         "\u00B7", "\u0301", "\u0323",
    "\u0308", "z",      "\u00E9", " ",      "-",      "1",         "9",      "\u00AD", "\uAC00",
    "\u1100", "\u4E00", "\u9FA5", "\u30AB", "\u304B", "\u30FC",    "\u3099", "\u0E40", "\u0E01",
    "\u0438", "\u0306", "\u00DF", "\u3400", "\uFFFD", "\U0001F600"};

void AppendPieces(Random& random, String& out) noexcept {
    const uint32 count = random.Below(6);
    for (uint32 index = 0; index < count; ++index) {
        const StringView piece =
            Pieces[random.Below(static_cast<uint32>(sizeof(Pieces) / sizeof(Pieces[0])))];
        if (!out.TryAppend(piece)) {
            platform::Fatal("The test text could not be made");
        }
    }
}

} // namespace

TEST(TextCollator_RootFollowsTheConformanceData) {
    SystemAllocator allocator;
    Array<char> text(allocator);
    REQUIRE(ReadConformance(text));

    const TextCollator root = TextCollator::Root();
    StringBuilder<64> previous(allocator);
    StringBuilder<64> current(allocator);
    Array<uint8> previousKey(allocator);
    Array<uint8> currentKey(allocator);
    usize lines = 0;
    usize failures = 0;
    usize position = 0;
    while (position < text.Size()) {
        const usize start = position;
        while (position < text.Size() && text[position] != '\n') {
            ++position;
        }

        const StringView line(text.Data() + start, position - start);
        ++position;
        // 줄은 "0061 0301; # …"이고 머리글은 '#'이나 '@'로 시작한다.
        current.Clear();
        bool usable = !line.IsEmpty();
        uint32 point = 0;
        usize digits = 0;
        for (const char letter : line) {
            const bool isDigit = letter >= '0' && letter <= '9';
            const bool isLetter = letter >= 'A' && letter <= 'F';
            if (isDigit || isLetter) {
                point =
                    point * 16 + static_cast<uint32>(isDigit ? letter - '0' : letter - 'A' + 10);
                ++digits;
                continue;
            }

            if (digits != 0) {
                usable = usable && IsUsablePoint(point) &&
                         static_cast<bool>(current.TryAppendCodePoint(point));
                point = 0;
                digits = 0;
            }

            if (letter != ' ') {
                break;
            }
        }

        if (digits != 0) {
            usable = usable && IsUsablePoint(point) &&
                     static_cast<bool>(current.TryAppendCodePoint(point));
        }

        if (!usable || current.View().IsEmpty()) {
            continue;
        }

        currentKey.Clear();
        REQUIRE(root.TryMakeSortKey(current.View(), TextCompareLevel::Identical, currentKey));
        if (lines != 0 &&
            (root.Compare(previous.View(), current.View(), TextCompareLevel::Identical) > 0 ||
             TextCollator::CompareSortKeys(previousKey.View(), currentKey.View()) > 0)) {
            ++failures;
            if (failures <= 10) {
                printf("  out of order: %.*s\n", static_cast<int>(line.ByteCount()), line.Data());
            }
        }

        ++lines;
        previous.Clear();
        REQUIRE(previous.TryAppend(current.View()));
        previousKey = Move(currentKey);
    }

    CHECK(failures == 0);
    CHECK(lines >= MinConformanceLines);
}

TEST(TextCollator_LanguagesFollowTheirRules) {
    using namespace detail::collation_test;
    usize failures = 0;
    for (usize index = 0; index < ExamplesCount; ++index) {
        const Example& example = Examples[index];
        const TextCollator order = CollatorOf(example.key);
        CHECK(!(order == TextCollator::Root()));
        bool follows = true;
        for (const TextCompareLevel level : Levels) {
            if (level == TextCompareLevel::Identical) {
                continue;
            }

            const int expected = static_cast<uint8>(level) >= example.level ? -1 : 0;
            follows = follows && Order(order, example.left, example.right, level) == expected;
        }

        if (!follows && ++failures <= 10) {
            printf("  %s: %s, %s (level %d)\n", example.key, example.left, example.right,
                   example.level);
        }
    }

    CHECK(failures == 0);
}

TEST(TextCollator_LevelsLookFurther) {
    const TextCollator root = TextCollator::Root();
    CHECK(Order(root, "resume", "r\u00E9sum\u00E9", TextCompareLevel::Primary) == 0);
    CHECK(Order(root, "resume", "r\u00E9sum\u00E9", TextCompareLevel::Secondary) < 0);
    CHECK(Order(root, "resume", "Resume", TextCompareLevel::Secondary) == 0);
    CHECK(Order(root, "resume", "Resume", TextCompareLevel::Tertiary) < 0);
    // 셋째 수준까지 같은 다른 글자(보이지 않는 부드러운 줄바꿈)는 Identical만 가른다.
    CHECK(Order(root, "ab", "a\u00ADb", TextCompareLevel::Tertiary) == 0);
    CHECK(Order(root, "ab", "a\u00ADb", TextCompareLevel::Identical) != 0);
    // 정준 동치인 글자는 모든 수준에서 같다.
    CHECK(Order(root, "\u00E9", "e\u0301", TextCompareLevel::Identical) == 0);
    CHECK(Order(root, "\uAC01", "\u1100\u1161\u11A8", TextCompareLevel::Identical) == 0);
    CHECK(Order(root, "a\u0323\u0302", "a\u0302\u0323", TextCompareLevel::Identical) == 0);
    // 빈 글자가 맨 앞이다.
    CHECK(Order(root, "", "", TextCompareLevel::Identical) == 0);
    CHECK(Order(root, "", " ", TextCompareLevel::Primary) < 0);
    // Compare의 기본 수준은 Tertiary다.
    CHECK(root.Compare("ab", "a\u00ADb") == 0 && root.Compare("a", "A") < 0);
}

TEST(TextCollator_RootOrdersTheGroups) {
    CHECK(Ascending(TextCollator::Root(),
                    {" ",      "_",      "-",      "`",      "$",      "0",
                     "9",      "a",      "A",      "\u00E1", "b",      "z",
                     "\u03B1", "\u0438", "\u05D0", "\u0627", "\u0E01", "\uAC00",
                     "\u3042", "\u4E00", "\u9FA5", "\u3400", "\u0378", "\uFFFD"}));
    // 숫자는 값이 아니라 글자로 비교한다.
    CHECK(Ascending(TextCollator::Root(), {"item 1", "item 10", "item 2"}));
}

TEST(TextCollator_LanguagesOrderDifferently) {
    CHECK(Ascending(CollatorOf("en"), {"a", "\u00E4", "b", "o", "\u00F6", "z"}));
    CHECK(Ascending(CollatorOf("de"), {"Ofen", "\u00F6ffnen", "Oz", "z"}));
    CHECK(Ascending(CollatorOf("sv"), {"a", "z", "\u00E5", "\u00E4", "\u00F6"}));
    CHECK(Ascending(CollatorOf("es"), {"nz", "\u00F1a", "o"}));
    CHECK(Ascending(CollatorOf("cs"), {"cz", "\u010Da", "hz", "cha", "ia"}));
    CHECK(Ascending(CollatorOf("sk"), {"h", "ch", "i"}));
    CHECK(Ascending(CollatorOf("lt"), {"i\u0328", "y", "j"}));
    // 한국어: 한글이 라틴 글자보다 앞이고 한자는 그 음의 한글 뒤에 온다.
    CHECK(Ascending(CollatorOf("ko"), {"1", "\uAC00", "\u4F3D", "\uAC01", "\uB098", "a"}));
    // 일본어: 가나의 글자 순, 장음 부호는 앞 모음, 상용 한자 순.
    CHECK(Ascending(CollatorOf("ja"),
                    {"a", "\u3042", "\u30AB\u30FC", "\u30AB\u30A4", "\u4E9C", "\u5516"}));
    // 중국어: 간체는 병음(ā < bā < zǐ), 번체는 획수.
    CHECK(Ascending(CollatorOf("zh"), {"\u554A", "\u516B", "\u5B50", "a"}));
    CHECK(Ascending(CollatorOf("zh-Hant"), {"\u4E00", "\u4E8C", "\u4E09", "a"}));
    // 키릴 언어는 키릴 글자가 라틴 글자보다 앞이다.
    CHECK(Ascending(CollatorOf("ru"), {"1", "\u0430", "\u044F", "a"}));
}

TEST(TextCollator_ContextsAndExpansionsApply) {
    // 확장: 헝가리어의 겹친 두 글자 ccs는 cs + cs와 부호까지 같고 셋째 수준에서 뒤다.
    const TextCollator hungarian = CollatorOf("hu");
    CHECK(Order(hungarian, "cscs", "ccs", TextCompareLevel::Secondary) == 0);
    CHECK(Ascending(hungarian, {"cz", "cscs", "ccs", "csd", "d"}));
    CHECK(Order(TextCollator::Root(), "cscs", "ccs", TextCompareLevel::Primary) != 0);
    // 앞 문맥: 일본어의 되풀이표는 앞 가나와 같은 글자이고(확장으로 탁점까지), 장음은 앞 모음이다.
    const TextCollator japanese = CollatorOf("ja");
    CHECK(Order(japanese, "\u3046\u3046", "\u3046\u309D", TextCompareLevel::Primary) == 0);
    CHECK(Order(japanese, "\u3046\u3094", "\u3046\u309E", TextCompareLevel::Secondary) == 0);
    CHECK(Ascending(japanese, {"\u3046\u3044", "\u3046\u309D", "\u3046\u3048"}));
    CHECK(Order(japanese, "\u30AB\u30FC", "\u30AB\u30A2", TextCompareLevel::Primary) == 0);
    // 떨어진 축약: 스웨덴어 ö(o + U+0308) 사이에 낀 아래 점은 ö 뒤에 붙는 부호다.
    const TextCollator swedish = CollatorOf("sv");
    CHECK(Order(swedish, "\u00F6", "o\u0323\u0308", TextCompareLevel::Primary) == 0);
    CHECK(Ascending(swedish, {"z", "\u00F6", "o\u0323\u0308", "\u00F6a"}));
    // 등급이 같은 부호가 끼면 이어지지 않는다(U+0301과 U+0308은 둘 다 230).
    CHECK(Order(swedish, "\u00F6", "o\u0301\u0308", TextCompareLevel::Primary) != 0);
}

TEST(TextCollator_LongMarkRunsStayLinear) {
    // 문맥을 가진 부호(U+0F71)와 떨어진 축약(и + U+0323 + U+0306)이 길게 이어진 글자다. 제곱
    // 시간이면 몇 분이 걸린다. 30번째 부호까지 살펴보므로 29개를
    // 건너뛴 축약은 이어지고 30개는 아니다.
    SystemAllocator allocator;
    for (const StringView piece :
         {StringView("\u0F71"), StringView("\u0438\u0323\u0306"), StringView("\u0F71\u0323")}) {
        String text(allocator);
        for (int index = 0; index < 100000; ++index) {
            REQUIRE(text.TryAppend(piece));
        }

        String longer(allocator);
        REQUIRE(longer.TryAppend(text.View()));
        REQUIRE(longer.TryAppend("a"));
        CHECK(Order(TextCollator::Root(), text.View(), longer.View()) < 0);
    }

    for (const int marks : {29, 30}) {
        String text(allocator);
        REQUIRE(text.TryAppend("o"));
        for (int index = 0; index < marks; ++index) {
            REQUIRE(text.TryAppend("\u0323"));
        }

        REQUIRE(text.TryAppend("\u0308"));
        const int order = Order(CollatorOf("sv"), "\u00F6", text.View(), TextCompareLevel::Primary);
        CHECK((order == 0) == (marks < 30));
    }
}

TEST(TextCollator_LanguageSettingsApply) {
    // caseFirst upper: 덴마크어는 대문자가 앞이다.
    CHECK(Ascending(CollatorOf("da"), {"A", "a", "B", "b"}));
    CHECK(Order(CollatorOf("da"), "a", "A", TextCompareLevel::Secondary) == 0);
    // backwards 2: 캐나다 프랑스어는 뒤의 부호부터 본다.
    CHECK(Ascending(CollatorOf("fr-CA"), {"cote", "c\u00F4te", "cot\u00E9", "c\u00F4t\u00E9"}));
    CHECK(Ascending(CollatorOf("fr"), {"cote", "cot\u00E9", "c\u00F4te", "c\u00F4t\u00E9"}));
    // alternate shifted: 태국어는 공백과 문장 부호, 거기 붙은 부호를 보지 않는다. 기호는 본다.
    CHECK(Order(CollatorOf("th"), "\u0E01\u0E02", "\u0E01 -\u0301\u0E02") == 0);
    CHECK(Order(CollatorOf("th"), "\u0E01\u0E02", "\u0E01`\u0E02") != 0);
    CHECK(Order(CollatorOf("th"), "\u0E01 \u0E02", "\u0E01\u0E02", TextCompareLevel::Identical) !=
          0);
    // caseLevel, caseFirst upper: 교회 슬라브어는 셋째 무게보다 대소문자를 먼저 보고, 대문자가
    // 앞이다.
    CHECK(Order(CollatorOf("cu"), "\u0430", "\u0410", TextCompareLevel::Secondary) == 0);
    CHECK(Ascending(CollatorOf("cu"), {"\u0410", "\u0430", "\u0431"}));
    // suppressContractions: 세르비아어는 루트의 и + 짧은 표(й) 축약을 쓰지 않는다.
    CHECK(Order(TextCollator::Root(), "\u0438", "\u0438\u0306", TextCompareLevel::Primary) != 0);
    CHECK(Order(CollatorOf("sr"), "\u0438", "\u0438\u0306", TextCompareLevel::Primary) == 0);
}

TEST(TextCollator_FindFollowsTheCultureChain) {
    // 지역만 다른 태그·문자 체계를 적지 않은 태그는 그 언어의 순서다.
    CHECK(CollatorOf("sv-SE") == CollatorOf("sv"));
    CHECK(CollatorOf("ko-KR") == CollatorOf("ko-Kore"));
    CHECK(CollatorOf("zh-CN") == CollatorOf("zh-Hans"));
    CHECK(CollatorOf("zh-TW") == CollatorOf("zh-Hant"));
    CHECK(!(CollatorOf("zh-TW") == CollatorOf("zh-CN")));
    // 정렬만의 부모(parentLocales collations): 광둥어는 중국어의 순서다.
    CHECK(CollatorOf("yue") == CollatorOf("zh-Hant"));
    CHECK(CollatorOf("yue-CN") == CollatorOf("zh-Hans"));
    // 부모 언어: nb는 no의 순서다.
    CHECK(CollatorOf("nb") == CollatorOf("no"));
    CHECK(CollatorOf("sr-Latn") == CollatorOf("sr-Latn-ME"));
    CHECK(!(CollatorOf("sr-Latn") == CollatorOf("sr")));
    // 규칙이 없는 언어·모르는 언어·pseudo·빈 태그는 루트다.
    for (const StringView culture : {StringView("en"), StringView("fr"), StringView("it-IT"),
                                     StringView("xx"), StringView("en-XA")}) {
        CHECK(CollatorOf(culture) == TextCollator::Root());
    }

    CHECK(TextCollator::Find(CultureTag()) == TextCollator::Root());
    CHECK(TextCollator() == TextCollator::Root());
}

TEST(TextCollator_OrderIsConsistentOnMixedText) {
    SystemAllocator allocator;
    Random random{0x5EED1301u};
    for (const StringView culture :
         {StringView("en"), StringView("ko"), StringView("ja"), StringView("zh"), StringView("cs"),
          StringView("da"), StringView("fr-CA"), StringView("th"), StringView("cu"),
          StringView("hu"), StringView("bo")}) {
        const TextCollator order = CollatorOf(culture);
        for (uint32 round = 0; round < 1500; ++round) {
            String texts[3] = {String(allocator), String(allocator), String(allocator)};
            for (String& text : texts) {
                AppendPieces(random, text);
            }

            const StringView a = texts[0].View();
            const StringView b = texts[1].View();
            const StringView c = texts[2].View();
            int coarser = 0;
            for (const TextCompareLevel level : Levels) {
                // 비교와 키, 반대칭은 Order가 본다.
                const int ab = Order(order, a, b, level);
                const int bc = Order(order, b, c, level);
                const int ac = Order(order, a, c, level);
                if (ab <= 0 && bc <= 0) {
                    CHECK(ac <= 0);
                    CHECK(ac < 0 || (ab == 0 && bc == 0));
                }

                if (ab >= 0 && bc >= 0) {
                    CHECK(ac >= 0);
                }

                // 앞 수준에서 갈린 순서는 뒤 수준에서도 같다.
                CHECK(coarser == 0 || ab == coarser);
                coarser = ab;
            }

            // NFC로 바꿔도 같은 글자다.
            StringBuilder<128> composed(allocator);
            REQUIRE(TryNormalize(NormalizationForm::NFC, a, composed));
            CHECK(Order(order, a, composed.View(), TextCompareLevel::Identical) == 0);
        }
    }
}

TEST(TextCollator_LongTextsUseTheTextAllocator) {
    SystemAllocator system;
    String left(system);
    String right(system);
    for (int index = 0; index < 2000; ++index) {
        REQUIRE(left.TryAppend("\u00E9b"));
        REQUIRE(right.TryAppend("e\u0301b"));
    }

    const TextCollator root = TextCollator::Root();
    CHECK(Order(root, left.View(), right.View(), TextCompareLevel::Identical) == 0);
    REQUIRE(left.TryAppend("a"));
    REQUIRE(right.TryAppend("b"));
    CHECK(Order(root, left.View(), right.View()) < 0);

    // 짧은 글자는 할당하지 않는다.
    String ascii(system);
    for (int index = 0; index < 128; ++index) {
        REQUIRE(ascii.TryAppend("a"));
    }

    String hangul(system);
    for (int index = 0; index < 28; ++index) {
        REQUIRE(hangul.TryAppend("\uAC01"));
    }

    test::NFailAllocator none(system);
    {
        const ScopedTextAllocatorOverride scope(none);
        CHECK(root.Compare("Zo\u00EB", "Zoe") > 0);
        // 문서에 적은 길이까지다: ASCII 128자, 받침 있는 한글 28자.
        CHECK(root.Compare(ascii.View(), "a") > 0);
        CHECK(CollatorOf("ko").Compare(hangul.View(), "\uAC01") > 0);
        CHECK(CollatorOf("ko").Compare("\u6F22\u5B57", "\uD55C\uC790") > 0);
    }

    CHECK(none.Attempts() == 0);
}

TEST(TextCollator_SortKeyErrorsLeaveTheOutput) {
    SystemAllocator system;
    const TextCollator root = TextCollator::Root();
    Array<uint8> key(system);
    REQUIRE(key.TryPushBack(uint8{7}));
    const auto invalid =
        root.TryMakeSortKey(StringView("a\xFF", 2), TextCompareLevel::Primary, key);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    CHECK(key.Size() == 1 && key[0] == 7);

    // 64 MiB까지다. ASCII만 든 글자도 같다.
    constexpr usize MaxBytes = usize{64} << 20;
    Array<char> large(system);
    REQUIRE(large.TryResize(MaxBytes + 1));
    for (char& byte : large) {
        byte = 'a';
    }

    const auto overflow =
        root.TryMakeSortKey(StringView(large.Data(), large.Size()), TextCompareLevel::Primary, key);
    CHECK(!overflow && overflow.Error() == ErrorCode::Overflow);
    CHECK(key.Size() == 1 && key[0] == 7);

    // 키는 뒤에 붙는다.
    REQUIRE(root.TryMakeSortKey("a", TextCompareLevel::Primary, key));
    CHECK(key.Size() == 1 + sizeof(uint32) && key[0] == 7);

    String longText(system);
    for (int index = 0; index < 300; ++index) {
        REQUIRE(longText.TryAppend("\u00E9"));
    }

    // 할당이 몇 번째에서 실패해도 out은 그대로다.
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    constexpr uint64 MaxAttempts = 200;
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        {
            const ScopedTextAllocatorOverride scope(failing);
            Array<uint8> out(failing);
            failing.FailOnAttempt(attempt);
            const auto made =
                root.TryMakeSortKey(longText.View(), TextCompareLevel::Identical, out);
            failing.DisableFailure();
            succeeded = static_cast<bool>(made);
            if (!succeeded) {
                ++failures;
                CHECK(made.Error() == ErrorCode::OutOfMemory && out.IsEmpty());
            }
        }

        CHECK(backing.Stats().liveAllocations == 0);
    }

    CHECK(succeeded && failures > 0);
}

} // namespace text_collator_tests_file
