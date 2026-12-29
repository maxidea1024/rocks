// 지형 텍스처의 고친 사각형을 정점 범위로 바꾸는 함수의 시험이다(Docs/Design/VirtualTexture 8.3절).
#include "../Private/Rendering/TerrainTextureEdits.h"

#include <TestSupport/Test.h>

namespace rocks::test::terrain_texture_edits_tests_file {

namespace {

// 3칸짜리 subsection이 축마다 둘이다: 영역은 8 texel이고 정점은 0부터 6까지다.
constexpr int32 EditsQuads = 3;
constexpr int32 EditsTexture = 16;
constexpr int32 EditsArea = 8;

render::TerrainRenderDesc EditsDesc() noexcept {
    render::TerrainRenderDesc desc;
    desc.componentSizeQuads = EditsQuads * 2;
    desc.subsectionSizeQuads = EditsQuads;
    desc.numSubsections = 2;
    return desc;
}

// 영역의 첫 texel이 origin이고 bias가 texel의 경계인 값이다.
Vec4 EditsBias(int32 originX, int32 originY) noexcept {
    const float texel = 1.0f / static_cast<float>(EditsTexture);
    return Vec4(texel, texel, static_cast<float>(originX) * texel,
                static_cast<float>(originY) * texel);
}

TerrainTextureEdit EditsRect(uint32 mip, uint32 x, uint32 y, uint32 width, uint32 height) noexcept {
    return TerrainTextureEdit{IntVec2(EditsTexture, EditsTexture), mip, x, y, width, height};
}

bool EditsAre(const render::RenderTerrainVirtualTextureEdit& edits, IntVec2 min,
              IntVec2 max) noexcept {
    return edits.min == min && edits.max == max;
}

} // namespace

// heightmap의 bias는 texel의 경계이고 weightmap의 것은 가운데지만 같은 texel에서 시작한다.
TEST(TerrainTextureEdits_AreaTexel) {
    const IntVec2 sizes[] = {IntVec2(16, 32), IntVec2(8192, 4096), IntVec2(508, 1016)};
    for (const IntVec2 size : sizes) {
        for (int32 texel = 0; texel < size.x; texel += 7) {
            const float edge = static_cast<float>(texel) / static_cast<float>(size.x);
            const float middle = (static_cast<float>(texel) + 0.5f) / static_cast<float>(size.x);
            CHECK(TerrainAreaTexel(Vec4(0.0f, 0.0f, edge, 0.0f), size) == IntVec2(texel, 0));
            CHECK(TerrainAreaTexel(Vec4(0.0f, 0.0f, middle, 0.0f), size) == IntVec2(texel, 0));
        }
    }
}

// subsection 경계의 정점은 두 texel이 나눠 갖는다.
TEST(TerrainTextureEdits_SeamTexelsShareAVertex) {
    const render::TerrainRenderDesc desc = EditsDesc();
    const int32 vertices[EditsArea] = {0, 1, 2, 3, 3, 4, 5, 6};
    for (uint32 texel = 0; texel < static_cast<uint32>(EditsArea); ++texel) {
        render::RenderTerrainVirtualTextureEdit edits;
        AddTerrainTextureEdit(desc, EditsBias(0, 0), EditsRect(0, texel, 7 - texel, 1, 1), true,
                              edits);
        const IntVec2 vertex(vertices[texel], vertices[7 - texel]);
        CHECK(EditsAre(edits, vertex, vertex) && edits.movesSurface);
    }
}

// 영역 밖은 버리고, 걸친 사각형은 영역 안의 몫만 남긴다.
TEST(TerrainTextureEdits_ClipsToTheArea) {
    const render::TerrainRenderDesc desc = EditsDesc();
    const Vec4 bias = EditsBias(EditsArea, 0);
    CHECK(!TerrainAreaReads(desc, bias, EditsRect(0, 0, 0, 8, 8)));
    CHECK(TerrainAreaReads(desc, bias, EditsRect(0, 7, 7, 2, 2)));
    CHECK(!TerrainAreaReads(desc, bias, EditsRect(0, 8, 8, 8, 8)));
    render::RenderTerrainVirtualTextureEdit edits;
    AddTerrainTextureEdit(desc, bias, EditsRect(0, 0, 0, 8, 8), true, edits);
    CHECK(edits.IsEmpty() && !edits.movesSurface);
    AddTerrainTextureEdit(desc, bias, EditsRect(0, 6, 5, 4, 11), true, edits);
    CHECK(EditsAre(edits, IntVec2(0, 4), IntVec2(1, 6)));
}

// 낮은 mip의 texel이 모은 정점에서만 왔으면 넓히지 않고, 그 밖의 texel은 그것이 덮는 정점까지
// 넓힌다.
TEST(TerrainTextureEdits_LowerMips) {
    const render::TerrainRenderDesc desc = EditsDesc();
    const Vec4 bias = EditsBias(0, 0);
    render::RenderTerrainVirtualTextureEdit edits;
    AddTerrainTextureEdit(desc, bias, EditsRect(0, 4, 0, 2, 1), true, edits);
    CHECK(EditsAre(edits, IntVec2(3, 0), IntVec2(4, 0)));
    // 정점 3은 texel 3에도 있어서 mip 1의 texel 1도 이 편집의 것이다.
    AddTerrainTextureEdit(desc, bias, EditsRect(1, 1, 0, 2, 1), true, edits);
    AddTerrainTextureEdit(desc, bias, EditsRect(2, 0, 0, 2, 1), true, edits);
    AddTerrainTextureEdit(desc, bias, EditsRect(3, 0, 0, 1, 1), true, edits);
    CHECK(EditsAre(edits, IntVec2(3, 0), IntVec2(4, 0)));
    AddTerrainTextureEdit(desc, bias, EditsRect(1, 3, 0, 1, 1), true, edits);
    CHECK(EditsAre(edits, IntVec2(3, 0), IntVec2(6, 1)));

    // 낮은 mip만 고쳐도 그 자리는 그린다.
    render::RenderTerrainVirtualTextureEdit lower;
    AddTerrainTextureEdit(desc, bias, EditsRect(1, 0, 2, 1, 1), true, lower);
    CHECK(EditsAre(lower, IntVec2(0, 3), IntVec2(1, 4)));
}

// 모은 것은 합친 사각형 하나이고, 높이가 하나라도 있으면 표면이 움직인 것이다.
TEST(TerrainTextureEdits_JoinsEdits) {
    const render::TerrainRenderDesc desc = EditsDesc();
    const Vec4 bias = EditsBias(0, 0);
    render::RenderTerrainVirtualTextureEdit edits;
    AddTerrainTextureEdit(desc, bias, EditsRect(0, 1, 6, 1, 1), false, edits);
    CHECK(!edits.movesSurface);
    AddTerrainTextureEdit(desc, bias, EditsRect(0, 7, 2, 1, 1), false, edits);
    CHECK(EditsAre(edits, IntVec2(1, 2), IntVec2(6, 5)) && !edits.movesSurface);
    // 모은 자리 안에 있는 낮은 mip의 높이도 표면을 움직인다.
    AddTerrainTextureEdit(desc, bias, EditsRect(1, 1, 1, 1, 1), true, edits);
    CHECK(EditsAre(edits, IntVec2(1, 2), IntVec2(6, 5)) && edits.movesSurface);
    AddTerrainTextureEdit(desc, bias, EditsRect(0, 1, 6, 1, 1), false, edits);
    CHECK(edits.movesSurface);

    // 비운 값에 남은 표시는 다음 편집에 이어지지 않는다.
    render::RenderTerrainVirtualTextureEdit stale;
    stale.movesSurface = true;
    AddTerrainTextureEdit(desc, bias, EditsRect(0, 0, 0, 1, 1), false, stale);
    CHECK(!stale.movesSurface && EditsAre(stale, IntVec2(0, 0), IntVec2(0, 0)));
}

} // namespace rocks::test::terrain_texture_edits_tests_file
