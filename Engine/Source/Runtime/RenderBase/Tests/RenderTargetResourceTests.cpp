#include "RecordingDevice.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <RenderBase/RenderTargetResource.h>
#include <TestSupport/Test.h>

// render target을 만들고 샘플러를 바꾸는 렌더 lane 작업의 시험이다(Docs/Design/
// RenderTargetTexture.ko.md 5.1절).
using namespace rocks;
using namespace rocks::render;
using rocks::render::testing::RecordingDevice;

namespace render_target_resource_tests_file {

struct TargetLaneRig {
    TargetLaneRig() noexcept : device(allocator), lane(allocator, device), notices(allocator) {
        RenderLaneConfig config;
        config.mode = RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        auto reserved = Result<RenderHandle>::Failure(ErrorCode::NotReady);
        if (lane.Start(config)) {
            reserved = lane.ReserveHandle(RenderResourceKind::Texture);
        }

        ready = reserved.IsOk();
        handle = ready ? reserved.Value() : RenderHandle{};
    }

    ~TargetLaneRig() noexcept {
        CHECK(lane.Shutdown());
        CHECK(lane.Handles().Count() == 0 && device.PendingRetireCount() == 0);
    }

    // handle의 render target을 만들고 lane이 끝날 때까지 돌린다.
    bool Create() noexcept {
        RenderTargetCreation creation;
        creation.handle = handle;
        creation.desc.width = 8;
        creation.desc.height = 4;
        creation.desc.format = graphics::PixelFormat::RGBA16Float;
        creation.desc.usage = graphics::TextureUsage::RenderTarget;
        creation.clearColor = graphics::ClearColor{0.5f, 0.25f, 0.0f, 1.0f};
        return lane.PostResource(Move(creation), &CreateRenderTargetOnLane).IsOk() && Finish();
    }

    bool ChangeSampler(graphics::Filter filter) noexcept {
        TextureSamplerChange change;
        change.handle = handle;
        change.sampler.filter = filter;
        return lane.PostResource(Move(change), &SetTextureSamplerOnLane).IsOk() && Finish();
    }

    bool Finish() noexcept {
        auto marker = lane.PostMarker();
        return marker && lane.WaitMarker(marker.Value()) && lane.Notices().TakeAll(notices);
    }

    // handle에 온 kind 통지 수다.
    uint32 CountNotices(RenderNoticeKind kind) const noexcept {
        uint32 count = 0;
        for (const RenderNotice& notice : notices) {
            count += notice.kind == kind && notice.handle == handle ? 1u : 0u;
        }

        return count;
    }

    uint32 CountOps(RecordingDevice::Op op) const noexcept {
        uint32 count = 0;
        for (const RecordingDevice::Call& call : device.Calls()) {
            count += call.op == op ? 1u : 0u;
        }

        return count;
    }

    SystemAllocator allocator;
    RecordingDevice device;
    RenderLane lane;
    Array<RenderNotice> notices;
    RenderHandle handle;
    bool ready = false;
};

// 만들고 지운 뒤에 Ready를 알린다. 샘플러는 텍스처를 그대로 두고 바뀐다.
TEST(RenderBase_RenderTargetCreatesAndClears) {
    TargetLaneRig rig;
    REQUIRE(rig.ready && rig.Create());
    CHECK(rig.CountNotices(RenderNoticeKind::ResourceReady) == 1);
    CHECK(rig.CountNotices(RenderNoticeKind::ResourceFailed) == 0);
    auto texture = rig.lane.Handles().Texture(rig.handle);
    REQUIRE(texture);
    CHECK(rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == 1);
    CHECK(rig.device.LastRenderTextureClear().r == 0.5f);

    REQUIRE(rig.ChangeSampler(graphics::Filter::Point));
    CHECK(rig.CountOps(RecordingDevice::Op::SetTextureSampler) == 1);
    CHECK(rig.device.LastTextureSampler().filter == graphics::Filter::Point);
    CHECK(rig.lane.Handles().Texture(rig.handle).Value() == texture.Value());
    REQUIRE(rig.lane.Retire(rig.handle));
}

// 있는 render target을 다시 지운다. 장치가 거절하거나 장치 텍스처가 없으면 통지 없이 끝난다.
TEST(RenderBase_RenderTargetClearOnLane) {
    TargetLaneRig rig;
    REQUIRE(rig.ready && rig.Create());
    const auto clear = [&rig](float red) noexcept {
        RenderTargetClear value;
        value.handle = rig.handle;
        value.color = graphics::ClearColor{red, 0.0f, 0.0f, 0.0f};
        return rig.lane.PostResource(Move(value), &ClearRenderTargetOnLane).IsOk() && rig.Finish();
    };
    REQUIRE(clear(0.75f));
    CHECK(rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == 2);
    CHECK(rig.device.LastRenderTextureClear().r == 0.75f);
    REQUIRE(rig.lane.Retire(rig.handle));
    REQUIRE(clear(0.25f));
    CHECK(rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == 2);
    CHECK(rig.CountNotices(RenderNoticeKind::ResourceFailed) == 0);
}

// 기록 장치의 ClearRenderTexture는 실제 장치와 같은 것을 거부한다.
TEST(RenderBase_RecordingDeviceClearRules) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    graphics::TextureDesc desc;
    desc.width = 4;
    desc.height = 4;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = device.CreateTexture(desc, {});
    desc.sampleCount = 4;
    auto multisampled = device.CreateTexture(desc, {});
    desc.sampleCount = 1;
    desc.usage = graphics::TextureUsage::Storage;
    auto storage = device.CreateTexture(desc, {});
    REQUIRE(target && multisampled && storage);
    auto view = device.CreateTextureView(target.Value(), graphics::TextureViewDesc{});
    REQUIRE(view);
    const graphics::ClearColor color;
    CHECK(device.ClearRenderTexture(target.Value(), color));
    for (const graphics::TextureHandle texture :
         {multisampled.Value(), storage.Value(), view.Value()}) {
        CHECK(device.ClearRenderTexture(texture, color).Error() == ErrorCode::InvalidArgument);
    }

    graphics::PassDesc pass;
    pass.colorCount = 1;
    pass.colors[0].texture = target.Value();
    REQUIRE(device.BeginPass(pass));
    CHECK(device.ClearRenderTexture(target.Value(), color).Error() == ErrorCode::Busy);
    REQUIRE(device.EndFrame());
    device.Retire(view.Value());
    device.Retire(storage.Value());
    device.Retire(multisampled.Value());
    device.Retire(target.Value());
    CHECK(device.ClearRenderTexture(target.Value(), color).Error() == ErrorCode::StaleHandle);
}

// 만들거나 지우지 못하면 Failed다. 지우지 못한 텍스처는 남기지 않고, 샘플러 바꾸기는 무동작이다.
TEST(RenderBase_RenderTargetCreationFailures) {
    for (const bool isClearFailure : {false, true}) {
        TargetLaneRig rig;
        REQUIRE(rig.ready);
        if (isClearFailure) {
            rig.device.SetClearRenderTextureError(ErrorCode::OutOfMemory);
        } else {
            rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
        }

        REQUIRE(rig.Create());
        CHECK(rig.CountNotices(RenderNoticeKind::ResourceReady) == 0);
        CHECK(rig.CountNotices(RenderNoticeKind::ResourceFailed) == 1);
        CHECK(!rig.lane.Handles().Texture(rig.handle));
        CHECK(rig.CountOps(RecordingDevice::Op::RetireTexture) == (isClearFailure ? 1u : 0u));
        REQUIRE(rig.ChangeSampler(graphics::Filter::Point));
        CHECK(rig.CountOps(RecordingDevice::Op::SetTextureSampler) == 0);
        REQUIRE(rig.lane.Retire(rig.handle));
    }
}

} // namespace render_target_resource_tests_file
