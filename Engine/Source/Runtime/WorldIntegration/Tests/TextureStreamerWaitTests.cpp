#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

// 새 모습으로 바꾸기 전의 기다림(IsUserSettled), 크기를 정하지 않는 쓰임, 바뀐 것이 없을 때 쉬는
// 계산의 시험이다(Docs/Design/TextureStreaming 5.7.2절, 5.7.4절).
using namespace rocks;
using namespace rocks::texture_streamer_test;

namespace rocks::texture_streamer_wait_tests_file {

constexpr TextureUserId NoUser{};

TextureUse Unsized(AssetId texture, TextureUseKind kind) noexcept {
    return TextureUse{.texture = texture, .kind = kind};
}

TextureUserId AddUses(StreamerRig& rig, double distance, Span<const TextureUse> uses) noexcept {
    auto added = rig.streamer.AddUser(MainWorld, StreamerRig::At(distance), uses);
    CHECK(added);
    return added ? added.Value() : TextureUserId{};
}

// user가 다 올라올 때까지 돈 Tick 수다. 끝내 올라오지 않으면 상한을 돌려준다.
uint32 TicksUntilSettled(StreamerRig& rig, TextureUserId user) noexcept {
    constexpr uint32 MaxTicks = 100;
    for (uint32 tick = 0; tick < MaxTicks; ++tick) {
        if (rig.streamer.IsUserSettled(user, NoUser)) {
            return tick;
        }

        rig.Tick();
    }

    return MaxTicks;
}

} // namespace rocks::texture_streamer_wait_tests_file

using namespace rocks::texture_streamer_wait_tests_file;

// 필요한 만큼 올라온 때 참이 된다. 그 뒤로는 카메라가 다가와 더 필요해져도 참이다.
TEST(TextureStreamer_UserWaitsForTheMipsItNeeds) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    const TextureUserId user = rig.Use(AssetOf(1), 2.0, 512.0f);
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    const uint32 ticks = TicksUntilSettled(rig, user);
    CHECK(ticks > 0 && ticks < 20);
    // 512 ÷ 2 = 256 texel이면 mip 9개다.
    CHECK(rig.streamer.ResidentMips(texture) == 9);

    REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(0.5)));
    CHECK(rig.streamer.IsUserSettled(user, NoUser));
    rig.Tick();
    CHECK(rig.streamer.IsUserSettled(user, NoUser));
}

// 기다리는 동안 카메라가 멀어지면 줄어든 요구만 기다리고, 다시 다가와도 늘리지 않는다.
TEST(TextureStreamer_WaitOnlyGetsShorter) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 1024.0f);
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    rig.Tick(3);
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    // 1024 ÷ 128 = 8 texel이면 mip 4개로 충분하고, 그것은 이미 있다.
    REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(128.0)));
    rig.Tick(3);
    REQUIRE(rig.streamer.ResidentMips(texture) == 4);
    CHECK(rig.streamer.IsUserSettled(user, NoUser));
    REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(1.0)));
    rig.Tick(3);
    CHECK(rig.streamer.ResidentMips(texture) == 4 && rig.streamer.IsUserSettled(user, NoUser));
}

// 옛 모습도 쓰는 텍스처는 기다리지 않는다. 새로 쓰는 것이 하나라도 있으면 기다린다.
TEST(TextureStreamer_ReplacedUserSharesItsTextures) {
    StreamerRig rig;
    rig.Add(AssetOf(1));
    rig.Add(AssetOf(2));
    const TextureUserId drawn = rig.Use(AssetOf(1), 100.0, 1024.0f);
    rig.Settle();
    const TextureUserId same = rig.Use(AssetOf(1), 1.0, 1024.0f);
    CHECK(rig.streamer.IsUserSettled(same, drawn));
    const TextureUse uses[] = {{.texture = AssetOf(1), .texelFactor = 1024.0f},
                               {.texture = AssetOf(2), .texelFactor = 1024.0f}};
    const TextureUserId more = AddUses(rig, 1.0, uses);
    CHECK(!rig.streamer.IsUserSettled(more, drawn));
    rig.Settle();
    CHECK(rig.streamer.IsUserSettled(more, drawn));
    // 지운 옛 모습은 없는 것과 같다.
    rig.streamer.RemoveUser(drawn);
    const TextureUserId late = rig.Use(AssetOf(2), 1.0, 1024.0f);
    CHECK(rig.streamer.IsUserSettled(late, drawn));
}

// 크기만 매 프레임 바뀌는 물체도 언젠가 다 올라온다. 새 텍스처를 쓰기 시작하면 그것부터 다시
// 기다리고, 이미 올라온 것은 다시 기다리지 않는다.
TEST(TextureStreamer_WaitSurvivesChangingUses) {
    StreamerRig rig;
    rig.settings.framesPerUpdate = 3;
    rig.Configure();
    rig.Add(AssetOf(1));
    rig.Add(AssetOf(2));
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 500.0f);
    uint32 ticks = 0;
    for (; ticks < 60 && !rig.streamer.IsUserSettled(user, NoUser); ++ticks) {
        const TextureUse use{.texture = AssetOf(1), .texelFactor = 500.0f + ticks % 7};
        REQUIRE(rig.streamer.SetUses(user, Span<const TextureUse>(&use, 1)));
        rig.Tick();
    }

    CHECK(ticks > 0 && ticks < 30);
    // 500 texel이면 전부(1024)까지는 필요 없으므로 계획을 읽어야만 끝난 것을 안다.
    const TextureUse uses[] = {{.texture = AssetOf(2), .texelFactor = 500.0f},
                               {.texture = AssetOf(1), .texelFactor = 1024.0f}};
    REQUIRE(rig.streamer.SetUses(user, uses));
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    for (ticks = 0; ticks < 60 && !rig.streamer.IsUserSettled(user, NoUser); ++ticks) {
        const TextureUse changing[] = {uses[0],
                                       {.texture = AssetOf(1), .texelFactor = 900.0f + ticks % 7}};
        REQUIRE(rig.streamer.SetUses(user, changing));
        rig.Tick();
    }

    CHECK(ticks > 0 && ticks < 40);
    // 새로 쓰는 것이 없으면 그대로다.
    REQUIRE(rig.streamer.SetUses(user, Span<const TextureUse>(uses, 1)));
    CHECK(rig.streamer.IsUserSettled(user, NoUser));
}

// 쓰임을 다시 주어도 같은 텍스처의 기다림은 이어진다. 끝난 것은 끝난 채이고, 기다리는 동안 줄어든
// 요구는 다시 늘지 않는다.
TEST(TextureStreamer_ChangingUsesKeepsWhatWasWaited) {
    StreamerRig rig;
    rig.settings.framesPerUpdate = 3;
    rig.Configure();
    rig.mips.source.immediate = false;
    const auto use = [&rig](TextureUserId user, uint64 texture, float texelFactor) noexcept {
        const TextureUse changed{.texture = AssetOf(texture), .texelFactor = texelFactor};
        CHECK(rig.streamer.SetUses(user, Span<const TextureUse>(&changed, 1)));
    };
    // 8 texel이면 이미 있는 mip 4개로 충분하다.
    const StreamedTextureId enough = rig.Add(AssetOf(1));
    const TextureUserId done = rig.Use(AssetOf(1), 1.0, 8.0f);
    CHECK(TicksUntilSettled(rig, done) < 20);
    use(done, 1, 1024.0f);
    // 계산이 도는 중이라 결정을 읽을 수 없을 때다.
    rig.Tick();
    CHECK(!rig.streamer.IsSettled());
    use(done, 1, 1000.0f);
    CHECK(rig.streamer.IsUserSettled(done, NoUser) && rig.streamer.ResidentMips(enough) == 4);
    rig.streamer.RemoveUser(done);
    rig.streamer.Remove(enough);

    // 32 texel(mip 6개)을 기다리다가 전부가 필요해졌다. 올리던 6개가 오면 끝난다.
    const StreamedTextureId texture = rig.Add(AssetOf(2));
    const TextureUserId user = rig.Use(AssetOf(2), 1.0, 32.0f);
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    rig.Tick(12);
    REQUIRE(!rig.mips.source.pending.IsEmpty());
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    // 두 번째로 줄 때는 계획도 이미 전부를 요구한다.
    for (const float texelFactor : {1024.0f, 1000.0f}) {
        use(user, 2, texelFactor);
        rig.Tick(12);
        CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    }

    for (uint32 tick = 0; tick < 20 && rig.streamer.ResidentMips(texture) == 4; ++tick) {
        rig.mips.source.CompleteAll();
        rig.Tick();
    }

    CHECK(rig.streamer.ResidentMips(texture) == 6);
    CHECK(rig.streamer.IsUserSettled(user, NoUser));
}

// 곧 내려갈 mip은 있는 것으로 세지 않는다. 내린 뒤 다시 올라올 때까지 기다린다.
TEST(TextureStreamer_WaitDoesNotCountAShrinkingTexture) {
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
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 128.0f);
    REQUIRE(rig.streamer.ResidentMips(texture) == 8);
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    CHECK(TicksUntilSettled(rig, user) < 20);
    CHECK(rig.streamer.ResidentMips(texture) == 8 && rig.streamer.KeptMips(texture) == 8);
}

// 올라올 수 없거나 기다릴 목표가 없는 것은 기다리지 않는다.
TEST(TextureStreamer_WaitEndsWhenNothingCanArrive) {
    StreamerRig rig;
    // 죽은 id와, 장치에 없는 텍스처다.
    CHECK(rig.streamer.IsUserSettled(NoUser, NoUser));
    const TextureUserId missing = rig.Use(AssetOf(9), 1.0, 1024.0f);
    CHECK(rig.streamer.IsUserSettled(missing, NoUser));

    // 가장 큰 mip을 읽지 못하면 그 아래까지만 기다린다.
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    rig.mips.source.failPart = 0;
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(TicksUntilSettled(rig, user) < 40);
    CHECK(rig.streamer.ResidentMips(texture) == 7);

    // 크기를 정하지 않는 쓰임은 기다릴 크기가 없다.
    rig.Add(AssetOf(2), 8, 4);
    const TextureUse ignored = Unsized(AssetOf(2), TextureUseKind::Ignored);
    CHECK(
        rig.streamer.IsUserSettled(AddUses(rig, 1.0, Span<const TextureUse>(&ignored, 1)), NoUser));

    // 끝낸 뒤다.
    rig.Add(AssetOf(3), 8, 4);
    const TextureUserId last = rig.Use(AssetOf(3), 1.0, 128.0f);
    CHECK(!rig.streamer.IsUserSettled(last, NoUser));
    rig.streamer.Shutdown();
    CHECK(rig.streamer.IsUserSettled(last, NoUser));
}

// 전송의 메모리가 모자란 동안은 기다리지 않는다. 다시 해 볼 것 없이 30 Tick이 지나면 기다린다.
TEST(TextureStreamer_WaitResumesAfterAShortage) {
    for (const bool fixed : {true, false}) {
        StreamerRig rig;
        rig.streamer.SetEnabled(!fixed);
        const StreamedTextureId starved = rig.Add(AssetOf(1), 8, 4);
        const TextureUserId starvedUser = rig.Use(AssetOf(1), 1.0, 128.0f);
        CHECK(!rig.streamer.IsUserSettled(starvedUser, NoUser));
        rig.mips.openError = ErrorCode::OutOfMemory;
        rig.Tick(4);
        CHECK(rig.streamer.ResidentMips(starved) == 4);
        CHECK(rig.streamer.IsUserSettled(starvedUser, NoUser));

        // 올릴 것이 없어져 성공하는 전송이 없다.
        rig.streamer.RemoveUser(starvedUser);
        rig.streamer.Remove(starved);
        rig.mips.openError = ErrorCode::None;
        rig.Tick(30);
        rig.Add(AssetOf(2), 8, 4);
        const TextureUserId late = rig.Use(AssetOf(2), 1.0, 128.0f);
        CHECK(!rig.streamer.IsUserSettled(late, NoUser));
        CHECK(TicksUntilSettled(rig, late) < 20);
    }
}

// 전송이 하나라도 성공하면 메모리가 돌아온 것이다. 30 Tick을 채우지 않고 바로 다시 기다린다.
TEST(TextureStreamer_WaitResumesAfterASuccess) {
    for (const bool enabled : {false, true}) {
        StreamerRig rig;
        rig.streamer.SetEnabled(enabled);
        const StreamedTextureId starved = rig.Add(AssetOf(1), 8, 4);
        const TextureUserId starvedUser = rig.Use(AssetOf(1), 1.0, 128.0f);
        CHECK(!rig.streamer.IsUserSettled(starvedUser, NoUser));
        rig.mips.openError = ErrorCode::OutOfMemory;
        rig.Tick(4);
        CHECK(rig.streamer.IsUserSettled(starvedUser, NoUser));

        rig.mips.openError = ErrorCode::None;
        uint32 ticks = 0;
        for (; ticks < 20 && rig.streamer.ResidentMips(starved) != 8; ++ticks) {
            rig.Tick();
        }

        REQUIRE(ticks < 20);
        rig.Add(AssetOf(2), 8, 4);
        const TextureUserId late = rig.Use(AssetOf(2), 1.0, 128.0f);
        CHECK(!rig.streamer.IsUserSettled(late, NoUser));
        CHECK(TicksUntilSettled(rig, late) < 20);
    }
}

// 계획이 메모리가 모자라 멈춘 동안도 기다리지 않는다. 계산할 텍스처가 없어진 뒤에는 잊는다.
TEST(TextureStreamer_WaitSkipsAFailedPlan) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    StreamerRig rig(nullptr, allocator);
    const StreamedTextureId starved = rig.Add(AssetOf(1), 8, 4);
    const TextureUserId starvedUser = rig.Use(AssetOf(1), 1.0, 128.0f);
    CHECK(!rig.streamer.IsUserSettled(starvedUser, NoUser));
    allocator.FailFromAttempt(1);
    rig.Tick(2);
    CHECK(rig.streamer.ResidentMips(starved) == 4);
    CHECK(rig.streamer.IsUserSettled(starvedUser, NoUser));

    allocator.DisableFailure();
    rig.streamer.RemoveUser(starvedUser);
    rig.streamer.Remove(starved);
    rig.Tick(2);
    rig.Add(AssetOf(2), 8, 4);
    const TextureUserId late = rig.Use(AssetOf(2), 1.0, 128.0f);
    CHECK(!rig.streamer.IsUserSettled(late, NoUser));
    CHECK(TicksUntilSettled(rig, late) < 20);
}

// 풀이 모자라 다 올리지 못하는 텍스처는 예산이 준 만큼만 기다린다.
TEST(TextureStreamer_WaitStopsAtTheBudget) {
    StreamerRig rig;
    rig.settings.poolBytes = 1 * Mebibyte;
    rig.settings.marginBytes = 0;
    rig.Configure();
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 1024.0f);
    CHECK(TicksUntilSettled(rig, user) < 40);
    CHECK(rig.streamer.ResidentMips(texture) == 9);
}

// 스트리밍을 끄면 전부 올라올 때까지 기다린다. 고정 목표를 올리지 못하면 멈춘다. 재지 않는 쓰임도
// 전부를 기다린다.
TEST(TextureStreamer_WaitForFixedTargets) {
    StreamerRig rig;
    rig.streamer.SetEnabled(false);
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    const TextureUserId user = rig.Use(AssetOf(1), 1000.0, 1.0f);
    CHECK(!rig.streamer.IsUserSettled(user, NoUser));
    CHECK(TicksUntilSettled(rig, user) < 20);
    CHECK(rig.streamer.ResidentMips(texture) == 8);

    rig.mips.source.failPart = 0;
    const StreamedTextureId failing = rig.Add(AssetOf(2), 8, 4);
    const TextureUserId failed = rig.Use(AssetOf(2), 1.0, 128.0f);
    CHECK(!rig.streamer.IsUserSettled(failed, NoUser));
    CHECK(TicksUntilSettled(rig, failed) < 20);
    CHECK(rig.streamer.HasFixedFailed(failing));

    rig.mips.source.failPart = ~0u;
    rig.streamer.SetEnabled(true);
    const StreamedTextureId whole = rig.Add(AssetOf(3), 8, 4);
    const TextureUse full = Unsized(AssetOf(3), TextureUseKind::FullMips);
    const TextureUserId every = AddUses(rig, 1000.0, Span<const TextureUse>(&full, 1));
    CHECK(!rig.streamer.IsUserSettled(every, NoUser));
    CHECK(TicksUntilSettled(rig, every) < 20);
    CHECK(rig.streamer.ResidentMips(whole) == 8);
}

// 크기를 정하지 않는 쓰임은 다른 기록의 크기를 바꾸지 않는다. 그것만 남으면 모든 mip을 올리고, 아무
// 쓰임도 없으면 가장 작은 mip만 남는다.
TEST(TextureStreamer_IgnoredUsesDoNotDecideTheSize) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    const auto ideal = [&]() noexcept {
        rig.Settle();
        auto residency = rig.streamer.FindResidency(texture);
        CHECK(residency);
        return residency ? residency.Value().idealMips : 0u;
    };
    CHECK(ideal() == 4);
    const TextureUse ignored = Unsized(AssetOf(1), TextureUseKind::Ignored);
    const TextureUserId user = AddUses(rig, 1.0, Span<const TextureUse>(&ignored, 1));
    CHECK(ideal() == 11);
    const TextureUserId measured = rig.Use(AssetOf(1), 1.0, 64.0f);
    CHECK(ideal() == 7);
    rig.streamer.RemoveUser(measured);
    CHECK(ideal() == 11);
    // 같은 텍스처의 다른 등록은 기록이 없으므로 올리지 않는다.
    StreamedTextureDesc spare = rig.Describe(AssetOf(1), 11, 4);
    spare.primary = false;
    const StreamedTextureId second = rig.Add(spare);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(second) == 4);
    rig.streamer.MakePrimary(second);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(second) == 11);
    CHECK(ideal() == 4);
    rig.streamer.RemoveUser(user);
    auto left = rig.streamer.FindResidency(second);
    rig.Settle();
    left = rig.streamer.FindResidency(second);
    REQUIRE(left);
    CHECK(left.Value().idealMips == 4);
}

// 바뀐 것이 없으면 계산하지 않는다. 무엇이든 바뀌면 다시 한다. 화면을 벗어난 물체가 있으면 숨은
// 것이 될 때까지는 쉬지 않는다.
TEST(TextureStreamer_IdleFramesStartNoCycle) {
    StreamerRig rig;
    rig.Add(AssetOf(1));
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.Settle();
    uint64 started = rig.streamer.Stats().cyclesStarted;
    CHECK(started != 0);
    const auto starts = [&](uint32 ticks) noexcept {
        rig.Tick(ticks);
        const uint64 before = started;
        started = rig.streamer.Stats().cyclesStarted;
        return started - before;
    };
    CHECK(starts(20) == 0);
    // 같은 설정을 다시 주는 것은 변경이 아니다.
    rig.Configure();
    CHECK(rig.streamer.IsSettled() && starts(20) == 0);

    REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(2.0)));
    CHECK(starts(20) != 0 && starts(20) == 0);
    rig.view.position.x = 1.0;
    CHECK(starts(20) != 0 && starts(20) == 0);
    rig.view.boost = 2.0f;
    CHECK(starts(20) != 0 && starts(20) == 0);
    rig.input.nonStreamingBytes = Mebibyte;
    CHECK(starts(20) != 0 && starts(20) == 0);
    rig.settings.hiddenScale = 0.25f;
    rig.Configure();
    CHECK(starts(20) != 0 && starts(20) == 0);

    // 카메라가 제자리에서 돌기만 해도 바뀐 것이다.
    rig.Look(streaming::residency_test::Front);
    CHECK(starts(20) != 0 && starts(20) == 0);
    rig.Look(streaming::residency_test::Back);
    CHECK(starts(25) >= 24);
    CHECK(!rig.streamer.IsSettled());
    CHECK(starts(20) != 0);
    CHECK(starts(20) == 0 && rig.streamer.IsSettled());
}
