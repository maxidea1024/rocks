#include "ResidencyTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

using namespace rocks;
// 장치 메모리가 모자랄 때 계획이 지키는 것이다(Docs/Design/TextureStreaming 5.10.5절).
namespace texture_streaming_memory_limit_tests_file {

using namespace rocks::streaming;
using namespace rocks::streaming::residency_test;

namespace {

constexpr uint32 AllMips = 11;
constexpr uint32 TailMips = 4;

bool FailsWith(const Result<void>& result, ErrorCode error) noexcept {
    return !result && result.Error() == error;
}

} // namespace

// 만들 자리가 없던 크기에는 예산도 주지 않는다. 남는 예산은 다른 텍스처가 쓴다.
TEST(TextureStreaming_MemoryLimitStopsGrowth) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(AllMips, TailMips);
    const auto texture = fixture.Add(desc, 6);
    fixture.Use(texture, UseAt(1.0, 1024.0f));
    fixture.Run();
    CHECK(fixture.Get(texture).idealMips == AllMips);
    CHECK(!HasLimit(fixture.Get(texture).limits, MipLimitReason::Memory));

    REQUIRE(fixture.planner.SetMemoryLimit(texture, {.maxMips = 9}));
    fixture.Run();
    CHECK(fixture.Get(texture).idealMips == 9 && fixture.Get(texture).maxMips == 9);
    CHECK(HasLimit(fixture.Get(texture).limits, MipLimitReason::Memory));
    CHECK(fixture.planner.Stats().requiredBytes == desc.BytesFor(9));
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].targetMips == 9);

    // 실패 기록이 아니다. 부른 쪽이 풀 때까지 남는다.
    REQUIRE(fixture.planner.ClearFailures(texture));
    fixture.Run();
    CHECK(fixture.Get(texture).maxMips == 9);
    REQUIRE(fixture.planner.SetMemoryLimit(texture, {}));
    fixture.Run();
    CHECK(fixture.Get(texture).idealMips == AllMips);
}

TEST(TextureStreaming_MemoryLimitChecksItsRange) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(AllMips, TailMips));
    ResidencyPlanner& planner = fixture.planner;
    CHECK(FailsWith(planner.SetMemoryLimit(texture, {.maxMips = TailMips - 1}),
                    ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.SetMemoryLimit(texture, {.maxMips = AllMips + 1}),
                    ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.SetMemoryLimit({}, {}), ErrorCode::StaleHandle));
    for (const uint32 mips : {uint32{0}, TailMips, AllMips}) {
        CHECK(planner.SetMemoryLimit(texture, {.maxMips = mips}));
    }
}

// 내리지 못한 텍스처는 꼬리까지 내린다. 올리는 데는 듣지 않는다.
TEST(TextureStreaming_FailedShrinkGoesToTheTail) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(AllMips, TailMips);
    const auto texture = fixture.Add(desc, AllMips);
    fixture.Use(texture, UseAt(1.0, 1024.0f));
    ResidencySettings settings;
    settings.poolBytes = desc.BytesFor(9);
    settings.marginBytes = 0;
    fixture.Configure(settings);
    fixture.Run();
    REQUIRE(fixture.planner.StreamOuts().Size() == 1);
    CHECK(fixture.planner.StreamOuts()[0].targetMips == 9);

    REQUIRE(fixture.planner.SetMemoryLimit(texture, {.maxMips = 0, .shrinksToTail = true}));
    fixture.Run();
    REQUIRE(fixture.planner.StreamOuts().Size() == 1);
    CHECK(fixture.planner.StreamOuts()[0].targetMips == TailMips);
    CHECK(fixture.Get(texture).budgetedMips == 9);

    REQUIRE(fixture.planner.SetResidency(texture, TailMips, TailMips));
    fixture.Run();
    CHECK(fixture.planner.StreamOuts().Size() == 0);
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].targetMips == 9);
}

// 풀에 끝이 없어도 배운 몫을 넘지 않는다.
TEST(TextureStreaming_ShareLimitHoldsForAnEndlessPool) {
    for (const bool endless : {false, true}) {
        Fixture fixture;
        const StreamingTextureDesc desc = SquareTexture(AllMips, TailMips);
        const auto texture = fixture.Add(desc);
        fixture.Use(texture, UseAt(1.0, 1024.0f));
        ResidencySettings settings;
        settings.marginBytes = 0;
        settings.poolBytes = endless ? NumericLimits<uint64>::Max() : desc.BytesFor(AllMips) * 4;
        fixture.Configure(settings);
        fixture.Run();
        CHECK(fixture.Get(texture).budgetedMips == AllMips);
        fixture.input.shareLimitBytes = desc.BytesFor(9);
        fixture.Run();
        CHECK(fixture.Get(texture).budgetedMips == 9);
        CHECK(fixture.planner.Stats().effectiveBudgetBytes == desc.BytesFor(9));
        // 풀보다 큰 값은 아무 일도 하지 않는다.
        fixture.input.shareLimitBytes = desc.BytesFor(AllMips) * 8;
        fixture.input.elapsedFrames = 1000;
        fixture.Run();
        fixture.Run();
        CHECK(fixture.Get(texture).budgetedMips == AllMips);
    }
}

// 장치에 자리가 없는 pin은 실패가 아니라 거절이다. 자리가 나면 승인한다.
TEST(TextureStreaming_MemoryLimitRejectsPins) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(AllMips, TailMips));
    REQUIRE(fixture.planner.SetMemoryLimit(texture, {.maxMips = 8}));
    const ResidencyPin pins[] = {{.texture = texture, .mips = 9}, {.texture = texture, .mips = 8}};
    fixture.input.pins = Span<const ResidencyPin>(pins, 2);
    fixture.Run();
    auto results = fixture.planner.PinResults();
    REQUIRE(results.Size() == 2);
    CHECK(!results[0].approved && !results[0].failed && results[0].mips == 9);
    CHECK(results[1].approved && fixture.Get(texture).minMips == 8);

    REQUIRE(fixture.planner.SetMemoryLimit(texture, {}));
    fixture.Run();
    results = fixture.planner.PinResults();
    REQUIRE(results.Size() == 2);
    CHECK(results[0].approved && fixture.Get(texture).minMips == 9);
}

} // namespace texture_streaming_memory_limit_tests_file
