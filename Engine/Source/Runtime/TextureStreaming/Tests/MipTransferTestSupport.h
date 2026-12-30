#pragma once

#include "../../RenderBase/Tests/RecordingDevice.h"

#include <Core/Memory/SystemAllocator.h>
#include <Meta/LaneTransfer.h>
#include <Platform/Memory.h>
#include <Platform/Sync.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderStreamSource.h>
#include <TestSupport/Test.h>
#include <TextureStreaming/MipTransferQueue.h>

// mip 전송 시험이 함께 쓰는 도구다(Docs/Design/TextureStreaming 5장).
namespace rocks::streaming::transfer_test {

// 처음 상태의 텍스처를 lane에서 만드는 작업이다. 상주 mip만 가진 텍스처를 handle에 잇는다.
struct ResidentTexture {
    render::RenderHandle handle;
    graphics::TextureDesc desc;
};

// 시험이 열 때까지 lane을 막는 작업이다. gate는 작업이 끝날 때까지 산다.
struct LaneGate {
    platform::ManualResetEvent* entered = nullptr;
    platform::ManualResetEvent* open = nullptr;
};

} // namespace rocks::streaming::transfer_test

ROCKS_LANE_TRANSFERABLE(rocks::streaming::transfer_test::ResidentTexture);
ROCKS_LANE_TRANSFERABLE(rocks::streaming::transfer_test::LaneGate);

namespace rocks::streaming::transfer_test {

// mip마다 PartByte(part)로 채워 주는 소스다. 시험이 complete를 내거나(기본), Read 안에서 바로 낸다.
class MipSource final : public render::RenderStreamSource {
public:
    explicit MipSource(Allocator& allocator) noexcept : pending(allocator) {
    }

    static uint8 PartByte(uint32 part) noexcept {
        return static_cast<uint8>(0x10 + part);
    }

    Result<void> Read(render::RenderStreamRead& read,
                      render::RenderStreamPriority priority) noexcept override {
        ++reads;
        lastPriority = priority;
        if (read.part == failPart) {
            return Result<void>::Failure(failError);
        }

        if (immediate) {
            Finish(read, ErrorCode::None);
        } else {
            CHECK(pending.TryPushBack(&read));
        }

        return Result<void>::Success();
    }

    // cancelCompletes면 아직 IO를 내지 않은 읽기처럼 이 호출 안에서 끝낸다.
    void Cancel(render::RenderStreamRead& read) noexcept override {
        ++cancels;
        for (usize index = 0; cancelCompletes && index < pending.Size(); ++index) {
            if (pending[index] == &read) {
                CHECK(pending.TryRemoveAt(index));
                Finish(read, ErrorCode::Cancelled);
                return;
            }
        }
    }

    void OnRendererReleased() noexcept override {
        ++releases;
    }

    // 가장 오래된 읽기를 끝낸다.
    void Complete(ErrorCode error = ErrorCode::None) noexcept {
        render::RenderStreamRead& read = *pending[0];
        CHECK(pending.TryRemoveAt(0));
        Finish(read, error);
    }

    void CompleteAll() noexcept {
        while (!pending.IsEmpty()) {
            Complete();
        }
    }

    Array<render::RenderStreamRead*> pending;
    bool immediate = false;
    bool cancelCompletes = false;
    // 이 번호의 읽기는 시작하지 못하고 failError로 끝난다.
    uint32 failPart = ~0u;
    ErrorCode failError = ErrorCode::NotFound;
    uint32 reads = 0;
    render::RenderStreamPriority lastPriority = render::RenderStreamPriority::Low;
    uint32 cancels = 0;
    uint32 releases = 0;

private:
    static void Finish(render::RenderStreamRead& read, ErrorCode error) noexcept {
        if (error == ErrorCode::None) {
            platform::MemorySet(read.destination.Data(), PartByte(read.part),
                                read.destination.Size());
        }

        read.complete(read, error);
    }
};

inline graphics::TextureDesc TextureOf(uint32 width, uint32 height, uint32 mipLevels) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.mipLevels = mipLevels;
    return desc;
}

// 장치, lane, 큐를 한데 묶는다. 장치의 기록은 Drain 뒤에만 읽는다.
struct TransferRig {
    explicit TransferRig(render::RenderLaneMode mode) noexcept : TransferRig(mode, allocator) {
    }

    TransferRig(render::RenderLaneMode mode, Allocator& queueAllocator) noexcept
        : TransferRig(mode, queueAllocator, allocator) {
    }

    TransferRig(render::RenderLaneMode mode, Allocator& queueAllocator,
                Allocator& laneAllocator) noexcept
        : device(allocator), lane(laneAllocator, device), queue(queueAllocator, lane, device),
          results(allocator), handles(allocator) {
        render::RenderLaneConfig config;
        config.mode = mode;
        // 시험은 대기 시간 상한에 기대지 않는다.
        config.hangTimeoutMs = 0;
        CHECK(lane.Start(config));
    }

    ~TransferRig() noexcept {
        for (render::RenderHandle handle : handles) {
            (void)lane.Retire(handle);
        }

        CHECK(lane.Shutdown());
        CHECK(device.LiveTextures() == 0);
        CHECK(device.StagingStatistics().acquired == 0);
    }

    TransferRig(const TransferRig&) = delete;
    TransferRig& operator=(const TransferRig&) = delete;

    // full의 작은 mip residentMips개만 상주하는 텍스처를 만든다. 실패하면 null handle이다.
    render::RenderHandle AddTexture(const graphics::TextureDesc& full,
                                    uint32 residentMips) noexcept {
        auto handle = lane.ReserveHandle(render::RenderResourceKind::Texture);
        if (!handle || !handles.TryPushBack(handle.Value())) {
            return {};
        }

        ResidentTexture texture;
        texture.handle = handle.Value();
        texture.desc = full;
        const uint32 skipped = full.mipLevels - residentMips;
        texture.desc.width = graphics::MipExtent(full.width, skipped);
        texture.desc.height = graphics::MipExtent(full.height, skipped);
        texture.desc.depth = graphics::MipExtent(full.depth, skipped);
        texture.desc.mipLevels = residentMips;
        texture.desc.isStreamed = true;
        texture.desc.deferredContents = true;
        CHECK(lane.PostResource(Move(texture), &CreateOnLane));
        Drain();
        return handle.Value();
    }

    void Drain() noexcept {
        CHECK(lane.Drain(render::RenderDrainReason::Test));
    }

    // 지금까지 낸 lane 작업이 끝날 때까지 기다린다. 장치를 비우거나 회수하지 않는다.
    void PassLane() noexcept {
        auto marker = lane.PostMarker();
        CHECK(marker && lane.WaitMarker(marker.Value()));
    }

    // 넘길 것을 넘기고, lane이 끝낸 뒤, 결과를 받는다.
    void Settle() noexcept {
        CHECK(queue.Update(results));
        Drain();
        CHECK(queue.Update(results));
    }

    graphics::TextureHandle Current(render::RenderHandle handle) noexcept {
        auto texture = lane.Handles().Texture(handle);
        return texture ? texture.Value() : graphics::TextureHandle{};
    }

    static void CreateOnLane(render::RenderLaneContext& context,
                             ResidentTexture& texture) noexcept {
        auto created = context.Device().CreateTexture(texture.desc, {});
        CHECK(created);
        CHECK(created && context.Handles().BindTexture(texture.handle, created.Value()));
    }

    static void WaitOnLane(render::RenderLaneContext&, LaneGate& gate) noexcept {
        gate.entered->Signal();
        CHECK(gate.open->Wait() == platform::WaitResult::Signaled);
    }

    SystemAllocator allocator;
    render::testing::RecordingDevice device;
    render::RenderLane lane;
    MipTransferQueue queue;
    Array<MipTransferResult> results;
    Array<render::RenderHandle> handles;
};

inline MipTransferDesc TransferOf(render::RenderHandle texture, const graphics::TextureDesc& full,
                                  uint32 residentMips, uint32 targetMips,
                                  MipSource* source) noexcept {
    MipTransferDesc desc;
    desc.texture = texture;
    desc.fullDesc = full;
    desc.residentMips = residentMips;
    desc.targetMips = targetMips;
    desc.source = source;
    return desc;
}

inline constexpr render::RenderLaneMode BothModes[] = {render::RenderLaneMode::Inline,
                                                       render::RenderLaneMode::Thread};

} // namespace rocks::streaming::transfer_test
