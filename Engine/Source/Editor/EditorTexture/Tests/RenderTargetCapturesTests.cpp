#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/WorldIntegration/Tests/TextureRenderCacheRig.h"
#include "../Private/RenderTargetCaptures.h"

#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>

// render target의 내용을 읽어 오는 요청의 시험이다(Docs/Design/RenderTargetTexture.ko.md 8.1절).
namespace render_target_captures_tests_file {

using namespace rocks;
using asset_test::FixedId;
using editor::RenderTargetCaptures;
using editor::RenderTargetImages;
using render::testing::RecordingDevice;
using texture_cache_test::RenderTargetNode;
using texture_cache_test::TextureRenderCacheRig;

constexpr uint64 TargetA = 1;
constexpr uint64 TargetB = 2;
constexpr uint64 Missing = 99;
constexpr uint8 Fill = 0x3c;
constexpr uint32 FrameLimit = 8;

// 요청의 결과를 기록한다.
struct CaptureLog {
    explicit CaptureLog(Allocator& allocator) noexcept : images(allocator) {
    }

    RenderTargetCaptures::Done Function() noexcept {
        return RenderTargetCaptures::Done::CreateLambda(
            [this](Result<RenderTargetImages>& result) noexcept {
                ++calls;
                error = result ? ErrorCode::None : result.Error();
                if (result) {
                    images = Move(result.Value());
                }
            });
    }

    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    RenderTargetImages images;
};

struct CaptureScene {
    CaptureScene() noexcept
        : captures(rig.allocator, RenderTargetCaptures::FindCache::CreateLambda([this]() noexcept {
                       return isDetached ? nullptr : rig.cache.Get();
                   })),
          log(rig.allocator) {
        rig.device.SetReadbackFill(Fill);
    }

    ~CaptureScene() noexcept {
        captures.Stop();
    }

    // log가 끝날 때까지 프레임을 돌린다.
    bool RunUntilDone(uint32 calls = 1) noexcept {
        for (uint32 frame = 0; frame < FrameLimit && log.calls < calls; ++frame) {
            if (!rig.RunFrame()) {
                return false;
            }

            captures.Tick();
        }

        return log.calls == calls;
    }

    TextureRenderCacheRig rig;
    bool isDetached = false;
    RenderTargetCaptures captures;
    CaptureLog log;
};

// 에셋이 준비되기를 기다렸다가 읽고, 끝나면 놓는다.
TEST(RenderTargetCaptures_ReadsAsset) {
    CaptureScene scene;
    REQUIRE(scene.rig.ready);
    REQUIRE(scene.rig.AddRenderTarget({TargetA, 8, 4, RenderTargetTextureFormat::RGBA8}));
    REQUIRE(scene.rig.Start());
    REQUIRE(scene.captures.Start(FixedId(TargetA), scene.log.Function()));
    CHECK(scene.captures.IsBusy());
    // 아직 읽는 중이다.
    scene.captures.Tick();
    CHECK(scene.log.calls == 0);

    REQUIRE(scene.RunUntilDone());
    CHECK(scene.log.error == ErrorCode::None && !scene.captures.IsBusy());
    const RenderTargetImages& images = scene.log.images;
    CHECK(images.dimension == TextureDimension::Texture2D);
    CHECK(images.width == 8 && images.height == 4);
    CHECK(images.format == graphics::PixelFormat::RGBA8Unorm);
    REQUIRE(images.images.Size() == 1);
    CHECK(images.images[0].pixels.Size() == 8u * 4u * 4u);
    CHECK(images.images[0].pixels.View()[0] == Fill);
    CHECK(scene.rig.cache->UsersOf(FixedId(TargetA)) == 0);
}

// 층과 면은 한 틱에 모두 요청한다. 순서는 층 순서다.
TEST(RenderTargetCaptures_RequestsImagesTogether) {
    CaptureScene scene;
    REQUIRE(scene.rig.ready);
    asset_test::TestBulkSource bulk;
    REQUIRE(scene.rig.AddAsset<RenderTargetTextureCube>(
        TargetA, bulk, [](RenderTargetTextureCube& value) noexcept {
            value.sizeX = 4;
            value.targetFormat = RenderTargetTextureFormat::R32Float;
            return true;
        }));
    REQUIRE(scene.rig.AddAsset<RenderTargetVolumeTexture>(
        TargetB, bulk, [](RenderTargetVolumeTexture& value) noexcept {
            value.sizeX = 4;
            value.sizeY = 2;
            value.sizeZ = 3;
            value.targetFormat = RenderTargetTextureFormat::R8;
            return true;
        }));
    REQUIRE(scene.rig.Start());
    // 텍스처가 이미 있으면 첫 틱에 요청한다.
    TextureRenderCache& cache = *scene.rig.cache;
    REQUIRE(cache.Acquire(FixedId(TargetA)) && cache.Acquire(FixedId(TargetB)));
    REQUIRE(scene.rig.RunFrame());
    REQUIRE(cache.WriteTarget(FixedId(TargetA)) && cache.WriteTarget(FixedId(TargetB)));

    REQUIRE(scene.captures.Start(FixedId(TargetA), scene.log.Function()));
    scene.captures.Tick();
    cache.PostRenderTargetReads();
    (void)scene.rig.DeliverNotices();
    CHECK(scene.rig.CountOps(RecordingDevice::Op::RequestReadback) == 6);
    CHECK(scene.rig.device.LastReadbackLayer() == 5);
    scene.captures.Tick();
    REQUIRE(scene.log.calls == 1);
    CHECK(scene.log.images.dimension == TextureDimension::TextureCube);
    CHECK(scene.log.images.images.Size() == 6);

    REQUIRE(scene.captures.Start(FixedId(TargetB), scene.log.Function()));
    scene.captures.Tick();
    cache.PostRenderTargetReads();
    (void)scene.rig.DeliverNotices();
    CHECK(scene.rig.CountOps(RecordingDevice::Op::RequestReadback) == 9);
    scene.captures.Tick();
    REQUIRE(scene.log.calls == 2);
    CHECK(scene.log.images.dimension == TextureDimension::Volume);
    REQUIRE(scene.log.images.images.Size() == 3);
    CHECK(scene.log.images.images[2].width == 4 && scene.log.images.images[2].height == 2);
    REQUIRE(cache.Release(FixedId(TargetA)) && cache.Release(FixedId(TargetB)));
}

// 캐시가 없으면 시작하지 못하고, 없는 에셋은 그 오류로 끝난다. 하나의 실패가 다른 요청을 막지
// 않는다.
TEST(RenderTargetCaptures_ReportsFailures) {
    CaptureScene scene;
    REQUIRE(scene.rig.ready);
    REQUIRE(scene.rig.AddRenderTarget({TargetA, 8, 4, RenderTargetTextureFormat::R32Float}));
    REQUIRE(scene.rig.Start());
    scene.isDetached = true;
    CHECK(scene.captures.Start(FixedId(TargetA), scene.log.Function()).Error() ==
          ErrorCode::NotReady);
    CHECK(!scene.captures.IsBusy());
    scene.isDetached = false;

    CaptureLog missing(scene.rig.allocator);
    const auto started = scene.captures.Start(FixedId(Missing), missing.Function());
    REQUIRE(scene.captures.Start(FixedId(TargetA), scene.log.Function()));
    REQUIRE(scene.RunUntilDone());
    CHECK(scene.log.error == ErrorCode::None);
    CHECK(started ? missing.calls == 1 && missing.error != ErrorCode::None : missing.calls == 0);

    // 장치가 읽지 못했다.
    scene.rig.device.SetReadbackError(ErrorCode::Destroyed);
    REQUIRE(scene.captures.Start(FixedId(TargetA), scene.log.Function()));
    REQUIRE(scene.RunUntilDone(2));
    CHECK(scene.log.error == ErrorCode::Destroyed && !scene.captures.IsBusy());
}

// 텍스처로 담지 못하는 형식과 빌드가 받지 않는 크기는 읽기를 요청하지 않고 끝난다.
TEST(RenderTargetCaptures_RefusesBeforeReading) {
    CaptureScene scene;
    REQUIRE(scene.rig.ready);
    REQUIRE(scene.rig.AddRenderTarget({TargetA, 8, 4, RenderTargetTextureFormat::R32Uint}));
    asset_test::TestBulkSource bulk;
    REQUIRE(scene.rig.AddAsset<RenderTargetTextureCube>(
        TargetB, bulk, [](RenderTargetTextureCube& value) noexcept {
            // 여섯 면이 402,653,184 texel이다.
            value.sizeX = 8192;
            return true;
        }));
    REQUIRE(scene.rig.Start());
    REQUIRE(scene.captures.Start(FixedId(TargetA), scene.log.Function()));
    REQUIRE(scene.RunUntilDone());
    CHECK(scene.log.error == ErrorCode::Unsupported);
    REQUIRE(scene.captures.Start(FixedId(TargetB), scene.log.Function()));
    REQUIRE(scene.RunUntilDone(2));
    CHECK(scene.log.error == ErrorCode::CapacityExceeded);
    CHECK(scene.rig.CountOps(RecordingDevice::Op::RequestReadback) == 0);
    CHECK(!scene.captures.IsBusy() && scene.rig.cache->UsersOf(FixedId(TargetB)) == 0);
}

// 닫으면 결과가 오지 않고 잡은 것이 남지 않는다. 캐시가 먼저 사라지면 오류로 끝난다.
TEST(RenderTargetCaptures_StopDropsRequests) {
    CaptureScene scene;
    REQUIRE(scene.rig.ready);
    REQUIRE(scene.rig.AddRenderTarget({TargetA, 8, 4, RenderTargetTextureFormat::R32Float}));
    REQUIRE(scene.rig.Start());
    REQUIRE(scene.captures.Start(FixedId(TargetA), scene.log.Function()));
    REQUIRE(scene.rig.RunFrame());
    scene.captures.Tick();
    scene.captures.Stop();
    CHECK(!scene.captures.IsBusy() && scene.log.calls == 0);
    CHECK(scene.rig.cache->UsersOf(FixedId(TargetA)) == 0);

    REQUIRE(scene.captures.Start(FixedId(TargetA), scene.log.Function()));
    scene.rig.cache->Shutdown();
    scene.captures.Tick();
    CHECK(scene.log.calls == 1 && scene.log.error == ErrorCode::ShuttingDown);
}

} // namespace render_target_captures_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
