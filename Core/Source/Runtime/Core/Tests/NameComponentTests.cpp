#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 이름 구성 요소 규칙(Docs/Design/AssetSystem 4.2절, Docs/Design/ObjectFoundations.ko.md 1.1·
// 1.2절)과 비교 키의 ASCII 빠른 경로를 검증한다.
using namespace rocks;
namespace name_component_tests_file {

namespace {

struct RejectCase {
    const char* text;
    usize bytes;
    NameComponentError reason;
    usize offset;
};

StringView View(const char* text) noexcept {
    usize bytes = 0;
    while (text[bytes] != '\0') {
        ++bytes;
    }

    return StringView(text, bytes);
}

} // namespace

TEST(NameComponent_AcceptsLettersNumbersMarksUnderscoreAndHyphen) {
    SystemAllocator allocator;
    const char* accepted[] = {"a",
                              "Body",
                              "1abc",
                              "a_b-c",
                              "\xED\x95\x9C\xEA\xB8\x80", // 한글
                              "q\xCC\x87",                // q + U+0307(합성형이 없는 결합 문자)
                              "Straße",
                              "COM10",
                              "CONX",
                              "LPT",
                              "COM\xC2\xB9x", // COM¹x(5 byte를 넘어 예약 이름이 아니다)
                              "\xD9\xA3x"};   // U+0663(Nd) 시작
    for (const char* text : accepted) {
        NameComponentError reason = NameComponentError::Empty;
        usize offset = 99;
        CHECK(ValidateNameComponent(View(text), allocator, &reason, &offset));
        CHECK(reason == NameComponentError::None);
        CHECK(offset == 0);
    }

    // 64 byte 경계(ASCII와 3 byte 문자 21개 + 1 byte).
    char longest[MaxNameComponentBytes];
    for (char& character : longest) {
        character = 'a';
    }

    CHECK(ValidateNameComponent(StringView(longest, sizeof(longest)), allocator));
    char wide[MaxNameComponentBytes];
    for (usize index = 0; index < 21; ++index) {
        wide[index * 3] = static_cast<char>(0xED);
        wide[index * 3 + 1] = static_cast<char>(0x95);
        wide[index * 3 + 2] = static_cast<char>(0x9C);
    }

    wide[63] = 'z';
    CHECK(ValidateNameComponent(StringView(wide, sizeof(wide)), allocator));
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(NameComponent_RejectsWithReasonAndOffset) {
    SystemAllocator allocator;
    char tooLong[MaxNameComponentBytes + 1];
    for (char& character : tooLong) {
        character = 'a';
    }

    const RejectCase cases[] = {
        {"", 0, NameComponentError::Empty, 0},
        {tooLong, sizeof(tooLong), NameComponentError::TooLong, MaxNameComponentBytes},
        {"A\xCC\x8A", 3, NameComponentError::NotNfc, 0},   // A + U+030A(분해형 Å)
        {"abe\xCC\x81", 5, NameComponentError::NotNfc, 2}, // e + U+0301
        {"_a", 2, NameComponentError::InvalidFirst, 0},
        {"-a", 2, NameComponentError::InvalidFirst, 0},
        {"\xCC\x81z", 3, NameComponentError::InvalidFirst, 0}, // M* 시작
        {"a b", 3, NameComponentError::InvalidCharacter, 1},
        {"a.b", 3, NameComponentError::InvalidCharacter, 1},
        {"a/b", 3, NameComponentError::InvalidCharacter, 1},
        {"ab\xFF", 3, NameComponentError::InvalidCharacter, 2},         // 잘못된 UTF-8
        {"a\xC3", 2, NameComponentError::InvalidCharacter, 1},          // 잘린 sequence
        {"a\xE2\x80\x8Bz", 5, NameComponentError::DefaultIgnorable, 1}, // U+200B
        {"a\xEF\xB8\x8F", 4, NameComponentError::DefaultIgnorable, 1},  // U+FE0F(Mn)
        {"\xE2\x80\x8Bz", 4, NameComponentError::DefaultIgnorable, 0},
        {"CON", 3, NameComponentError::ReservedDeviceName, 0},
        {"Nul", 3, NameComponentError::ReservedDeviceName, 0},
        {"com1", 4, NameComponentError::ReservedDeviceName, 0},
        {"COM0", 4, NameComponentError::ReservedDeviceName, 0},
        {"lpt9", 4, NameComponentError::ReservedDeviceName, 0},
        {"LPT\xC2\xB9", 5, NameComponentError::ReservedDeviceName, 0}, // LPT¹
        {"com\xC2\xB3", 5, NameComponentError::ReservedDeviceName, 0}, // com³
    };
    for (const RejectCase& entry : cases) {
        NameComponentError reason = NameComponentError::None;
        usize offset = 99;
        auto result =
            ValidateNameComponent(StringView(entry.text, entry.bytes), allocator, &reason, &offset);
        CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
        CHECK(reason == entry.reason);
        CHECK(offset == entry.offset);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 분해하면 정규화기의 스택 자리(32글자)를 넘는 63 byte 이름이다. 앞의 것은 NFC(소문자 ᾂ + 점
// 30개)이고, 뒤의 것은 같은 이름을 덜 합친 표기(ἂ + 점 29개 + 아래 이오타)라 NFC가 아니다.
constexpr char LongMarksName[] = "\xE1\xBE\x82"
                                 "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                 "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                 "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                 "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                 "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87";
constexpr char LongMarksNotNfc[] = "\xE1\xBC\x82"
                                   "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                   "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                   "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                   "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                   "\xCC\x87\xCC\x87\xCC\x87\xCC\x87\xCC\x87"
                                   "\xCD\x85";

// 짧은 이름은 애매한 결합 문자가 있어도 할당하지 않고, 결합 문자가 길게 이어진 이름만 scratch를
// 쓴다. 그 할당 실패는 OutOfMemory이고 reason은 None이다.
TEST(NameComponent_NfcScratchAllocationFailureIsOutOfMemory) {
    SystemAllocator system;
    rocks::test::NFailAllocator allocator(system);
    allocator.FailOnAttempt(1);
    CHECK(ValidateNameComponent(View("Body_01"), allocator));
    CHECK(ValidateNameComponent(View("\xED\x95\x9C\xEA\xB8\x80"), allocator));
    CHECK(ValidateNameComponent(View("q\xCC\x87"), allocator));
    CHECK(allocator.Attempts() == 0);

    NameComponentError reason = NameComponentError::Empty;
    auto failed = ValidateNameComponent(View(LongMarksName), allocator, &reason);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    CHECK(reason == NameComponentError::None);

    // 분해형 이름은 판정·위치 계산의 어느 할당이 실패해도 OutOfMemory이고, 할당이 모두 되면
    // NotNfc다.
    bool reachedVerdict = false;
    for (uint64 attempt = 1; attempt < 64 && !reachedVerdict; ++attempt) {
        allocator.FailOnAttempt(attempt);
        usize offset = 99;
        auto result = ValidateNameComponent(View(LongMarksNotNfc), allocator, &reason, &offset);
        REQUIRE(!result);
        if (result.Error() == ErrorCode::InvalidArgument) {
            CHECK(reason == NameComponentError::NotNfc);
            CHECK(offset == 0);
            reachedVerdict = true;
        } else {
            CHECK(result.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(reachedVerdict);
    // 위치를 묻지 않으면 위치 계산용 정규화를 하지 않는다(판정 할당만 있다).
    allocator.DisableFailure();
    CHECK(ValidateNameComponent(View(LongMarksNotNfc), allocator, &reason).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(reason == NameComponentError::NotNfc);
    const uint64 verdictOnly = allocator.Attempts();
    allocator.DisableFailure();
    usize position = 99;
    CHECK(ValidateNameComponent(View(LongMarksNotNfc), allocator, &reason, &position).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(position == 0);
    CHECK(verdictOnly > 0 && verdictOnly < allocator.Attempts());
    allocator.DisableFailure();
    CHECK(ValidateNameComponent(View(LongMarksName), allocator));
    CHECK(system.Stats().liveAllocations == 0);
}

// ASCII 이름의 키는 ASCII 소문자화로 할당 없이 만들고 TryMakeCaselessKey와 같다.
TEST(NameComponentKey_AsciiFastPathMatchesCaselessKeyWithoutAllocation) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    failing.FailOnAttempt(1);
    char ascii[96];
    usize count = 0;
    for (int character = 0x20; character < 0x7F; ++character) {
        ascii[count++] = static_cast<char>(character);
    }

    // 32 byte 조각마다 비교한다(인라인 buffer 안).
    for (usize start = 0; start < count; start += 32) {
        const usize bytes = count - start < 32 ? count - start : 32;
        const StringView piece(ascii + start, bytes);
        StringBuilder<128> fast(failing);
        REQUIRE(TryMakeNameComponentKey(piece, fast));
        StringBuilder<128> general(system);
        REQUIRE(TryMakeCaselessKey(piece, general));
        CHECK(fast.View() == general.View());
    }

    CHECK(failing.Attempts() == 0);
    StringBuilder<128> body(failing);
    REQUIRE(TryMakeNameComponentKey(View("BoDy_X-9"), body));
    CHECK(body.View() == View("body_x-9"));
    CHECK(failing.Attempts() == 0);
    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NameComponentKey_NonAsciiUsesCaselessKeyAndKeepsOutputOnFailure) {
    SystemAllocator system;
    // Å(U+00C5)와 å(U+00E5)는 같은 키, Straße와 STRASSE는 다른 키(단순 folding).
    StringBuilder<128> upper(system);
    StringBuilder<128> lower(system);
    REQUIRE(TryMakeNameComponentKey(View("\xC3\x85x"), upper));
    REQUIRE(TryMakeNameComponentKey(View("\xC3\xA5X"), lower));
    CHECK(upper.View() == lower.View());
    StringBuilder<128> sharp(system);
    StringBuilder<128> doubled(system);
    REQUIRE(TryMakeNameComponentKey(View("Straße"), sharp));
    REQUIRE(TryMakeNameComponentKey(View("STRASSE"), doubled));
    CHECK(!(sharp.View() == doubled.View()));

    // 기존 내용 뒤에 붙이고, 실패하면 그대로 둔다.
    rocks::test::NFailAllocator failing(system);
    StringBuilder<128> out(failing);
    REQUIRE(out.TryAppend(View("x:")));
    REQUIRE(TryMakeNameComponentKey(View("Ab"), out));
    CHECK(out.View() == View("x:ab"));
    failing.FailOnAttempt(1);
    auto failed = TryMakeNameComponentKey(View(LongMarksName), out);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    CHECK(out.View() == View("x:ab"));
    failing.DisableFailure();
    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NameComponentClean_RewritesToTheRules) {
    // 파일 이름 줄기·다른 엔진 이름 → 이름 구성 요소(Docs/Design/RocksStrata 23.3절).
    struct CleanCase {
        const char* original;
        const char* prefix;
        const char* expected;
        bool changed;
    };

    const CleanCase cases[] = {
        // 이미 맞는 이름은 그대로(숫자 시작·'-'·'_' 가운데 포함).
        {"Rock", "Asset", "Rock", false},
        {"1st-Rock_2", "Asset", "1st-Rock_2", false},
        // 공백·'.'·기호는 '_'.
        {"My Rock.v2", "Asset", "My_Rock_v2", true},
        {"a@b#c", "Asset", "a_b_c", true},
        // 첫 문자가 L*·N*가 아니면 prefix.
        {"_Shared", "U", "U_Shared", true},
        {"-x", "Asset", "Asset-x", true},
        {" x", "Asset", "Asset_x", true},
        // Windows 예약 이름(대소문자 무시, 위첨자 숫자 포함)은 prefix.
        {"CON", "Asset", "AssetCON", true},
        {"aux", "U", "Uaux", true},
        {"com\xC2\xB9", "Asset", "Assetcom\xC2\xB9", true},
        // Default_Ignorable(ZWSP — Cf, CGJ — Mn이지만 보이지 않음)는 '_'.
        {"A\xE2\x80\x8B"
         "B",
         "Asset", "A_B", true},
        {"A\xCD\x8F"
         "B",
         "Asset", "A_B", true},
        // 결합 문자로 시작하면 prefix와 합성된다(E + U+0301 → É).
        {"\xCC\x81x", "E", "\xC3\x89x", true},
        // NFC가 아닌 입력은 정규화만(바꾸기가 아니다).
        {"e\xCC\x81", "Asset", "\xC3\xA9", false},
        // 비ASCII 문자는 그대로(한글 L*).
        {"\xEB\x8F\x8C 1", "Asset", "\xEB\x8F\x8C_1", true},
        // 빈 입력은 prefix만.
        {"", "Asset", "Asset", true},
    };

    SystemAllocator system;
    for (const CleanCase& item : cases) {
        StringBuilder<128> out(system);
        auto cleaned = AppendCleanNameComponent(View(item.original), View(item.prefix), out);
        CHECK(cleaned && cleaned.Value() == item.changed && out.View() == View(item.expected));
        CHECK(ValidateNameComponent(out.View(), system));
    }

    // 64 byte를 넘는 결과는 자르지 않는다(호출자 몫).
    char longName[MaxNameComponentBytes + 8];
    for (char& character : longName) {
        character = 'a';
    }

    StringBuilder<128> longOut(system);
    auto longCleaned =
        AppendCleanNameComponent(StringView(longName, sizeof(longName)), View("Asset"), longOut);
    CHECK(longCleaned && !longCleaned.Value() && longOut.ByteCount() == sizeof(longName));

    // 잘못된 prefix·UTF-8은 InvalidArgument이고 out은 그대로다.
    StringBuilder<128> out(system);
    REQUIRE(out.TryAppend(View("x:")));
    const char* badPrefixes[] = {"", "a b", "_U", "CON"};
    for (const char* prefix : badPrefixes) {
        auto rejected = AppendCleanNameComponent(View("Rock"), View(prefix), out);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    }

    auto invalid = AppendCleanNameComponent(View("\xFF"), View("Asset"), out);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    CHECK(out.View() == View("x:"));

    // 기존 내용 뒤에 붙인다.
    REQUIRE(AppendCleanNameComponent(View("a b"), View("Asset"), out));
    CHECK(out.View() == View("x:a_b"));
    CHECK(system.Stats().liveAllocations == 0);
}

// 이름 경로 키(29.34절 c5-D2): 구성 요소마다 '/'와 구성 요소 키, 구성 요소 수. '/' 없음·빈 구성
// 요소·규칙 위반은 InvalidArgument다.
TEST(NameComponentPath_KeyAndComponents) {
    SystemAllocator system;
    StringBuilder<128> key(system);
    auto made = TryMakeNamePathKey(View("/Game/Props/Door"), system, key);
    REQUIRE(made);
    CHECK(made.Value() == 3);
    CHECK(key.View() == View("/game/props/door"));

    StringBuilder<128> one(system);
    auto single = TryMakeNamePathKey(View("/Game"), system, one);
    REQUIRE(single);
    CHECK(single.Value() == 1);
    CHECK(one.View() == View("/game"));

    // 비ASCII 구성 요소는 caseless 키다(Å와 å는 같은 키).
    StringBuilder<128> upper(system);
    StringBuilder<128> lower(system);
    REQUIRE(TryMakeNamePathKey(View("/Game/\xC3\x85x"), system, upper));
    REQUIRE(TryMakeNamePathKey(View("/game/\xC3\xA5X"), system, lower));
    CHECK(upper.View() == lower.View());

    const char* rejected[] = {"",          "Game/Door", "/",
                              "/Game/",    "//Door",    "/Game//Door",
                              "/Game/a b", "/Game/CON", "/Game/\xFF"};
    for (const char* path : rejected) {
        StringBuilder<128> out(system);
        auto failed = TryMakeNamePathKey(View(path), system, out);
        CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(system.Stats().liveAllocations == 0);
}

} // namespace name_component_tests_file
