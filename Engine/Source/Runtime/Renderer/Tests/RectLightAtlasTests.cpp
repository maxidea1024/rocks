#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RectLightAtlas.h>
#include <TestSupport/Test.h>

// RS9e2c rect light atlas CPU 배치 시험이다(Docs/Design/Renderer 32.14.5절 — UE
// RectLightTextureManager 규칙).
using namespace rocks;

namespace rect_light_atlas_tests_file {

namespace {

render::RectLightAtlasSource Source(uint32 slot, uint32 width, uint32 height,
                                    uint64 contentRevision = 0) noexcept {
    render::RectLightAtlasSource source;
    source.texture = render::RenderTextureRef{SlotHandle{slot, 1}};
    source.width = width;
    source.height = height;
    source.mips = 1;
    source.contentRevision = contentRevision;
    return source;
}

} // namespace

TEST(RectLightAtlas_SlotResolution) {
    // 비 4 → 짧은 쪽을 비 2가 되게 늘린다(UE GetSourceResolution).
    CHECK(render::RectLightAtlasSourceResolution(Source(1, 256, 64)) == IntVec2(256, 128));
    CHECK(render::RectLightAtlasSourceResolution(Source(1, 64, 256)) == IntVec2(128, 256));
    render::RectLightAtlasSource half = Source(1, 256, 256);
    half.scaleOffset[0] = 0.5f;
    CHECK(render::RectLightAtlasSourceResolution(half) == IntVec2(128, 256));
    // 최대 mip = floor(log2(min)) − 1, 그 배수로 올린다(UE AlignSlotResolution).
    CHECK(render::RectLightAtlasSlotMaxMip(IntVec2(256, 128)) == 6);
    CHECK(render::RectLightAtlasSlotMaxMip(IntVec2(1, 1)) == 0);
    CHECK(render::RectLightAtlasAlignSlot(IntVec2(100, 60)) == IntVec2(112, 64));
    CHECK(render::RectLightAtlasAlignSlot(IntVec2(256, 128)) == IntVec2(256, 128));
}

TEST(RectLightAtlas_SourcesShareSlots) {
    SystemAllocator allocator;
    Array<render::RectLightAtlasSource> sources(allocator);
    CHECK(render::AddRectLightAtlasSource(sources, Source(1, 64, 64)).Value() == 0);
    CHECK(render::AddRectLightAtlasSource(sources, Source(2, 64, 64)).Value() == 1);
    CHECK(render::AddRectLightAtlasSource(sources, Source(1, 64, 64)).Value() == 0);
    render::RectLightAtlasSource offset = Source(1, 64, 64);
    offset.scaleOffset[2] = 0.25f;
    CHECK(render::AddRectLightAtlasSource(sources, offset).Value() == 2);
    CHECK(sources.Size() == 3);
    // 내용의 번호가 달라도 슬롯은 하나고, 새 번호가 남는다.
    CHECK(render::AddRectLightAtlasSource(sources, Source(2, 64, 64, 7)).Value() == 1);
    CHECK(render::AddRectLightAtlasSource(sources, Source(2, 64, 64, 5)).Value() == 1);
    CHECK(sources.Size() == 3 && sources[1].contentRevision == 7);
}

TEST(RectLightAtlas_LayoutAndMipBias) {
    SystemAllocator allocator;
    const render::RectLightAtlasSource sources[] = {Source(1, 128, 128), Source(2, 256, 256)};
    render::RectLightAtlasLayout layout(allocator);
    REQUIRE(
        render::BuildRectLightAtlasLayout(sources, render::RectLightAtlasMaxResolution, layout));
    // 높이 내림차순: 256² 다음 128² — 256에는 한 줄에 못 들어가 512다.
    CHECK(layout.resolution == 512 && layout.mipCount == 9 && layout.mipBias == 0);
    REQUIRE(layout.slots.Size() == 2);
    CHECK(layout.slots[1].origin == IntVec2(0, 0) && layout.slots[1].size == IntVec2(256, 256));
    CHECK(layout.slots[0].origin == IntVec2(256, 0) && layout.slots[0].size == IntVec2(128, 128));
    CHECK(layout.slots[1].maxMip == 7 && layout.slots[0].maxMip == 6);
    const render::RectLightAtlasSlotUv uv = render::RectLightAtlasSlotUvOf(layout, 0);
    CHECK(uv.uvOffset[0] == 0.5f && uv.uvOffset[1] == 0.0f && uv.uvScale[0] == 0.25f &&
          uv.uvScale[1] == 0.25f && uv.maxMip == 6.0f);
    CHECK(render::RectLightAtlasSlotUvOf(layout, 5).maxMip == render::RectLightAtlasInvalidMip);

    // 한 변 상한 256이면 mip bias 1(모든 슬롯 ½)로 들어간다.
    render::RectLightAtlasLayout biased(allocator);
    const render::RectLightAtlasSource big[] = {Source(1, 256, 256), Source(2, 256, 256)};
    REQUIRE(render::BuildRectLightAtlasLayout(big, 256, biased));
    CHECK(biased.resolution == 256 && biased.mipBias == 1);
    CHECK(biased.slots[0].size == IntVec2(128, 128) && biased.slots[1].origin == IntVec2(128, 0));

    // 같은 입력은 같은 배치, 원천이 바뀌면 다르다. 빈 목록은 한 변 0이다.
    render::RectLightAtlasLayout again(allocator);
    REQUIRE(render::BuildRectLightAtlasLayout(sources, render::RectLightAtlasMaxResolution, again));
    CHECK(render::SameRectLightAtlasLayout(layout, again));
    CHECK(!render::SameRectLightAtlasLayout(layout, biased));
    // 배치가 같아도 내용(render target)이 바뀌면 다시 채운다.
    const render::RectLightAtlasSource written[] = {Source(1, 128, 128), Source(2, 256, 256, 1)};
    REQUIRE(render::BuildRectLightAtlasLayout(written, render::RectLightAtlasMaxResolution, again));
    CHECK(again.slots[1].origin == layout.slots[1].origin);
    CHECK(!render::SameRectLightAtlasLayout(layout, again));
    render::RectLightAtlasLayout empty(allocator);
    REQUIRE(render::BuildRectLightAtlasLayout(Span<const render::RectLightAtlasSource>(),
                                              render::RectLightAtlasMaxResolution, empty));
    CHECK(empty.resolution == 0 && empty.slots.IsEmpty());
}

} // namespace rect_light_atlas_tests_file
