#include "ResidencyTestSupport.h"

#include <Base/InitializerList.h>

using namespace rocks;
// 상주 계획이 pin을 승인하고 지키는 규칙이다(Docs/Design/TextureStreaming 5.10.4절).
namespace texture_streaming_pin_tests_file {

using namespace rocks::streaming;
using namespace rocks::streaming::residency_test;

namespace {

constexpr uint32 AllMips = 11;

ResidencySettings PoolOf(uint64 bytes) noexcept {
    ResidencySettings settings;
    settings.poolBytes = bytes;
    settings.marginBytes = 0;
    return settings;
}

// pins를 넣고 계산한 뒤 답을 준다.
Span<const ResidencyPinResult> RunPins(Fixture& fixture, Span<const ResidencyPin> pins) noexcept {
    fixture.input.pins = pins;
    fixture.Run();
    fixture.input.pins = {};
    CHECK(fixture.planner.PinResults().Size() == pins.Size());
    return fixture.planner.PinResults();
}

} // namespace

// 아무도 보지 않는 텍스처도 승인하면 올린다. 보이는 것처럼 급하다.
TEST(TextureStreaming_ApprovedPinRaisesAnUnseenTexture) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(AllMips, 4));
    fixture.Run();
    CHECK(fixture.planner.StreamIns().Size() == 0);

    const ResidencyPin pin{.texture = texture, .mips = 9};
    const auto results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].approved && !results[0].failed && results[0].mips == 9);
    const TextureResidency residency = fixture.Get(texture);
    CHECK(residency.minMips == 9 && residency.idealMips == 9 && residency.budgetedMips == 9);
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].targetMips == 9);
    CHECK(fixture.planner.StreamIns()[0].urgent);
    const StreamingTextureDesc desc = SquareTexture(AllMips, 4);
    CHECK(fixture.planner.Stats().pinnedBytes == desc.BytesFor(9) - desc.BytesFor(4));
    CHECK(fixture.planner.Stats().requiredBytes == desc.BytesFor(9));

    // 하나만 모자라도 급하다. 다 올라오면 요청이 없고, 놓으면 남는 자리에 그대로 둔다.
    REQUIRE(fixture.planner.SetResidency(texture, 8, 8));
    (void)RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].urgent);
    REQUIRE(fixture.planner.SetResidency(texture, 9, 9));
    (void)RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    CHECK(fixture.planner.StreamIns().Size() == 0 && fixture.planner.StreamOuts().Size() == 0);
    fixture.Run();
    CHECK(fixture.planner.PinResults().Size() == 0);
    CHECK(fixture.Get(texture).minMips == 4);
}

// 예산이 모자라면 승인한 텍스처는 그대로 두고 다른 것을 더 깎는다.
TEST(TextureStreaming_PinnedMipsSurviveASmallBudget) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(AllMips);
    const auto pinned = fixture.Add(desc);
    const auto seen = fixture.Add(desc);
    fixture.Use(seen, UseAt(1.0, 1024.0f));
    fixture.Configure(PoolOf(desc.BytesFor(AllMips) + desc.BytesFor(9)));
    const ResidencyPin pin{.texture = pinned, .mips = AllMips};
    const auto results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].approved);
    CHECK(fixture.Get(pinned).budgetedMips == AllMips);
    CHECK(fixture.Get(seen).budgetedMips == 9);
}

// 자리가 모자라면 우선순위 순서로 승인한다. 들지 않는 것은 건너뛰고 다음 것을 본다.
TEST(TextureStreaming_PinsAreApprovedByPriority) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(AllMips);
    StreamingTextureHandle textures[3];
    for (StreamingTextureHandle& texture : textures) {
        texture = fixture.Add(desc);
    }

    const uint64 one = desc.BytesFor(1);
    fixture.Configure(PoolOf(desc.BytesFor(AllMips) + desc.BytesFor(9) + one));
    ResidencyPin pins[] = {{.texture = textures[0], .mips = AllMips, .priority = 1},
                           {.texture = textures[1], .mips = AllMips, .priority = 2},
                           {.texture = textures[2], .mips = 9, .priority = 0}};
    auto results = RunPins(fixture, Span<const ResidencyPin>(pins, 3));
    REQUIRE(results.Size() == 3);
    CHECK(!results[0].approved && results[1].approved && results[2].approved);
    CHECK(fixture.Get(textures[0]).minMips == 1);
    CHECK(fixture.planner.Stats().budgetedBytes <= fixture.planner.Stats().effectiveBudgetBytes);

    // 한 바이트만 모자라도 승인하지 않는다.
    fixture.Configure(PoolOf(desc.BytesFor(AllMips) + desc.BytesFor(9) + one - 1));
    results = RunPins(fixture, Span<const ResidencyPin>(pins, 3));
    CHECK(!results[0].approved && results[1].approved && !results[2].approved);
}

// 우선순위가 같으면 전에 승인한 것이 먼저다. 그다음은 텍스처의 tieBreaker, 그다음은 앞의 것이다.
TEST(TextureStreaming_EqualPinsKeepTheApprovedOne) {
    Fixture fixture;
    StreamingTextureDesc descs[2] = {SquareTexture(AllMips), SquareTexture(AllMips)};
    descs[1].tieBreaker = 1;
    const StreamingTextureHandle textures[2] = {fixture.Add(descs[0]), fixture.Add(descs[1])};
    fixture.Configure(PoolOf(descs[0].BytesFor(AllMips) + descs[0].BytesFor(1)));
    ResidencyPin pins[] = {{.texture = textures[0], .mips = AllMips},
                           {.texture = textures[1], .mips = AllMips}};
    auto results = RunPins(fixture, Span<const ResidencyPin>(pins, 2));
    REQUIRE(results.Size() == 2);
    CHECK(!results[0].approved && results[1].approved);
    pins[0].approved = true;
    results = RunPins(fixture, Span<const ResidencyPin>(pins, 2));
    CHECK(results[0].approved && !results[1].approved);

    descs[1].tieBreaker = 0;
    REQUIRE(fixture.planner.UpdateTexture(textures[1], descs[1]));
    pins[0].approved = false;
    results = RunPins(fixture, Span<const ResidencyPin>(pins, 2));
    CHECK(results[0].approved && !results[1].approved);
}

// 같은 텍스처의 pin 둘은 큰 쪽의 바이트만 든다.
TEST(TextureStreaming_PinsOfOneTextureShareTheirBytes) {
    const StreamingTextureDesc desc = SquareTexture(AllMips);
    for (const bool largeFirst : {false, true}) {
        Fixture fixture;
        const auto texture = fixture.Add(desc);
        fixture.Configure(PoolOf(desc.BytesFor(AllMips)));
        const ResidencyPin pins[] = {
            {.texture = texture, .mips = 9, .priority = largeFirst ? 0 : 1},
            {.texture = texture, .mips = AllMips, .priority = largeFirst ? 1 : 0}};
        const auto results = RunPins(fixture, Span<const ResidencyPin>(pins, 2));
        REQUIRE(results.Size() == 2);
        CHECK(results[0].approved && results[1].approved);
        CHECK(fixture.Get(texture).minMips == AllMips);
        CHECK(fixture.planner.Stats().pinnedBytes == desc.BytesFor(AllMips) - desc.BytesFor(1));
    }
}

// 지형과 HLOD는 깎이지 않으므로 바라는 만큼을 이미 쓴 것으로 센다. 최소로 세면 승인한 pin과 함께
// 예산을 계속 넘긴다.
TEST(TextureStreaming_PinsLeaveRoomForTerrain) {
    for (const bool terrain : {false, true}) {
        Fixture fixture;
        StreamingTextureDesc desc = UsedAnywhere(SquareTexture(AllMips));
        desc.terrain = terrain;
        desc.hierarchicalLod = !terrain;
        fixture.Add(desc);
        const auto texture = fixture.Add(SquareTexture(AllMips));
        fixture.Configure(PoolOf(desc.BytesFor(AllMips) + desc.BytesFor(9)));
        ResidencyPin pin{.texture = texture, .mips = 10};
        CHECK(!RunPins(fixture, Span<const ResidencyPin>(&pin, 1))[0].approved);
        pin.mips = 9;
        CHECK(RunPins(fixture, Span<const ResidencyPin>(&pin, 1))[0].approved);
        CHECK(fixture.planner.Stats().budgetedBytes ==
              fixture.planner.Stats().effectiveBudgetBytes);
    }
}

// 선택 mip까지 요구하면 필수 mip을 먼저 올리고 이어서 선택 mip을 올린다. 답은 처음부터 다 센 수다.
TEST(TextureStreaming_PinReachesOptionalMips) {
    for (const bool available : {false, true}) {
        Fixture fixture;
        StreamingTextureDesc desc = SquareTexture(AllMips, 4);
        desc.optionalMips = 1;
        desc.optionalMipsAvailable = available;
        const auto texture = fixture.Add(desc);
        const ResidencyPin pin{.texture = texture, .mips = 20};
        const uint32 reachable = available ? AllMips : AllMips - 1;
        auto results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
        REQUIRE(results.Size() == 1);
        CHECK(results[0].approved && results[0].mips == reachable);
        // 자리는 처음부터 다 잡는다.
        CHECK(fixture.planner.Stats().pinnedBytes == desc.BytesFor(reachable) - desc.BytesFor(4));
        CHECK(fixture.Get(texture).budgetedMips == AllMips - 1);
        REQUIRE(fixture.planner.SetResidency(texture, AllMips - 1, AllMips - 1));
        results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
        CHECK(results[0].approved && results[0].mips == reachable);
        CHECK(fixture.Get(texture).budgetedMips == reachable);
    }
}

// 읽지 못한 mip이 든 요구는 승인하지 않고 자리도 잡지 않는다. 더 작은 요구는 된다.
TEST(TextureStreaming_PinReportsFailedMips) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(AllMips, 4));
    REQUIRE(fixture.planner.ReportFailure(texture, 10));
    ResidencyPin pin{.texture = texture, .mips = AllMips};
    auto results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    REQUIRE(results.Size() == 1);
    CHECK(!results[0].approved && results[0].failed && results[0].mips == AllMips);
    CHECK(fixture.planner.Stats().pinnedBytes == 0);
    CHECK(fixture.planner.StreamIns().Size() == 0);
    pin.mips = 9;
    results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    CHECK(results[0].approved && !results[0].failed);

    REQUIRE(fixture.planner.ClearFailures(texture));
    pin.mips = AllMips;
    results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    CHECK(results[0].approved && !results[0].failed);
}

// 품질 등급이 정한 크기는 pin도 넘지 않는다.
TEST(TextureStreaming_PinStaysUnderTheGroupLimit) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(AllMips, 4);
    desc.groupMaxMips = 9;
    desc.globalMipBias = 1;
    const auto texture = fixture.Add(desc);
    const ResidencyPin pin{.texture = texture, .mips = AllMips};
    const auto results = RunPins(fixture, Span<const ResidencyPin>(&pin, 1));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].approved && results[0].mips == 8);
    CHECK(fixture.Get(texture).budgetedMips == 8);
}

// 없는 텍스처의 pin은 정하지 못한 것이다. mip 수가 0인 요구는 받지 않는다.
TEST(TextureStreaming_PinsOfRemovedTexturesAreUndecided) {
    Fixture fixture;
    const auto removed = fixture.Add(SquareTexture(AllMips));
    const auto kept = fixture.Add(SquareTexture(AllMips));
    REQUIRE(fixture.planner.RemoveTexture(removed));
    // 같은 자리를 다시 쓴 텍스처도 옛 핸들의 것이 아니다.
    const auto reused = fixture.Add(SquareTexture(AllMips));
    ResidencyPin pins[] = {
        {.texture = removed, .mips = 5}, {.texture = {}, .mips = 5}, {.texture = kept, .mips = 5}};
    const auto results = RunPins(fixture, Span<const ResidencyPin>(pins, 3));
    REQUIRE(results.Size() == 3);
    CHECK(results[0].mips == 0 && !results[0].approved && !results[0].failed);
    CHECK(results[1].mips == 0 && !results[1].approved);
    CHECK(results[2].mips == 5 && results[2].approved);
    CHECK(fixture.Get(reused).minMips == 1);

    pins[2].mips = 0;
    fixture.input.pins = Span<const ResidencyPin>(pins, 3);
    CHECK(fixture.planner.Begin(fixture.input).Error() == ErrorCode::InvalidArgument);
}

} // namespace texture_streaming_pin_tests_file
