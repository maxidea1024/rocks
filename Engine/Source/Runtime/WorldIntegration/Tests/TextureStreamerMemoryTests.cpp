#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::texture_streamer_test;
// 장치 메모리가 우리가 센 것보다 모자라거나 장치를 잃었을 때의
// 시험이다(Docs/Design/TextureStreaming 5.10.5절). 용량이 정해진 가짜 장치를 쓴다.
namespace texture_streamer_memory_tests_file {

namespace {

constexpr uint32 AllMips = 11;
constexpr uint32 TailMips = 4;
constexpr uint32 LongRun = 2000;

uint64 BytesOf(uint32 mips) noexcept {
    return streaming::residency_test::SquareTexture(AllMips, TailMips, 4).BytesFor(mips);
}

// 풀에 끝이 없고, 전송하는 동안 텍스처 여덟 개만큼 더 쓸 수 있다. 호출 기록은 끈다(오래 돈다).
struct MemoryRig : StreamerRig {
    MemoryRig() noexcept {
        transfer.device.SetRecordsCalls(false);
        settings.marginBytes = 0;
        settings.poolBytes = NumericLimits<uint64>::Max();
        settings.temporaryBytes = BytesOf(AllMips) * 8;
        Configure();
    }

    uint64 LiveBytes() const noexcept {
        return transfer.device.QueryMemoryUsage().streamedTextureBytes;
    }

    TextureStreamerStats Stats() const noexcept {
        return streamer.Stats();
    }
};

TexturePinState StateOf(const StreamerRig& rig, TexturePinId pin) noexcept {
    return rig.streamer.PinStatus(pin).state;
}

} // namespace

// 여덟을 다 올릴 자리가 없는 장치다. 용량을 배워 그 안에서 고르게 진행하고, 같은 실패를 끝없이
// 되풀이하지 않는다. 자리가 나면 모두 다 올린다.
TEST(TextureStreamer_LearnsTheDeviceCapacity) {
    constexpr uint32 Textures = 8;
    MemoryRig rig;
    StreamedTextureId textures[Textures];
    for (uint32 index = 0; index < Textures; ++index) {
        textures[index] = rig.Add(AssetOf(index + 1), AllMips, TailMips);
        (void)rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
    }

    const uint64 capacity = BytesOf(AllMips) * 3;
    rig.transfer.device.SetStreamedCapacity(capacity);
    uint32 raises = 0;
    uint64 limit = 0;
    for (uint32 tick = 0; tick < LongRun; ++tick) {
        rig.Tick();
        const TextureStreamerStats stats = rig.Stats();
        CHECK(rig.LiveBytes() <= capacity);
        raises += stats.deviceLimitBytes > limit && limit != 0 ? 1u : 0u;
        raises += stats.deviceLimitBytes == 0 && limit != 0 ? 1u : 0u;
        limit = stats.deviceLimitBytes;
        CHECK(limit == 0 || stats.memoryCeiling <= limit);
    }

    const TextureStreamerStats stats = rig.Stats();
    CHECK(stats.deviceMemoryFailures != 0 && raises != 0);
    CHECK(stats.deviceMemoryFailures <= uint64{raises + 1} * Textures * 3);
    uint64 used = 0;
    for (const StreamedTextureId texture : textures) {
        const uint32 mips = rig.streamer.ResidentMips(texture);
        CHECK(mips > TailMips);
        used += BytesOf(mips);
    }

    // 배운 뒤에도 용량의 반은 쓴다.
    CHECK(used >= capacity / 2);

    rig.transfer.device.SetStreamedCapacity(0);
    rig.Tick(streaming::DeviceMemoryPressure::MaxWaitTicks * 2);
    rig.Settle();
    CHECK(rig.Stats().deviceLimitBytes == 0 && rig.Stats().memoryRests == 0);
    for (const StreamedTextureId texture : textures) {
        CHECK(rig.streamer.ResidentMips(texture) == AllMips);
    }
}

// 함께 나간 전송이 모두 실패해도 한 번만 낮춘다. 그러지 않으면 필요한 것보다 훨씬 작아진다.
TEST(TextureStreamer_FailuresOfOneMomentLowerOnce) {
    constexpr uint32 Textures = 6;
    MemoryRig rig;
    for (uint32 index = 0; index < Textures; ++index) {
        (void)rig.Add(AssetOf(index + 1), AllMips, TailMips);
        (void)rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
    }

    const uint64 tails = rig.LiveBytes();
    rig.transfer.device.SetStreamedCapacity(tails);
    for (uint32 tick = 0; tick < 20 && rig.Stats().deviceMemoryFailures == 0; ++tick) {
        rig.Tick();
    }

    CHECK(rig.Stats().deviceMemoryFailures > 1);
    CHECK(rig.Stats().deviceLimitBytes == tails);
    CHECK(rig.Stats().memoryRests == rig.Stats().deviceMemoryFailures);
    // 쉬는 동안에는 할 일이 없어도 가라앉은 것이 아니다. 곧 다시 올린다.
    rig.Tick(10);
    CHECK(!rig.streamer.IsSettled());
}

// 모든 mip을 바라는 텍스처는 세 번 해 보고 실패로 답한다. 자리가 나면 다시 올린다. 읽지 못한
// 텍스처의 실패는 그때도 남는다.
TEST(TextureStreamer_FixedTextureRetriesWhenMemoryReturns) {
    MemoryRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId broken = rig.Add(AssetOf(2), AllMips, TailMips);
    rig.mips.openError = ErrorCode::CorruptData;
    rig.streamer.SetFixedMips(broken, AllMips);
    rig.Settle();
    CHECK(rig.streamer.HasFixedFailed(broken));
    rig.mips.openError = ErrorCode::None;

    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes() + 1);
    rig.streamer.SetFixedMips(texture, AllMips);
    CHECK(!rig.streamer.HasFixedFailed(texture));
    uint32 failedAt[3] = {};
    for (uint32 tick = 1; tick < 200 && !rig.streamer.HasFixedFailed(texture); ++tick) {
        const uint64 failures = rig.Stats().deviceMemoryFailures;
        rig.Tick();
        if (rig.Stats().deviceMemoryFailures != failures && failures < 3) {
            failedAt[failures] = tick;
        }
    }

    // 30, 60 Tick을 쉬고 다시 했다. 그만둔 뒤에는 기다릴 것이 없다.
    CHECK(rig.streamer.HasFixedFailed(texture) && rig.Stats().memoryRests == 0);
    CHECK(failedAt[0] != 0 && failedAt[1] >= failedAt[0] + 30 && failedAt[2] >= failedAt[1] + 60);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == TailMips);
    CHECK(rig.Stats().deviceMemoryFailures == 3 && rig.mips.opened == 3);
    CHECK(rig.Stats().memoryRests == 0);
    const uint32 opened = rig.mips.opened;
    rig.Tick(100);
    CHECK(rig.mips.opened == opened);

    rig.transfer.device.SetStreamedCapacity(0);
    rig.Tick(streaming::DeviceMemoryPressure::MinWaitTicks);
    rig.Settle();
    CHECK(!rig.streamer.HasFixedFailed(texture));
    CHECK(rig.streamer.ResidentMips(texture) == AllMips);
    CHECK(rig.streamer.HasFixedFailed(broken) && rig.streamer.ResidentMips(broken) == TailMips);
    CHECK(rig.Stats().fixedFailed == 1);
}

// 데이터를 읽지 못한 실패는 메모리 때문에 실패한 적이 있는 텍스처라도 상한을 올릴 때 지우지 않는다.
// 메모리 때문인 것만 지운다. 필수 mip과 선택 mip이 같다.
TEST(TextureStreamer_ReturningMemoryKeepsDataFailures) {
    for (const bool optional : {false, true}) {
        for (const bool broken : {false, true}) {
            MemoryRig rig;
            StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, TailMips);
            desc.plan.optionalMips = 2;
            desc.plan.optionalMipsAvailable = true;
            desc.fixedMips = AllMips;
            const uint32 kept = optional ? AllMips - 2 : TailMips;
            const uint64 capacity = BytesOf(TailMips) + (optional ? BytesOf(kept) : 1);
            rig.transfer.device.SetStreamedCapacity(capacity);
            const StreamedTextureId texture = rig.Add(desc);
            for (uint32 tick = 0; tick < 40 && rig.Stats().deviceMemoryFailures == 0; ++tick) {
                rig.Tick();
            }

            REQUIRE(rig.Stats().deviceMemoryFailures == 1);
            rig.mips.openError = broken ? ErrorCode::CorruptData : ErrorCode::None;
            rig.Settle();
            CHECK(rig.streamer.ResidentMips(texture) == kept);
            CHECK(rig.Stats().deviceMemoryFailures == (broken ? 1u : 3u));

            rig.mips.openError = ErrorCode::None;
            rig.transfer.device.SetStreamedCapacity(0);
            rig.Tick(streaming::DeviceMemoryPressure::MaxWaitTicks);
            rig.Settle();
            CHECK(rig.Stats().deviceLimitBytes == 0);
            CHECK(rig.streamer.ResidentMips(texture) == (broken ? kept : AllMips));
        }
    }
}

// 배운 상한은 계획에도 듣는다. 보이지 않는 텍스처를 내려 자리를 만들고, 쉰 뒤에 올린다.
TEST(TextureStreamer_LearnedLimitShrinksOthers) {
    MemoryRig rig;
    const StreamedTextureId unseen = rig.AddWhole(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId seen = rig.Add(AssetOf(2), AllMips, TailMips);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(unseen) == AllMips);
    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes() + BytesOf(AllMips - 1));
    (void)rig.Use(AssetOf(2), 1.0, 1024.0f);
    for (uint32 tick = 0; tick < 20 && rig.Stats().deviceMemoryFailures == 0; ++tick) {
        rig.Tick();
    }

    REQUIRE(rig.Stats().deviceMemoryFailures == 1);
    const uint32 opened = rig.mips.opened;
    rig.Tick(25);
    CHECK(rig.mips.opened == opened && rig.streamer.ResidentMips(unseen) < AllMips);
    rig.Settle();
    CHECK(rig.Stats().deviceMemoryFailures == 1);
    CHECK(rig.streamer.ResidentMips(seen) == AllMips - 1);

    // 실패했던 텍스처가 없어진 뒤에도, 상한이 오르면 그것에 눌리던 텍스처가 돌아온다.
    const StreamedTextureId waiting = rig.Add(AssetOf(3), AllMips, TailMips);
    (void)rig.Use(AssetOf(3), 1.0, 1024.0f);
    rig.streamer.Remove(seen);
    rig.transfer.device.SetStreamedCapacity(0);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(waiting) == AllMips - 1);
    rig.Tick(streaming::DeviceMemoryPressure::MinWaitTicks);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(waiting) == AllMips);
}

// 세 번 실패한 크기는 상한을 올릴 때까지 다시 하지 않는다. 그보다 작은 크기는 해 본다.
TEST(TextureStreamer_GivesUpOnlyTheSizeThatFailed) {
    MemoryRig rig;
    // 등록하지 않은 스트리밍 텍스처가 자리를 많이 쓴다. 배운 상한이 커서 계획은 계속 요구한다.
    for (uint32 index = 0; index < 3; ++index) {
        (void)rig.Describe(AssetOf(index + 1), AllMips, AllMips);
    }

    const StreamedTextureId texture = rig.Add(AssetOf(9), AllMips, TailMips);
    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes() + BytesOf(AllMips - 2));
    (void)rig.Use(AssetOf(9), 1.0, 1024.0f);
    uint32 failedAt[3] = {};
    for (uint32 tick = 1; tick < 500; ++tick) {
        const uint64 failures = rig.Stats().deviceMemoryFailures;
        rig.Tick();
        if (rig.Stats().deviceMemoryFailures != failures && failures < 3) {
            failedAt[failures] = tick;
        }
    }

    CHECK(failedAt[0] != 0 && failedAt[1] >= failedAt[0] + 30 && failedAt[2] >= failedAt[1] + 60);
    // 그다음 크기도 한 번 실패했고, 그보다 작은 것이 되었다.
    CHECK(rig.streamer.ResidentMips(texture) == AllMips - 2);
    CHECK(rig.Stats().deviceMemoryFailures == 4);
}

// 한 번 올라온 뒤의 실패는 처음부터 다시 센다.
TEST(TextureStreamer_SuccessForgetsEarlierFailures) {
    MemoryRig rig;
    // 등록하지 않은 스트리밍 텍스처다. 배운 상한이 커서 계획은 계속 요구한다.
    for (uint32 index = 0; index < 3; ++index) {
        (void)rig.Describe(AssetOf(index + 1), AllMips, AllMips);
    }

    const StreamedTextureId texture = rig.Add(AssetOf(9), AllMips, TailMips);
    (void)rig.Use(AssetOf(9), 1.0, 1024.0f);
    for (const uint32 failures : {2u, 3u}) {
        rig.transfer.device.SetStreamedCapacity(rig.LiveBytes());
        for (uint32 tick = 0; tick < 100 && rig.Stats().deviceMemoryFailures < failures; ++tick) {
            rig.Tick();
        }

        REQUIRE(rig.Stats().deviceMemoryFailures == failures);
        rig.transfer.device.SetStreamedCapacity(0);
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == AllMips);
        rig.streamer.SetMipBias(AllMips - TailMips);
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == TailMips);
        rig.streamer.SetMipBias(0);
    }

    CHECK(rig.Stats().deviceMemoryFailures == 3);
}

// 내린 크기를 만들 자리도 없으면 꼬리로 내린 뒤 다시 올린다.
TEST(TextureStreamer_ShrinkWithoutRoomGoesToTheTail) {
    MemoryRig rig;
    const StreamedTextureId texture = rig.AddWhole(AssetOf(1), AllMips, TailMips);
    (void)rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.Settle();
    rig.transfer.device.SetStreamedCapacity(BytesOf(AllMips) + BytesOf(TailMips));
    rig.settings.poolBytes = BytesOf(9);
    rig.Configure();
    bool reachedTail = false;
    for (uint32 tick = 0; tick < 200; ++tick) {
        rig.Tick();
        const uint32 mips = rig.streamer.ResidentMips(texture);
        CHECK(mips == AllMips || mips == TailMips || mips == 9);
        reachedTail = reachedTail || mips == TailMips;
    }

    CHECK(reachedTail && rig.Stats().deviceMemoryFailures == 1);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9);
}

// 꼬리를 만들 자리도 없으면 쉬엄쉬엄 다시 하고, 그동안 다른 텍스처를 올리지 않는다.
TEST(TextureStreamer_GrowthWaitsForAStuckShrink) {
    MemoryRig rig;
    const StreamedTextureId stuck = rig.AddWhole(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId other = rig.Add(AssetOf(2), AllMips, TailMips);
    const StreamedTextureId whole = rig.Add(AssetOf(3), 6, TailMips);
    (void)rig.Use(AssetOf(1), 1.0, 1024.0f);
    rig.Settle();
    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes());
    rig.settings.poolBytes = BytesOf(9) + BytesOf(TailMips);
    rig.Configure();
    for (uint32 tick = 0; tick < 20 && rig.Stats().deviceMemoryFailures == 0; ++tick) {
        rig.Tick();
    }

    REQUIRE(rig.Stats().deviceMemoryFailures == 1);
    // 이제 other가 더 급하고, 모든 mip을 바라는 텍스처도 생겼다.
    (void)rig.Use(AssetOf(2), 0.5, 2048.0f);
    rig.streamer.SetFixedMips(whole, 6);
    const uint32 opened = rig.mips.opened;
    rig.Tick(500);
    CHECK(rig.streamer.ResidentMips(stuck) == AllMips);
    CHECK(rig.streamer.ResidentMips(other) == TailMips && rig.mips.opened == opened);
    CHECK(rig.streamer.ResidentMips(whole) == TailMips && !rig.streamer.HasFixedFailed(whole));
    const uint64 failures = rig.Stats().deviceMemoryFailures;
    CHECK(failures > 2 && failures < 8);

    rig.transfer.device.SetStreamedCapacity(0);
    rig.Tick(streaming::DeviceMemoryPressure::MaxWaitTicks);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(stuck) < AllMips);
    CHECK(rig.streamer.ResidentMips(other) > TailMips);
    CHECK(rig.streamer.ResidentMips(whole) == 6);
}

// 내림이 실패한 바로 그 Tick부터 올림을 막는다. 다음 계산이 끝날 때까지 기다리면 그 사이에 나간다.
TEST(TextureStreamer_FailedShrinkStopsGrowthAtOnce) {
    MemoryRig rig;
    rig.settings.framesPerUpdate = 8;
    (void)rig.AddWhole(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId whole = rig.Add(AssetOf(2), 6, TailMips);
    rig.Settle();
    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes());
    rig.settings.poolBytes = BytesOf(9);
    rig.Configure();
    for (uint32 tick = 0; tick < 60 && rig.Stats().transfers.active == 0; ++tick) {
        rig.Tick();
    }

    REQUIRE(rig.Stats().transfers.active == 1);
    rig.streamer.SetFixedMips(whole, 6);
    rig.Tick();
    CHECK(rig.Stats().deviceMemoryFailures == 1);
    rig.Tick(25);
    CHECK(rig.mips.opened == 0 && rig.Stats().deviceMemoryFailures == 1);
}

// 내리지 못하는 사이에 그 mip이 다시 필요해지면 내림을 잊는다. 남겨 두면 다른 텍스처가 영영
// 올라가지 못한다.
TEST(TextureStreamer_UnneededShrinkIsForgotten) {
    for (const bool fixed : {false, true}) {
        MemoryRig rig;
        const StreamedTextureId stuck = rig.AddWhole(AssetOf(1), AllMips, TailMips);
        const StreamedTextureId other = rig.Add(AssetOf(2), 6, TailMips);
        // 배운 상한 안에서도 자리가 나게, 내리지 않는 텍스처가 하나 더 있다.
        const StreamedTextureId whole = rig.AddWhole(AssetOf(3), AllMips, AllMips);
        (void)rig.Use(AssetOf(1), 1.0, 1024.0f);
        rig.Settle();
        rig.transfer.device.SetStreamedCapacity(rig.LiveBytes());
        rig.streamer.Remove(whole);
        rig.streamer.SetMipBias(2);
        for (uint32 tick = 0; tick < 20 && rig.Stats().deviceMemoryFailures == 0; ++tick) {
            rig.Tick();
        }

        REQUIRE(rig.Stats().deviceMemoryFailures == 1);
        rig.streamer.SetMipBias(0);
        if (fixed) {
            rig.streamer.SetFixedMips(stuck, AllMips);
        }

        rig.transfer.device.SetStreamedCapacity(0);
        rig.streamer.SetFixedMips(other, 6);
        for (uint32 tick = 0; tick < 100; ++tick) {
            rig.Tick();
            CHECK(rig.streamer.ResidentMips(stuck) == AllMips);
        }

        CHECK(rig.streamer.ResidentMips(other) == 6);
        CHECK(rig.streamer.HasReachedFixedMips(other) && rig.streamer.IsSettled());

        // 잊었으므로 다음 내림은 꼬리가 아니라 바라던 크기로 간다.
        if (fixed) {
            rig.streamer.SetFixedMips(stuck, 0);
            rig.Settle();
        }

        rig.settings.poolBytes = BytesOf(AllMips - 2) + BytesOf(6);
        rig.Configure();
        for (uint32 tick = 0; tick < 100; ++tick) {
            rig.Tick();
            CHECK(rig.streamer.ResidentMips(stuck) >= AllMips - 2);
        }

        CHECK(rig.streamer.ResidentMips(stuck) == AllMips - 2);
    }
}

// 장치에 자리가 없는 pin은 거절로 답하고, 자리가 나면 스스로 끝난다.
TEST(TextureStreamer_PinWaitsForDeviceMemory) {
    MemoryRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), AllMips, TailMips);
    rig.Settle();
    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes() + 1);
    auto pin = rig.streamer.Pin({.texture = AssetOf(1), .mips = AllMips});
    REQUIRE(pin);
    rig.Settle();
    CHECK(StateOf(rig, pin.Value()) == TexturePinState::Rejected);
    CHECK(rig.streamer.PinStatus(pin.Value()).wasApproved);
    CHECK(rig.streamer.ResidentMips(texture) == TailMips);

    rig.transfer.device.SetStreamedCapacity(0);
    rig.Tick(streaming::DeviceMemoryPressure::MaxWaitTicks);
    rig.Settle();
    CHECK(StateOf(rig, pin.Value()) == TexturePinState::Ready);
    CHECK(rig.streamer.ResidentMips(texture) == AllMips);
}

// 다시 저장하거나 하여 실패를 잊게 하면 기다리지 않고 바로 해 본다.
TEST(TextureStreamer_ClearFailuresForgetsTheLimit) {
    MemoryRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), AllMips, TailMips);
    rig.streamer.SetFixedMips(texture, AllMips);
    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes() + 1);
    rig.Settle();
    CHECK(rig.streamer.HasFixedFailed(texture) && rig.Stats().deviceLimitBytes != 0);
    rig.transfer.device.SetStreamedCapacity(0);
    rig.streamer.ClearFailures();
    CHECK(rig.Stats().deviceLimitBytes == 0 && !rig.streamer.HasFixedFailed(texture));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == AllMips);
}

// 등록을 지우면 쉬던 것도 사라진다. 남은 것이 다음 등록을 건드리지 않는다.
TEST(TextureStreamer_RemovedTextureLeavesNoShortage) {
    MemoryRig rig;
    const StreamedTextureId first = rig.Add(AssetOf(1), AllMips, TailMips);
    rig.streamer.SetFixedMips(first, AllMips);
    rig.transfer.device.SetStreamedCapacity(rig.LiveBytes() + 1);
    for (uint32 tick = 0; tick < 20 && rig.Stats().memoryRests == 0; ++tick) {
        rig.Tick();
    }

    REQUIRE(rig.Stats().memoryRests == 1);
    rig.streamer.Remove(first);
    rig.transfer.device.SetStreamedCapacity(0);
    const StreamedTextureId second = rig.Add(AssetOf(2), AllMips, TailMips);
    rig.streamer.SetFixedMips(second, AllMips);
    rig.Settle();
    CHECK(rig.Stats().memoryRests == 0);
    CHECK(rig.streamer.ResidentMips(second) == AllMips);
}

// 장치를 잃으면 진행 중이던 전송은 모두 끝나고 새 전송은 시작하지 않는다. 그 mip의 실패로 적지
// 않는다.
TEST(TextureStreamer_LostDeviceStopsStreaming) {
    for (const bool reading : {false, true}) {
        MemoryRig rig;
        rig.mips.source.immediate = !reading;
        StreamedTextureId textures[4];
        TextureUserId users[4];
        for (uint32 index = 0; index < 4; ++index) {
            textures[index] = rig.Add(AssetOf(index + 1), AllMips, TailMips);
            users[index] = rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
        }

        rig.streamer.SetFixedMips(textures[0], AllMips);
        for (uint32 tick = 0; tick < 20 && rig.mips.opened < 4; ++tick) {
            rig.streamer.Tick(rig.input);
        }

        REQUIRE(rig.mips.opened >= 1);
        CHECK(!reading || rig.streamer.SettlingTextures() != 0);
        CHECK(!reading || !rig.streamer.IsUserSettled(users[1], {}));
        rig.transfer.device.SetCreateTextureError(ErrorCode::Destroyed);
        rig.transfer.device.InjectLost();
        const uint32 opened = rig.mips.opened;
        rig.mips.source.immediate = true;
        rig.mips.source.CompleteAll();
        for (uint32 tick = 0; tick < 60; ++tick) {
            rig.streamer.Tick(rig.input);
            rig.transfer.Drain();
        }

        CHECK(rig.mips.opened == opened);
        CHECK(rig.Stats().transfers.active == 0 && rig.Stats().transfers.stagingBytes == 0);
        CHECK(!rig.streamer.HasFixedFailed(textures[0]));
        CHECK(rig.Stats().fixedFailed == 0 && rig.Stats().deviceMemoryFailures == 0);
        // 기다리는 쪽이 끝없이 기다리지 않는다.
        CHECK(rig.streamer.SettlingTextures() == 0);
        for (const TextureUserId user : users) {
            CHECK(rig.streamer.IsUserSettled(user, {}));
        }
    }
}

} // namespace texture_streamer_memory_tests_file
