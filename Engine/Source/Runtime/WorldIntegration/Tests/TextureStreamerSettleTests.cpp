#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

// 텍스처를 새로 쓰기 시작한 뒤 처음 다 올라올 때까지를 지켜보는 규칙의 시험이다(Docs/Design/
// TextureStreaming 5.7.7절): 시작하는 때와 하지 않는 때, 끝나는 때, 그때 주는 번호.
using namespace rocks;
using namespace rocks::texture_streamer_test;

namespace rocks::texture_streamer_settle_tests_file {

constexpr uint32 MaxTicks = 100;

uint32 Settling(const StreamerRig& rig) noexcept {
    return rig.streamer.SettlingTextures();
}

uint64 RevisionOf(const StreamerRig& rig, uint64 asset) noexcept {
    return rig.streamer.SettledRevisionOf(AssetOf(asset));
}

// 지켜보는 텍스처가 없어질 때까지 돈 Tick 수다. edit은 Tick마다 먼저 부른다. 끝내 남으면 상한이다.
template <class Edit>
uint32 TicksUntilReady(StreamerRig& rig, Edit&& edit) noexcept {
    for (uint32 tick = 0; tick < MaxTicks; ++tick) {
        if (Settling(rig) == 0) {
            return tick;
        }

        edit(tick);
        rig.Tick();
    }

    return MaxTicks;
}

constexpr auto NoEdit = [](uint32) noexcept {};

// 무엇이 시작됐고, 정한 시간 안에 다 올라왔는가다.
bool StartsAndEnds(StreamerRig& rig) noexcept {
    const bool started = Settling(rig) == 1;
    const uint32 ticks = TicksUntilReady(rig, NoEdit);
    return started && ticks > 0 && ticks < 30;
}

void SetUse(StreamerRig& rig, TextureUserId user, uint64 asset, float texelFactor) noexcept {
    const TextureUse use{.texture = AssetOf(asset), .texelFactor = texelFactor};
    CHECK(rig.streamer.SetUses(user, Span<const TextureUse>(&use, 1)));
}

} // namespace rocks::texture_streamer_settle_tests_file

using namespace rocks::texture_streamer_settle_tests_file;

// 새로 쓰기 시작하는 길마다 지켜보고, 다 올라오면 그 텍스처에 새 번호를 준다.
TEST(TextureStreamer_FirstArrivalStarts) {
    StreamerRig rig;
    // 새 사용자다.
    const StreamedTextureId first = rig.Add(AssetOf(1));
    CHECK(Settling(rig) == 0 && rig.streamer.SettledRevision() == 0);
    const TextureUserId user = rig.Use(AssetOf(1), 2.0, 512.0f);
    CHECK(RevisionOf(rig, 1) == 0);
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.ResidentMips(first) == 9 && RevisionOf(rig, 1) == 1);

    // 있던 사용자가 새 텍스처를 쓰기 시작했다. 앞의 것은 그대로다.
    rig.Add(AssetOf(2));
    const TextureUse uses[] = {{.texture = AssetOf(1), .texelFactor = 512.0f},
                               {.texture = AssetOf(2), .texelFactor = 512.0f}};
    REQUIRE(rig.streamer.SetUses(user, uses));
    CHECK(StartsAndEnds(rig));
    CHECK(RevisionOf(rig, 1) == 1 && RevisionOf(rig, 2) == 2);

    // 크기를 재지 않는 첫 사용자다.
    const StreamedTextureId third = rig.Add(AssetOf(3));
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(3)));
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.ResidentMips(third) == 11 && RevisionOf(rig, 3) == 3);

    // 쓰임이 등록보다 먼저 왔다.
    rig.Use(AssetOf(4), 1.0, 1024.0f);
    CHECK(Settling(rig) == 0);
    rig.Add(AssetOf(4));
    CHECK(StartsAndEnds(rig));
    CHECK(RevisionOf(rig, 4) == 4);

    // 새 판으로 바꿨다.
    StreamedTextureDesc next = rig.Describe(AssetOf(4), 11, 4);
    next.primary = false;
    const StreamedTextureId version = rig.Add(next);
    CHECK(Settling(rig) == 0);
    rig.streamer.MakePrimary(version);
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.ResidentMips(version) == 11 && RevisionOf(rig, 4) == 5);
    CHECK(rig.streamer.SettledRevision() == 5 && RevisionOf(rig, 9) == 0);
}

// 이미 다 있거나, 쓰던 것의 크기와 위치만 바뀌면 지켜보지 않는다. mip은 늘어도 번호는 그대로다.
TEST(TextureStreamer_FirstArrivalSkipsKnownTextures) {
    StreamerRig rig;
    rig.AddWhole(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(Settling(rig) == 0);

    const StreamedTextureId texture = rig.Add(AssetOf(2));
    const TextureUserId user = rig.Use(AssetOf(2), 8.0, 512.0f);
    CHECK(StartsAndEnds(rig));
    const uint64 revision = RevisionOf(rig, 2);
    CHECK(revision == 1 && rig.streamer.ResidentMips(texture) == 7);
    REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(4.0)));
    CHECK(Settling(rig) == 0);
    rig.Settle();
    SetUse(rig, user, 2, 1024.0f);
    CHECK(Settling(rig) == 0);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9 && RevisionOf(rig, 2) == revision);

    // 재지 않는 두 번째 사용자는 첫 사용자가 요구한 것과 같은 mip을 쓴다. 풀이 모자라 다 올라오지
    // 않은 채여도 그렇다.
    rig.settings.poolBytes = 1;
    rig.Configure();
    rig.Add(AssetOf(3));
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(3)));
    CHECK(StartsAndEnds(rig));
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(3)));
    CHECK(Settling(rig) == 0);
}

// 카메라가 계속 다가와도 끝난다. 그 뒤로도 다시 지켜보지 않는다.
TEST(TextureStreamer_FirstArrivalEndsWhileMoving) {
    StreamerRig rig;
    rig.settings.framesPerUpdate = 3;
    rig.Configure();
    rig.Add(AssetOf(1));
    const TextureUserId user = rig.Use(AssetOf(1), 64.0, 1024.0f);
    const auto approach = [&](uint32 tick) noexcept {
        CHECK(rig.streamer.MoveUser(user, StreamerRig::At(64.0 / (1.0 + tick * 0.5))));
    };
    const uint32 ticks = TicksUntilReady(rig, approach);
    CHECK(ticks > 0 && ticks < 30);
    const uint64 revision = RevisionOf(rig, 1);
    for (uint32 tick = 0; tick < 30; ++tick) {
        approach(ticks + tick);
        rig.Tick();
        CHECK(Settling(rig) == 0);
    }

    CHECK(RevisionOf(rig, 1) == revision);
}

// 읽지 못하는 텍스처는 읽을 수 있는 만큼에서 끝난다. mip이 하나도 늘지 않았으면 번호가 없다.
TEST(TextureStreamer_FirstArrivalEndsAfterAFailure) {
    StreamerRig rig;
    rig.mips.source.failPart = 0;
    const StreamedTextureId partial = rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.ResidentMips(partial) == 7 && RevisionOf(rig, 1) == 1);

    rig.mips.openError = ErrorCode::NotFound;
    const StreamedTextureId missing = rig.Add(AssetOf(2), 8, 4);
    rig.Use(AssetOf(2), 1.0, 128.0f);
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.ResidentMips(missing) == 4 && RevisionOf(rig, 2) == 0);

    // 고정 목표를 올리지 못한 것도 같다.
    const StreamedTextureId fixed = rig.Add(AssetOf(3), 8, 4);
    rig.streamer.SetFixedMips(fixed, 8);
    rig.Use(AssetOf(3), 1.0, 128.0f);
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.HasFixedFailed(fixed) && RevisionOf(rig, 3) == 0);
    CHECK(rig.streamer.SettledRevision() == 1);
}

// 필요한 것이 이미 있으면 새 번호를 주지 않는다. 풀이 모자라 올리지 못하는 것도 같다.
TEST(TextureStreamer_FirstArrivalWithoutNewMips) {
    StreamerRig rig;
    // 8 texel이면 있는 mip 4개로 충분하다.
    const StreamedTextureId enough = rig.Add(AssetOf(1));
    rig.Use(AssetOf(1), 1.0, 8.0f);
    CHECK(StartsAndEnds(rig));
    rig.settings.poolBytes = 1;
    rig.Configure();
    const StreamedTextureId starved = rig.Add(AssetOf(2));
    rig.Use(AssetOf(2), 1.0, 1024.0f);
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.ResidentMips(enough) == 4 && rig.streamer.ResidentMips(starved) == 4);
    CHECK(rig.streamer.SettledRevision() == 0);
}

// 메모리가 모자란 동안에는 0개라고 답하지만 끝낸 것은 아니다. 돌아오면 마저 올리고 번호를 준다.
TEST(TextureStreamer_FirstArrivalOutlastsAShortage) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(Settling(rig) == 1);
    rig.mips.openError = ErrorCode::OutOfMemory;
    rig.Tick(4);
    CHECK(Settling(rig) == 0 && RevisionOf(rig, 1) == 0);
    rig.mips.openError = ErrorCode::None;
    rig.Tick(60);
    CHECK(rig.streamer.ResidentMips(texture) == 8);
    CHECK(Settling(rig) == 0 && RevisionOf(rig, 1) == 1);
}

// 계획의 메모리가 모자란 것도 같다.
TEST(TextureStreamer_FirstArrivalOutlastsAFailedPlan) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    StreamerRig rig(nullptr, allocator);
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(Settling(rig) == 1);
    allocator.FailFromAttempt(1);
    rig.Tick(2);
    CHECK(Settling(rig) == 0 && RevisionOf(rig, 1) == 0);
    allocator.DisableFailure();
    rig.Tick(60);
    CHECK(rig.streamer.ResidentMips(texture) == 8);
    CHECK(Settling(rig) == 0 && RevisionOf(rig, 1) == 1);
}

// 관찰 지점이 없던 계산은 재는 쓰임에 필요한 크기를 모른다. 모든 mip이 필요한 것은 안다.
TEST(TextureStreamer_FirstArrivalWaitsForAViewpoint) {
    StreamerRig rig;
    const Span<const streaming::StreamingViewpoint> views = rig.input.viewpoints;
    rig.input.viewpoints = {};
    rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    rig.Tick(10);
    CHECK(Settling(rig) == 1);
    rig.Add(AssetOf(2), 8, 4);
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(2)));
    const StreamedTextureId fixed = rig.Add(AssetOf(3), 8, 4);
    rig.streamer.SetFixedMips(fixed, 8);
    rig.Use(AssetOf(3), 1.0, 128.0f);
    CHECK(Settling(rig) == 3);
    rig.Tick(20);
    CHECK(Settling(rig) == 1 && RevisionOf(rig, 1) == 0);
    CHECK(RevisionOf(rig, 2) != 0 && RevisionOf(rig, 3) != 0);

    rig.input.viewpoints = views;
    CHECK(TicksUntilReady(rig, NoEdit) < 30);
    CHECK(RevisionOf(rig, 1) == 3);
}

// 관찰 지점이 없어도, 계산과 상관없이 더 올라오지 않는 것과 요구가 정해진 것은 기다리지 않는다.
TEST(TextureStreamer_FirstArrivalWithoutAViewpointCanEnd) {
    // 고정 목표가 실패했다.
    {
        StreamerRig rig;
        rig.input.viewpoints = {};
        rig.mips.source.failPart = 0;
        const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
        rig.streamer.SetFixedMips(texture, 8);
        rig.Use(AssetOf(1), 1.0, 128.0f);
        CHECK(Settling(rig) == 1);
        rig.Tick(20);
        CHECK(rig.streamer.HasFixedFailed(texture) && rig.streamer.ResidentMips(texture) == 4);
        CHECK(Settling(rig) == 0 && RevisionOf(rig, 1) == 0);
    }

    // 고정 목표가 전체보다 작다.
    {
        StreamerRig rig;
        rig.input.viewpoints = {};
        const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
        rig.streamer.SetFixedMips(texture, 6);
        rig.Use(AssetOf(1), 1.0, 128.0f);
        rig.Tick(20);
        CHECK(rig.streamer.ResidentMips(texture) == 6 && Settling(rig) == 0);
    }

    // 모든 mip을 요구하지만 풀이 작다.
    {
        StreamerRig rig;
        rig.input.viewpoints = {};
        rig.settings.poolBytes = 1 * Mebibyte;
        rig.settings.marginBytes = 0;
        rig.Configure();
        const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
        REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(1)));
        CHECK(Settling(rig) == 1);
        rig.Tick(20);
        CHECK(rig.streamer.ResidentMips(texture) == 9 && Settling(rig) == 0);
        CHECK(RevisionOf(rig, 1) != 0);
    }

    // 쓰던 물체가 떠났다.
    StreamerRig rig;
    rig.input.viewpoints = {};
    rig.Add(AssetOf(1), 8, 4);
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 128.0f);
    rig.Tick(10);
    CHECK(Settling(rig) == 1);
    rig.streamer.RemoveUser(user);
    rig.Tick(4);
    CHECK(Settling(rig) == 0);
}

// 지켜보는 중에 등록이 바뀌어도 하나로 세고, 새 등록이 다 올라올 때까지 본다.
TEST(TextureStreamer_FirstArrivalCountsATextureOnce) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    rig.Tick(3);
    REQUIRE(Settling(rig) == 1);
    StreamedTextureDesc next = rig.Describe(AssetOf(1), 8, 4);
    next.primary = false;
    const StreamedTextureId replacing = rig.Add(next);
    rig.streamer.MakePrimary(replacing);
    CHECK(Settling(rig) == 1);
    rig.streamer.Remove(texture);
    CHECK(Settling(rig) == 1);
    rig.mips.source.CompleteAll();
    rig.mips.source.immediate = true;
    CHECK(TicksUntilReady(rig, NoEdit) < 30);
    CHECK(RevisionOf(rig, 1) == 1 && rig.streamer.ResidentMips(replacing) == 8);
}

// 같은 때에 여럿이 쓰기 시작해도 한 번만 본다. 물체가 많다고 기다림이 길어지지 않는다.
TEST(TextureStreamer_FirstArrivalOfUsersTogether) {
    uint32 ticks[2] = {};
    for (usize extra = 0; extra < 2; ++extra) {
        StreamerRig rig;
        const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
        for (usize user = 0; user <= extra; ++user) {
            rig.Use(AssetOf(1), 1.0, 128.0f);
        }

        REQUIRE(Settling(rig) == 1);
        while (Settling(rig) != 0 && ticks[extra] < 50) {
            rig.Tick();
            ++ticks[extra];
        }

        CHECK(rig.streamer.ResidentMips(texture) == 8);
    }

    CHECK(ticks[0] < 50 && ticks[0] == ticks[1]);
}

// 지켜보는 동안 또 쓰기 시작하면 지금 것이 끝난 뒤 한 번 더 본다. 그래서 매 프레임 새 물체가 와도
// 앞의 것은 끝난다.
TEST(TextureStreamer_FirstArrivalOfASecondUser) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    // 32 texel(mip 6개)을 읽는 중에 전부가 필요한 사용자가 왔다.
    rig.Use(AssetOf(1), 1.0, 32.0f);
    rig.Tick(12);
    REQUIRE(!rig.mips.source.pending.IsEmpty());
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    CHECK(Settling(rig) == 1);
    const auto complete = [&]() noexcept {
        rig.mips.source.CompleteAll();
        rig.Tick();
    };
    for (uint32 tick = 0; tick < 20 && RevisionOf(rig, 1) == 0; ++tick) {
        complete();
    }

    CHECK(rig.streamer.ResidentMips(texture) == 6);
    CHECK(RevisionOf(rig, 1) == 1 && Settling(rig) == 1);
    for (uint32 tick = 0; tick < 20 && Settling(rig) != 0; ++tick) {
        complete();
    }

    CHECK(rig.streamer.ResidentMips(texture) == 11);
    CHECK(RevisionOf(rig, 1) == 2 && Settling(rig) == 0);
}

TEST(TextureStreamer_FirstArrivalWithNewUsersEveryTick) {
    StreamerRig rig;
    rig.settings.framesPerUpdate = 3;
    rig.Configure();
    rig.Add(AssetOf(1));
    TextureUserId user = rig.Use(AssetOf(1), 1.0, 512.0f);
    uint32 tick = 0;
    for (; tick < MaxTicks && RevisionOf(rig, 1) == 0; ++tick) {
        const TextureUserId next = rig.Use(AssetOf(1), 1.0, 512.0f);
        rig.streamer.RemoveUser(user);
        user = next;
        rig.Tick();
    }

    CHECK(tick > 0 && tick < 40);
    CHECK(TicksUntilReady(rig, NoEdit) < 30);
}

// 쓰임이나 등록이 사라지면 그만둔다. 에셋이 사라진 자리를 다시 써도 섞이지 않는다.
TEST(TextureStreamer_FirstArrivalStopsWithoutUses) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    TextureUserId user = rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(Settling(rig) == 1);
    rig.streamer.RemoveUser(user);
    CHECK(TicksUntilReady(rig, NoEdit) < 10);

    // 등록만 사라졌다. 다시 등록하면 처음부터 본다.
    user = rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(Settling(rig) == 1);
    rig.streamer.Remove(texture);
    CHECK(TicksUntilReady(rig, NoEdit) < 10);
    CHECK(rig.streamer.SettledRevision() == 0);
    texture = rig.Add(AssetOf(1), 8, 4);
    CHECK(Settling(rig) == 1);

    // 둘 다 사라지면 Tick을 기다리지 않는다. 같은 자리의 새 에셋은 한 번만 센다.
    rig.streamer.RemoveUser(user);
    rig.streamer.Remove(texture);
    CHECK(Settling(rig) == 0);
    rig.mips.source.immediate = true;
    rig.Add(AssetOf(2), 8, 4);
    rig.Use(AssetOf(2), 1.0, 128.0f);
    CHECK(Settling(rig) == 1);
    CHECK(StartsAndEnds(rig));
    CHECK(RevisionOf(rig, 2) == 1 && RevisionOf(rig, 1) == 0);

    rig.Add(AssetOf(3), 8, 4);
    rig.Use(AssetOf(3), 1.0, 128.0f);
    CHECK(Settling(rig) == 1);
    rig.streamer.Shutdown();
    CHECK(Settling(rig) == 0);
}

// 곧 내려갈 mip은 없는 것으로 본다. 내린 뒤 다시 올라온 때가 끝이다.
TEST(TextureStreamer_FirstArrivalDuringAShrink) {
    StreamerRig rig;
    rig.settings.poolBytes = 1;
    rig.Configure();
    const StreamedTextureId texture = rig.AddWhole(AssetOf(1), 8, 4);
    bool shrinking = false;
    for (uint32 tick = 0; tick < 20 && !shrinking; ++tick) {
        rig.Tick();
        shrinking = rig.streamer.KeptMips(texture) < rig.streamer.ResidentMips(texture);
    }

    REQUIRE(shrinking);
    rig.streamer.SetEnabled(false);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(StartsAndEnds(rig));
    CHECK(rig.streamer.KeptMips(texture) == 8 && RevisionOf(rig, 1) == 1);
}
