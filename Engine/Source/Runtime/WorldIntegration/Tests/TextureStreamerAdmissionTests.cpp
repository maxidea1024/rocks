#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <RenderData/TextureStreamingSettings.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::texture_streamer_test;
// 전송을 시작하기 전에 실제 장치 메모리를 보는 시험이다(Docs/Design/TextureStreaming 5.10.3절).
namespace texture_streamer_admission_tests_file {

namespace {

constexpr uint32 AllMips = 11;
constexpr uint32 TailMips = 4;

// RGBA8 정사각 텍스처의 작은 mip mips개가 차지하는 바이트다.
constexpr uint64 BytesOf(uint32 mips) noexcept {
    uint64 bytes = 0;
    for (uint32 mip = 0; mip < mips; ++mip) {
        bytes += (uint64{4} << mip) << mip;
    }

    return bytes;
}

// 여유분을 빼면 bytes가 남는 풀이다.
uint64 PoolFor(const StreamerRig& rig, uint64 bytes) noexcept {
    return bytes + rig.settings.marginBytes;
}

graphics::DeviceMemoryUsage UsageOf(StreamerRig& rig) noexcept {
    return rig.transfer.device.QueryMemoryUsage();
}

} // namespace

// 물체가 번갈아 가까워져 오르내림이 겹쳐도, 장치가 쓰는 것과 곧 만들 것의 합이 상한을 넘지 않는다.
TEST(TextureStreamer_LiveMemoryStaysUnderTheCeiling) {
    StreamerRig rig;
    rig.settings.temporaryBytes = 2 * BytesOf(AllMips);
    rig.settings.poolBytes = PoolFor(rig, 3 * BytesOf(AllMips));
    rig.settings.visibleFrames = 0;
    rig.Configure();
    constexpr uint32 Count = 8;
    TextureUserId users[Count];
    StreamedTextureId textures[Count];
    for (uint32 index = 0; index < Count; ++index) {
        textures[index] = rig.Add(AssetOf(index + 1), AllMips, TailMips);
        users[index] = rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
    }

    uint64 peak = 0;
    uint32 grown = 0;
    for (uint32 tick = 0; tick < 240; ++tick) {
        // 여섯 Tick마다 가까운 물체 셋이 바뀐다.
        for (uint32 index = 0; tick % 6 == 0 && index < Count; ++index) {
            const bool isNear = (index + tick / 6) % Count < 3;
            REQUIRE(rig.streamer.MoveUser(users[index], StreamerRig::At(isNear ? 1.0 : 1000.0)));
        }

        rig.streamer.Tick(rig.input);
        const uint64 promised = rig.streamer.Stats().transfers.promisedBytes;
        const uint64 live = UsageOf(rig).streamedTextureBytes;
        CHECK(live + promised <= rig.streamer.Stats().memoryCeiling);
        peak = live + promised > peak ? live + promised : peak;
        rig.transfer.Drain();
        CHECK(rig.transfer.lane.PostResource(texture_streamer_test::FrameEnd{},
                                             &StreamerRig::EndFrameOnLane));
        rig.transfer.Drain();
        for (const StreamedTextureId texture : textures) {
            grown += rig.streamer.ResidentMips(texture) == AllMips ? 1u : 0u;
        }
    }

    // 정말로 오르내렸다.
    CHECK(grown != 0 && peak > BytesOf(AllMips));
}

// 바꾼 옛 텍스처를 GPU가 아직 쓰면 그만큼 자리가 없다. 다 쓴 뒤에 올린다.
TEST(TextureStreamer_GrowthWaitsForRetiredTextures) {
    StreamerRig rig;
    rig.settings.temporaryBytes = 64;
    rig.settings.poolBytes = PoolFor(rig, BytesOf(AllMips) + 2 * BytesOf(TailMips));
    rig.settings.visibleFrames = 0;
    rig.Configure();
    const StreamedTextureId first = rig.Add(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId second = rig.Add(AssetOf(2), AllMips, TailMips);
    const TextureUserId firstUser = rig.Use(AssetOf(1), 1.0, 1024.0f);
    const TextureUserId secondUser = rig.Use(AssetOf(2), 1000.0, 8.0f);
    rig.Settle();
    REQUIRE(rig.streamer.ResidentMips(first) == AllMips);
    REQUIRE(rig.streamer.ResidentMips(second) == TailMips);

    // 그리는 프레임이 없어 아무도 제출하지 않은 다른 업로드다.
    const render::RenderHandle other =
        rig.transfer.AddTexture(streaming::transfer_test::TextureOf(1, 1, 1), 1);
    rig.transfer.device.HoldCompletions(true);
    const TextureUse little{.texture = AssetOf(1), .texelFactor = 8.0f};
    const TextureUse much{.texture = AssetOf(2), .texelFactor = 1024000.0f};
    REQUIRE(rig.streamer.SetUses(firstUser, Span<const TextureUse>(&little, 1)));
    REQUIRE(rig.streamer.SetUses(secondUser, Span<const TextureUse>(&much, 1)));
    for (uint32 tick = 0; tick < 40; ++tick) {
        rig.streamer.Tick(rig.input);
        rig.transfer.PassLane();
    }

    CHECK(rig.streamer.ResidentMips(first) < AllMips);
    CHECK(UsageOf(rig).retiringStreamedBytes >= BytesOf(AllMips));
    CHECK(rig.streamer.ResidentMips(second) == TailMips);
    CHECK(!rig.streamer.IsSettled());

    // 다 쓴 텍스처를 기다리는 동안에는 쌓인 업로드를 제출해, 끝났는지 알아볼 기회를 만든다.
    const uint64 submitted = rig.transfer.device.LastSubmittedFence().value;
    constexpr uint8 Texel[4] = {};
    auto texel = render::RenderBlob::TryCopy(rig.transfer.allocator, Span<const uint8>(Texel, 4));
    REQUIRE(texel);
    REQUIRE(rig.transfer.lane.UpdateTextureRegion(other, 0, {.width = 1, .height = 1}, 4,
                                                  Move(texel.Value())));
    rig.streamer.Tick(rig.input);
    rig.transfer.PassLane();
    CHECK(rig.transfer.device.LastSubmittedFence().value > submitted);
    rig.transfer.device.HoldCompletions(false);
    rig.transfer.device.CompleteAll();
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(second) == AllMips);
}

// 풀을 크게 줄이면 쓰는 양이 상한보다 크지만, 내림 여럿이 함께 나간다.
TEST(TextureStreamer_ShrinksStartTogetherAfterALargeCut) {
    StreamerRig rig;
    constexpr uint32 Count = 7;
    rig.settings.temporaryBytes = 4 * BytesOf(AllMips);
    rig.Configure();
    for (uint32 index = 0; index < Count; ++index) {
        rig.AddWhole(AssetOf(index + 1), AllMips, TailMips);
        rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
    }

    rig.Settle();
    REQUIRE(UsageOf(rig).streamedTextureBytes == Count * BytesOf(AllMips));
    rig.settings.temporaryBytes = BytesOf(AllMips);
    rig.settings.poolBytes = PoolFor(rig, BytesOf(AllMips));
    rig.Configure();
    usize together = 0;
    for (uint32 tick = 0; tick < 4; ++tick) {
        rig.Tick();
        const usize active = rig.streamer.Stats().transfers.active;
        together = active > together ? active : together;
    }

    CHECK(together > 1);
    rig.Settle();
    CHECK(UsageOf(rig).streamedTextureBytes <= BytesOf(AllMips));
}

// 새 텍스처가 옛것과 함께 있으면 상한을 넘는 것도 혼자 나간다. 그러지 않으면 끝내 올라오지 않는다.
TEST(TextureStreamer_OversizedGrowthGoesAlone) {
    for (const bool fixed : {false, true}) {
        StreamerRig rig;
        rig.settings.temporaryBytes = 64;
        rig.settings.poolBytes = PoolFor(rig, BytesOf(AllMips) + 64);
        rig.Configure();
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, AllMips - 1);
        desc.plan = streaming::residency_test::SquareTexture(AllMips, TailMips, 4);
        const StreamedTextureId texture = rig.Add(desc);
        if (fixed) {
            rig.streamer.SetFixedMips(texture, AllMips);
        } else {
            rig.Use(AssetOf(1), 1.0, 1024.0f);
        }

        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == AllMips);
    }
}

// 스트리밍을 끈 장면처럼 고정분이 풀보다 크면 기다려도 자리가 나지 않는다. 한 줄로 서지 않는다.
TEST(TextureStreamer_FixedTexturesLargerThanThePoolGoTogether) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    constexpr uint32 Count = 12;
    rig.settings.temporaryBytes = 2 * BytesOf(9);
    rig.settings.poolBytes = PoolFor(rig, BytesOf(9));
    rig.Configure();
    for (uint32 index = 0; index < Count; ++index) {
        rig.streamer.SetFixedMips(rig.Add(AssetOf(index + 1), 9, 3), 9);
    }

    rig.Tick();
    const usize first = rig.streamer.Stats().transfers.active;
    CHECK(first == Count);
    rig.mips.source.CompleteAll();
    rig.Settle();
    CHECK(UsageOf(rig).streamedTextureBytes == Count * BytesOf(9));
}

// 자리가 끝내 나지 않는지는 계획이 아무리 줄여도 남는 꼬리까지 넣어 정한다. 등록을 지우면 그
// 꼬리는 더 세지 않는다.
TEST(TextureStreamer_FixedRoomCountsThePlannedTails) {
    for (const bool tailsStay : {true, false}) {
        StreamerRig rig;
        rig.mips.source.immediate = false;
        rig.settings.temporaryBytes = BytesOf(7);
        rig.settings.poolBytes = PoolFor(rig, 3 * BytesOf(7) + BytesOf(3));
        rig.Configure();
        for (uint32 index = 0; index < 7; ++index) {
            const StreamedTextureDesc desc = rig.Describe(AssetOf(index + 1), 9, 8);
            const StreamedTextureId planned = rig.Add(desc);
            if (!tailsStay) {
                rig.streamer.Remove(planned);
                REQUIRE(rig.transfer.lane.Retire(desc.handle));
            }
        }

        rig.Settle();
        constexpr uint32 Count = 4;
        for (uint32 index = 0; index < Count; ++index) {
            rig.streamer.SetFixedMips(rig.Add(AssetOf(index + 11), 7, 3), 7);
        }

        // 꼬리가 없으면 마지막 하나만 옛 텍스처들이 돌아오기를 기다린다.
        rig.Tick();
        CHECK(rig.streamer.Stats().transfers.active == (tailsStay ? Count : Count - 1));
        for (uint32 tick = 0; tick < 40 && !rig.streamer.IsSettled(); ++tick) {
            rig.mips.source.CompleteAll();
            rig.Tick();
        }

        CHECK(rig.streamer.IsSettled());
    }
}

// 고정 목표가 메모리를 기다리는 동안 계획은 새로 올리지 않고, 계획이 줄어든 자리로 고정 목표가
// 올라간다. 계산을 여러 Tick마다 거두면 앞 내림은 끝났고 미룬 내림은 아직 시작하지 않은 때가 있다.
// 그때도 혼자 앞서 나가지 않는다.
TEST(TextureStreamer_FixedGrowthTakesRoomFromThePlan) {
    constexpr uint32 Count = 8;
    for (const uint32 framesPerUpdate : {1u, 8u}) {
        StreamerRig rig;
        rig.settings.framesPerUpdate = framesPerUpdate;
        rig.settings.temporaryBytes = BytesOf(AllMips - 1);
        rig.settings.poolBytes = PoolFor(rig, Count * BytesOf(AllMips) + 6 * BytesOf(TailMips));
        rig.Configure();
        StreamedTextureId planned[Count];
        for (uint32 index = 0; index < Count; ++index) {
            planned[index] = rig.Add(AssetOf(index + 1), AllMips, TailMips);
            rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
        }

        rig.Settle();
        for (const StreamedTextureId texture : planned) {
            REQUIRE(rig.streamer.ResidentMips(texture) == AllMips);
        }

        // 계획의 텍스처 여럿을 한 mip씩 내려야 들어간다. 내림은 상한 때문에 하나씩 나간다.
        const StreamedTextureId fixed = rig.Add(AssetOf(Count + 1), AllMips + 1, TailMips);
        rig.streamer.SetFixedMips(fixed, AllMips + 1);
        for (uint32 tick = 0; tick < 400 && !rig.streamer.IsSettled(); ++tick) {
            rig.streamer.Tick(rig.input);
            const streaming::MipTransferStats transfers = rig.streamer.Stats().transfers;
            // 내림은 쓰는 양을 보지 않으므로, 상한까지 올린 뒤의 마지막 내림이 임시 몫만큼 더 쓴다.
            CHECK(UsageOf(rig).streamedTextureBytes + transfers.promisedBytes <=
                  rig.streamer.Stats().memoryCeiling + rig.settings.temporaryBytes);
            rig.transfer.Drain();
            CHECK(rig.transfer.lane.PostResource(texture_streamer_test::FrameEnd{},
                                                 &StreamerRig::EndFrameOnLane));
            rig.transfer.Drain();
        }

        CHECK(rig.streamer.IsSettled());
        CHECK(rig.streamer.ResidentMips(fixed) == AllMips + 1);
    }
}

// 그리는 프레임이 없어도 다 쓴 옛 텍스처를 돌려받아 이어서 올린다.
TEST(TextureStreamer_WaitingGrowthReclaimsWithoutFrames) {
    StreamerRig rig;
    rig.settings.temporaryBytes = 64;
    rig.settings.poolBytes = PoolFor(rig, 2 * BytesOf(9) + 64);
    rig.Configure();
    StreamedTextureId textures[2];
    for (uint32 index = 0; index < 2; ++index) {
        textures[index] = rig.Add(AssetOf(index + 1), 9, 8);
        rig.streamer.SetFixedMips(textures[index], 9);
    }

    for (uint32 tick = 0; tick < 60 && !rig.streamer.IsSettled(); ++tick) {
        rig.streamer.Tick(rig.input);
        rig.transfer.PassLane();
    }

    CHECK(rig.streamer.ResidentMips(textures[0]) == 9);
    CHECK(rig.streamer.ResidentMips(textures[1]) == 9);
}

// 설정의 프레임당 상한이 전송 큐까지 간다.
TEST(TextureStreamer_AppliesTheUploadLimits) {
    struct Case {
        uint32 uploads;
        uint32 mebibytes;
        usize perTick;
    };
    // 새 mip은 하나에 약 5.3 MiB다.
    const Case cases[] = {{0, 0, 4}, {1, 0, 1}, {3, 0, 3}, {0, 11, 2}, {0, 1, 1}};
    for (const Case& each : cases) {
        StreamerRig rig;
        render::TextureStreamingSettings settings;
        settings.vramPercent = 0;
        settings.framesPerUpdate = 1;
        settings.maxUploadsPerFrame = each.uploads;
        settings.uploadMebibytesPerFrame = each.mebibytes;
        REQUIRE(rig.streamer.ApplySettings(settings));
        for (uint32 index = 0; index < 4; ++index) {
            rig.streamer.SetFixedMips(rig.Add(AssetOf(index + 1), AllMips, TailMips), AllMips);
        }

        usize most = 0;
        usize total = 0;
        for (uint32 tick = 0; tick < 12; ++tick) {
            rig.Tick();
            const usize changed = rig.streamer.Changes().Size();
            most = changed > most ? changed : most;
            total += changed;
        }

        CHECK(total == 4);
        CHECK(most == each.perTick);
    }
}

// 횟수가 바뀌면 전에 읽지 못한 것을 다시 읽는다. 같은 횟수는 다시 하지 않는다.
TEST(TextureStreamer_RetryRequestClearsFailures) {
    StreamerRig rig;
    render::TextureStreamingSettings settings;
    settings.vramPercent = 0;
    settings.framesPerUpdate = 1;
    REQUIRE(rig.streamer.ApplySettings(settings));
    rig.mips.openError = ErrorCode::NotFound;
    const StreamedTextureId fixed = rig.Add(AssetOf(1), AllMips, TailMips);
    rig.streamer.SetFixedMips(fixed, AllMips);
    const StreamedTextureId planned = rig.Add(AssetOf(2), AllMips, TailMips);
    rig.Use(AssetOf(2), 1.0, 1024.0f);
    rig.Settle();
    CHECK(rig.streamer.HasFixedFailed(fixed));
    // 실패해 멈춘 것은 계획의 자리를 잡아 두지 않는다.
    CHECK(rig.streamer.Stats().fixedBytes == BytesOf(TailMips));
    rig.mips.openError = ErrorCode::None;
    REQUIRE(rig.streamer.ApplySettings(settings));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(fixed) == TailMips);
    CHECK(rig.streamer.ResidentMips(planned) == TailMips);

    ++settings.retryRequests;
    REQUIRE(rig.streamer.ApplySettings(settings));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(fixed) == AllMips);
    CHECK(rig.streamer.ResidentMips(planned) == AllMips);
}

} // namespace texture_streamer_admission_tests_file
