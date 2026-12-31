#include "MipTransferTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::streaming;
using namespace rocks::streaming::transfer_test;
using render::RenderHandle;
using render::RenderLaneMode;

// 올림: 새 mip을 읽어 올리고, 옛 mip을 새 텍스처의 뒤쪽으로 복사하고, handle은 그대로 둔다.
TEST(MipTransfer_GrowReadsNewMipsAndKeepsTheHandle) {
    for (RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        const graphics::TextureDesc full = TextureOf(64, 32, 7);
        const RenderHandle handle = rig.AddTexture(full, 4);
        const graphics::TextureHandle before = rig.Current(handle);
        MipSource source(rig.allocator);
        MipTransferDesc desc = TransferOf(handle, full, 4, 6, &source);
        desc.priority = render::RenderStreamPriority::Critical;
        auto begun = rig.queue.Begin(desc);
        REQUIRE(begun);
        REQUIRE(source.pending.Size() == 2);
        CHECK(source.lastPriority == render::RenderStreamPriority::Critical);
        // 7개 사슬에서 6개로: 조각 1(32×16)과 2(16×8)를 읽는다.
        CHECK(source.pending[0]->part == 1 && source.pending[1]->part == 2);
        CHECK(source.pending[0]->destination.Size() == 32 * 16 * 4);
        CHECK(source.pending[1]->destination.Size() == 16 * 8 * 4);
        CHECK(rig.queue.Stats().active == 1 && rig.queue.Stats().reading == 1);
        CHECK(rig.queue.Stats().stagingBytes == 2048 + 512);

        // 읽기가 남은 동안에는 아무것도 바뀌지 않는다.
        source.Complete();
        rig.Settle();
        CHECK(rig.results.IsEmpty());
        CHECK(rig.Current(handle) == before);
        source.Complete();
        CHECK(rig.queue.Stats().reading == 0);
        rig.Settle();

        REQUIRE(rig.results.Size() == 1);
        const MipTransferResult& result = rig.results[0];
        CHECK(result.transfer == begun.Value() && result.texture == handle);
        CHECK(result.error == ErrorCode::None);
        CHECK(result.residentMips == 6 && result.targetMips == 6);
        const graphics::TextureHandle after = rig.Current(handle);
        CHECK(!(after == before));
        CHECK(rig.device.TextureDescOf(before) == nullptr);
        const graphics::TextureDesc* created = rig.device.TextureDescOf(after);
        REQUIRE(created != nullptr);
        CHECK(created->width == 32 && created->height == 16 && created->mipLevels == 6);

        REQUIRE(rig.device.StagingUploads().Size() == 2);
        for (uint32 index = 0; index < 2; ++index) {
            const auto& upload = rig.device.StagingUploads()[index];
            CHECK(upload.texture == after && upload.mipLevel == index);
            CHECK(upload.offset % StagingMipAlignment == 0);
            CHECK(upload.firstByte == MipSource::PartByte(1 + index));
            CHECK(upload.lastByte == MipSource::PartByte(1 + index));
        }

        REQUIRE(rig.device.MipCopies().Size() == 1);
        const auto& copy = rig.device.MipCopies()[0];
        CHECK(copy.destination == after && copy.source == before);
        CHECK(copy.destinationMip == 2 && copy.sourceMip == 0 && copy.mipCount == 4);
        CHECK(source.releases == 1 && source.cancels == 0);
        const MipTransferStats stats = rig.queue.Stats();
        CHECK(stats.active == 0 && stats.stagingBytes == 0 && stats.completed == 1);
        CHECK(stats.grown == 1);
        CHECK(stats.uploadedBytes == 2048 + 512);
    }
}

// 내림: 읽기 없이 작은 mip만 옮긴다. 소스는 없어도 된다.
TEST(MipTransfer_ShrinkCopiesTheSmallMipsWithoutReading) {
    for (RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        const graphics::TextureDesc full = TextureOf(64, 64, 7);
        const RenderHandle handle = rig.AddTexture(full, 7);
        const graphics::TextureHandle before = rig.Current(handle);
        REQUIRE(rig.queue.Begin(TransferOf(handle, full, 7, 3, nullptr)));
        CHECK(rig.queue.Stats().reading == 0 && rig.queue.Stats().stagingBytes == 0);
        rig.Settle();
        REQUIRE(rig.results.Size() == 1);
        CHECK(rig.results[0].error == ErrorCode::None && rig.results[0].residentMips == 3);
        const graphics::TextureDesc* created = rig.device.TextureDescOf(rig.Current(handle));
        REQUIRE(created != nullptr);
        CHECK(created->width == 4 && created->height == 4 && created->mipLevels == 3);
        REQUIRE(rig.device.MipCopies().Size() == 1);
        const auto& copy = rig.device.MipCopies()[0];
        CHECK(copy.source == before && copy.destinationMip == 0);
        CHECK(copy.sourceMip == 4 && copy.mipCount == 3);
        CHECK(rig.device.StagingUploads().IsEmpty());
        CHECK(rig.queue.Stats().uploadedBytes == 0);
        CHECK(rig.queue.Stats().completed == 1 && rig.queue.Stats().grown == 0);
    }
}

// 내림에 소스를 주면 읽지 않고 한 번 돌려준다.
TEST(MipTransfer_ShrinkReleasesAnUnusedSource) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(16, 16, 5);
    const RenderHandle handle = rig.AddTexture(full, 5);
    MipSource source(rig.allocator);
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 1, &source)));
    CHECK(source.releases == 0);
    rig.Settle();
    CHECK(rig.results.Size() == 1);
    CHECK(source.reads == 0 && source.cancels == 0 && source.releases == 1);
}

// 읽기가 Read 안에서 끝나도 모든 mip을 낸 뒤에 다음 단계로 간다.
TEST(MipTransfer_ReadsMayCompleteInsideRead) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 2);
    MipSource source(rig.allocator);
    source.immediate = true;
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 2, 7, &source)));
    CHECK(source.reads == 5);
    CHECK(rig.queue.Stats().reading == 0);
    // Begin은 lane에 아무것도 내지 않는다.
    CHECK(rig.device.StagingUploads().IsEmpty());
    // Inline lane은 Update 안에서 작업을 끝내므로 한 번에 결과까지 온다.
    REQUIRE(rig.queue.Update(rig.results));
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].residentMips == 7);
    REQUIRE(rig.device.StagingUploads().Size() == 5);
    // 작은 mip(8×8은 256 byte) 뒤의 mip도 정렬한 자리에서 시작한다.
    uint64 end = 0;
    for (const auto& upload : rig.device.StagingUploads()) {
        CHECK(upload.offset % StagingMipAlignment == 0 && upload.offset >= end);
        CHECK(upload.firstByte == MipSource::PartByte(upload.mipLevel));
        end = upload.offset + upload.size;
    }
}

// 블록 압축, 3D, 배열, cube도 같은 규칙으로 줄이고 늘린다.
TEST(MipTransfer_HandlesEveryStreamedShape) {
    using graphics::PixelFormat;
    using graphics::TextureDimension;
    graphics::TextureDesc shapes[5];
    for (graphics::TextureDesc& shape : shapes) {
        shape = TextureOf(64, 64, 5);
    }

    shapes[0].format = PixelFormat::BC7UnormSrgb;
    shapes[1].dimension = TextureDimension::Texture3D;
    shapes[1].depth = 16;
    shapes[2].dimension = TextureDimension::Texture2DArray;
    shapes[2].arraySize = 3;
    shapes[3].dimension = TextureDimension::TextureCube;
    shapes[4].format = PixelFormat::BC1Unorm;
    shapes[4].dimension = TextureDimension::TextureCube;
    for (const graphics::TextureDesc& full : shapes) {
        TransferRig rig(RenderLaneMode::Inline);
        const RenderHandle handle = rig.AddTexture(full, 3);
        MipSource source(rig.allocator);
        source.immediate = true;
        REQUIRE(rig.queue.Begin(TransferOf(handle, full, 3, 5, &source)));
        rig.Settle();
        REQUIRE(rig.results.Size() == 1);
        CHECK(rig.results[0].error == ErrorCode::None);
        const graphics::TextureDesc* grown = rig.device.TextureDescOf(rig.Current(handle));
        REQUIRE(grown != nullptr);
        CHECK(grown->width == 64 && grown->height == 64 && grown->depth == full.depth);
        CHECK(grown->arraySize == full.arraySize && grown->format == full.format);
        CHECK(rig.queue.Stats().uploadedBytes ==
              graphics::TextureMipBytes(full, 0) + graphics::TextureMipBytes(full, 1));

        REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 3, nullptr)));
        rig.Settle();
        REQUIRE(rig.results.Size() == 2);
        CHECK(rig.results[1].error == ErrorCode::None && rig.results[1].residentMips == 3);
        const graphics::TextureDesc* shrunk = rig.device.TextureDescOf(rig.Current(handle));
        REQUIRE(shrunk != nullptr);
        CHECK(shrunk->width == 16 && shrunk->mipLevels == 3);
        CHECK(shrunk->depth == graphics::MipExtent(full.depth, 2));
    }
}

// 읽기 하나가 실패하면 나머지를 취소하고, 첫 오류로 끝내고, 텍스처를 그대로 둔다.
TEST(MipTransfer_ReadFailureKeepsTheOldTexture) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 4);
    const graphics::TextureHandle before = rig.Current(handle);
    MipSource source(rig.allocator);
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 4, 7, &source)));
    source.Complete(ErrorCode::CorruptData);
    // 나머지 읽기가 staging에 쓰는 중이다. 놓지 않는다.
    rig.Settle();
    CHECK(rig.results.IsEmpty());
    CHECK(source.cancels == 2 && source.releases == 0);
    CHECK(rig.device.StagingStatistics().acquired == 1);
    source.Complete(ErrorCode::Cancelled);
    source.Complete();
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::CorruptData && !rig.results[0].canRetry);
    CHECK(rig.results[0].residentMips == 4 && rig.results[0].targetMips == 7);
    CHECK(rig.Current(handle) == before);
    CHECK(rig.device.StagingStatistics().acquired == 0);
    CHECK(rig.device.StagingUploads().IsEmpty() && rig.device.LiveTextures() == 1);
    CHECK(source.releases == 1);
    CHECK(rig.queue.Stats().failed == 1 && rig.queue.Stats().uploadedBytes == 0);
}

// 읽다가 메모리가 모자란 것은 그 mip의 실패가 아니다. 시작할 때든 끝날 때든 다시 해도 된다고
// 알리고, 다시 하면 된다.
TEST(MipTransfer_ReadsWithoutMemoryMayBeRetried) {
    for (const bool atStart : {false, true}) {
        TransferRig rig(RenderLaneMode::Inline);
        const graphics::TextureDesc full = TextureOf(64, 64, 7);
        const RenderHandle handle = rig.AddTexture(full, 5);
        const graphics::TextureHandle before = rig.Current(handle);
        MipSource source(rig.allocator);
        source.failPart = atStart ? 0 : ~0u;
        source.failError = ErrorCode::OutOfMemory;
        REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
        if (!atStart) {
            source.Complete(ErrorCode::OutOfMemory);
            source.Complete(ErrorCode::Cancelled);
        }

        rig.Settle();
        REQUIRE(rig.results.Size() == 1);
        CHECK(rig.results[0].error == ErrorCode::OutOfMemory && rig.results[0].canRetry);
        CHECK(rig.results[0].residentMips == 5 && rig.Current(handle) == before);
        CHECK(rig.device.StagingStatistics().acquired == 0);

        source.failPart = ~0u;
        source.immediate = true;
        REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
        rig.Settle();
        REQUIRE(rig.results.Size() == 2);
        CHECK(rig.results[1].error == ErrorCode::None && !rig.results[1].canRetry);
        CHECK(rig.results[1].residentMips == 7);
    }
}

// 프레임이 하나도 없어도 넘긴 복사가 제출된다. staging이 풀로 돌아오고 옛 텍스처가 사라진다.
TEST(MipTransfer_SubmitsWithoutAFrame) {
    for (const RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        const graphics::TextureDesc full = TextureOf(64, 64, 7);
        const RenderHandle first = rig.AddTexture(full, 5);
        const RenderHandle second = rig.AddTexture(full, 5);
        MipSource source(rig.allocator);
        source.immediate = true;
        const uint64 before = rig.device.Submitted();
        REQUIRE(rig.queue.Begin(TransferOf(first, full, 5, 7, &source)));
        REQUIRE(rig.queue.Begin(TransferOf(second, full, 5, 7, &source)));
        REQUIRE(rig.queue.Update(rig.results));
        // 표지가 끝나면 앞의 작업(전송, 제출)이 끝났고, 다음 표지는 그 완료 통지까지 처리한다.
        for (uint32 round = 0; round < 2; ++round) {
            auto marker = rig.lane.PostMarker();
            REQUIRE(marker && rig.lane.WaitMarker(marker.Value()));
        }

        // 두 전송을 한 번에 제출한다.
        CHECK(rig.device.Submitted() == before + 1);
        CHECK(rig.device.LiveTextures() == 2);
        const graphics::StagingStats staging = rig.device.StagingStatistics();
        CHECK(staging.acquired == 0 && staging.waiting == 0);
        REQUIRE(rig.queue.Update(rig.results));
        CHECK(rig.results.Size() == 2);
        // 넘긴 것이 없으면 제출하지 않는다.
        auto marker = rig.lane.PostMarker();
        REQUIRE(marker && rig.lane.WaitMarker(marker.Value()));
        CHECK(rig.device.Submitted() == before + 1);
    }
}

// 프레임도 다른 lane 작업도 없을 때, 실패하거나 취소한 전송의 staging이 바로 돌아와 예산 전체를
// 쓰는 mip이 시작한다.
TEST(MipTransfer_UnusedStagingReturnsWithoutAFrame) {
    for (const RenderLaneMode mode : BothModes) {
        for (const bool cancels : {false, true}) {
            TransferRig rig(mode);
            const graphics::TextureDesc small = TextureOf(1024, 1024, 11);
            const graphics::TextureDesc whole = TextureOf(8192, 8192, 14);
            const RenderHandle broken = rig.AddTexture(small, 10);
            const RenderHandle large = rig.AddTexture(whole, 13);
            MipSource source(rig.allocator);
            source.failPart = cancels ? 100 : 0;
            source.cancelCompletes = true;
            auto begun = rig.queue.Begin(TransferOf(broken, small, 10, 11, &source));
            REQUIRE(begun);
            if (cancels) {
                rig.queue.Cancel(begun.Value());
            }

            REQUIRE(rig.queue.Update(rig.results));
            REQUIRE(rig.results.Size() == 1);
            CHECK(rig.results[0].error == (cancels ? ErrorCode::Cancelled : ErrorCode::NotFound));
            source.failPart = 100;
            CHECK(graphics::TextureMipBytes(whole, 0) == graphics::DefaultStagingBudgetBytes);
            auto next = rig.queue.Begin(TransferOf(large, whole, 13, 14, &source));
            REQUIRE(next);
            rig.queue.Cancel(next.Value());
            rig.Settle();
            CHECK(rig.results.Size() == 2);
        }
    }
}

// Inline 모드의 lane은 GPU가 끝난 것을 스스로 거두지 못한다. staging이 모자랐던 다음 Update가
// 거두게 하므로, 다른 lane 작업이 없어도 다음 시도가 된다.
TEST(MipTransfer_ShortStagingAsksForAReclaim) {
    for (const RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        rig.device.HoldCompletions(true);
        const graphics::TextureDesc small = TextureOf(1024, 1024, 11);
        const graphics::TextureDesc whole = TextureOf(8192, 8192, 14);
        const RenderHandle first = rig.AddTexture(small, 10);
        const RenderHandle large = rig.AddTexture(whole, 13);
        MipSource source(rig.allocator);
        source.immediate = true;
        REQUIRE(rig.queue.Begin(TransferOf(first, small, 10, 11, &source)));
        REQUIRE(rig.queue.Update(rig.results));
        rig.PassLane();
        REQUIRE(rig.queue.Update(rig.results));
        REQUIRE(rig.results.Size() == 1 && rig.results[0].error == ErrorCode::None);

        // GPU가 아직 읽고 있다.
        source.immediate = false;
        source.cancelCompletes = true;
        const MipTransferDesc wanted = TransferOf(large, whole, 13, 14, &source);
        CHECK(rig.queue.Begin(wanted).Error() == ErrorCode::CapacityExceeded);
        rig.device.CompleteAll();
        rig.device.HoldCompletions(false);
        if (mode == RenderLaneMode::Inline) {
            CHECK(rig.queue.Begin(wanted).Error() == ErrorCode::CapacityExceeded);
        }

        REQUIRE(rig.queue.Update(rig.results));
        // 거두기를 요청한 작업과, 그 완료 통지를 처리한 작업이 끝난 뒤다. Inline 모드에서는 Update
        // 안에서 끝나며, 다른 작업을 내면 그것이 거두므로 내지 않는다.
        if (mode == RenderLaneMode::Thread) {
            rig.PassLane();
            rig.PassLane();
        }

        auto begun = rig.queue.Begin(wanted);
        REQUIRE(begun);
        rig.queue.Cancel(begun.Value());
        rig.Settle();
        CHECK(rig.results.Size() == 2);
    }
}

// 제출 작업을 내지 못하면(메모리 부족) 다음 Update가 다시 낸다. 새로 넘긴 전송이 없어도 그렇다.
TEST(MipTransfer_RetriesASubmissionThatCouldNotBePosted) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    TransferRig rig(RenderLaneMode::Inline, system, failing);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    MipSource source(rig.allocator);
    source.immediate = true;
    uint32 retried = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 16; ++attempt) {
        const RenderHandle handle = rig.AddTexture(full, 5);
        REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
        const uint64 before = rig.device.Submitted();
        failing.FailOnAttempt(attempt);
        rig.results.Clear();
        REQUIRE(rig.queue.Update(rig.results));
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        REQUIRE(rig.results.Size() == 1);
        if (rig.results[0].error != ErrorCode::None) {
            // lane에 넘기지 못했다. 제출할 것이 없다.
            CHECK(rig.results[0].error == ErrorCode::OutOfMemory && rig.results[0].canRetry);
            CHECK(rig.device.Submitted() == before);
            continue;
        }

        const bool submitted = rig.device.Submitted() == before + 1;
        REQUIRE(rig.queue.Update(rig.results));
        CHECK(rig.device.Submitted() == before + 1);
        retried += submitted ? 0u : 1u;
    }

    CHECK(finished && retried > 0);
}

// staging이 모자랐다는 표시는 뒤의 다른 실패가 지우지 않는다.
TEST(MipTransfer_ShortStagingIsRememberedAcrossOtherFailures) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc small = TextureOf(1024, 1024, 11);
    const graphics::TextureDesc whole = TextureOf(8192, 8192, 14);
    const RenderHandle first = rig.AddTexture(small, 10);
    const RenderHandle second = rig.AddTexture(small, 10);
    const RenderHandle large = rig.AddTexture(whole, 13);
    MipSource source(rig.allocator);
    source.immediate = true;
    rig.device.HoldCompletions(true);
    REQUIRE(rig.queue.Begin(TransferOf(first, small, 10, 11, &source)));
    REQUIRE(rig.queue.Update(rig.results));
    source.immediate = false;
    source.cancelCompletes = true;
    const MipTransferDesc wanted = TransferOf(large, whole, 13, 14, &source);
    CHECK(rig.queue.Begin(wanted).Error() == ErrorCode::CapacityExceeded);
    // 예산에 드는 작은 staging이 다른 까닭으로 실패한다.
    rig.device.SetCreateStagingError(ErrorCode::OutOfMemory);
    CHECK(rig.queue.Begin(TransferOf(second, small, 10, 11, &source)).Error() ==
          ErrorCode::OutOfMemory);
    rig.device.SetCreateStagingError(ErrorCode::None);
    // GPU가 끝났지만 거둘 lane 작업이 없다. 다음 Update가 낸다.
    rig.device.CompleteAll();
    rig.device.HoldCompletions(false);
    REQUIRE(rig.queue.Update(rig.results));
    auto begun = rig.queue.Begin(wanted);
    REQUIRE(begun);
    rig.queue.Cancel(begun.Value());
    rig.Settle();
}

// lane을 깨우는 작업을 내지 못한 완료 통지는 다음 통지가 함께 처리한다. 다음 통지가 깨우지 않으면
// 그 사이에 다른 lane 작업이 없는 프로그램에서 staging이 영영 돌아오지 않는다.
TEST(MipTransfer_NextCompletionWakesTheLaneAfterALostWake) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    TransferRig rig(RenderLaneMode::Thread, system, failing);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    MipSource source(rig.allocator);
    source.immediate = true;
    const RenderHandle textures[] = {rig.AddTexture(full, 5), rig.AddTexture(full, 5)};
    rig.device.HoldCompletions(true);
    uint64 submitted[2] = {};
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(rig.queue.Begin(TransferOf(textures[index], full, 5, 7, &source)));
        REQUIRE(rig.queue.Update(rig.results));
        rig.PassLane();
        submitted[index] = rig.device.Submitted();
    }

    REQUIRE(submitted[0] < submitted[1]);
    CHECK(rig.device.StagingStatistics().waiting == 2);
    // 첫 통지는 깨우는 작업을 만들지 못한다. 통지는 이 스레드에서 바로 불린다.
    failing.FailOnAttempt(1);
    rig.device.Complete(submitted[0]);
    CHECK(failing.Attempts() == 1);
    // 사이에 lane 작업을 내지 않는다(어떤 작업이든 통지를 함께 처리한다). 둘째 통지가 깨운다.
    rig.device.Complete(submitted[1]);
    CHECK(failing.Attempts() > 1);
    failing.DisableFailure();
    rig.PassLane();
    CHECK(rig.device.StagingStatistics().waiting == 0);
    rig.device.HoldCompletions(false);
    rig.Settle();
}

// 회수가 도는 동안 다음 제출이 끝나도 그 staging과 옛 텍스처를 놓치지 않는다.
TEST(MipTransfer_ReclaimsAnUploadThatEndsDuringAReclaim) {
    TransferRig rig(RenderLaneMode::Thread);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle first = rig.AddTexture(full, 5);
    const RenderHandle second = rig.AddTexture(full, 5);
    rig.device.HoldCompletions(true);
    MipSource source(rig.allocator);
    source.immediate = true;
    uint64 submitted[2] = {};
    const RenderHandle textures[] = {first, second};
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(rig.queue.Begin(TransferOf(textures[index], full, 5, 7, &source)));
        REQUIRE(rig.queue.Update(rig.results));
        rig.PassLane();
        submitted[index] = rig.device.Submitted();
    }

    CHECK(submitted[1] == submitted[0] + 1);
    CHECK(rig.device.StagingStatistics().waiting == 2);
    const usize reclaimed = rig.device.Reclaimed();
    rig.device.CompleteAfterNextReclaim(submitted[1]);
    rig.device.Complete(submitted[0]);
    rig.PassLane();
    rig.PassLane();
    CHECK(rig.device.StagingStatistics().waiting == 0);
    CHECK(rig.device.Reclaimed() == reclaimed + 2);
    rig.device.HoldCompletions(false);
    REQUIRE(rig.queue.Update(rig.results));
    CHECK(rig.results.Size() == 2);
}

// Read의 즉시 실패도 결과로 온다. 이미 낸 읽기는 취소하고, 뒤의 읽기는 내지 않는다.
TEST(MipTransfer_ReadStartFailureIsReportedAsAResult) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 4);
    MipSource source(rig.allocator);
    source.failPart = 1;
    source.cancelCompletes = true;
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 4, 7, &source)));
    CHECK(source.reads == 2 && source.cancels == 1);
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::NotFound);
    CHECK(source.releases == 1);

    // 첫 읽기부터 실패하면 취소할 것이 없다.
    source.failPart = 0;
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 4, 7, &source)));
    CHECK(source.reads == 3 && source.cancels == 1);
    rig.Settle();
    REQUIRE(rig.results.Size() == 2);
    CHECK(rig.results[1].error == ErrorCode::NotFound);
    CHECK(source.releases == 2);
}

// 취소는 읽기가 끝난 뒤에 정리한다. 그동안 staging을 돌려주지 않는다.
TEST(MipTransfer_CancelWaitsForTheReads) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    const graphics::TextureHandle before = rig.Current(handle);
    MipSource source(rig.allocator);
    auto begun = rig.queue.Begin(TransferOf(handle, full, 5, 7, &source));
    REQUIRE(begun);
    rig.queue.Cancel(begun.Value());
    rig.queue.Cancel(begun.Value());
    CHECK(source.cancels == 2);
    rig.Settle();
    CHECK(rig.results.IsEmpty() && source.cancels == 2);
    CHECK(rig.device.StagingStatistics().acquired == 1);
    // 취소보다 먼저 끝난 읽기는 성공으로, 다른 하나는 오류로 온다. 결과는 어느 쪽이든 취소다.
    source.Complete();
    source.Complete(ErrorCode::CorruptData);
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::Cancelled && rig.results[0].residentMips == 5);
    CHECK(rig.Current(handle) == before && rig.device.LiveTextures() == 1);
    CHECK(rig.device.StagingStatistics().acquired == 0);
    CHECK(source.releases == 1 && rig.queue.Stats().cancelled == 1);
    // 끝난 전송의 핸들은 듣지 않는다.
    rig.queue.Cancel(begun.Value());
    rig.queue.Cancel(MipTransferHandle{});
    CHECK(source.cancels == 2);
}

// 읽기가 끝난 뒤, 넘기기 전의 취소는 lane에 가지 않는다.
TEST(MipTransfer_CancelBeforeSubmissionSkipsTheLane) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    MipSource source(rig.allocator);
    source.immediate = true;
    auto begun = rig.queue.Begin(TransferOf(handle, full, 5, 7, &source));
    REQUIRE(begun);
    rig.queue.CancelAll();
    CHECK(source.cancels == 0);
    REQUIRE(rig.queue.Update(rig.results));
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::Cancelled);
    CHECK(rig.device.StagingUploads().IsEmpty());
}

// lane에 넘긴 뒤, 작업이 시작하기 전의 취소도 텍스처를 바꾸지 않는다. 작업이 끝난 뒤의 취소는
// 성공으로 끝난다.
TEST(MipTransfer_CancelAfterSubmission) {
    TransferRig rig(RenderLaneMode::Thread);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    const graphics::TextureHandle before = rig.Current(handle);
    MipSource source(rig.allocator);
    source.immediate = true;
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    REQUIRE(rig.lane.PostResource(LaneGate{&entered, &open}, &TransferRig::WaitOnLane));
    CHECK(entered.Wait() == platform::WaitResult::Signaled);
    auto begun = rig.queue.Begin(TransferOf(handle, full, 5, 7, &source));
    CHECK(begun);
    CHECK(rig.queue.Update(rig.results));
    CHECK(rig.results.IsEmpty());
    if (begun) {
        rig.queue.Cancel(begun.Value());
    }

    open.Signal();
    rig.Drain();
    CHECK(rig.queue.Update(rig.results));
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::Cancelled && rig.results[0].residentMips == 5);
    CHECK(rig.Current(handle) == before);
    CHECK(source.cancels == 0 && source.releases == 1);

    auto second = rig.queue.Begin(TransferOf(handle, full, 5, 7, &source));
    REQUIRE(second);
    CHECK(rig.queue.Update(rig.results));
    rig.Drain();
    rig.queue.Cancel(second.Value());
    CHECK(rig.queue.Update(rig.results));
    REQUIRE(rig.results.Size() == 2);
    CHECK(rig.results[1].error == ErrorCode::None && rig.results[1].residentMips == 7);
}

// 작업이 렌더 lane에서 도는 도중의 취소다. 이미 교체를 시작했으므로 끝까지 가고 성공으로 끝난다.
TEST(MipTransfer_CancelWhileTheLaneReplaces) {
    TransferRig rig(RenderLaneMode::Thread);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    const graphics::TextureHandle before = rig.Current(handle);
    MipSource source(rig.allocator);
    source.immediate = true;
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    rig.device.HoldNextCreateTexture(entered, open);
    auto begun = rig.queue.Begin(TransferOf(handle, full, 5, 7, &source));
    REQUIRE(begun);
    CHECK(rig.queue.Update(rig.results));
    CHECK(entered.Wait() == platform::WaitResult::Signaled);
    rig.queue.Cancel(begun.Value());
    CHECK(rig.queue.Update(rig.results));
    CHECK(rig.results.IsEmpty() && rig.queue.Stats().active == 1);
    CHECK(source.releases == 0);

    open.Signal();
    rig.Drain();
    CHECK(rig.queue.Update(rig.results));
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::None && rig.results[0].residentMips == 7);
    CHECK(!(rig.Current(handle) == before) && rig.device.LiveTextures() == 1);
    CHECK(source.cancels == 0 && source.releases == 1);
    CHECK(rig.queue.Stats().completed == 1 && rig.queue.Stats().cancelled == 0);
}

// 기록이 옛 텍스처를 쓰는 동안에는 장치 텍스처를 만들지 않고 기다린다.
TEST(MipTransfer_WaitsForLeases) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    const graphics::TextureHandle before = rig.Current(handle);
    MipSource source(rig.allocator);
    source.immediate = true;
    auto lease = rig.lane.Handles().AcquireLease(handle, render::RenderResourceKind::Texture);
    REQUIRE(lease);
    auto first = rig.queue.Begin(TransferOf(handle, full, 5, 7, &source));
    REQUIRE(first);
    const usize callsBefore = rig.device.Calls().Size();
    rig.Settle();
    rig.Settle();
    CHECK(rig.device.Calls().Size() == callsBefore);
    CHECK(rig.results.IsEmpty());
    CHECK(rig.Current(handle) == before && rig.device.LiveTextures() == 1);
    CHECK(rig.device.StagingStatistics().acquired == 1);
    rig.lane.Handles().ReleaseLease(lease.Value());
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::None && !(rig.Current(handle) == before));

    // 기다리는 동안 취소하면 lease가 풀리지 않아도 끝난다.
    auto held = rig.lane.Handles().AcquireLease(handle, render::RenderResourceKind::Texture);
    REQUIRE(held);
    auto second = rig.queue.Begin(TransferOf(handle, full, 7, 5, nullptr));
    REQUIRE(second);
    rig.Settle();
    CHECK(rig.results.Size() == 1);
    rig.queue.Cancel(second.Value());
    rig.Settle();
    REQUIRE(rig.results.Size() == 2);
    CHECK(rig.results[1].error == ErrorCode::Cancelled && rig.results[1].residentMips == 7);
    rig.lane.Handles().ReleaseLease(held.Value());
}

// 전송 중에 회수된 텍스처는 오류로 끝나고 새 장치 텍스처를 남기지 않는다.
TEST(MipTransfer_RetiredTextureFails) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    MipSource source(rig.allocator);
    source.immediate = true;
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
    REQUIRE(rig.lane.Retire(handle));
    rig.Drain();
    rig.handles.Clear();
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::StaleHandle);
    CHECK(rig.results[0].residentMips == 5);
    CHECK(rig.device.LiveTextures() == 0);
    CHECK(source.releases == 1);
}

// 전송이 렌더 lane에서 차례를 기다리는 동안 회수된 텍스처다. 회수가 앞서면 전송이 오류로 끝나고,
// 전송이 앞서면 성공한 뒤에 새 텍스처가 회수된다. 어느 쪽이든 남는 것이 없다.
TEST(MipTransfer_RetireWhileQueuedOnTheLane) {
    constexpr bool Orders[] = {true, false};
    for (const bool retireFirst : Orders) {
        TransferRig rig(RenderLaneMode::Thread);
        const graphics::TextureDesc full = TextureOf(64, 64, 7);
        const RenderHandle handle = rig.AddTexture(full, 5);
        MipSource source(rig.allocator);
        source.immediate = true;
        platform::ManualResetEvent entered;
        platform::ManualResetEvent open;
        REQUIRE(rig.lane.PostResource(LaneGate{&entered, &open}, &TransferRig::WaitOnLane));
        CHECK(entered.Wait() == platform::WaitResult::Signaled);
        CHECK(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
        if (retireFirst) {
            CHECK(rig.lane.Retire(handle));
        }

        CHECK(rig.queue.Update(rig.results));
        CHECK(rig.results.IsEmpty());
        if (!retireFirst) {
            CHECK(rig.lane.Retire(handle));
        }

        rig.handles.Clear();
        open.Signal();
        rig.Drain();
        CHECK(rig.queue.Update(rig.results));
        REQUIRE(rig.results.Size() == 1);
        CHECK(rig.results[0].error == (retireFirst ? ErrorCode::StaleHandle : ErrorCode::None));
        CHECK(rig.results[0].residentMips == (retireFirst ? 5u : 7u));
        CHECK(rig.device.LiveTextures() == 0 && source.releases == 1);
        CHECK(rig.device.StagingStatistics().acquired == 0);
    }
}

// 장치가 텍스처를 만들지 못하거나 mip을 복사하지 못하면 옛 텍스처를 지킨다.
TEST(MipTransfer_DeviceFailureKeepsTheOldTexture) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    const graphics::TextureHandle before = rig.Current(handle);
    MipSource source(rig.allocator);
    source.immediate = true;
    rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
    rig.Settle();
    rig.device.SetCreateTextureError(ErrorCode::None);
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::OutOfMemory && rig.results[0].residentMips == 5);
    // 비디오 메모리가 모자란 것은 바로 다시 해도 같다. 그때 쓰던 바이트를 함께 알린다.
    CHECK(!rig.results[0].canRetry && rig.results[0].isDeviceFull);
    CHECK(rig.results[0].liveBytes == rig.device.QueryMemoryUsage().streamedTextureBytes);
    CHECK(rig.results[0].liveBytes != 0);
    CHECK(rig.Current(handle) == before);
    CHECK(rig.device.StagingStatistics().acquired == 0);

    // 상주 mip 수를 틀리게 준 전송이다. 만든 텍스처를 놓고 끝낸다.
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 4, 7, &source)));
    rig.Settle();
    REQUIRE(rig.results.Size() == 2);
    CHECK(rig.results[1].error == ErrorCode::InvalidArgument && !rig.results[1].isDeviceFull);
    CHECK(rig.Current(handle) == before && rig.device.LiveTextures() == 1);
    CHECK(rig.queue.Stats().failed == 2 && source.releases == 2);
}

// 새 텍스처를 채우다 실패하면 만든 텍스처를 놓고, 옛 텍스처와 상주 수를 지킨다.
TEST(MipTransfer_FillFailureDropsTheNewTexture) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 5);
    const graphics::TextureHandle before = rig.Current(handle);
    MipSource source(rig.allocator);
    source.immediate = true;
    auto failsWith = [&](ErrorCode error, bool canRetry) noexcept {
        rig.results.Clear();
        const bool begun = rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)).IsOk();
        rig.Settle();
        return begun && rig.results.Size() == 1 && rig.results[0].error == error &&
               rig.results[0].canRetry == canRetry && !rig.results[0].isDeviceFull &&
               rig.results[0].liveBytes == 0 && rig.results[0].residentMips == 5 &&
               rig.results[0].targetMips == 7 && rig.Current(handle) == before &&
               rig.device.LiveTextures() == 1 && rig.device.StagingStatistics().acquired == 0;
    };
    rig.device.SetStagingUploadError(ErrorCode::OutOfMemory);
    CHECK(failsWith(ErrorCode::OutOfMemory, true));
    CHECK(rig.device.MipCopies().IsEmpty());
    rig.device.SetStagingUploadError(ErrorCode::None);
    // 새 mip을 올린 뒤의 복사가 실패한다.
    rig.device.SetCopyTextureMipsError(ErrorCode::DependencyFailed);
    CHECK(failsWith(ErrorCode::DependencyFailed, false));
    CHECK(rig.device.StagingUploads().Size() == 2);
    rig.device.SetCopyTextureMipsError(ErrorCode::None);
    CHECK(rig.queue.Stats().failed == 2 && source.releases == 2);
    CHECK(rig.queue.Stats().uploadedBytes == 0);

    // 장치가 돌아오면 같은 요청이 된다.
    rig.results.Clear();
    REQUIRE(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::None && rig.results[0].residentMips == 7);
}

namespace {

// 장치 텍스처의 소유자가 따로 있는 handle의 Retire를 받는다(그래프 풀 흉내).
struct RetireOwner final : render::RenderRetireSink {
    void OnRenderRetire(RenderHandle, render::RenderResourceKind, SlotHandle texture,
                        graphics::GpuFencePoint) noexcept override {
        device->Retire(graphics::TextureHandle{texture});
        ++retires;
    }

    graphics::Device* device = nullptr;
    uint32 retires = 0;
};

} // namespace

// 장치 텍스처의 소유자가 따로 있는 handle은 바꾸지 못한다. 만든 텍스처를 놓고 끝낸다.
TEST(MipTransfer_OwnedTextureIsNotReplaced) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(16, 16, 5);
    RetireOwner owner;
    owner.device = &rig.device;
    auto handle = rig.lane.ReserveHandle(render::RenderResourceKind::Texture);
    REQUIRE(handle);
    graphics::TextureDesc desc = full;
    desc.deferredContents = true;
    auto texture = rig.device.CreateTexture(desc, {});
    REQUIRE(texture);
    REQUIRE(rig.lane.Handles().BindTexture(handle.Value(), texture.Value(), &owner));
    REQUIRE(rig.queue.Begin(TransferOf(handle.Value(), full, 5, 2, nullptr)));
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::InvalidArgument && rig.results[0].residentMips == 5);
    CHECK(rig.Current(handle.Value()) == texture.Value() && rig.device.LiveTextures() == 1);
    CHECK(owner.retires == 0);
    CHECK(rig.lane.Retire(handle.Value()));
    rig.Drain();
    CHECK(owner.retires == 1);
}

// 규칙에 맞지 않는 입력은 시작하지 않고, 소스를 돌려주지도 않는다.
TEST(MipTransfer_RejectsInvalidRequests) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 4);
    MipSource source(rig.allocator);
    auto rejects = [&](const MipTransferDesc& desc) noexcept {
        return rig.queue.Begin(desc).Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects(TransferOf(handle, full, 4, 4, &source)));
    CHECK(rejects(TransferOf(handle, full, 0, 4, &source)));
    CHECK(rejects(TransferOf(handle, full, 4, 0, &source)));
    CHECK(rejects(TransferOf(handle, full, 4, 8, &source)));
    CHECK(rejects(TransferOf(handle, full, 8, 4, &source)));
    CHECK(rejects(TransferOf(handle, full, 4, 5, nullptr)));
    CHECK(rejects(TransferOf(RenderHandle{}, full, 4, 5, &source)));
    graphics::TextureDesc target = full;
    target.usage = graphics::TextureUsage::RenderTarget;
    CHECK(rejects(TransferOf(handle, target, 4, 5, &source)));
    graphics::TextureDesc storage = full;
    storage.usage = graphics::TextureUsage::Storage;
    CHECK(rejects(TransferOf(handle, storage, 4, 5, &source)));
    graphics::TextureDesc depth = full;
    depth.format = graphics::PixelFormat::D32Float;
    CHECK(rejects(TransferOf(handle, depth, 4, 5, &source)));
    graphics::TextureDesc chain = full;
    chain.mipLevels = 9;
    CHECK(rejects(TransferOf(handle, chain, 4, 5, &source)));
    // 새 mip 둘의 합(8192², 4096² × 4 byte = 320 MiB)이 staging 예산보다 크다. 나눠 올려야 한다.
    CHECK(rejects(TransferOf(handle, TextureOf(8192, 8192, 14), 12, 14, &source)));
    CHECK(source.reads == 0 && source.releases == 0);
    CHECK(rig.queue.Stats().active == 0);
}

// 블록 압축 텍스처의 새 가장 큰 mip은 폭과 높이가 블록의 배수여야 한다.
TEST(MipTransfer_BlockCompressedTopMipIsBlockAligned) {
    TransferRig rig(RenderLaneMode::Inline);
    graphics::TextureDesc square = TextureOf(16, 16, 5);
    square.format = graphics::PixelFormat::BC7UnormSrgb;
    const RenderHandle first = rig.AddTexture(square, 4);
    // 16, 8, 4, 2, 1: 가장 큰 mip이 4×4인 셋까지는 되고 2×2인 둘은 안 된다.
    CHECK(rig.queue.Begin(TransferOf(first, square, 4, 2, nullptr)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.queue.Begin(TransferOf(first, square, 4, 3, nullptr)));
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::None && rig.results[0].residentMips == 3);

    // 24×8의 다음 mip 12×4는 되고, 그다음 6×2는 폭과 높이가 모두 어긋난다.
    graphics::TextureDesc wide = TextureOf(24, 8, 5);
    wide.format = graphics::PixelFormat::BC1Unorm;
    const RenderHandle second = rig.AddTexture(wide, 5);
    CHECK(rig.queue.Begin(TransferOf(second, wide, 5, 3, nullptr)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.queue.Begin(TransferOf(second, wide, 5, 4, nullptr)));
    rig.Settle();
    CHECK(rig.results.Size() == 2);
}

// ASTC의 블록 6×6은 2의 거듭제곱과 맞지 않지만, 그 형식에는 블록 규칙이 없다.
TEST(MipTransfer_AstcTopMipNeedsNoAlignment) {
    TransferRig rig(RenderLaneMode::Inline);
    graphics::TextureDesc desc = TextureOf(64, 64, 7);
    desc.format = graphics::PixelFormat::ASTC6x6Unorm;
    const RenderHandle handle = rig.AddTexture(desc, 3);
    MipSource source(rig.allocator);
    source.immediate = true;
    REQUIRE(rig.queue.Begin(TransferOf(handle, desc, 3, 7, &source)));
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::None && rig.results[0].residentMips == 7);

    for (uint32 mips = 1; mips <= 7; ++mips) {
        CHECK(MipTransferQueue::CanReside(desc, mips));
    }

    desc.format = graphics::PixelFormat::BC7Unorm;
    CHECK(!MipTransferQueue::CanReside(desc, 0) && !MipTransferQueue::CanReside(desc, 2));
    CHECK(MipTransferQueue::CanReside(desc, 3) && MipTransferQueue::CanReside(desc, 7));
    CHECK(!MipTransferQueue::CanReside(desc, 8));
}

// staging 예산보다 큰 mip 하나는 다른 staging이 없을 때 올린다(16384 × 8192 × 4 byte = 512 MiB).
TEST(MipTransfer_OversizedMipWaitsToBeAlone) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(16384, 8192, 15);
    const RenderHandle handle = rig.AddTexture(full, 14);
    MipSource source(rig.allocator);
    auto other = rig.device.AcquireStaging(64);
    REQUIRE(other);
    CHECK(rig.queue.Begin(TransferOf(handle, full, 14, 15, &source)).Error() ==
          ErrorCode::CapacityExceeded);
    rig.device.ReleaseStaging(other.Value().handle);
    auto begun = rig.queue.Begin(TransferOf(handle, full, 14, 15, &source));
    REQUIRE(begun);
    CHECK(rig.queue.Stats().stagingBytes == 512ull << 20);
    source.cancelCompletes = true;
    rig.queue.Cancel(begun.Value());
    rig.Settle();
    CHECK(rig.results.Size() == 1);
}

// staging 예산이 차면 시작하지 않는다. 자리가 나면 같은 요청이 된다.
TEST(MipTransfer_StagingBudgetDefersTheTransfer) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(4096, 4096, 13);
    const RenderHandle handle = rig.AddTexture(full, 12);
    MipSource source(rig.allocator);
    auto other = rig.device.AcquireStaging(graphics::DefaultStagingBudgetBytes - (32ull << 20));
    REQUIRE(other);
    CHECK(rig.queue.Begin(TransferOf(handle, full, 12, 13, &source)).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(rig.queue.Stats().active == 0 && source.reads == 0 && source.releases == 0);
    rig.device.ReleaseStaging(other.Value().handle);
    auto begun = rig.queue.Begin(TransferOf(handle, full, 12, 13, &source));
    REQUIRE(begun);
    source.cancelCompletes = true;
    rig.queue.Cancel(begun.Value());
    rig.Settle();
    CHECK(rig.results.Size() == 1);
}

// 여러 전송이 함께 진행하고, 끝난 것부터 결과가 온다.
TEST(MipTransfer_ManyTransfersFinishIndependently) {
    TransferRig rig(RenderLaneMode::Thread);
    const graphics::TextureDesc full = TextureOf(32, 32, 6);
    constexpr uint32 Count = 9;
    RenderHandle handles[Count];
    MipTransferHandle transfers[Count];
    MipSource slow(rig.allocator);
    MipSource fast(rig.allocator);
    fast.immediate = true;
    for (uint32 index = 0; index < Count; ++index) {
        handles[index] = rig.AddTexture(full, 3);
        auto begun =
            rig.queue.Begin(TransferOf(handles[index], full, 3, 6, index % 2 == 0 ? &slow : &fast));
        REQUIRE(begun);
        transfers[index] = begun.Value();
    }

    rig.Settle();
    CHECK(rig.results.Size() == Count / 2);
    for (const MipTransferResult& result : rig.results) {
        CHECK(result.error == ErrorCode::None);
        CHECK(result.transfer == transfers[1] || result.transfer == transfers[3] ||
              result.transfer == transfers[5] || result.transfer == transfers[7]);
    }

    CHECK(rig.queue.Stats().active == Count - Count / 2);
    CHECK(rig.queue.Stats().reading == Count - Count / 2);
    slow.CompleteAll();
    rig.Settle();
    CHECK(rig.results.Size() == Count);
    CHECK(slow.releases == Count - Count / 2 && fast.releases == Count / 2);
    for (RenderHandle handle : handles) {
        const graphics::TextureDesc* desc = rig.device.TextureDescOf(rig.Current(handle));
        REQUIRE(desc != nullptr);
        CHECK(desc->mipLevels == 6 && desc->width == 32);
    }
}

// Begin의 어느 할당이 실패해도 남는 것이 없고, 결과의 할당이 실패하면 결과가 남는다.
TEST(MipTransfer_AllocationFailuresLoseNothing) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    TransferRig rig(RenderLaneMode::Inline, failing);
    const graphics::TextureDesc full = TextureOf(32, 32, 6);
    const RenderHandle handle = rig.AddTexture(full, 3);
    MipSource source(rig.allocator);
    source.immediate = true;
    bool begun = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !begun && attempt < 16; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto result = rig.queue.Begin(TransferOf(handle, full, 3, 6, &source));
        failing.DisableFailure();
        begun = result.IsOk();
        if (!begun) {
            ++failures;
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(rig.queue.Stats().active == 0 && source.reads == 0 && source.releases == 0);
            CHECK(rig.device.StagingStatistics().acquired == 0);
        }
    }

    REQUIRE(begun);
    CHECK(failures == 3);
    Array<MipTransferResult> results(failing);
    failing.FailFromAttempt(1);
    CHECK(rig.queue.Update(results).Error() == ErrorCode::OutOfMemory);
    CHECK(rig.queue.Update(results).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(source.releases == 0 && results.IsEmpty());
    REQUIRE(rig.queue.Update(results));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].error == ErrorCode::None && results[0].residentMips == 6);
    CHECK(source.releases == 1 && rig.queue.Stats().completed == 1);
}

namespace {

// 다른 스레드에서 읽기를 기다린다. 돌아왔을 때 마지막 읽기가 끝나는 중이었는지 적는다.
struct ReadWaiter {
    static void Run(void* argument) noexcept {
        auto& waiter = *static_cast<ReadWaiter*>(argument);
        waiter.entered.Signal();
        waiter.queue->WaitForReads();
        waiter.returnedAfterLast = platform::AtomicLoad(&waiter.isLastCompleting) != 0;
    }

    MipTransferQueue* queue = nullptr;
    platform::ManualResetEvent entered;
    uint32 isLastCompleting = 0;
    // 스레드가 끝난 뒤에 읽는다.
    bool returnedAfterLast = false;
};

} // namespace

// 읽기는 다른 스레드에서 끝날 수 있고, WaitForReads는 마지막 읽기가 끝날 때까지 막는다. 기다리기
// 시작한 것을 확인한 뒤에 읽기를 끝내고, 스레드가 갈리는 순서가 달라지도록 여러 번 한다.
TEST(MipTransfer_WaitForReadsSeesOtherThreads) {
    for (RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        const graphics::TextureDesc full = TextureOf(64, 64, 7);
        const RenderHandle handle = rig.AddTexture(full, 2);
        MipSource source(rig.allocator);
        // 읽는 것이 없으면 바로 돌아온다.
        rig.queue.WaitForReads();
        constexpr uint32 Rounds = 32;
        for (uint32 round = 0; round < Rounds; ++round) {
            REQUIRE(rig.queue.Begin(TransferOf(handle, full, 2, 7, &source)));
            ReadWaiter waiter;
            waiter.queue = &rig.queue;
            platform::Thread thread;
            REQUIRE(thread.Start(&ReadWaiter::Run, &waiter) == platform::ThreadStatus::Success);
            CHECK(waiter.entered.Wait() == platform::WaitResult::Signaled);
            while (source.pending.Size() > 1) {
                source.Complete();
            }

            platform::AtomicStore(&waiter.isLastCompleting, 1u);
            source.Complete();
            REQUIRE(thread.Join() == platform::ThreadStatus::Success);
            CHECK(waiter.returnedAfterLast && rig.queue.Stats().reading == 0);
            rig.Settle();
            REQUIRE(rig.results.Size() == 1);
            CHECK(rig.results[0].error == ErrorCode::None && rig.results[0].residentMips == 7);
            rig.results.Clear();
            REQUIRE(rig.queue.Begin(TransferOf(handle, full, 7, 2, nullptr)));
            rig.Settle();
            REQUIRE(rig.results.Size() == 1);
            CHECK(rig.results[0].error == ErrorCode::None && rig.results[0].residentMips == 2);
            rig.results.Clear();
        }
    }
}

namespace {

// Cancel을 부르는 도중에 다른 스레드가 바로 그 읽기를 끝낸다. 취소와 완료가 겹치는 순서를 이벤트로
// 정한다.
class OverlappingSource final : public render::RenderStreamSource {
public:
    Result<void> Read(render::RenderStreamRead& read,
                      render::RenderStreamPriority) noexcept override {
        read_ = &read;
        return Result<void>::Success();
    }

    void Cancel(render::RenderStreamRead& read) noexcept override {
        ++cancels;
        CHECK(&read == read_);
        cancelEntered_.Signal();
        CHECK(completed_.Wait() == platform::WaitResult::Signaled);
    }

    void OnRendererReleased() noexcept override {
        ++releases;
    }

    static void CompleteDuringCancel(void* argument) noexcept {
        auto& source = *static_cast<OverlappingSource*>(argument);
        CHECK(source.cancelEntered_.Wait() == platform::WaitResult::Signaled);
        source.read_->complete(*source.read_, ErrorCode::None);
        source.completed_.Signal();
    }

    uint32 cancels = 0;
    uint32 releases = 0;

private:
    render::RenderStreamRead* read_ = nullptr;
    platform::ManualResetEvent cancelEntered_;
    platform::ManualResetEvent completed_;
};

} // namespace

// 취소를 요청하는 사이에 읽기가 끝나도 결과는 한 번, 취소로 온다.
TEST(MipTransfer_CompletionDuringCancel) {
    TransferRig rig(RenderLaneMode::Inline);
    const graphics::TextureDesc full = TextureOf(64, 64, 7);
    const RenderHandle handle = rig.AddTexture(full, 6);
    const graphics::TextureHandle before = rig.Current(handle);
    OverlappingSource source;
    MipTransferDesc desc = TransferOf(handle, full, 6, 7, nullptr);
    desc.source = &source;
    auto begun = rig.queue.Begin(desc);
    REQUIRE(begun);
    platform::Thread thread;
    REQUIRE(thread.Start(&OverlappingSource::CompleteDuringCancel, &source) ==
            platform::ThreadStatus::Success);
    rig.queue.Cancel(begun.Value());
    CHECK(thread.Join() == platform::ThreadStatus::Success);
    CHECK(rig.queue.Stats().reading == 0);
    rig.Settle();
    REQUIRE(rig.results.Size() == 1);
    CHECK(rig.results[0].error == ErrorCode::Cancelled && rig.results[0].residentMips == 6);
    CHECK(source.cancels == 1 && source.releases == 1);
    CHECK(rig.Current(handle) == before && rig.device.StagingUploads().IsEmpty());
    CHECK(rig.device.StagingStatistics().acquired == 0);
}

// lease를 기다리는 전송도 문서에 적은 종료 순서로 끝난다. lease가 풀리기를 기다리지 않는다.
TEST(MipTransfer_ShutdownWhileWaitingForALease) {
    for (RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        const graphics::TextureDesc full = TextureOf(64, 64, 7);
        const RenderHandle handle = rig.AddTexture(full, 5);
        MipSource source(rig.allocator);
        source.immediate = true;
        auto lease = rig.lane.Handles().AcquireLease(handle, render::RenderResourceKind::Texture);
        REQUIRE(lease);
        CHECK(rig.queue.Begin(TransferOf(handle, full, 5, 7, &source)));
        rig.Settle();
        CHECK(rig.results.IsEmpty() && rig.queue.Stats().active == 1);
        rig.queue.CancelAll();
        rig.queue.WaitForReads();
        CHECK(rig.queue.Update(rig.results));
        CHECK(rig.lane.Drain(render::RenderDrainReason::Shutdown));
        CHECK(rig.queue.Update(rig.results));
        CHECK(rig.results.Size() == 1 && rig.queue.Stats().active == 0);
        CHECK(rig.results.Size() == 1 && rig.results[0].error == ErrorCode::Cancelled);
        CHECK(source.releases == 1 && rig.device.LiveTextures() == 1);
        rig.lane.Handles().ReleaseLease(lease.Value());
    }
}

// 문서에 적은 종료 순서는 어느 단계의 전송이든 결과를 받게 한다.
TEST(MipTransfer_ShutdownOrderCollectsEverything) {
    for (RenderLaneMode mode : BothModes) {
        TransferRig rig(mode);
        const graphics::TextureDesc full = TextureOf(64, 64, 7);
        MipSource held(rig.allocator);
        held.cancelCompletes = true;
        MipSource finished(rig.allocator);
        finished.immediate = true;
        REQUIRE(rig.queue.Begin(TransferOf(rig.AddTexture(full, 3), full, 3, 7, &held)));
        REQUIRE(rig.queue.Begin(TransferOf(rig.AddTexture(full, 3), full, 3, 7, &finished)));
        rig.queue.CancelAll();
        rig.queue.WaitForReads();
        CHECK(rig.queue.Update(rig.results));
        CHECK(rig.lane.Drain(render::RenderDrainReason::Shutdown));
        CHECK(rig.queue.Update(rig.results));
        CHECK(rig.results.Size() == 2);
        CHECK(held.releases == 1 && finished.releases == 1);
        CHECK(rig.queue.Stats().active == 0 && rig.queue.Stats().cancelled == 2);
    }
}

// lane이 닫힌 뒤에 넘기려 한 전송은 오류로 끝난다.
TEST(MipTransfer_ClosedLaneFailsTheTransfer) {
    SystemAllocator allocator;
    render::testing::RecordingDevice device(allocator);
    render::RenderLane lane(allocator, device);
    render::RenderLaneConfig config;
    config.mode = RenderLaneMode::Thread;
    config.hangTimeoutMs = 0;
    REQUIRE(lane.Start(config));
    MipTransferQueue queue(allocator, lane, device);
    MipSource source(allocator);
    source.immediate = true;
    const graphics::TextureDesc full = TextureOf(16, 16, 5);
    auto begun = queue.Begin(TransferOf(RenderHandle{SlotHandle{0, 1}}, full, 2, 5, &source));
    CHECK(begun);
    CHECK(lane.Shutdown());
    Array<MipTransferResult> results(allocator);
    CHECK(queue.Update(results));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].error == ErrorCode::ShuttingDown && results[0].residentMips == 2);
    CHECK(source.releases == 1 && device.StagingStatistics().acquired == 0);
}
