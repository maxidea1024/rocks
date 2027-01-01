#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "RuntimeMaterialTestSupport.h"
#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include <WorldIntegration/Textures/RuntimeRenderTargetStore.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 실행 중 render target의 시험이다(Docs/Design/RenderTargetTexture 6장, 10절 RT5a): 저장소의
// 값과 사용자, 텍스처 캐시의 GPU 항목, World의 창구, 런타임 머티리얼의 값.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using namespace rocks::test::runtime_material_test_support;
using rocks::render::testing::RecordingDevice;
using rocks::test::render_scene_test_support::FakeResources;
using rocks::test::render_scene_test_support::SceneRig;

namespace runtime_render_target_tests_file {

constexpr uint64 TargetA = 31;
constexpr uint64 Missing = 39;

RenderTargetTextureDesc
DescOf(uint32 sizeX, uint32 sizeY,
       RenderTargetTextureFormat format = RenderTargetTextureFormat::R32Float) noexcept {
    RenderTargetTextureDesc desc;
    desc.sizeX = sizeX;
    desc.sizeY = sizeY;
    desc.format = format;
    return desc;
}

RenderTargetShape
ShapeOf(uint32 sizeX, uint32 sizeY,
        RenderTargetTextureFormat format = RenderTargetTextureFormat::R32Float) noexcept {
    return RenderTargetShapeOf(DescOf(sizeX, sizeY, format));
}

// 저장소 하나를 붙인 캐시다. 캐시가 저장소보다 먼저 닫힌다.
struct StoreRig {
    StoreRig() noexcept : store(rig.allocator) {
        ready = rig.ready && rig.Start() && rig.cache->AttachStore(store).IsOk();
    }

    ~StoreRig() noexcept {
        rig.Close();
    }

    TextureRenderInfo InfoOf(RuntimeRenderTargetId id) const noexcept {
        TextureRenderInfo info;
        info.state = static_cast<TextureRenderState>(0xff);
        (void)rig.cache->Find(id, info);
        return info;
    }

    // 새 판을 옮기고 옛 판을 바로 놓는다. 바뀐 번호는 rig.changedTargets에 남는다.
    usize Publish() noexcept {
        Array<AssetId> changed(rig.allocator);
        rig.cache->ReleaseRetired(rig.PublishNext(changed));
        CHECK(changed.IsEmpty());
        return rig.changedTargets.Size();
    }

    // 렌더 lane에 남은 GPU 텍스처 수다.
    uint32 LiveTextures() noexcept {
        CHECK(rig.lane.DrainRetires());
        return rig.lane.Handles().Count();
    }

    TextureRenderCacheRig rig;
    RuntimeRenderTargetStore store;
    bool ready = false;
};

// 만든 쪽이 사용자 하나이고 마지막 사용자가 놓으면 지워진다. 지운 번호와 다른 저장소의 번호는
// 모르는 번호다. 만들 수 없는 값은 받지 않는다.
TEST(WorldIntegration_RuntimeRenderTargetStoreUsers) {
    SystemAllocator allocator;
    RuntimeRenderTargetStore store(allocator);
    RuntimeRenderTargetStore other(allocator);
    CHECK(store.StoreId() != 0 && store.StoreId() != other.StoreId());
    auto made = store.Create(DescOf(8, 4));
    auto foreign = other.Create(DescOf(8, 4));
    REQUIRE((made && foreign));
    const RuntimeRenderTargetId id = made.Value();
    CHECK(!id.IsNull() && !(id == foreign.Value()));
    REQUIRE(store.Find(id) != nullptr);
    CHECK(store.Find(id)->users == 1 && store.Find(id)->desc.sizeX == 8);
    CHECK(store.Find(foreign.Value()) == nullptr);
    CHECK(store.AddUser(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(store.Release(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(store.Reshape(foreign.Value(), ShapeOf(4, 4)).Error() == ErrorCode::NotFound);

    REQUIRE(store.AddUser(id));
    REQUIRE(store.Release(id));
    CHECK(store.Find(id) != nullptr);
    REQUIRE(store.Release(id));
    CHECK(store.Find(id) == nullptr && store.Count() == 0);
    CHECK(store.Release(id).Error() == ErrorCode::NotFound);
    auto again = store.Create(DescOf(8, 4));
    REQUIRE(again);
    CHECK(!(again.Value() == id) && store.Find(id) == nullptr);

    CHECK(store.Create(DescOf(0, 4)).Error() == ErrorCode::InvalidArgument);
    RenderTargetTextureDesc sampler = DescOf(8, 4);
    sampler.sampler.addressU = static_cast<TextureAddress>(0x7f);
    CHECK(store.Create(sampler).Error() == ErrorCode::InvalidArgument);
    CHECK(store.Count() == 1);
}

// 글꼴 페이지로 넣은 render target도 그 머티리얼이 쓰는 동안 남는다.
TEST(WorldIntegration_RuntimeRenderTargetAsAFontPage) {
    SystemAllocator allocator;
    RuntimeRenderTargetStore targets(allocator);
    RuntimeMaterialStore materials(allocator, &targets);
    auto target = targets.Create(DescOf(8, 4));
    auto first = materials.Create(ParentAsset);
    auto second = materials.Create(ParentAsset);
    REQUIRE((target && first && second));
    const RuntimeRenderTargetId id = target.Value();
    const auto users = [&]() noexcept {
        const RuntimeRenderTargetStore::Record* const record = targets.Find(id);
        return record != nullptr ? record->users : 0u;
    };
    RuntimeMaterialTexture page;
    page.renderTarget = id;
    REQUIRE(materials.SetFontPage(first.Value(), page));
    REQUIRE(materials.SetFontPage(first.Value(), page));
    CHECK(users() == 2);
    REQUIRE(materials.CopyValues(first.Value(), second.Value()));
    CHECK(users() == 3);
    REQUIRE(targets.Release(id));
    REQUIRE(materials.ClearFontPage(first.Value()));
    CHECK(users() == 1);
    REQUIRE(materials.Release(second.Value()));
    CHECK(targets.Find(id) == nullptr);

    // 지워진 것은 넣지 못하고 앞 페이지가 남는다.
    REQUIRE(materials.SetFontPage(first.Value(), RuntimeMaterialTexture(FirstTexture)));
    CHECK(materials.SetFontPage(first.Value(), page).Error() == ErrorCode::NotFound);
    CHECK(materials.Find(first.Value())->fontPage.texture.asset == FirstTexture);
}

// 주소의 기본값은 2D와 배열이 Wrap이고, cube와 volume은 무엇을 적어도 Clamp다.
TEST(WorldIntegration_RuntimeRenderTargetStoreAddress) {
    SystemAllocator allocator;
    RuntimeRenderTargetStore store(allocator);
    for (const TextureDimension dimension :
         {TextureDimension::Texture2D, TextureDimension::Texture2DArray,
          TextureDimension::TextureCube, TextureDimension::Volume}) {
        RenderTargetTextureDesc desc = DescOf(8, 8);
        desc.dimension = dimension;
        CHECK(desc.sampler.addressU == TextureAddress::Wrap);
        auto made = store.Create(desc);
        REQUIRE(made);
        const TextureSamplerSettings& kept = store.Find(made.Value())->desc.sampler;
        const bool wraps = dimension == TextureDimension::Texture2D ||
                           dimension == TextureDimension::Texture2DArray;
        const TextureAddress expected = wraps ? TextureAddress::Wrap : TextureAddress::Clamp;
        CHECK(kept.addressU == expected && kept.addressV == expected);
        CHECK(wraps || kept.addressW == TextureAddress::Clamp);
    }
}

// 모양이 바뀔 때만 번호가 오르고, 틀린 모양은 값을 바꾸지 않는다.
TEST(WorldIntegration_RuntimeRenderTargetStoreReshape) {
    SystemAllocator allocator;
    RuntimeRenderTargetStore store(allocator);
    auto made = store.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    const uint64 version = store.Find(id)->version;
    REQUIRE(store.Reshape(id, ShapeOf(8, 4)));
    CHECK(store.Find(id)->version == version);
    REQUIRE(store.Reshape(id, ShapeOf(16, 4, RenderTargetTextureFormat::R32Sint)));
    CHECK(store.Find(id)->version == version + 1 && store.Find(id)->desc.sizeX == 16);
    CHECK(store.Find(id)->desc.format == RenderTargetTextureFormat::R32Sint);
    CHECK(store.Reshape(id, ShapeOf(0, 4)).Error() == ErrorCode::InvalidArgument);
    CHECK(store.Find(id)->version == version + 1 && store.Find(id)->desc.sizeX == 16);
}

// World 없이 캐시에 직접 붙인다. 만든 틱에 바로 쓰고, GPU 텍스처는 그때 한 번 만든다. 쓰는 쪽은
// 캐시의 사용자가 아니어도 된다.
TEST(WorldIntegration_RuntimeRenderTargetCacheWritesAtOnce) {
    StoreRig bench;
    REQUIRE(bench.ready);
    TextureRenderCache& cache = *bench.rig.cache;
    auto made = bench.store.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    REQUIRE(bench.rig.RunFrame());
    CHECK(cache.Count() == 0 && bench.LiveTextures() == 0);

    auto target = cache.WriteTarget(id);
    REQUIRE(target);
    CHECK(!target.Value().handle.IsNull() && target.Value().width == 8);
    CHECK(target.Value().height == 4 && !target.Value().isWritten);
    const float pixel = 0.5f;
    uint8 bytes[sizeof(pixel)];
    platform::MemoryCopy(bytes, &pixel, sizeof(pixel));
    REQUIRE(cache.UploadRenderTarget(id, 0, {0, 0, 1, 1}, sizeof(pixel), bytes));
    REQUIRE(cache.FinishRenderTargetWrite(id));
    REQUIRE(bench.rig.DeliverNotices() == 1);
    CHECK(bench.InfoOf(id).state == TextureRenderState::Ready);
    CHECK(bench.InfoOf(id).isRenderTarget && bench.InfoOf(id).contentRevision == 1);
    CHECK(bench.InfoOf(id).handle == target.Value().handle && cache.UsersOf(id) == 0);
    CHECK(bench.rig.CountOps(RecordingDevice::Op::UpdateTextureRegion) == 1);

    // 사용자가 없어도 저장소에 있는 동안 내용이 남는다.
    REQUIRE(bench.rig.RunFrame() && bench.rig.RunFrame());
    auto again = cache.WriteTarget(id);
    REQUIRE(again);
    CHECK(again.Value().handle == target.Value().handle && again.Value().isWritten);
    CHECK(bench.LiveTextures() == 1);

    // 읽어 오기도 에셋과 같다.
    auto number = cache.ReadRenderTarget(id);
    REQUIRE(number);
    cache.PostRenderTargetReads();
    (void)bench.rig.DeliverNotices();
    CHECK(cache.TakeRenderTargetRead(number.Value()));

    REQUIRE(bench.store.Release(id));
    CHECK(cache.WriteTarget(id).Error() == ErrorCode::NotFound);
    REQUIRE(bench.rig.RunFrame());
    CHECK(cache.Count() == 0);
    // 지난 프레임에 나간 handle이므로 줄에서 기다린다.
    CHECK(cache.RetiredCount() == 1 && bench.Publish() == 0 && bench.LiveTextures() == 0);
}

// 붙이지 않은 저장소, 떼어 낸 저장소, 다른 저장소의 번호는 NotFound다. 다시 붙이면 다시 만든다.
TEST(WorldIntegration_RuntimeRenderTargetCacheForeignStore) {
    StoreRig bench;
    REQUIRE(bench.ready);
    TextureRenderCache& cache = *bench.rig.cache;
    RuntimeRenderTargetStore other(bench.rig.allocator);
    auto mine = bench.store.Create(DescOf(8, 4));
    auto foreign = other.Create(DescOf(8, 4));
    REQUIRE((mine && foreign));
    const LinearColor black(0.0f, 0.0f, 0.0f, 0.0f);
    CHECK(cache.Acquire(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(cache.WriteTarget(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(cache.ClearRenderTarget(foreign.Value(), black).Error() == ErrorCode::NotFound);
    CHECK(cache.FinishRenderTargetWrite(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(cache.ReadRenderTarget(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(cache.FindRenderTargetShape(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(cache.ReshapeRenderTarget(foreign.Value(), ShapeOf(4, 4)).Error() == ErrorCode::NotFound);
    CHECK(cache.Acquire(RuntimeRenderTargetId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Release(foreign.Value()).Error() == ErrorCode::NotFound);
    CHECK(cache.Count() == 0 && cache.ContentEpoch() == 0);

    // 두 저장소를 함께 붙인다.
    REQUIRE(cache.AttachStore(other));
    REQUIRE(cache.WriteTarget(foreign.Value()));
    auto first = cache.WriteTarget(mine.Value());
    REQUIRE(first);
    CHECK(cache.Count() == 2);

    // 떼면 읽던 쪽은 놓을 때까지 마지막 내용을 본다.
    REQUIRE(cache.Acquire(foreign.Value()));
    cache.DetachStore(other);
    CHECK(cache.WriteTarget(foreign.Value()).Error() == ErrorCode::NotFound);
    REQUIRE(bench.rig.RunFrame());
    CHECK(cache.Count() == 2);
    CHECK(bench.InfoOf(foreign.Value()).state == TextureRenderState::Ready);
    REQUIRE(cache.Release(foreign.Value()));
    REQUIRE(bench.rig.RunFrame());
    CHECK(cache.Count() == 1 && bench.Publish() == 0 && bench.LiveTextures() == 1);

    REQUIRE(cache.AttachStore(other));
    REQUIRE(cache.WriteTarget(foreign.Value()));
    CHECK(cache.Count() == 2);
    // 두 번 붙여도 한 번 떼면 떨어진다.
    REQUIRE(cache.AttachStore(other));
    cache.DetachStore(other);
    CHECK(cache.WriteTarget(foreign.Value()).Error() == ErrorCode::NotFound);
    cache.Shutdown();
    CHECK(cache.AttachStore(other).Error() == ErrorCode::ShuttingDown);
    CHECK(!cache.WriteTarget(mine.Value()));
    CHECK(cache.ReshapeRenderTarget(mine.Value(), ShapeOf(4, 4)).Error() ==
          ErrorCode::ShuttingDown);
    CHECK(cache.FindRenderTargetShape(mine.Value()).Error() == ErrorCode::ShuttingDown);
    CHECK(bench.store.Find(mine.Value())->desc.sizeX == 8);
}

// 떼었다가 곧바로 다시 붙이면 남은 텍스처도 clear 색에서 다시 시작한다. 읽는 쪽이 있어도 같다.
TEST(WorldIntegration_RuntimeRenderTargetCacheReattach) {
    StoreRig bench;
    REQUIRE(bench.ready);
    TextureRenderCache& cache = *bench.rig.cache;
    auto made = bench.store.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    REQUIRE(cache.Acquire(id));
    REQUIRE(bench.rig.RunFrame());
    REQUIRE(cache.FinishRenderTargetWrite(id));
    auto before = cache.WriteTarget(id);
    REQUIRE(before);
    CHECK(before.Value().isWritten);
    const uint32 clears = bench.rig.CountOps(RecordingDevice::Op::ClearRenderTexture);

    cache.DetachStore(bench.store);
    REQUIRE(cache.AttachStore(bench.store));
    auto after = cache.WriteTarget(id);
    REQUIRE(after);
    CHECK(!after.Value().isWritten && after.Value().version != before.Value().version);
    CHECK(bench.InfoOf(id).contentRevision == cache.ContentEpoch() && cache.ContentEpoch() == 2);
    REQUIRE(bench.rig.RunFrame());
    CHECK(bench.rig.CountOps(RecordingDevice::Op::ClearRenderTexture) == clears + 1);
    CHECK(cache.Count() == 1);
}

// 쓰거나 읽기 전에 모양을 바꾸면 GPU 텍스처를 만들지 않는다. 장치가 못 하는 모양은 바로 안다.
TEST(WorldIntegration_RuntimeRenderTargetCacheReshapeUnused) {
    StoreRig bench;
    REQUIRE(bench.ready);
    TextureRenderCache& cache = *bench.rig.cache;
    auto made = bench.store.Create(DescOf(8, 4));
    REQUIRE(made);
    REQUIRE(cache.ReshapeRenderTarget(made.Value(), ShapeOf(16, 4)));
    CHECK(cache.Count() == 0 && bench.store.Find(made.Value())->desc.sizeX == 16);
    bench.rig.device.MutableCaps().limits.textureSize2D = 64;
    CHECK(cache.ReshapeRenderTarget(made.Value(), ShapeOf(100, 4)).Error() ==
          ErrorCode::UnsupportedCapability);
    CHECK(cache.Count() == 0);
}

// 스트리밍하는 사용자(Streamed)로 잡아도 여느 사용자와 같다. 스트리밍에 등록하지 않고, 모양을
// 바꿔도 그렇다. 잡은 종류로 놓아야 한다.
TEST(WorldIntegration_RuntimeRenderTargetCacheStreamedUser) {
    StoreRig bench;
    REQUIRE(bench.ready);
    TextureRenderCache& cache = *bench.rig.cache;
    cache.Streamer().SetEnabled(true);
    auto made = bench.store.Create(DescOf(16, 16));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    REQUIRE(cache.Acquire(id, TextureUserKind::Streamed));
    REQUIRE(bench.rig.RunFrame());
    const auto isReady = [&](uint32 size) noexcept {
        bool ready = true;
        for (const TextureUserKind kind : {TextureUserKind::Full, TextureUserKind::Streamed}) {
            TextureRenderInfo info;
            ready = ready && cache.Find(id, info, kind) &&
                    info.state == TextureRenderState::Ready && info.isRenderTarget &&
                    info.baseMip == 0 && info.width == size;
        }

        return ready && cache.Streamer().Stats().textures == 0 && cache.NonStreamingBytes() == 0;
    };
    CHECK(isReady(16));
    REQUIRE(cache.ReshapeRenderTarget(id, ShapeOf(32, 32)));
    REQUIRE(bench.rig.RunFrame());
    CHECK(bench.Publish() == 1 && isReady(32));
    CHECK(cache.Release(id, TextureUserKind::Full).Error() == ErrorCode::InvalidArgument);
    REQUIRE(cache.Release(id, TextureUserKind::Streamed));
    REQUIRE(bench.store.Release(id));
    REQUIRE(bench.rig.RunFrame());
    CHECK(bench.LiveTextures() == 0);
}

// 저장소에서 모양을 바꾸면 새 텍스처를 옆에 만들고, 읽는 쪽은 PublishNext까지 옛 텍스처를 본다.
// 쓰는 쪽은 바꾼 틱부터 새 텍스처에 쓴다. 장치가 못 만들면 지금 텍스처가 남는다.
TEST(WorldIntegration_RuntimeRenderTargetCacheReshape) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    StoreRig bench;
    REQUIRE(bench.ready);
    TextureRenderCache& cache = *bench.rig.cache;
    auto made = bench.store.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    REQUIRE(cache.Acquire(id));
    REQUIRE(bench.rig.RunFrame());
    REQUIRE(cache.FinishRenderTargetWrite(id));
    const TextureRenderInfo old = bench.InfoOf(id);
    REQUIRE(old.state == TextureRenderState::Ready);

    REQUIRE(bench.store.Reshape(id, ShapeOf(16, 16)));
    auto target = cache.WriteTarget(id);
    REQUIRE(target);
    CHECK(target.Value().width == 16 && !(target.Value().handle == old.handle));
    CHECK(bench.InfoOf(id).handle == old.handle);
    REQUIRE(bench.rig.RunFrame());
    REQUIRE(bench.Publish() == 1);
    CHECK(bench.rig.changedTargets[0] == id);
    CHECK(bench.InfoOf(id).handle == target.Value().handle && bench.InfoOf(id).width == 16);
    // 내용 번호는 새 판에도 이어진다.
    CHECK(bench.InfoOf(id).contentRevision == 1);

    // 캐시로 바꿔도 저장소의 값이 바뀐다.
    REQUIRE(cache.ReshapeRenderTarget(id, ShapeOf(4, 4)));
    CHECK(bench.store.Find(id)->desc.sizeX == 4);
    auto shape = cache.FindRenderTargetShape(id);
    REQUIRE(shape);
    CHECK(shape.Value() == ShapeOf(4, 4));
    // 만드는 중에 저장소에서 다시 바꾸면 마지막 모양만 이어서 만든다. 쓰지 않아도 Update가 안다.
    REQUIRE(bench.store.Reshape(id, ShapeOf(5, 5)));
    REQUIRE(bench.store.Reshape(id, ShapeOf(6, 6)));
    REQUIRE(bench.rig.RunFrame());
    CHECK(bench.Publish() == 1);
    REQUIRE(bench.rig.RunFrame());
    CHECK(bench.Publish() == 1 && bench.InfoOf(id).width == 6);

    CHECK(logs.Errors() == 0);
    bench.rig.device.MutableCaps().limits.textureSize2D = 64;
    CHECK(cache.ReshapeRenderTarget(id, ShapeOf(100, 4)).Error() ==
          ErrorCode::UnsupportedCapability);
    REQUIRE(bench.rig.RunFrame() && bench.rig.RunFrame());
    CHECK(logs.Errors() == 1 && bench.InfoOf(id).width == 6);
    auto kept = cache.WriteTarget(id);
    REQUIRE(kept);
    CHECK(kept.Value().width == 6);

    // 처음부터 만들지 못한 것도 모양을 고치면 살아난다.
    auto large = bench.store.Create(DescOf(100, 4));
    REQUIRE(large);
    CHECK(cache.WriteTarget(large.Value()).Error() == ErrorCode::UnsupportedCapability);
    CHECK(bench.InfoOf(large.Value()).state == TextureRenderState::Failed);
    REQUIRE(bench.store.Reshape(large.Value(), ShapeOf(32, 4)));
    REQUIRE(bench.rig.RunFrame());
    CHECK(bench.Publish() == 1);
    CHECK(bench.InfoOf(large.Value()).state == TextureRenderState::Ready);
    CHECK(cache.WriteTarget(large.Value()) && logs.Errors() == 2);
    REQUIRE(cache.Release(id));
}

// 읽는 쪽이 있는 동안 지우면 그 쪽이 놓을 때까지 마지막 내용이 남는다.
TEST(WorldIntegration_RuntimeRenderTargetCacheReleaseWhileRead) {
    StoreRig bench;
    REQUIRE(bench.ready);
    TextureRenderCache& cache = *bench.rig.cache;
    auto made = bench.store.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    REQUIRE(cache.Acquire(id) && bench.rig.RunFrame());
    const render::RenderHandle handle = bench.InfoOf(id).handle;
    REQUIRE(bench.store.Release(id));
    REQUIRE(bench.rig.RunFrame() && bench.rig.RunFrame());
    CHECK(bench.InfoOf(id).handle == handle && bench.LiveTextures() == 1);
    CHECK(cache.FinishRenderTargetWrite(id).Error() == ErrorCode::NotFound);
    REQUIRE(cache.Release(id));
    REQUIRE(bench.rig.RunFrame());
    CHECK(cache.Count() == 0 && bench.LiveTextures() == 0);

    // 여럿을 한 번에 지워도 같은 Update가 모두 놓는다.
    for (uint32 index = 0; index < 3; ++index) {
        auto extra = bench.store.Create(DescOf(8, 4));
        REQUIRE((extra && cache.Acquire(extra.Value()) && cache.Release(extra.Value())));
        REQUIRE(bench.store.Release(extra.Value()));
    }

    CHECK(cache.Count() == 3);
    REQUIRE(bench.rig.RunFrame());
    CHECK(cache.Count() == 0 && bench.LiveTextures() == 0);
}

// 할당이 어디서 실패해도 새는 것이 없고, 다음에 다시 하거나 모양을 바꾸면 만들어진다.
TEST(WorldIntegration_RuntimeRenderTargetAllocationFailure) {
    constexpr uint64 MaxAttempts = 64;
    bool finished = false;
    for (uint64 failAt = 1; failAt <= MaxAttempts && !finished; ++failAt) {
        TextureRenderCacheRig rig;
        REQUIRE(rig.ready && rig.Start());
        test::NFailAllocator gate(rig.allocator);
        RuntimeRenderTargetStore store(gate);
        TextureRenderCache cache(gate, *rig.manager, rig.lane, rig.device);
        gate.FailOnAttempt(failAt);
        auto attached = cache.AttachStore(store);
        auto made = store.Create(DescOf(8, 4));
        const auto written = made ? cache.WriteTarget(made.Value())
                                  : Result<RenderTargetWriteTarget>::Failure(made.Error());
        finished = gate.Attempts() < failAt;
        gate.DisableFailure();
        CHECK(finished == (attached && made && written));
        CHECK(attached || attached.Error() == ErrorCode::OutOfMemory);
        CHECK(made || made.Error() == ErrorCode::OutOfMemory);

        if (!attached) {
            CHECK(written.Error() == ErrorCode::NotFound);
            REQUIRE(cache.AttachStore(store));
        }

        if (!made) {
            made = store.Create(DescOf(8, 4));
            REQUIRE(made);
        }

        REQUIRE(store.Reshape(made.Value(), ShapeOf(16, 4)));
        auto recovered = cache.WriteTarget(made.Value());
        REQUIRE(recovered);
        CHECK(recovered.Value().width == 16);
        cache.Shutdown();
        CHECK(rig.lane.DrainRetires() && rig.lane.Handles().Count() == 0);
    }

    CHECK(finished);
}

// 연결이 없으면(전용 서버) 만들기, 사용자, 모양만 되고 쓰기와 읽기는 Unsupported다.
TEST(WorldIntegration_RenderTargetSceneWithoutConnection) {
    SystemAllocator allocator;
    RenderTargetScene scene(allocator);
    auto made = scene.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    REQUIRE(scene.AddUser(id) && scene.Release(id));
    REQUIRE(scene.Reshape(id, ShapeOf(16, 4)));
    auto shape = scene.FindShape(id);
    REQUIRE(shape);
    CHECK(shape.Value().sizeX == 16);
    CHECK(scene.Reshape(id, ShapeOf(0, 4)).Error() == ErrorCode::InvalidArgument);
    const uint8 pixel[4] = {};
    for (const RenderTargetRef& target : {RenderTargetRef(id), RenderTargetRef(FixedId(TargetA))}) {
        CHECK(scene.WriteTarget(target).Error() == ErrorCode::Unsupported);
        CHECK(scene.Upload(target, 0, {0, 0, 1, 1}, 4, pixel).Error() == ErrorCode::Unsupported);
        CHECK(scene.Clear(target, LinearColor()).Error() == ErrorCode::Unsupported);
        CHECK(scene.FinishWrite(target).Error() == ErrorCode::Unsupported);
        CHECK(scene.Read(target).Error() == ErrorCode::Unsupported);
    }

    CHECK(scene.TakeRead(1).Error() == ErrorCode::Unsupported);
    scene.CancelRead(1);
    CHECK(scene.FindShape(FixedId(TargetA)).Error() == ErrorCode::Unsupported);
    CHECK(scene.Reshape(FixedId(TargetA), ShapeOf(8, 8)).Error() == ErrorCode::Unsupported);
    CHECK(scene.AddUser(RenderTargetRef()).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Release(FixedId(TargetA)).Error() == ErrorCode::NotFound);
    REQUIRE(scene.Release(id));
    CHECK(scene.FindShape(id).Error() == ErrorCode::NotFound);
    CHECK(scene.Store().Count() == 0);
}

// 붙이면 쓰고 읽는다. 에셋도 같은 함수로 쓰고, 연결보다 먼저 잡은 에셋은 붙을 때 요청한다. 떼면
// 끝나지 않은 읽기가 없어지고 번호와 모양은 남는다.
TEST(WorldIntegration_RenderTargetSceneAttach) {
    LogErrorCapture logs("WorldIntegration.RenderTargets");
    REQUIRE(logs.started);
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready && rig.AddRenderTarget({TargetA}) && rig.Start());
    TextureRenderCache& cache = *rig.cache;
    RenderTargetScene scene(rig.allocator);
    const AssetId asset = FixedId(TargetA);
    auto made = scene.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    REQUIRE(scene.AddUser(asset) && scene.AddUser(asset));
    REQUIRE(scene.AddUser(FixedId(Missing)));
    CHECK(logs.Errors() == 0);
    REQUIRE(scene.Attach(cache));
    // 없는 에셋은 붙을 때 알린다.
    CHECK(logs.Errors() == 1 && cache.UsersOf(asset) == 1);
    CHECK(scene.WriteTarget(FixedId(Missing)).Error() == ErrorCode::NotFound);
    REQUIRE(scene.Release(FixedId(Missing)));
    CHECK(scene.WriteTarget(asset).Error() == ErrorCode::NotReady);
    REQUIRE(rig.RunFrame());

    for (const RenderTargetRef& target : {RenderTargetRef(id), RenderTargetRef(asset)}) {
        REQUIRE(scene.WriteTarget(target));
        REQUIRE(scene.Clear(target, LinearColor(1.0f, 0.0f, 0.0f, 1.0f)));
        REQUIRE(scene.FinishWrite(target));
        TextureRenderInfo info;
        REQUIRE(cache.Find(target, info));
        CHECK(info.contentRevision == cache.ContentEpoch());
        auto number = scene.Read(target);
        REQUIRE(number);
        CHECK(scene.TakeRead(number.Value()).Error() == ErrorCode::NotReady);
        cache.PostRenderTargetReads();
        (void)rig.DeliverNotices();
        CHECK(scene.TakeRead(number.Value()));
        CHECK(scene.TakeRead(number.Value()).Error() == ErrorCode::NotFound);
    }

    // 다른 쪽이 캐시에 직접 요청한 읽기는 이 창구의 것이 아니다.
    auto direct = cache.ReadRenderTarget(asset);
    REQUIRE(direct);
    CHECK(scene.TakeRead(direct.Value()).Error() == ErrorCode::NotFound);

    auto pending = scene.Read(id);
    auto canceled = scene.Read(id);
    REQUIRE((pending && canceled));
    scene.CancelRead(canceled.Value());
    CHECK(scene.TakeRead(canceled.Value()).Error() == ErrorCode::NotFound);
    REQUIRE(scene.Reshape(asset, ShapeOf(16, 16)));
    REQUIRE(scene.Reshape(id, ShapeOf(16, 16)));
    scene.Detach();
    scene.Detach();
    CHECK(cache.UsersOf(asset) == 0);
    CHECK(scene.TakeRead(pending.Value()).Error() == ErrorCode::Unsupported);
    CHECK(cache.TakeRenderTargetRead(pending.Value()).Error() == ErrorCode::NotFound);
    CHECK(scene.WriteTarget(id).Error() == ErrorCode::Unsupported);
    REQUIRE(rig.RunFrame());
    CHECK(cache.Count() == 0);

    REQUIRE(scene.Attach(cache));
    CHECK(scene.TakeRead(pending.Value()).Error() == ErrorCode::NotFound);
    auto target = scene.WriteTarget(id);
    REQUIRE(target);
    CHECK(target.Value().width == 16 && !target.Value().isWritten);
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(TargetA).state == TextureRenderState::Ready);
    // 붙은 뒤에 잡는 에셋은 그 자리에서 오류를 안다.
    CHECK(scene.AddUser(FixedId(Missing)).Error() == ErrorCode::NotFound);
    CHECK(scene.Release(FixedId(Missing)).Error() == ErrorCode::NotFound);
    REQUIRE(scene.Release(asset));
    CHECK(cache.UsersOf(asset) == 1);
    REQUIRE(scene.Release(asset));
    CHECK(cache.UsersOf(asset) == 0);
    CHECK(scene.Release(asset).Error() == ErrorCode::NotFound);
}

// 캐시 하나를 나누어 쓰는 두 World다. 창구는 다른 World가 만든 번호를 받지 않는다.
TEST(WorldIntegration_RenderTargetSceneTwoWorlds) {
    TextureRenderCacheRig rig;
    REQUIRE(rig.ready && rig.Start());
    RenderTargetScene first(rig.allocator);
    RenderTargetScene second(rig.allocator);
    REQUIRE(first.Attach(*rig.cache) && second.Attach(*rig.cache));
    auto made = second.Create(DescOf(8, 4));
    REQUIRE(made);
    const RuntimeRenderTargetId id = made.Value();
    const uint8 pixel[4] = {};
    CHECK(first.Reshape(id, ShapeOf(4, 4)).Error() == ErrorCode::NotFound);
    CHECK(first.FindShape(id).Error() == ErrorCode::NotFound);
    CHECK(first.WriteTarget(id).Error() == ErrorCode::NotFound);
    CHECK(first.Upload(id, 0, {0, 0, 1, 1}, 4, pixel).Error() == ErrorCode::NotFound);
    CHECK(first.Clear(id, LinearColor()).Error() == ErrorCode::NotFound);
    CHECK(first.FinishWrite(id).Error() == ErrorCode::NotFound);
    CHECK(first.Read(id).Error() == ErrorCode::NotFound);
    CHECK(first.AddUser(id).Error() == ErrorCode::NotFound);
    CHECK(rig.cache->Count() == 0);
    REQUIRE(second.WriteTarget(id));
    CHECK(second.FindShape(id).Value() == ShapeOf(8, 4));
}

// World의 연결을 붙이고 떼면 창구도 따라 붙고 떨어진다.
TEST(WorldIntegration_RenderTargetSceneFollowsConnection) {
    TextureRenderCacheRig textures;
    REQUIRE(textures.ready && textures.Start());
    SceneRig rig;
    REQUIRE(rig.world->Initialize());
    RenderSceneSubsystem* scene = rig.world->GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(scene != nullptr);
    auto made = scene->RenderTargets().Create(DescOf(8, 4));
    REQUIRE(made);
    CHECK(scene->RenderTargets().WriteTarget(made.Value()).Error() == ErrorCode::Unsupported);
    rig.resources.targetCache = textures.cache.Get();
    REQUIRE(rig.StartConnection());
    REQUIRE(scene->AttachConnection(rig.connection.Get()));
    CHECK(scene->RenderTargets().WriteTarget(made.Value()));
    CHECK(textures.cache->Count() == 1);
    REQUIRE(scene->AttachConnection(nullptr));
    CHECK(scene->RenderTargets().WriteTarget(made.Value()).Error() == ErrorCode::Unsupported);
    REQUIRE(textures.RunFrame());
    CHECK(textures.cache->Count() == 0);
    REQUIRE(scene->AttachConnection(rig.connection.Get()));
    CHECK(scene->RenderTargets().WriteTarget(made.Value()));
}

// 머티리얼의 값은 저장소의 사용자다: 넣기, 바꾸기, 지우기, 옮겨 적기, 머티리얼 놓기, 저장소 파괴.
TEST(WorldIntegration_RuntimeRenderTargetMaterialUses) {
    SystemAllocator allocator;
    ParentMaterial parent(allocator);
    REQUIRE(parent.ready);
    RuntimeRenderTargetStore targets(allocator);
    RuntimeRenderTargetStore others(allocator);
    auto first = targets.Create(DescOf(8, 4));
    auto second = targets.Create(DescOf(8, 4));
    auto foreign = others.Create(DescOf(8, 4));
    REQUIRE((first && second && foreign));
    const auto users = [&targets](RuntimeRenderTargetId id) noexcept {
        const RuntimeRenderTargetStore::Record* record = targets.Find(id);
        return record != nullptr ? record->users : 0u;
    };
    const RuntimeMaterialParameter weights = parent.Named("Weights");
    const RuntimeMaterialParameter detail = parent.Named("Detail");
    {
        RuntimeMaterialStore store(allocator, &targets);
        auto made = store.Create(ParentAsset);
        auto copy = store.Create(ParentAsset);
        REQUIRE((made && copy));
        const RuntimeMaterialId id = made.Value();
        REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(first.Value())));
        REQUIRE(store.SetTexture(id, detail, RuntimeMaterialTexture(first.Value())));
        CHECK(users(first.Value()) == 3);
        // 같은 값을 다시 넣어도 늘지 않는다.
        REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(first.Value())));
        CHECK(users(first.Value()) == 3);
        CHECK(store.SetTexture(id, weights, RuntimeMaterialTexture(foreign.Value())).Error() ==
              ErrorCode::NotFound);
        CHECK(users(first.Value()) == 3 &&
              store.FindValue(id, weights)->texture.renderTarget == first.Value());

        REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(second.Value())));
        CHECK(users(first.Value()) == 2 && users(second.Value()) == 2);
        REQUIRE(store.CopyValues(id, copy.Value()));
        CHECK(users(first.Value()) == 3 && users(second.Value()) == 3);
        // 자기에게 옮겨 적어도 그대로다.
        REQUIRE(store.CopyValues(id, id));
        CHECK(users(first.Value()) == 3 && users(second.Value()) == 3);
        REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(FirstTexture)));
        REQUIRE(store.Clear(id, detail));
        CHECK(users(first.Value()) == 2 && users(second.Value()) == 2);
        REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(second.Value())));
        REQUIRE(store.ClearAll(id));
        CHECK(users(second.Value()) == 2);

        // 만든 쪽이 놓아도 머티리얼의 값이 붙잡는다.
        REQUIRE(targets.Release(first.Value()));
        CHECK(users(first.Value()) == 1);
        REQUIRE(store.Release(copy.Value()));
        CHECK(users(first.Value()) == 0 && users(second.Value()) == 1);

        REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(second.Value())));
        CHECK(users(second.Value()) == 2);
    }

    CHECK(users(second.Value()) == 1);
    // render target을 모르는 저장소는 받지 않는다.
    RuntimeMaterialStore plain(allocator);
    auto made = plain.Create(ParentAsset);
    REQUIRE(made);
    CHECK(plain.SetTexture(made.Value(), weights, RuntimeMaterialTexture(second.Value())).Error() ==
          ErrorCode::NotFound);
    CHECK(users(second.Value()) == 1);
}

// 머티리얼의 사본은 새 판의 handle과 크기로 다시 만들어진다. 정수 형식이 되면 부모의 텍스처로
// 그리고, 다시 바꾸면 돌아온다.
TEST(WorldIntegration_RuntimeRenderTargetMaterialFollowsShape) {
    SystemAllocator allocator;
    ParentMaterial parent(allocator);
    REQUIRE(parent.ready);
    FakeResources resources;
    parent.Install(resources);
    resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    RuntimeRenderTargetStore targets(allocator);
    RuntimeMaterialStore store(allocator, &targets);
    RuntimeMaterialRenderCache cache(allocator, resources);
    REQUIRE(cache.AttachStore(store, &parent.names));
    auto target = targets.Create(DescOf(8, 4));
    auto material = store.Create(ParentAsset);
    REQUIRE((target && material));
    const RuntimeRenderTargetId id = target.Value();
    const auto show = [&](uint32 width, graphics::PixelFormat format) noexcept {
        FakeResources::Entry& entry = resources.Ensure(id);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.isRenderTarget = true;
        entry.textureWidth = width;
        entry.textureHeight = 4;
        entry.textureFormat = format;
        ++entry.textureGeneration;
    };
    show(8, graphics::PixelFormat::R32Float);
    REQUIRE(
        store.SetTexture(material.Value(), parent.Named("Weights"), RuntimeMaterialTexture(id)));
    REQUIRE(cache.Acquire(material.Value()));
    const auto info = [&]() noexcept {
        MaterialRenderInfo found;
        CHECK(cache.Find(material.Value(), found));
        return found;
    };
    const auto isShown = [&]() noexcept {
        const render::RenderMaterialDesc& desc = *info().desc;
        const uint32 texture = desc.parameters[WeightsParameter].texture;
        return desc.textures[texture].slot == resources.TextureSlot(id) &&
               desc.textureExtents[texture].x == resources.Find(id)->textureWidth;
    };
    REQUIRE(info().desc != nullptr);
    // 칸의 원하는 값, 보이는 값과 사본이 저마다 잡는다.
    CHECK(isShown() && resources.Find(id)->users > 0);
    // 칸은 desc.textures와 나란하다. 이 render target을 읽는 칸은 하나다.
    const auto cellsReading = [&]() noexcept {
        const MaterialRenderInfo shown = info();
        CHECK(shown.renderTargets.Size() == shown.desc->textures.Size());
        uint32 count = 0;
        for (const RuntimeRenderTargetId target : shown.renderTargets) {
            count += target == id ? 1u : 0u;
        }

        return count;
    };
    REQUIRE(cellsReading() == 1);
    CHECK(info().renderTargets[info().desc->parameters[WeightsParameter].texture] == id);
    cache.MarkSent(material.Value());

    const auto publish = [&]() noexcept {
        RenderResourceSwap swap(allocator);
        CHECK(swap.renderTargets.TryPushBack(id));
        cache.NoteRefreshed(swap);
        cache.Update();
    };
    show(16, graphics::PixelFormat::R32Float);
    // 다른 번호의 새 판은 이 머티리얼을 건드리지 않는다.
    {
        RenderResourceSwap swap(allocator);
        CHECK(swap.renderTargets.TryPushBack(RuntimeRenderTargetId{{77, 1}, targets.StoreId()}));
        cache.NoteRefreshed(swap);
        cache.Update();
        CHECK(!cache.HasUnsentValues(material.Value()) && !isShown());
    }

    publish();
    CHECK(isShown() && cache.HasUnsentValues(material.Value()));
    cache.MarkSent(material.Value());

    show(16, graphics::PixelFormat::R32Sint);
    publish();
    CHECK(info().desc->parameters[WeightsParameter].texture == 0);
    // 다시 쓸 수 있게 되면 알아채도록 칸이 계속 잡는다.
    CHECK(cellsReading() == 0 && resources.Find(id)->users > 0);
    CHECK(cache.CheckLatest(material.Value()).Error() == ErrorCode::DependencyFailed);
    cache.MarkSent(material.Value());

    show(32, graphics::PixelFormat::R32Float);
    publish();
    CHECK(isShown() && cellsReading() == 1);
    CHECK(cache.CheckLatest(material.Value()));

    // 머티리얼이 지워져도 그리는 쪽이 놓을 때까지 GPU 텍스처의 사용자다.
    REQUIRE(targets.Release(id));
    REQUIRE(store.Release(material.Value()));
    CHECK(targets.Count() == 0);
    cache.Update();
    CHECK(resources.Find(id)->users > 0);
    cache.Release(material.Value());
    CHECK(resources.Find(id)->users == 0);
}

// World의 머티리얼 창구로 넣고 읽는다. 쓰기를 끝내면 그 머티리얼이 새 내용 번호로 다시 실린다.
TEST(WorldIntegration_RuntimeRenderTargetMaterialScene) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RenderMaterialScene* materials = rig.world->GetRenderMaterialScene();
    REQUIRE(materials != nullptr);
    RenderTargetScene& targets = rig.scene->RenderTargets();
    auto target = targets.Create(DescOf(8, 4));
    auto material = materials->CreateRuntimeMaterial(ParentAsset);
    REQUIRE((target && material));
    const RuntimeRenderTargetId id = target.Value();
    FakeResources::Entry& entry = rig.resources.Ensure(id);
    entry.textureState = TextureRenderState::Ready;
    entry.dimension = graphics::TextureDimension::Texture2D;
    entry.isRenderTarget = true;
    const Name weights = parent.Named("Weights").name;
    const Name missing = parent.Named("NoSuchParameter").name;
    CHECK(materials->SetRenderTarget(material.Value(), weights, RuntimeRenderTargetId{}).Error() ==
          ErrorCode::InvalidArgument);
    const RuntimeRenderTargetId unknown{{5, 9}, targets.Store().StoreId()};
    CHECK(materials
              ->SetRenderTarget(material.Value(), missing, unknown, RuntimeMaterialMissing::Ignore)
              .Error() == ErrorCode::NotFound);
    REQUIRE(materials->SetRenderTarget(material.Value(), weights, id));
    auto read = materials->GetRenderTarget(material.Value(), weights);
    REQUIRE(read);
    CHECK(read.Value() == id);
    CHECK(materials->GetTexture(material.Value(), weights).Error() == ErrorCode::Unsupported);
    // 만든 쪽의 몫을 놓아도 머티리얼이 붙잡는다.
    REQUIRE(targets.Release(id));
    CHECK(targets.FindShape(id));

    auto used = rig.connection->UseMaterial(material.Value());
    REQUIRE(used);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* add = FindAdd(frame, used.Value());
    REQUIRE(add != nullptr);
    CHECK(add->desc.textures[add->desc.parameters[WeightsParameter].texture].slot ==
          rig.resources.TextureSlot(id));
    rig.connection->Commit(true);
    rig.resources.FinishWrite(id);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.materialUpdates[0].textureContentRevision == 1);
    rig.connection->Commit(true);

    // 새 판도 다시 넣지 않고 따라간다.
    entry.textureGeneration = 2;
    rig.resources.listedTargets[0] = id;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    const render::RenderMaterialUpdate& update = frame.packets[0].changes.materialUpdates[0];
    CHECK(update.textures[update.parameters[WeightsParameter].texture].slot ==
          rig.resources.TextureSlot(id));
    rig.connection->Commit(true);

    REQUIRE(materials->SetTexture(material.Value(), weights, AssetId{}));
    CHECK(materials->GetRenderTarget(material.Value(), weights).Error() == ErrorCode::Unsupported);
    CHECK(targets.FindShape(id).Error() == ErrorCode::NotFound);
    rig.connection->UnuseMaterial(material.Value());
    materials->ReleaseRuntimeMaterial(material.Value());
}

} // namespace runtime_render_target_tests_file
