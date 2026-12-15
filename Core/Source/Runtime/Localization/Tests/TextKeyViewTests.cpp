#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Localization/TextKey.h>
#include <Localization/TextKeyView.h>
#include "TextContextTestSupport.h"

// 키 보기 데이터(Docs/Design/Localization 7.8절 "키 보기 구현 규칙", 10장 "키 보기
// 데이터(LZ3k2a)"): 부분 모으기(코드 문구·Format 패턴과 인자 넘긴 순·중첩·같은 노드 한 번·공유
// DAG·값 빠짐·상한과 잘림·저장된 Localized·깊이·할당 실패), 상태(원문·pseudo·번역·확정 전·낡음·
// 없음·문법 틀림·사슬 가림·원문 언어 변형), 상태 이름, 키 영역.
using namespace rocks;

namespace text_key_view_tests_file {

using namespace rocks::test::localization;

namespace {

constexpr TextId AssetId{0x4b4559564945570aULL, 1};
constexpr uint64 AssetRevision = 7;

// 공유 DAG 시험의 층 수다(잎이 깊이 61 — 해석 깊이 한도 64 안, 펼치면 2^60 방문).
constexpr usize DagLevels = 60;
// 깊이 한도를 넘는 중첩 층 수다(잎이 깊이 65).
constexpr usize TooDeepLevels = 64;
// 할당 실패를 주입해 볼 최대 회차다(그 안에서 성공해야 한다).
constexpr uint64 MaxAllocationAttempts = 64;

// part의 코드 문구 키다(없으면 빈 뷰).
StringView KeyOf(const Text& part) {
    TextPersistentView view;
    const bool read = static_cast<bool>(part.TryGetPersistentForm(view));
    CHECK(read);
    return view.key;
}

// 코드 문구 key·source의 맞는 revision 항목이다.
CatalogEntry EntryOf(StringView key, StringView source, StringView translation,
                     bool unaccepted = false) {
    CatalogEntry entry;
    entry.id = CodeKeyTextId(key);
    entry.sourceRevision = CodeTextSourceRevision(source);
    entry.translation = translation;
    entry.unaccepted = unaccepted;
    return entry;
}

// culture 태그와 사슬로 문맥을 만든다. 만들 수 없으면 Fatal이다.
TextContextSnapshot ChainContext(StringView culture, Span<const CatalogSnapshot> chain) {
    auto made = TextContextSnapshot::Create(CultureTag::Parse(culture).Value(), chain);
    if (!made) {
        platform::Fatal("The key view test context could not be created");
    }

    return Move(made.Value());
}

// part의 상태다. 실패면 Fatal이다(실패를 보는 시험은 직접 부른다).
TextKeyState StateOf(const Text& part, const TextContextSnapshot& context) {
    auto described = DescribeTextKeyPart(part, context);
    if (!described) {
        platform::Fatal("The key view test part could not be described");
    }

    return described.Value();
}

} // namespace

TEST(TextKeyView_CollectsCodeTextsInFormatOrder) {
    SystemAllocator allocator;
    Array<Text> parts(allocator);

    // 코드 문구 하나.
    const Text hello = Loc("KeyView.Hello", "Hello");
    auto single = CollectTextKeyParts(hello, parts, TextKeyViewMaxParts);
    REQUIRE(single);
    CHECK(!single.Value());
    REQUIRE(parts.Size() == 1);
    CHECK(KeyOf(parts[0]) == "KeyView.Hello");

    // Format: 패턴 먼저, 그다음 인자 넘긴 순(패턴 안 자리 순이 아니다). 값·Invariant·숫자는
    // 빠지고 중첩 Format은 그 자리에서 걷는다.
    parts.Clear();
    const Text inner =
        Text::Format(Loc("KeyView.Inner", "by {Who}"), {{"Who", Loc("KeyView.Who", "someone")}});
    const Text outer = Text::Format(Loc("KeyView.Outer", "{Value} {Detail} {Label} {Count} {Name}"),
                                    {{"Name", Loc("KeyView.Name", "Bob")},
                                     {"Count", 3},
                                     {"Label", Invariant("v1")},
                                     {"Detail", inner},
                                     {"Value", Text::FromValue("file.txt")}});
    auto collected = CollectTextKeyParts(outer, parts, TextKeyViewMaxParts);
    REQUIRE(collected);
    CHECK(!collected.Value());
    REQUIRE(parts.Size() == 4);
    CHECK(KeyOf(parts[0]) == "KeyView.Outer");
    CHECK(KeyOf(parts[1]) == "KeyView.Name");
    CHECK(KeyOf(parts[2]) == "KeyView.Inner");
    CHECK(KeyOf(parts[3]) == "KeyView.Who");

    // 같은 노드는 한 번이다. 상한에 닿은 뒤 같은 노드만 다시 나오면 잘림이 아니다.
    parts.Clear();
    const Text twice = Loc("KeyView.Twice", "again");
    const Text repeated =
        Text::Format(Loc("KeyView.Pair", "{A} {B}"), {{"A", twice}, {"B", twice}});
    constexpr usize PairParts = 2;
    auto pair = CollectTextKeyParts(repeated, parts, PairParts);
    REQUIRE(pair);
    CHECK(!pair.Value());
    REQUIRE(parts.Size() == PairParts);
    CHECK(KeyOf(parts[0]) == "KeyView.Pair");
    CHECK(KeyOf(parts[1]) == "KeyView.Twice");

    // 같은 Text를 두 인자로 공유한 층을 쌓은 DAG는 노드 수만큼만 걷는다(펼치면 2^60).
    parts.Clear();
    Text shared = Loc("KeyView.Leaf", "leaf");
    for (usize level = 0; level < DagLevels; ++level) {
        shared = Text::Format(Loc("KeyView.Dag", "{A}{B}"), {{"A", shared}, {"B", shared}});
    }

    auto dag = CollectTextKeyParts(shared, parts, TextKeyViewMaxParts);
    REQUIRE(dag);
    CHECK(!dag.Value());
    REQUIRE(parts.Size() == 2);
    CHECK(KeyOf(parts[0]) == "KeyView.Dag");
    CHECK(KeyOf(parts[1]) == "KeyView.Leaf");
}

TEST(TextKeyView_SkipsValuesAndStopsAtTheLimit) {
    SystemAllocator allocator;
    Array<Text> parts(allocator);

    // 값·Invariant·숫자·무효 Text는 부분이 없다.
    const Text value = Text::FromValue("Report.txt");
    const Text invariant = Invariant("v1.2");
    const Text number = Text::Integer(42);
    const Text empty;
    const Text* const texts[] = {&value, &invariant, &number, &empty};
    for (const Text* text : texts) {
        auto collected = CollectTextKeyParts(*text, parts, TextKeyViewMaxParts);
        REQUIRE(collected);
        CHECK(!collected.Value());
        CHECK(parts.IsEmpty());
    }

    // 저장된 Localized(에셋 문구)는 키 없는 부분이다.
    auto asset = Text::Localized(AssetId, AssetRevision, "Sword");
    REQUIRE(asset);
    REQUIRE(CollectTextKeyParts(asset.Value(), parts, TextKeyViewMaxParts));
    REQUIRE(parts.Size() == 1);
    CHECK(KeyOf(parts[0]).IsEmpty());

    // 상한: 정확히 maxParts개면 잘리지 않고, 더 있으면 멈추고 잘림이다. out의 앞 내용은 그대로이고
    // 비교하지 않는다(같은 노드가 out에 있어도 다시 넣는다).
    const Text three = Text::Format(Loc("KeyView.Three", "{A}{B}"),
                                    {{"A", Loc("KeyView.A", "a")}, {"B", Loc("KeyView.B", "b")}});
    constexpr usize ThreeParts = 3;
    constexpr usize TwoParts = 2;
    auto exact = CollectTextKeyParts(three, parts, ThreeParts);
    REQUIRE(exact);
    CHECK(!exact.Value());
    REQUIRE(parts.Size() == ThreeParts + 1);
    CHECK(KeyOf(parts[0]).IsEmpty());
    auto again = CollectTextKeyParts(three, parts, ThreeParts);
    REQUIRE(again);
    CHECK(parts.Size() == ThreeParts * 2 + 1);

    parts.Clear();
    auto cut = CollectTextKeyParts(three, parts, TwoParts);
    REQUIRE(cut);
    CHECK(cut.Value());
    REQUIRE(parts.Size() == TwoParts);
    CHECK(KeyOf(parts[1]) == "KeyView.A");

    CHECK(CollectTextKeyParts(three, parts, 0).Error() == ErrorCode::InvalidArgument);

    // 해석 깊이 한도를 넘는 중첩은 InvalidArgument다.
    Text deep = Loc("KeyView.Deep", "deep");
    for (usize level = 0; level < TooDeepLevels; ++level) {
        deep = Text::Format(Loc("KeyView.Nest", "({Inner})"), {{"Inner", deep}});
    }

    parts.Clear();
    CHECK(CollectTextKeyParts(deep, parts, TextKeyViewMaxParts).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(TextKeyView_ReportsAllocationFailure) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    const Text text = Text::Format(Loc("KeyView.Fail", "{A} {B}"),
                                   {{"A", Loc("KeyView.FailA", "a")},
                                    {"B", Text::Format(Loc("KeyView.FailInner", "<{C}>"),
                                                       {{"C", Loc("KeyView.FailC", "c")}})}});

    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAllocationAttempts && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        Array<Text> parts(failing);
        auto collected = CollectTextKeyParts(text, parts, TextKeyViewMaxParts);
        if (!collected) {
            CHECK(collected.Error() == ErrorCode::OutOfMemory);
            continue;
        }

        CHECK(failing.Attempts() < attempt);
        CHECK(!collected.Value());
        CHECK(parts.Size() == 4);
        succeeded = true;
    }

    failing.DisableFailure();
    CHECK(succeeded);
}

TEST(TextKeyView_DescribesTheStateInTheContext) {
    const Text translated = Loc("KeyView.Translated", "Open");
    const Text unaccepted = Loc("KeyView.Unaccepted", "Find");
    const Text stale = Loc("KeyView.Stale", "Close");
    const Text staleUnaccepted = Loc("KeyView.StaleUnaccepted", "Copy");
    const Text missing = Loc("KeyView.Missing", "Save");
    const Text invalid = Loc("KeyView.Invalid", "Paste");
    const Text invalidUnaccepted = Loc("KeyView.InvalidUnaccepted", "Cut");
    CatalogEntry staleEntry = EntryOf("KeyView.Stale", "Close", "닫기");
    ++staleEntry.sourceRevision;
    CatalogEntry staleUnacceptedEntry = EntryOf("KeyView.StaleUnaccepted", "Copy", "복사", true);
    ++staleUnacceptedEntry.sourceRevision;
    const CatalogEntry entries[] = {
        EntryOf("KeyView.Translated", "Open", "열기"),
        EntryOf("KeyView.Unaccepted", "Find", "찾기", true),
        staleEntry,
        staleUnacceptedEntry,
        EntryOf("KeyView.Invalid", "Paste", "{붙이기"),
        EntryOf("KeyView.InvalidUnaccepted", "Cut", "{자르기", true),
    };
    auto catalog = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    const TextContextSnapshot korean = ContextOf(catalog.Value());

    CHECK(StateOf(translated, korean) == TextKeyState::Translated);
    CHECK(StateOf(unaccepted, korean) == TextKeyState::Unaccepted);
    CHECK(StateOf(stale, korean) == TextKeyState::Stale);
    CHECK(StateOf(staleUnaccepted, korean) == TextKeyState::Stale);
    CHECK(StateOf(missing, korean) == TextKeyState::Missing);
    CHECK(StateOf(invalid, korean) == TextKeyState::Invalid);
    CHECK(StateOf(invalidUnaccepted, korean) == TextKeyState::Invalid);

    // 원문 언어·pseudo 문맥은 찾지 않는다(확정 전 항목이 있어도).
    const TextContextSnapshot source = TextContextSnapshot::Source();
    CHECK(StateOf(translated, source) == TextKeyState::Source);
    CHECK(StateOf(unaccepted, source) == TextKeyState::Source);
    if constexpr (!IsReleaseBuild) {
        const TextContextSnapshot pseudo = ChainContext("pseudo", Span<const CatalogSnapshot>());
        CHECK(StateOf(unaccepted, pseudo) == TextKeyState::Pseudo);
        CHECK(StateOf(missing, pseudo) == TextKeyState::Pseudo);
    }

    // 키 없는 에셋 부분도 같은 규칙이다.
    auto asset = Text::Localized(AssetId, AssetRevision, "Sword");
    REQUIRE(asset);
    CHECK(StateOf(asset.Value(), korean) == TextKeyState::Missing);
    CatalogEntry assetEntry;
    assetEntry.id = AssetId;
    assetEntry.sourceRevision = AssetRevision;
    assetEntry.translation = "검";
    auto assetCatalog = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(&assetEntry, 1));
    REQUIRE(assetCatalog);
    CHECK(StateOf(asset.Value(), ContextOf(assetCatalog.Value())) == TextKeyState::Translated);

    // 번역 대상이 아닌 Text와 무효 문맥은 InvalidArgument다.
    CHECK(DescribeTextKeyPart(Text::FromValue("x"), korean).Error() == ErrorCode::InvalidArgument);
    CHECK(DescribeTextKeyPart(Invariant("x"), korean).Error() == ErrorCode::InvalidArgument);
    CHECK(DescribeTextKeyPart(Text(), korean).Error() == ErrorCode::InvalidArgument);
    CHECK(DescribeTextKeyPart(translated, TextContextSnapshot()).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(TextKeyView_FollowsTheChosenTranslationInTheChain) {
    // 앞 단계(ko-KR)의 확정 번역이 뒤 단계(ko)의 확정 전 항목을 가리고, 반대도 그렇다.
    const Text shadowed = Loc("KeyView.Shadowed", "Open");
    const Text preview = Loc("KeyView.Preview", "Save");
    const Text fallback = Loc("KeyView.Fallback", "Close");
    const CatalogEntry regionEntries[] = {
        EntryOf("KeyView.Shadowed", "Open", "열기(지역)"),
        EntryOf("KeyView.Preview", "Save", "저장(지역)", true),
    };
    const CatalogEntry languageEntries[] = {
        EntryOf("KeyView.Shadowed", "Open", "열기", true),
        EntryOf("KeyView.Preview", "Save", "저장"),
        EntryOf("KeyView.Fallback", "Close", "닫기", true),
    };
    auto region = CatalogSnapshot::Create("ko-KR", 1, Span<const CatalogEntry>(regionEntries));
    auto language = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(languageEntries));
    REQUIRE(region);
    REQUIRE(language);
    auto regionClone = region.Value().Clone();
    auto languageClone = language.Value().Clone();
    REQUIRE(regionClone);
    REQUIRE(languageClone);
    const CatalogSnapshot chain[] = {Move(regionClone.Value()), Move(languageClone.Value())};
    const TextContextSnapshot context = ChainContext("ko-KR", Span<const CatalogSnapshot>(chain));
    CHECK(StateOf(shadowed, context) == TextKeyState::Translated);
    CHECK(StateOf(preview, context) == TextKeyState::Unaccepted);
    CHECK(StateOf(fallback, context) == TextKeyState::Unaccepted);
    CHECK(StateOf(shadowed, ContextOf(language.Value())) == TextKeyState::Unaccepted);

    // 원문 언어의 변형(en-GB): 사슬에 없으면 원문이 정상(source), 있으면 translated다.
    const Text colour = Loc("KeyView.Colour", "Color");
    const CatalogEntry britishEntries[] = {EntryOf("KeyView.Colour", "Color", "Colour")};
    auto british = CatalogSnapshot::Create("en-GB", 1, Span<const CatalogEntry>(britishEntries));
    REQUIRE(british);
    const TextContextSnapshot britishContext = ContextOf(british.Value());
    CHECK(StateOf(colour, britishContext) == TextKeyState::Translated);
    CHECK(StateOf(shadowed, britishContext) == TextKeyState::Source);
}

TEST(TextKeyView_StateNamesAndKeyArea) {
    CHECK(TextKeyStateName(TextKeyState::Source) == "source");
    CHECK(TextKeyStateName(TextKeyState::Pseudo) == "pseudo");
    CHECK(TextKeyStateName(TextKeyState::Translated) == "translated");
    CHECK(TextKeyStateName(TextKeyState::Unaccepted) == "unaccepted");
    CHECK(TextKeyStateName(TextKeyState::Stale) == "stale");
    CHECK(TextKeyStateName(TextKeyState::Missing) == "missing");
    CHECK(TextKeyStateName(TextKeyState::Invalid) == "invalid");

    CHECK(TextKeyArea("Shell.Menu.File") == "Shell");
    CHECK(TextKeyArea("Single") == "Single");
    CHECK(TextKeyArea(StringView()).IsEmpty());
}

TEST(TextKeyView_ReadsThePartIdentity) {
    // 코드 문구는 키와 키에서 파생한 id다.
    const Text code = Loc("KeyView.Identity", "Identity");
    TextKeyPartIdentity identity;
    REQUIRE(ReadTextKeyPart(code, identity));
    CHECK(identity.key == "KeyView.Identity");
    CHECK(identity.id == CodeKeyTextId("KeyView.Identity"));
    CHECK(!identity.metadata);

    // 에셋 문구는 키 없이 id다.
    auto asset = Text::Localized(AssetId, AssetRevision, "Asset");
    REQUIRE(asset);
    REQUIRE(ReadTextKeyPart(asset.Value(), identity));
    CHECK(identity.key.IsEmpty());
    CHECK(identity.id == AssetId);
    CHECK(!identity.metadata);

    // 메타데이터 문구는 저장 형태가 없어도 id와 표지를 읽는다. Format 인자로 들어가면 부분이다.
    auto metadata = Text::Metadata(AssetId, "Max Health");
    REQUIRE(metadata);
    REQUIRE(ReadTextKeyPart(metadata.Value(), identity));
    CHECK(identity.key.IsEmpty());
    CHECK(identity.id == AssetId);
    CHECK(identity.metadata);
    SystemAllocator allocator;
    Array<Text> parts(allocator);
    const Text line = Text::Format(Text::FromValue("{Name}:"), {{"Name", metadata.Value()}});
    REQUIRE(CollectTextKeyParts(line, parts, TextKeyViewMaxParts));
    REQUIRE(parts.Size() == 1);
    REQUIRE(ReadTextKeyPart(parts[0], identity));
    CHECK(identity.metadata);

    // 번역 대상이 아니면 거부하고 out을 건드리지 않는다.
    CHECK(ReadTextKeyPart(Text::FromValue("42"), identity).Error() == ErrorCode::InvalidArgument);
    CHECK(ReadTextKeyPart(Text(), identity).Error() == ErrorCode::InvalidArgument);
    CHECK(identity.metadata);
}

} // namespace text_key_view_tests_file
