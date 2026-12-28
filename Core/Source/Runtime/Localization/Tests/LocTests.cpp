#include "NativeWorkers.h"
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextMemory.h>
#include <Platform/Memory.h>
#include "TextContextTestSupport.h"

// 코드 문구 Loc·Invariant와 intern 표(Docs/Design/Localization 4.2–4.4절, LZ1b). 컴파일 때 거부는
// Rocks.ToolTests Native.LocCompilerContracts가 본다.
using namespace rocks;

namespace loc_tests_file {

using namespace rocks::test::localization;

namespace {

// 컴파일 때 값이다(consteval 결과는 constexpr 상수가 된다).
constexpr TextLiteral SaveText = Loc("LocTest.Save", "Save", {.note = "Verb.", .maxChars = 12});
constexpr TextLiteral CrossText = Invariant("X");
static_assert(SaveText.Key() == StringView("LocTest.Save"));
static_assert(SaveText.Source() == StringView("Save"));
static_assert(!SaveText.IsInvariant());
static_assert(CrossText.IsInvariant() && CrossText.Key().IsEmpty());
static_assert(Loc("A_1.b2.C", "\xED\x95\x9C").Source().ByteCount() == 3);

// 원문 revision 기준값이다(Python blake3로 따로 계산 — 도메인·길이 접두 형식, DeriveGuid.h).
constexpr uint64 FileSourceRevision = 0xE4A8AC633845EE3Eull;
constexpr uint64 EmptySourceRevision = 0x70FD426CA695DEEEull;

// 서로 다른 리터럴 Count개를 만든다(Set마다 다른 키 — 시험끼리 intern 상태를 나누지 않게).
template <char Set, usize Index>
struct NumberedLiteral {
    static constexpr char Digit(usize scale) noexcept {
        return static_cast<char>('0' + Index / scale % 10);
    }

    static constexpr char key[] = {'L', 'o', 'c',         'T',        'e',       's',      't',
                                   '.', Set, Digit(1000), Digit(100), Digit(10), Digit(1), '\0'};
    static constexpr char source[] = {'S', Set, Digit(1000), Digit(100), Digit(10), Digit(1), '\0'};
};

template <usize Count>
struct LiteralSet {
    TextLiteral items[Count];
};

template <char Set, usize... Indices>
constexpr LiteralSet<sizeof...(Indices)> MakeLiterals(IndexSequence<Indices...>) noexcept {
    return {{Loc(NumberedLiteral<Set, Indices>::key, NumberedLiteral<Set, Indices>::source)...}};
}

// 주소 표가 여러 번 자라는 개수다(첫 표 256칸, 절반을 넘으면 두 배).
constexpr usize ManyLiterals = 600;
constexpr LiteralSet<ManyLiterals> GrowthLiterals =
    MakeLiterals<'G'>(MakeIndexSequence<ManyLiterals>{});
// 경합 시험의 개수다.
constexpr usize RaceLiteralCount = 2000;
constexpr LiteralSet<RaceLiteralCount> RaceLiterals =
    MakeLiterals<'R'>(MakeIndexSequence<RaceLiteralCount>{});

// literal이 만든 Text가 그 키·원문의 코드 문구(CodeLiteral, TextId v2)인지 본다.
bool IsCodeText(const Text& text, const TextLiteral& literal) noexcept {
    TextPersistentView view;
    if (!text.TryGetPersistentForm(view)) {
        return false;
    }

    if (literal.IsInvariant()) {
        return view.form == TextPersistentForm::Invariant && view.source == literal.Source();
    }

    // 코드 문구는 키 참조로 저장한다(CodeLiteral — 4.9절).
    return view.form == TextPersistentForm::CodeLiteral && view.key == literal.Key() &&
           view.source == literal.Source() && view.id == CodeKeyTextId(literal.Key()) &&
           view.sourceRevision == CodeTextSourceRevision(literal.Source());
}

StringView Resolved(const Text& text, const TextContextSnapshot& context,
                    ResolvedText& storage) noexcept {
    auto resolved = ResolveText(text, context);
    if (!resolved) {
        return {};
    }

    storage = Move(resolved.Value());
    return storage.value.View();
}

} // namespace

TEST(Loc_SourceRevisionMatchesGoldenAndIsNeverZero) {
    CHECK(CodeTextSourceRevision("File") == FileSourceRevision);
    CHECK(CodeTextSourceRevision("") == EmptySourceRevision);
    CHECK(CodeTextSourceRevision("File") != CodeTextSourceRevision("Files"));
}

TEST(Loc_ConvertsToLocalizedTextWithKeyIdentity) {
    const Text save = SaveText;
    CHECK(IsCodeText(save, SaveText));
    // TextId는 키만으로 정한다(원문은 revision에만 든다 — 4.3절).
    TextPersistentView view;
    REQUIRE(save.TryGetPersistentForm(view));
    CHECK(view.id == CodeKeyTextId("LocTest.Save"));
    CHECK(view.id != CodeKeyTextId("LocTest.Save2"));
    CHECK(CodeKeyTextId("LocTest.Save") != CodeKeyTextId("locTest.Save"));

    const Text cross = CrossText;
    CHECK(IsCodeText(cross, CrossText));
    // 원문이 같아도 Loc과 Invariant는 다른 노드·형태다.
    const Text invariantSave = Invariant("Save");
    CHECK(!invariantSave.IsIdentical(save));
}

TEST(Loc_SecondConversionFindsTheSameNodeWithoutAllocating) {
    constexpr TextLiteral literal = Loc("LocTest.Again", "Again");
    const Text first = literal;
    const TextMemoryStats before = GetTextMemoryStats();
    for (usize round = 0; round < 64; ++round) {
        const Text again = literal;
        CHECK(again.IsIdentical(first, {.maxDepth = 1, .maxWork = 0}));
    }

    const TextMemoryStats after = GetTextMemoryStats();
    CHECK(after.allocator.totalAllocations == before.allocator.totalAllocations);
    CHECK(after.internedNodes == before.internedNodes);
    CHECK(after.literalAddresses == before.literalAddresses);
}

TEST(Loc_InternNodesAreNotCountedOrReleased) {
    const TextMemoryStats before = GetTextMemoryStats();
    {
        Text held = Loc("LocTest.Held", "Held");
        Text copies[8];
        for (Text& copy : copies) {
            copy = held.Clone();
        }

        CHECK(GetTextMemoryStats().liveObjects == before.liveObjects);
    }

    // 모든 사본을 놓아도 노드는 남는다(다시 변환해도 새로 만들지 않는다).
    const TextMemoryStats released = GetTextMemoryStats();
    CHECK(released.internedNodes == before.internedNodes + 1);
    const Text again = Loc("LocTest.Held", "Held");
    CHECK(IsCodeText(again, Loc("LocTest.Held", "Held")));
    CHECK(GetTextMemoryStats().internedNodes == released.internedNodes);
}

TEST(Loc_LeakCountTracksOrdinaryTextObjects) {
    const uint64 baseline = GetTextMemoryStats().liveObjects;
    {
        Text value = Text::FromValue("leak {Count}");
        Text line = Text::Format(value, {{"Count", 3}});
        // FromValue 노드, Format 노드, 정수 인자 노드다.
        CHECK(GetTextMemoryStats().liveObjects == baseline + 3);
    }

    CHECK(GetTextMemoryStats().liveObjects == baseline);
}

TEST(Loc_ConversionIgnoresTheTestAllocatorOverride) {
    // intern 노드는 프로세스 끝까지 살아야 하므로 시험 override와 무관하게 기본 문구 allocator에
    // 만든다(override allocator가 먼저 파괴되어도 노드가 유효하다).
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    Text converted;
    {
        ScopedTextAllocatorOverride scope(failing);
        failing.FailOnAttempt(1);
        converted = Loc("LocTest.Override", "Override");
        failing.DisableFailure();
        CHECK(failing.Attempts() == 0);
    }

    CHECK(IsCodeText(converted, Loc("LocTest.Override", "Override")));
}

TEST(Loc_FormatTakesTextLiteralPatternsAndArguments) {
    ResolvedText storage;
    const TextContextSnapshot none = TextContextSnapshot::Source();
    const Text line = Loc("LocTest.Greeting", "Hello {Name}, {Count}")
                          .Format({{"Name", Invariant("Rocks")}, {"Count", 3}});
    CHECK(Resolved(line, none, storage) == StringView("Hello Rocks, 3"));

    const TextArgument arguments[] = {{"Name", Loc("LocTest.World", "World")}, {"Count", 0}};
    const Text spanned = Loc("LocTest.Greeting", "Hello {Name}, {Count}")
                             .Format(Span<const TextArgument>(arguments));
    CHECK(Resolved(spanned, none, storage) == StringView("Hello World, 0"));
}

TEST(Loc_ResolvesThroughTheCatalogByKey) {
    const TextId id = CodeKeyTextId("LocTest.Hello");
    const CatalogEntry current[] = {{id, CodeTextSourceRevision("Hello"), "Bonjour"}};
    auto catalog = CatalogSnapshot::Create("fr", 1, {current, 1});
    REQUIRE(catalog);
    ResolvedText storage;
    CHECK(Resolved(Loc("LocTest.Hello", "Hello"), test::localization::ContextOf(catalog.Value()),
                   storage) == StringView("Bonjour"));

    // 원문이 바뀌면(revision이 다르면) 같은 키라도 낡은 번역이라 원문이 보인다.
    const CatalogEntry stale[] = {{id, CodeTextSourceRevision("Hello!"), "Bonjour"}};
    auto old = CatalogSnapshot::Create("fr", 2, {stale, 1});
    REQUIRE(old);
    auto resolved =
        ResolveText(Loc("LocTest.Hello", "Hello"), test::localization::ContextOf(old.Value()));
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == StringView("Hello"));
    CHECK(resolved.Value().diagnostics.staleTranslations == 1);
}

TEST(Loc_AddressTableGrowsAndKeepsEveryLiteral) {
    const TextMemoryStats before = GetTextMemoryStats();
    for (const TextLiteral& literal : GrowthLiterals.items) {
        const Text text = literal;
        CHECK(IsCodeText(text, literal));
    }

    const TextMemoryStats grown = GetTextMemoryStats();
    CHECK(grown.internedNodes == before.internedNodes + ManyLiterals);
    CHECK(grown.literalAddresses == before.literalAddresses + ManyLiterals);

    // 자란 뒤에도 모든 리터럴을 찾고, 다시 할당하지 않는다.
    for (const TextLiteral& literal : GrowthLiterals.items) {
        const Text text = literal;
        CHECK(IsCodeText(text, literal));
    }

    CHECK(GetTextMemoryStats().allocator.totalAllocations == grown.allocator.totalAllocations);
}

TEST(Loc_ForgottenAddressesFallBackToTheSameNode) {
    static constexpr char key[] = "LocTest.Forget";
    static constexpr char source[] = "Forget me";
    const Text first = Loc(key, source);
    const Text kept = Loc("LocTest.Kept", "Kept");
    const TextMemoryStats before = GetTextMemoryStats();

    // 모듈 이미지를 내리는 것처럼 key 배열의 범위를 잊는다.
    ForgetTextLiteralAddresses(key, key + sizeof(key));
    const TextMemoryStats forgotten = GetTextMemoryStats();
    CHECK(forgotten.literalAddresses == before.literalAddresses - 1);
    CHECK(forgotten.internedNodes == before.internedNodes);
    // 이미 만든 Text는 그대로 유효하다.
    CHECK(IsCodeText(first, Loc(key, source)));

    // 다시 변환하면 내용 표에서 같은 노드를 찾고 주소 항목만 다시 더한다.
    const Text second = Loc(key, source);
    CHECK(second.IsIdentical(first, {.maxDepth = 1, .maxWork = 0}));
    const TextMemoryStats readded = GetTextMemoryStats();
    CHECK(readded.internedNodes == before.internedNodes);
    CHECK(readded.literalAddresses == before.literalAddresses);
    // 범위 밖의 리터럴은 남는다.
    const Text keptAgain = Loc("LocTest.Kept", "Kept");
    CHECK(keptAgain.IsIdentical(kept, {.maxDepth = 1, .maxWork = 0}));
    CHECK(GetTextMemoryStats().literalAddresses == readded.literalAddresses);
}

namespace {

struct RaceShared {
    platform::Mutex start;
};

struct RaceContext {
    RaceShared* shared = nullptr;
    usize offset = 0;
    uint64 mismatches = 0;
};

// 시작 신호를 기다린 뒤 모든 리터럴을 offset부터 돌아가며 변환한다.
void ConvertRace(void* raw) noexcept {
    auto& context = *static_cast<RaceContext*>(raw);
    {
        platform::LockGuard wait(context.shared->start);
    }

    for (usize step = 0; step < RaceLiteralCount; ++step) {
        const TextLiteral& literal = RaceLiterals.items[(context.offset + step) % RaceLiteralCount];
        const Text text = literal;
        if (!IsCodeText(text, literal)) {
            ++context.mismatches;
        }
    }
}

// 주소 표가 자라기까지 남은 칸을 RaceLiteralCount보다 적게 채운다. 앞서 변환한 문구가 몇 개든
// 경합 중에 표가 자라게 한다. 표는 키와 원문의 주소 쌍으로 세므로, 내용이 같은 배열들의 쌍으로
// 노드 하나에 주소를 많이 더한다. 소멸할 때 그 주소를 잊는다.
struct AddressFill {
    static constexpr usize Copies = 256;
    static constexpr char Key[] = "LocTest.RaceFill";
    static constexpr char Source[] = "Fill";

    AddressFill() noexcept {
        for (usize copy = 0; copy < Copies; ++copy) {
            platform::MemoryCopy(keys[copy], Key, sizeof(Key));
            platform::MemoryCopy(sources[copy], Source, sizeof(Source));
        }

        for (usize pair = 0; pair < Copies * Copies && !IsNearlyFull(); ++pair) {
            (void)detail::InternTextLiteral(StringView(keys[pair / Copies], sizeof(Key) - 1),
                                            StringView(sources[pair % Copies], sizeof(Source) - 1));
        }
    }

    ~AddressFill() noexcept {
        ForgetTextLiteralAddresses(keys, keys + Copies);
    }

    static bool IsNearlyFull() noexcept {
        // 표는 쓴 칸이 절반을 넘으면 자란다.
        const TextMemoryStats stats = GetTextMemoryStats();
        return (stats.literalAddresses + RaceLiteralCount) * 2 > stats.literalAddressCapacity;
    }

    char keys[Copies][sizeof(Key)];
    char sources[Copies][sizeof(Source)];
};

} // namespace

TEST(Loc_ConcurrentConversionsMakeOneNodePerLiteral) {
    const AddressFill fill;
    REQUIRE(AddressFill::IsNearlyFull());
    const TextMemoryStats before = GetTextMemoryStats();
    RaceShared shared;
    RaceContext contexts[NativeWorkers::Capacity];
    for (usize index = 0; index < NativeWorkers::Capacity; ++index) {
        contexts[index].shared = &shared;
        contexts[index].offset = index * 7;
    }

    {
        // 모두 시작한 뒤 한꺼번에 풀어 같은 리터럴을 동시에 처음 변환하게 한다(결과는 순서와
        // 무관하다 — 노드 수만 본다).
        NativeWorkers workers;
        bool started = true;
        {
            platform::LockGuard gate(shared.start);
            for (RaceContext& context : contexts) {
                started = workers.Start(&ConvertRace, &context) && started;
            }
        }

        workers.JoinAll();
        REQUIRE(started);
    }

    for (const RaceContext& context : contexts) {
        CHECK(context.mismatches == 0);
    }

    const TextMemoryStats after = GetTextMemoryStats();
    CHECK(after.internedNodes == before.internedNodes + RaceLiteralCount);
    CHECK(after.literalAddresses == before.literalAddresses + RaceLiteralCount);
    // 경합 중에 주소 표가 자랐다(새 표 게시와 잠그지 않는 읽기가 겹쳤다).
    CHECK(after.literalAddressCapacity > before.literalAddressCapacity);
}

} // namespace loc_tests_file
