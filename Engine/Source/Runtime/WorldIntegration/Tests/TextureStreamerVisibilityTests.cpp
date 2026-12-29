#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 쓰는 물체가 화면에 보이는지가 상주 mip을 바꾸는 규칙의 시험이다(Docs/Design/TextureStreaming
// 5.8.2절): 벗어난 뒤의 유예, 쉬는 동안의 시간, view가 없는 World, 쓰임의 종류, 목록을 바꿀 때
// 이어받는 것, World마다의 기다림.
using namespace rocks;
using namespace rocks::texture_streamer_test;

namespace rocks::texture_streamer_visibility_tests_file {

using streaming::residency_test::Above;
using streaming::residency_test::Back;
using streaming::residency_test::Front;

constexpr uint32 OtherWorld = 7;
constexpr uint32 AllMips = 11;
constexpr uint32 TailMips = 4;
// 이 배율이면 1 cm 앞의 물체가 모든 mip을 요구한다.
constexpr float FullFactor = 1024.0f;
// 절두체 평면을 이만큼 앞으로 밀면 1 cm 앞의 물체가 밖이다.
constexpr double HiddenDistance = 100.0;

// 텍스처 하나를 앞쪽 1 cm에 놓인 물체가 쓴다. 관찰 지점은 처음에 앞을 본다.
struct VisibilityRig : StreamerRig {
    explicit VisibilityRig(TextureUseKind kind = TextureUseKind::Measured) noexcept {
        Look(Front);
        texture = Add(AssetOf(1), AllMips, TailMips);
        const TextureUse use = UseOf(kind);
        auto added = streamer.AddUser(MainWorld, At(1.0), Span<const TextureUse>(&use, 1));
        CHECK(added);
        user = added ? added.Value() : TextureUserId{};
    }

    static TextureUse UseOf(TextureUseKind kind) noexcept {
        return TextureUse{.texture = AssetOf(1), .texelFactor = FullFactor, .kind = kind};
    }

    streaming::TextureResidency Plan() noexcept {
        auto found = streamer.FindResidency(texture);
        CHECK(found);
        return found ? found.Value() : streaming::TextureResidency{};
    }

    // 이상적 mip 수가 mips가 될 때까지 돈 Tick 수다. 끝내 되지 않으면 상한이다.
    uint32 TicksUntilIdeal(uint32 mips) noexcept {
        constexpr uint32 MaxTicks = 200;
        for (uint32 tick = 0; tick < MaxTicks; ++tick) {
            if (Plan().idealMips == mips) {
                return tick;
            }

            Tick();
        }

        return MaxTicks;
    }

    StreamedTextureId texture;
    TextureUserId user;
};

// 벗어난 뒤 30프레임은 보이는 것이고, 계산을 거두는 데 걸리는 몇 프레임이 더 든다.
bool IsGracePeriod(uint32 ticks, uint32 framesPerUpdate = 1) noexcept {
    return ticks > 30 && ticks <= 31 + 3 * framesPerUpdate;
}

} // namespace rocks::texture_streamer_visibility_tests_file

using namespace rocks::texture_streamer_visibility_tests_file;

// 고개를 돌려도 잠깐은 그대로이고, 그 뒤 한 mip 낮아진다. 입력이 바뀌지 않아도 시간이 지나면
// 계산한다. 다시 보면 곧바로 돌아온다.
TEST(TextureStreamer_HiddenTextureShrinksAfterAWhile) {
    for (const uint32 framesPerUpdate : {1u, 5u}) {
        VisibilityRig rig;
        rig.settings.framesPerUpdate = framesPerUpdate;
        rig.Configure();
        rig.Settle();
        CHECK(rig.Plan().visibleMips == AllMips);
        CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips);

        rig.Look(Back);
        rig.Tick();
        CHECK(!rig.streamer.IsSettled());
        CHECK(IsGracePeriod(1 + rig.TicksUntilIdeal(AllMips - 1), framesPerUpdate));
        CHECK(rig.Plan().visibleMips == TailMips);
        rig.Settle();

        rig.Look(Front);
        CHECK(rig.TicksUntilIdeal(AllMips) <= 2 * framesPerUpdate);
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips);
    }
}

// 자리가 모자라면 숨은 것이 실제로 내려간다.
TEST(TextureStreamer_HiddenTextureGivesItsMemoryBack) {
    VisibilityRig rig;
    rig.Settle();
    rig.settings.poolBytes = rig.Describe(AssetOf(9), AllMips, TailMips).plan.mipBytes[9];
    rig.settings.marginBytes = 0;
    rig.Configure();
    rig.Look(Back);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips - 1);
}

// 바뀐 것이 없어 계산을 쉰 동안은 시간이 가지 않는다. 오래 쉰 뒤 고개를 돌려도 방금까지 보던
// 것이다.
TEST(TextureStreamer_RestingDoesNotAgeWhatIsSeen) {
    VisibilityRig rig;
    rig.Settle();
    const uint64 cycles = rig.streamer.Stats().cyclesStarted;
    rig.Tick(200);
    CHECK(rig.streamer.Stats().cyclesStarted == cycles);

    rig.Look(Back);
    CHECK(IsGracePeriod(rig.TicksUntilIdeal(AllMips - 1)));
    rig.Settle();
    const uint64 hidden = rig.streamer.Stats().cyclesStarted;
    rig.Tick(200);
    CHECK(rig.streamer.Stats().cyclesStarted == hidden);
}

// 계산이 실패한 동안의 프레임도 센다. 실패가 끝나면 이미 오래 숨은 것이라 바로 낮아진다.
TEST(TextureStreamer_FailedCyclesKeepCountingFrames) {
    VisibilityRig rig;
    rig.Settle();
    const float width = rig.view.sampleWidth;
    rig.Look(Back);
    rig.view.sampleWidth = 0.0f;
    rig.Tick(40);
    CHECK(rig.Plan().idealMips == AllMips);
    rig.view.sampleWidth = width;
    CHECK(rig.TicksUntilIdeal(AllMips - 1) <= 4);
}

// 그 World를 보는 view가 없는 동안에는 마지막에 본 것이 남는다. 다른 World의 view만 있을 때도 같다.
TEST(TextureStreamer_WorldWithoutAViewKeepsWhatWasSeen) {
    for (const bool otherView : {false, true}) {
        VisibilityRig rig;
        rig.Settle();
        const Span<const streaming::StreamingViewpoint> views = rig.input.viewpoints;
        streaming::StreamingViewpoint other = streaming::residency_test::ViewAt(0.0);
        other.world = OtherWorld;
        other.frustum = streaming::residency_test::LooksToward(Back);
        rig.input.viewpoints = otherView ? Span<const streaming::StreamingViewpoint>(&other, 1)
                                         : Span<const streaming::StreamingViewpoint>{};
        rig.Tick(100);
        CHECK(rig.streamer.IsSettled());
        CHECK(rig.Plan().visibleMips == AllMips);

        // 돌아온 view가 등지고 있으면 그때부터 센다.
        rig.Look(Back);
        rig.input.viewpoints = views;
        CHECK(IsGracePeriod(rig.TicksUntilIdeal(AllMips - 1)));
    }
}

// 목록을 바꿔도 두 목록에 다 있는 텍스처는 보인 때를 이어받는다. 한 텍스처가 두 번 있어도 같다.
TEST(TextureStreamer_SetUsesKeepsWhenItWasSeen) {
    for (const uint32 count : {1u, 2u}) {
        VisibilityRig rig;
        const TextureUse uses[] = {VisibilityRig::UseOf(TextureUseKind::Measured),
                                   VisibilityRig::UseOf(TextureUseKind::Measured)};
        const Span<const TextureUse> list(uses, count);
        REQUIRE(rig.streamer.SetUses(rig.user, list));
        rig.Settle();
        rig.Look(Back);
        rig.Tick(20);
        CHECK(rig.Plan().visibleMips == AllMips);

        // 이어받지 않으면 본 적이 없는 것이 되어 바로 낮아지고, 새로 세면 유예가 늘어난다.
        REQUIRE(rig.streamer.SetUses(rig.user, list));
        rig.Tick(4);
        CHECK(rig.Plan().visibleMips == AllMips);
        CHECK(IsGracePeriod(24 + rig.TicksUntilIdeal(AllMips - 1)));
        CHECK(rig.streamer.Stats().uses == count);
        rig.Settle();
        CHECK(rig.streamer.Stats().plan.useCount == count);
    }
}

// 다른 등록으로 옮긴 기록은 새 텍스처에서 처음부터 본다. 숨어 있으면 숨은 만큼만 올린다.
TEST(TextureStreamer_NewVersionOfAHiddenTexture) {
    VisibilityRig rig;
    rig.Settle();
    rig.Look(Back);
    rig.Settle();
    StreamedTextureDesc next = rig.Describe(AssetOf(1), AllMips, TailMips);
    next.primary = false;
    const StreamedTextureId version = rig.Add(next);
    rig.streamer.MakePrimary(version);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(version) == AllMips - 1);
    CHECK(rig.streamer.SettledRevisionOf(AssetOf(1)) == 2);
}

// 크기를 정하지 않는 쓰임만 있으면 보이는지가 전부를 정한다.
TEST(TextureStreamer_IgnoredUseFollowsVisibility) {
    VisibilityRig rig(TextureUseKind::Ignored);
    REQUIRE(rig.streamer.MoveUser(rig.user, StreamerRig::At(-1.0)));
    rig.Settle();
    // 본 적이 없다.
    CHECK(rig.Plan().idealMips == TailMips);
    CHECK(rig.streamer.ResidentMips(rig.texture) == TailMips);

    // 물체가 앞으로 왔다.
    REQUIRE(rig.streamer.MoveUser(rig.user, StreamerRig::At(1.0)));
    rig.Settle();
    CHECK(rig.Plan().visibleMips == AllMips);
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips);

    rig.Look(Back);
    CHECK(IsGracePeriod(rig.TicksUntilIdeal(AllMips - 1)));
    CHECK(rig.Plan().visibleMips == TailMips);
}

// 모든 mip이 필요한 쓰임은 숨어도 모두 요구한다. 보이는지는 먼저 올리는 순서에만 쓴다.
TEST(TextureStreamer_FullMipsUseIsNeededWhileHidden) {
    VisibilityRig rig(TextureUseKind::FullMips);
    rig.Look(Back);
    rig.Settle();
    CHECK(rig.Plan().visibleMips == TailMips && rig.Plan().hiddenMips == AllMips);
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips);
    rig.Look(Front);
    rig.Settle();
    CHECK(rig.Plan().visibleMips == AllMips);
}

// 모든 mip이 필요한 물체가 움직이면 보이는지만 바뀐다. 요구하는 mip은 그대로다.
TEST(TextureStreamer_MovedFullMipsUseOnlyChangesVisibility) {
    VisibilityRig rig(TextureUseKind::FullMips);
    REQUIRE(rig.streamer.MoveUser(rig.user, StreamerRig::At(-1.0)));
    rig.Settle();
    CHECK(rig.Plan().visibleMips == TailMips && rig.Plan().hiddenMips == AllMips);

    REQUIRE(rig.streamer.MoveUser(rig.user, StreamerRig::At(1.0)));
    rig.Settle();
    CHECK(rig.Plan().visibleMips == AllMips);

    REQUIRE(rig.streamer.MoveUser(rig.user, StreamerRig::At(-1.0)));
    rig.Tick(4);
    CHECK(rig.Plan().visibleMips == AllMips);
    rig.Settle();
    CHECK(rig.Plan().visibleMips == TailMips && rig.Plan().hiddenMips == AllMips);
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips);
}

// 종류가 바뀐 쓰임은 다시 기다린다. 크기를 정하지 않던 쓰임은 기다릴 것이 없었지만 이제는 있다.
// 보인 때는 이어받는다.
TEST(TextureStreamer_ChangedKindWaitsAgain) {
    VisibilityRig rig(TextureUseKind::Ignored);
    REQUIRE(rig.streamer.MoveUser(rig.user, StreamerRig::At(-1.0)));
    rig.Settle();
    CHECK(rig.streamer.IsUserSettled(rig.user, {}));
    CHECK(rig.streamer.ResidentMips(rig.texture) == TailMips);
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 0);

    // 뒤쪽에 있어 숨은 만큼(한 mip 아래)만 올라오면 된다.
    const TextureUse measured = VisibilityRig::UseOf(TextureUseKind::Measured);
    const Span<const TextureUse> list(&measured, 1);
    REQUIRE(rig.streamer.SetUses(rig.user, list));
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 1);
    uint32 ticks = 0;
    while (!rig.streamer.IsUserSettled(rig.user, {}) && ticks < 50) {
        CHECK(rig.streamer.ResidentMips(rig.texture) < AllMips - 1);
        rig.Tick();
        ++ticks;
    }

    CHECK(ticks != 0 && ticks < 50);
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips - 1);
    // 같은 종류로 다시 바꾸면 이어받는다.
    REQUIRE(rig.streamer.SetUses(rig.user, list));
    CHECK(rig.streamer.IsUserSettled(rig.user, {}));

    // 보이던 것을 종류만 바꾸면 유예가 이어진다.
    REQUIRE(rig.streamer.MoveUser(rig.user, StreamerRig::At(1.0)));
    rig.Settle();
    rig.Look(Back);
    rig.Tick(20);
    const TextureUse ignored = VisibilityRig::UseOf(TextureUseKind::Ignored);
    REQUIRE(rig.streamer.SetUses(rig.user, Span<const TextureUse>(&ignored, 1)));
    rig.Tick(4);
    CHECK(rig.Plan().visibleMips == AllMips);
    CHECK(IsGracePeriod(24 + rig.TicksUntilIdeal(AllMips - 1)));
}

// 메모리가 모자라 목록을 바꾸지 못하면 옛 목록이 보인 때까지 그대로 남는다.
TEST(TextureStreamer_FailedSetUsesKeepsWhenItWasSeen) {
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished && attempt < 40; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator allocator(system);
        StreamerRig rig(nullptr, allocator);
        rig.Look(Front);
        const StreamedTextureId texture = rig.Add(AssetOf(1), AllMips, TailMips);
        const TextureUserId user = rig.Use(AssetOf(1), 1.0, FullFactor);
        rig.Settle();
        rig.Look(Back);
        rig.Tick(20);

        // 새 텍스처를 여럿 더해 표가 커지게 한다.
        TextureUse uses[24];
        for (uint32 index = 0; index < 24; ++index) {
            uses[index] = {.texture = AssetOf(index + 1), .texelFactor = FullFactor};
        }

        allocator.FailOnAttempt(attempt);
        const Result<void> changed = rig.streamer.SetUses(user, uses);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        CHECK(finished == changed.IsOk());
        if (!changed) {
            ++failures;
            CHECK(changed.Error() == ErrorCode::OutOfMemory);
            CHECK(rig.streamer.Stats().uses == 1);
        }

        const auto plan = [&rig, texture]() noexcept {
            return rig.streamer.FindResidency(texture).Value();
        };
        uint32 ticks = 20;
        while (plan().idealMips == AllMips && ticks < 200) {
            rig.Tick();
            ++ticks;
        }

        CHECK(IsGracePeriod(ticks));
    }

    CHECK(finished && failures > 0);
}

// 자리를 모르는 사용자가 쓰면 어디를 보든 보이는 것이다. 떠나면 물체의 자리로 돌아간다.
TEST(TextureStreamer_UserWithoutAPlaceIsAlwaysVisible) {
    VisibilityRig rig;
    rig.Look(Back);
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(1)));
    rig.Settle();
    CHECK(rig.Plan().visibleMips == AllMips);
    rig.streamer.RemoveUnmeasuredUser(AssetOf(1));
    rig.Settle();
    CHECK(rig.Plan().visibleMips == TailMips && rig.Plan().hiddenMips == AllMips - 1);
}

// 머티리얼이 표면을 밀어낼 수 있는 만큼은 화면 밖이어도 보이는 것이다. 요구 크기는 그대로다.
TEST(TextureStreamer_MarginReachesIntoTheView) {
    VisibilityRig rig;
    // 절두체는 0.5 cm 위부터다. 물체는 높이 0에 있다.
    rig.Look(Above);
    TextureUserPlace place = StreamerRig::At(4.0);
    place.margin = 0.4f;
    REQUIRE(rig.streamer.MoveUser(rig.user, place));
    rig.Settle();
    CHECK(rig.Plan().visibleMips == TailMips && rig.Plan().idealMips == AllMips - 3);
    place.margin = 0.6f;
    REQUIRE(rig.streamer.MoveUser(rig.user, place));
    rig.Settle();
    CHECK(rig.Plan().visibleMips == AllMips - 2);
}

// World마다 따로 기다린다. 한쪽의 물체가 아직 기다려도 다른 쪽은 끝난 것이다.
TEST(TextureStreamer_WorldsWaitApart) {
    VisibilityRig rig;
    const auto settling = [&rig](uint32 world) noexcept {
        return rig.streamer.SettlingTextures(world);
    };
    CHECK(settling(MainWorld) == 1 && settling(OtherWorld) == 0);
    CHECK(rig.streamer.SettlingTextures() == 1);
    rig.Settle();
    CHECK(settling(MainWorld) == 0);

    // 다른 World의 물체가 새 텍스처를 쓴다. 그 World를 보는 view는 아직 없다.
    rig.Add(AssetOf(2), AllMips, TailMips);
    rig.Use(AssetOf(2), 1.0, FullFactor, OtherWorld);
    rig.Tick(20);
    CHECK(settling(MainWorld) == 0 && settling(OtherWorld) == 1);
    // 보이지 않는 World 때문에 모두를 기다리는 쪽이 막히지는 않는다.
    CHECK(rig.streamer.SettlingTextures() == 0);

    // 이미 쓰던 텍스처를 다른 World가 새로 쓰면 그쪽만 기다린다.
    StreamedTextureDesc next = rig.Describe(AssetOf(1), AllMips, TailMips);
    next.primary = false;
    const StreamedTextureId version = rig.Add(next);
    rig.Use(AssetOf(1), 1.0, FullFactor, OtherWorld);
    CHECK(settling(OtherWorld) == 1);
    // 새 판은 두 World가 모두 기다린다.
    rig.streamer.MakePrimary(version);
    CHECK(settling(MainWorld) == 1 && settling(OtherWorld) == 2);
    CHECK(rig.streamer.SettlingTextures() == 1);

    // view가 하나도 없으면 모두 센다.
    streaming::StreamingViewpoint views[] = {rig.view, rig.view};
    views[1].world = OtherWorld;
    rig.input.viewpoints = {};
    rig.Tick();
    CHECK(rig.streamer.SettlingTextures() == 3);

    rig.input.viewpoints = Span<const streaming::StreamingViewpoint>(views, 2);
    rig.Settle();
    CHECK(settling(MainWorld) == 0 && settling(OtherWorld) == 0);
    CHECK(rig.streamer.SettlingTextures() == 0);

    // 자리를 모르는 사용자가 기다리면 어느 World도 끝나지 않은 것이다.
    rig.Add(AssetOf(3), AllMips, TailMips);
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(3)));
    CHECK(settling(MainWorld) == 1 && settling(OtherWorld) == 1 && settling(99) == 1);
    rig.streamer.RemoveUnmeasuredUser(AssetOf(3));
    CHECK(settling(MainWorld) == 0);
}

// 다른 World가 모든 mip을 요구하기 시작해도, 그것을 모르던 계산의 결정으로 끝내지 않는다. 그 요구가
// 다 올라오면 view가 없는 World도 끝난다.
TEST(TextureStreamer_NewWholeUseDoesNotEndAnotherWorldsWait) {
    for (const bool unmeasured : {false, true}) {
        VisibilityRig rig;
        rig.streamer.RemoveUser(rig.user);
        rig.Use(AssetOf(1), 1.0, FullFactor, OtherWorld);
        rig.Tick(10);
        CHECK(rig.streamer.ResidentMips(rig.texture) == TailMips);
        CHECK(rig.streamer.SettlingTextures(OtherWorld) == 1);

        if (unmeasured) {
            REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(1)));
        } else {
            const TextureUse whole = VisibilityRig::UseOf(TextureUseKind::FullMips);
            REQUIRE(rig.streamer.AddUser(MainWorld, StreamerRig::At(1.0),
                                         Span<const TextureUse>(&whole, 1)));
        }

        // 그 World의 것만 본다. 자리를 모르는 사용자의 기다림은 어느 World에나 하나로 센다.
        const uint32 waiting = unmeasured ? 2 : 1;
        uint32 ticks = 0;
        while (rig.streamer.ResidentMips(rig.texture) != AllMips && ticks < 50) {
            CHECK(rig.streamer.SettlingTextures(OtherWorld) == waiting);
            rig.Tick();
            ++ticks;
        }

        rig.Settle();
        CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips);
        CHECK(rig.streamer.SettlingTextures(OtherWorld) == 0);
    }
}

// 물체 하나가 떠나도 같은 World의 다른 물체가 쓰면 계속 기다리고, 모두 떠나면 그친다.
TEST(TextureStreamer_WorldWaitEndsWithItsLastUser) {
    VisibilityRig rig;
    rig.input.viewpoints = {};
    const TextureUserId second = rig.Use(AssetOf(1), 1.0, FullFactor);
    const TextureUserId other = rig.Use(AssetOf(1), 1.0, FullFactor, OtherWorld);
    rig.Tick(4);
    rig.streamer.RemoveUser(rig.user);
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 1);
    rig.streamer.RemoveUser(second);
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 0);
    CHECK(rig.streamer.SettlingTextures(OtherWorld) == 1);
    rig.streamer.RemoveUser(other);
    CHECK(rig.streamer.SettlingTextures() == 0);
}

// 프레임이 지나 숨은 것이 생긴 계산의 내림도, 어느 할당이 실패해도 끝내 한다.
TEST(TextureStreamer_ShrinkOfATimedCycleIsRetried) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 100; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator allocator(system);
        StreamerRig rig(nullptr, allocator);
        rig.Look(Front);
        // 보이는 동안에는 앞의 텍스처가 먼저 자리를 갖는다. 둘이 모두 바라는 만큼 갖기에는 한 mip이
        // 모자란다.
        StreamedTextureDesc important = rig.Describe(AssetOf(1), AllMips, TailMips);
        important.plan.highPriority = true;
        const StreamedTextureId hidden = rig.Add(important);
        rig.Use(AssetOf(1), 1.0, FullFactor);
        rig.Settle();
        const StreamedTextureId waiting = rig.Add(AssetOf(2), AllMips, TailMips);
        rig.Use(AssetOf(2), -1.0, FullFactor);
        rig.settings.poolBytes =
            important.plan.BytesFor(AllMips) + important.plan.BytesFor(AllMips - 1);
        rig.settings.marginBytes = 0;
        rig.Configure();
        rig.Look(Back);
        // 아직 숨은 것으로 치지 않는다. 그때까지 할 일은 모두 끝났다.
        rig.Tick(20);
        REQUIRE(rig.streamer.ResidentMips(hidden) == AllMips);
        REQUIRE(rig.streamer.ResidentMips(waiting) == AllMips - 1);
        // 올림이 끝나면 어차피 다시 계산하므로 올림은 막아 둔다.
        rig.mips.openError = ErrorCode::OutOfMemory;
        allocator.FailOnAttempt(attempt);
        rig.Tick(60);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        rig.mips.openError = ErrorCode::None;
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(hidden) == AllMips - 1);
        CHECK(rig.streamer.ResidentMips(waiting) == AllMips);
    }

    CHECK(finished);
}

// 절두체의 방향은 그대로이고 거리만 바뀌어도 다시 계산한다.
TEST(TextureStreamer_FrustumDistanceStartsACycle) {
    VisibilityRig rig;
    // 앞쪽 1 cm의 물체를 뺀다.
    rig.view.frustum = streaming::residency_test::LooksToward(Front, HiddenDistance);
    rig.Settle();
    CHECK(rig.Plan().visibleMips == TailMips);
    rig.Look(Front);
    rig.Settle();
    CHECK(rig.Plan().visibleMips == AllMips);
}

// 모든 mip이 필요한 사용자가 매 프레임 더 생겨도, 이미 그 요구를 본 계산으로 기다림이 끝난다.
TEST(TextureStreamer_MoreWholeUsesDoNotRestartTheWait) {
    for (const bool unmeasured : {false, true}) {
        VisibilityRig rig(TextureUseKind::FullMips);
        rig.streamer.SetMipBias(2);
        rig.input.viewpoints = {};
        const TextureUse whole = VisibilityRig::UseOf(TextureUseKind::FullMips);
        for (uint32 tick = 0; tick < 40; ++tick) {
            if (unmeasured) {
                REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(1)));
            } else {
                REQUIRE(rig.streamer.AddUser(OtherWorld, StreamerRig::At(1.0),
                                             Span<const TextureUse>(&whole, 1)));
            }

            rig.Tick();
            if (unmeasured) {
                rig.streamer.RemoveUnmeasuredUser(AssetOf(1));
            }
        }

        CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips - 2);
        CHECK(rig.streamer.SettlingTextures(MainWorld) == 0);
    }
}

// 매 프레임 새 판이 와도 올라온 것이 있으면 번호가 바뀐다. 그림자 캐시가 다시 그리게 된다.
TEST(TextureStreamer_NewVersionsEveryTickStillGetARevision) {
    // 계산을 몇 프레임 뒤에 거두면 그사이 계획에 들지 못하고 바뀐 판이 여럿이다.
    for (const uint32 framesPerUpdate : {1u, 3u}) {
        StreamerRig rig;
        rig.settings.framesPerUpdate = framesPerUpdate;
        rig.Configure();
        // 32 texel이면 mip 6개다. 새 판마다 이미 그만큼 있다.
        StreamedTextureId current = rig.Add(AssetOf(1), AllMips, TailMips);
        rig.Use(AssetOf(1), 1.0, 32.0f);
        for (uint32 tick = 0; tick < 20; ++tick) {
            StreamedTextureDesc next = rig.Describe(AssetOf(1), AllMips, 6);
            next.plan = streaming::residency_test::SquareTexture(AllMips, TailMips, 4);
            next.primary = false;
            const StreamedTextureId version = rig.Add(next);
            rig.streamer.MakePrimary(version);
            rig.streamer.Remove(current);
            current = version;
            rig.Tick();
        }

        CHECK(rig.streamer.SettledRevisionOf(AssetOf(1)) != 0);
    }
}

// 매 프레임 두 판을 번갈아 쓴다. 이미 시작한 계산이 본 판의 기다림은 새 판이 와도 끝난다.
TEST(TextureStreamer_AlternatingVersionsStillGetARevision) {
    StreamerRig rig;
    rig.Add(AssetOf(1), AllMips, TailMips);
    StreamedTextureId versions[2];
    for (StreamedTextureId& version : versions) {
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, 6);
        desc.plan = streaming::residency_test::SquareTexture(AllMips, TailMips, 4);
        desc.primary = false;
        version = rig.Add(desc);
    }

    // 두 판을 먼저 계획에 넣는다. 계획에 처음 들어가는 것도 변화라서, 쓰기 시작한 때와 계산이
    // 시작한 때의 번호가 달라진다. 여기서는 둘이 같은 때를 본다.
    rig.Settle();
    // 32 texel이면 mip 6개다. 두 판에는 이미 그만큼 있다.
    rig.Use(AssetOf(1), 1.0, 32.0f);
    for (uint32 tick = 0; tick < 20; ++tick) {
        rig.streamer.MakePrimary(versions[tick % 2]);
        rig.Tick();
    }

    CHECK(rig.streamer.SettledRevisionOf(AssetOf(1)) != 0);
}

// mip 구성이 다른 새 판은 옛 판의 결정을 따르지 않는다. 작은 옛 판이 요구한 만큼 있다고 기다림을
// 끝내면 새 판은 흐린 채 보인다.
TEST(TextureStreamer_NewVersionOfAnotherSizeWaitsForItsOwnPlan) {
    StreamerRig rig;
    constexpr uint32 SmallMips = TailMips + 1;
    const StreamedTextureId small = rig.Add(AssetOf(1), SmallMips, TailMips);
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, FullFactor);
    CHECK(!rig.streamer.IsUserSettled(user, {}));
    rig.Tick();

    StreamedTextureDesc next = rig.Describe(AssetOf(1), AllMips, SmallMips);
    next.plan = streaming::residency_test::SquareTexture(AllMips, TailMips, 4);
    next.primary = false;
    const StreamedTextureId version = rig.Add(next);
    rig.streamer.MakePrimary(version);
    rig.streamer.Remove(small);
    rig.Tick();
    CHECK(!rig.streamer.IsUserSettled(user, {}));
    CHECK(rig.streamer.SettlingTextures() == 1);
    rig.Settle();
    CHECK(rig.streamer.IsUserSettled(user, {}));
    CHECK(rig.streamer.ResidentMips(version) == AllMips);
}

// 시간만 지나 시작한 계산이 낸 전송을 메모리가 모자라 시작하지 못해도, 카메라가 다시 움직일 때까지
// 기다리지 않고 다시 한다.
TEST(TextureStreamer_TransferOfATimedCycleIsRetried) {
    VisibilityRig rig;
    rig.Settle();
    // 숨은 뒤에야 두 번째 텍스처의 자리가 난다. 앞의 것은 한 mip 내려간다.
    const StreamedTextureDesc whole = rig.Describe(AssetOf(9), AllMips, TailMips);
    rig.settings.poolBytes = whole.plan.mipBytes[9] * 2;
    rig.settings.marginBytes = 0;
    rig.Configure();
    const StreamedTextureId waiting = rig.Add(AssetOf(2), AllMips, TailMips);
    rig.Use(AssetOf(2), -1.0, FullFactor);
    rig.Look(Back);
    rig.mips.openError = ErrorCode::OutOfMemory;
    rig.Tick(80);
    CHECK(!rig.streamer.IsSettled());
    CHECK(rig.streamer.ResidentMips(waiting) == TailMips);
    rig.mips.openError = ErrorCode::None;
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(waiting) ==
          rig.streamer.FindResidency(waiting).Value().budgetedMips);
    CHECK(rig.streamer.ResidentMips(waiting) > TailMips);
}

// 위쪽 mip을 빼는 설정이면 그만큼에서 다 올라온 것이다. 모든 mip이 필요한 쓰임은 관찰 지점이 없어도
// 끝난다.
TEST(TextureStreamer_BiasedFullMipsUseSettlesWithoutAView) {
    VisibilityRig rig(TextureUseKind::FullMips);
    rig.streamer.SetMipBias(2);
    rig.input.viewpoints = {};
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 1);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips - 2);
    CHECK(rig.streamer.SettlingTextures() == 0 && rig.streamer.SettlingTextures(MainWorld) == 0);
}

// 자리를 모르는 사용자가 모든 mip을 요구해도 같다. 재는 쓰임만 있는 World도 함께 끝난다.
TEST(TextureStreamer_BiasedUnmeasuredUseSettlesWithoutAView) {
    VisibilityRig rig;
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(1)));
    rig.streamer.SetMipBias(2);
    rig.input.viewpoints = {};
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 2);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips - 2);
    CHECK(rig.streamer.SettlingTextures() == 0 && rig.streamer.SettlingTextures(MainWorld) == 0);
}

// 다른 World의 물체 때문에 모든 mip이 올라오면, 보는 view가 없는 World도 더 기다릴 것이 없다.
TEST(TextureStreamer_FullTextureSettlesWithoutAView) {
    VisibilityRig rig;
    rig.Use(AssetOf(1), 1.0, FullFactor, OtherWorld);
    rig.view.world = OtherWorld;
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 1);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(rig.texture) == AllMips);
    CHECK(rig.streamer.SettlingTextures(OtherWorld) == 0);
    CHECK(rig.streamer.SettlingTextures(MainWorld) == 0);
}
