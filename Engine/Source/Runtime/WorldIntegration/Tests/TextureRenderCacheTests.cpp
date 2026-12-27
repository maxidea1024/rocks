#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 텍스처 렌더 캐시 시험이다(Docs/Design/RenderBase 18.5절 8항 — SM8). 쿠킹 Texture2D 패키지를 쓰고
// 손으로 돌리는 로더 IO·worker 위의 AssetManager로 읽고, Inline 렌더 lane과 기록 장치에 올린다.
// 순서는 모두 시험이 정한다(Settle·lane 표지 대기 — 시간·프레임 수에 기대지 않는다).
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using rocks::render::testing::RecordingDevice;

namespace texture_render_cache_tests_file {

constexpr uint64 TextureA = 11;
constexpr uint64 TextureB = 12;

// 새 판 텍스처다(알파 출력이 다르다).
TextureNode ChangedNode(uint64 id) noexcept {
    TextureNode node{id};
    node.alpha = TextureSwizzle::Zero;
    return node;
}

// TextureA 하나를 올려 Ready로 만든다.
bool StartReady(TextureRenderCacheRig& rig) noexcept {
    return rig.ready && rig.AddTexture({TextureA}) && rig.Start(true) &&
           rig.cache->Acquire(FixedId(TextureA)).IsOk() && rig.RunFrame() &&
           rig.InfoOf(TextureA).state == TextureRenderState::Ready;
}

// 양성: 로드 → Update(Uploading, handle 예약·장치 생성 한 번) → 통지(Ready), 표시 값. 같은 id 두
// 번 Acquire는 사용자 둘·요청 하나, 첫 Release 뒤에도 Ready, 마지막 Release가 Retire 뒤 lease를
// 놓는다(상주 단위 0).
TEST(WorldIntegration_TextureRenderCacheUploadsAndReleases) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture({TextureA}));
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    CHECK(cache.Count() == 1 && cache.UsersOf(FixedId(TextureA)) == 2);
    CHECK(rig.InfoOf(TextureA).state == TextureRenderState::Loading);
    CHECK(cache.Update() == 0);
    REQUIRE(rig.Settle());
    CHECK(rig.InfoOf(TextureA).state == TextureRenderState::Loading);
    CHECK(cache.Update() == 1);
    const TextureRenderInfo uploading = rig.InfoOf(TextureA);
    CHECK(uploading.state == TextureRenderState::Uploading && !uploading.handle.IsNull());
    CHECK(uploading.dimension == graphics::TextureDimension::Texture2D);
    CHECK(uploading.format == graphics::PixelFormat::RGBA8Unorm);
    CHECK(uploading.width == Side && uploading.height == Side && uploading.depth == 1 &&
          uploading.slices == 1 && uploading.mips == MipCount && uploading.baseMip == 0);
    CHECK(uploading.swizzle.alpha == graphics::SwizzleSource::One &&
          uploading.swizzle.red == graphics::SwizzleSource::Red);
    CHECK(cache.Update() == 0);
    CHECK(rig.DeliverNotices() == 1);
    CHECK(rig.InfoOf(TextureA).state == TextureRenderState::Ready);
    CHECK(rig.InfoOf(TextureA).handle == uploading.handle);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 1);
    CHECK(rig.lane.Handles().Texture(uploading.handle));
    CHECK(cache.CountIn(TextureRenderState::Ready) == 1);
    CHECK(rig.ResidentUnits() == 1);
    REQUIRE(cache.Release(FixedId(TextureA)));
    CHECK(rig.InfoOf(TextureA).state == TextureRenderState::Ready);
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(cache.Release(FixedId(TextureA)));
    CHECK(cache.Count() == 0);
    TextureRenderInfo missing;
    CHECK(!cache.Find(FixedId(TextureA), missing));
    auto again = cache.Release(FixedId(TextureA));
    CHECK(!again && again.Error() == ErrorCode::NotFound);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::RetireTexture) == 1);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

// CPU Availability는 올리지 않는다: CpuPlaceholder·handle 없음·장치 생성 없음, 쿠킹 데이터는
// lease로 읽을 수 있다(WithPlatformData).
TEST(WorldIntegration_TextureRenderCacheCpuAvailability) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    TextureNode node{TextureA};
    node.availability = TextureAvailability::CPU;
    REQUIRE(rig.AddTexture(node));
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 1);
    const TextureRenderInfo info = rig.InfoOf(TextureA);
    CHECK(info.state == TextureRenderState::CpuPlaceholder && info.handle.IsNull());
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 0);
    CHECK(rig.lane.Handles().Count() == 0);
    struct Visit {
        uint32 sizeX = 0;
        uint64 mip0Bytes = 0;
    } visit;
    REQUIRE(cache.WithPlatformData(
        FixedId(TextureA),
        [](void* raw, const TexturePlatformData& data, PlatformBulkReader reader,
           void* readerContext) noexcept {
            auto& out = *static_cast<Visit*>(raw);
            out.sizeX = data.sizeX;
            auto bytes = reader(readerContext, data.mips[0].bulk);
            out.mip0Bytes = bytes ? bytes.Value().Size() : 0;
        },
        &visit));
    CHECK(visit.sizeX == Side && visit.mip0Bytes == Mip0Bytes);
    REQUIRE(cache.Release(FixedId(TextureA)));
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

// 변환·검사 실패: 빈 mip bulk ref는 Failed(CorruptData, handle 없음), mip byte 수 불일치는
// Failed(MipByteSize — 예약한 handle을 그 자리에서 Retire)다. 장치 생성은 없다.
TEST(WorldIntegration_TextureRenderCacheConversionFailures) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    TextureNode empty{TextureA};
    empty.emptyMipBulk = true;
    TextureNode wrong{TextureB};
    wrong.wrongByteSize = true;
    REQUIRE(rig.AddTexture(empty));
    REQUIRE(rig.AddTexture(wrong));
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(cache.Acquire(FixedId(TextureB)));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 2);
    const TextureRenderInfo corrupt = rig.InfoOf(TextureA);
    CHECK(corrupt.state == TextureRenderState::Failed && corrupt.handle.IsNull());
    CHECK(corrupt.error == ErrorCode::CorruptData &&
          corrupt.issue == render::CookedTextureIssue::None);
    const TextureRenderInfo checked = rig.InfoOf(TextureB);
    CHECK(checked.state == TextureRenderState::Failed && checked.handle.IsNull());
    CHECK(checked.error == ErrorCode::CorruptData &&
          checked.issue == render::CookedTextureIssue::MipByteSize);
    CHECK(cache.Update() == 0);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 0);
    CHECK(cache.CountIn(TextureRenderState::Failed) == 2);
    REQUIRE(cache.Release(FixedId(TextureA)));
    REQUIRE(cache.Release(FixedId(TextureB)));
    CHECK(cache.Count() == 0);
}

// 장치 생성 실패: ResourceFailed → Failed(오류, handle 있음 — 그리면 typed 대체), Release가
// Retire한다.
TEST(WorldIntegration_TextureRenderCacheDeviceFailure) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture({TextureA}));
    rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 1);
    CHECK(rig.DeliverNotices() == 1);
    const TextureRenderInfo failed = rig.InfoOf(TextureA);
    CHECK(failed.state == TextureRenderState::Failed && !failed.handle.IsNull());
    CHECK(failed.error == ErrorCode::OutOfMemory);
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(cache.Release(FixedId(TextureA)));
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
}

// 요청·로드 실패: null id InvalidArgument, 매니페스트에 없는 id는 RequestAsset 오류(항목 없음), IO
// 실패는 준비 callback이 Failed로 적는다(lease·handle 없음, WithPlatformData NotReady).
TEST(WorldIntegration_TextureRenderCacheLoadFailures) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture({TextureA}));
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    auto null = cache.Acquire(AssetId{});
    CHECK(!null && null.Error() == ErrorCode::InvalidArgument);
    constexpr uint64 UnknownTexture = 99;
    auto unknown = cache.Acquire(FixedId(UnknownTexture));
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    CHECK(cache.Count() == 0);
    TestPackageIo::File* file = rig.io.FindFile(rig.paths[0].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 0);
    const TextureRenderInfo info = rig.InfoOf(TextureA);
    CHECK(info.state == TextureRenderState::Failed && info.handle.IsNull());
    CHECK(info.error != ErrorCode::None);
    auto inspect = cache.WithPlatformData(
        FixedId(TextureA),
        [](void*, const TexturePlatformData&, PlatformBulkReader, void*) noexcept {}, nullptr);
    CHECK(!inspect && inspect.Error() == ErrorCode::NotReady);
    REQUIRE(cache.Release(FixedId(TextureA)));
}

// 늦은 callback: Loading 중 Release하면 그 callback(Cancelled)은 무동작이고 업로드가 없다. Release
// 뒤 다시 Acquire하면 옛 callback은 순번이 달라 무시되고 새 요청만 올린다. 다른 handle·종류의
// 통지는 무시한다.
TEST(WorldIntegration_TextureRenderCacheLateCallbacks) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture({TextureA}));
    REQUIRE(rig.AddTexture({TextureB}));
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(cache.Release(FixedId(TextureA)));
    REQUIRE(cache.Acquire(FixedId(TextureB)));
    REQUIRE(cache.Release(FixedId(TextureB)));
    REQUIRE(cache.Acquire(FixedId(TextureB)));
    CHECK(cache.Count() == 1 && cache.UsersOf(FixedId(TextureB)) == 1);
    REQUIRE(rig.Settle());
    CHECK(cache.Count() == 1);
    CHECK(cache.Update() == 1);
    CHECK(rig.InfoOf(TextureB).state == TextureRenderState::Uploading);
    TextureRenderInfo missing;
    CHECK(!cache.Find(FixedId(TextureA), missing));
    const render::RenderNotice foreign[] = {
        {render::RenderNoticeKind::ResourceReady, ErrorCode::None, 0, render::RenderHandle{}, 0},
        {render::RenderNoticeKind::FrameCompleted, ErrorCode::None, 1, rig.InfoOf(TextureB).handle,
         0}};
    CHECK(cache.HandleNotices(Span<const render::RenderNotice>(foreign)) == 0);
    CHECK(rig.InfoOf(TextureB).state == TextureRenderState::Uploading);
    CHECK(rig.DeliverNotices() == 1);
    CHECK(rig.InfoOf(TextureB).state == TextureRenderState::Ready);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 1);
    REQUIRE(cache.Release(FixedId(TextureB)));
}

// 종료: Shutdown이 모든 handle을 Retire하고 lease·티켓을 놓는다(Retire 게시가 먼저 — 항목 소멸이
// lease를 놓는다). 이후 Acquire ShuttingDown, Update 무동작, 두 번째 Shutdown 무동작이다. 놓은
// 티켓의 늦은 통지는 AssetManager Shutdown이 전달해도 무동작이다.
TEST(WorldIntegration_TextureRenderCacheShutdownOrder) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.AddTexture({TextureA}));
    REQUIRE(rig.AddTexture({TextureB}));
    REQUIRE(rig.Start());
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 1);
    CHECK(rig.DeliverNotices() == 1);
    REQUIRE(cache.Acquire(FixedId(TextureB)));
    CHECK(rig.lane.Handles().Count() == 1);
    cache.Shutdown();
    CHECK(cache.IsShutDown() && cache.Count() == 0);
    auto late = cache.Acquire(FixedId(TextureA));
    CHECK(!late && late.Error() == ErrorCode::ShuttingDown);
    CHECK(cache.Update() == 0);
    cache.Shutdown();
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::RetireTexture) == 1);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 1);
}

// 새 판: 저장하면 옆에서 준비하고 그동안 Find는 옛 판(refreshing)이다. lane 통지 뒤 PublishNext가
// 바꾸면 새 handle·새 값이고, 옛 handle·lease는 ReleaseRetired까지 산다.
TEST(WorldIntegration_TextureRenderCacheRefreshKeepsOldUntilPublished) {
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(ChangedNode(TextureA)));
    TextureRenderCacheRig rig;
    REQUIRE(StartReady(rig));
    TextureRenderCache& cache = *rig.cache;
    const TextureRenderInfo old = rig.InfoOf(TextureA);
    CHECK(!old.refreshing && cache.NextCount() == 0);

    REQUIRE(rig.Save(version, {TextureA}));
    CHECK(cache.Update() == 0);
    CHECK(cache.NextCount() == 1 && !cache.HasReadyNext());
    CHECK(rig.InfoOf(TextureA).refreshing && rig.InfoOf(TextureA).handle == old.handle);
    REQUIRE(rig.Settle());
    CHECK(cache.Update() == 1);
    // 올렸지만 장치 텍스처가 준비됐다는 통지 전이다.
    Array<AssetId> changed(rig.allocator);
    CHECK(!cache.HasReadyNext() && cache.PublishNext(changed) == 0 && changed.IsEmpty());
    CHECK(rig.DeliverNotices() == 1);
    CHECK(cache.HasReadyNext());
    CHECK(rig.InfoOf(TextureA).handle == old.handle &&
          rig.InfoOf(TextureA).state == TextureRenderState::Ready);

    CHECK(cache.PublishNext(changed) == 1);
    REQUIRE(changed.Size() == 1);
    CHECK(changed[0] == FixedId(TextureA));
    const TextureRenderInfo fresh = rig.InfoOf(TextureA);
    CHECK(fresh.state == TextureRenderState::Ready && !fresh.refreshing);
    CHECK(!(fresh.handle == old.handle) && !fresh.handle.IsNull());
    CHECK(old.swizzle.alpha == graphics::SwizzleSource::One &&
          fresh.swizzle.alpha == graphics::SwizzleSource::Zero);
    CHECK(cache.NextCount() == 0 && cache.RetiredCount() == 1);
    CHECK(cache.UsersOf(FixedId(TextureA)) == 1);

    // 옛 handle과 옛 패키지는 놓을 때까지 산다.
    REQUIRE(rig.lane.DrainRetires());
    REQUIRE(rig.RunFrame());
    CHECK(rig.lane.Handles().Count() == 2 && rig.ResidentUnits() == 2);
    cache.ReleaseRetired(1);
    CHECK(cache.RetiredCount() == 0);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1 && rig.lane.Handles().Texture(fresh.handle));
    REQUIRE(rig.RunFrame());
    CHECK(rig.ResidentUnits() == 1);
    // 판이 그대로면 다시 요청하지 않는다.
    CHECK(cache.Update() == 0 && cache.NextCount() == 0);
    REQUIRE(cache.Release(FixedId(TextureA)));
}

// 새 판의 실패(변환·검사·장치·로드)마다 옛 판이 그대로 보이고, 고쳐 다시 저장하면 새 판이 된다.
// 로드에 실패한 에셋은 상주하지 않아 판 번호가 오르지 않는다 — 그래도 다시 시도한다.
TEST(WorldIntegration_TextureRenderCacheRefreshFailureKeepsOld) {
    enum class Failure : uint8 {
        Conversion,
        Check,
        Device,
        Load
    };
    for (const Failure failure :
         {Failure::Conversion, Failure::Check, Failure::Device, Failure::Load}) {
        TextureRenderCacheRig broken;
        TextureNode node = ChangedNode(TextureA);
        node.emptyMipBulk = failure == Failure::Conversion;
        node.wrongByteSize = failure == Failure::Check;
        REQUIRE(broken.ready && broken.AddTexture(node));
        TextureRenderCacheRig repaired;
        TextureNode good{TextureA};
        good.alpha = TextureSwizzle::R;
        REQUIRE(repaired.ready && repaired.AddTexture(good));
        TextureRenderCacheRig rig;
        REQUIRE(StartReady(rig));
        TextureRenderCache& cache = *rig.cache;
        const TextureRenderInfo old = rig.InfoOf(TextureA);
        REQUIRE(rig.Save(broken, {TextureA}));
        if (failure == Failure::Device) {
            rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
        } else if (failure == Failure::Load) {
            TestPackageIo::File* file = rig.io.FindFile(broken.paths[0].View());
            REQUIRE(file != nullptr);
            file->completeError = ErrorCode::IoError;
        }

        CHECK(cache.Update() == 0 && cache.NextCount() == 1);
        REQUIRE(rig.RunFrame());
        (void)cache.Update();
        CHECK(cache.NextCount() == 0 && !cache.HasReadyNext());
        CHECK(rig.InfoOf(TextureA).handle == old.handle && !rig.InfoOf(TextureA).refreshing);
        CHECK(rig.InfoOf(TextureA).state == TextureRenderState::Ready);
        CHECK(!old.refreshFailed && rig.InfoOf(TextureA).refreshFailed);
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 1);
        // 아무것도 저장하지 않으면 다시 시도하지 않는다.
        REQUIRE(rig.RunFrame());
        CHECK(cache.Update() == 0 && cache.NextCount() == 0);

        rig.device.SetCreateTextureError(ErrorCode::None);
        REQUIRE(rig.Save(repaired, {TextureA}));
        CHECK(cache.Update() == 0 && cache.NextCount() == 1);
        REQUIRE(rig.RunFrame());
        Array<AssetId> changed(rig.allocator);
        CHECK(cache.PublishNext(changed) == 1);
        CHECK(rig.InfoOf(TextureA).swizzle.alpha == graphics::SwizzleSource::Red);
        CHECK(!rig.InfoOf(TextureA).refreshFailed);
        cache.ReleaseRetired(cache.RetiredCount());
        REQUIRE(cache.Release(FixedId(TextureA)));
    }
}

// 첫 로드가 실패한 항목은 고쳐 저장하면 살아난다(옛 판이 없으므로 놓을 handle도 없다).
TEST(WorldIntegration_TextureRenderCacheRefreshRecoversFailed) {
    TextureRenderCacheRig repaired;
    REQUIRE(repaired.ready && repaired.AddTexture(ChangedNode(TextureA)));
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready && rig.AddTexture({TextureA}) && rig.Start(true));
    TextureRenderCache& cache = *rig.cache;
    TestPackageIo::File* file = rig.io.FindFile(rig.paths[0].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    REQUIRE(cache.Acquire(FixedId(TextureA)));
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(TextureA).state == TextureRenderState::Failed);
    CHECK(cache.Update() == 0 && cache.NextCount() == 0);

    REQUIRE(rig.Save(repaired, {TextureA}));
    CHECK(cache.Update() == 0 && cache.NextCount() == 1);
    REQUIRE(rig.RunFrame());
    Array<AssetId> changed(rig.allocator);
    CHECK(cache.PublishNext(changed) == 1);
    CHECK(rig.InfoOf(TextureA).state == TextureRenderState::Ready &&
          rig.InfoOf(TextureA).error == ErrorCode::None);
    cache.ReleaseRetired(cache.RetiredCount());
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(cache.Release(FixedId(TextureA)));
}

// 준비하는 동안 또 저장하면 준비하던 판을 버리고 마지막 판만 보인다. 첫 로드 중에 저장해도 끝에는
// 새 판이다.
TEST(WorldIntegration_TextureRenderCacheRefreshAgainWhilePreparing) {
    TextureRenderCacheRig second;
    REQUIRE(second.ready && second.AddTexture(ChangedNode(TextureA)));
    TextureRenderCacheRig third;
    TextureNode last{TextureA};
    last.alpha = TextureSwizzle::R;
    REQUIRE(third.ready && third.AddTexture(last));
    TextureRenderCacheRig rig;
    REQUIRE(StartReady(rig));
    TextureRenderCache& cache = *rig.cache;
    const TextureRenderInfo old = rig.InfoOf(TextureA);
    REQUIRE(rig.Save(second, {TextureA}));
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.RunFrame());
    CHECK(cache.HasReadyNext());

    REQUIRE(rig.Save(third, {TextureA}));
    CHECK(cache.Update() == 0);
    CHECK(cache.NextCount() == 1 && !cache.HasReadyNext());
    CHECK(rig.InfoOf(TextureA).handle == old.handle);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(rig.RunFrame());
    Array<AssetId> changed(rig.allocator);
    CHECK(cache.PublishNext(changed) == 1);
    CHECK(rig.InfoOf(TextureA).swizzle.alpha == graphics::SwizzleSource::Red);
    CHECK(cache.RetiredCount() == 1);
    cache.ReleaseRetired(1);
    REQUIRE(cache.Release(FixedId(TextureA)));

    // 첫 로드 중에 저장한다.
    TextureRenderCacheRig loading;
    REQUIRE(loading.ready && loading.AddTexture({TextureA}) && loading.Start(true));
    REQUIRE(loading.cache->Acquire(FixedId(TextureA)));
    // 옛 내용을 읽었지만 아직 올리지 않았다.
    REQUIRE(loading.Settle());
    CHECK(loading.InfoOf(TextureA).state == TextureRenderState::Loading);
    REQUIRE(loading.AddFiles(second));
    const AssetId saved[] = {FixedId(TextureA)};
    REQUIRE(loading.manager->RefreshAssets(saved));
    uint32 published = 0;
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(loading.RunFrame());
        changed.Clear();
        published += loading.cache->PublishNext(changed);
    }

    CHECK(published == 1);
    CHECK(loading.InfoOf(TextureA).state == TextureRenderState::Ready);
    CHECK(loading.InfoOf(TextureA).swizzle.alpha == graphics::SwizzleSource::Zero);
    CHECK(loading.cache->NextCount() == 0);
    loading.cache->ReleaseRetired(loading.cache->RetiredCount());
    REQUIRE(loading.lane.DrainRetires());
    CHECK(loading.lane.Handles().Count() == 1);
}

// 새 판을 준비하는 동안의 Release와 Shutdown은 두 판의 handle과 lease를 모두 놓는다. 늦게 온 준비
// callback은 무동작이다.
TEST(WorldIntegration_TextureRenderCacheRefreshReleaseWhilePreparing) {
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(ChangedNode(TextureA)));
    for (const bool shutdown : {false, true}) {
        for (const bool uploaded : {false, true}) {
            TextureRenderCacheRig rig;
            REQUIRE(StartReady(rig));
            TextureRenderCache& cache = *rig.cache;
            REQUIRE(rig.Save(version, {TextureA}));
            CHECK(cache.Update() == 0 && cache.NextCount() == 1);
            if (uploaded) {
                REQUIRE(rig.Settle());
                CHECK(cache.Update() == 1);
            }

            if (shutdown) {
                cache.Shutdown();
            } else {
                REQUIRE(cache.Release(FixedId(TextureA)));
            }

            CHECK(cache.Count() == 0 && cache.NextCount() == 0);
            REQUIRE(rig.lane.DrainRetires());
            CHECK(rig.lane.Handles().Count() == 0);
            REQUIRE(rig.Settle());
            REQUIRE(rig.Settle());
            CHECK(rig.ResidentUnits() == 0);
        }
    }
}

} // namespace texture_render_cache_tests_file
