#include "../Private/TextureHistogram.h"
#include "../Private/TextureSurfaceRenderer.h"
#include "../Private/TextureSurfaceSlots.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 창 없이 볼 수 있는 미리보기 계산의 시험이다(Docs/Design/TextureGraph.ko.md 7.3절): 분포, 출력
// 이름에서 표면의 자리 고르기, 도형에 입혀 그리기.
#if ROCKS_WITH_EDITOR_DATA

namespace texture_surface_preview_tests_file {

using namespace rocks;
using namespace rocks::editor;
using texturegraph::TextureGraphOutput;
using texturegraph::TextureImage;
using texturegraph::TextureOutputKind;

namespace {

constexpr uint32 SurfaceSize = 64;

struct SurfaceBench {
    bool Add(StringView name, TextureOutputKind kind = TextureOutputKind::Mask) noexcept {
        auto added = outputs.TryEmplaceBack(allocator);
        if (!added) {
            return false;
        }

        added.Value()->kind = kind;
        return added.Value()->name.TryAssign(name).IsOk();
    }

    TextureSurfaceSources Find() noexcept {
        auto found = FindTextureSurfaceSources(allocator, outputs.View());
        CHECK(found);
        return found ? found.Value() : TextureSurfaceSources{};
    }

    // maps를 입힌 도형이다. 실패하면 거짓이다.
    bool Draw(const TextureSurfaceView& view, const TextureSurfaceMaps& maps,
              TextureImage& out) noexcept {
        return DrawTextureSurface(allocator, nullptr, view, maps, SurfaceSize, SurfaceSize, out)
            .IsOk();
    }

    SystemAllocator allocator;
    Array<TextureGraphOutput> outputs{allocator};
};

bool IsAt(const TextureSurfaceSource& source, usize output, uint8 channel) noexcept {
    return source.output == output && source.channel == channel;
}

TextureSurfaceMaps MapsOf(TextureSurfaceSlot slot, const TextureImage& image) noexcept {
    TextureSurfaceMaps maps;
    maps.slots[static_cast<usize>(slot)] = {.image = &image, .channel = 0};
    return maps;
}

} // namespace

TEST(TextureHistogram_CountsValuesAndRange) {
    SystemAllocator allocator;
    TextureImage image(allocator);
    CHECK(MeasureTextureHistogram(image).texels == 0);
    REQUIRE(image.TryAllocate(4, 1));
    image.At(0, 0) = {0.0f, 0.5f, 1.0f, 1.0f};
    image.At(1, 0) = {-1.0f, 0.5f, 2.0f, 1.0f};
    image.At(2, 0) = {0.0f, 0.5f, 1.0f, 1.0f};
    image.At(3, 0) = {0.0f, 0.5f, 1.0f, 1.0f};
    const TextureHistogram histogram = MeasureTextureHistogram(image);
    CHECK(histogram.texels == 4);
    // 0–1 밖의 값은 끝 칸에 세고 범위는 자르지 않는다.
    CHECK(histogram.counts[0][0] == 4);
    CHECK(histogram.counts[1][TextureHistogramBins / 2] == 4);
    CHECK(histogram.counts[2][TextureHistogramBins - 1] == 4);
    CHECK(histogram.minimum == -1.0f && histogram.maximum == 2.0f);
}

TEST(TextureSurfaceSlots_FollowOutputNames) {
    SurfaceBench bench;
    REQUIRE(bench.Add("Brick_BaseColor", TextureOutputKind::Color) &&
            bench.Add("Anything", TextureOutputKind::NormalMap) && bench.Add("Brick_ORM") &&
            bench.Add("Emissive"));
    const TextureSurfaceSources sources = bench.Find();
    CHECK(IsAt(sources[TextureSurfaceSlot::BaseColor], 0, 0));
    CHECK(IsAt(sources[TextureSurfaceSlot::Normal], 1, 0));
    CHECK(IsAt(sources[TextureSurfaceSlot::AmbientOcclusion], 2, 0));
    CHECK(IsAt(sources[TextureSurfaceSlot::Roughness], 2, 1));
    CHECK(IsAt(sources[TextureSurfaceSlot::Metallic], 2, 2));
    CHECK(IsAt(sources[TextureSurfaceSlot::EmissiveColor], 3, 0));

    // 이름에서 알 수 없는 첫 출력이 색이다. 같은 자리는 앞의 것이 이긴다.
    SurfaceBench other;
    REQUIRE(other.Add("Rough_A") && other.Add("Roughness_B") && other.Add("Output"));
    const TextureSurfaceSources second = other.Find();
    CHECK(IsAt(second[TextureSurfaceSlot::Roughness], 0, 0));
    CHECK(second[TextureSurfaceSlot::BaseColor].IsSet());
    CHECK(!second[TextureSurfaceSlot::Normal].IsSet());

    CHECK(!SurfaceBench().Find()[TextureSurfaceSlot::BaseColor].IsSet());
}

TEST(TextureSurfaceRenderer_ShowsTheColorOnEveryShape) {
    SurfaceBench bench;
    TextureImage red(bench.allocator);
    REQUIRE(red.TrySetConstant({0.8f, 0.05f, 0.05f, 1.0f}));
    const TextureSurfaceMaps maps = MapsOf(TextureSurfaceSlot::BaseColor, red);
    for (const TextureSurfaceShape shape :
         {TextureSurfaceShape::Sphere, TextureSurfaceShape::Cube, TextureSurfaceShape::Cylinder,
          TextureSurfaceShape::Plane}) {
        TextureImage image(bench.allocator);
        REQUIRE(bench.Draw({.shape = shape}, maps, image));
        CHECK(image.Width() == SurfaceSize && image.Height() == SurfaceSize);
        const LinearColor center = image.At(SurfaceSize / 2, SurfaceSize / 2);
        CHECK(center.r > center.g * 1.5f && center.a == 1.0f);
        for (const LinearColor& texel : image.Texels()) {
            CHECK(math::IsFinite(texel.r) && texel.r >= 0.0f && texel.r <= 1.0f);
        }

        // 구석은 바탕이라 색이 없다.
        const LinearColor corner = image.At(0, 0);
        CHECK(corner.r < corner.g * 1.5f);
    }
}

TEST(TextureSurfaceRenderer_FollowsTheOtherMaps) {
    SurfaceBench bench;
    const auto center = [&](TextureSurfaceSlot slot, LinearColor value) noexcept {
        TextureImage map(bench.allocator);
        TextureImage image(bench.allocator);
        CHECK(map.TrySetConstant(value) && bench.Draw({}, MapsOf(slot, map), image));
        return image.IsEmpty() ? LinearColor() : image.At(SurfaceSize / 2, SurfaceSize / 2);
    };
    const LinearColor flat = center(TextureSurfaceSlot::Normal, {0.5f, 0.5f, 1.0f, 1.0f});
    const LinearColor plain =
        center(TextureSurfaceSlot::AmbientOcclusion, {1.0f, 1.0f, 1.0f, 1.0f});
    // 평평한 노멀 맵은 없는 것과 같다.
    CHECK(flat.Equals(plain, 0.01f));
    CHECK(center(TextureSurfaceSlot::Normal, {0.9f, 0.5f, 0.7f, 1.0f}) != flat);
    CHECK(center(TextureSurfaceSlot::AmbientOcclusion, {0.0f, 0.0f, 0.0f, 1.0f}).g < plain.g);
    CHECK(center(TextureSurfaceSlot::EmissiveColor, {0.0f, 1.0f, 0.0f, 1.0f}).g > plain.g);

    TextureImage image(bench.allocator);
    CHECK(DrawTextureSurface(bench.allocator, nullptr, {}, {}, 0, 4, image).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace texture_surface_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
