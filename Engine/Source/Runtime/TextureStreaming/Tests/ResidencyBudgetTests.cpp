#include "ResidencyTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

using namespace rocks;
// 예산 배분과 전송 요청 시험이다(Docs/Design/TextureStreaming 4.5·4.7·4.10절).
namespace texture_streaming_budget_tests_file {

using namespace rocks::streaming;
using namespace rocks::streaming::residency_test;

TEST(TextureStreaming_BudgetDropsLowestPriorityFirst) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(11, 1);
    const auto visible = fixture.Add(desc);
    const auto recent = fixture.Add(desc);
    const auto old = fixture.Add(desc);
    fixture.Use(visible, UseToward(Front, 1024.0f));
    fixture.Use(recent, UseToward(Side, 1024.0f));
    fixture.Use(old, UseToward(Above, 1024.0f));
    // 1000프레임 전까지 recent를, 그보다 7000프레임 전까지 old를 보았다.
    fixture.Look(Above);
    fixture.Look(Side, 7000);
    fixture.Look(Front, 1000);
    CHECK(fixture.Get(visible).retentionPriority > fixture.Get(recent).retentionPriority);
    CHECK(fixture.Get(recent).retentionPriority > fixture.Get(old).retentionPriority);
    const uint64 all = desc.BytesFor(11) + 2 * desc.BytesFor(10);
    CHECK(fixture.planner.Stats().requiredBytes == all);
    CHECK(fixture.planner.Stats().budgetedBytes == all);

    // 숨은 둘은 이미 한 mip 양보했으므로 첫 바퀴에는 보이는 것이 깎인다.
    fixture.Configure(PoolOf(all - 1));
    fixture.Run();
    CHECK(fixture.Get(visible).budgetedMips == 10);
    CHECK(fixture.Get(recent).budgetedMips == 10 && fixture.Get(old).budgetedMips == 10);
    // 더 줄이면 가장 오래된 것부터다.
    fixture.Configure(PoolOf(3 * desc.BytesFor(10) - 1));
    fixture.Run();
    CHECK(fixture.Get(visible).budgetedMips == 10);
    CHECK(fixture.Get(recent).budgetedMips == 10 && fixture.Get(old).budgetedMips == 9);
    CHECK(fixture.planner.Stats().droppedMips == 2);
    CHECK(fixture.planner.Stats().budgetedBytes <= 3 * desc.BytesFor(10) - 1);
    // 풀이 없으면 모두 최소다.
    fixture.Configure(PoolOf(0));
    fixture.Run();
    CHECK(fixture.Get(visible).budgetedMips == 1 && fixture.Get(recent).budgetedMips == 1 &&
          fixture.Get(old).budgetedMips == 1);
}

TEST(TextureStreaming_RetentionPriorityTable) {
    Fixture fixture;
    const auto priority = [&fixture](const StreamingTextureDesc& desc, const TextureUseDesc& use,
                                     bool seen) noexcept {
        const auto texture = fixture.Add(desc);
        const auto handle = fixture.Use(texture, use);
        fixture.Look(seen ? Front : Back);
        const int32 value = fixture.Get(texture).retentionPriority;
        CHECK(fixture.planner.RemoveUse(handle));
        CHECK(fixture.planner.RemoveTexture(texture));
        return value;
    };

    const TextureUseDesc top = UseAt(1.0, 1024.0f);
    const StreamingTextureDesc middle = SquareTexture(11);
    const StreamingTextureDesc small = SquareTexture(8);
    StreamingTextureDesc huge = SquareTexture(11, 1, 16);
    CHECK(priority(middle, top, true) == 1024 + 512);
    CHECK(priority(middle, top, false) == 512 + 1);
    CHECK(priority(small, UseAt(1.0, 128.0f), true) == 1024 + 512 + 256);
    CHECK(priority(huge, top, true) == 1024);
    huge.lightmap = true;
    CHECK(priority(huge, top, true) == 1024 + 512);
    huge.lightmap = false;
    huge.highPriority = true;
    CHECK(priority(huge, top, true) == 1024 + 256);
    huge.highPriority = false;
    // 저해상도로 보이는 것은 지키지만, 아주 큰 것은 그렇지 않다.
    const TextureUseDesc beyond = UseAt(1.0, 4096.0f);
    CHECK(priority(middle, beyond, true) == 2048 + 1024 + 512);
    CHECK(priority(huge, beyond, true) == 1024);
    huge.forceResident = true;
    CHECK(priority(huge, top, true) == 2048 + 1024);
    huge.forceResident = false;
    huge.terrain = true;
    CHECK(priority(huge, top, true) == 2048 + 1024);
}

// 아무도 쓰지 않는 텍스처는 보이는 것이 아니다. 방금 시야를 벗어난 텍스처보다 먼저 깎인다.
TEST(TextureStreaming_UnusedTextureYieldsToARecentlyHiddenOne) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(11);
    const auto hidden = fixture.Add(desc, 11);
    const auto unused = fixture.Add(desc, 11);
    fixture.Use(hidden, UseToward(Side, 1024.0f));
    fixture.Look(Side);
    fixture.Look(Front, 100);
    CHECK(fixture.Get(hidden).retentionPriority > fixture.Get(unused).retentionPriority);
    // 숨은 것이 원하는 만큼(mip 10개)과 조금만 남는다.
    fixture.Configure(PoolOf(desc.BytesFor(10) + desc.BytesFor(5)));
    fixture.Run();
    CHECK(fixture.Get(hidden).budgetedMips == 10);
    CHECK(fixture.Get(unused).budgetedMips <= 5);
}

TEST(TextureStreaming_TerrainAndHlodAreNeverDropped) {
    Fixture fixture;
    StreamingTextureDesc terrain = UsedAnywhere(SquareTexture(11));
    terrain.terrain = true;
    StreamingTextureDesc hlod = UsedAnywhere(SquareTexture(11));
    hlod.hierarchicalLod = true;
    StreamingTextureDesc forced = UsedAnywhere(SquareTexture(11));
    forced.forceResident = true;
    const auto terrainTexture = fixture.Add(terrain);
    const auto hlodTexture = fixture.Add(hlod);
    const auto forcedTexture = fixture.Add(forced);
    fixture.Configure(PoolOf(0));
    fixture.Run();
    CHECK(fixture.Get(terrainTexture).budgetedMips == 11);
    CHECK(fixture.Get(hlodTexture).budgetedMips == 11);
    // 강제 상주는 마지막까지 지키지만 풀이 없으면 깎인다.
    CHECK(fixture.Get(forcedTexture).budgetedMips == 1);
}

// 큰 것을 깎고 남은 예산은 그 앞에 깎은 작은 것에 돌아간다. 처음 올리는 것이든 다 올라와 있던
// 것이든 같다. 그러지 않으면 같은 자리에서 본 그림이 그때까지의 이력에 달린다.
TEST(TextureStreaming_DroppedMipsReturnRegardlessOfResidency) {
    const StreamingTextureDesc small = SquareTexture(10, 1);
    const StreamingTextureDesc large = SquareTexture(11, 1);
    for (const bool wasResident : {false, true}) {
        Fixture fixture;
        // 우선순위가 같으면 번호가 작은 것부터 깎는다.
        const auto first = fixture.Add(small, wasResident ? 10 : 1);
        const auto second = fixture.Add(large, wasResident ? 11 : 1);
        fixture.Use(first, UseToward(Front, 512.0f));
        fixture.Use(second, UseToward(Front, 1024.0f));
        fixture.Look(Front);
        REQUIRE((fixture.Get(first).idealMips == 10 && fixture.Get(second).idealMips == 11));
        REQUIRE(fixture.Get(first).retentionPriority == fixture.Get(second).retentionPriority);

        // 작은 것을 깎아도 모자라 큰 것까지 깎는다. 큰 것의 자리에 작은 것이 도로 들어간다.
        fixture.Configure(PoolOf(small.BytesFor(9) + large.BytesFor(11) - 1));
        fixture.Run();
        CHECK(fixture.Get(first).budgetedMips == 10);
        CHECK(fixture.Get(second).budgetedMips == 10);
        CHECK(fixture.planner.Stats().budgetedBytes == small.BytesFor(10) + large.BytesFor(10));
        CHECK(fixture.planner.Stats().droppedMips == 1);
        CHECK(fixture.planner.Stats().keptMips == 0);
    }
}

TEST(TextureStreaming_ResidentMipsAreKeptWhileTheyFit) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(11);
    const auto first = fixture.Add(desc, 11);
    const auto second = fixture.Add(desc, 11);
    fixture.Use(first, UseAt(1.0, 16.0f));
    fixture.Use(second, UseAt(1.0, 16.0f));
    fixture.Run();
    CHECK(fixture.Get(first).idealMips == 5 && fixture.Get(first).budgetedMips == 11);
    CHECK(fixture.Get(second).budgetedMips == 11);
    CHECK(fixture.planner.Stats().keptMips == 12);
    CHECK(fixture.planner.StreamOuts().Size() == 0);

    // 한 바퀴에 한 mip씩 돌려준다. 하나만 끝까지 남길 수 있으면 번호가 큰 것이 남는다.
    fixture.Configure(PoolOf(desc.BytesFor(11) + desc.BytesFor(10)));
    fixture.Run();
    CHECK(fixture.Get(first).budgetedMips == 10 && fixture.Get(second).budgetedMips == 11);
    REQUIRE(fixture.planner.StreamOuts().Size() == 1);
    CHECK(fixture.planner.StreamOuts()[0].texture == first);
    CHECK(fixture.planner.StreamOuts()[0].targetMips == 10);

    // 허용 최대를 넘는 상주 mip은 남기지 않는다.
    fixture.Configure(ResidencySettings{});
    StreamingTextureDesc biased = desc;
    biased.mipBias = 3;
    REQUIRE(fixture.planner.UpdateTexture(first, biased));
    fixture.Run();
    CHECK(fixture.Get(first).budgetedMips == 8);
}

TEST(TextureStreaming_EffectiveBudgetShrinksAtOnceAndGrowsSlowly) {
    Fixture fixture;
    ResidencySettings settings;
    settings.poolBytes = 1000 * Mebibyte;
    settings.marginBytes = 5 * Mebibyte;
    settings.temporaryBytes = 50 * Mebibyte;
    fixture.Configure(settings);
    const auto budget = [&fixture](uint64 nonStreaming) noexcept {
        fixture.input.nonStreamingBytes = nonStreaming;
        fixture.Run();
        return fixture.planner.Stats().effectiveBudgetBytes;
    };
    CHECK(budget(100 * Mebibyte) == 895 * Mebibyte);
    CHECK(budget(200 * Mebibyte) == 795 * Mebibyte);
    // 증가분이 임시 상한 + 여유분(55 MiB)을 넘어야 는다.
    CHECK(budget(145 * Mebibyte) == 795 * Mebibyte);
    CHECK(budget(145 * Mebibyte - 1) == 850 * Mebibyte + 1);
    CHECK(budget(2000 * Mebibyte) == 0);
    CHECK(budget(996 * Mebibyte) == 0);
    // 풀 설정을 바꾸면 작은 증가도 바로 듣는다.
    settings.poolBytes = 1010 * Mebibyte;
    fixture.Configure(settings);
    CHECK(budget(996 * Mebibyte) == 9 * Mebibyte);
    // 풀과 상관없는 설정은 유효 예산을 새로 정하지 않는다.
    settings.hiddenScale = 1.0f;
    fixture.Configure(settings);
    CHECK(budget(990 * Mebibyte) == 9 * Mebibyte);

    // 계산 도중에 바꾼 풀은 그 계산에는 듣지 않지만, 다음 계산에서는 바로 듣는다.
    REQUIRE(fixture.planner.Begin(fixture.input));
    REQUIRE(fixture.planner.Advance());
    settings.poolBytes = 1020 * Mebibyte;
    fixture.Configure(settings);
    fixture.Finish();
    CHECK(fixture.planner.Stats().effectiveBudgetBytes == 9 * Mebibyte);
    CHECK(budget(990 * Mebibyte) == 25 * Mebibyte);
}

// 고정분은 계획과 오가는 바이트라 늘든 줄든 바로 듣는다. 비스트리밍의 작은 감소는 여전히 기다린다.
TEST(TextureStreaming_FixedBytesReturnToTheBudgetAtOnce) {
    Fixture fixture;
    ResidencySettings settings;
    settings.poolBytes = 1000 * Mebibyte;
    settings.marginBytes = 5 * Mebibyte;
    settings.temporaryBytes = 50 * Mebibyte;
    fixture.Configure(settings);
    const auto budget = [&fixture](uint64 nonStreaming, uint64 fixed) noexcept {
        fixture.input.nonStreamingBytes = nonStreaming;
        fixture.input.fixedBytes = fixed;
        fixture.Run();
        return fixture.planner.Stats().effectiveBudgetBytes;
    };
    CHECK(budget(100 * Mebibyte, 30 * Mebibyte) == 865 * Mebibyte);
    CHECK(budget(100 * Mebibyte, 40 * Mebibyte) == 855 * Mebibyte);
    CHECK(budget(100 * Mebibyte, 0) == 895 * Mebibyte);
    CHECK(budget(90 * Mebibyte, 0) == 895 * Mebibyte);
    CHECK(budget(90 * Mebibyte, 20 * Mebibyte) == 875 * Mebibyte);
    CHECK(budget(90 * Mebibyte, 2000 * Mebibyte) == 0);
    CHECK(budget(90 * Mebibyte, 0) == 895 * Mebibyte);
}

// 풀이 (임시 상한 + 여유분)보다 작아도, 잠깐 준 예산은 1초 뒤에 돌아온다. 기다리는 동안 가장 작았던
// 몫만 돌려주고, 도로 줄면 처음부터 다시 기다린다.
TEST(TextureStreaming_SmallBudgetGrowthReturnsAfterASecond) {
    Fixture fixture;
    ResidencySettings settings;
    settings.poolBytes = 100 * Mebibyte;
    settings.marginBytes = 5 * Mebibyte;
    settings.temporaryBytes = 50 * Mebibyte;
    fixture.Configure(settings);
    const auto budget = [&fixture](uint64 nonStreaming, uint32 frames) noexcept {
        fixture.input.nonStreamingBytes = nonStreaming * Mebibyte;
        fixture.input.elapsedFrames = frames;
        fixture.Run();
        return fixture.planner.Stats().effectiveBudgetBytes / Mebibyte;
    };
    const auto growing = [&fixture]() noexcept {
        return fixture.planner.Stats().growingBudgetBytes / Mebibyte;
    };
    CHECK(budget(60, 0) == 35 && growing() == 0);
    CHECK(budget(100, 5) == 0 && growing() == 0);
    // 처음 본 계산까지의 프레임은 세지 않는다.
    CHECK(budget(60, 1000) == 0 && growing() == 35);
    CHECK(budget(70, 30) == 0 && growing() == 25);
    CHECK(budget(60, 29) == 0 && growing() == 25);
    // 이어진 것은 25 MiB뿐이다. 나머지 10 MiB는 이제부터 기다린다.
    CHECK(budget(60, 1) == 25 && growing() == 10);
    CHECK(budget(60, 59) == 25 && growing() == 10);
    CHECK(budget(60, 1) == 35 && growing() == 0);
    CHECK(budget(60, 100) == 35 && growing() == 0);

    // 몫이 지금 예산으로 돌아가면 지켜보던 것을 버린다. 더 줄어도 같다.
    CHECK(budget(50, 0) == 35 && growing() == 10);
    CHECK(budget(60, 59) == 35 && growing() == 0);
    CHECK(budget(50, 59) == 35 && growing() == 10);
    CHECK(budget(65, 59) == 30 && growing() == 0);
    CHECK(budget(60, 59) == 30 && growing() == 5);
    CHECK(budget(60, 59) == 30 && growing() == 5);
    // 많이 늘거나 설정을 바꾸면 기다리지 않는다. 지켜보던 것도 끝난다.
    CHECK(budget(0, 0) == 95 && growing() == 0);
    CHECK(budget(60, 0) == 35 && budget(50, 0) == 35 && growing() == 10);
    settings.poolBytes = 101 * Mebibyte;
    fixture.Configure(settings);
    CHECK(budget(50, 0) == 46 && growing() == 0);
    CHECK(budget(49, 60) == 46 && growing() == 1);
}

// 풀을 장치에 남은 메모리에 맞춘다(5.10.1절). 장치에 자리가 넉넉하면 비스트리밍의 몫을 빼지 않고,
// 모자라면 limitToDevice일 때만 줄인다.
TEST(TextureStreaming_PoolFollowsTheDevice) {
    Fixture fixture;
    ResidencySettings settings;
    settings.poolBytes = 1000 * Mebibyte;
    settings.marginBytes = 5 * Mebibyte;
    settings.temporaryBytes = 50 * Mebibyte;
    const auto budget = [&](uint64 device, bool limits, uint64 fixed = 0) noexcept {
        // 앞 계산의 몫이 남지 않게 계획을 새로 만든다.
        ResidencyPlanner planner(fixture.allocator);
        settings.limitToDevice = limits;
        CHECK(planner.SetSettings(settings));
        ResidencyInput input;
        input.nonStreamingBytes = 300 * Mebibyte;
        input.fixedBytes = fixed * Mebibyte;
        input.deviceBytes = device;
        CHECK(planner.Begin(input));
        while (planner.IsRunning()) {
            CHECK(planner.Advance());
        }

        return planner.Stats().effectiveBudgetBytes / Mebibyte;
    };
    for (const bool limits : {false, true}) {
        CHECK(budget(UnknownDeviceBytes, limits) == 695);
        CHECK(budget(805 * Mebibyte, limits) == 800);
        // 풀보다 크게 쓰지는 않는다.
        CHECK(budget(5000 * Mebibyte, limits) == 1000);
        CHECK(budget(5000 * Mebibyte, limits, 40) == 960);
    }

    CHECK(budget(205 * Mebibyte, false) == 695);
    CHECK(budget(205 * Mebibyte, true) == 200);
    CHECK(budget(205 * Mebibyte, true, 40) == 160);
    CHECK(budget(3 * Mebibyte, true) == 0);
    CHECK(budget(0, true) == 0);
    // 풀에 끝이 없으면 장치를 보지 않는다.
    settings.poolBytes = NumericLimits<uint64>::Max();
    CHECK(budget(205 * Mebibyte, true) > 1000000);
}

// 장치의 자리가 줄면 바로 줄고, 조금 늘면 1초 기다린다. 줄일지를 바꾸면 바로 새로 정한다.
TEST(TextureStreaming_DeviceBytesGrowSlowly) {
    Fixture fixture;
    ResidencySettings settings;
    settings.poolBytes = 1000 * Mebibyte;
    settings.marginBytes = 0;
    settings.temporaryBytes = 50 * Mebibyte;
    settings.limitToDevice = true;
    fixture.Configure(settings);
    const auto budget = [&fixture](uint64 device, uint32 frames) noexcept {
        fixture.input.deviceBytes = device * Mebibyte;
        fixture.input.elapsedFrames = frames;
        fixture.Run();
        return fixture.planner.Stats().effectiveBudgetBytes / Mebibyte;
    };
    CHECK(budget(500, 0) == 500);
    CHECK(budget(400, 0) == 400);
    CHECK(budget(440, 0) == 400);
    CHECK(budget(440, 59) == 400);
    CHECK(budget(440, 1) == 440);
    CHECK(budget(600, 0) == 600);
    settings.limitToDevice = false;
    fixture.Configure(settings);
    CHECK(budget(600, 0) == 1000);
    settings.limitToDevice = true;
    fixture.Configure(settings);
    CHECK(budget(600, 0) == 600);
    settings.limitToDevice = false;
    fixture.Configure(settings);
    CHECK(budget(640, 0) == 1000);
}

namespace {

// 작은 mip 다섯이 할당 단위 하나에 들어가는 텍스처다.
StreamingTextureDesc SteppedTexture() noexcept {
    StreamingTextureDesc desc = SquareTexture(8);
    const uint64 sizes[8] = {64, 64, 64, 64, 64, 128, 128, 512};
    for (uint32 index = 0; index < 8; ++index) {
        desc.mipBytes[index] = sizes[index];
    }

    return desc;
}

} // namespace

// 바이트가 그대로인 mip은 깎지 않는다. 깎을 때는 줄어드는 데까지 한 번에 깎고, 그 크기로 가질 수
// 있는 mip은 모두 남긴다.
TEST(TextureStreaming_FreeMipsAreNotDropped) {
    const auto budgeted = [](uint64 pool, float texels, uint32 resident) noexcept {
        Fixture fixture;
        const auto texture = fixture.Add(SteppedTexture(), resident);
        fixture.Use(texture, FixedUse(texels));
        fixture.Configure(PoolOf(pool));
        fixture.Run();
        return fixture.Get(texture).budgetedMips;
    };
    CHECK(budgeted(512, 128.0f, 1) == 8);
    CHECK(budgeted(511, 128.0f, 1) == 7);
    CHECK(budgeted(128, 128.0f, 1) == 7);
    CHECK(budgeted(127, 128.0f, 1) == 5);
    // 더 줄일 것이 없으면 풀이 없어도 그대로다.
    CHECK(budgeted(0, 128.0f, 1) == 5);
    CHECK(budgeted(0, 4.0f, 1) == 3);
    // 필요 없지만 이미 있는 mip도 값이 없으면 내리지 않는다. 바이트가 드는 것은 내린다.
    CHECK(budgeted(0, 4.0f, 4) == 4);
    CHECK(budgeted(0, 4.0f, 8) == 5);
}

// 깎아도 얻는 것이 없는 텍스처는 건너뛰고 다른 것을 깎는다. 끝없이 돌지도 않는다.
TEST(TextureStreaming_BudgetSkipsTexturesThatSaveNothing) {
    Fixture fixture;
    StreamingTextureDesc flat = SquareTexture(8);
    for (uint64& bytes : flat.mipBytes) {
        bytes = 64;
    }

    const auto fixed = fixture.Add(flat);
    const auto large = fixture.Add(SteppedTexture());
    fixture.Use(fixed, FixedUse(128.0f));
    fixture.Use(large, FixedUse(128.0f));
    fixture.Configure(PoolOf(64 + 128));
    fixture.Run();
    CHECK(fixture.Get(fixed).budgetedMips == 8 && fixture.Get(large).budgetedMips == 7);
    CHECK(fixture.planner.Stats().budgetedBytes == 64 + 128);
    fixture.Configure(PoolOf(0));
    fixture.Run();
    CHECK(fixture.Get(fixed).budgetedMips == 8 && fixture.Get(large).budgetedMips == 5);
}

TEST(TextureStreaming_SmallPoolIsUsedFromTheStart) {
    // 풀이 임시 상한 + 여유분보다 작아도 첫 계산부터 쓴다.
    Fixture fixture;
    fixture.Configure(PoolOf(2 * Mebibyte));
    const auto texture = fixture.Add(SquareTexture(11));
    fixture.Use(texture, FixedUse(1024.0f));
    fixture.Run();
    CHECK(fixture.Get(texture).budgetedMips == 11);
}

TEST(TextureStreaming_RequestsAreOrderedByLoadPriority) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(9, 1);
    StreamingTextureDesc first = desc;
    first.highPriority = true;
    const auto visibleFar = fixture.Add(desc, 7);
    const auto visibleMissing = fixture.Add(desc, 2);
    const auto visibleFirst = fixture.Add(first, 7);
    const auto hiddenRecent = fixture.Add(desc, 7);
    const auto hiddenOld = fixture.Add(desc, 7);
    for (const auto texture : {visibleFar, visibleMissing, visibleFirst}) {
        fixture.Use(texture, UseToward(Front, 256.0f));
    }

    fixture.Use(hiddenRecent, UseToward(Side, 256.0f));
    fixture.Use(hiddenOld, UseToward(Above, 256.0f));
    fixture.Look(Above);
    fixture.Look(Side, 4900);
    fixture.Look(Front, 100);

    const Span<const MipTransferRequest> requests = fixture.planner.StreamIns();
    REQUIRE(requests.Size() == 5);
    CHECK(requests[0].texture == visibleFirst && requests[0].priority == 1024 + 512);
    CHECK(requests[1].texture == visibleMissing && requests[1].priority == 1024 + 256);
    CHECK(requests[2].texture == visibleFar && requests[2].priority == 1024);
    CHECK(requests[3].texture == hiddenRecent && requests[3].priority == 254);
    CHECK(requests[4].texture == hiddenOld && requests[4].priority == 255 - 5000 / 60);
    CHECK(requests[1].residentMips == 2 && requests[1].targetMips == 9);
    CHECK(requests[3].targetMips == 8);
    // 보이면서, 먼저 올릴 텍스처이거나 많이 모자란 것만 급하다.
    CHECK(requests[0].urgent && requests[1].urgent);
    CHECK(!requests[2].urgent && !requests[3].urgent && !requests[4].urgent);
}

// 크기를 재지 못해 모든 mip을 요구한 것은 화면에 보이는 다른 텍스처보다 앞서지 않는다. 먼저 올리는
// 것은 forceResident뿐이다.
TEST(TextureStreaming_UnmeasuredTexturesDoNotJumpTheQueue) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(9, 1);
    StreamingTextureDesc anywhereDesc = desc;
    anywhereDesc.usedAnywhere = true;
    StreamingTextureDesc forcedDesc = desc;
    forcedDesc.forceResident = true;
    const auto wall = fixture.Add(desc, 1);
    fixture.Use(wall, UseToward(Front, 256.0f));
    TextureUseDesc full = UseToward(Back, 0.0f);
    full.kind = StreamingUseKind::FullMips;
    const auto behind = fixture.Add(desc, 1);
    fixture.Use(behind, full);
    const auto anywhere = fixture.Add(anywhereDesc, 1);
    const auto forced = fixture.Add(forcedDesc, 1);
    fixture.Look(Front);
    const Span<const MipTransferRequest> requests = fixture.planner.StreamIns();
    REQUIRE(requests.Size() == 4);
    // 우선순위가 같으면 자리 번호가 큰 것이 먼저다.
    CHECK(requests[0].texture == anywhere && requests[0].priority == 1024 + 256);
    CHECK(requests[1].texture == wall && requests[1].priority == 1024 + 256);
    CHECK(requests[2].texture == forced && requests[2].priority == 1 + 512 + 256);
    CHECK(requests[3].texture == behind && requests[3].priority == 1 + 256);
    CHECK(requests[0].urgent && requests[1].urgent && !requests[2].urgent && !requests[3].urgent);
    CHECK(fixture.Get(anywhere).retentionPriority == fixture.Get(wall).retentionPriority);
    CHECK(fixture.Get(behind).retentionPriority == 512 + 256 + 1);
    CHECK(fixture.Get(forced).retentionPriority == 2048 + 512 + 256 + 1);

    // 예산이 모자라면 등 뒤의 것부터 깎는다.
    fixture.Configure(PoolOf(4 * desc.BytesFor(9) - 1));
    fixture.Run();
    CHECK(fixture.Get(behind).budgetedMips == 8 && fixture.Get(wall).budgetedMips == 9);
    CHECK(fixture.Get(anywhere).budgetedMips == 9 && fixture.Get(forced).budgetedMips == 9);
}

// 등 뒤의 가까운 물체와 앞의 먼 물체가 함께 쓰는 텍스처다. 목표가 보이는 mip보다 커도, 보이는
// 만큼이 많이 모자라면 급하다.
TEST(TextureStreaming_UrgencyFollowsTheVisibleMips) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(11, 1);
    const auto shared = fixture.Add(desc, 1);
    fixture.Use(shared, UseToward(Back, 1024.0f));
    const auto front = fixture.Use(shared, UseToward(Front, 8.0f));
    fixture.Look(Front);
    CHECK(fixture.Get(shared).visibleMips == 4 && fixture.Get(shared).budgetedMips == 10);
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].urgent);
    // 보이는 만큼은 두 mip만 모자라면 급하지 않다. 목표까지는 많이 남았어도 그렇다.
    REQUIRE(fixture.planner.UpdateUse(front, UseToward(Front, 4.0f)));
    fixture.Look(Front);
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(!fixture.planner.StreamIns()[0].urgent);
    CHECK(fixture.planner.StreamIns()[0].priority == 1024 + 256);
    // 보이는 만큼은 다 있으면 급하지 않다.
    REQUIRE(fixture.planner.SetResidency(shared, 4, 4));
    fixture.Look(Front);
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(!fixture.planner.StreamIns()[0].urgent);
}

TEST(TextureStreaming_StreamOutOrder) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(9, 1);
    desc.mipBias = 2;
    StreamingTextureDesc first = desc;
    first.highPriority = true;
    const auto important = fixture.Add(first, 9);
    const auto normal = fixture.Add(desc, 9);
    fixture.Run();
    const Span<const MipTransferRequest> requests = fixture.planner.StreamOuts();
    REQUIRE(requests.Size() == 2);
    CHECK(requests[0].texture == normal && requests[0].priority == 1024 + 512);
    CHECK(requests[1].texture == important && requests[1].priority == 512);
    CHECK(requests[0].targetMips == 7 && requests[0].residentMips == 9);
    CHECK(fixture.planner.StreamIns().Size() == 0);
}

TEST(TextureStreaming_TemporaryLimitHoldsBackTransfers) {
    Fixture fixture;
    const StreamingTextureDesc desc = SquareTexture(11, 1);
    const uint64 full = desc.BytesFor(11);
    ResidencySettings settings;
    settings.temporaryBytes = 2 * full;
    fixture.Configure(settings);
    StreamingTextureHandle textures[3];
    for (StreamingTextureHandle& texture : textures) {
        texture = fixture.Add(desc);
        fixture.Use(texture, UseAt(1.0, 1024.0f));
    }

    fixture.Run();
    REQUIRE(fixture.planner.StreamIns().Size() == 2);
    CHECK(fixture.planner.StreamIns()[0].texture == textures[2]);
    CHECK(fixture.planner.StreamIns()[1].texture == textures[1]);
    CHECK(fixture.planner.Stats().deferredTransfers == 1);

    // 둘이 진행 중이면 자리가 없다. 하나가 끝나면 나머지가 나간다.
    REQUIRE(fixture.planner.SetResidency(textures[2], 1, 11));
    REQUIRE(fixture.planner.SetResidency(textures[1], 1, 11));
    fixture.Run();
    CHECK(fixture.planner.StreamIns().Size() == 0);
    CHECK(fixture.planner.Stats().deferredTransfers == 1);
    REQUIRE(fixture.planner.SetResidency(textures[2], 11, 11));
    fixture.Run();
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].texture == textures[0]);
}

TEST(TextureStreaming_TransferLargerThanTheLimitGoesAlone) {
    Fixture fixture;
    const StreamingTextureDesc large = SquareTexture(11, 1);
    const StreamingTextureDesc small = SquareTexture(6, 1);
    ResidencySettings settings;
    settings.temporaryBytes = 2 * small.BytesFor(6);
    fixture.Configure(settings);
    StreamingTextureDesc important = large;
    important.highPriority = true;
    const auto pending = fixture.Add(small);
    const auto first = fixture.Add(important);
    const auto second = fixture.Add(important);
    const auto waiting = fixture.Add(small);
    fixture.Use(pending, UseAt(1.0, 32.0f));
    fixture.Use(first, UseAt(1.0, 1024.0f));
    fixture.Use(second, UseAt(1.0, 1024.0f));
    fixture.Use(waiting, UseAt(1.0, 32.0f));
    REQUIRE(fixture.planner.SetResidency(pending, 1, 6));

    // 상한보다 크다고 최대 mip을 낮추지 않는다. 다른 전송이 있는 동안은 기다린다.
    fixture.Run();
    CHECK(fixture.Get(first).maxMips == 11 && fixture.Get(first).limits == MipLimitReason::None);
    CHECK(fixture.planner.StreamIns().Size() == 0);

    REQUIRE(fixture.planner.SetResidency(pending, 6, 6));
    fixture.Run();
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].texture == second);
    REQUIRE(fixture.planner.SetResidency(second, 1, 11));
    fixture.Run();
    CHECK(fixture.planner.StreamIns().Size() == 0);
    REQUIRE(fixture.planner.SetResidency(second, 11, 11));
    fixture.Run();
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].texture == first);
}

TEST(TextureStreaming_TieBreakerDecidesEqualTextures) {
    // 같은 텍스처 셋을 다른 순서로 등록해도 같은 것이 먼저 올라가고, 예산이 모자라면 같은 것이
    // 깎인다.
    const uint64 breakers[] = {7, 9, 8};
    for (uint32 rotation = 0; rotation < 3; ++rotation) {
        Fixture fixture;
        StreamingTextureDesc desc = SquareTexture(9, 1);
        ResidencySettings settings;
        settings.poolBytes = 3 * desc.BytesFor(9) - 1;
        settings.marginBytes = 0;
        fixture.Configure(settings);
        StreamingTextureHandle byBreaker[3];
        for (uint32 index = 0; index < 3; ++index) {
            desc.tieBreaker = breakers[(index + rotation) % 3];
            const auto texture = fixture.Add(desc);
            fixture.Use(texture, UseAt(1.0, 256.0f));
            byBreaker[desc.tieBreaker - 7] = texture;
        }

        fixture.Run();
        CHECK(fixture.Get(byBreaker[0]).budgetedMips == 8);
        CHECK(fixture.Get(byBreaker[1]).budgetedMips == 9);
        CHECK(fixture.Get(byBreaker[2]).budgetedMips == 9);
        REQUIRE(fixture.planner.StreamIns().Size() == 3);
        CHECK(fixture.planner.StreamIns()[0].texture == byBreaker[2]);
        CHECK(fixture.planner.StreamIns()[1].texture == byBreaker[1]);
        CHECK(fixture.planner.StreamIns()[2].texture == byBreaker[0]);
    }
}

TEST(TextureStreaming_LargeTransferIsNotStarvedBySmallOnes) {
    Fixture fixture;
    const StreamingTextureDesc large = SquareTexture(11, 1);
    const StreamingTextureDesc small = SquareTexture(6, 1);
    ResidencySettings settings;
    settings.temporaryBytes = large.BytesFor(11);
    fixture.Configure(settings);
    StreamingTextureDesc important = large;
    important.highPriority = true;
    const auto largeTexture = fixture.Add(important);
    const auto pending = fixture.Add(small);
    const auto waiting = fixture.Add(small);
    fixture.Use(largeTexture, UseAt(1.0, 1024.0f));
    fixture.Use(pending, UseAt(1.0, 32.0f));
    fixture.Use(waiting, UseAt(1.0, 32.0f));
    REQUIRE(fixture.planner.SetResidency(pending, 1, 6));
    fixture.Run();
    // 큰 전송이 들 자리가 없으므로, 들 수 있는 작은 것도 앞지르지 않는다.
    CHECK(fixture.planner.StreamIns().Size() == 0);
    CHECK(fixture.planner.Stats().deferredTransfers == 2);
    REQUIRE(fixture.planner.SetResidency(pending, 6, 6));
    fixture.Run();
    REQUIRE(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.StreamIns()[0].texture == largeTexture);
}

TEST(TextureStreaming_StreamOutIsNotStarvedByStreamIns) {
    // 작은 올림이 끊이지 않아도 큰 내림이 나가야 한다. 전송 하나는 계산 두 번 동안 진행된다.
    const StreamingTextureDesc large = SquareTexture(10, 1);
    const StreamingTextureDesc small = SquareTexture(8, 1);
    Fixture fixture;
    ResidencySettings settings;
    settings.temporaryBytes = large.BytesFor(9);
    fixture.Configure(settings);
    StreamingTextureDesc biased = large;
    biased.mipBias = 1;
    const auto falls = fixture.Add(biased, 10);
    constexpr usize SmallCount = 40;
    StreamingTextureHandle textures[SmallCount];
    uint32 age[SmallCount] = {};
    for (StreamingTextureHandle& texture : textures) {
        texture = fixture.Add(small);
        fixture.Use(texture, UseAt(1.0, 128.0f));
    }

    REQUIRE(fixture.planner.SetResidency(textures[0], 1, 8));
    uint32 cycles = 0;
    for (; cycles < 10; ++cycles) {
        fixture.Run();
        if (fixture.planner.StreamOuts().Size() == 1) {
            break;
        }

        // 막힌 내림이 자리를 모두 쓰므로 새 올림이 없다.
        CHECK(fixture.planner.StreamIns().Size() == 0);
        for (usize index = 0; index < SmallCount; ++index) {
            const TextureResidency found = fixture.Get(textures[index]);
            if (found.requestedMips != found.residentMips && ++age[index] == 2) {
                REQUIRE(fixture.planner.SetResidency(textures[index], 8, 8));
            }
        }
    }

    CHECK(cycles == 2);
    REQUIRE(fixture.planner.StreamOuts().Size() == 1);
    CHECK(fixture.planner.StreamOuts()[0].texture == falls);
    // 내림이 나갔으므로 올림도 다시 나간다.
    CHECK(fixture.planner.StreamIns().Size() == 4);
}

TEST(TextureStreaming_BlockedStreamOutReservesOnlyItsSize) {
    // 막힌 내림이 쓸 만큼만 남기고, 나머지 자리로는 올린다.
    const StreamingTextureDesc small = SquareTexture(8, 1);
    Fixture fixture;
    ResidencySettings settings;
    settings.temporaryBytes = 4 * small.BytesFor(8);
    fixture.Configure(settings);
    StreamingTextureDesc biased = SquareTexture(9, 1);
    biased.mipBias = 1;
    for (uint32 index = 0; index < 3; ++index) {
        (void)fixture.Add(biased, 9);
        const auto pending = fixture.Add(small);
        fixture.Use(pending, UseAt(1.0, 128.0f));
        if (index < 2) {
            REQUIRE(fixture.planner.SetResidency(pending, 1, 8));
        } else {
            fixture.Use(fixture.Add(small), UseAt(1.0, 128.0f));
        }
    }

    fixture.Run();
    // 진행 중 둘을 빼면 내림은 둘이 들고 셋째가 막힌다. 올림의 자리 둘 가운데 하나를 남겨 둔다.
    CHECK(fixture.planner.StreamOuts().Size() == 2);
    CHECK(fixture.planner.StreamIns().Size() == 1);
    CHECK(fixture.planner.Stats().deferredTransfers == 2);
}

TEST(TextureStreaming_FailedStreamOutIsNotRepeated) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(11, 3);
    desc.mipBias = 2;
    const auto texture = fixture.Add(desc, 11);
    fixture.Run();
    REQUIRE(fixture.planner.StreamOuts().Size() == 1);
    CHECK(fixture.planner.StreamOuts()[0].targetMips == 9);
    REQUIRE(fixture.planner.ReportFailure(texture, 9));
    fixture.Run();
    // 최대 mip 수는 그대로이고 같은 요청만 내지 않는다.
    CHECK(fixture.Get(texture).maxMips == 9 && fixture.Get(texture).budgetedMips == 9);
    CHECK(!HasLimit(fixture.Get(texture).limits, MipLimitReason::Failure));
    CHECK(fixture.planner.StreamOuts().Size() == 0);
    CHECK(fixture.planner.Stats().failedStreamOuts == 1);

    // 더 작은 목표는 해 본다. 그것이 성공하면 실패를 잊는다.
    desc.mipBias = 3;
    REQUIRE(fixture.planner.UpdateTexture(texture, desc));
    fixture.Run();
    REQUIRE(fixture.planner.StreamOuts().Size() == 1);
    CHECK(fixture.planner.StreamOuts()[0].targetMips == 8);
    REQUIRE(fixture.planner.SetResidency(texture, 8, 8));
    REQUIRE(fixture.planner.SetResidency(texture, 11, 11));
    desc.mipBias = 2;
    REQUIRE(fixture.planner.UpdateTexture(texture, desc));
    const auto requestsAgain = [&fixture]() noexcept {
        fixture.Run();
        return fixture.planner.StreamOuts().Size() == 1;
    };
    CHECK(requestsAgain());

    // 새 판, 명시한 지우기, 모두 지우기로도 풀린다.
    REQUIRE(fixture.planner.ReportFailure(texture, 9));
    CHECK(!requestsAgain());
    REQUIRE(fixture.planner.ClearFailures(texture));
    CHECK(requestsAgain());
    REQUIRE(fixture.planner.ReportFailure(texture, 9));
    fixture.planner.ClearAllFailures();
    CHECK(requestsAgain());
    REQUIRE(fixture.planner.ReportFailure(texture, 9));
    desc.revision = 1;
    REQUIRE(fixture.planner.UpdateTexture(texture, desc));
    CHECK(requestsAgain());
    CHECK(fixture.planner.StreamOuts()[0].revision == 1);
}

TEST(TextureStreaming_PendingTransfersUseTheRightLimit) {
    const StreamingTextureDesc desc = SquareTexture(9, 1);
    const uint64 full = desc.BytesFor(9);
    // 내리는 중인 전송은 올림의 자리를 뺏지 않는다. 올리는 중인 전송은 둘 다에서 뺀다.
    const auto counts = [&](uint32 pendingResident, uint32 pendingRequested, usize& ins,
                            usize& outs) noexcept {
        Fixture fixture;
        ResidencySettings settings;
        settings.temporaryBytes = full;
        fixture.Configure(settings);
        const auto pending = fixture.Add(desc, pendingResident);
        fixture.Use(pending, UseAt(1.0, 256.0f));
        REQUIRE(fixture.planner.SetResidency(pending, pendingResident, pendingRequested));
        const auto rises = fixture.Add(desc, 1);
        fixture.Use(rises, UseAt(1.0, 256.0f));
        StreamingTextureDesc biased = desc;
        biased.mipBias = 1;
        (void)fixture.Add(biased, 9);
        fixture.Run();
        ins = fixture.planner.StreamIns().Size();
        outs = fixture.planner.StreamOuts().Size();
    };
    usize ins = 0;
    usize outs = 0;
    counts(9, 9, ins, outs);
    CHECK(ins == 1 && outs == 1);
    counts(8, 9, ins, outs);
    CHECK(ins == 0 && outs == 0);
    counts(9, 8, ins, outs);
    CHECK(ins == 1 && outs == 1);
}

TEST(TextureStreaming_CancelsTransfersThatNoLongerFit) {
    const auto cancels = [](uint32 target, uint32 resident, uint32 requested) noexcept {
        Fixture fixture;
        // 예산이 상주 mip을 남기지 않도록 고정 크기 요구와 꼭 맞는 풀을 쓴다.
        const StreamingTextureDesc desc = SquareTexture(11, 1);
        fixture.Configure(PoolOf(desc.BytesFor(target)));
        const auto texture = fixture.Add(desc, resident);
        fixture.Use(texture, FixedUse(static_cast<float>(1u << (target - 1))));
        CHECK(fixture.planner.SetResidency(texture, resident, requested));
        fixture.Run();
        CHECK(fixture.Get(texture).budgetedMips == target);
        CHECK(fixture.planner.StreamIns().Size() == 0 && fixture.planner.StreamOuts().Size() == 0);
        if (fixture.planner.Cancellations().Size() == 1) {
            CHECK(fixture.planner.Cancellations()[0] == texture);
            return true;
        }

        CHECK(fixture.planner.Cancellations().Size() == 0);
        return false;
    };
    // 목표와 같거나 한 mip 더 올리는 것은 둔다. 두 mip이면 취소한다.
    CHECK(!cancels(8, 5, 8));
    CHECK(!cancels(8, 5, 9));
    CHECK(cancels(8, 5, 10));
    // 모자라게 올리는 것은 끝난 뒤 다시 올린다.
    CHECK(!cancels(8, 5, 6));
    // 필요한 상주 mip을 내리면 취소한다.
    CHECK(cancels(8, 9, 7));
    CHECK(cancels(8, 8, 7));
    CHECK(!cancels(8, 10, 8));
    CHECK(!cancels(8, 10, 9));
}

} // namespace texture_streaming_budget_tests_file
