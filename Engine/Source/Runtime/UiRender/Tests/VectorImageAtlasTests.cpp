#include "../../RenderBase/Tests/RecordingDevice.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/LibraryHeap.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontAtlas.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiRender/VectorImageRaster.h>

// 벡터 이미지 atlas 시험이다(Docs/Design/UiToolkit 17.2·17.5절). nanosvg 래스터 결과의 화소, 같은
// 키·크기 재사용, 비균등 배율, 단독 페이지, 비우기와 revision, 오류, Rocks 힙 경유 할당을 단언한다.

namespace rocks::ui {

namespace {

constexpr StringView FullSquare =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"#FFFFFF\"/></svg>";

// 왼쪽 절반만 채운 사각형이다.
constexpr StringView LeftHalf =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"8\" height=\"16\" fill=\"#FFFFFF\"/></svg>";

Span<const uint8> Bytes(StringView text) noexcept {
    return {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()};
}

// 첫 페이지에 든 자리 안 (x, y) 화소의 알파다(시험의 작은 그림은 모두 첫 페이지에 들어간다).
uint8 AlphaAt(const VectorImageAtlas& atlas, const ResolvedVectorImage& image, uint32 x,
              uint32 y) noexcept {
    uint32 width = 0;
    uint32 height = 0;
    const Span<const uint8> pixels = atlas.PagePixels(0, width, height);
    const uint32 left = static_cast<uint32>(image.uv.min.x * static_cast<float>(width) + 0.5f);
    const uint32 top = static_cast<uint32>(image.uv.min.y * static_cast<float>(height) + 0.5f);
    return pixels[(static_cast<usize>(top + y) * width + left + x) * 4 + 3];
}

struct AtlasBench {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
};

} // namespace

TEST(UiRender_VectorImageAtlasRasterizesAndReuses) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    auto full = atlas.Register("Test/Full", Bytes(FullSquare));
    auto half = atlas.Register("Test/Half", Bytes(LeftHalf));
    REQUIRE(full && half);
    CHECK(full.Value() == VectorImageKey::FromPath("Test/Full"));
    CHECK(atlas.ImageCount() == 2 && atlas.ImagePath(1) == "Test/Half");
    // 16x16 가득 찬 사각형: 안쪽 모든 화소가 불투명이다.
    auto a = atlas.Resolve(full.Value(), 16, 16);
    REQUIRE(a);
    CHECK(atlas.RasterCount() == 1 && atlas.PageCount() == 1);
    CHECK(AlphaAt(atlas, a.Value(), 0, 0) == 255 && AlphaAt(atlas, a.Value(), 15, 15) == 255);
    // 같은 키·크기는 래스터화하지 않고 같은 자리다.
    auto again = atlas.Resolve(full.Value(), 16, 16);
    REQUIRE(again);
    CHECK(atlas.RasterCount() == 1);
    CHECK(again.Value().uv.min == a.Value().uv.min && again.Value().resource == a.Value().resource);
    // 다른 크기는 다른 자리다.
    auto big = atlas.Resolve(full.Value(), 32, 32);
    REQUIRE(big);
    CHECK(atlas.RasterCount() == 2 && big.Value().uv.min != a.Value().uv.min);
    // 왼쪽 절반: 왼쪽 열은 불투명, 오른쪽 열은 투명이다.
    auto h = atlas.Resolve(half.Value(), 16, 16);
    REQUIRE(h);
    CHECK(AlphaAt(atlas, h.Value(), 2, 8) == 255 && AlphaAt(atlas, h.Value(), 13, 8) == 0);
    // 비균등 배율(가로 2배)도 늘려 그린다(UE nsvgRasterizeFull과 같다): 왼쪽 16열이 불투명이다.
    auto wide = atlas.Resolve(half.Value(), 32, 16);
    REQUIRE(wide);
    CHECK(AlphaAt(atlas, wide.Value(), 14, 8) == 255 && AlphaAt(atlas, wide.Value(), 18, 8) == 0);
}

// 첫 업로드는 페이지 전체이고(텍스처를 화소 없이 만든다), 그 뒤에는 새 래스터의 칸만 올린다. 올리지
// 못한 칸은 다음에 다시 올린다(Docs/Design/UiToolkit 49.7절).
TEST(UiRender_VectorImageAtlasUploadsOnlyTheChangedRegion) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    auto full = atlas.Register("Test/Full", Bytes(FullSquare));
    REQUIRE(full);
    REQUIRE(atlas.Resolve(full.Value(), 16, 16));
    // 첫 업로드가 실패해도 다음은 여전히 전체다.
    bench.renderer.FailNextTextureUpdate(ErrorCode::OutOfMemory);
    CHECK(atlas.Upload().Error() == ErrorCode::OutOfMemory);
    REQUIRE(atlas.Upload());
    constexpr uint64 PageBytes = uint64{VectorAtlasPageSize} * VectorAtlasPageSize * 4;
    CHECK(bench.renderer.Statistics().textureRegionUpdates == 0);
    CHECK(bench.renderer.Statistics().textureUpdateBytes == PageBytes);

    auto next = atlas.Resolve(full.Value(), 24, 24);
    REQUIRE(next);
    bench.renderer.FailNextTextureUpdate(ErrorCode::OutOfMemory);
    CHECK(!atlas.Upload());
    REQUIRE(atlas.Upload());
    CHECK(bench.renderer.Statistics().textureRegionUpdates == 1);
    // 칸은 그림 둘레의 여백을 포함한다.
    constexpr uint32 CellSize = 24 + 2 * text::FontAtlasPadding;
    const UiTextureRegion region = bench.renderer.LastTextureRegion();
    const float page = static_cast<float>(VectorAtlasPageSize);
    CHECK(region.width == CellSize && region.height == CellSize);
    CHECK(static_cast<float>(region.x + text::FontAtlasPadding) == next.Value().uv.min.x * page);
    CHECK(static_cast<float>(region.y + text::FontAtlasPadding) == next.Value().uv.min.y * page);
    CHECK(bench.renderer.Statistics().textureUpdateBytes ==
          PageBytes + uint64{CellSize} * CellSize * 4);
}

TEST(UiRender_VectorImageAtlasRejectsBadInput) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    REQUIRE(atlas.Register("Test/Full", Bytes(FullSquare)));
    CHECK(atlas.Register("Test/Full", Bytes(FullSquare)).Error() == ErrorCode::AlreadyExists);
    CHECK(atlas.Register("", Bytes(FullSquare)).Error() == ErrorCode::InvalidArgument);
    CHECK(atlas.Register("Test/Garbage", Bytes("not an svg")).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(atlas.Register("Test/Empty", Bytes("")).Error() == ErrorCode::InvalidArgument);
    const VectorImageKey full = VectorImageKey::FromPath("Test/Full");
    CHECK(atlas.Resolve(VectorImageKey::FromPath("Test/Missing"), 16, 16).Error() ==
          ErrorCode::NotFound);
    CHECK(atlas.Resolve(full, 0, 16).Error() == ErrorCode::InvalidArgument);
    CHECK(atlas.Resolve(full, MaxVectorImagePixels + 1, 16).Error() == ErrorCode::InvalidArgument);
    CHECK(atlas.ImageCount() == 1);
}

TEST(UiRender_VectorImageAtlasUploadsAndFlushes) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    auto full = atlas.Register("Test/Full", Bytes(FullSquare));
    REQUIRE(full);
    auto first = atlas.Resolve(full.Value(), 16, 16);
    REQUIRE(first);
    // 텍스처 id는 바로 받고(갱신 텍스처, Image sampling), 화소는 Upload가 올린다.
    auto desc = bench.renderer.DescribeTexture(first.Value().resource);
    REQUIRE(desc);
    CHECK(desc.Value().usage == UiTextureUsage::Dynamic);
    CHECK(desc.Value().sampling == UiTextureSampling::Image);
    CHECK(desc.Value().width == VectorAtlasPageSize);
    CHECK(bench.renderer.Statistics().textureUpdates == 0);
    REQUIRE(atlas.Upload());
    CHECK(bench.renderer.Statistics().textureUpdates == 1);
    // 바뀌지 않은 페이지는 다시 올리지 않고, 새 래스터가 들면 그 페이지를 다시 올린다.
    REQUIRE(atlas.Upload());
    CHECK(bench.renderer.Statistics().textureUpdates == 1);
    REQUIRE(atlas.Resolve(full.Value(), 24, 24));
    REQUIRE(atlas.Upload());
    CHECK(bench.renderer.Statistics().textureUpdates == 2 && atlas.PageCount() == 1);
    // 페이지에 들지 않는 그림은 여백 없이 정확한 크기의 단독 텍스처이고 uv는 0..1이다(UE 비atlas
    // 텍스처). 단독 텍스처가 MaxVectorStandaloneImages를 넘으면 AdvanceFrame이 모두 놓고 revision을
    // 올린다(atlas 페이지와 따로 센다).
    const uint64 revision = atlas.Revision();
    auto large = atlas.Resolve(full.Value(), VectorAtlasPageSize, 4);
    REQUIRE(large);
    CHECK(large.Value().uv.min == Vec2(0, 0) && large.Value().uv.max == Vec2(1, 1));
    uint32 width = 0;
    uint32 height = 0;
    (void)atlas.PagePixels(1, width, height);
    CHECK(width == VectorAtlasPageSize && height == 4);
    REQUIRE(atlas.Upload());
    CHECK(!atlas.AdvanceFrame());
    for (uint32 i = 0; i < MaxVectorStandaloneImages; ++i) {
        REQUIRE(atlas.Resolve(full.Value(), VectorAtlasPageSize + 1 + i, 4));
    }

    CHECK(atlas.PageCount() == MaxVectorStandaloneImages + 2);
    REQUIRE(atlas.Upload());
    CHECK(atlas.AdvanceFrame());
    CHECK(atlas.PageCount() == 0 && atlas.Revision() == revision + 1);
    // 비우면 페이지 텍스처를 모두 돌려준다.
    CHECK(!bench.renderer.DescribeTexture(first.Value().resource));
    CHECK(bench.renderer.LiveTextures() == 0);
    CHECK(!atlas.AdvanceFrame());
    // 비운 뒤에도 다시 래스터화한다.
    REQUIRE(atlas.Resolve(full.Value(), 16, 16));
    CHECK(atlas.PageCount() == 1);
}

TEST(UiRender_VectorImageAtlasRejectsDamagedSvgWithoutLeaks) {
    const usize before = LibraryHeapLiveBlocks();
    {
        AtlasBench bench;
        VectorImageAtlas atlas(bench.allocator, bench.renderer);
        // 거대한 수(유한하지 않은 크기)와 크기 0인 그림은 InvalidArgument이고 등록되지 않는다.
        const StringView rejected[] = {
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1e40\" height=\"1e40\"></svg>",
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"0\" height=\"0\"></svg>",
        };
        for (StringView text : rejected) {
            auto added = atlas.Register("Test/Rejected", Bytes(text));
            CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
        }

        CHECK(atlas.ImageCount() == 0);
        // 잘린 태그는 nanosvg가 관대하게 읽어 도형 없는 그림이 된다(UE도 같은 라이브러리다). 등록은
        // 되고 래스터는 비어 있다.
        constexpr StringView Truncated =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\"><rect x=\"0\" y";
        auto truncated = atlas.Register("Test/Truncated", Bytes(Truncated));
        REQUIRE(truncated);
        auto drawn = atlas.Resolve(truncated.Value(), 16, 16);
        REQUIRE(drawn);
        CHECK(AlphaAt(atlas, drawn.Value(), 8, 8) == 0);
    }

    // 실패한 파싱과 래스터도 nanosvg 메모리를 모두 놓는다.
    CHECK(LibraryHeapLiveBlocks() == before);
}

TEST(UiRender_VectorImageAtlasKeepsGradientAspect) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    // 그라데이션이 있는 그림은 비균등 배율에서 늘이지 않고 작은 배율로 가운데에 둔다(17.6절).
    constexpr StringView Gradient =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\">"
        "<defs><linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"#FFFFFF\"/>"
        "<stop offset=\"1\" stop-color=\"#FFFFFF\"/></linearGradient></defs>"
        "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"url(#g)\"/></svg>";
    auto gradient = atlas.Register("Test/Gradient", Bytes(Gradient));
    REQUIRE(gradient);
    auto wide = atlas.Resolve(gradient.Value(), 32, 16);
    REQUIRE(wide);
    // 16x16 그림이 32x16 칸 가운데(8..24)에 놓인다: 가장자리 열은 투명, 가운데 열은 불투명이다.
    CHECK(AlphaAt(atlas, wide.Value(), 2, 8) == 0 && AlphaAt(atlas, wide.Value(), 16, 8) == 255);
}

TEST(UiRender_VectorImageAtlasAllocatesThroughLibraryHeap) {
    const usize before = LibraryHeapLiveBlocks();
    {
        AtlasBench bench;
        VectorImageAtlas atlas(bench.allocator, bench.renderer);
        auto full = atlas.Register("Test/Full", Bytes(FullSquare));
        REQUIRE(full);
        // 파싱한 그림(shape·path·점)은 nanosvg가 malloc으로 잡으며 glue가 Rocks 힙으로 돌린다.
        CHECK(LibraryHeapLiveBlocks() > before);
        REQUIRE(atlas.Resolve(full.Value(), 16, 16));
    }

    // atlas가 사라지면 그림·래스터라이저가 모두 풀린다.
    CHECK(LibraryHeapLiveBlocks() == before);
}

// atlas 밖 래스터화(19.6절 창 아이콘): 비율을 지켜 가운데에 두고, 잘못된 입력은 거부한다.
TEST(UiRender_RasterizeVectorImageKeepsAspectAndRejectsBadInput) {
    SystemAllocator allocator;
    // 2:1 그림을 8×8로: 배율 4, 높이 4가 가운데(2–5줄)에 온다.
    constexpr StringView Wide =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" height=\"1\" viewBox=\"0 0 2 1\">"
        "<rect x=\"0\" y=\"0\" width=\"2\" height=\"1\" fill=\"#FFFFFF\"/></svg>";
    constexpr uint32 Side = 8;
    constexpr usize Rgba = 4;
    Array<uint8> pixels(allocator);
    REQUIRE(RasterizeVectorImage(allocator, Bytes(Wide), Side, pixels));
    REQUIRE(pixels.Size() == Side * Side * Rgba);
    const auto alpha = [&](uint32 x, uint32 y) noexcept {
        return pixels[(y * Side + x) * Rgba + 3];
    };
    CHECK(alpha(4, 0) == 0 && alpha(4, 7) == 0);
    CHECK(alpha(4, 3) == 255 && alpha(0, 4) == 255);
    CHECK(RasterizeVectorImage(allocator, {}, Side, pixels).Error() == ErrorCode::InvalidArgument);
    CHECK(RasterizeVectorImage(allocator, Bytes(Wide), 0, pixels).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(RasterizeVectorImage(allocator, Bytes(Wide), MaxVectorImagePixels + 1, pixels).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(RasterizeVectorImage(allocator, Bytes("<svg"), Side, pixels).Error() ==
          ErrorCode::InvalidArgument);
}

// 생성 이미지(25.2절): (키, 크기)마다 generator를 한 번 부르고, 원래 크기를 돌려주며, 잘못된 등록은
// 거부한다.
TEST(UiRender_VectorImageAtlasRasterizesGeneratedImages) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    int calls = 0;
    auto key = atlas.RegisterGenerated(
        "Test/Generated", {20, 10},
        VectorImageGenerator::CreateLambda([&](uint32 width, uint32 height,
                                               Span<uint8> rgba) noexcept {
            ++calls;
            // 왼쪽 위 화소만 불투명하다.
            if (width > 0 && height > 0 && rgba.Size() == static_cast<usize>(width) * height * 4) {
                rgba[3] = 255;
            }
        }));
    REQUIRE(key);
    CHECK(atlas.ImageSize(atlas.ImageCount() - 1) == Vec2(20, 10));
    auto first = atlas.Resolve(key.Value(), 8, 8);
    REQUIRE(first);
    auto again = atlas.Resolve(key.Value(), 8, 8);
    REQUIRE(again);
    CHECK(calls == 1 && AlphaAt(atlas, first.Value(), 0, 0) == 255);
    CHECK(AlphaAt(atlas, first.Value(), 1, 0) == 0);
    REQUIRE(atlas.Resolve(key.Value(), 16, 16));
    CHECK(calls == 2);
    // 같은 경로·빈 경로·크기 0·묶이지 않은 함수는 거부한다.
    const auto noop = [](uint32, uint32, Span<uint8>) noexcept {};
    CHECK(
        atlas.RegisterGenerated("Test/Generated", {1, 1}, VectorImageGenerator::CreateLambda(noop))
            .Error() == ErrorCode::AlreadyExists);
    CHECK(atlas.RegisterGenerated({}, {1, 1}, VectorImageGenerator::CreateLambda(noop)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(atlas.RegisterGenerated("Test/Zero", {0, 1}, VectorImageGenerator::CreateLambda(noop))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(atlas.RegisterGenerated("Test/Unbound", {1, 1}, VectorImageGenerator{}).Error() ==
          ErrorCode::InvalidArgument);
}

namespace {

// 거리장 페이지 index의 그림 영역 (x, y) 화소 거리다(x·y는 그림 영역 기준 — 음수면 spread 띠).
float FieldDistanceAt(const VectorImageAtlas& atlas, usize page, const ResolvedDistanceField& field,
                      int32 x, int32 y) noexcept {
    uint32 width = 0;
    uint32 height = 0;
    const Span<const uint8> pixels = atlas.PagePixels(page, width, height);
    const int32 left = static_cast<int32>(field.uv.min.x * static_cast<float>(width) + 0.5f) + x;
    const int32 top = static_cast<int32>(field.uv.min.y * static_cast<float>(height) + 0.5f) + y;
    const usize at = (static_cast<usize>(top) * width + static_cast<usize>(left)) * 2;
    const uint16 bits = static_cast<uint16>(pixels[at] | (pixels[at + 1] << 8));
    return Float16::FromBits(bits).ToFloat();
}

// 거리장을 만들지 않는 resolver다(기본 구현 Unsupported 확인).
class ColorOnlyVectorResolver final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32, uint32) noexcept override {
        return Result<ResolvedVectorImage>::Success({});
    }

    uint64 Revision() const noexcept override {
        return 0;
    }
};

} // namespace

TEST(UiRender_VectorImageAtlasBuildsDistanceFieldPages) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    auto full = atlas.Register("Test/Full", Bytes(FullSquare));
    REQUIRE(full);
    // 16×16 가득 찬 사각형, spread 4: 거리장은 24×24이고 uv는 가운데 16×16 그림 영역이다.
    constexpr uint32 spread = 4;
    auto field = atlas.ResolveDistanceField(full.Value(), 16, 16, spread);
    REQUIRE(field);
    CHECK(field.Value().width == 16 && field.Value().height == 16 &&
          field.Value().spreadPixels == spread);
    CHECK(atlas.RasterCount() == 1 && atlas.PageCount() == 1);
    auto desc = bench.renderer.DescribeTexture(field.Value().resource);
    REQUIRE(desc);
    CHECK(desc.Value().format == UiTextureFormat::R16Float);
    CHECK(desc.Value().usage == UiTextureUsage::Dynamic);
    CHECK(desc.Value().width == VectorAtlasPageSize);
    const float page = static_cast<float>(VectorAtlasPageSize);
    CHECK((field.Value().uv.max.x - field.Value().uv.min.x) * page == 16.0f);
    // 0·1 경계라 거리는 정확하다: 변은 화소 변(-0.5, 15.5)이고 안쪽 음수다.
    CHECK(FieldDistanceAt(atlas, 0, field.Value(), 0, 7) == -0.5f);
    CHECK(FieldDistanceAt(atlas, 0, field.Value(), 7, 7) == -7.5f);
    CHECK(FieldDistanceAt(atlas, 0, field.Value(), -1, 7) == 0.5f);
    CHECK(FieldDistanceAt(atlas, 0, field.Value(), 16, 7) == 0.5f);
    // spread 띠의 모서리는 꼭짓점까지의 거리다(half 정밀도 안).
    const float corner = FieldDistanceAt(atlas, 0, field.Value(), -4, -4);
    CHECK(math::Abs(corner - math::Sqrt(3.5f * 3.5f * 2.0f)) < 0.01f);
    // 같은 키·크기·spread는 다시 만들지 않고, spread가 다르면 새 자리다.
    auto again = atlas.ResolveDistanceField(full.Value(), 16, 16, spread);
    REQUIRE(again);
    CHECK(atlas.RasterCount() == 1 && again.Value().uv.min == field.Value().uv.min);
    auto wider = atlas.ResolveDistanceField(full.Value(), 16, 16, spread + 2);
    REQUIRE(wider);
    CHECK(atlas.RasterCount() == 2 && wider.Value().uv.min != field.Value().uv.min);
    CHECK(wider.Value().resource == field.Value().resource);
    // 색 래스터는 거리장 페이지에 섞이지 않는다.
    auto color = atlas.Resolve(full.Value(), 16, 16);
    REQUIRE(color);
    CHECK(color.Value().resource != field.Value().resource && atlas.PageCount() == 2);
    // 페이지 화소는 Upload가 올린다.
    REQUIRE(atlas.Upload());
    CHECK(bench.renderer.Statistics().textureUpdates == 2);
}

TEST(UiRender_VectorImageAtlasRejectsBadDistanceFieldInput) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    auto full = atlas.Register("Test/Full", Bytes(FullSquare));
    REQUIRE(full);
    CHECK(atlas.ResolveDistanceField(VectorImageKey::FromPath("Test/Missing"), 16, 16, 4).Error() ==
          ErrorCode::NotFound);
    CHECK(atlas.ResolveDistanceField(full.Value(), 0, 16, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(atlas.ResolveDistanceField(full.Value(), 16, 16, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(atlas.ResolveDistanceField(full.Value(), 16, 16, MaxGlassFieldSpreadPixels + 1).Error() ==
          ErrorCode::InvalidArgument);
    // 띠를 더한 변이 MaxVectorImagePixels를 넘으면 거부한다(GL ES 3.0 보장 텍스처 크기).
    CHECK(atlas.ResolveDistanceField(full.Value(), MaxVectorImagePixels - 7, 16, 4).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(atlas.PageCount() == 0 && atlas.RasterCount() == 0);
    // 거리장을 만들지 않는 resolver는 Unsupported다(기본 구현).
    ColorOnlyVectorResolver colorOnly;
    CHECK(colorOnly.ResolveDistanceField(full.Value(), 16, 16, 4).Error() ==
          ErrorCode::Unsupported);
}

TEST(UiRender_VectorImageAtlasFlushesDistanceFieldPagesSeparately) {
    AtlasBench bench;
    VectorImageAtlas atlas(bench.allocator, bench.renderer);
    auto full = atlas.Register("Test/Full", Bytes(FullSquare));
    REQUIRE(full);
    REQUIRE(atlas.Resolve(full.Value(), 16, 16));
    // 한 페이지에 하나만 드는 큰 거리장(900 + 2 · 4 + 여백)으로 거리장 페이지를 한도까지 채운다. 색
    // 페이지와 따로 세므로 한도까지는 비우지 않는다.
    constexpr uint32 large = 900;
    constexpr uint32 spread = 4;
    for (uint32 i = 0; i < MaxVectorAtlasPages; ++i) {
        REQUIRE(atlas.ResolveDistanceField(full.Value(), large + i, large, spread));
    }

    CHECK(atlas.PageCount() == MaxVectorAtlasPages + 1);
    REQUIRE(atlas.Upload());
    CHECK(!atlas.AdvanceFrame());
    // 거리장 페이지가 한도를 넘으면 색까지 모두 놓고 revision을 올린다.
    const uint64 revision = atlas.Revision();
    REQUIRE(atlas.ResolveDistanceField(full.Value(), large + MaxVectorAtlasPages, large, spread));
    REQUIRE(atlas.Upload());
    CHECK(atlas.AdvanceFrame());
    CHECK(atlas.PageCount() == 0 && atlas.Revision() == revision + 1);
    CHECK(bench.renderer.LiveTextures() == 0);
    // 비운 뒤 같은 키는 다시 만든다.
    const uint64 rasters = atlas.RasterCount();
    REQUIRE(atlas.ResolveDistanceField(full.Value(), large, large, spread));
    CHECK(atlas.RasterCount() == rasters + 1);
}

} // namespace rocks::ui
