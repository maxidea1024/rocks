#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <RenderBase/GenerateMips.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderTargetResource.h>
#include <TestSupport/NFailAllocator.h>
#include <Texture/RenderTargetTexture.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// render target의 올리기, 지우기, 쓰기의 끝, 읽어 오기 시험이다(Docs/Design/
// RenderTargetTexture 5.3·5.5절, 10절 RT3). 순서와 오류를 기록 장치에서 보고, 픽셀 값은 네
// 백엔드의 self test가 본다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using rocks::render::testing::RecordingDevice;

namespace render_target_transfer_tests_file {

// 순서만 보는 프레임 packet이다(값 없음).
struct LaneOrderPacket {
    uint32 unused = 0;
};

} // namespace render_target_transfer_tests_file

ROCKS_LANE_TRANSFERABLE(render_target_transfer_tests_file::LaneOrderPacket);

namespace render_target_transfer_tests_file {

constexpr uint64 TargetA = 21;
constexpr uint64 TextureB = 22;
constexpr uint64 Missing = 99;
constexpr uint32 Width = 8;
constexpr uint32 Height = 4;
// R32Float 픽셀 하나다.
constexpr uint32 PixelBytes = 4;

bool StartTarget(TextureRenderCacheRig& rig, bool autoGenerateMips = false,
                 render::RenderLaneProcessor* processor = nullptr) noexcept {
    RenderTargetNode node{TargetA, Width, Height, RenderTargetTextureFormat::R32Float};
    node.autoGenerateMips = autoGenerateMips;
    return rig.ready && rig.AddRenderTarget(node) && rig.Start(true, processor) &&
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
    cache.ReleaseRetired(rig.PublishNext(changed));
    CHECK(rig.InfoOf(TargetA).width == 32 && rig.InfoOf(TargetA).contentRevision == 2);

    CHECK(cache.FinishRenderTargetWrite(FixedId(TextureB)).Error() == ErrorCode::TypeMismatch);
    CHECK(cache.ClearRenderTarget(FixedId(TextureB), LinearColor()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(cache.ReadRenderTarget(FixedId(TextureB)).Error() == ErrorCode::TypeMismatch);
    CHECK(cache.FinishRenderTargetWrite(FixedId(Missing)).Error() == ErrorCode::NotFound);
    CHECK(cache.ContentEpoch() == 2);
    REQUIRE(cache.Release(target) && cache.Release(FixedId(TextureB)));
}

// lane 작업이 엔진 렌더 자원을 찾은 수를 센다. 자원은 없으므로 mip은 만들지 않는다.
class ResourceProbe final : public render::RenderLaneProcessor {
public:
    render::EngineRenderResources* EngineResources() noexcept override {
        ++asked;
        return nullptr;
    }

    uint32 asked = 0;
};

// 자동 생성을 켠 render target은 쓰기를 끝낼 때 lane이 mip을 만든다. 쓴 쪽이 이미 만들었거나
// 켜지 않았으면 올리지 않는다.
TEST(WorldIntegration_RenderTargetFinishRebuildsMips) {
    ResourceProbe probe;
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    RenderTargetNode mips{TargetA, Width, Height, RenderTargetTextureFormat::R32Float};
    mips.autoGenerateMips = true;
    REQUIRE(rig.AddRenderTarget(mips));
    REQUIRE(rig.AddRenderTarget({TextureB, Width, Height, RenderTargetTextureFormat::R32Float}));
    REQUIRE(rig.Start(true, &probe));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    REQUIRE(cache.Acquire(target) && cache.Acquire(FixedId(TextureB)) && rig.RunFrame());
    const auto described = cache.WriteTarget(target);
    REQUIRE(described);
    CHECK(described.Value().autoGenerateMips && !described.Value().isWritten);
    CHECK(described.Value().mipsFilter == render::MipGenerationFilter::Average);
    CHECK(described.Value().desc.mipLevels == described.Value().mips &&
          described.Value().desc.width == Width);
    CHECK(!cache.WriteTarget(FixedId(TextureB)).Value().autoGenerateMips);

    // 장치 텍스처를 만들 때 한 번 찾는다.
    const uint32 atCreation = probe.asked;
    REQUIRE(cache.FinishRenderTargetWrite(target));
    (void)rig.DeliverNotices();
    CHECK(probe.asked == atCreation + 1);
    CHECK(cache.WriteTarget(target).Value().isWritten);
    REQUIRE(cache.FinishRenderTargetWrite(target, RenderTargetMips::UpToDate));
    REQUIRE(cache.FinishRenderTargetWrite(FixedId(TextureB)));
    (void)rig.DeliverNotices();
    CHECK(probe.asked == atCreation + 1 && cache.ContentEpoch() == 3);

    // 새 텍스처에는 아직 쓴 것이 없다.
    RenderTargetShape shape;
    shape.sizeX = 16;
    shape.sizeY = 16;
    shape.format = RenderTargetTextureFormat::R32Float;
    REQUIRE(cache.ReshapeRenderTarget(target, shape));
    CHECK(!cache.WriteTarget(target).Value().isWritten);
    CHECK(!cache.WriteTarget(target).Value().autoGenerateMips);
    REQUIRE(cache.Release(target) && cache.Release(FixedId(TextureB)));
}

// lane이 mip을 만들려 한 수와 그때까지의 장치 호출 수, 프레임을 그릴 때까지 만들려 한 수를 적는다.
class LaneOrderProbe final : public render::RenderLaneProcessor {
public:
    render::EngineRenderResources* EngineResources() noexcept override {
        ++asked;
        callsAtMips = device != nullptr ? device->Calls().Size() : 0;
        return nullptr;
    }

    const RecordingDevice* device = nullptr;
    uint32 asked = 0;
    usize callsAtMips = 0;
    uint32 askedAtFrame = 0;
};

void RecordLaneOrder(render::RenderFrameContext& context, LaneOrderPacket&) noexcept {
    auto* probe = static_cast<LaneOrderProbe*>(context.Processor());
    probe->askedAtFrame = probe->asked;
}

// 올리기, mip 만들기, 그 틱의 packet 순서로 실행된다. 그래서 그 프레임이 새 mip을 읽는다.
TEST(WorldIntegration_RenderTargetMipsBeforePacket) {
    LaneOrderProbe probe;
    TextureRenderCacheRig rig;
    probe.device = &rig.device;
    REQUIRE(StartTarget(rig, true, &probe));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    const uint32 atCreation = probe.asked;
    auto ticket = rig.lane.BeginFrame();
    REQUIRE(ticket);
    const uint8 pixel[PixelBytes] = {};
    CHECK(cache.UploadRenderTarget(target, 0, {0, 0, 1, 1}, PixelBytes, pixel));
    CHECK(cache.FinishRenderTargetWrite(target));
    CHECK(rig.lane.SubmitFrame(Move(ticket.Value()), LaneOrderPacket{}, &RecordLaneOrder));
    (void)rig.DeliverNotices();
    CHECK(rig.CountOps(RecordingDevice::Op::UpdateTextureRegion) == 1);
    CHECK(probe.asked == atCreation + 1 && probe.askedAtFrame == probe.asked);
    CHECK(LastCall(rig, RecordingDevice::Op::UpdateTextureRegion) < probe.callsAtMips);
    REQUIRE(cache.Release(target));
}

// mip이 하나뿐인 크기면 만들 것이 없다. 필터는 가장 가까운 점과 평균 둘이다.
TEST(WorldIntegration_RenderTargetSingleMip) {
    ResourceProbe probe;
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    CHECK(RenderTargetMipFilter(TextureFilter::Nearest) == render::MipGenerationFilter::Nearest);
    CHECK(RenderTargetMipFilter(TextureFilter::Default) == render::MipGenerationFilter::Average);
    CHECK(RenderTargetMipFilter(TextureFilter::Bilinear) == render::MipGenerationFilter::Average);
    RenderTargetNode node{TargetA, 1, 1, RenderTargetTextureFormat::R32Float};
    node.autoGenerateMips = true;
    REQUIRE(rig.AddRenderTarget(node) && rig.Start(true, &probe));
    REQUIRE(rig.cache->Acquire(FixedId(TargetA)) && rig.RunFrame());
    CHECK(!rig.cache->WriteTarget(FixedId(TargetA)).Value().autoGenerateMips);
    REQUIRE(rig.cache->FinishRenderTargetWrite(FixedId(TargetA)));
    (void)rig.DeliverNotices();
    CHECK(probe.asked == 0);
    REQUIRE(rig.cache->Release(FixedId(TargetA)));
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

// 읽을 render target 하나와 lane이다. lane의 할당은 gate를 지난다.
struct ReadLaneRig {
    explicit ReadLaneRig(Allocator& system) noexcept
        : gate(system), device(system), lane(gate, device), reads(system, lane) {
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        desc.width = Width;
        desc.height = Height;
        desc.format = graphics::PixelFormat::R32Float;
        desc.usage = graphics::TextureUsage::RenderTarget;
        if (!lane.Start(config)) {
            return;
        }

        auto reserved = lane.ReserveHandle(render::RenderResourceKind::Texture);
        render::RenderTargetCreation creation;
        creation.handle = reserved ? reserved.Value() : render::RenderHandle{};
        creation.desc = desc;
        texture = creation.handle;
        ready = reserved.IsOk() &&
                lane.PostResource(Move(creation), &render::CreateRenderTargetOnLane).IsOk() &&
                Drain();
    }

    ~ReadLaneRig() noexcept {
        reads.Shutdown();
        CHECK((texture.IsNull() || lane.Retire(texture)));
        CHECK(lane.Shutdown());
        CHECK(device.LiveReadbacks() == 0);
    }

    bool Drain() noexcept {
        return lane.Drain(render::RenderDrainReason::Test).IsOk();
    }

    test::NFailAllocator gate;
    RecordingDevice device;
    render::RenderLane lane;
    RenderTargetReadQueue reads;
    graphics::TextureDesc desc;
    render::RenderHandle texture;
    bool ready = false;
};

// lane이 통지를 할당하지 못해 버려도 요청은 끝난다. 결과를 만드는 동안의 할당을 하나씩 실패시킨다.
TEST(WorldIntegration_RenderTargetReadsEndWithoutNotices) {
    SystemAllocator system;
    constexpr uint32 ReadCount = 9;
    constexpr uint64 MaxAttempts = 200;
    bool lost = false;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        ReadLaneRig rig(system);
        REQUIRE(rig.ready);
        rig.device.HoldCompletions(true);
        uint64 numbers[ReadCount] = {};
        for (uint64& number : numbers) {
            auto requested = rig.reads.Request(rig.texture, rig.desc, 0, 0);
            REQUIRE(requested);
            number = requested.Value();
        }

        rig.reads.PostAll();
        REQUIRE(rig.Drain());
        rig.device.HoldCompletions(false);
        rig.device.CompleteAll();
        rig.gate.FailOnAttempt(attempt);
        (void)rig.Drain();
        finished = rig.gate.Attempts() < attempt;
        rig.gate.DisableFailure();
        REQUIRE(rig.Drain());
        lost = lost || rig.lane.Notices().Dropped() != 0;
        Array<render::RenderNotice> notices(system);
        REQUIRE(rig.lane.Notices().TakeAll(notices));
        rig.reads.HandleNotices(notices.View());
        uint32 read = 0;
        for (const uint64 number : numbers) {
            auto taken = rig.reads.Take(number);
            CHECK(taken || taken.Error() == ErrorCode::OutOfMemory);
            read += taken ? 1u : 0u;
        }

        // 할당 하나가 실패하면 많아야 요청 하나를 잃는다.
        CHECK(read + 1 >= ReadCount && (!finished || read == ReadCount));
        CHECK(rig.reads.Count() == 0);
    }

    CHECK(lost && finished);
}

// 읽기가 끝났다는 통지의 수다. 텍스처를 만든 통지 같은 다른 것은 세지 않는다.
usize CountReadNotices(Span<const render::RenderNotice> notices) noexcept {
    usize count = 0;
    for (const render::RenderNotice& notice : notices) {
        count += notice.kind == render::RenderNoticeKind::ReadbackReady ? 1u : 0u;
    }

    return count;
}

// 붙잡아 둔 읽기는 PostHeld를 부를 때까지 올리지 않는다. 그 전에 텍스처를 놓으면 StaleHandle이다.
TEST(WorldIntegration_RenderTargetReadsHeld) {
    SystemAllocator system;
    ReadLaneRig rig(system);
    REQUIRE(rig.ready);
    auto held = rig.reads.RequestHeld(rig.texture, rig.desc, 0, 0);
    auto stale = rig.reads.RequestHeld(rig.texture, rig.desc, 0, 0);
    REQUIRE((held && stale));
    rig.reads.PostAll();
    rig.reads.AdvanceFrame();
    rig.reads.AdvanceFrame();
    REQUIRE(rig.Drain());
    Array<render::RenderNotice> notices(system);
    REQUIRE(rig.lane.Notices().TakeAll(notices));
    CHECK(CountReadNotices(notices.View()) == 0);
    CHECK(rig.reads.Check(held.Value()).Error() == ErrorCode::NotReady);
    CHECK(rig.reads.Take(held.Value()).Error() == ErrorCode::NotReady);

    REQUIRE(rig.reads.PostHeld(held.Value()));
    // 두 번 불러도 한 번 올린다.
    REQUIRE(rig.reads.PostHeld(held.Value()));
    rig.reads.PostReadsOf(rig.texture);
    CHECK(rig.reads.Check(stale.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(rig.reads.PostHeld(stale.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(rig.reads.Take(stale.Value()).Error() == ErrorCode::StaleHandle);
    REQUIRE(rig.Drain());
    REQUIRE(rig.lane.Notices().TakeAll(notices));
    CHECK(CountReadNotices(notices.View()) == 1);
    rig.reads.HandleNotices(notices.View());
    // 보기만 하면 결과가 남는다.
    CHECK((rig.reads.Check(held.Value()) && rig.reads.Check(held.Value())));
    CHECK(rig.reads.Take(held.Value()));
    CHECK(rig.reads.Check(held.Value()).Error() == ErrorCode::NotFound);
    CHECK(rig.reads.PostHeld(held.Value()).Error() == ErrorCode::NotFound);
}

// 크기가 다른 결과는 주지 않는다. GPU를 기다리는 동안 장치를 잃으면 그 오류로 끝난다.
TEST(WorldIntegration_RenderTargetReadsCheckResult) {
    SystemAllocator system;
    ReadLaneRig rig(system);
    REQUIRE(rig.ready);
    graphics::TextureDesc larger = rig.desc;
    larger.height = Height * 2;
    auto wrong = rig.reads.Request(rig.texture, larger, 0, 0);
    auto right = rig.reads.Request(rig.texture, rig.desc, 0, 0);
    REQUIRE(wrong && right);
    rig.reads.PostAll();
    REQUIRE(rig.Drain());
    Array<render::RenderNotice> notices(system);
    REQUIRE(rig.lane.Notices().TakeAll(notices));
    rig.reads.HandleNotices(notices.View());
    CHECK(rig.reads.Take(wrong.Value()).Error() == ErrorCode::CorruptData);
    auto read = rig.reads.Take(right.Value());
    REQUIRE(read);
    CHECK(read.Value().pixels.Size() == Width * Height * PixelBytes);

    rig.device.HoldCompletions(true);
    auto waiting = rig.reads.Request(rig.texture, rig.desc, 0, 0);
    REQUIRE(waiting);
    rig.reads.PostAll();
    REQUIRE(rig.Drain());
    rig.device.SetReadbackWaitError(ErrorCode::Destroyed);
    rig.device.CompleteAll();
    REQUIRE(rig.Drain());
    notices.Clear();
    REQUIRE(rig.lane.Notices().TakeAll(notices));
    rig.reads.HandleNotices(notices.View());
    CHECK(rig.reads.Take(waiting.Value()).Error() == ErrorCode::Destroyed);
    rig.device.SetReadbackWaitError(ErrorCode::None);
    rig.device.HoldCompletions(false);
    rig.device.CompleteAll();
}

// 배열의 층, cube의 면, volume의 깊이 한 장을 읽는다. handle을 놓기 전에 올린 읽기는 그 텍스처를
// 읽는다.
TEST(WorldIntegration_RenderTargetReadsOfWholeImages) {
    SystemAllocator system;
    ReadLaneRig rig(system);
    REQUIRE(rig.ready);
    struct Row {
        graphics::TextureDimension dimension;
        uint32 depth;
        uint32 arraySize;
        uint32 layer;
    };
    const Row rows[] = {
        {graphics::TextureDimension::Texture2DArray, 1, 3, 2},
        {graphics::TextureDimension::TextureCube, 1, 1, 5},
        {graphics::TextureDimension::Texture3D, 4, 1, 1},
    };
    for (const Row& row : rows) {
        auto reserved = rig.lane.ReserveHandle(render::RenderResourceKind::Texture);
        REQUIRE(reserved);
        render::RenderTargetCreation creation;
        creation.handle = reserved.Value();
        creation.desc = rig.desc;
        creation.desc.dimension = row.dimension;
        creation.desc.width = Width;
        creation.desc.height = Width;
        creation.desc.depth = row.depth;
        creation.desc.arraySize = row.arraySize;
        creation.desc.mipLevels = 2;
        const graphics::TextureDesc desc = creation.desc;
        REQUIRE(rig.lane.PostResource(Move(creation), &render::CreateRenderTargetOnLane));
        auto requested = rig.reads.Request(reserved.Value(), desc, 1, row.layer);
        REQUIRE(requested);
        rig.reads.PostReadsOf(reserved.Value());
        REQUIRE(rig.lane.Retire(reserved.Value()));
        REQUIRE(rig.Drain());
        CHECK(rig.device.LastReadbackMip() == 1 && rig.device.LastReadbackLayer() == row.layer);
        Array<render::RenderNotice> notices(system);
        REQUIRE(rig.lane.Notices().TakeAll(notices));
        rig.reads.HandleNotices(notices.View());
        auto read = rig.reads.Take(requested.Value());
        REQUIRE(read);
        // 어느 차원이든 그 mip의 이미지 한 장이다.
        CHECK(read.Value().pixels.Size() == (Width / 2) * (Width / 2) * PixelBytes);
    }
}

} // namespace render_target_transfer_tests_file
