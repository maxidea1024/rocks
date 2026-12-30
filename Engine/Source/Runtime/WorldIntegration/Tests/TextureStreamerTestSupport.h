#pragma once

#include "../../TextureStreaming/Tests/MipTransferTestSupport.h"
#include "../../TextureStreaming/Tests/ResidencyTestSupport.h"

#include <WorldIntegration/Textures/TextureStreamer.h>

// TextureStreamer 시험이 함께 쓰는 도구다(Docs/Design/TextureStreaming 5.7.8절).
namespace rocks::texture_streamer_test {

// 장치의 프레임 하나를 끝내는 렌더 lane 작업이다.
struct FrameEnd {};

} // namespace rocks::texture_streamer_test

ROCKS_LANE_TRANSFERABLE(rocks::texture_streamer_test::FrameEnd);

namespace rocks::texture_streamer_test {

using streaming::residency_test::AllMips;
using streaming::residency_test::Mebibyte;
using streaming::residency_test::TailMips;

// StreamerRig의 관찰 지점이 보는 World다.
inline constexpr uint32 MainWorld = 0;

// RGBA8 정사각 텍스처의 작은 mip mips개가 차지하는 바이트다.
constexpr uint64 BytesOf(uint32 mips) noexcept {
    uint64 bytes = 0;
    for (uint32 mip = 0; mip < mips; ++mip) {
        bytes += (uint64{4} << mip) << mip;
    }

    return bytes;
}

inline AssetId AssetOf(uint64 number) noexcept {
    return AssetId{Guid{0x7e57000000000000ull, number}};
}

// 메모리로 mip을 주는 곳이다. 모든 전송이 소스 하나를 나눠 쓴다.
class MemoryMips final : public TextureMipProvider {
public:
    explicit MemoryMips(Allocator& allocator) noexcept : source(allocator) {
        source.immediate = true;
        source.cancelCompletes = true;
    }

    Result<render::RenderStreamSource*> OpenMips(AssetId asset, render::RenderHandle,
                                                 uint32 firstMip,
                                                 uint32 mipCount) noexcept override {
        ++attempts;
        lastAsset = asset;
        lastFirstMip = firstMip;
        lastMipCount = mipCount;
        if (openError != ErrorCode::None) {
            return Result<render::RenderStreamSource*>::Failure(openError);
        }

        ++opened;
        return Result<render::RenderStreamSource*>::Success(&source);
    }

    streaming::transfer_test::MipSource source;
    ErrorCode openError = ErrorCode::None;
    AssetId lastAsset;
    uint32 lastFirstMip = 0;
    uint32 lastMipCount = 0;
    uint32 attempts = 0;
    uint32 opened = 0;
};

// 장치, lane, streamer를 한데 묶는다. 원점에 관찰 지점(화면 크기 1)이 하나 있어서, 점 하나에 놓은
// 기록의 요구 크기는 texelFactor ÷ 거리다. 스트리밍을 켠 채로 시작하고 계산은 다음 Tick에서 거둔다.
struct StreamerRig {
    explicit StreamerRig(WorkerScheduler* scheduler = nullptr,
                         render::RenderLaneMode mode = render::RenderLaneMode::Inline) noexcept
        : StreamerRig(scheduler, transfer.allocator, mode) {
    }

    StreamerRig(WorkerScheduler* scheduler, Allocator& streamerAllocator,
                render::RenderLaneMode mode = render::RenderLaneMode::Inline) noexcept
        : transfer(mode), mips(transfer.allocator),
          streamer(streamerAllocator, scheduler, transfer.lane, transfer.device, mips),
          view(streaming::residency_test::ViewAt(0.0)) {
        input.viewpoints = Span<const streaming::StreamingViewpoint>(&view, 1);
        settings.framesPerUpdate = 1;
        Configure();
        streamer.SetEnabled(true);
    }

    ~StreamerRig() noexcept {
        streamer.Shutdown();
        // 연 소스는 모두 한 번씩 돌려받는다.
        CHECK(mips.source.releases == mips.opened);
        CHECK(mips.source.pending.IsEmpty());
    }

    void Configure() noexcept {
        CHECK(streamer.SetSettings(settings));
    }

    // 한 변이 2^(mipCount − 1)인 RGBA8 텍스처의 등록 값이다. 가장 작은 resident개가 이미 상주한다.
    StreamedTextureDesc Describe(AssetId asset, uint32 mipCount, uint32 resident) noexcept {
        StreamedTextureDesc desc;
        desc.asset = asset;
        const uint32 side = 1u << (mipCount - 1);
        desc.fullDesc = streaming::transfer_test::TextureOf(side, side, mipCount);
        desc.handle = transfer.AddTexture(desc.fullDesc, resident);
        desc.plan = streaming::residency_test::SquareTexture(mipCount, resident, 4);
        desc.residentMips = resident;
        return desc;
    }

    StreamedTextureId Add(const StreamedTextureDesc& desc) noexcept {
        auto added = streamer.Add(desc);
        CHECK(added);
        return added ? added.Value() : StreamedTextureId{};
    }

    StreamedTextureId Add(AssetId asset, uint32 mipCount = 11, uint32 resident = 4) noexcept {
        return Add(Describe(asset, mipCount, resident));
    }

    // 꼬리는 tail개이고 지금은 모든 mip이 올라와 있는 텍스처다.
    StreamedTextureId AddWhole(AssetId asset, uint32 mipCount, uint32 tail) noexcept {
        StreamedTextureDesc desc = Describe(asset, mipCount, mipCount);
        desc.plan = streaming::residency_test::SquareTexture(mipCount, tail, 4);
        return Add(desc);
    }

    // x축 위의 점이다.
    static TextureUserPlace At(double distance) noexcept {
        const Vector3<double> point(distance, 0.0, 0.0);
        return TextureUserPlace{.bounds = Box<double>(point, point)};
    }

    TextureUserId Use(AssetId asset, double distance, float texelFactor,
                      uint32 world = MainWorld) noexcept {
        const TextureUse use{.texture = asset, .texelFactor = texelFactor};
        auto added = streamer.AddUser(world, At(distance), Span<const TextureUse>(&use, 1));
        CHECK(added);
        return added ? added.Value() : TextureUserId{};
    }

    // 관찰 지점이 direction 쪽만 보게 한다. 부르기 전에는 모든 것이 보인다.
    void Look(const Vector3<double>& direction) noexcept {
        view.frustum = streaming::residency_test::LooksToward(direction);
    }

    static void EndFrameOnLane(render::RenderLaneContext& context, FrameEnd&) noexcept {
        CHECK(context.Device().SubmitUploads());
        CHECK(context.Device().WaitIdle());
    }

    void Tick(uint32 count = 1) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            streamer.Tick(input);
            transfer.Drain();
            // 실제 장치처럼 프레임이 지나면 업로드를 내고 다 쓴 staging을 되찾는다.
            CHECK(transfer.lane.PostResource(FrameEnd{}, &EndFrameOnLane));
            transfer.Drain();
        }
    }

    // 더 바뀔 것이 없을 때까지 돈다.
    void Settle() noexcept {
        for (uint32 index = 0; index < 400; ++index) {
            Tick();
            if (streamer.IsSettled()) {
                return;
            }
        }

        CHECK(false);
    }

    // 장치 텍스처의 mip 수다. 등록이 아는 수와 늘 같아야 한다.
    uint32 DeviceMips(render::RenderHandle handle) noexcept {
        const graphics::TextureDesc* desc = transfer.device.TextureDescOf(transfer.Current(handle));
        return desc != nullptr ? desc->mipLevels : 0;
    }

    streaming::transfer_test::TransferRig transfer;
    MemoryMips mips;
    TextureStreamer streamer;
    streaming::StreamingViewpoint view;
    streaming::ResidencySettings settings;
    TextureStreamerInput input;
};

inline TexturePinState StateOf(const StreamerRig& rig, TexturePinId pin) noexcept {
    return rig.streamer.PinStatus(pin).state;
}

} // namespace rocks::texture_streamer_test
