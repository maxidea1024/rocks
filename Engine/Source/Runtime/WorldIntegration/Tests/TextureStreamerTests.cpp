#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Graphics/DeviceTypes.h>
#include <RenderData/TextureStreamingSettings.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::texture_streamer_test;

// 등록, 사용 기록, 고정 목표다. 되풀이와 worker, 메모리 부족은 TextureStreamerStressTests.cpp에
// 있다.

TEST(TextureStreamer_NearTexturesGrowAndFarOnesGiveWay) {
    StreamerRig rig;
    // 1024 텍스처 하나는 전부 올릴 수 있지만 둘은 안 되는 풀이다.
    rig.settings.poolBytes = 6 * Mebibyte;
    rig.settings.marginBytes = 0;
    rig.Configure();
    const StreamedTextureDesc firstDesc = rig.Describe(AssetOf(1), 11, 4);
    const StreamedTextureDesc secondDesc = rig.Describe(AssetOf(2), 11, 4);
    const StreamedTextureId first = rig.Add(firstDesc);
    const StreamedTextureId second = rig.Add(secondDesc);
    const TextureUserId firstUser = rig.Use(AssetOf(1), 1.0, 1024.0f);
    const TextureUserId secondUser = rig.Use(AssetOf(2), 64.0, 1024.0f);
    rig.Settle();
    // 1024 ÷ 64 = 16 texel이면 mip 5개다.
    CHECK(rig.streamer.ResidentMips(first) == 11);
    CHECK(rig.streamer.ResidentMips(second) == 5);
    CHECK(rig.DeviceMips(firstDesc.handle) == 11 && rig.DeviceMips(secondDesc.handle) == 5);

    REQUIRE(rig.streamer.MoveUser(firstUser, StreamerRig::At(64.0)));
    REQUIRE(rig.streamer.MoveUser(secondUser, StreamerRig::At(1.0)));
    CHECK(!rig.streamer.IsSettled());
    rig.Settle();
    const uint32 left = rig.streamer.ResidentMips(first);
    CHECK(left >= 5 && left < 11);
    CHECK(rig.streamer.ResidentMips(second) == 11);
    CHECK(rig.DeviceMips(firstDesc.handle) == left && rig.DeviceMips(secondDesc.handle) == 11);
}

TEST(TextureStreamer_ChangesReportWhatFinished) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 64.0f);
    uint32 changes = 0;
    for (uint32 tick = 0; tick < 10; ++tick) {
        rig.Tick();
        for (const StreamedTextureChange& change : rig.streamer.Changes()) {
            ++changes;
            CHECK(change.texture == texture && change.error == ErrorCode::None);
            CHECK(change.residentMips == 7);
        }
    }

    CHECK(changes == 1);
    // 8개 사슬에서 mip 1(64×64)부터 3(16×16)까지 읽는다.
    CHECK(rig.mips.lastAsset == AssetOf(1));
    CHECK(rig.mips.lastFirstMip == 1 && rig.mips.lastMipCount == 3);
}

TEST(TextureStreamer_CycleIsCollectedOnTheConfiguredTick) {
    StreamerRig rig;
    rig.settings.framesPerUpdate = 4;
    rig.Configure();
    rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    // 첫 Tick이 시작하고, 네 번째 뒤의 Tick이 거두어 전송을 시작한다.
    rig.Tick(4);
    CHECK(rig.mips.opened == 0);
    rig.Tick();
    CHECK(rig.mips.opened == 1);
}

// 기록이 10만 개면 한 Tick 늦게 거둔다. 게임 lane이 긴 계산을 기다리지 않게 한다.
TEST(TextureStreamer_ManyUsesAreCollectedLater) {
    constexpr uint32 UsesPerExtraTick = 100000;
    for (const uint32 useCount : {UsesPerExtraTick - 1, UsesPerExtraTick}) {
        StreamerRig rig;
        rig.settings.framesPerUpdate = 2;
        rig.Configure();
        rig.Add(AssetOf(1), 8, 4);
        const TextureUse use{.texture = AssetOf(1), .texelFactor = 128.0f};
        for (uint32 index = 0; index < useCount; ++index) {
            REQUIRE(rig.streamer.AddUser(MainWorld, StreamerRig::At(1.0),
                                         Span<const TextureUse>(&use, 1)));
        }

        const uint32 ticks = useCount < UsesPerExtraTick ? 2 : 3;
        rig.Tick(ticks);
        CHECK(rig.mips.opened == 0);
        rig.Tick();
        CHECK(rig.mips.opened == 1);
    }
}

TEST(TextureStreamer_UsesMayArriveBeforeTheTexture) {
    StreamerRig rig;
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.Settle();
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
    CHECK(rig.streamer.Stats().plan.useCount == 1);
}

TEST(TextureStreamer_UsesSurviveRegisteringAgain) {
    StreamerRig rig;
    StreamedTextureId texture = rig.Add(AssetOf(1));
    const TextureUserId user = rig.Use(AssetOf(1), 2.0, 128.0f);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 7);
    rig.streamer.Remove(texture);
    CHECK(rig.streamer.ResidentMips(texture) == 0);
    rig.Settle();
    CHECK(rig.streamer.Stats().textures == 0 && rig.streamer.Stats().uses == 1);
    texture = rig.Add(AssetOf(1));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 7);

    // 지우고 같은 Tick 안에 다시 등록해도 같다.
    rig.streamer.Remove(texture);
    texture = rig.Add(AssetOf(1));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 7);
    CHECK(rig.streamer.Stats().plan.textureCount == 1 && rig.streamer.Stats().plan.useCount == 1);
    rig.streamer.RemoveUser(user);
    rig.Settle();
    CHECK(rig.streamer.Stats().users == 0 && rig.streamer.Stats().uses == 0);
}

TEST(TextureStreamer_SetUsesReplacesTheList) {
    StreamerRig rig;
    const StreamedTextureId first = rig.Add(AssetOf(1));
    const StreamedTextureId second = rig.Add(AssetOf(2));
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 64.0f);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(first) == 7);
    const TextureUse uses[] = {{.texture = AssetOf(2), .texelFactor = 32.0f},
                               {.texture = AssetOf(2), .texelFactor = 256.0f},
                               {.texture = AssetOf(3), .texelFactor = 8.0f}};
    REQUIRE(rig.streamer.SetUses(user, uses));
    rig.Settle();
    // 같은 텍스처는 가장 큰 요구가 듣는다.
    auto residency = rig.streamer.FindResidency(second);
    REQUIRE(residency);
    CHECK(residency.Value().idealMips == 9);
    CHECK(rig.streamer.Stats().uses == 3 && rig.streamer.Stats().plan.useCount == 2);

    // 틀린 목록은 전의 것을 그대로 둔다.
    const TextureUse wrong{.texture = AssetOf(1), .texelFactor = 0.0f};
    CHECK(rig.streamer.SetUses(user, Span<const TextureUse>(&wrong, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.streamer.Stats().uses == 3);
    REQUIRE(rig.streamer.SetUses(user, {}));
    rig.Settle();
    CHECK(rig.streamer.Stats().uses == 0 && rig.streamer.Stats().plan.useCount == 0);
}

// 상태 목록은 등록마다 하나다. 고정 목표인 것에는 계획의 값이 없다.
TEST(TextureStreamer_StatesListEveryTexture) {
    StreamerRig rig;
    const StreamedTextureId planned = rig.Add(AssetOf(1));
    const StreamedTextureId fixed = rig.Add(AssetOf(2));
    (void)rig.Use(AssetOf(1), 2.0, 128.0f);
    rig.streamer.SetFixedMips(fixed, 9);
    rig.Settle();
    Array<StreamedTextureState> states(rig.transfer.allocator);
    REQUIRE(states.TryPushBack(StreamedTextureState{}));
    REQUIRE(rig.streamer.AppendStates(states));
    REQUIRE(states.Size() == 3);
    const bool isFirst = states[1].asset == AssetOf(1);
    const StreamedTextureState& one = states[isFirst ? 1 : 2];
    const StreamedTextureState& two = states[isFirst ? 2 : 1];
    CHECK(one.asset == AssetOf(1) && one.mipCount == 11 && one.fixedMips == 0);
    CHECK(one.residentMips == rig.streamer.ResidentMips(planned) && one.residentMips == 7);
    CHECK(one.idealMips == 7 && one.budgetedMips == 7);
    CHECK(two.asset == AssetOf(2) && two.fixedMips == 9 && two.residentMips == 9);
    CHECK(two.idealMips == 0 && two.budgetedMips == 0);
    CHECK(two.residentBytes > one.residentBytes && one.residentBytes != 0);

    // 방금 고정한 것은 아직 계획에 있어도 계획의 수를 싣지 않는다.
    rig.streamer.SetFixedMips(planned, 9);
    states.Clear();
    REQUIRE(rig.streamer.AppendStates(states));
    for (const StreamedTextureState& state : states) {
        CHECK(state.fixedMips == 9 && state.idealMips == 0 && state.budgetedMips == 0);
    }

    // 끄면 모두 고정 목표다.
    rig.streamer.SetEnabled(false);
    rig.Settle();
    states.Clear();
    REQUIRE(rig.streamer.AppendStates(states));
    REQUIRE(states.Size() == 2);
    CHECK(states[0].fixedMips == 11 && states[1].fixedMips == 11);
    CHECK(states[0].residentMips == 11 && states[1].residentMips == 11);
    CHECK(states[0].budgetedMips == 0 && states[1].budgetedMips == 0);

    // 자리를 잡지 못하면 목록은 그대로다.
    test::NFailAllocator failing(rig.transfer.allocator);
    Array<StreamedTextureState> none(failing);
    failing.FailOnAttempt(1);
    CHECK(rig.streamer.AppendStates(none).Error() == ErrorCode::OutOfMemory && none.IsEmpty());

    // 이미 있던 것까지 셀 자리가 필요하다.
    failing.DisableFailure();
    REQUIRE(none.TryReserve(2));
    REQUIRE(none.TryPushBack(StreamedTextureState{}));
    failing.FailOnAttempt(1);
    CHECK(rig.streamer.AppendStates(none).Error() == ErrorCode::OutOfMemory && none.Size() == 1);
}

// 계산하는 동안의 변경은 다음 계산이 본다. 지운 것의 요청은 버린다.
TEST(TextureStreamer_ChangesDuringACycleAreKept) {
    StreamerRig rig;
    rig.settings.framesPerUpdate = 3;
    rig.Configure();
    const StreamedTextureId removed = rig.Add(AssetOf(1));
    const TextureUserId removedUser = rig.Use(AssetOf(1), 1.0, 1024.0f);
    const TextureUserId moved = rig.Use(AssetOf(2), 512.0, 1024.0f);
    rig.Tick();
    // 계산이 도는 중이다.
    const StreamedTextureId late = rig.Add(AssetOf(2));
    rig.streamer.Remove(removed);
    rig.streamer.RemoveUser(removedUser);
    REQUIRE(rig.streamer.MoveUser(moved, StreamerRig::At(1.0)));
    rig.Tick(3);
    CHECK(rig.mips.opened == 0);
    rig.Settle();
    CHECK(rig.mips.opened == 1);
    CHECK(rig.streamer.ResidentMips(late) == 11);
    CHECK(rig.streamer.Stats().plan.textureCount == 1 && rig.streamer.Stats().plan.useCount == 1);
}

// 읽는 중에 지우고 handle을 회수한다. 옛 결과는 같은 자리에 온 새 등록에 듣지 않는다.
TEST(TextureStreamer_RemoveWhileReadingDropsTheResult) {
    for (const bool sourceCancels : {true, false}) {
        StreamerRig rig;
        rig.mips.source.immediate = false;
        rig.mips.source.cancelCompletes = sourceCancels;
        const StreamedTextureId old = rig.Add(AssetOf(1), 8, 4);
        rig.Use(AssetOf(1), 1.0, 128.0f);
        rig.Tick(2);
        REQUIRE(rig.mips.opened == 1);
        rig.streamer.Remove(old);
        const StreamedTextureId next = rig.Add(AssetOf(1), 8, 5);
        CHECK(next.slot.index == old.slot.index);
        rig.mips.source.CompleteAll();
        rig.Tick();
        CHECK(rig.streamer.Changes().IsEmpty());
        CHECK(rig.streamer.ResidentMips(next) == 5);
        rig.mips.source.immediate = true;
        rig.mips.source.CompleteAll();
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(next) == 8);
    }
}

// 새 판을 옆에서 채운 뒤 바꾼다. 사용 기록은 새 판으로 옮겨 간다.
TEST(TextureStreamer_NewVersionTakesTheUses) {
    StreamerRig rig;
    const StreamedTextureId current = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(current) == 8);

    StreamedTextureDesc desc = rig.Describe(AssetOf(1), 10, 3);
    CHECK(rig.streamer.Add(desc).Error() == ErrorCode::AlreadyExists);
    desc.primary = false;
    desc.fixedMips = 8;
    const StreamedTextureId next = rig.Add(desc);
    CHECK(!rig.streamer.HasReachedFixedMips(next));
    rig.Settle();
    CHECK(rig.streamer.HasReachedFixedMips(next) && !rig.streamer.HasFixedFailed(next));
    CHECK(rig.streamer.ResidentMips(next) == 8);
    CHECK(rig.streamer.Stats().plan.textureCount == 1);

    rig.streamer.MakePrimary(next);
    rig.streamer.SetFixedMips(next, 0);
    rig.streamer.Remove(current);
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(1)));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(next) == 10);
    CHECK(rig.streamer.Stats().plan.textureCount == 1 && rig.streamer.Stats().plan.useCount == 1);
}

TEST(TextureStreamer_UnmeasuredUserNeedsEveryMip) {
    StreamerRig rig;
    rig.input.viewpoints = {};
    // 등록보다 먼저 온 사용자도 센다.
    REQUIRE(rig.streamer.AddUnmeasuredUser(AssetOf(1)));
    const StreamedTextureId first = rig.Add(AssetOf(1));
    const StreamedTextureId second = rig.Add(AssetOf(2));
    // 거리가 멀어 보통이면 mip을 올리지 않는다. 재지 않는 기록 하나가 모두 올린다.
    const TextureUse uses[] = {{.texture = AssetOf(2), .texelFactor = 1.0f},
                               {.texture = AssetOf(2), .kind = TextureUseKind::FullMips}};
    auto user = rig.streamer.AddUser(MainWorld, StreamerRig::At(1000.0), uses);
    REQUIRE(user);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(first) == 11 && rig.streamer.ResidentMips(second) == 11);

    // 사용자가 모두 떠나면 강제 상주도 풀린다.
    rig.streamer.RemoveUnmeasuredUser(AssetOf(1));
    rig.streamer.RemoveUnmeasuredUser(AssetOf(1));
    rig.streamer.RemoveUser(user.Value());
    rig.input.viewpoints = Span<const streaming::StreamingViewpoint>(&rig.view, 1);
    rig.Use(AssetOf(1), 1.0, 64.0f);
    rig.Use(AssetOf(2), 1.0, 64.0f);
    rig.Settle();
    for (const StreamedTextureId texture : {first, second}) {
        auto residency = rig.streamer.FindResidency(texture);
        REQUIRE(residency);
        CHECK(residency.Value().idealMips == 7);
    }
}

// ---- 고정 목표 ----

TEST(TextureStreamer_FixedTargetGrowsAndReturnsToThePlan) {
    StreamerRig rig;
    const StreamedTextureDesc desc = rig.Describe(AssetOf(1), 11, 4);
    const StreamedTextureId texture = rig.Add(desc);
    rig.Use(AssetOf(1), 1.0, 32.0f);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 6);
    CHECK(rig.streamer.FindResidency(texture));

    // 기다리는 쪽이 있으므로 계획의 올림보다 먼저 읽는다.
    rig.mips.source.lastPriority = render::RenderStreamPriority::Low;
    rig.streamer.SetFixedMips(texture, 9);
    CHECK(!rig.streamer.HasReachedFixedMips(texture));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9);
    CHECK(rig.streamer.HasReachedFixedMips(texture));
    CHECK(rig.mips.source.lastPriority == render::RenderStreamPriority::Normal);
    CHECK(rig.streamer.FindResidency(texture).Error() == ErrorCode::NotFound);
    CHECK(rig.streamer.Stats().fixedBytes == desc.plan.BytesFor(9));

    // 이미 더 많이 상주하면 내리지 않는다. 전체보다 큰 값은 전체다.
    rig.streamer.SetFixedMips(texture, 5);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9 && rig.streamer.HasReachedFixedMips(texture));
    rig.streamer.SetFixedMips(texture, 100);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11 && rig.streamer.HasReachedFixedMips(texture));

    // 계획으로 돌아가면 예산이 정한다.
    rig.settings.poolBytes = 1 * Mebibyte;
    rig.settings.marginBytes = 0;
    rig.Configure();
    rig.streamer.SetFixedMips(texture, 0);
    CHECK(!rig.streamer.HasReachedFixedMips(texture));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) >= 6 && rig.streamer.ResidentMips(texture) < 10);
    CHECK(rig.DeviceMips(desc.handle) == rig.streamer.ResidentMips(texture));
}

TEST(TextureStreamer_TurningOffLoadsEverything) {
    StreamerRig rig;
    StreamedTextureId textures[5];
    for (uint32 index = 0; index < 5; ++index) {
        textures[index] = rig.Add(AssetOf(index + 1), 9, 3);
        rig.Use(AssetOf(index + 1), 1.0, 8.0f);
    }

    rig.Settle();
    CHECK(rig.streamer.ResidentMips(textures[4]) == 4);
    rig.streamer.SetEnabled(false);
    CHECK(!rig.streamer.IsSettled());
    rig.Settle();
    for (const StreamedTextureId texture : textures) {
        CHECK(rig.streamer.ResidentMips(texture) == 9);
        CHECK(rig.streamer.HasReachedFixedMips(texture));
    }

    CHECK(rig.streamer.Stats().plannedTextures == 0);
    CHECK(rig.streamer.Stats().plan.textureCount == 0);
    rig.streamer.SetEnabled(true);
    rig.Settle();
    CHECK(rig.streamer.Stats().plannedTextures == 5);
    CHECK(rig.streamer.Stats().plan.useCount == 5);
}

// 고정 전송은 옛 텍스처가 새것과 함께 있는 만큼만 임시 상한에 센다. 상한보다 큰 것은 혼자 나간다.
TEST(TextureStreamer_FixedTransfersStayUnderTheTemporaryLimit) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    // 상주하는 8개 사슬은 87,380바이트다. 둘은 들어가고 셋은 넘는다.
    rig.settings.temporaryBytes = 200'000;
    rig.Configure();
    const StreamedTextureId large = rig.Add(AssetOf(100), 11, 10);
    StreamedTextureId small[4];
    for (uint32 index = 0; index < 4; ++index) {
        small[index] = rig.Add(AssetOf(index + 1), 9, 8);
        rig.streamer.SetFixedMips(small[index], 9);
    }

    rig.streamer.SetFixedMips(large, 11);
    uint32 peak = 0;
    uint32 largeStarts = 0;
    for (uint32 tick = 0; tick < 40 && !rig.streamer.IsSettled(); ++tick) {
        rig.Tick();
        const streaming::MipTransferStats stats = rig.streamer.Stats().transfers;
        peak = stats.active > peak ? static_cast<uint32>(stats.active) : peak;
        if (rig.mips.lastAsset == AssetOf(100) && stats.reading != 0) {
            ++largeStarts;
            CHECK(stats.active == 1);
        }

        rig.mips.source.CompleteAll();
    }

    CHECK(peak == 2);
    CHECK(largeStarts == 1);
    CHECK(rig.streamer.ResidentMips(large) == 11);
    for (const StreamedTextureId texture : small) {
        CHECK(rig.streamer.ResidentMips(texture) == 9);
    }
}

// 꼬리만 있는 텍스처를 전체로 올리는 일은 상한에 막히지 않는다. 새 텍스처는 어차피 남으므로 잠깐 더
// 쓰는 메모리가 거의 없다. 레벨을 읽을 때 텍스처가 몇 개씩만 올라오지 않게 한다.
TEST(TextureStreamer_FixedTransfersFromTheTailStartTogether) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    rig.settings.temporaryBytes = 1'000;
    rig.Configure();
    for (uint32 index = 0; index < 8; ++index) {
        rig.streamer.SetFixedMips(rig.Add(AssetOf(index + 1), 9, 3), 9);
    }

    rig.Tick();
    CHECK(rig.streamer.Stats().transfers.active == 8);
    rig.mips.source.CompleteAll();
    rig.Settle();
    CHECK(rig.streamer.Stats().fixedWaiting == 0);
}

// 새 mip들이 staging 예산보다 크면 들어가는 만큼 나눠 올린다.
TEST(TextureStreamer_LargeTexturesGrowInSteps) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    StreamedTextureDesc desc = rig.Describe(AssetOf(1), 14, 5);
    desc.fixedMips = 14;
    const StreamedTextureId texture = rig.Add(desc);
    // 가장 큰 mip(8192×8192, 256 MiB)이 staging 예산 전부다. 나머지를 먼저 올린다.
    rig.Tick();
    CHECK(rig.mips.opened == 1 && rig.mips.source.pending.Size() == 8);
    // 만들기로 한 크기도 줄인 mip 수의 것이다.
    CHECK(rig.streamer.Stats().transfers.promisedBytes == desc.plan.BytesFor(13));
    rig.mips.source.CompleteAll();
    rig.Tick();
    CHECK(rig.streamer.ResidentMips(texture) == 13);
    CHECK(!rig.streamer.HasReachedFixedMips(texture) && !rig.streamer.HasFixedFailed(texture));
    // 앞 전송의 staging을 장치가 되찾은 다음 Tick에 마지막 mip을 읽는다.
    rig.Tick();
    REQUIRE(rig.mips.source.pending.Size() == 1);
    CHECK(rig.mips.source.pending[0]->part == 0);
}

// 다른 쪽이 staging을 쥐고 있으면 기다렸다 다시 한다. 실패로 적지 않는다.
TEST(TextureStreamer_FullStagingIsTriedAgain) {
    StreamerRig rig;
    const StreamedTextureId planned = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    auto held = rig.transfer.device.AcquireStaging(graphics::DefaultStagingBudgetBytes);
    REQUIRE(held);
    const StreamedTextureId fixed = rig.Add(AssetOf(2), 11, 4);
    rig.streamer.SetFixedMips(fixed, 11);
    rig.Tick(6);
    CHECK(rig.streamer.ResidentMips(planned) == 4 && rig.streamer.ResidentMips(fixed) == 4);
    CHECK(!rig.streamer.IsSettled() && !rig.streamer.HasFixedFailed(fixed));
    rig.transfer.device.ReleaseStaging(held.Value().handle);
    rig.transfer.device.ReclaimCompleted();
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(planned) == 11 && rig.streamer.ResidentMips(fixed) == 11);
}

// 큰 고정 전송이 staging을 기다리는 동안에는 들어갈 자리가 있는 작은 올림도 시작하지 않는다. 작은
// 것이 자리를 계속 나눠 가지면 큰 것은 끝내 시작하지 못한다.
TEST(TextureStreamer_PlannedGrowthWaitsForAStarvedFixedTransfer) {
    constexpr uint64 Room = 1024 * 1024;
    for (const bool starved : {false, true}) {
        StreamerRig rig;
        const StreamedTextureId planned = rig.Add(AssetOf(1), 9, 4);
        rig.Use(AssetOf(1), 1.0, 256.0f);
        auto held = rig.transfer.device.AcquireStaging(graphics::DefaultStagingBudgetBytes - Room);
        REQUIRE(held);
        const StreamedTextureId fixed = rig.Add(AssetOf(2), 11, 4);
        rig.streamer.SetFixedMips(fixed, starved ? 11 : 0);
        rig.Tick(6);
        CHECK(rig.streamer.ResidentMips(fixed) == 4);
        // 큰 것이 없으면 그 자리에서 다 올라온다.
        CHECK(rig.streamer.ResidentMips(planned) == (starved ? 4u : 9u));
        rig.transfer.device.ReleaseStaging(held.Value().handle);
        rig.transfer.device.ReclaimCompleted();
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(planned) == 9);
        CHECK(rig.streamer.ResidentMips(fixed) == (starved ? 11u : 4u));
    }
}

// 화면에서 많이 모자란 텍스처는 다른 읽기와 나란히, 조금 모자란 것은 그 뒤에 읽는다.
TEST(TextureStreamer_PlannedReadsFollowTheirUrgency) {
    using Priority = render::RenderStreamPriority;
    for (const bool urgent : {false, true}) {
        StreamerRig rig;
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), 11, urgent ? 4 : 10);
        desc.plan = streaming::residency_test::SquareTexture(11, 4, 4);
        rig.Add(desc);
        rig.Use(AssetOf(1), 1.0, 1024.0f);
        rig.mips.source.lastPriority = urgent ? Priority::Low : Priority::Normal;
        for (uint32 tick = 0; tick < 20 && rig.mips.opened == 0; ++tick) {
            rig.Tick();
        }

        CHECK(rig.mips.opened == 1);
        CHECK(rig.mips.source.lastPriority == (urgent ? Priority::Normal : Priority::Low));
    }

    // 고정 목표는 mip 하나가 모자라도 급하다.
    StreamerRig fixed;
    StreamedTextureDesc desc = fixed.Describe(AssetOf(1), 11, 10);
    desc.plan = streaming::residency_test::SquareTexture(11, 4, 4);
    desc.fixedMips = 11;
    fixed.Add(desc);
    fixed.mips.source.lastPriority = Priority::Low;
    fixed.Tick(2);
    CHECK(fixed.mips.opened == 1 && fixed.mips.source.lastPriority == Priority::Normal);
}

// ---- 실패 ----

TEST(TextureStreamer_FailedTransfersAreNotRepeated) {
    StreamerRig rig;
    const StreamedTextureId planned = rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    const StreamedTextureId fixed = rig.Add(AssetOf(2), 8, 4);
    rig.streamer.SetFixedMips(fixed, 8);
    // mip 0만 읽지 못한다. 계획은 그보다 작은 데까지 올리고, 고정 목표는 멈춘다.
    rig.mips.source.failPart = 0;
    bool plannedFailed = false;
    bool fixedFailed = false;
    for (uint32 tick = 0; tick < 20; ++tick) {
        rig.Tick();
        for (const StreamedTextureChange& change : rig.streamer.Changes()) {
            plannedFailed |= change.texture == planned && change.error == ErrorCode::NotFound;
            fixedFailed |= change.texture == fixed && change.error == ErrorCode::NotFound;
        }
    }

    CHECK(plannedFailed && fixedFailed);
    CHECK(rig.streamer.IsSettled());
    CHECK(rig.streamer.ResidentMips(planned) == 7);
    CHECK(rig.streamer.ResidentMips(fixed) == 4);
    CHECK(rig.streamer.HasFixedFailed(fixed) && !rig.streamer.HasReachedFixedMips(fixed));
    CHECK(rig.streamer.Stats().fixedFailed == 1 && rig.streamer.Stats().fixedWaiting == 0);
    const uint32 opened = rig.mips.opened;
    rig.Tick(20);
    CHECK(rig.mips.opened == opened);

    rig.mips.source.failPart = ~0u;
    rig.streamer.ClearFailures();
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(planned) == 8 && rig.streamer.ResidentMips(fixed) == 8);
    CHECK(!rig.streamer.HasFixedFailed(fixed));
}

// 다시 시도해 성공한 뒤에는 전의 실패가 계획의 내림을 막지 않는다.
TEST(TextureStreamer_SuccessForgetsTheEarlierFailure) {
    StreamerRig rig;
    rig.settings.poolBytes = 1 * Mebibyte;
    rig.settings.marginBytes = 0;
    rig.Configure();
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.streamer.SetFixedMips(texture, 9);
    rig.mips.source.failPart = 2;
    rig.Settle();
    CHECK(rig.streamer.HasFixedFailed(texture) && rig.streamer.ResidentMips(texture) == 4);

    rig.mips.source.failPart = ~0u;
    rig.streamer.SetFixedMips(texture, 11);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
    // 예산(1 MiB)에는 mip 9개까지 들어간다. 9개로 내리는 전송은 실패한 적이 없다.
    rig.streamer.SetFixedMips(texture, 0);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9);
}

// 고정 목표보다 큰 mip을 읽던 전송이 실패해도 고정 목표까지는 올린다.
TEST(TextureStreamer_LargerFailedTransferDoesNotStopASmallerTarget) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    rig.streamer.SetFixedMips(texture, 11);
    rig.Tick();
    REQUIRE(rig.mips.source.pending.Size() == 7);
    rig.streamer.SetFixedMips(texture, 8);
    rig.mips.source.Complete(ErrorCode::CorruptData);
    rig.mips.source.CompleteAll();
    rig.Tick();
    CHECK(!rig.streamer.HasFixedFailed(texture) && !rig.streamer.IsSettled());
    REQUIRE(rig.streamer.Changes().Size() == 1);
    const StreamedTextureChange& change = rig.streamer.Changes()[0];
    CHECK(change.error == ErrorCode::CorruptData && change.residentMips == 4);
    CHECK(change.texture == texture && change.asset == AssetOf(1) && !change.handle.IsNull());
    rig.mips.source.immediate = true;
    rig.mips.source.CompleteAll();
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 8 && rig.streamer.HasReachedFixedMips(texture));
}

// 올리거나 내리는 전송이 lane에 있을 때 고정 목표를 준다. 내림은 취소되거나 끝난 뒤 다시 오른다.
TEST(TextureStreamer_FixedTargetDuringATransfer) {
    for (const render::RenderLaneMode mode : streaming::transfer_test::BothModes) {
        StreamerRig rig(nullptr, mode);
        const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
        const TextureUserId user = rig.Use(AssetOf(1), 1.0, 1024.0f);
        rig.Settle();
        REQUIRE(rig.streamer.ResidentMips(texture) == 11);
        rig.settings.poolBytes = 1 * Mebibyte;
        rig.settings.marginBytes = 0;
        rig.Configure();
        REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(64.0)));
        // 내림이 시작될 때까지 돈다.
        for (uint32 tick = 0; tick < 20 && rig.streamer.Stats().transfers.active == 0; ++tick) {
            rig.streamer.Tick(rig.input);
        }

        REQUIRE(rig.streamer.Stats().transfers.active == 1);
        rig.streamer.SetFixedMips(texture, 11);
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == 11);

        // 읽는 중의 올림이 새 고정 목표를 넘어도 끝까지 간다.
        rig.mips.source.immediate = false;
        const StreamedTextureId growing = rig.Add(AssetOf(2), 9, 3);
        rig.streamer.SetFixedMips(growing, 9);
        rig.Tick();
        rig.streamer.SetFixedMips(growing, 5);
        CHECK(!rig.streamer.HasReachedFixedMips(growing));
        rig.mips.source.CompleteAll();
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(growing) == 9);
    }
}

// lane 스레드가 전송을 쥐고 있는 동안 등록을 지우고 handle을 회수한다. 끝내기도 그것을 기다린다.
TEST(TextureStreamer_LaneThreadHoldsTheTransfer) {
    for (const bool shutdown : {false, true}) {
        StreamerRig rig(nullptr, render::RenderLaneMode::Thread);
        platform::ManualResetEvent entered;
        platform::ManualResetEvent open;
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), 9, 3);
        desc.fixedMips = 9;
        const StreamedTextureId texture = rig.Add(desc);
        streaming::transfer_test::LaneGate gate{&entered, &open};
        REQUIRE(rig.transfer.lane.PostResource(Move(gate),
                                               &streaming::transfer_test::TransferRig::WaitOnLane));
        REQUIRE(entered.Wait() == platform::WaitResult::Signaled);
        // 읽기는 바로 끝나므로 둘째 Tick이 lane에 넘긴다. lane은 아직 막혀 있다.
        rig.streamer.Tick(rig.input);
        rig.streamer.Tick(rig.input);
        CHECK(rig.streamer.Stats().transfers.active == 1);
        CHECK(rig.streamer.ResidentMips(texture) == 3);
        if (shutdown) {
            open.Signal();
            rig.streamer.Shutdown();
            CHECK(rig.mips.source.releases == 1);
        } else {
            rig.streamer.Remove(texture);
            REQUIRE(rig.transfer.lane.Retire(desc.handle));
            open.Signal();
            rig.Settle();
            CHECK(rig.streamer.Changes().IsEmpty() && rig.streamer.Stats().textures == 0);
            CHECK(rig.mips.source.releases == 1);
        }
    }
}

// 비스트리밍 바이트는 풀에서 빠진다.
TEST(TextureStreamer_NonStreamingBytesShrinkThePool) {
    StreamerRig rig;
    rig.settings.poolBytes = 8 * Mebibyte;
    rig.settings.marginBytes = 0;
    // 늘어난 예산은 임시 상한보다 많이 늘었을 때만 쓴다(4.10절). 여기서는 바로 쓰게 한다.
    rig.settings.temporaryBytes = 1;
    rig.Configure();
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
    rig.input.nonStreamingBytes = 7 * Mebibyte;
    rig.Tick();
    CHECK(!rig.streamer.IsSettled());
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9);
    // 고정 목표인 등록의 바이트도 빠진다.
    rig.input.nonStreamingBytes = 0;
    StreamedTextureDesc desc = rig.Describe(AssetOf(2), 11, 4);
    desc.fixedMips = 11;
    rig.Add(desc);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 10);
}

// 고정 목표를 풀면 그 바이트가 바로 예산에 돌아온다. 풀보다 큰 임시 상한(기본값)에서도 기다리지
// 않는다.
TEST(TextureStreamer_ReleasedFixedTargetReturnsItsBytes) {
    StreamerRig rig;
    rig.settings.poolBytes = 8 * Mebibyte;
    rig.settings.marginBytes = 0;
    REQUIRE(rig.settings.temporaryBytes > rig.settings.poolBytes);
    rig.Configure();
    const StreamedTextureId planned = rig.Add(AssetOf(1), 11, 4);
    const StreamedTextureId fixed = rig.Add(AssetOf(2), 11, 4);
    rig.streamer.SetFixedMips(fixed, 11);
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(planned) == 10 && rig.streamer.ResidentMips(fixed) == 11);
    rig.streamer.SetFixedMips(fixed, 0);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(planned) == 11 && rig.streamer.ResidentMips(fixed) < 11);
}

TEST(TextureStreamer_SourcesThatCannotOpenFail) {
    StreamerRig rig;
    rig.mips.openError = ErrorCode::NotFound;
    const StreamedTextureId planned = rig.Add(AssetOf(1), 8, 4);
    rig.Use(AssetOf(1), 1.0, 128.0f);
    const StreamedTextureId fixed = rig.Add(AssetOf(2), 8, 4);
    rig.streamer.SetFixedMips(fixed, 8);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(planned) == 4 && rig.streamer.ResidentMips(fixed) == 4);
    CHECK(rig.streamer.HasFixedFailed(fixed));
    const uint32 attempts = rig.mips.attempts;
    rig.Tick(10);
    CHECK(rig.mips.attempts == attempts);

    // 목표를 다시 주면 한 번 더 해 본다.
    rig.mips.openError = ErrorCode::None;
    rig.streamer.SetFixedMips(fixed, 8);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(fixed) == 8 && rig.streamer.ResidentMips(planned) == 4);
}

// 읽을 소스를 여는 메모리가 모자란 것은 실패로 적지 않고 다시 한다.
TEST(TextureStreamer_OpeningWithoutMemoryIsTriedAgain) {
    StreamerRig rig;
    rig.mips.openError = ErrorCode::OutOfMemory;
    const StreamedTextureId fixed = rig.Add(AssetOf(1), 8, 4);
    rig.streamer.SetFixedMips(fixed, 8);
    rig.Tick(4);
    CHECK(rig.mips.attempts == 4);
    CHECK(rig.streamer.ResidentMips(fixed) == 4 && !rig.streamer.HasFixedFailed(fixed));
    rig.mips.openError = ErrorCode::None;
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(fixed) == 8);
}

// 전송이 메모리 부족으로 끝나면 실패로 적지 않고, 30 Tick 쉬었다가 다시 한다. 쉬는 동안에도 내리는
// 전송은 나간다. 메모리는 그렇게 돌아온다.
TEST(TextureStreamer_RestsAfterATransferRunsOutOfMemory) {
    for (const bool fixed : {true, false}) {
        StreamerRig rig;
        const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
        const StreamedTextureId whole = rig.AddWhole(AssetOf(2), 8, 4);
        if (fixed) {
            rig.streamer.SetFixedMips(texture, 8);
        } else {
            rig.Use(AssetOf(1), 1.0, 128.0f);
        }

        rig.mips.source.failPart = 0;
        rig.mips.source.failError = ErrorCode::OutOfMemory;
        for (uint32 tick = 0; tick < 20 && rig.streamer.Stats().transfers.failed == 0; ++tick) {
            rig.Tick();
        }

        REQUIRE(rig.streamer.Stats().transfers.failed == 1);
        CHECK(rig.streamer.Changes().IsEmpty() && rig.streamer.ResidentMips(texture) == 4);
        CHECK(!rig.streamer.HasFixedFailed(texture) && !rig.streamer.IsSettled());
        const uint32 opened = rig.mips.opened;
        if (fixed) {
            // 예산을 없애 사용자가 없는 텍스처를 내리게 한다.
            rig.settings.poolBytes = 1;
            rig.Configure();
        }

        rig.Tick(29);
        CHECK(rig.mips.opened == opened);
        CHECK(rig.streamer.ResidentMips(whole) == (fixed ? 4 : 8));
        // 계획의 올림은 계산이 끝나는 Tick에 나가므로 조금 늦을 수 있다.
        rig.Tick(fixed ? 1 : 4);
        CHECK(rig.mips.opened == opened + 1);

        rig.mips.source.failPart = ~0u;
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == 8);
        CHECK(!rig.streamer.HasFixedFailed(texture));
    }
}

// 비디오 메모리가 모자란 것은 그 크기의 실패다. 되풀이하지 않는다.
TEST(TextureStreamer_DeviceOutOfMemoryIsNotRepeated) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    rig.streamer.SetFixedMips(texture, 8);
    rig.transfer.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    rig.Settle();
    CHECK(rig.streamer.HasFixedFailed(texture) && rig.streamer.ResidentMips(texture) == 4);
    const uint32 opened = rig.mips.opened;
    rig.Tick(40);
    CHECK(rig.mips.opened == opened);
    rig.transfer.device.SetCreateTextureError(ErrorCode::None);
}

// 내리는 전송이 도는 동안에는 상주 mip 수보다 남을 mip 수가 적다. 고정 목표에 닿았는지는 남을
// mip으로 판단한다.
TEST(TextureStreamer_KeptMipsLookAheadOfAShrink) {
    StreamerRig rig;
    rig.settings.poolBytes = 1;
    rig.Configure();
    const StreamedTextureId texture = rig.AddWhole(AssetOf(1), 8, 4);
    CHECK(rig.streamer.KeptMips(texture) == 8 && rig.streamer.KeptMips({}) == 0);
    bool shrinking = false;
    for (uint32 tick = 0; tick < 20 && !shrinking; ++tick) {
        rig.Tick();
        shrinking = rig.streamer.KeptMips(texture) < rig.streamer.ResidentMips(texture);
    }

    REQUIRE(shrinking);
    CHECK(rig.streamer.KeptMips(texture) == 4 && rig.streamer.ResidentMips(texture) == 8);
    // 지금 목표를 주어도 아직 닿은 것이 아니다. 내린 뒤 다시 올린다.
    rig.streamer.SetFixedMips(texture, 8);
    CHECK(!rig.streamer.HasReachedFixedMips(texture) && !rig.streamer.IsSettled());
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 8 && rig.streamer.KeptMips(texture) == 8);
    CHECK(rig.streamer.HasReachedFixedMips(texture));
}

// ---- 선택 mip ----

// 고정 목표도 필수 mip을 다 올린 다음에 선택 mip을 올린다. 파일이 다르다.
TEST(TextureStreamer_OptionalMipsFollowTheRequiredOnes) {
    for (const bool available : {true, false}) {
        StreamerRig rig;
        rig.mips.source.immediate = false;
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), 11, 4);
        desc.plan.optionalMips = 2;
        desc.plan.optionalMipsAvailable = available;
        desc.fixedMips = 11;
        const StreamedTextureId texture = rig.Add(desc);
        rig.Tick();
        CHECK(rig.mips.opened == 1);
        CHECK(rig.mips.lastFirstMip == 2 && rig.mips.lastMipCount == 5);
        rig.mips.source.CompleteAll();
        rig.Tick(6);
        CHECK(rig.streamer.ResidentMips(texture) == 9);
        CHECK(rig.streamer.HasReachedFixedMips(texture) == !available);
        CHECK(rig.streamer.IsSettled() == !available);
        CHECK(rig.mips.opened == (available ? 2u : 1u));
        rig.mips.source.immediate = true;
        rig.mips.source.CompleteAll();
        rig.Settle();
        CHECK(rig.mips.lastFirstMip == (available ? 0u : 2u));
        CHECK(rig.streamer.ResidentMips(texture) == (available ? 11u : 9u));
        CHECK(rig.streamer.HasReachedFixedMips(texture));
    }
}

// 선택 mip을 읽지 못한 것은 고정 목표의 실패가 아니다. 세 함수가 다시 시도하게 한다.
TEST(TextureStreamer_OptionalFailureKeepsTheRequiredMips) {
    enum class Retry : uint8 {
        ClearFailures,
        SetFixedMips,
        SetEnabled
    };
    for (const Retry retry : {Retry::ClearFailures, Retry::SetFixedMips, Retry::SetEnabled}) {
        StreamerRig rig;
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), 11, 4);
        desc.plan.optionalMips = 2;
        desc.plan.optionalMipsAvailable = true;
        desc.fixedMips = 11;
        rig.mips.source.failPart = 0;
        const StreamedTextureId texture = rig.Add(desc);
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == 9);
        CHECK(rig.streamer.HasReachedFixedMips(texture) && !rig.streamer.HasFixedFailed(texture));
        CHECK(rig.streamer.Stats().fixedFailed == 0);
        const uint32 opened = rig.mips.opened;
        rig.Tick(10);
        CHECK(rig.mips.opened == opened);

        rig.mips.source.failPart = ~0u;
        if (retry == Retry::ClearFailures) {
            rig.streamer.ClearFailures();
        } else if (retry == Retry::SetFixedMips) {
            rig.streamer.SetFixedMips(texture, 11);
        } else {
            rig.streamer.SetEnabled(false);
        }

        CHECK(!rig.streamer.IsSettled());
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == 11);
    }

    // 필수 mip을 읽지 못한 것은 실패다.
    StreamerRig rig;
    StreamedTextureDesc desc = rig.Describe(AssetOf(1), 11, 4);
    desc.plan.optionalMips = 2;
    desc.plan.optionalMipsAvailable = true;
    desc.fixedMips = 11;
    rig.mips.source.failPart = 3;
    const StreamedTextureId texture = rig.Add(desc);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 4 && rig.streamer.HasFixedFailed(texture));
}

// 고정 목표로 올리다 실패한 mip을, 계획으로 돌아간 뒤에도 다시 읽는다. 앞의 실패를 계획에 넘기면
// 카메라가 가까워도 그 mip이 끝내 올라오지 않는다.
TEST(TextureStreamer_PlanRetriesWhatTheFixedTargetFailed) {
    for (const bool turnsOn : {false, true}) {
        for (const bool optional : {false, true}) {
            StreamerRig rig;
            StreamedTextureDesc desc = rig.Describe(AssetOf(1), 9, 4);
            desc.plan.optionalMips = optional ? 2 : 0;
            desc.plan.optionalMipsAvailable = optional;
            rig.streamer.SetEnabled(!turnsOn);
            const StreamedTextureId texture = rig.Add(desc);
            rig.Use(AssetOf(1), 1.0, 256.0f);
            rig.streamer.SetFixedMips(texture, turnsOn ? 0 : 9);
            rig.mips.source.failPart = 0;
            rig.Settle();
            CHECK(rig.streamer.ResidentMips(texture) == (optional ? 7u : 4u));
            CHECK(rig.streamer.HasFixedFailed(texture) == !optional);
            CHECK(rig.streamer.HasAllMips(texture) == optional);

            rig.mips.source.failPart = ~0u;
            if (turnsOn) {
                rig.streamer.SetEnabled(true);
            } else {
                rig.streamer.SetFixedMips(texture, 0);
            }

            CHECK(!rig.streamer.HasAllMips(texture));
            rig.Settle();
            CHECK(rig.streamer.ResidentMips(texture) == 9 && rig.streamer.HasAllMips(texture));
        }
    }
}

// 계획이 올리다 읽지 못한 선택 mip은 모자란 것으로 본다. 고정 목표가 생기면 다시 읽어 보고, 그때도
// 안 되면 그 mip 없이 다 올라온 것이다.
TEST(TextureStreamer_PlannedOptionalFailureIsStillMissing) {
    StreamerRig rig;
    StreamedTextureDesc desc = rig.Describe(AssetOf(1), 9, 4);
    desc.plan.optionalMips = 1;
    desc.plan.optionalMipsAvailable = true;
    const StreamedTextureId texture = rig.Add(desc);
    rig.Use(AssetOf(1), 1.0, 256.0f);
    rig.mips.source.failPart = 0;
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 8);
    CHECK(!rig.streamer.HasAllMips(texture));

    const uint64 failed = rig.streamer.Stats().transfers.failed;
    rig.streamer.SetFixedMips(texture, 9);
    rig.Settle();
    CHECK(rig.streamer.Stats().transfers.failed == failed + 1);
    CHECK(rig.streamer.ResidentMips(texture) == 8);
    CHECK(rig.streamer.HasAllMips(texture) && !rig.streamer.HasFixedFailed(texture));
}

// 두 계산 사이에 목표가 갔다가 돌아와도, 계획이 올리다 실패한 mip을 다시 시도한다. 계획에서 빼고
// 다시 넣는 일이 없으므로 계획의 실패를 따로 지워야 한다.
TEST(TextureStreamer_PlanRetriesAfterTheTargetComesBack) {
    for (const bool toggles : {false, true}) {
        for (const bool whileCycleRuns : {false, true}) {
            StreamerRig rig;
            const StreamedTextureId texture = rig.Add(AssetOf(1), 9, 4);
            const StreamedTextureId other = rig.Add(AssetOf(2), 9, 4);
            rig.Use(AssetOf(1), 1.0, 256.0f);
            rig.Use(AssetOf(2), 1.0, 256.0f);
            rig.mips.source.failPart = 0;
            rig.Settle();
            CHECK(rig.streamer.ResidentMips(texture) == 8 && rig.streamer.ResidentMips(other) == 8);
            rig.mips.source.failPart = ~0u;
            if (whileCycleRuns) {
                rig.settings.framesPerUpdate = 5;
                rig.Configure();
                rig.Tick(2);
            }

            const uint64 started = rig.streamer.Stats().cyclesStarted;
            if (toggles) {
                rig.streamer.SetEnabled(false);
                rig.Tick(whileCycleRuns ? 1 : 0);
                rig.streamer.SetEnabled(true);
            } else {
                rig.streamer.SetFixedMips(texture, 9);
                rig.Tick(whileCycleRuns ? 1 : 0);
                rig.streamer.SetFixedMips(texture, 0);
            }

            CHECK(rig.streamer.Stats().cyclesStarted == started);
            rig.Settle();
            CHECK(rig.streamer.ResidentMips(texture) == 9);
            // 목표가 바뀌지 않은 등록의 실패는 그대로다.
            CHECK(rig.streamer.ResidentMips(other) == (toggles ? 9u : 8u));
        }
    }
}

// 다시 시도하는 것은 한 번이다. 또 실패하면 등록의 다른 값이 바뀌어도 그 mip을 다시 읽지 않는다.
TEST(TextureStreamer_ComingBackRetriesOnlyOnce) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 9, 4);
    rig.Use(AssetOf(1), 1.0, 256.0f);
    rig.mips.source.failPart = 0;
    rig.Settle();
    uint32 opened = rig.mips.opened;
    rig.streamer.SetFixedMips(texture, 9);
    rig.streamer.SetFixedMips(texture, 0);
    rig.Settle();
    CHECK(rig.mips.opened == opened + 1 && rig.streamer.ResidentMips(texture) == 8);
    opened = rig.mips.opened;
    rig.streamer.SetMipBias(1);
    rig.Settle();
    rig.streamer.SetMipBias(0);
    rig.Settle();
    CHECK(rig.mips.opened == opened && rig.streamer.ResidentMips(texture) == 8);
}

// 비스트리밍 메모리가 잠깐 늘었다 돌아오면, 바뀐 것이 더 없어도 계산이 이어져 mip이 돌아온다.
TEST(TextureStreamer_SmallPoolRecoversFromAShortSpike) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    render::TextureStreamingSettings settings;
    settings.poolMebibytes = 20;
    REQUIRE(rig.streamer.ApplySettings(settings));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
    rig.input.nonStreamingBytes = 20 * Mebibyte;
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) < 11);
    rig.input.nonStreamingBytes = 0;
    rig.Tick(30);
    CHECK(rig.streamer.ResidentMips(texture) < 11 && !rig.streamer.IsSettled());
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
    const uint64 started = rig.streamer.Stats().cyclesStarted;
    rig.Tick(20);
    CHECK(rig.streamer.Stats().cyclesStarted == started);
}

// 화각이 거의 0인 카메라가 있어도 다른 World의 텍스처까지 멈추지 않는다.
TEST(TextureStreamer_HugeBoostDoesNotStopThePlan) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 9, 4);
    rig.Use(AssetOf(1), 1.0, 256.0f);
    CHECK(rig.streamer.SetBoost(4.0f));
    rig.view.boost = NumericLimits<float>::Max();
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9);
}

// 고정 목표인 등록의 바이트는 올리는 동안에도 다 올린 크기로 세고, 계획으로 돌아가거나 지우면 뺀다.
TEST(TextureStreamer_CountsTheBytesOfFixedTargets) {
    StreamerRig rig;
    const StreamedTextureDesc desc = rig.Describe(AssetOf(1), 9, 4);
    const StreamedTextureId texture = rig.Add(desc);
    const auto fixedBytes = [&]() noexcept { return rig.streamer.Stats().fixedBytes; };
    CHECK(fixedBytes() == 0);
    rig.mips.source.immediate = false;
    rig.streamer.SetFixedMips(texture, 9);
    CHECK(fixedBytes() == desc.plan.BytesFor(9));
    rig.Tick(2);
    REQUIRE(!rig.mips.source.pending.IsEmpty());
    CHECK(rig.streamer.ResidentMips(texture) == 4 && fixedBytes() == desc.plan.BytesFor(9));
    rig.streamer.SetFixedMips(texture, 0);
    CHECK(fixedBytes() == 0);
    rig.streamer.SetFixedMips(texture, 9);
    CHECK(fixedBytes() == desc.plan.BytesFor(9));
    rig.mips.source.CompleteAll();
    rig.mips.source.immediate = true;
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9 && fixedBytes() == desc.plan.BytesFor(9));
    const StreamedTextureDesc second = rig.Describe(AssetOf(2), 8, 4);
    rig.Add(second);
    rig.streamer.SetEnabled(false);
    rig.Settle();
    CHECK(fixedBytes() == desc.plan.BytesFor(9) + second.plan.BytesFor(8));
    rig.streamer.Remove(texture);
    CHECK(fixedBytes() == second.plan.BytesFor(8));
    rig.streamer.Shutdown();
    CHECK(fixedBytes() == 0);
}

// ---- 설정 ----

// 전역 bias는 계획이 정하는 텍스처에서만 뺀다. 지형 맵, 합친 텍스처, 고정 목표는 그대로다.
TEST(TextureStreamer_MipBiasLowersPlannedTextures) {
    StreamerRig rig;
    enum : uint32 {
        Plain,
        Own,
        Terrain,
        Merged,
        Fixed,
        Count
    };
    StreamedTextureId textures[Count];
    for (uint32 index = 0; index < Count; ++index) {
        StreamedTextureDesc desc = rig.Describe(AssetOf(index + 1), 9, 3);
        desc.group.smallerBias = index == Own ? 1 : 0;
        desc.plan.terrain = index == Terrain;
        desc.plan.hierarchicalLod = index == Merged;
        desc.fixedMips = index == Fixed ? 9 : 0;
        textures[index] = rig.Add(desc);
        rig.Use(AssetOf(index + 1), 1.0, 256.0f);
    }

    REQUIRE(rig.streamer.SetGroupLevels({.memoryTier = 1}));
    rig.Settle();
    const auto check = [&](uint32 plain, uint32 own) noexcept {
        CHECK(rig.streamer.ResidentMips(textures[Plain]) == plain);
        CHECK(rig.streamer.ResidentMips(textures[Own]) == own);
        CHECK(rig.streamer.ResidentMips(textures[Terrain]) == 9);
        CHECK(rig.streamer.ResidentMips(textures[Merged]) == 9);
        CHECK(rig.streamer.ResidentMips(textures[Fixed]) == 9);
    };
    check(9, 8);
    rig.streamer.SetMipBias(2);
    CHECK(!rig.streamer.IsSettled());
    rig.Settle();
    check(7, 6);
    // 매우 큰 값도 꼬리는 남긴다.
    rig.streamer.SetMipBias(~0u);
    rig.Settle();
    check(3, 3);
    rig.streamer.SetMipBias(0);
    rig.Settle();
    check(9, 8);
    rig.streamer.SetMipBias(0);
    CHECK(rig.streamer.IsSettled());
}

// 그룹의 상한은 계획과 고정 목표에 모두 듣는다. 이미 올린 고정 목표는 내리지 않는다.
TEST(TextureStreamer_GroupLevelsLimitEveryTexture) {
    StreamerRig rig;
    enum : uint32 {
        Planned,
        Terrain,
        Fixed,
        Late,
        Count
    };
    StreamedTextureId textures[Count];
    const auto add = [&](uint32 index) noexcept {
        StreamedTextureDesc desc = rig.Describe(AssetOf(index + 1), 9, 3);
        desc.plan.terrain = index == Terrain;
        // 64 texel이면 mip 7개, 128이면 8개다.
        desc.group.qualitySizes[0] = 64;
        desc.group.qualitySizes[1] = 128;
        desc.group.smallestSize = 2;
        desc.fixedMips = index >= Fixed ? 9 : 0;
        textures[index] = rig.Add(desc);
        rig.Use(AssetOf(index + 1), 1.0, 256.0f);
    };
    const auto check = [&](uint32 index, uint32 mips) noexcept {
        CHECK(rig.streamer.ResidentMips(textures[index]) == mips);
        CHECK(rig.streamer.HasAllMips(textures[index]));
    };
    for (uint32 index = 0; index < Late; ++index) {
        add(index);
    }

    rig.Settle();
    check(Planned, 9);
    check(Terrain, 9);
    check(Fixed, 9);
    CHECK(rig.streamer.RequiredMips(textures[Planned]) == 9);

    REQUIRE(rig.streamer.SetGroupLevels({.quality = 0}));
    CHECK(!rig.streamer.IsSettled());
    rig.Settle();
    check(Planned, 7);
    check(Terrain, 7);
    check(Fixed, 9);
    CHECK(rig.streamer.RequiredMips(textures[Planned]) == 7);
    CHECK(rig.streamer.RequiredMips(textures[Fixed]) == 7);
    // 나중에 올리는 고정 목표는 상한까지만 올린다.
    add(Late);
    rig.Settle();
    check(Late, 7);
    CHECK(rig.streamer.HasReachedFixedMips(textures[Late]));

    // 상한이 올라가면 고정 목표도 다시 올라간다.
    REQUIRE(rig.streamer.SetGroupLevels({.quality = 3, .maxQuality = 1}));
    rig.Settle();
    check(Planned, 8);
    check(Late, 8);
    CHECK(rig.streamer.SetGroupLevels({.quality = 4}).Error() == ErrorCode::InvalidArgument);
    CHECK((rig.streamer.GroupLevels() ==
           streaming::TextureGroupLevels{.quality = 3, .maxQuality = 1}));
    CHECK(rig.streamer.SetGroupLevels({.quality = 3, .maxQuality = 1}));
    CHECK(rig.streamer.IsSettled());

    // 꺼도 상한은 듣는다. 상한이 꼬리보다 작으면 꼬리까지다.
    rig.streamer.SetEnabled(false);
    rig.Settle();
    check(Planned, 8);
    REQUIRE(rig.streamer.SetGroupLevels({.memoryTier = 2}));
    CHECK(rig.streamer.RequiredMips(textures[Planned]) == 3);
    REQUIRE(rig.streamer.SetGroupLevels({}));
    rig.Settle();
    check(Planned, 9);
    check(Late, 9);
    CHECK(rig.streamer.RequiredMips(StreamedTextureId{}) == 0);
}

// boost는 관찰 지점의 배율에 곱한다. 스스로 확대한 관찰 지점에도 듣는다.
TEST(TextureStreamer_BoostScalesTheDemand) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 2.0, 256.0f);
    const auto ideal = [&]() noexcept {
        rig.Settle();
        auto residency = rig.streamer.FindResidency(texture);
        CHECK(residency);
        return residency ? residency.Value().idealMips : 0;
    };
    // 256 ÷ 2 = 128 texel이면 mip 8개다.
    CHECK(ideal() == 8);
    REQUIRE(rig.streamer.SetBoost(2.0f));
    CHECK(!rig.streamer.IsSettled());
    CHECK(ideal() == 9);
    rig.view.boost = 2.0f;
    CHECK(ideal() == 10);
    REQUIRE(rig.streamer.SetBoost(0.5f));
    CHECK(ideal() == 8);
    for (const float wrong : {0.0f, -1.0f, 101.0f, NumericLimits<float>::Max() * 2.0f}) {
        CHECK(rig.streamer.SetBoost(wrong).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(rig.streamer.IsSettled());
}

// 풀 크기 0은 제한이 없다는 뜻이다. 예산이 0인 것이 아니다.
TEST(TextureStreamer_ZeroPoolSizeIsUnlimited) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    render::TextureStreamingSettings settings;
    settings.poolMebibytes = 1;
    REQUIRE(rig.streamer.ApplySettings(settings));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) < 11);
    rig.input.nonStreamingBytes = uint64{1} << 40;
    settings.poolMebibytes = 0;
    REQUIRE(rig.streamer.ApplySettings(settings));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
}

// CVar에서 읽은 묶음을 모두 적용한다. 같은 값이면 아무 일도 하지 않고, 틀린 값이면 그대로다.
TEST(TextureStreamer_AppliesEverySetting) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    rig.Use(AssetOf(1), 2.0, 256.0f);
    render::TextureStreamingSettings settings;
    settings.enabled = true;
    settings.poolMebibytes = 7;
    settings.limitToVram = true;
    settings.temporaryMebibytes = 3;
    settings.framesPerUpdate = 2;
    settings.mipBias = 2;
    settings.groupQualityLevel = 2;
    settings.groupMaxQualityLevel = 1;
    settings.groupMemoryTier = 2;
    settings.boost = 4.0f;
    settings.hiddenScale = 0.25f;
    settings.maxHiddenBoost = 2.0f;
    settings.maxScreenSize = 4096.0f;
    REQUIRE(rig.streamer.ApplySettings(settings));
    const streaming::ResidencySettings& applied = rig.streamer.Settings();
    CHECK(applied.poolBytes == 7 * Mebibyte && applied.temporaryBytes == 3 * Mebibyte);
    CHECK(applied.limitToDevice);
    const streaming::TextureGroupLevels levels{.quality = 2, .maxQuality = 1, .memoryTier = 2};
    CHECK(rig.streamer.GroupLevels() == levels);
    CHECK(applied.framesPerUpdate == 2 && applied.hiddenScale == 0.25f);
    CHECK(applied.maxHiddenBoost == 2.0f && applied.maxEffectiveScreenSize == 4096.0f);
    rig.Settle();
    // 128 texel의 네 배는 mip 10개인데, bias가 11개에서 둘을 뺀다.
    CHECK(rig.streamer.ResidentMips(texture) == 9);
    REQUIRE(rig.streamer.ApplySettings(settings));
    CHECK(rig.streamer.IsSettled());

    const streaming::ResidencySettings before = applied;
    for (uint32 field = 0; field < 4; ++field) {
        render::TextureStreamingSettings wrong = settings;
        wrong.enabled = false;
        wrong.poolMebibytes = 100;
        wrong.mipBias = 0;
        wrong.boost = field == 0 ? 0.0f : 1.0f;
        wrong.framesPerUpdate = field == 1 ? 0 : 1;
        wrong.hiddenScale = field == 2 ? 0.0f : 1.0f;
        wrong.groupMemoryTier = field == 3 ? 3 : 0;
        CHECK(rig.streamer.ApplySettings(wrong).Error() == ErrorCode::InvalidArgument);
        CHECK(rig.streamer.Settings() == before && rig.streamer.IsEnabled());
        CHECK(rig.streamer.GroupLevels() == levels);
        CHECK(rig.streamer.IsSettled());
    }

    settings.enabled = false;
    REQUIRE(rig.streamer.ApplySettings(settings));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
}

TEST(TextureStreamer_CountsEnabledChanges) {
    StreamerRig rig;
    const uint32 before = rig.streamer.EnabledChanges();
    rig.streamer.SetEnabled(true);
    CHECK(rig.streamer.EnabledChanges() == before);
    rig.streamer.SetEnabled(false);
    rig.streamer.SetEnabled(true);
    CHECK(rig.streamer.EnabledChanges() == before + 2);
}

// 올리는 도중의 크기를 장치가 만들 수 없는 BC 텍스처는 등록하지 않는다. ASTC에는 그 규칙이 없다.
TEST(TextureStreamer_RejectsUnalignedBlockTextures) {
    StreamerRig rig;
    StreamedTextureDesc desc = rig.Describe(AssetOf(1), 8, 4);
    desc.fullDesc.format = graphics::PixelFormat::BC7Unorm;
    // 132의 다음 mip은 66이다.
    desc.fullDesc.width = 132;
    desc.fullDesc.height = 132;
    CHECK(rig.streamer.Add(desc).Error() == ErrorCode::InvalidArgument);
    desc.fullDesc.format = graphics::PixelFormat::ASTC6x6Unorm;
    CHECK(rig.streamer.Add(desc));
}

TEST(TextureStreamer_RejectsWrongInput) {
    StreamerRig rig;
    const StreamedTextureDesc good = rig.Describe(AssetOf(1), 8, 4);
    const auto rejects = [&rig](const StreamedTextureDesc& desc) noexcept {
        return rig.streamer.Add(desc).Error() == ErrorCode::InvalidArgument;
    };
    StreamedTextureDesc wrong = good;
    wrong.asset = {};
    CHECK(rejects(wrong));
    wrong = good;
    wrong.handle = {};
    CHECK(rejects(wrong));
    wrong = good;
    wrong.fullDesc.mipLevels = 7;
    CHECK(rejects(wrong));
    wrong = good;
    wrong.residentMips = 3;
    CHECK(rejects(wrong));
    wrong = good;
    wrong.residentMips = 9;
    CHECK(rejects(wrong));
    wrong = good;
    wrong.plan.assetScale = 0.0f;
    CHECK(rejects(wrong));
    CHECK(rig.streamer.Stats().textures == 0);

    TextureUse use{.texture = AssetOf(1), .texelFactor = 1.0f};
    const Span<const TextureUse> uses(&use, 1);
    const TextureUserPlace place = StreamerRig::At(1.0);
    TextureUserPlace reversed = place;
    reversed.bounds.max.x = 0.0;
    CHECK(rig.streamer.AddUser(MainWorld, reversed, uses).Error() == ErrorCode::InvalidArgument);
    const TextureUserId placed = rig.Use(AssetOf(1), 1.0, 1.0f);
    CHECK(rig.streamer.MoveUser(placed, reversed).Error() == ErrorCode::InvalidArgument);
    for (const float margin : {-1.0f, NumericLimits<float>::Max() * 2.0f}) {
        TextureUserPlace wide = place;
        wide.margin = margin;
        CHECK(rig.streamer.AddUser(MainWorld, wide, uses).Error() == ErrorCode::InvalidArgument);
        CHECK(rig.streamer.MoveUser(placed, wide).Error() == ErrorCode::InvalidArgument);
    }

    rig.streamer.RemoveUser(placed);
    use.texelFactor = NumericLimits<float>::Max() * 2.0f;
    CHECK(rig.streamer.AddUser(MainWorld, place, uses).Error() == ErrorCode::InvalidArgument);
    use = {.texture = {}, .texelFactor = 1.0f};
    CHECK(rig.streamer.AddUser(MainWorld, place, uses).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.streamer.AddUnmeasuredUser({}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.streamer.Stats().users == 0 && rig.streamer.Stats().uses == 0);

    streaming::ResidencySettings settings;
    settings.framesPerUpdate = 0;
    CHECK(rig.streamer.SetSettings(settings).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.streamer.Settings().framesPerUpdate == 1);

    // 죽은 번호다.
    const StreamedTextureId texture = rig.Add(good);
    const TextureUserId user = rig.Use(AssetOf(1), 1.0, 1.0f);
    rig.streamer.Remove(texture);
    rig.streamer.RemoveUser(user);
    rig.streamer.Remove(texture);
    rig.streamer.RemoveUser(user);
    rig.streamer.MakePrimary(texture);
    rig.streamer.SetFixedMips(texture, 8);
    CHECK(rig.streamer.MoveUser(user, place).Error() == ErrorCode::StaleHandle);
    CHECK(rig.streamer.SetUses(user, {}).Error() == ErrorCode::StaleHandle);
    CHECK(rig.streamer.FindResidency(texture).Error() == ErrorCode::StaleHandle);
}

// ---- 끝내기 ----

TEST(TextureStreamer_ShutdownCancelsWhatIsRunning) {
    for (const bool sourceCancels : {true, false}) {
        StreamerRig rig;
        rig.mips.source.immediate = false;
        rig.mips.source.cancelCompletes = sourceCancels;
        rig.Add(AssetOf(1), 8, 4);
        rig.Use(AssetOf(1), 1.0, 128.0f);
        // 전송이 읽는 중이고, 다음 계산도 시작했다.
        rig.Tick(2);
        REQUIRE(rig.mips.source.pending.Size() == 4);
        if (!sourceCancels) {
            // 취소를 듣지 않는 소스는 읽기를 끝까지 한다.
            rig.mips.source.CompleteAll();
        }

        rig.streamer.Shutdown();
        CHECK(rig.mips.source.releases == 1);
        rig.streamer.Shutdown();
        rig.Tick();
        CHECK(rig.streamer.IsSettled() && rig.streamer.Stats().textures == 0);
        StreamedTextureDesc desc = rig.Describe(AssetOf(2), 8, 4);
        CHECK(rig.streamer.Add(desc).Error() == ErrorCode::ShuttingDown);
        CHECK(rig.streamer.AddUser(MainWorld, StreamerRig::At(1.0), {}).Error() ==
              ErrorCode::ShuttingDown);
        CHECK(rig.streamer.AddUnmeasuredUser(AssetOf(1)).Error() == ErrorCode::ShuttingDown);
    }
}
