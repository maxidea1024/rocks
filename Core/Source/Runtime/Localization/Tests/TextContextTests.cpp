#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Localization/TextMemory.h>
#include <Platform/Atomics.h>
#include "NativeWorkers.h"
#include <string.h>

// 해석 문맥(Docs/Design/Localization 5.6·8.3절 — LZ1e): TextContextSnapshot의 수명·revision·사슬
// 조회, 공급자 interface와 원문 공급자.
using namespace rocks;

namespace text_context_tests_file {

namespace {

constexpr TextId GreetingId{0x5445585443545831ULL, 1};
constexpr uint64 GreetingRevision = 4;
constexpr TextId KnownId{0x5445585443545832ULL, 2};
constexpr uint64 KnownRevision = 3;

Result<CatalogSnapshot> CatalogWith(StringView culture, uint64 sourceRevision,
                                    StringView translation) noexcept {
    const CatalogEntry entries[] = {{GreetingId, sourceRevision, translation}};
    return CatalogSnapshot::Create(culture, 1, Span<const CatalogEntry>(entries));
}

// 사슬 순서대로 catalog를 받아 문맥을 만든다.
Result<TextContextSnapshot> ChainOf(Span<const CatalogSnapshot> chain) noexcept {
    // 사슬 첫 언어가 문맥 언어다(빈 사슬은 원문 언어).
    const StringView culture = chain.IsEmpty() ? SourceTextCulture : chain[0].Culture();
    return TextContextSnapshot::Create(CultureTag::Parse(culture).Value(), chain);
}

// 스레드마다 문맥을 복사·옮기기·해제하는 횟수와 그 사이 해석하는 간격이다.
constexpr usize ContextCopyRounds = 2000;
constexpr usize ResolveEveryRounds = 100;

// 문맥을 여러 스레드가 함께 복사·해제하는 시험의 공유 상태다. start를 쥔 동안 주 스레드가 자기
// 참조를 놓으므로 마지막 해제는 늘 worker에서 일어난다.
struct SharedContext {
    platform::Mutex start;
    Text text;
    uint64 failures = 0;
};

struct ContextWorker {
    SharedContext* shared = nullptr;
    TextContextSnapshot held;
};

void CopyAndResolve(void* raw) noexcept {
    auto& worker = *static_cast<ContextWorker*>(raw);
    SharedContext& shared = *worker.shared;
    {
        platform::LockGuard wait(shared.start);
    }

    for (usize round = 0; round < ContextCopyRounds; ++round) {
        const TextContextSnapshot copy = worker.held;
        TextContextSnapshot moved = copy;
        TextContextSnapshot assigned;
        assigned = Move(moved);
        if (round % ResolveEveryRounds != 0) {
            continue;
        }

        auto resolved = ResolveText(shared.text, assigned);
        if (!resolved || resolved.Value().value.View() != StringView("Hallo")) {
            platform::AtomicFetchAdd(&shared.failures, 1);
        }
    }

    // 이 스레드의 마지막 참조를 놓는다(넷 중 마지막이 문맥과 catalog를 해제한다).
    worker.held = TextContextSnapshot();
}

} // namespace

TEST(TextContext_SourceIsAFixedProcessWideContext) {
    const TextContextSnapshot first = TextContextSnapshot::Source();
    const TextContextSnapshot second = TextContextSnapshot::Source();
    CHECK(first.IsValid() && second.IsValid());
    CHECK(first.Revision() == SourceTextContextRevision);
    CHECK(second.Revision() == SourceTextContextRevision);
    CHECK(first.Chain().IsEmpty());
    CHECK(first.Culture() == SourceTextCulture);

    // 원문 언어는 번역을 찾지 않고 세지 않는다.
    auto text = Text::Localized(GreetingId, GreetingRevision, "Hello");
    REQUIRE(text);
    auto resolved = ResolveText(text.Value(), first);
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == StringView("Hello"));
    CHECK(resolved.Value().diagnostics.missingTranslations == 0);
    CHECK(resolved.Value().diagnostics.staleTranslations == 0);
}

TEST(TextContext_DefaultIsInvalidAndRefusedByResolve) {
    const TextContextSnapshot invalid;
    CHECK(!invalid.IsValid());
    CHECK(invalid.Revision() == 0);
    CHECK(invalid.Chain().IsEmpty());
    CHECK(invalid.Culture().IsEmpty());

    auto text = Text::Localized(GreetingId, GreetingRevision, "Hello");
    REQUIRE(text);
    auto resolved = ResolveText(text.Value(), invalid);
    CHECK(!resolved && resolved.Error() == ErrorCode::InvalidArgument);

    // 옮긴 뒤의 원본도 무효다.
    TextContextSnapshot source = TextContextSnapshot::Source();
    const TextContextSnapshot taken = Move(source);
    CHECK(!source.IsValid() && taken.IsValid());
}

TEST(TextContext_CreateGivesEachContextANewRevisionAndKeepsTheChain) {
    const uint64 live = GetTextMemoryStats().liveObjects;
    {
        TextContextSnapshot german;
        {
            auto catalog = CatalogWith("de", GreetingRevision, "Hallo");
            REQUIRE(catalog);
            auto made =
                TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                            Span<const CatalogSnapshot>(&catalog.Value(), 1));
            REQUIRE(made);
            german = Move(made.Value());
            // 문맥이 catalog를 붙잡는다(넘긴 쪽이 먼저 놓아도 된다).
            catalog.Value().Reset();
        }

        CHECK(german.Revision() > SourceTextContextRevision);
        REQUIRE(german.Chain().Size() == 1);
        CHECK(german.Chain()[0].Culture() == StringView("de"));
        CHECK(german.Culture() == StringView("de"));

        // 같은 입력으로 다시 만들어도 revision은 새 값이다(게시마다 새 문맥).
        auto empty = TextContextSnapshot::Create(CultureTag::Parse(SourceTextCulture).Value(), {});
        REQUIRE(empty);
        CHECK(empty.Value().Revision() > german.Revision());
        CHECK(empty.Value().Chain().IsEmpty());

        // 복사는 같은 문맥이다.
        TextContextSnapshot copy = german;
        CHECK(copy.Revision() == german.Revision());
        CHECK(copy.Chain().Data() == german.Chain().Data());
        copy = empty.Value();
        CHECK(copy.Revision() == empty.Value().Revision());
        const TextContextSnapshot& self = copy;
        copy = self;
        CHECK(copy.Revision() == empty.Value().Revision());

        auto text = Text::Localized(GreetingId, GreetingRevision, "Hello");
        REQUIRE(text);
        auto shown = ResolveText(text.Value(), german);
        REQUIRE(shown);
        CHECK(shown.Value().value.View() == StringView("Hallo"));

        // 빈 사슬로 만든 문맥도 원문 언어라 세지 않는다.
        auto plain = ResolveText(text.Value(), empty.Value());
        REQUIRE(plain);
        CHECK(plain.Value().value.View() == StringView("Hello"));
        CHECK(plain.Value().diagnostics.missingTranslations == 0);
    }

    // 문맥과 그 catalog를 모두 해제했다.
    CHECK(GetTextMemoryStats().liveObjects == live);
}

TEST(TextContext_CreateRejectsLongChainsAndInvalidCatalogs) {
    auto catalog = CatalogWith("de", GreetingRevision, "Hallo");
    REQUIRE(catalog);
    CatalogSnapshot longChain[MaxTextCultureChain + 1];
    for (CatalogSnapshot& step : longChain) {
        auto copy = catalog.Value().Clone();
        REQUIRE(copy);
        step = Move(copy.Value());
    }

    auto longest = ChainOf(Span<const CatalogSnapshot>(longChain, MaxTextCultureChain));
    REQUIRE(longest);
    CHECK(longest.Value().Chain().Size() == MaxTextCultureChain);
    auto tooLong = ChainOf(Span<const CatalogSnapshot>(longChain, MaxTextCultureChain + 1));
    CHECK(!tooLong && tooLong.Error() == ErrorCode::InvalidArgument);

    longChain[1].Reset();
    auto withInvalid = ChainOf(Span<const CatalogSnapshot>(longChain, 2));
    CHECK(!withInvalid && withInvalid.Error() == ErrorCode::InvalidArgument);
}

TEST(TextContext_CreateKeepsTheRequestedCulture) {
    // 문맥 언어는 사슬의 폴더가 아니라 요청한 태그다(Docs/Design/Localization 9.3절 LZ3f1 — ko-KR
    // 요청에 ko 폴더만 있어도, 폴더 없는 언어여도).
    auto catalog = CatalogWith("ko", GreetingRevision, "Annyeong");
    REQUIRE(catalog);
    auto korea = CultureTag::Parse("ko_kr");
    REQUIRE(korea);
    auto made = TextContextSnapshot::Create(korea.Value(),
                                            Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(made);
    CHECK(made.Value().Culture() == StringView("ko-KR"));
    CHECK(made.Value().Chain()[0].Culture() == StringView("ko"));

    auto japanese = CultureTag::Parse("ja");
    REQUIRE(japanese);
    auto bare = TextContextSnapshot::Create(japanese.Value(), {});
    REQUIRE(bare);
    CHECK(bare.Value().Culture() == StringView("ja"));
    CHECK(bare.Value().Chain().IsEmpty());

    // 빈 태그는 거부한다(언어 없는 문맥은 없다).
    auto empty = TextContextSnapshot::Create(CultureTag(), {});
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
}

TEST(TextContext_ChainUsesTheFirstMatchingTranslation) {
    auto text = Text::Localized(GreetingId, GreetingRevision, "Hello");
    REQUIRE(text);
    auto staleRegion = CatalogWith("de-AT", GreetingRevision - 1, "Servus");
    auto currentRegion = CatalogWith("de-AT", GreetingRevision, "Servus");
    auto language = CatalogWith("de", GreetingRevision, "Hallo");
    auto staleLanguage = CatalogWith("de", GreetingRevision - 1, "Hallo");
    const CatalogEntry otherEntry[] = {{{9, 9}, 1, "Anders"}};
    auto unrelated = CatalogSnapshot::Create("de-CH", 1, Span<const CatalogEntry>(otherEntry));
    REQUIRE(staleRegion && currentRegion && language && staleLanguage && unrelated);

    struct Case {
        const CatalogSnapshot* first;
        const CatalogSnapshot* second;
        StringView expected;
        uint64 missing;
        uint64 stale;
    };

    const Case cases[] = {
        // 앞 단계의 맞는 번역이 먼저다.
        {&currentRegion.Value(), &language.Value(), "Servus", 0, 0},
        // 앞 단계의 낡은 번역이 뒤 단계의 맞는 번역을 가리지 않는다(8.2절).
        {&staleRegion.Value(), &language.Value(), "Hallo", 0, 0},
        // 앞 단계에 없으면 뒤 단계를 본다.
        {&unrelated.Value(), &language.Value(), "Hallo", 0, 0},
        // 어느 단계에 같은 TextId가 있었으면 낡음이다(하나만 센다).
        {&staleRegion.Value(), &staleLanguage.Value(), "Hello", 0, 1},
        {&unrelated.Value(), &staleLanguage.Value(), "Hello", 0, 1},
        // 어디에도 없으면 없음이다.
        {&unrelated.Value(), nullptr, "Hello", 1, 0},
    };

    for (const Case& entry : cases) {
        CatalogSnapshot chain[2];
        usize count = 0;
        const CatalogSnapshot* const steps[] = {entry.first, entry.second};
        for (const CatalogSnapshot* step : steps) {
            if (step == nullptr) {
                continue;
            }

            auto copy = step->Clone();
            REQUIRE(copy);
            chain[count++] = Move(copy.Value());
        }

        auto context = ChainOf(Span<const CatalogSnapshot>(chain, count));
        REQUIRE(context);
        auto shown = ResolveText(text.Value(), context.Value());
        REQUIRE(shown);
        CHECK(shown.Value().value.View() == entry.expected);
        CHECK(shown.Value().diagnostics.missingTranslations == entry.missing);
        CHECK(shown.Value().diagnostics.staleTranslations == entry.stale);
    }
}

TEST(TextContext_ChainLookupSpendsWorkPerCatalogSearch) {
    auto text = Text::Localized(GreetingId, GreetingRevision, "x");
    auto empty = CatalogSnapshot::Create("de-AT", 1, {});
    auto language = CatalogWith("de", GreetingRevision, "y");
    REQUIRE(text && empty && language);
    CatalogSnapshot chain[2];
    chain[0] = Move(empty.Value());
    chain[1] = Move(language.Value());
    auto context = ChainOf(Span<const CatalogSnapshot>(chain, 2));
    REQUIRE(context);

    // 노드 1 + 이진 탐색 1(빈 앞 단계는 찾지 않아 0) + 서식 byte 읽기 2 + 출력 1 = 5다.
    TextResolveLimits limits;
    limits.maxWork = 4;
    auto tight = ResolveText(text.Value(), context.Value(), limits);
    CHECK(!tight && tight.Error() == ErrorCode::CapacityExceeded);
    limits.maxWork = 5;
    auto exact = ResolveText(text.Value(), context.Value(), limits);
    REQUIRE(exact);
    CHECK(exact.Value().value.View() == StringView("y"));

    // 앞 단계가 다른 항목을 가지면 그 단계의 탐색도 센다: 6이다.
    const CatalogEntry otherEntry[] = {{{9, 9}, 1, "z"}};
    auto unrelated = CatalogSnapshot::Create("de-AT", 2, Span<const CatalogEntry>(otherEntry));
    REQUIRE(unrelated);
    chain[0] = Move(unrelated.Value());
    auto withOther = ChainOf(Span<const CatalogSnapshot>(chain, 2));
    REQUIRE(withOther);
    limits.maxWork = 5;
    auto tighter = ResolveText(text.Value(), withOther.Value(), limits);
    CHECK(!tighter && tighter.Error() == ErrorCode::CapacityExceeded);
    limits.maxWork = 6;
    auto enough = ResolveText(text.Value(), withOther.Value(), limits);
    REQUIRE(enough);
    CHECK(enough.Value().value.View() == StringView("y"));
}

TEST(TextContext_ChainDiagnosticsCountEveryVisit) {
    // 같은 Localized를 두 번 쓰는 Format이다: 낡은 번역을 방문마다 센다.
    auto pattern = Text::Localized({7, 7}, 1, "{Name} {Name}");
    auto name = Text::Localized(GreetingId, GreetingRevision, "Hello");
    REQUIRE(pattern && name);
    const Text text = Text::Format(pattern.Value(), {{"Name", name.Value()}});
    REQUIRE(text.IsValid());
    auto staleRegion = CatalogWith("de-AT", GreetingRevision - 1, "Servus");
    auto staleLanguage = CatalogWith("de", GreetingRevision - 1, "Hallo");
    REQUIRE(staleRegion && staleLanguage);
    CatalogSnapshot chain[2];
    chain[0] = Move(staleRegion.Value());
    chain[1] = Move(staleLanguage.Value());
    auto context = ChainOf(Span<const CatalogSnapshot>(chain, 2));
    REQUIRE(context);
    auto shown = ResolveText(text, context.Value());
    REQUIRE(shown);
    CHECK(shown.Value().value.View() == StringView("Hello Hello"));
    CHECK(shown.Value().diagnostics.staleTranslations == 2);
    // 서식 원문(pattern)은 어느 단계에도 없어 하나다.
    CHECK(shown.Value().diagnostics.missingTranslations == 1);
}

TEST(TextContext_CreateAllocationFailuresLeaveNothing) {
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    {
        ScopedTextAllocatorOverride scope(failing);
        auto catalog = CatalogWith("de", GreetingRevision, "Hallo");
        REQUIRE(catalog);
        failing.DisableFailure();
        {
            auto made =
                TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                            Span<const CatalogSnapshot>(&catalog.Value(), 1));
            REQUIRE(made);
        }

        const uint64 attempts = failing.Attempts();
        REQUIRE(attempts > 0);
        const uint64 live = backing.Stats().liveAllocations;
        for (uint64 nth = 1; nth <= attempts; ++nth) {
            failing.FailOnAttempt(nth);
            auto made =
                TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                            Span<const CatalogSnapshot>(&catalog.Value(), 1));
            failing.DisableFailure();
            CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
            CHECK(backing.Stats().liveAllocations == live);
        }
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

TEST(TextContext_CopiesAcrossThreadsKeepOneCount) {
    const uint64 live = GetTextMemoryStats().liveObjects;
    {
        SharedContext shared;
        ContextWorker workers[test::localization::NativeWorkers::Capacity];
        TextContextSnapshot original;
        {
            auto catalog = CatalogWith("de", GreetingRevision, "Hallo");
            REQUIRE(catalog);
            auto made =
                TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                            Span<const CatalogSnapshot>(&catalog.Value(), 1));
            REQUIRE(made);
            original = Move(made.Value());
        }

        auto text = Text::Localized(GreetingId, GreetingRevision, "Hello");
        REQUIRE(text);
        shared.text = Move(text.Value());
        for (ContextWorker& worker : workers) {
            worker.shared = &shared;
            worker.held = original;
        }

        const uint64 withContext = GetTextMemoryStats().liveObjects;
        bool started = true;
        {
            test::localization::NativeWorkers threads;
            {
                platform::LockGuard gate(shared.start);
                for (ContextWorker& worker : workers) {
                    started = threads.Start(CopyAndResolve, &worker) && started;
                }

                // 주 스레드의 참조를 놓는다. 이제 worker들만 문맥을 쥔다.
                original = TextContextSnapshot();
                CHECK(GetTextMemoryStats().liveObjects == withContext);
            }

            threads.JoinAll();
        }

        REQUIRE(started);
        CHECK(shared.failures == 0);
        // worker가 놓은 마지막 참조가 문맥과 catalog를 해제했다(Text 노드만 남는다).
        CHECK(GetTextMemoryStats().liveObjects == withContext - 2);
    }

    // 모든 복사가 계수를 돌려줘 문맥과 catalog가 해제됐다.
    CHECK(GetTextMemoryStats().liveObjects == live);
}

TEST(TextContext_SourceProviderGivesTheSourceContextAndNeverNotifies) {
    SourceTextContextProvider source;
    TextContextProvider& provider = source;
    const TextContextSnapshot context = provider.Acquire();
    CHECK(context.IsValid());
    CHECK(context.Revision() == SourceTextContextRevision);
    CHECK(context.Chain().IsEmpty());

    uint32 calls = 0;
    auto handle =
        provider.OnTextRevisionChanged().TryAddLambda([&calls](uint64) noexcept { ++calls; });
    REQUIRE(handle);
    CHECK(provider.Acquire().Revision() == SourceTextContextRevision);
    CHECK(provider.OnTextRevisionChanged().Remove(handle.Value()));
    CHECK(calls == 0);
}

TEST(TextContext_ProviderScopesNestAndRestore) {
    // 시험 실행기가 원문 공급자를 걸어 둔다(Programs/FoundationTests Main).
    TextContextProvider* const runner = DefaultTextContextProvider();
    CHECK(runner != nullptr);

    SourceTextContextProvider outer;
    SourceTextContextProvider inner;
    {
        const TextContextProviderScope outerScope(&outer);
        CHECK(DefaultTextContextProvider() == &outer);
        {
            const TextContextProviderScope innerScope(&inner);
            CHECK(DefaultTextContextProvider() == &inner);
            {
                // nullptr로 덮으면 "공급자 없음"이다.
                const TextContextProviderScope none(nullptr);
                CHECK(DefaultTextContextProvider() == nullptr);
            }

            CHECK(DefaultTextContextProvider() == &inner);
        }

        CHECK(DefaultTextContextProvider() == &outer);
    }

    CHECK(DefaultTextContextProvider() == runner);
}

// 못 찾은 번역의 알림을 모은다(8.7절, LZ3d3).
class RecordingObserver final : public TextTranslationObserver {
public:
    static constexpr usize MaxMisses = 4;
    static constexpr usize KeyBytes = 32;

    explicit RecordingObserver(bool* destroyed) noexcept : destroyed_(destroyed) {
    }

    ~RecordingObserver() noexcept override {
        *destroyed_ = true;
    }

    void OnTranslationMissing(const TextTranslationMiss& miss) noexcept override {
        if (count < MaxMisses && miss.key.ByteCount() < KeyBytes) {
            ids[count] = miss.id;
            stale[count] = miss.stale;
            memcpy(keys[count], miss.key.Data(), miss.key.ByteCount());
            keys[count][miss.key.ByteCount()] = 0;
        }

        ++count;
    }

    TextId ids[MaxMisses]{};
    bool stale[MaxMisses]{};
    char keys[MaxMisses][KeyBytes]{};
    usize count = 0;

private:
    bool* destroyed_;
};

TEST(TextContext_ObserverHearsEveryMiss) {
    SystemAllocator allocator;
    bool destroyed = false;
    {
        auto made = SharedPtr<RecordingObserver>::TryMake(allocator, &destroyed);
        REQUIRE(made);
        RecordingObserver& observer = *made.Value();

        // 코드 문구는 키를 알리고, 낡은 번역이면 stale이다.
        const Text code = Loc("TextContext.Observed", "Hello");
        const TextId codeId = CodeKeyTextId("TextContext.Observed");
        const uint64 codeRevision = CodeTextSourceRevision("Hello");
        auto asset = Text::Localized(GreetingId, GreetingRevision, "Hello");
        REQUIRE(asset);
        const CatalogEntry entries[] = {{codeId, codeRevision - 1, "Hallo"},
                                        {KnownId, KnownRevision, "Tschuess"}};
        auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
        REQUIRE(catalog);
        auto context = TextContextSnapshot::Create(
            CultureTag::Parse(catalog.Value().Culture()).Value(),
            Span<const CatalogSnapshot>(&catalog.Value(), 1), made.Value());
        REQUIRE(context);
        // 문맥이 공유해 쥐므로 만든 쪽이 놓아도 산다.
        made.Value() = nullptr;
        CHECK(!destroyed);

        auto shownCode = ResolveText(code, context.Value());
        REQUIRE(shownCode);
        CHECK(shownCode.Value().value.View() == StringView("Hello"));
        CHECK(shownCode.Value().diagnostics.staleTranslations == 1);
        REQUIRE(observer.count == 1);
        CHECK(observer.ids[0] == codeId);
        CHECK(observer.stale[0]);
        CHECK(StringView(observer.keys[0]) == StringView("TextContext.Observed"));

        // 관찰자 없는 문맥도 같은 글자와 계수다(알림만 없다).
        auto plain =
            TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                        Span<const CatalogSnapshot>(&catalog.Value(), 1));
        REQUIRE(plain);
        auto shownPlain = ResolveText(code, plain.Value());
        REQUIRE(shownPlain);
        CHECK(shownPlain.Value().value.View() == shownCode.Value().value.View());
        CHECK(shownPlain.Value().diagnostics.staleTranslations ==
              shownCode.Value().diagnostics.staleTranslations);
        CHECK(shownPlain.Value().diagnostics.missingTranslations ==
              shownCode.Value().diagnostics.missingTranslations);
        CHECK(observer.count == 1);

        // 에셋 문구는 빈 키이고, 어디에도 없으면 missing이다. 방문마다 알린다(거르기는 관찰자 몫).
        for (usize round = 0; round < 2; ++round) {
            auto shownAsset = ResolveText(asset.Value(), context.Value());
            REQUIRE(shownAsset);
            CHECK(shownAsset.Value().diagnostics.missingTranslations == 1);
        }

        REQUIRE(observer.count == 3);
        CHECK(observer.ids[1] == GreetingId);
        CHECK(!observer.stale[1]);
        CHECK(observer.keys[1][0] == 0);
        CHECK(observer.ids[2] == GreetingId);

        // 맞는 번역은 알리지 않는다.
        auto known = Text::Localized(KnownId, KnownRevision, "Bye");
        REQUIRE(known);
        auto shownKnown = ResolveText(known.Value(), context.Value());
        REQUIRE(shownKnown);
        CHECK(shownKnown.Value().value.View() == StringView("Tschuess"));
        CHECK(observer.count == 3);

        // 원문 문맥(빈 사슬)은 찾지 않으므로 알리지 않는다.
        auto shownSource = ResolveText(asset.Value(), TextContextSnapshot::Source());
        REQUIRE(shownSource);
        CHECK(shownSource.Value().diagnostics.missingTranslations == 0);
        CHECK(observer.count == 3);
    }

    // 마지막 문맥이 사라지면 관찰자도 사라진다.
    CHECK(destroyed);
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace text_context_tests_file
