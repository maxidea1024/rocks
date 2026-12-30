#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CultureTag.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include "TextContextTestSupport.h"

using namespace rocks;
namespace text_failure_tests_file {

namespace {
// 입력/중간 결과/게시/clone/최종 문자열을 한 수명 범위에 두고 모든 할당 지점을 주입한다.
// 구현의 parser나 reference counter를 복제하지 않고 최종 golden과 외부 allocator만 관찰한다.
// 문구 allocator를 allocator로 바꾼 범위에서 돈다(Text를 돌려주는 함수는 할당 실패 때 비어 있는
// Text를 돌려준다 — TextAllocatorOverride.h).
Result<void> RunTextLifecycle(Allocator& allocator) noexcept {
    ScopedTextAllocatorOverride scope(allocator);
    const CatalogEntry entries[] = {{{1, 2}, 1, "{Name}: {Count} / {Name}"}, {{3, 4}, 1, "Rocks"}};
    auto snapshot = CatalogSnapshot::Create("ko-KR", 10, {entries, 2});
    if (!snapshot) {
        return Result<void>::Failure(snapshot.Error());
    }
    auto pattern = Text::Localized({1, 2}, 1, "{Name} {Count}");
    if (!pattern) {
        return Result<void>::Failure(pattern.Error());
    }
    auto name = Text::Localized({3, 4}, 1, "fallback");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }
    Text formatted = Text::Format(pattern.Value(), {{"Name", name.Value()}, {"Count", -42}});
    if (!formatted.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }
    Text textClone = formatted.Clone();
    CatalogStore store;
    auto published = store.Publish(snapshot.Value());
    if (!published) {
        return published;
    }
    auto read = store.Acquire();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }
    snapshot.Value().Reset();
    formatted.Reset();
    pattern.Value().Reset();
    name.Value().Reset();
    store.Close();
    // 문맥이 catalog를 붙잡으므로 읽은 snapshot을 먼저 놓아도 된다.
    auto context = TextContextSnapshot::Create(CultureTag::Parse(read.Value().Culture()).Value(),
                                               Span<const CatalogSnapshot>(&read.Value(), 1));
    if (!context) {
        return Result<void>::Failure(context.Error());
    }
    read.Value().Reset();
    auto output = ResolveText(textClone, context.Value());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }
    if (output.Value().value.View() != StringView("Rocks: -42 / Rocks")) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }
    return Result<void>::Success();
}
} // namespace

TEST(TextAndCatalogEveryLifecycleAllocationFailureLeavesNoLeaks) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    REQUIRE(RunTextLifecycle(allocator));
    const uint64 attempts = allocator.Attempts();
    REQUIRE(attempts > 0);
    CHECK(backing.Stats().liveAllocations == 0);
    for (uint64 nth = 1; nth <= attempts; ++nth) {
        allocator.FailOnAttempt(nth);
        auto result = RunTextLifecycle(allocator);
        CHECK(!result && result.Error() == ErrorCode::OutOfMemory);
        CHECK(backing.Stats().liveAllocations == 0);
        CHECK(backing.Stats().liveBytes == 0);
    }
    allocator.FailOnAttempt(attempts + 1);
    CHECK(RunTextLifecycle(allocator));
    CHECK(backing.Stats().liveAllocations == 0);
}

TEST(TextResolveEachAllocationFailurePreservesReusableHistoryAndSnapshot) {
    SystemAllocator owner;
    SystemAllocator outputBacking;
    test::NFailAllocator output(outputBacking);
    {
        Text text;
        TextContextSnapshot context;
        {
            ScopedTextAllocatorOverride scope(owner);
            Text pattern = Text::FromValue("{A}-{B}-{A}");
            Text a = Text::FromValue("Alpha");
            text = Text::Format(pattern, {{"A", a}, {"B", 17}});
            auto created = CatalogSnapshot::Create("en", 1, {});
            REQUIRE(text.IsValid() && created);
            context = test::localization::ContextOf(created.Value());
        }
        uint64 attempts;
        {
            ScopedTextAllocatorOverride scope(output);
            auto result = ResolveText(text, context);
            REQUIRE(result);
            CHECK(result.Value().value.View() == StringView("Alpha-17-Alpha"));
            attempts = output.Attempts();
        }
        REQUIRE(attempts > 0);
        const uint64 retained = owner.Stats().liveAllocations;
        for (uint64 nth = 1; nth <= attempts; ++nth) {
            ScopedTextAllocatorOverride scope(output);
            output.FailOnAttempt(nth);
            auto failed = ResolveText(text, context);
            CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
            CHECK(outputBacking.Stats().liveAllocations == 0);
            CHECK(owner.Stats().liveAllocations == retained);
            CHECK(context.Chain()[0].Culture() == StringView("en"));
            output.DisableFailure();
            {
                auto retry = ResolveText(text, context);
                REQUIRE(retry);
                CHECK(retry.Value().value.View() == StringView("Alpha-17-Alpha"));
            }
            CHECK(outputBacking.Stats().liveAllocations == 0);
        }
    }
    CHECK(owner.Stats().liveAllocations == 0);
}

TEST(TextFormatAllocationFailureLeavesExistingArgumentsUsable) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text pattern = Text::FromValue("{First}/{Second}");
        Text a = Text::FromValue("one");
        Text b = Text::FromValue("two");
        REQUIRE(pattern.IsValid() && a.IsValid() && b.IsValid());
        const TextArgument args[] = {{"First", a}, {"Second", b}};
        allocator.DisableFailure();
        uint64 attempts;
        {
            Text probe = Text::Format(pattern, {args, 2});
            REQUIRE(probe.IsValid());
            attempts = allocator.Attempts();
        }
        const uint64 baseline = backing.Stats().liveAllocations;
        for (uint64 nth = 1; nth <= attempts; ++nth) {
            allocator.FailOnAttempt(nth);
            Text failed = Text::Format(pattern, {args, 2});
            CHECK(!failed.IsValid());
            CHECK(backing.Stats().liveAllocations == baseline);
            allocator.DisableFailure();
            Text retry = Text::Format(pattern, {args, 2});
            REQUIRE(retry.IsValid());
            auto output = ResolveText(retry, TextContextSnapshot::Source());
            REQUIRE(output);
            CHECK(output.Value().value.View() == StringView("one/two"));
        }
    }
    CHECK(backing.Stats().liveAllocations == 0);
}
} // namespace text_failure_tests_file
