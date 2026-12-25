#include "../../EditorFramework/Tests/TexturePreviewTestBench.h"
#include "../Private/TextureThumbnail.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <Texture/TextureEnums.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 텍스처 썸네일의 시험이다(Docs/Design/RocksStrata 52.4절 4·7): 비율을 지킨 크기, UI 묶음만 알파를
// 보임, 올라온 뒤에 한 번 그림, 실패한 텍스처는 오류, 일감을 놓으면 텍스처 사용도 놓음.
namespace texture_thumbnail_tests_file {

using namespace rocks;
using editor::AssetThumbnailArgs;
using editor::AssetThumbnailJob;
using editor::MakeTextureThumbnail;
using editor::MakeTextureThumbnailView;
using editor::TextureThumbnailSize;
using editor::texture_preview_test::TexturePreviewTestBench;
using texture_cache_test::TextureNode;

constexpr uint64 ThumbnailTexture = 31;
constexpr int32 MaxSize = 256;
constexpr uint32 AlphaChannel = static_cast<uint32>(render::TextureInspectorChannel::Alpha);

TextureRenderInfo MakeInfo(graphics::TextureDimension dimension, uint32 width,
                           uint32 height) noexcept {
    TextureRenderInfo info;
    info.state = TextureRenderState::Ready;
    info.dimension = dimension;
    info.format = graphics::PixelFormat::RGBA8UnormSrgb;
    info.width = width;
    info.height = height;
    info.mips = 1;
    return info;
}

struct ThumbnailBench {
    explicit ThumbnailBench(TextureAvailability availability = TextureAvailability::GPU) noexcept {
        TextureNode node{ThumbnailTexture};
        node.availability = availability;
        ready = rendering.assets.AddTexture(node) && rendering.Start();
    }

    Result<UniquePtr<AssetThumbnailJob>> Make() noexcept {
        return MakeTextureThumbnail({.allocator = rendering.assets.allocator,
                                     .asset = asset_test::FixedId(ThumbnailTexture),
                                     .type = TypeId{},
                                     .preview = {.textures = rendering.textures.Get()},
                                     .maxSize = MaxSize});
    }

    TexturePreviewTestBench rendering;
    bool ready = false;
};

TEST(TextureThumbnail_SizeKeepsAspect) {
    const auto flat = graphics::TextureDimension::Texture2D;
    CHECK(TextureThumbnailSize(MakeInfo(flat, 1024, 1024), MaxSize) == IntVec2(256, 256));
    CHECK(TextureThumbnailSize(MakeInfo(flat, 2048, 512), MaxSize) == IntVec2(256, 64));
    CHECK(TextureThumbnailSize(MakeInfo(flat, 16, 64), MaxSize) == IntVec2(64, 256));
    // 아주 긴 텍스처도 한 픽셀은 남는다.
    CHECK(TextureThumbnailSize(MakeInfo(flat, 4096, 1), MaxSize) == IntVec2(256, 1));
    CHECK(TextureThumbnailSize(MakeInfo(graphics::TextureDimension::TextureCube, 128, 128),
                               MaxSize) == IntVec2(256, 192));
    CHECK(TextureThumbnailSize(TextureRenderInfo{}, MaxSize) == IntVec2());
}

TEST(TextureThumbnail_ShowsAlphaForUiOnly) {
    TextureRenderInfo info = MakeInfo(graphics::TextureDimension::Texture2D, 1024, 512);
    info.mips = 11;
    auto view = MakeTextureThumbnailView(asset_test::FixedId(1), info, IntVec2(256, 128));
    CHECK((view.channels & AlphaChannel) == 0);
    CHECK(view.uvScale == Vec2d(1.0, 1.0));
    CHECK(view.uvOffset == Vec2d(0.0, 0.0));
    CHECK(view.lod == 2.0f);
    CHECK(view.exposure == 0.0f);

    info.group = TextureGroup::UI;
    view = MakeTextureThumbnailView(asset_test::FixedId(1), info, IntVec2(256, 128));
    CHECK((view.channels & AlphaChannel) != 0);
    CHECK(view.background.isCheckeredBehind);
}

TEST(TextureThumbnail_DrawsUploadedTextureOnce) {
    ThumbnailBench bench;
    REQUIRE(bench.ready);
    auto made = bench.Make();
    REQUIRE(made);
    AssetThumbnailJob& job = *made.Value();
    IntVec2 size;
    auto prepared = job.Prepare(size);
    REQUIRE(prepared);
    CHECK(!prepared.Value());

    REQUIRE(bench.rendering.assets.RunFrame());
    prepared = job.Prepare(size);
    REQUIRE(prepared && prepared.Value());
    CHECK(size == IntVec2(MaxSize, MaxSize));

    auto target = bench.rendering.scenes->CreateRenderTarget(static_cast<uint32>(size.x),
                                                             static_cast<uint32>(size.y));
    REQUIRE(target);
    REQUIRE(job.Draw(target.Value()));
    auto drawn = job.IsDrawn();
    REQUIRE(drawn);
    CHECK(!drawn.Value());
    bench.rendering.textures->Frame();
    drawn = job.IsDrawn();
    REQUIRE(drawn);
    CHECK(drawn.Value());
    CHECK(bench.rendering.textures->FramesSubmitted() == 1);

    // 일감을 놓으면 텍스처 사용도 놓는다.
    made.Value().Reset();
    TextureRenderInfo info;
    CHECK(!bench.rendering.textures->Find(asset_test::FixedId(ThumbnailTexture), info));
    bench.rendering.scenes->ReleaseRenderTarget(target.Value());
}

// 건 그리기는 일감과 함께 사라진다.
TEST(TextureThumbnail_CancelsPendingDraw) {
    ThumbnailBench bench;
    REQUIRE(bench.ready);
    auto made = bench.Make();
    REQUIRE(made && bench.rendering.assets.RunFrame());
    IntVec2 size;
    auto prepared = made.Value()->Prepare(size);
    REQUIRE(prepared && prepared.Value());
    auto target = bench.rendering.scenes->CreateRenderTarget(static_cast<uint32>(size.x),
                                                             static_cast<uint32>(size.y));
    REQUIRE(target);
    REQUIRE(made.Value()->Draw(target.Value()));
    made.Value().Reset();
    CHECK(!bench.rendering.textures->IsPending(target.Value()));
    bench.rendering.textures->Frame();
    CHECK(bench.rendering.textures->FramesSubmitted() == 0);
    bench.rendering.scenes->ReleaseRenderTarget(target.Value());
}

TEST(TextureThumbnail_ReportsTexturesWithoutImage) {
    SystemAllocator allocator;
    CHECK(MakeTextureThumbnail({.allocator = allocator,
                                .asset = asset_test::FixedId(ThumbnailTexture),
                                .type = TypeId{},
                                .maxSize = MaxSize})
              .Error() == ErrorCode::NotReady);

    ThumbnailBench cpu(TextureAvailability::CPU);
    REQUIRE(cpu.ready);
    auto made = cpu.Make();
    REQUIRE(made && cpu.rendering.assets.RunFrame());
    IntVec2 size;
    CHECK(made.Value()->Prepare(size).Error() == ErrorCode::Unsupported);
}

} // namespace texture_thumbnail_tests_file
