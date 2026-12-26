#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Texture/RenderTargetTexture.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// render target의 올리기, 지우기, 쓰기의 끝, 읽어 오기 시험이다(Docs/Design/
// RenderTargetTexture.ko.md 5.3·5.5절, 10절 RT3). 순서와 오류를 기록 장치에서 보고, 픽셀 값은 네
// 백엔드의 self test가 본다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using rocks::render::testing::RecordingDevice;

namespace render_target_transfer_tests_file {

constexpr uint64 TargetA = 21;
constexpr uint64 TextureB = 22;
constexpr uint64 Missing = 99;
constexpr uint32 Width = 8;
constexpr uint32 Height = 4;
// R32Float 픽셀 하나다.
constexpr uint32 PixelBytes = 4;

bool StartTarget(TextureRenderCacheRig& rig, bool autoGenerateMips = false) noexcept {
    RenderTargetNode node{TargetA, Width, Height, RenderTargetTextureFormat::R32Float};
    node.autoGenerateMips = autoGenerateMips;
    return rig.ready && rig.AddRenderTarget(node) && rig.Start(true) &&
           rig.cache->Acquire(FixedId(TargetA)).IsOk() && rig.RunFrame() &&
           rig.InfoOf(TargetA).state == TextureRenderState::Ready;
}

// 마지막 op 호출의 자리다(없으면 호출 수).
usize LastCall(const TextureRenderCacheRig& rig, RecordingDevice::Op op) noexcept {
    const Span<const RecordingDevice::Call> calls = rig.device.Calls();
    usize last = calls.Size();
    for (usize index = 0; index < calls.Size(); ++index) {
        last = calls[index].op == op ? index : last;
    }

    return last;
}

// 사각형과 mip을 올린다. 틀린 영역은 부른 자리에서 거절하고 lane에 올리지 않는다. 모양을 바꾼
// 틱에는 새 텍스처의 크기로 받는다.
TEST(WorldIntegration_RenderTargetUploads) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, true));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    const uint8 bytes[16 * 16 * PixelBytes] = {};
    const auto upload = [&](uint32 mip, const graphics::TextureRegion2D& region,
                            usize size) noexcept {
        return cache.UploadRenderTarget(target, mip, region, region.width * PixelBytes,
                                        Span<const uint8>(bytes, size));
    };
    CHECK(upload(0, {2, 1, 3, 2}, 3 * 2 * PixelBytes));
    CHECK(upload(1, {0, 0, 4, 2}, 4 * 2 * PixelBytes));
    (void)rig.DeliverNotices();
    CHECK(rig.CountOps(RecordingDevice::Op::UpdateTextureRegion) == 2);

    struct Row {
        uint32 mip;
        graphics::TextureRegion2D region;
        usize size;
    };
    const Row rows[] = {
        {0, {6, 0, 3, 1}, 3 * PixelBytes}, {0, {0, 0, 0, 1}, 0},
        {0, {0, 0, 2, 2}, 3 * PixelBytes}, {1, {0, 0, 5, 1}, 5 * PixelBytes},
        {4, {0, 0, 1, 1}, PixelBytes},     {0, {0, 0, 1, 1, 1}, PixelBytes},
    };
    for (const Row& row : rows) {
        CHECK(upload(row.mip, row.region, row.size).Error() == ErrorCode::InvalidArgument);
    }

    (void)rig.DeliverNotices();
    CHECK(rig.CountOps(RecordingDevice::Op::UpdateTextureRegion) == 2);
    CHECK(cache
              .UploadRenderTarget(FixedId(Missing), 0, {0, 0, 1, 1}, PixelBytes,
                                  Span<const uint8>(bytes, PixelBytes))
              .Error() == ErrorCode::NotFound);

    RenderTargetShape shape;
    shape.sizeX = 16;
    shape.sizeY = 16;
    shape.format = RenderTargetTextureFormat::R32Float;
    REQUIRE(cache.ReshapeRenderTarget(target, shape));
    CHECK(upload(0, {0, 0, 16, 16}, sizeof(bytes)));
    (void)rig.DeliverNotices();
    CHECK(rig.CountOps(RecordingDevice::Op::UpdateTextureRegion) == 3);
    REQUIRE(cache.Release(target));
}

// 지우기는 모든 백엔드 공통의 장치 함수로 간다. 쓰기의 끝은 내용 번호를 올리고, 새 판으로 바뀌어도
// 번호가 이어진다. render target이 아니면 받지 않는다.
TEST(WorldIntegration_RenderTargetClearAndFinish) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddRenderTarget({TargetA}) && rig.AddTexture(TextureNode{TextureB}));
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    REQUIRE(cache.Acquire(target) && cache.Acquire(FixedId(TextureB)));
    CHECK(cache.FinishRenderTargetWrite(target).Error() == ErrorCode::NotReady);
    REQUIRE(rig.RunFrame());
    CHECK(cache.ContentEpoch() == 0 && rig.InfoOf(TargetA).contentRevision == 0);

    REQUIRE(cache.ClearRenderTarget(target, LinearColor(0.5f, 2.0f, 0.0f, 0.25f)));
    (void)rig.DeliverNotices();
    CHECK(rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == 2);
    CHECK(rig.device.LastRenderTextureClear().g == 2.0f);
    REQUIRE(cache.FinishRenderTargetWrite(target));
    CHECK(cache.ContentEpoch() == 1 && rig.InfoOf(TargetA).contentRevision == 1);

    RenderTargetShape shape;
    shape.sizeX = 32;
    shape.sizeY = 32;
    REQUIRE(cache.ReshapeRenderTarget(target, shape));
    REQUIRE(cache.FinishRenderTargetWrite(target));
    REQUIRE(rig.RunFrame());
    Array<AssetId> changed(rig.allocator);
    cache.ReleaseRetired(cache.PublishNext(changed));
    CHECK(rig.InfoOf(TargetA).width == 32 && rig.InfoOf(TargetA).contentRevision == 2);

    CHECK(cache.FinishRenderTargetWrite(FixedId(TextureB)).Error() == ErrorCode::TypeMismatch);
    CHECK(cache.ClearRenderTarget(FixedId(TextureB), LinearColor()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(cache.ReadRenderTarget(FixedId(TextureB)).Error() == ErrorCode::TypeMismatch);
    CHECK(cache.FinishRenderTargetWrite(FixedId(Missing)).Error() == ErrorCode::NotFound);
    CHECK(cache.ContentEpoch() == 2);
    REQUIRE(cache.Release(target) && cache.Release(FixedId(TextureB)));
}

// 읽기는 packet을 낸 뒤에 lane에 오른다: 요청 뒤에 올린 내용이 먼저 실행된다. 결과는 한 번
// 가져간다.
TEST(WorldIntegration_RenderTargetReadsAfterPacket) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, true));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    constexpr uint8 Fill = 0x3c;
    rig.device.SetReadbackFill(Fill);
    auto number = cache.ReadRenderTarget(target, 0, 1);
    REQUIRE(number);
    const uint8 pixel[PixelBytes] = {};
    REQUIRE(cache.UploadRenderTarget(target, 0, {0, 0, 1, 1}, PixelBytes, pixel));
    CHECK(rig.DeliverNotices() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::RequestReadback) == 0);
    CHECK(cache.TakeRenderTargetRead(number.Value()).Error() == ErrorCode::NotReady);

    cache.PostRenderTargetReads();
    // 이미 올린 요청은 다시 올리지 않는다.
    cache.PostRenderTargetReads();
    CHECK(rig.DeliverNotices() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::RequestReadback) == 1);
    CHECK(LastCall(rig, RecordingDevice::Op::UpdateTextureRegion) <
          LastCall(rig, RecordingDevice::Op::RequestReadback));
    CHECK(rig.device.LastReadbackMip() == 1 && rig.device.LastReadbackLayer() == 0);
    auto read = cache.TakeRenderTargetRead(number.Value());
    REQUIRE(read);
    CHECK(read.Value().width == Width / 2 && read.Value().height == Height / 2);
    CHECK(read.Value().format == graphics::PixelFormat::R32Float);
    CHECK(read.Value().rowBytes == Width / 2 * PixelBytes);
    REQUIRE(!read.Value().pixels.View().IsEmpty());
    CHECK(read.Value().pixels.View()[0] == Fill);
    CHECK(cache.TakeRenderTargetRead(number.Value()).Error() == ErrorCode::NotFound);

    // 없는 이미지다.
    CHECK(cache.ReadRenderTarget(target, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.ReadRenderTarget(target, 0, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.ReadRenderTarget(FixedId(Missing)).Error() == ErrorCode::NotFound);
    REQUIRE(cache.Release(target));
}

// packet을 내지 않는 호스트에서는 요청한 프레임을 하나 지난 Update가 올린다.
TEST(WorldIntegration_RenderTargetReadsWithoutPacket) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig));
    TextureRenderCache& cache = *rig.cache;
    auto number = cache.ReadRenderTarget(FixedId(TargetA));
    REQUIRE(number);
    REQUIRE(rig.RunFrame());
    CHECK(rig.CountOps(RecordingDevice::Op::RequestReadback) == 0);
    REQUIRE(rig.RunFrame());
    CHECK(rig.CountOps(RecordingDevice::Op::RequestReadback) == 1);
    CHECK(cache.TakeRenderTargetRead(number.Value()));
    REQUIRE(cache.Release(FixedId(TargetA)));
}

// 텍스처를 놓거나 모양을 바꿔도 요청할 때의 텍스처를 읽는다.
TEST(WorldIntegration_RenderTargetReadsSurviveRelease) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    auto before = cache.ReadRenderTarget(target);
    RenderTargetShape shape;
    shape.sizeX = 16;
    shape.sizeY = 2;
    shape.format = RenderTargetTextureFormat::R32Float;
    REQUIRE(cache.ReshapeRenderTarget(target, shape));
    auto after = cache.ReadRenderTarget(target);
    REQUIRE(before && after);
    REQUIRE(cache.Release(target));
    (void)rig.DeliverNotices();
    CHECK(rig.CountOps(RecordingDevice::Op::RequestReadback) == 2);
    auto old = cache.TakeRenderTargetRead(before.Value());
    auto fresh = cache.TakeRenderTargetRead(after.Value());
    REQUIRE(old && fresh);
    CHECK(old.Value().width == Width && old.Value().height == Height);
    CHECK(fresh.Value().width == 16 && fresh.Value().height == 2);
}

// 놓은 읽기는 결과가 없고 장치 버퍼도 남지 않는다: 쌓인 동안, GPU를 기다리는 동안, 결과가 온 뒤.
TEST(WorldIntegration_RenderTargetReadCancel) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    auto queued = cache.ReadRenderTarget(target);
    REQUIRE(queued);
    cache.CancelRenderTargetRead(queued.Value());
    cache.PostRenderTargetReads();
    (void)rig.DeliverNotices();
    CHECK(rig.CountOps(RecordingDevice::Op::RequestReadback) == 0);

    rig.device.HoldCompletions(true);
    auto posted = cache.ReadRenderTarget(target);
    REQUIRE(posted);
    cache.PostRenderTargetReads();
    (void)rig.DeliverNotices();
    CHECK(rig.device.LiveReadbacks() == 1);
    CHECK(cache.TakeRenderTargetRead(posted.Value()).Error() == ErrorCode::NotReady);
    cache.CancelRenderTargetRead(posted.Value());
    rig.device.HoldCompletions(false);
    rig.device.CompleteAll();
    (void)rig.DeliverNotices();
    (void)rig.DeliverNotices();
    CHECK(rig.device.LiveReadbacks() == 0);

    auto done = cache.ReadRenderTarget(target);
    REQUIRE(done);
    cache.PostRenderTargetReads();
    (void)rig.DeliverNotices();
    cache.CancelRenderTargetRead(done.Value());
    cache.CancelRenderTargetRead(done.Value());
    for (const uint64 number : {queued.Value(), posted.Value(), done.Value()}) {
        CHECK(cache.TakeRenderTargetRead(number).Error() == ErrorCode::NotFound);
    }

    REQUIRE(cache.Release(target));
}

// 장치가 읽지 못하면 그 오류를 한 번 준다. 다음 요청은 따로다.
TEST(WorldIntegration_RenderTargetReadFailure) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    rig.device.SetReadbackError(ErrorCode::Destroyed);
    auto lost = cache.ReadRenderTarget(target);
    REQUIRE(lost);
    cache.PostRenderTargetReads();
    (void)rig.DeliverNotices();
    CHECK(cache.TakeRenderTargetRead(lost.Value()).Error() == ErrorCode::Destroyed);
    CHECK(cache.TakeRenderTargetRead(lost.Value()).Error() == ErrorCode::NotFound);
    rig.device.SetReadbackError(ErrorCode::None);
    auto again = cache.ReadRenderTarget(target);
    REQUIRE(again);
    cache.PostRenderTargetReads();
    (void)rig.DeliverNotices();
    CHECK(cache.TakeRenderTargetRead(again.Value()));
    REQUIRE(cache.Release(target));
}

// 읽는 중에 끝내면 쌓인 요청과 GPU를 기다리는 요청을 모두 놓는다.
TEST(WorldIntegration_RenderTargetReadShutdown) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig));
    TextureRenderCache& cache = *rig.cache;
    rig.device.HoldCompletions(true);
    auto posted = cache.ReadRenderTarget(FixedId(TargetA));
    REQUIRE(posted);
    cache.PostRenderTargetReads();
    (void)rig.DeliverNotices();
    auto queued = cache.ReadRenderTarget(FixedId(TargetA));
    REQUIRE(queued);
    cache.Shutdown();
    rig.device.HoldCompletions(false);
    rig.device.CompleteAll();
    (void)rig.DeliverNotices();
    (void)rig.DeliverNotices();
    CHECK(rig.device.LiveReadbacks() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::RequestReadback) == 1);
    for (const uint64 number : {posted.Value(), queued.Value()}) {
        CHECK(cache.TakeRenderTargetRead(number).Error() == ErrorCode::ShuttingDown);
    }

    CHECK(cache.ReadRenderTarget(FixedId(TargetA)).Error() == ErrorCode::ShuttingDown);
    cache.CancelRenderTargetRead(posted.Value());
    cache.PostRenderTargetReads();
}

// 층의 범위는 배열의 층, cube의 면, 그 mip의 volume 깊이다. 다른 표시의 통지는 줄이 받지 않는다.
TEST(WorldIntegration_RenderTargetReadQueueImages) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    render::RenderLane lane(allocator, device);
    RenderTargetReadQueue reads(allocator, lane);
    struct Row {
        graphics::TextureDimension dimension;
        uint32 depth;
        uint32 arraySize;
        uint32 mipLevel;
        uint32 images;
    };
    const Row rows[] = {
        {graphics::TextureDimension::Texture2D, 1, 1, 0, 1},
        {graphics::TextureDimension::Texture2DArray, 1, 5, 1, 5},
        {graphics::TextureDimension::TextureCube, 1, 1, 0, 6},
        {graphics::TextureDimension::Texture3D, 8, 1, 0, 8},
        {graphics::TextureDimension::Texture3D, 8, 1, 2, 2},
    };
    uint32 accepted = 0;
    for (const Row& row : rows) {
        graphics::TextureDesc desc;
        desc.dimension = row.dimension;
        desc.width = 8;
        desc.height = 8;
        desc.depth = row.depth;
        desc.arraySize = row.arraySize;
        desc.mipLevels = 3;
        desc.format = graphics::PixelFormat::RGBA16Float;
        CHECK(reads.Request({}, desc, row.mipLevel, row.images - 1));
        CHECK(reads.Request({}, desc, row.mipLevel, row.images).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(reads.Request({}, desc, 3, 0).Error() == ErrorCode::InvalidArgument);
        ++accepted;
    }

    CHECK(reads.Count() == accepted);
    reads.PostAll();
    render::RenderNotice other;
    other.kind = render::RenderNoticeKind::ReadbackReady;
    other.value = RenderTargetReadbackTag + 1;
    reads.HandleNotices(Span<const render::RenderNotice>(&other, 1));
    // lane이 시작하지 않아 올리지 못한 요청은 그 오류로 끝난다.
    CHECK(reads.Take(1).Error() != ErrorCode::NotReady);
    CHECK(reads.Count() == accepted - 1);
    reads.Shutdown();
    CHECK(reads.Count() == 0);
}

} // namespace render_target_transfer_tests_file
