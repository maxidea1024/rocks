#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 텍스처 렌더 캐시의 render target 시험이다(Docs/Design/RenderTargetTexture 5장, 10절 RT2).
// 만들기, 판 규칙 일곱, 쓰는 쪽의 handle을 기록 장치와 Inline 렌더 lane에서 본다. 픽셀은 네
// 백엔드의 self test가 본다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using rocks::render::testing::RecordingDevice;

namespace texture_render_cache_target_tests_file {

constexpr uint64 TargetA = 21;
constexpr uint64 PlainTexture = 22;

// render target의 Error 수다.
struct RenderTargetLogCapture : LogErrorCapture {
    RenderTargetLogCapture() noexcept : LogErrorCapture("WorldIntegration.RenderTargets") {
    }
};

// node 하나를 만들어 Ready로 만든다.
bool StartTarget(TextureRenderCacheRig& rig, const RenderTargetNode& node) noexcept {
    return rig.ready && rig.AddRenderTarget(node) && rig.Start(true) &&
           rig.cache->Acquire(FixedId(node.id)).IsOk() && rig.RunFrame() &&
           rig.InfoOf(node.id).state == TextureRenderState::Ready;
}

RenderTargetShape
ShapeOf(uint32 sizeX, uint32 sizeY,
        RenderTargetTextureFormat format = RenderTargetTextureFormat::RGBA16Float) noexcept {
    RenderTargetShape shape;
    shape.sizeX = sizeX;
    shape.sizeY = sizeY;
    shape.format = format;
    return shape;
}

bool IsSize(const TextureRenderInfo& info, uint32 width, uint32 height) noexcept {
    return info.width == width && info.height == height;
}

// 새 판을 옮기고 옛 판을 바로 놓는다. 옮긴 항목 수를 준다.
usize PublishAndRelease(TextureRenderCacheRig& rig) noexcept {
    Array<AssetId> changed(rig.allocator);
    rig.cache->ReleaseRetired(rig.PublishNext(changed));
    return changed.Size();
}

// 차원마다: 만들고 지운 뒤 Ready다. 표시 값, 장치 설정, clear 색, 에셋이 상주에 남는 것, 놓기.
TEST(WorldIntegration_RenderTargetCacheCreatesEveryDimension) {
    struct Row {
        TextureDimension dimension;
        graphics::TextureDimension device;
        uint32 width;
        uint32 height;
        uint32 depth;
        uint32 slices;
        uint32 arraySize;
    };
    const Row rows[] = {
        {TextureDimension::Texture2D, graphics::TextureDimension::Texture2D, 8, 4, 1, 1, 1},
        {TextureDimension::Texture2DArray, graphics::TextureDimension::Texture2DArray, 8, 4, 1, 3,
         3},
        {TextureDimension::TextureCube, graphics::TextureDimension::TextureCube, 8, 8, 1, 6, 1},
        {TextureDimension::Volume, graphics::TextureDimension::Texture3D, 8, 4, 2, 1, 1},
    };
    for (const Row& row : rows) {
        TextureRenderCacheRig rig;
        REQUIRE(rig.ready);
        TestBulkSource bulk;
        const auto fillBase = [](RenderTargetTexture& value) noexcept {
            value.targetFormat = RenderTargetTextureFormat::R32Float;
            value.clearColor = LinearColor(0.25f, 0.5f, 0.75f, 0.125f);
            value.platformData.sampler.filter = TextureSamplerFilter::Point;
            value.platformData.sampler.addressU = TextureAddress::Mirror;
        };
        bool added = false;
        switch (row.dimension) {
        case TextureDimension::Texture2D:
            added = rig.AddAsset<RenderTargetTexture2D>(TargetA, bulk, [&](auto& value) {
                fillBase(value);
                value.sizeX = row.width;
                value.sizeY = row.height;
                return true;
            });
            break;
        case TextureDimension::Texture2DArray:
            added = rig.AddAsset<RenderTargetTexture2DArray>(TargetA, bulk, [&](auto& value) {
                fillBase(value);
                value.sizeX = row.width;
                value.sizeY = row.height;
                value.slices = row.slices;
                return true;
            });
            break;
        case TextureDimension::TextureCube:
            added = rig.AddAsset<RenderTargetTextureCube>(TargetA, bulk, [&](auto& value) {
                fillBase(value);
                value.sizeX = row.width;
                return true;
            });
            break;
        case TextureDimension::Volume:
            added = rig.AddAsset<RenderTargetVolumeTexture>(TargetA, bulk, [&](auto& value) {
                fillBase(value);
                value.sizeX = row.width;
                value.sizeY = row.height;
                value.sizeZ = row.depth;
                return true;
            });
            break;
        case TextureDimension::TextureCubeArray:
            break;
        }

        REQUIRE(added && rig.Start());
        TextureRenderCache& cache = *rig.cache;
        REQUIRE(cache.Acquire(FixedId(TargetA)));
        REQUIRE(rig.Settle());
        CHECK(cache.Update() == 1);
        const TextureRenderInfo made = rig.InfoOf(TargetA);
        CHECK(made.state == TextureRenderState::Uploading && !made.handle.IsNull());
        CHECK(rig.DeliverNotices() == 1);
        const TextureRenderInfo info = rig.InfoOf(TargetA);
        CHECK(info.state == TextureRenderState::Ready && info.handle == made.handle);
        CHECK(info.isRenderTarget && !info.supportsStorage && !info.refreshing);
        CHECK(info.dimension == row.device && info.format == graphics::PixelFormat::R32Float);
        CHECK(IsSize(info, row.width, row.height) && info.depth == row.depth);
        CHECK(info.slices == row.slices && info.mips == 1 && info.baseMip == 0);
        CHECK(info.group == TextureGroup::RenderTarget);

        const graphics::TextureDesc& desc = rig.device.LastTextureDesc();
        CHECK(desc.dimension == row.device && desc.usage == graphics::TextureUsage::RenderTarget);
        CHECK(desc.arraySize == row.arraySize && desc.depth == row.depth && desc.mipLevels == 1);
        CHECK(desc.sampler.filter == graphics::Filter::Point);
        CHECK(desc.sampler.addressU == graphics::AddressMode::Mirror);
        CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 1);
        CHECK(rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == 1);
        const graphics::ClearColor clear = rig.device.LastRenderTextureClear();
        CHECK(clear.r == 0.25f && clear.g == 0.5f && clear.b == 0.75f && clear.a == 0.125f);

        // 에셋이 상주에 남아야 뒤의 저장을 알아챈다.
        REQUIRE(rig.RunFrame());
        CHECK(rig.ResidentUnits() == 1 && cache.NextCount() == 0);
        REQUIRE(cache.Release(FixedId(TargetA)));
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 0);
        REQUIRE(rig.Settle());
        CHECK(rig.ResidentUnits() == 0);
    }
}

// 장치 설정: storage와 mip의 용도, 능력마다의 거절, 크기 한계, 값 오류, 필터.
TEST(WorldIntegration_RenderTargetDeviceDesc) {
    using graphics::PixelFormatCaps;
    using graphics::TextureUsage;
    SystemAllocator allocator;
    const PixelFormatCaps basic = PixelFormatCaps::Sampled | PixelFormatCaps::RenderTarget;
    const PixelFormatCaps all = basic | PixelFormatCaps::Mipmaps | PixelFormatCaps::StorageWrite |
                                PixelFormatCaps::StorageAtomic | PixelFormatCaps::Filterable |
                                PixelFormatCaps::Texture3D | PixelFormatCaps::TextureCube;
    struct Row {
        PixelFormatCaps caps;
        bool compute;
        bool storage;
        bool mips;
        RenderTargetTextureFormat format;
        ErrorCode error;
        TextureUsage usage;
    };
    constexpr RenderTargetTextureFormat Half = RenderTargetTextureFormat::RGBA16Float;
    constexpr RenderTargetTextureFormat Integer = RenderTargetTextureFormat::R32Uint;
    constexpr TextureUsage Draw = TextureUsage::RenderTarget;
    constexpr TextureUsage Both = TextureUsage::RenderTarget | TextureUsage::Storage;
    const Row rows[] = {
        // plain
        {basic, true, false, false, Half, ErrorCode::None, Draw},
        // no render target
        {PixelFormatCaps::Sampled, true, false, false, Half, ErrorCode::UnsupportedCapability,
         Draw},
        // storage
        {all, true, true, false, Half, ErrorCode::None, Both},
        // no storage
        {basic, true, true, false, Half, ErrorCode::UnsupportedCapability, Draw},
        // mips by compute
        {all, true, false, true, Half, ErrorCode::None, Both},
        // mips without compute
        {all, false, false, true, Half, ErrorCode::None, Draw},
        // mips without storage
        {basic | PixelFormatCaps::Mipmaps, true, false, true, Half, ErrorCode::None, Draw},
        // no mips
        {basic, true, false, true, Half, ErrorCode::UnsupportedCapability, Draw},
        // integer
        {basic, true, false, false, Integer, ErrorCode::None, Draw},
        // integer storage
        {all, true, true, false, Integer, ErrorCode::None, Both},
        // no atomics
        {basic | PixelFormatCaps::StorageWrite, true, true, false, Integer,
         ErrorCode::UnsupportedCapability, Draw},
    };
    for (const Row& row : rows) {
        RecordingDevice device(allocator);
        EnableTextureUploads(device);
        device.SetPixelFormatCaps(row.caps);
        device.MutableCaps().features.computeShaders = row.compute;
        RenderTargetTextureDesc desc;
        desc.sizeX = 8;
        desc.sizeY = 5;
        desc.format = row.format;
        desc.supportsStorage = row.storage;
        desc.autoGenerateMips = row.mips;
        auto made = MakeRenderTargetDeviceDesc(desc, device);
        CHECK((made ? ErrorCode::None : made.Error()) == row.error);
        if (made) {
            CHECK(made.Value().usage == row.usage);
            CHECK(made.Value().mipLevels == (row.mips ? 4u : 1u));
        }
    }

    RecordingDevice device(allocator);
    EnableTextureUploads(device);
    device.MutableCaps().limits.textureSize2D = 64;
    RenderTargetTextureDesc desc;
    desc.sizeX = 64;
    CHECK(MakeRenderTargetDeviceDesc(desc, device));
    desc.sizeX = 65;
    auto large = MakeRenderTargetDeviceDesc(desc, device);
    CHECK(!large && large.Error() == ErrorCode::UnsupportedCapability);
    desc.sizeX = 0;
    auto zero = MakeRenderTargetDeviceDesc(desc, device);
    CHECK(!zero && zero.Error() == ErrorCode::InvalidArgument);
    desc.sizeX = 8;
    desc.sampler.filter = static_cast<TextureSamplerFilter>(0x7f);
    auto sampler = MakeRenderTargetDeviceDesc(desc, device);
    CHECK(!sampler && sampler.Error() == ErrorCode::InvalidArgument);

    desc.sampler.filter = TextureSamplerFilter::Bilinear;
    desc.format = RenderTargetTextureFormat::R32Float;
    CHECK(CanFilterRenderTarget(desc, device));
    device.SetPixelFormatCaps(basic);
    CHECK(!CanFilterRenderTarget(desc, device));
    desc.sampler.filter = TextureSamplerFilter::Point;
    CHECK(CanFilterRenderTarget(desc, device));
    desc.sampler.filter = TextureSamplerFilter::Bilinear;
    desc.format = RenderTargetTextureFormat::R32Sint;
    CHECK(CanFilterRenderTarget(desc, device));
}

// 규칙 2: 모양이 같은 저장은 텍스처와 내용을 지킨다. 샘플러는 장치에서 바꾸고, clear 색은 다음
// 텍스처부터 쓴다. 옛 에셋은 상주에서 빠진다.
TEST(WorldIntegration_RenderTargetCacheSaveKeepsContents) {
    RenderTargetNode saved{TargetA};
    saved.clearColor = LinearColor(1.0f, 0.0f, 0.0f, 1.0f);
    saved.filter = TextureSamplerFilter::Point;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddRenderTarget(saved));
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const TextureRenderInfo old = rig.InfoOf(TargetA);
    auto before = cache.WriteTarget(FixedId(TargetA));
    REQUIRE(before);

    REQUIRE(rig.Save(version, {TargetA}));
    (void)cache.Update();
    CHECK(rig.InfoOf(TargetA).refreshing && cache.NextCount() == 1);
    CHECK(cache.RefreshingCount() == 1);
    REQUIRE(rig.RunFrame());
    const TextureRenderInfo kept = rig.InfoOf(TargetA);
    CHECK(kept.handle == old.handle && !kept.refreshing && !kept.refreshFailed);
    CHECK(cache.NextCount() == 0 && !cache.HasReadyNext() && cache.RefreshingCount() == 0);
    auto after = cache.WriteTarget(FixedId(TargetA));
    REQUIRE(after);
    CHECK(after.Value().version == before.Value().version);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 1);
    CHECK(rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == 1);
    CHECK(rig.CountOps(RecordingDevice::Op::SetTextureSampler) == 1);
    CHECK(rig.device.LastTextureSampler().filter == graphics::Filter::Point);
    REQUIRE(rig.RunFrame());
    CHECK(rig.ResidentUnits() == 1);
    CHECK(rig.CountOps(RecordingDevice::Op::SetTextureSampler) == 1);

    // 새 clear 색은 모양을 바꾼 텍스처에 쓴다.
    REQUIRE(cache.ReshapeRenderTarget(FixedId(TargetA), ShapeOf(16, 16)));
    REQUIRE(rig.RunFrame());
    CHECK(rig.device.LastRenderTextureClear().r == 1.0f);
    CHECK(rig.device.LastTextureDesc().sampler.filter == graphics::Filter::Point);
    CHECK(PublishAndRelease(rig) == 1);
    REQUIRE(cache.Release(FixedId(TargetA)));
}

// 다시 저장해서 크기가 바뀌면 새 판이다. 옮길 때까지 옛 텍스처가 보인다.
TEST(WorldIntegration_RenderTargetCacheSaveNewSize) {
    RenderTargetNode saved{TargetA};
    saved.sizeX = 32;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddRenderTarget(saved));
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const TextureRenderInfo old = rig.InfoOf(TargetA);
    REQUIRE(rig.Save(version, {TargetA}));
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(cache.HasReadyNext());
    CHECK(rig.InfoOf(TargetA).handle == old.handle && rig.InfoOf(TargetA).refreshing);
    Array<AssetId> changed(rig.allocator);
    CHECK(rig.PublishNext(changed) == 1 && changed.Size() == 1);
    CHECK(IsSize(rig.InfoOf(TargetA), 32, 4) && !rig.InfoOf(TargetA).refreshing);
    CHECK(!(rig.InfoOf(TargetA).handle == old.handle));
    CHECK(rig.lane.Handles().Texture(old.handle));
    cache.ReleaseRetired(1);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1 && cache.UnreportedRetired() == 0);
    REQUIRE(cache.Release(FixedId(TargetA)));
}

// 실행 중 모양: 부른 직후에 새 모양을 묻고 새 텍스처에 쓸 수 있다. 읽는 쪽은 옮길 때까지 옛 판이고
// refreshing이 아니다. 같은 모양이면 아무것도 만들지 않는다.
TEST(WorldIntegration_RenderTargetCacheReshape) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    const TextureRenderInfo old = rig.InfoOf(TargetA);
    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(8, 4)));
    CHECK(cache.NextCount() == 0);

    const RenderTargetShape wanted = ShapeOf(64, 32, RenderTargetTextureFormat::R32Float);
    REQUIRE(cache.ReshapeRenderTarget(target, wanted));
    auto shape = cache.FindRenderTargetShape(target);
    CHECK(shape && shape.Value() == wanted);
    CHECK(cache.NextCount() == 1 && cache.RefreshingCount() == 0);
    CHECK(rig.InfoOf(TargetA).handle == old.handle && !rig.InfoOf(TargetA).refreshing);
    auto write = cache.WriteTarget(target);
    REQUIRE(write);
    CHECK(!(write.Value().handle == old.handle));
    CHECK(write.Value().width == 64 && write.Value().height == 32 && write.Value().mips == 1);
    CHECK(write.Value().format == graphics::PixelFormat::R32Float);
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(TargetA).handle == old.handle);
    CHECK(PublishAndRelease(rig) == 1);
    const TextureRenderInfo fresh = rig.InfoOf(TargetA);
    CHECK(fresh.handle == write.Value().handle && IsSize(fresh, 64, 32));
    auto again = cache.WriteTarget(target);
    CHECK(again && again.Value().version == write.Value().version);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1);
    // 다시 읽지 않아도 상주에 남아 있다.
    REQUIRE(rig.RunFrame());
    CHECK(rig.ResidentUnits() == 1);
    REQUIRE(cache.Release(target));
}

// 규칙 3: 새 판을 만드는 중의 바꾸기는 그 판을 버리지 않고, 마지막 모양으로 하나를 더 만든다.
// 틱마다 크기를 바꿔도 읽는 쪽이 새 판을 본다.
TEST(WorldIntegration_RenderTargetCacheReshapeEveryTick) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(10, 10)));
    auto first = cache.WriteTarget(target);
    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(20, 20)));
    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(30, 30)));
    auto same = cache.WriteTarget(target);
    REQUIRE(first && same);
    CHECK(first.Value().version == same.Value().version);
    CHECK(cache.FindRenderTargetShape(target).Value().sizeX == 30);
    REQUIRE(rig.RunFrame());
    CHECK(PublishAndRelease(rig) == 1 && IsSize(rig.InfoOf(TargetA), 10, 10));
    REQUIRE(rig.RunFrame());
    CHECK(PublishAndRelease(rig) == 1 && IsSize(rig.InfoOf(TargetA), 30, 30));
    REQUIRE(rig.RunFrame());
    CHECK(cache.NextCount() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 3);

    uint32 published = 0;
    for (uint32 tick = 0; tick < 8; ++tick) {
        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(40 + tick, 40)));
        CHECK(!rig.InfoOf(TargetA).refreshing);
        REQUIRE(rig.RunFrame());
        published += static_cast<uint32>(PublishAndRelease(rig));
    }

    CHECK(published == 8 && rig.InfoOf(TargetA).width == 47);
    REQUIRE(cache.Release(target));
}

// 규칙 1·5: 저장과 실행 중 모양이 겹친다. 모양이 아닌 필드만 바뀌면 실행 중 모양이 남고, 에셋의
// 크기가 바뀌면 없어진다. 저장이 만드는 중인 판을 버리지 않는다.
TEST(WorldIntegration_RenderTargetCacheSaveAndReshape) {
    RenderTargetNode colored{TargetA};
    colored.clearColor = LinearColor(0.0f, 1.0f, 0.0f, 1.0f);
    RenderTargetNode resized{TargetA};
    resized.sizeX = 100;
    for (const bool isSaveFirst : {false, true}) {
        TextureRenderCacheRig color;
        TextureRenderCacheRig size;
        REQUIRE(color.ready && color.AddRenderTarget(colored));
        REQUIRE(size.ready && size.AddRenderTarget(resized));
        TextureRenderCacheRig rig;
        REQUIRE(StartTarget(rig, {TargetA}));
        TextureRenderCache& cache = *rig.cache;
        const AssetId target = FixedId(TargetA);
        if (isSaveFirst) {
            REQUIRE(rig.Save(color, {TargetA}));
            (void)cache.Update();
        }

        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(16, 16)));
        auto write = cache.WriteTarget(target);
        REQUIRE(write);
        if (!isSaveFirst) {
            REQUIRE(rig.Save(color, {TargetA}));
            (void)cache.Update();
        }

        REQUIRE(rig.RunFrame());
        // 모양이 같으므로 만들던 판이 그대로다.
        CHECK(PublishAndRelease(rig) == 1);
        CHECK(rig.InfoOf(TargetA).handle == write.Value().handle);
        CHECK(IsSize(rig.InfoOf(TargetA), 16, 16));
        REQUIRE(rig.RunFrame());
        CHECK(cache.NextCount() == 0);
        CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 2);

        // 에셋의 크기가 바뀌면 에셋을 따른다.
        REQUIRE(rig.Save(size, {TargetA}));
        (void)cache.Update();
        REQUIRE(rig.RunFrame());
        CHECK(rig.InfoOf(TargetA).refreshing);
        CHECK(PublishAndRelease(rig) == 1 && IsSize(rig.InfoOf(TargetA), 100, 4));
        CHECK(cache.FindRenderTargetShape(target).Value().sizeX == 100);
        REQUIRE(cache.Release(target));
    }

    // 만드는 중에 크기까지 바꿔 저장하면 만들던 판이 먼저 보이고 그다음에 에셋의 크기가 된다.
    TextureRenderCacheRig size;
    REQUIRE(size.ready && size.AddRenderTarget(resized));
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.ReshapeRenderTarget(FixedId(TargetA), ShapeOf(16, 16)));
    REQUIRE(rig.Save(size, {TargetA}));
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(TargetA).refreshing);
    CHECK(PublishAndRelease(rig) == 1 && IsSize(rig.InfoOf(TargetA), 16, 16));
    CHECK(rig.InfoOf(TargetA).refreshing);
    REQUIRE(rig.RunFrame());
    CHECK(PublishAndRelease(rig) == 1 && IsSize(rig.InfoOf(TargetA), 100, 4));
    CHECK(!rig.InfoOf(TargetA).refreshing);
    REQUIRE(cache.Release(FixedId(TargetA)));
}

// 규칙 6: 장치가 못 하는 모양이면 지금 판이 남고 Error는 하나다. 에셋은 그대로이므로 새 판의 실패로
// 알리지 않는다. 같은 모양을 다시 불러도 다시 하지
// 않는다. 모양을 바꾸면 만든다.
TEST(WorldIntegration_RenderTargetCacheReshapeUnsupported) {
    RenderTargetLogCapture logs;
    REQUIRE(logs.started);
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    rig.device.MutableCaps().limits.textureSize2D = 64;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    const TextureRenderInfo old = rig.InfoOf(TargetA);
    const uint32 before = logs.Errors();
    for (uint32 attempt = 0; attempt < 3; ++attempt) {
        auto large = cache.ReshapeRenderTarget(target, ShapeOf(65, 4));
        CHECK(!large && large.Error() == ErrorCode::UnsupportedCapability);
        REQUIRE(rig.RunFrame());
    }

    CHECK(logs.Errors() == before + 1);
    CHECK(rig.InfoOf(TargetA).handle == old.handle && !rig.InfoOf(TargetA).refreshFailed);
    CHECK(rig.InfoOf(TargetA).state == TextureRenderState::Ready && cache.NextCount() == 0);
    CHECK(cache.FindRenderTargetShape(target).Value().sizeX == 65);
    auto write = cache.WriteTarget(target);
    CHECK(write && write.Value().handle == old.handle);

    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(64, 4)));
    CHECK(!rig.InfoOf(TargetA).refreshFailed);
    REQUIRE(rig.RunFrame());
    CHECK(PublishAndRelease(rig) == 1 && rig.InfoOf(TargetA).width == 64);
    CHECK(logs.Errors() == before + 1);
    REQUIRE(cache.Release(target));
}

// 장치 생성이 실패한 새 판도 지금 판을 남기고 Error 하나다. 쓰는 쪽에 나간 handle이면 놓기 대기
// 줄에 넣고, 그 수를 PublishNext가 알린다(바뀐 항목은 없다).
TEST(WorldIntegration_RenderTargetCacheDropsWrittenVersion) {
    for (const bool isWritten : {false, true}) {
        RenderTargetLogCapture logs;
        REQUIRE(logs.started);
        TextureRenderCacheRig rig;
        REQUIRE(StartTarget(rig, {TargetA}));
        TextureRenderCache& cache = *rig.cache;
        const AssetId target = FixedId(TargetA);
        const TextureRenderInfo old = rig.InfoOf(TargetA);
        const uint32 before = logs.Errors();
        rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(16, 16)));
        if (isWritten) {
            REQUIRE(cache.WriteTarget(target));
        }

        REQUIRE(rig.RunFrame());
        // 실패를 알았지만 아직 버리기 전이다. 그때도 지금 판에 쓸 수 있다.
        auto write = cache.WriteTarget(target);
        CHECK(write && write.Value().handle == old.handle);
        (void)cache.Update();
        CHECK(cache.NextCount() == 0 && logs.Errors() == before + 1);
        CHECK(rig.InfoOf(TargetA).handle == old.handle && !rig.InfoOf(TargetA).refreshFailed);
        CHECK(cache.RetiredCount() == (isWritten ? 1u : 0u));
        CHECK(cache.UnreportedRetired() == cache.RetiredCount());
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == (isWritten ? 2u : 1u));
        Array<AssetId> changed(rig.allocator);
        const uint32 retired = rig.PublishNext(changed);
        CHECK(retired == (isWritten ? 1u : 0u) && changed.IsEmpty());
        CHECK(cache.UnreportedRetired() == 0 && rig.PublishNext(changed) == 0);
        cache.ReleaseRetired(retired);
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 1);

        // 장치가 다시 되더라도 원하는 모양이 그대로면 다시 만들지 않는다.
        rig.device.SetCreateTextureError(ErrorCode::None);
        REQUIRE(rig.RunFrame());
        CHECK(cache.NextCount() == 0);
        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(17, 16)));
        REQUIRE(rig.RunFrame());
        CHECK(PublishAndRelease(rig) == 1 && rig.InfoOf(TargetA).width == 17);
        REQUIRE(cache.Release(target));
    }
}

// 다시 저장한 에셋의 판을 만들지 못하면 그 값이 어느 판에 들어갈 때까지 실패로 남는다. 그 뒤에
// 모양을 바꾸어 만든 판이 에셋의 새 판이다(머티리얼이 그 판을 기다린다).
TEST(WorldIntegration_RenderTargetCacheFailedSaveThenReshape) {
    RenderTargetNode saved{TargetA};
    saved.sizeX = 100;
    for (const bool isDeviceFailure : {false, true}) {
        TextureRenderCacheRig version;
        REQUIRE(version.ready && version.AddRenderTarget(saved));
        TextureRenderCacheRig rig;
        REQUIRE(rig.ready);
        rig.device.MutableCaps().limits.textureSize2D = isDeviceFailure ? 16384 : 64;
        REQUIRE(StartTarget(rig, {TargetA}));
        TextureRenderCache& cache = *rig.cache;
        const AssetId target = FixedId(TargetA);
        rig.device.SetCreateTextureError(isDeviceFailure ? ErrorCode::OutOfMemory
                                                         : ErrorCode::None);
        REQUIRE(rig.Save(version, {TargetA}));
        (void)cache.Update();
        REQUIRE(rig.RunFrame());
        (void)cache.Update();
        CHECK(rig.InfoOf(TargetA).refreshFailed && !rig.InfoOf(TargetA).refreshing);
        CHECK(IsSize(rig.InfoOf(TargetA), 8, 4) && cache.NextCount() == 0);

        rig.device.SetCreateTextureError(ErrorCode::None);
        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(16, 16)));
        CHECK(rig.InfoOf(TargetA).refreshing && !rig.InfoOf(TargetA).refreshFailed);
        CHECK(cache.RefreshingCount() == 1);
        REQUIRE(rig.RunFrame());
        CHECK(PublishAndRelease(rig) == 1 && IsSize(rig.InfoOf(TargetA), 16, 16));
        CHECK(!rig.InfoOf(TargetA).refreshing && !rig.InfoOf(TargetA).refreshFailed);

        // 이제 에셋의 값이 들어갔다. 모양만 바꾸는 판은 에셋의 새 판이 아니다.
        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(17, 16)));
        CHECK(!rig.InfoOf(TargetA).refreshing);
        REQUIRE(rig.RunFrame());
        CHECK(PublishAndRelease(rig) == 1);
        REQUIRE(cache.Release(target));
    }
}

// 실행 중 모양의 판이 실패한 채로 에셋을 저장하면 그 저장도 아직 들어가지 못했다. 지금 판의
// 모양으로 돌아가면 저장한 값이 들어간다.
TEST(WorldIntegration_RenderTargetCacheSaveAfterFailedReshape) {
    RenderTargetNode saved{TargetA};
    saved.filter = TextureSamplerFilter::Point;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddRenderTarget(saved));
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    rig.device.MutableCaps().limits.textureSize2D = 64;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    CHECK(!cache.ReshapeRenderTarget(target, ShapeOf(65, 4)));
    CHECK(!rig.InfoOf(TargetA).refreshFailed);
    REQUIRE(rig.Save(version, {TargetA}));
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(TargetA).refreshFailed && !rig.InfoOf(TargetA).refreshing);
    CHECK(rig.CountOps(RecordingDevice::Op::SetTextureSampler) == 0);

    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(8, 4)));
    CHECK(!rig.InfoOf(TargetA).refreshFailed && !rig.InfoOf(TargetA).refreshing);
    REQUIRE(rig.RunFrame());
    CHECK(rig.CountOps(RecordingDevice::Op::SetTextureSampler) == 1);
    CHECK(rig.device.LastTextureSampler().filter == graphics::Filter::Point);
    REQUIRE(cache.Release(target));
}

// 만들고 있는 판에 저장한 값이 들어가면 그 판이 에셋의 새 판이다. 샘플러는 그 판의 텍스처에서
// 바꾸고, 그 판이 실패하면 저장한 값도 실패다.
TEST(WorldIntegration_RenderTargetCacheSaveJoinsNextVersion) {
    RenderTargetNode saved{TargetA};
    saved.filter = TextureSamplerFilter::Point;
    for (const bool isFailure : {false, true}) {
        TextureRenderCacheRig version;
        REQUIRE(version.ready && version.AddRenderTarget(saved));
        TextureRenderCacheRig rig;
        REQUIRE(StartTarget(rig, {TargetA}));
        TextureRenderCache& cache = *rig.cache;
        const AssetId target = FixedId(TargetA);
        rig.device.SetCreateTextureError(isFailure ? ErrorCode::OutOfMemory : ErrorCode::None);
        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(16, 16)));
        CHECK(!rig.InfoOf(TargetA).refreshing);
        REQUIRE(rig.Save(version, {TargetA}));
        (void)cache.Update();
        REQUIRE(rig.RunFrame());
        CHECK(rig.InfoOf(TargetA).refreshing);
        CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == (isFailure ? 1u : 2u));
        CHECK(rig.CountOps(RecordingDevice::Op::SetTextureSampler) == (isFailure ? 0u : 1u));
        (void)cache.Update();
        CHECK(rig.InfoOf(TargetA).refreshFailed == isFailure);
        CHECK(PublishAndRelease(rig) == (isFailure ? 0u : 1u));
        CHECK(IsSize(rig.InfoOf(TargetA), isFailure ? 8 : 16, isFailure ? 4 : 16));
        CHECK(!rig.InfoOf(TargetA).refreshing);
        REQUIRE(cache.Release(target));
    }
}

// 샘플러를 장치에 넘기지 못하면 Update마다 다시 하지만 Error는 하나다. 렌더 lane이 닫힌 뒤의
// 저장으로 본다.
TEST(WorldIntegration_RenderTargetCacheSamplerFailureReportsOnce) {
    RenderTargetNode saved{TargetA};
    saved.filter = TextureSamplerFilter::Point;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddRenderTarget(saved));
    RenderTargetLogCapture logs;
    REQUIRE(logs.started);
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    // 남은 handle은 이 시험이 일부러 남긴 것이라 닫을 때의 검사를 건너뛴다.
    rig.laneStarted = false;
    (void)rig.lane.Shutdown();
    REQUIRE(rig.Save(version, {TargetA}));
    for (uint32 frame = 0; frame < 4; ++frame) {
        (void)cache.Update();
        REQUIRE(rig.Settle());
    }

    CHECK(logs.Errors() == 1);
    CHECK(!rig.InfoOf(TargetA).refreshing && !rig.InfoOf(TargetA).refreshFailed);
}

// 필터를 못 하는 형식의 경고는 모양을 거듭 바꿔도 한 번이다.
TEST(WorldIntegration_RenderTargetCacheWarnsPointSamplingOnce) {
    RenderTargetLogCapture logs;
    REQUIRE(logs.started);
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    rig.device.SetPixelFormatCaps(graphics::PixelFormatCaps::Sampled | RenderTargetFormatCaps);
    REQUIRE(StartTarget(rig, {TargetA}));
    CHECK(logs.Warnings() == 1);
    for (const uint32 side : {16u, 17u, 18u}) {
        REQUIRE(rig.cache->ReshapeRenderTarget(FixedId(TargetA), ShapeOf(side, side)));
        REQUIRE(rig.RunFrame());
        CHECK(PublishAndRelease(rig) == 1);
    }

    CHECK(logs.Warnings() == 1 && logs.Errors() == 0);
    REQUIRE(rig.cache->Release(FixedId(TargetA)));
}

// 텍스처 캐시의 로그 수다.
struct TextureLogCapture : LogErrorCapture {
    TextureLogCapture() noexcept : LogErrorCapture("WorldIntegration.Textures") {
    }
};

// 준비가 실패하면 원인을 아는 층이 이미 Error를 남겼으므로 캐시는 Error도 Warning도 남기지 않는다.
// 읽기가 실패하면 캐시가 알린다: 첫 판은 Warning, 새 판은 Error다(AssetSystem 22.11절).
TEST(WorldIntegration_TextureCacheDoesNotRepeatReportedFailures) {
    for (const bool isPrepareFailure : {false, true}) {
        TextureLogCapture logs;
        REQUIRE(logs.started);
        TextureRenderCacheRig version;
        RenderTargetNode saved{TargetA};
        saved.sizeX = 16;
        REQUIRE(version.ready && version.AddRenderTarget(saved));
        TextureRenderCacheRig rig;
        REQUIRE(StartTarget(rig, {TargetA}));
        REQUIRE(rig.Save(version, {TargetA}));
        if (isPrepareFailure) {
            rig.preparer.broken = FixedId(TargetA);
        } else {
            TestPackageIo::File* file = rig.io.FindFile(version.paths[0].View());
            REQUIRE(file != nullptr);
            file->completeError = ErrorCode::IoError;
        }

        (void)rig.cache->Update();
        REQUIRE(rig.RunFrame());
        (void)rig.cache->Update();
        CHECK(rig.InfoOf(TargetA).refreshFailed);
        CHECK(rig.InfoOf(TargetA).state == TextureRenderState::Ready);
        CHECK(logs.Errors() == (isPrepareFailure ? 0u : 1u) && logs.Warnings() == 0);
        REQUIRE(rig.cache->Release(FixedId(TargetA)));

        TextureRenderCacheRig first;
        REQUIRE(first.ready && first.AddRenderTarget({TargetA}) && first.Start(true));
        if (isPrepareFailure) {
            first.preparer.broken = FixedId(TargetA);
        } else {
            TestPackageIo::File* file = first.io.FindFile(first.paths[0].View());
            REQUIRE(file != nullptr);
            file->completeError = ErrorCode::IoError;
        }

        REQUIRE(first.cache->Acquire(FixedId(TargetA)));
        REQUIRE(first.RunFrame());
        CHECK(first.InfoOf(TargetA).state == TextureRenderState::Failed);
        CHECK(logs.Errors() == (isPrepareFailure ? 0u : 1u));
        CHECK(logs.Warnings() == (isPrepareFailure ? 0u : 1u));
        REQUIRE(first.cache->Release(FixedId(TargetA)));
    }
}

// 첫 판을 만들지 못하면 Failed이고 쓰는 쪽이 그 오류를 받는다. 모양을 바꾸면 살아난다.
TEST(WorldIntegration_RenderTargetCacheFirstVersionFails) {
    for (const bool isDeviceFailure : {false, true}) {
        RenderTargetLogCapture logs;
        REQUIRE(logs.started);
        TextureRenderCacheRig rig;
        REQUIRE(rig.ready && rig.AddRenderTarget({TargetA}));
        rig.device.MutableCaps().limits.textureSize2D = isDeviceFailure ? 64 : 4;
        rig.device.SetCreateTextureError(isDeviceFailure ? ErrorCode::OutOfMemory
                                                         : ErrorCode::None);
        REQUIRE(rig.Start());
        TextureRenderCache& cache = *rig.cache;
        const AssetId target = FixedId(TargetA);
        REQUIRE(cache.Acquire(target));
        REQUIRE(rig.RunFrame());
        REQUIRE(rig.RunFrame());
        const ErrorCode expected =
            isDeviceFailure ? ErrorCode::OutOfMemory : ErrorCode::UnsupportedCapability;
        const TextureRenderInfo info = rig.InfoOf(TargetA);
        CHECK(info.state == TextureRenderState::Failed && info.error == expected);
        CHECK(info.handle.IsNull() == !isDeviceFailure && !info.refreshFailed);
        CHECK(logs.Errors() == 1);
        auto write = cache.WriteTarget(target);
        CHECK(!write && write.Error() == expected);
        auto same = cache.ReshapeRenderTarget(target, ShapeOf(8, 4));
        CHECK(!same && same.Error() == expected && cache.NextCount() == 0);

        rig.device.SetCreateTextureError(ErrorCode::None);
        REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(4, 4)));
        REQUIRE(rig.RunFrame());
        CHECK(PublishAndRelease(rig) == 1);
        CHECK(rig.InfoOf(TargetA).state == TextureRenderState::Ready);
        CHECK(cache.WriteTarget(target) && logs.Errors() == 1);
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 1);
        REQUIRE(cache.Release(target));
    }
}

// 놓았다가 다시 잡으면 실행 중 모양과 내용이 없다.
TEST(WorldIntegration_RenderTargetCacheReacquire) {
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(16, 16)));
    REQUIRE(cache.WriteTarget(target));
    // 나간 판이 있어도 마지막 Release는 바로 놓는다.
    REQUIRE(cache.Release(target));
    CHECK(cache.RetiredCount() == 0);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
    (void)rig.DeliverNotices();
    REQUIRE(cache.Acquire(target));
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(TargetA).state == TextureRenderState::Ready);
    CHECK(IsSize(rig.InfoOf(TargetA), 8, 4) && cache.NextCount() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == 3);
    REQUIRE(cache.Release(target));
}

// 다시 저장하면서 render target이 보통 텍스처가 되거나 그 반대가 된다.
TEST(WorldIntegration_RenderTargetCacheClassChange) {
    TextureRenderCacheRig plain;
    REQUIRE(plain.ready && plain.AddTexture({TargetA}));
    RenderTargetNode node{TargetA};
    node.sizeX = 12;
    TextureRenderCacheRig back;
    REQUIRE(back.ready && back.AddRenderTarget(node));
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    // 만들던 판도 함께 버린다.
    REQUIRE(cache.ReshapeRenderTarget(target, ShapeOf(16, 16)));
    REQUIRE(cache.WriteTarget(target));
    REQUIRE(rig.Save(plain, {TargetA}));
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(TargetA).isRenderTarget && rig.InfoOf(TargetA).refreshing);
    CHECK(cache.HasReadyNext() && cache.RetiredCount() == 1);
    auto mismatch = cache.WriteTarget(target);
    CHECK(!mismatch && mismatch.Error() == ErrorCode::TypeMismatch);
    Array<AssetId> changed(rig.allocator);
    const uint32 retired = rig.PublishNext(changed);
    CHECK(retired == 2 && changed.Size() == 1);
    cache.ReleaseRetired(retired);
    CHECK(!rig.InfoOf(TargetA).isRenderTarget && IsSize(rig.InfoOf(TargetA), Side, Side));
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1);

    REQUIRE(rig.Save(back, {TargetA}));
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(!rig.InfoOf(TargetA).isRenderTarget && rig.InfoOf(TargetA).refreshing);
    // 새 판이 render target이면 보이기 전부터 쓸 수 있다.
    auto write = cache.WriteTarget(target);
    REQUIRE(write);
    CHECK(write.Value().width == 12);
    CHECK(PublishAndRelease(rig) == 1);
    CHECK(rig.InfoOf(TargetA).isRenderTarget);
    CHECK(rig.InfoOf(TargetA).handle == write.Value().handle);
    REQUIRE(rig.RunFrame());
    CHECK(rig.ResidentUnits() == 1 && cache.NextCount() == 0);
    REQUIRE(cache.Release(target));
}

// render target을 스트리밍하는 텍스처로 다시 저장하면, 같은 크기의 mip까지 채운 뒤에 바꾼다. mip이
// 하나뿐이던 것을 mip 수로 견주면 1×1만으로 바꾸게 된다. 다시 render target이 되면 스트리밍에서
// 빠진다.
TEST(WorldIntegration_RenderTargetCacheBecomesStreamed) {
    constexpr uint32 LargeSide = 16;
    constexpr uint32 LargeMips = 5;
    for (const TextureUserKind kind : {TextureUserKind::Full, TextureUserKind::Streamed}) {
        TextureNode large{TargetA};
        large.side = LargeSide;
        large.sidecar = true;
        RenderTargetNode node{TargetA};
        node.sizeX = LargeSide;
        node.sizeY = LargeSide;
        TextureRenderCacheRig version;
        REQUIRE((version.ready && version.AddTexture(large)));
        TextureRenderCacheRig back;
        REQUIRE((back.ready && back.AddRenderTarget(node)));
        TextureRenderCacheRig rig;
        REQUIRE((rig.ready && rig.AddRenderTarget(node) && rig.Start(true)));
        TextureRenderCache& cache = *rig.cache;
        // 예산이 꼬리에도 모자라므로 고정 목표가 없으면 꼬리만 상주한다.
        streaming::ResidencySettings settings;
        settings.poolBytes = 1;
        settings.framesPerUpdate = 1;
        REQUIRE(cache.Streamer().SetSettings(settings));
        cache.Streamer().SetEnabled(true);
        const AssetId target = FixedId(TargetA);
        REQUIRE(cache.Acquire(target, kind));
        REQUIRE(rig.RunFrame());
        for (const TextureUserKind each : {TextureUserKind::Full, TextureUserKind::Streamed}) {
            const TextureRenderInfo info = rig.InfoOf(TargetA, each);
            CHECK(info.state == TextureRenderState::Ready && info.isRenderTarget);
            CHECK(info.baseMip == 0);
        }

        CHECK(cache.Streamer().Stats().textures == 0 && cache.NonStreamingBytes() == 0);

        REQUIRE(rig.Save(version, {TargetA}));
        rig.streamed.hold = true;
        REQUIRE(rig.RunFrame());
        REQUIRE(rig.RunFrame());
        rig.Stream(4);
        CHECK(cache.NextCount() == 1 && !cache.HasReadyNext());
        CHECK(rig.InfoOf(TargetA, kind).isRenderTarget && !rig.streamed.held.IsEmpty());
        rig.streamed.hold = false;
        rig.streamed.Complete();
        REQUIRE(rig.SettleStreaming());
        REQUIRE(cache.HasReadyNext());
        CHECK(PublishAndRelease(rig) == 1);
        TextureRenderInfo info = rig.InfoOf(TargetA, kind);
        CHECK(info.state == TextureRenderState::Ready && !info.isRenderTarget);
        CHECK(info.baseMip == 0 && rig.DeviceMips(TargetA) == LargeMips);
        CHECK(cache.Streamer().Stats().textures == 1 && cache.NonStreamingBytes() == 0);
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 1);

        // 바꾼 뒤에는 여느 텍스처처럼 계획을 따른다.
        rig.Stream(8);
        REQUIRE(rig.SettleStreaming());
        info = rig.InfoOf(TargetA, kind);
        CHECK(info.state == TextureRenderState::Ready);
        CHECK(info.baseMip == (kind == TextureUserKind::Full ? 0u : LargeMips - ResidentTailMips));

        REQUIRE(rig.Save(back, {TargetA}));
        REQUIRE(rig.SettleStreaming());
        CHECK(PublishAndRelease(rig) == 1);
        info = rig.InfoOf(TargetA, kind);
        CHECK(info.state == TextureRenderState::Ready && info.isRenderTarget);
        CHECK(info.baseMip == 0);
        CHECK(cache.Streamer().Stats().textures == 0 && cache.NonStreamingBytes() == 0);
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 1);
        REQUIRE(cache.Release(target, kind));
        CHECK(cache.Count() == 0);
    }
}

// 새 판의 크기가 다르면 화면의 판보다 작지 않은 mip까지만 채우고 바꾼다. 새 판이 더 작으면 모든
// mip이다. mip의 번호나 수로 견주면 크기가 다른 두 판에서 틀린다.
TEST(WorldIntegration_RenderTargetCacheMatchesTheShownSize) {
    struct Row {
        uint32 shownSide;
        uint32 savedSide;
        uint32 baseMip;
    };
    for (const Row& row : {Row{8, 16, 1}, Row{4, 16, 2}, Row{16, 8, 0}}) {
        TextureNode saved{TargetA};
        saved.side = row.savedSide;
        saved.sidecar = true;
        RenderTargetNode shown{TargetA};
        shown.sizeX = row.shownSide;
        shown.sizeY = row.shownSide;
        TextureRenderCacheRig version;
        REQUIRE((version.ready && version.AddTexture(saved)));
        TextureRenderCacheRig rig;
        REQUIRE((rig.ready && rig.AddRenderTarget(shown) && rig.Start(true)));
        TextureRenderCache& cache = *rig.cache;
        streaming::ResidencySettings settings;
        settings.poolBytes = 1;
        settings.framesPerUpdate = 1;
        REQUIRE(cache.Streamer().SetSettings(settings));
        cache.Streamer().SetEnabled(true);
        REQUIRE(cache.Acquire(FixedId(TargetA), TextureUserKind::Streamed));
        REQUIRE(rig.RunFrame());
        REQUIRE(rig.InfoOf(TargetA, TextureUserKind::Streamed).isRenderTarget);

        REQUIRE(rig.Save(version, {TargetA}));
        REQUIRE(rig.RunFrame());
        REQUIRE(rig.SettleStreaming());
        REQUIRE(cache.HasReadyNext());
        CHECK(PublishAndRelease(rig) == 1);
        const TextureRenderInfo info = rig.InfoOf(TargetA, TextureUserKind::Streamed);
        CHECK(info.state == TextureRenderState::Ready && !info.isRenderTarget);
        CHECK(IsSize(info, row.savedSide, row.savedSide) && info.baseMip == row.baseMip);
        REQUIRE(cache.Release(FixedId(TargetA), TextureUserKind::Streamed));
    }
}

// 스트리밍하는 새 판을 채우는 동안 render target으로 다시 저장하면 채우던 판을 버린다. 늦게 온
// 읽기는 무동작이다.
TEST(WorldIntegration_RenderTargetCacheDropsFillingStreamedVersion) {
    TextureNode large{TargetA};
    large.side = 16;
    large.sidecar = true;
    RenderTargetNode saved{TargetA};
    saved.sizeX = 32;
    TextureRenderCacheRig version;
    REQUIRE((version.ready && version.AddTexture(large)));
    TextureRenderCacheRig last;
    REQUIRE((last.ready && last.AddRenderTarget(saved)));
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(rig.Save(version, {TargetA}));
    rig.streamed.hold = true;
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.RunFrame());
    rig.Stream(2);
    REQUIRE((!rig.streamed.held.IsEmpty() && !cache.HasReadyNext()));
    CHECK(cache.Streamer().Stats().textures == 1);

    REQUIRE(rig.Save(last, {TargetA}));
    REQUIRE(rig.RunFrame());
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(PublishAndRelease(rig) == 1);
    CHECK(rig.InfoOf(TargetA).isRenderTarget && IsSize(rig.InfoOf(TargetA), 32, 4));
    CHECK(cache.Streamer().Stats().textures == 0 && cache.NextCount() == 0);
    CHECK(cache.NonStreamingBytes() == 0);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(cache.Release(FixedId(TargetA)));
}

// render target은 스트리밍하는 텍스처로도, 스트리밍하지 않는 텍스처의 바이트로도 세지 않는다.
TEST(WorldIntegration_RenderTargetCacheBesideTextures) {
    constexpr uint64 TextureC = 23;
    // 16×16부터 1×1까지 RGBA8 다섯 mip이다.
    constexpr uint64 WholeBytes = 4 * (256 + 64 + 16 + 4 + 1);
    TextureNode large{PlainTexture};
    large.side = 16;
    large.sidecar = true;
    TextureNode whole{TextureC};
    whole.side = 16;
    TextureRenderCacheRig rig;
    REQUIRE((rig.ready && rig.AddRenderTarget({TargetA}) && rig.AddTexture(large) &&
             rig.AddTexture(whole) && rig.Start()));
    TextureRenderCache& cache = *rig.cache;
    for (const uint64 id : {TargetA, PlainTexture, TextureC}) {
        REQUIRE(cache.Acquire(FixedId(id)));
    }

    REQUIRE(rig.SettleStreaming());
    CHECK(cache.CountIn(TextureRenderState::Ready) == 3);
    CHECK(cache.Streamer().Stats().textures == 1 && cache.NonStreamingBytes() == WholeBytes);
    REQUIRE(cache.Release(FixedId(TargetA)));
    CHECK(cache.Streamer().Stats().textures == 1 && cache.NonStreamingBytes() == WholeBytes);
    REQUIRE(cache.Release(FixedId(TextureC)));
    CHECK(cache.Streamer().Stats().textures == 1 && cache.NonStreamingBytes() == 0);
    REQUIRE(cache.Release(FixedId(PlainTexture)));
    CHECK(cache.Streamer().Stats().textures == 0);
}

// 첫 판을 읽는 동안 다시 저장해도 끝에는 새 에셋의 모양이고, 남는 handle이 없다.
TEST(WorldIntegration_RenderTargetCacheSaveWhileLoading) {
    RenderTargetNode saved{TargetA};
    saved.sizeX = 32;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddRenderTarget(saved));
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready && rig.AddRenderTarget({TargetA}) && rig.Start(true));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(TargetA)));
    REQUIRE(rig.Settle());
    CHECK(rig.InfoOf(TargetA).state == TextureRenderState::Loading);
    REQUIRE(rig.AddFiles(version));
    const AssetId assets[] = {FixedId(TargetA)};
    REQUIRE(rig.manager->RefreshAssets(assets));
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(rig.RunFrame());
        (void)PublishAndRelease(rig);
    }

    CHECK(rig.InfoOf(TargetA).state == TextureRenderState::Ready);
    CHECK(IsSize(rig.InfoOf(TargetA), 32, 4) && cache.NextCount() == 0);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1 && rig.ResidentUnits() == 1);
    REQUIRE(cache.Release(FixedId(TargetA)));
}

// 다시 읽지 못하면 지금 판과 실행 중 모양이 그대로이고, 고쳐 저장하면 따라간다.
TEST(WorldIntegration_RenderTargetCacheReloadFailure) {
    RenderTargetNode saved{TargetA};
    saved.sizeX = 32;
    TextureRenderCacheRig broken;
    REQUIRE(broken.ready && broken.AddRenderTarget(saved));
    saved.sizeX = 48;
    TextureRenderCacheRig repaired;
    REQUIRE(repaired.ready && repaired.AddRenderTarget(saved));
    TextureRenderCacheRig rig;
    REQUIRE(StartTarget(rig, {TargetA}));
    TextureRenderCache& cache = *rig.cache;
    const TextureRenderInfo old = rig.InfoOf(TargetA);
    REQUIRE(rig.Save(broken, {TargetA}));
    TestPackageIo::File* file = rig.io.FindFile(broken.paths[0].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    (void)cache.Update();
    CHECK(cache.NextCount() == 0 && rig.InfoOf(TargetA).refreshFailed);
    CHECK(rig.InfoOf(TargetA).handle == old.handle && !rig.InfoOf(TargetA).refreshing);
    REQUIRE(cache.WriteTarget(FixedId(TargetA)));

    REQUIRE(rig.Save(repaired, {TargetA}));
    (void)cache.Update();
    REQUIRE(rig.RunFrame());
    CHECK(PublishAndRelease(rig) == 1 && rig.InfoOf(TargetA).width == 48);
    CHECK(!rig.InfoOf(TargetA).refreshFailed);
    REQUIRE(cache.Release(FixedId(TargetA)));
}

// 세 함수의 오류다. 쓸 수 없는 값은 아무것도 바꾸지 않는다.
TEST(WorldIntegration_RenderTargetCacheErrors) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    RenderTargetNode node{TargetA};
    node.supportsStorage = true;
    node.format = RenderTargetTextureFormat::R32Uint;
    REQUIRE(rig.AddRenderTarget(node) && rig.AddTexture({PlainTexture}) && rig.Start());
    TextureRenderCache& cache = *rig.cache;
    const AssetId target = FixedId(TargetA);
    const RenderTargetShape integer = ShapeOf(8, 8, RenderTargetTextureFormat::R32Uint);
    const auto errorsAre = [&cache, &integer](AssetId id, ErrorCode expected) noexcept {
        auto write = cache.WriteTarget(id);
        auto shape = cache.FindRenderTargetShape(id);
        auto reshaped = cache.ReshapeRenderTarget(id, integer);
        return !write && write.Error() == expected && !shape && shape.Error() == expected &&
               !reshaped && reshaped.Error() == expected;
    };
    CHECK(errorsAre(target, ErrorCode::NotFound));
    REQUIRE(cache.Acquire(target));
    REQUIRE(cache.Acquire(FixedId(PlainTexture)));
    CHECK(errorsAre(target, ErrorCode::NotReady));
    REQUIRE(rig.RunFrame());
    CHECK(errorsAre(FixedId(PlainTexture), ErrorCode::TypeMismatch));

    auto write = cache.WriteTarget(target);
    REQUIRE(write);
    CHECK(write.Value().supportsStorage && rig.InfoOf(TargetA).supportsStorage);
    CHECK(graphics::HasTextureUsage(rig.device.LastTextureDesc().usage,
                                    graphics::TextureUsage::RenderTarget));
    RenderTargetShape bad[4] = {ShapeOf(0, 8), ShapeOf(8, 8), integer,
                                ShapeOf(8, 8, RenderTargetTextureFormat::RGBA8Srgb)};
    bad[1].sizeZ = 2;
    bad[2].autoGenerateMips = true;
    for (const RenderTargetShape& shape : bad) {
        auto reshaped = cache.ReshapeRenderTarget(target, shape);
        CHECK(!reshaped && reshaped.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(cache.NextCount() == 0 && !rig.InfoOf(TargetA).refreshFailed);
    CHECK(cache.FindRenderTargetShape(target).Value().sizeY == 4);
    REQUIRE(cache.Release(target));
    REQUIRE(cache.Release(FixedId(PlainTexture)));
}

// 만들고 다시 읽는 중의 종료는 모든 handle과 lease를 놓는다.
TEST(WorldIntegration_RenderTargetCacheShutdownWhileCreating) {
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddRenderTarget({TargetA}));
    for (const bool isDropped : {false, true}) {
        TextureRenderCacheRig rig;
        REQUIRE(StartTarget(rig, {TargetA}));
        TextureRenderCache& cache = *rig.cache;
        if (isDropped) {
            rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
        }

        REQUIRE(cache.ReshapeRenderTarget(FixedId(TargetA), ShapeOf(16, 16)));
        REQUIRE(cache.WriteTarget(FixedId(TargetA)));
        if (isDropped) {
            REQUIRE(rig.RunFrame());
            (void)cache.Update();
            CHECK(cache.RetiredCount() == 1);
        }

        REQUIRE(rig.Save(version, {TargetA}));
        (void)cache.Update();
        cache.Shutdown();
        CHECK(cache.Count() == 0 && cache.RetiredCount() == 0 && cache.UnreportedRetired() == 0);
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 0);
        REQUIRE(rig.Settle());
        CHECK(rig.ResidentUnits() == 0);
    }
}

} // namespace texture_render_cache_target_tests_file
