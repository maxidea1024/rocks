#include "MipTransferTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::streaming;
using namespace rocks::streaming::transfer_test;
// 전송을 렌더 lane에 넘기는 순서와 상한, 곧 만들 텍스처의 바이트를
// 본다(Docs/Design/TextureStreaming 5.10.3절).
namespace mip_transfer_limit_tests_file {

namespace {

using graphics::TextureDesc;
using render::RenderHandle;
using render::RenderLaneMode;
using render::RenderStreamPriority;

constexpr uint32 LimitMips = 7;
constexpr uint32 SmallMips = 5;
// 64×64 RGBA8의 위쪽 mip 둘(64×64, 32×32)이다.
constexpr uint64 NewMipBytes = (64 * 64 + 32 * 32) * 4;

struct LimitRig : TransferRig {
    LimitRig() noexcept
        : TransferRig(RenderLaneMode::Inline), full(TextureOf(64, 64, LimitMips)),
          source(allocator) {
        source.immediate = true;
    }

    MipTransferDesc Grow(RenderStreamPriority priority = RenderStreamPriority::Low) noexcept {
        MipTransferDesc desc =
            TransferOf(AddTexture(full, SmallMips), full, SmallMips, LimitMips, &source);
        desc.priority = priority;
        return desc;
    }

    MipTransferHandle Begin(const MipTransferDesc& desc) noexcept {
        auto begun = queue.Begin(desc);
        CHECK(begun);
        return begun ? begun.Value() : MipTransferHandle{};
    }

    // 프레임 하나를 돌고, 그동안 끝난 전송의 수를 준다.
    usize Frame() noexcept {
        const usize before = results.Size();
        CHECK(queue.Update(results));
        Drain();
        return results.Size() - before;
    }

    TextureDesc full;
    MipSource source;
};

} // namespace

// 급한 것을 먼저, 그 안에서는 시작한 순서로 넘긴다. 상한에 걸린 것은 staging을 쥐고 기다린다.
TEST(MipTransferLimits_UploadsInOrderUpToTheCount) {
    LimitRig rig;
    rig.queue.SetLimits({.maxUploads = 1});
    const MipTransferHandle low = rig.Begin(rig.Grow());
    const MipTransferHandle secondLow = rig.Begin(rig.Grow());
    const MipTransferHandle urgent = rig.Begin(rig.Grow(RenderStreamPriority::Normal));
    const MipTransferHandle secondUrgent = rig.Begin(rig.Grow(RenderStreamPriority::Normal));
    const MipTransferHandle order[] = {urgent, secondUrgent, low, secondLow};
    for (uint32 frame = 0; frame < 4; ++frame) {
        CHECK(rig.device.StagingStatistics().acquired == 4 - frame);
        REQUIRE(rig.Frame() == 1);
        CHECK(rig.results[frame].error == ErrorCode::None);
        CHECK(rig.results[frame].transfer == order[frame]);
    }

    // 상한을 없애면 모두 한 번에 넘긴다.
    rig.queue.SetLimits({});
    for (uint32 index = 0; index < 3; ++index) {
        rig.Begin(rig.Grow());
    }

    CHECK(rig.Frame() == 3);
}

// 자리 번호를 다시 써도 시작한 순서로 넘긴다.
TEST(MipTransferLimits_ReusedSlotsKeepTheOrder) {
    LimitRig rig;
    rig.queue.SetLimits({.maxUploads = 1});
    rig.Begin(rig.Grow());
    const MipTransferHandle second = rig.Begin(rig.Grow());
    REQUIRE(rig.Frame() == 1);
    // 앞의 자리에 들어간다.
    const MipTransferHandle third = rig.Begin(rig.Grow());
    REQUIRE(third.slot.index < second.slot.index);
    REQUIRE(rig.Frame() == 1);
    CHECK(rig.results[1].transfer == second);
    REQUIRE(rig.Frame() == 1);
    CHECK(rig.results[2].transfer == third);
}

// 바이트 상한은 합으로 본다. 상한보다 큰 것도 하나는 넘긴다.
TEST(MipTransferLimits_UploadsUpToTheBytes) {
    struct Case {
        uint64 bytes;
        usize perFrame;
    };
    const Case cases[] = {{1, 1},
                          {NewMipBytes, 1},
                          {2 * NewMipBytes - 1, 1},
                          {2 * NewMipBytes, 2},
                          {4 * NewMipBytes, 4}};
    for (const Case& each : cases) {
        LimitRig rig;
        rig.queue.SetLimits({.maxUploadBytes = each.bytes});
        for (uint32 index = 0; index < 4; ++index) {
            rig.Begin(rig.Grow());
        }

        for (usize done = 0; done < 4; done += each.perFrame) {
            CHECK(rig.Frame() == each.perFrame);
        }
    }

    // 둘을 함께 정하면 먼저 닿는 쪽에서 멈춘다.
    LimitRig rig;
    rig.queue.SetLimits({.maxUploads = 2, .maxUploadBytes = 3 * NewMipBytes});
    for (uint32 index = 0; index < 4; ++index) {
        rig.Begin(rig.Grow());
    }

    CHECK(rig.Frame() == 2);
    rig.queue.SetLimits({.maxUploads = 2, .maxUploadBytes = NewMipBytes});
    CHECK(rig.Frame() == 1);
    CHECK(rig.Frame() == 1);
}

// 내림은 세지 않고 기다리지도 않는다.
TEST(MipTransferLimits_ShrinksAreNotCounted) {
    LimitRig rig;
    rig.queue.SetLimits({.maxUploads = 1, .maxUploadBytes = 1});
    const MipTransferHandle first = rig.Begin(rig.Grow());
    rig.Begin(rig.Grow());
    for (uint32 index = 0; index < 3; ++index) {
        const RenderHandle handle = rig.AddTexture(rig.full, LimitMips);
        rig.Begin(TransferOf(handle, rig.full, LimitMips, SmallMips, nullptr));
    }

    CHECK(rig.Frame() == 4);
    uint32 grown = 0;
    for (const MipTransferResult& result : rig.results) {
        grown += result.residentMips == LimitMips ? 1u : 0u;
        CHECK(result.residentMips != LimitMips || result.transfer == first);
    }

    CHECK(grown == 1);
    CHECK(rig.Frame() == 1);
}

// 기록이 옛 텍스처를 쓰고 있는 전송이 뒤의 것을 막지 않는다. 급한 것이어도 같다.
TEST(MipTransferLimits_BusyTransferGoesToTheBack) {
    for (const RenderStreamPriority priority :
         {RenderStreamPriority::Low, RenderStreamPriority::Normal}) {
        LimitRig rig;
        rig.queue.SetLimits({.maxUploads = 1});
        const MipTransferDesc busy = rig.Grow(priority);
        const MipTransferHandle busyTransfer = rig.Begin(busy);
        const MipTransferHandle second = rig.Begin(rig.Grow());
        const MipTransferHandle third = rig.Begin(rig.Grow());
        auto lease =
            rig.lane.Handles().AcquireLease(busy.texture, render::RenderResourceKind::Texture);
        REQUIRE(lease);
        CHECK(rig.Frame() == 0);
        REQUIRE(rig.Frame() == 1);
        CHECK(rig.results[0].transfer == second);
        REQUIRE(rig.Frame() == 1);
        CHECK(rig.results[1].transfer == third);
        CHECK(rig.Frame() == 0);
        rig.lane.Handles().ReleaseLease(lease.Value());
        REQUIRE(rig.Frame() == 1);
        CHECK(rig.results[2].transfer == busyTransfer);
        CHECK(rig.results[2].error == ErrorCode::None);
    }
}

// 실패하거나 취소한 전송은 차례를 기다리지 않고 끝나며 staging을 돌려준다.
TEST(MipTransferLimits_FailedTransfersDoNotWait) {
    LimitRig rig;
    rig.queue.SetLimits({.maxUploads = 1});
    MipSource slow(rig.allocator);
    const MipTransferHandle first = rig.Begin(rig.Grow());
    const MipTransferHandle cancelled = rig.Begin(rig.Grow());
    MipTransferDesc failing = rig.Grow();
    failing.source = &slow;
    const MipTransferHandle failed = rig.Begin(failing);
    const MipTransferHandle last = rig.Begin(rig.Grow());
    rig.queue.Cancel(cancelled);
    slow.Complete(ErrorCode::CorruptData);
    slow.Complete();
    REQUIRE(rig.Frame() == 3);
    for (const MipTransferResult& result : rig.results) {
        const ErrorCode expected = result.transfer == cancelled ? ErrorCode::Cancelled
                                   : result.transfer == failed  ? ErrorCode::CorruptData
                                                                : ErrorCode::None;
        CHECK(result.error == expected);
        CHECK(!(result.transfer == last));
    }

    CHECK(rig.device.StagingStatistics().acquired == 1);
    REQUIRE(rig.Frame() == 1);
    CHECK(rig.results[3].transfer == last && !(first == last));
}

// 종료할 때는 상한 때문에 남는 것이 없다.
TEST(MipTransferLimits_ShutdownIgnoresTheLimit) {
    LimitRig rig;
    rig.queue.SetLimits({.maxUploads = 1});
    for (uint32 index = 0; index < 5; ++index) {
        rig.Begin(rig.Grow());
    }

    rig.queue.CancelAll();
    rig.queue.WaitForReads();
    REQUIRE(rig.queue.Update(rig.results));
    CHECK(rig.results.Size() == 5 && rig.queue.ActiveCount() == 0);
}

// 곧 만들 텍스처는 시작할 때부터 장치가 만들 때까지 센다. 그 뒤로는 장치가 센다.
TEST(MipTransfer_PromisedBytesEndWhenTheDeviceCounts) {
    TransferRig rig(RenderLaneMode::Thread);
    const TextureDesc full = TextureOf(64, 64, LimitMips);
    MipSource source(rig.allocator);
    MipTransferDesc desc =
        TransferOf(rig.AddTexture(full, SmallMips), full, SmallMips, LimitMips, &source);
    desc.textureBytes = graphics::TextureDataBytes(full);
    const uint64 before = rig.device.QueryMemoryUsage().streamedTextureBytes;
    REQUIRE(rig.queue.Begin(desc));
    CHECK(rig.queue.PromisedBytes() == desc.textureBytes);
    CHECK(rig.queue.Stats().promisedBytes == desc.textureBytes);

    // lane이 멈춰 있는 동안에는 넘겼어도 아직 만들지 않았다.
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    REQUIRE(rig.lane.PostResource(LaneGate{&entered, &open}, &TransferRig::WaitOnLane));
    REQUIRE(entered.Wait() == platform::WaitResult::Signaled);
    source.CompleteAll();
    REQUIRE(rig.queue.Update(rig.results));
    CHECK(rig.queue.PromisedBytes() == desc.textureBytes);
    CHECK(rig.device.QueryMemoryUsage().streamedTextureBytes == before);
    open.Signal();
    rig.PassLane();
    CHECK(rig.queue.PromisedBytes() == 0);
    CHECK(rig.device.QueryMemoryUsage().streamedTextureBytes >= desc.textureBytes);
    REQUIRE(rig.queue.Update(rig.results));
    CHECK(rig.results.Size() == 1 && rig.queue.PromisedBytes() == 0);
}

// 만들지 못하고 끝난 전송도 바이트를 돌려준다.
TEST(MipTransfer_PromisedBytesReturnAfterAFailure) {
    LimitRig rig;
    MipTransferDesc desc = rig.Grow();
    desc.textureBytes = 1000;

    const MipTransferHandle cancelled = rig.Begin(desc);
    CHECK(rig.queue.PromisedBytes() == 1000);
    rig.queue.Cancel(cancelled);
    CHECK(rig.Frame() == 1 && rig.queue.PromisedBytes() == 0);

    rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    rig.Begin(desc);
    CHECK(rig.Frame() == 1 && rig.queue.PromisedBytes() == 0);
    rig.device.SetCreateTextureError(ErrorCode::None);

    // 상주 mip 수가 틀려 채우지 못한다. 만든 때에 이미 뺐다.
    MipTransferDesc wrong = desc;
    wrong.residentMips = SmallMips - 1;
    rig.Begin(wrong);
    CHECK(rig.Frame() == 1 && rig.queue.PromisedBytes() == 0);

    // 시작하지 못한 것은 세지 않는다.
    wrong.targetMips = 0;
    CHECK(!rig.queue.Begin(wrong));
    CHECK(rig.queue.PromisedBytes() == 0);
}

// 넘길 것도 프레임도 없을 때, 부탁하면 GPU가 다 쓴 옛 텍스처를 돌려받는다.
TEST(MipTransfer_RequestedReclaimFreesTheOldTexture) {
    for (const RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        const TextureDesc full = TextureOf(64, 64, LimitMips);
        MipSource source(rig.allocator);
        source.immediate = true;
        const RenderHandle handle = rig.AddTexture(full, SmallMips);
        rig.device.HoldCompletions(true);
        REQUIRE(rig.queue.Begin(TransferOf(handle, full, SmallMips, LimitMips, &source)));
        REQUIRE(rig.queue.Update(rig.results));
        rig.PassLane();
        REQUIRE(rig.queue.Update(rig.results));
        REQUIRE(rig.results.Size() == 1 && rig.results[0].error == ErrorCode::None);
        CHECK(rig.device.QueryMemoryUsage().retiringStreamedBytes != 0);
        rig.device.CompleteAll();
        rig.device.HoldCompletions(false);
        if (mode == RenderLaneMode::Inline) {
            REQUIRE(rig.queue.Update(rig.results));
            CHECK(rig.device.QueryMemoryUsage().retiringStreamedBytes != 0);
        }

        rig.queue.RequestReclaim();
        REQUIRE(rig.queue.Update(rig.results));
        // Inline 모드에서는 Update 안에서 끝난다. 다른 작업을 내면 그것이 거두므로 내지 않는다.
        if (mode == RenderLaneMode::Thread) {
            rig.PassLane();
            rig.PassLane();
        }

        CHECK(rig.device.QueryMemoryUsage().retiringStreamedBytes == 0);
    }
}

} // namespace mip_transfer_limit_tests_file
