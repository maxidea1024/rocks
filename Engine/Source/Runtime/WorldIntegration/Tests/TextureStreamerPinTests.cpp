#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::texture_streamer_test;
// 텍스처의 pin을 정하고 답하는 시험이다(Docs/Design/TextureStreaming 5.10.4절).
namespace texture_streamer_pin_tests_file {

namespace {

constexpr uint32 AllMips = 11;
constexpr uint32 TailMips = 4;

uint64 BytesOf(uint32 mips) noexcept {
    return streaming::residency_test::SquareTexture(AllMips, TailMips, 4).BytesFor(mips);
}

// 텍스처 하나는 다 올리고, 나머지 others개는 꼬리만 올릴 수 있는 풀이다.
void UsePoolForOne(StreamerRig& rig, uint32 others) noexcept {
    rig.settings.marginBytes = 0;
    rig.settings.poolBytes = BytesOf(AllMips) + others * BytesOf(TailMips);
    rig.settings.visibleFrames = 0;
    rig.Configure();
}

TexturePinId PinOf(StreamerRig& rig, const TexturePinDesc& desc) noexcept {
    auto pin = rig.streamer.Pin(desc);
    CHECK(pin);
    return pin ? pin.Value() : TexturePinId{};
}

TexturePinState StateOf(const StreamerRig& rig, TexturePinId pin) noexcept {
    return rig.streamer.PinStatus(pin).state;
}

} // namespace

// 아무도 쓰지 않는 텍스처를 올린다. Ready이면 handle의 장치 텍스처가 정말 그 mip을 갖는다.
TEST(TextureStreamer_PinLoadsAnUnusedTexture) {
    StreamerRig rig;
    const StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId texture = rig.Add(desc);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == TailMips);

    rig.mips.source.immediate = false;
    const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = 9});
    CHECK(!pin.IsNull() && rig.streamer.Stats().pins == 1);
    REQUIRE(rig.streamer.FindPin(pin) != nullptr);
    CHECK(rig.streamer.FindPin(pin)->mips == 9);
    CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
    CHECK(rig.streamer.PinStatus(pin).mips == 0 && !rig.streamer.PinStatus(pin).wasApproved);
    CHECK(!rig.streamer.IsSettled());
    rig.Tick(6);
    CHECK(StateOf(rig, pin) == TexturePinState::Loading);
    CHECK(rig.streamer.PinStatus(pin).mips == 9 && rig.streamer.PinStatus(pin).wasApproved);
    CHECK(rig.DeviceMips(desc.handle) == TailMips);

    rig.mips.source.immediate = true;
    rig.mips.source.CompleteAll();
    for (uint32 tick = 0; tick < 40 && StateOf(rig, pin) != TexturePinState::Ready; ++tick) {
        CHECK(StateOf(rig, pin) == TexturePinState::Loading);
        rig.Tick();
    }

    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.DeviceMips(desc.handle) == 9);
    rig.Settle();
    CHECK(rig.DeviceMips(desc.handle) == 9);
    CHECK(rig.streamer.Stats().plan.pinnedBytes == BytesOf(9) - BytesOf(TailMips));

    rig.streamer.Unpin(pin);
    CHECK(StateOf(rig, pin) == TexturePinState::Released);
    CHECK(rig.streamer.FindPin(pin) == nullptr && rig.streamer.Stats().pins == 0);
    rig.streamer.Unpin(pin);
    rig.Settle();
    CHECK(rig.streamer.Stats().plan.pinnedBytes == 0);
}

// 자리가 모자라면 거절하고, 자리가 나면 다시 승인한다. 더 급한 pin이 오면 있던 자리를 잃는다.
TEST(TextureStreamer_PinLosesAndRegainsItsRoom) {
    StreamerRig rig;
    UsePoolForOne(rig, 1);
    const StreamedTextureId first = rig.Add(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId second = rig.Add(AssetOf(2), AllMips, TailMips);
    const TexturePinId strong = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips, .priority = 1});
    const TexturePinId weak = PinOf(rig, {.texture = AssetOf(2), .mips = AllMips});
    rig.Settle();
    CHECK(StateOf(rig, strong) == TexturePinState::Ready);
    CHECK(StateOf(rig, weak) == TexturePinState::Rejected);
    CHECK(rig.streamer.PinStatus(weak).mips == AllMips);
    CHECK(!rig.streamer.PinStatus(weak).wasApproved);
    CHECK(rig.streamer.ResidentMips(second) == TailMips);

    rig.streamer.Unpin(strong);
    rig.Settle();
    CHECK(StateOf(rig, weak) == TexturePinState::Ready);
    CHECK(rig.streamer.ResidentMips(first) < AllMips);

    // 우선순위가 같은 새 pin은 자리를 빼앗지 못한다. 등록한 에셋의 차례와 상관이 없다.
    const TexturePinId equal = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips});
    rig.Settle();
    CHECK(StateOf(rig, weak) == TexturePinState::Ready);
    CHECK(StateOf(rig, equal) == TexturePinState::Rejected);
    rig.streamer.Unpin(weak);
    rig.Settle();
    CHECK(StateOf(rig, equal) == TexturePinState::Ready);
    const TexturePinId back = PinOf(rig, {.texture = AssetOf(2), .mips = AllMips});
    rig.Settle();
    CHECK(StateOf(rig, equal) == TexturePinState::Ready);
    CHECK(StateOf(rig, back) == TexturePinState::Rejected);

    const TexturePinId urgent = PinOf(rig, {.texture = AssetOf(2), .mips = AllMips, .priority = 5});
    rig.Settle();
    CHECK(StateOf(rig, urgent) == TexturePinState::Ready);
    CHECK(StateOf(rig, equal) == TexturePinState::Rejected);
    CHECK(rig.streamer.PinStatus(equal).wasApproved);
    CHECK(rig.streamer.ResidentMips(first) < AllMips);
}

// 내리는 중인 텍스처는 장치에 그 mip이 아직 있어도 Ready가 아니다. 내린 뒤 다시 올라와야 한다.
TEST(TextureStreamer_PinDoesNotCountMipsBeingDropped) {
    StreamerRig rig;
    rig.settings.poolBytes = 1;
    rig.Configure();
    const StreamedTextureId texture = rig.AddWhole(AssetOf(1), 8, TailMips);
    bool shrinking = false;
    for (uint32 tick = 0; tick < 20 && !shrinking; ++tick) {
        rig.Tick();
        shrinking = rig.streamer.KeptMips(texture) < rig.streamer.ResidentMips(texture);
    }

    REQUIRE(shrinking);
    rig.streamer.SetFixedMips(texture, 8);
    const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = 8});
    CHECK(rig.streamer.ResidentMips(texture) == 8);
    CHECK(StateOf(rig, pin) == TexturePinState::Loading);
    rig.Settle();
    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.streamer.ResidentMips(texture) == 8);
}

// 텍스처보다 먼저 넣은 pin은 등록을 기다린다. 등록이 지워지면 다시 기다린다.
TEST(TextureStreamer_PinWaitsForItsTexture) {
    StreamerRig rig;
    const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = 9});
    rig.Settle();
    CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(rig.streamer.PinStatus(pin).wasApproved == (round != 0));
        const StreamedTextureId texture = rig.Add(AssetOf(1), AllMips, TailMips);
        CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
        rig.Settle();
        CHECK(StateOf(rig, pin) == TexturePinState::Ready);
        CHECK(rig.streamer.ResidentMips(texture) == 9);
        rig.streamer.Remove(texture);
        CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
        CHECK(rig.streamer.PinStatus(pin).mips == 0);
        rig.Settle();
    }
}

// 기한은 계산이 쉬는 동안에도 흐른다. 지나면 자리를 돌려준다.
TEST(TextureStreamer_PinExpiresWhileResting) {
    StreamerRig rig;
    UsePoolForOne(rig, 1);
    rig.Add(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId seen = rig.Add(AssetOf(2), AllMips, TailMips);
    rig.Use(AssetOf(2), 1.0, 1024.0f);
    constexpr uint32 Frames = 120;
    const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips, .frames = Frames});
    for (uint32 tick = 0; tick < Frames; ++tick) {
        rig.Tick();
        CHECK(StateOf(rig, pin) != TexturePinState::Released);
    }

    CHECK(rig.streamer.IsSettled() && StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.streamer.ResidentMips(seen) == TailMips);
    rig.Tick();
    CHECK(StateOf(rig, pin) == TexturePinState::Released && rig.streamer.Stats().pins == 0);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(seen) == AllMips);
}

// 고정 목표인 등록의 pin은 예산을 보지 않고 바로 정한다. 고정이 풀리면 그때부터 예산을 받는다.
TEST(TextureStreamer_FixedTexturesAnswerTheirPins) {
    StreamerRig rig;
    UsePoolForOne(rig, 1);
    rig.streamer.SetEnabled(false);
    const StreamedTextureId first = rig.Add(AssetOf(1), AllMips, TailMips);
    const StreamedTextureId second = rig.Add(AssetOf(2), AllMips, TailMips);
    const TexturePinId strong = PinOf(rig, {.texture = AssetOf(1), .mips = 20, .priority = 1});
    const TexturePinId weak = PinOf(rig, {.texture = AssetOf(2), .mips = AllMips});
    CHECK(StateOf(rig, strong) == TexturePinState::Loading);
    CHECK(rig.streamer.PinStatus(strong).mips == AllMips);
    rig.Settle();
    CHECK(StateOf(rig, strong) == TexturePinState::Ready);
    CHECK(StateOf(rig, weak) == TexturePinState::Ready);
    CHECK(rig.streamer.Stats().plan.pinnedBytes == 0);

    rig.streamer.SetEnabled(true);
    rig.Settle();
    CHECK(StateOf(rig, strong) == TexturePinState::Ready);
    CHECK(StateOf(rig, weak) == TexturePinState::Rejected);
    CHECK(rig.streamer.PinStatus(weak).wasApproved);
    CHECK(rig.streamer.ResidentMips(first) == AllMips);
    CHECK(rig.streamer.ResidentMips(second) < AllMips);

    // 목표보다 큰 요구는 이루어질 수 없다.
    rig.streamer.Unpin(strong);
    rig.streamer.SetFixedMips(second, 8);
    const TexturePinId small = PinOf(rig, {.texture = AssetOf(2), .mips = 8});
    rig.Settle();
    CHECK(StateOf(rig, small) == TexturePinState::Ready);
    CHECK(rig.streamer.ResidentMips(second) == 8);
    CHECK(StateOf(rig, weak) == TexturePinState::Rejected);
    rig.streamer.SetFixedMips(second, 0);
    rig.Settle();
    CHECK(StateOf(rig, weak) == TexturePinState::Ready);
}

// 읽지 못하면 Failed다. 이미 있는 mip까지의 요구는 그대로 된다. 다시 시도하게 하면 올라온다.
TEST(TextureStreamer_PinReportsUnreadableMips) {
    for (const bool enabled : {false, true}) {
        StreamerRig rig;
        rig.streamer.SetEnabled(enabled);
        rig.Add(AssetOf(1), AllMips, TailMips);
        rig.mips.openError = ErrorCode::IoError;
        const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = 9});
        const TexturePinId tail = PinOf(rig, {.texture = AssetOf(1), .mips = TailMips});
        rig.Settle();
        CHECK(StateOf(rig, pin) == TexturePinState::Failed);
        CHECK(rig.streamer.PinStatus(pin).mips == 9);
        CHECK(StateOf(rig, tail) == TexturePinState::Ready);

        rig.mips.openError = ErrorCode::None;
        rig.streamer.ClearFailures();
        rig.Settle();
        CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    }
}

// 선택 mip이 든 요구는 필수 mip을 거쳐 선택 mip까지 올라와야 Ready다. 읽지 못하면 Failed이고, 답은
// 고정이든 아니든 같다. 설치하지 않은 선택 mip은 요구에서 뺀다.
TEST(TextureStreamer_PinReachesOptionalMips) {
    for (const bool isFixed : {false, true}) {
        for (const bool readable : {false, true}) {
            StreamerRig rig;
            StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, TailMips);
            desc.plan.optionalMips = 2;
            desc.plan.optionalMipsAvailable = true;
            desc.fixedMips = isFixed ? AllMips : 0;
            rig.mips.source.failPart = readable ? ~0u : 0u;
            const StreamedTextureId texture = rig.Add(desc);
            const TexturePinId whole = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips});
            const TexturePinId required = PinOf(rig, {.texture = AssetOf(1), .mips = 9});
            for (uint32 tick = 0; tick < 60; ++tick) {
                rig.Tick();
                CHECK(StateOf(rig, whole) != TexturePinState::Ready ||
                      rig.streamer.ResidentMips(texture) == AllMips);
            }

            CHECK(StateOf(rig, whole) ==
                  (readable ? TexturePinState::Ready : TexturePinState::Failed));
            CHECK(rig.streamer.PinStatus(whole).mips == AllMips);
            CHECK(StateOf(rig, required) == TexturePinState::Ready);
        }

        StreamerRig rig;
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, TailMips);
        desc.plan.optionalMips = 2;
        desc.fixedMips = isFixed ? AllMips : 0;
        rig.Add(desc);
        const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips});
        rig.Settle();
        CHECK(StateOf(rig, pin) == TexturePinState::Ready);
        CHECK(rig.streamer.PinStatus(pin).mips == 9);
    }
}

// 품질 등급이 정한 크기는 고정된 텍스처의 pin도 넘지 않는다.
TEST(TextureStreamer_PinStaysUnderTheGroupLimit) {
    for (const bool enabled : {false, true}) {
        StreamerRig rig;
        rig.streamer.SetEnabled(enabled);
        REQUIRE(rig.streamer.SetGroupLevels({.quality = 0}));
        StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, TailMips);
        desc.group.qualitySizes[0] = 256;
        const StreamedTextureId texture = rig.Add(desc);
        const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips});
        rig.Settle();
        CHECK(StateOf(rig, pin) == TexturePinState::Ready);
        CHECK(rig.streamer.PinStatus(pin).mips == 9);
        CHECK(rig.streamer.ResidentMips(texture) == 9);
    }
}

// 다시 저장한 텍스처의 새 판에도 이어진다. 새 판의 계산이 끝날 때까지는 정하지 않은 것이다.
TEST(TextureStreamer_PinFollowsTheNewVersion) {
    StreamerRig rig;
    const StreamedTextureId current = rig.Add(AssetOf(1), AllMips, TailMips);
    const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips});
    rig.Settle();
    REQUIRE(StateOf(rig, pin) == TexturePinState::Ready);

    StreamedTextureDesc desc = rig.Describe(AssetOf(1), AllMips, TailMips);
    desc.primary = false;
    const StreamedTextureId next = rig.Add(desc);
    rig.Settle();
    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.streamer.ResidentMips(next) == TailMips);
    rig.streamer.MakePrimary(next);
    rig.streamer.Remove(current);
    CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
    CHECK(rig.streamer.PinStatus(pin).wasApproved);
    rig.Settle();
    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.DeviceMips(desc.handle) == AllMips);
}

// 계산이 도는 동안 놓은 pin의 답은, 같은 자리를 다시 쓴 새 pin의 것이 아니다.
TEST(TextureStreamer_PinReleasedDuringACycle) {
    StreamerRig rig;
    rig.settings.framesPerUpdate = 4;
    rig.Configure();
    const StreamedTextureId texture = rig.Add(AssetOf(1), AllMips, TailMips);
    const TexturePinId old = PinOf(rig, {.texture = AssetOf(1), .mips = AllMips});
    rig.Tick();
    rig.streamer.Unpin(old);
    const TexturePinId fresh = PinOf(rig, {.texture = AssetOf(1), .mips = 7});
    CHECK(fresh.slot.index == old.slot.index);
    rig.Tick(4);
    CHECK(StateOf(rig, old) == TexturePinState::Released);
    CHECK(StateOf(rig, fresh) == TexturePinState::Waiting);
    rig.Settle();
    CHECK(StateOf(rig, fresh) == TexturePinState::Ready);
    CHECK(rig.streamer.PinStatus(fresh).mips == 7);
    CHECK(rig.streamer.ResidentMips(texture) >= 7);
}

// 카메라가 계속 움직여 보이는 텍스처가 전송 자리를 다 써도, pin의 텍스처가 올라오고 그대로 남는다.
TEST(TextureStreamer_PinArrivesWhileTheViewMoves) {
    StreamerRig rig;
    constexpr uint32 Count = 8;
    rig.settings.temporaryBytes = 2 * BytesOf(AllMips);
    rig.settings.marginBytes = 0;
    rig.settings.poolBytes = 4 * BytesOf(AllMips);
    rig.settings.visibleFrames = 0;
    rig.Configure();
    TextureUserId users[Count];
    for (uint32 index = 0; index < Count; ++index) {
        rig.Add(AssetOf(index + 1), AllMips, TailMips);
        users[index] = rig.Use(AssetOf(index + 1), 1.0, 1024.0f);
    }

    rig.Add(AssetOf(100), AllMips, TailMips);
    const TexturePinId pin = PinOf(rig, {.texture = AssetOf(100), .mips = AllMips});
    uint32 arrival = 0;
    for (uint32 tick = 1; tick <= 120; ++tick) {
        for (uint32 index = 0; tick % 3 == 0 && index < Count; ++index) {
            const bool isNear = (index + tick / 3) % Count < 3;
            REQUIRE(rig.streamer.MoveUser(users[index], StreamerRig::At(isNear ? 1.0 : 1000.0)));
        }

        rig.Tick();
        CHECK(!rig.streamer.IsSettled());
        const bool ready = StateOf(rig, pin) == TexturePinState::Ready;
        CHECK(ready || arrival == 0);
        arrival = ready && arrival == 0 ? tick : arrival;
    }

    CHECK(arrival != 0 && arrival <= 60);
}

// worker가 계산하든 게임 lane이 하든 Tick마다의 답이 같다.
TEST(TextureStreamer_WorkersDoNotChangeThePins) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    REQUIRE(scheduler.Start());
    {
        StreamerRig inlined;
        StreamerRig threaded(&scheduler);
        StreamerRig* const rigs[2] = {&inlined, &threaded};
        TexturePinId pins[2][3];
        for (uint32 which = 0; which < 2; ++which) {
            StreamerRig& rig = *rigs[which];
            UsePoolForOne(rig, 2);
            rig.settings.framesPerUpdate = 3;
            rig.Configure();
            for (uint32 index = 0; index < 3; ++index) {
                rig.Add(AssetOf(index + 1), AllMips, TailMips);
                pins[which][index] = PinOf(rig, {.texture = AssetOf(index + 1),
                                                 .mips = AllMips - index,
                                                 .priority = static_cast<int32>(index % 2),
                                                 .frames = 20 + 20 * index});
            }
        }

        uint32 ready = 0;
        for (uint32 tick = 0; tick < 80; ++tick) {
            for (StreamerRig* const rig : rigs) {
                rig->Tick();
            }

            for (uint32 index = 0; index < 3; ++index) {
                const TexturePinStatus left = inlined.streamer.PinStatus(pins[0][index]);
                const TexturePinStatus right = threaded.streamer.PinStatus(pins[1][index]);
                CHECK(left.state == right.state && left.mips == right.mips);
                CHECK(left.wasApproved == right.wasApproved);
                ready += left.state == TexturePinState::Ready ? 1u : 0u;
            }
        }

        CHECK(ready != 0);
    }

    CHECK(scheduler.Shutdown());
}

// 할당이 하나씩 실패해도 메모리가 돌아오면 pin이 이루어진다.
TEST(TextureStreamer_PinRecoversFromEveryFailedAllocation) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 200; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator allocator(system);
        StreamerRig rig(nullptr, allocator);
        const StreamedTextureId texture = rig.Add(AssetOf(1), AllMips, TailMips);
        allocator.FailOnAttempt(attempt);
        const TexturePinDesc desc{.texture = AssetOf(1), .mips = 9};
        auto pin = rig.streamer.Pin(desc);
        if (!pin) {
            CHECK(pin.Error() == ErrorCode::OutOfMemory && rig.streamer.Stats().pins == 0);
            pin = rig.streamer.Pin(desc);
        }

        REQUIRE(pin);
        rig.Settle();
        CHECK(StateOf(rig, pin.Value()) == TexturePinState::Ready);
        CHECK(rig.streamer.ResidentMips(texture) == 9);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
    }

    CHECK(finished);
}

TEST(TextureStreamer_PinRejectsWrongInput) {
    StreamerRig rig;
    CHECK(rig.streamer.Pin({.texture = {}, .mips = 1}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.streamer.Pin({.texture = AssetOf(1)}).Error() == ErrorCode::InvalidArgument);
    CHECK(StateOf(rig, {}) == TexturePinState::Released && rig.streamer.FindPin({}) == nullptr);
    rig.streamer.Unpin({});
    CHECK(rig.streamer.Stats().pins == 0);
    rig.Add(AssetOf(1), AllMips, TailMips);
    const TexturePinId pin = PinOf(rig, {.texture = AssetOf(1), .mips = 9});
    rig.Tick();
    rig.streamer.Shutdown();
    CHECK(StateOf(rig, pin) == TexturePinState::Released && rig.streamer.Stats().pins == 0);
    CHECK(rig.streamer.Pin({.texture = AssetOf(1), .mips = 9}).Error() == ErrorCode::ShuttingDown);
}

} // namespace texture_streamer_pin_tests_file
