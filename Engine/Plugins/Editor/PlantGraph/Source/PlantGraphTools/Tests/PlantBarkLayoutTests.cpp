// 나무껍질 시트의 자리와 줄기에 거는 시험이다(Docs/Design/Foliage 20.9절 "시트의 자리").
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Surface/PlantBarkLayout.h>

namespace rocks::test::plant_bark_layout_file {

namespace {

using namespace plant_body;

constexpr AssetId LayerBark{Guid{1, 1}};
constexpr AssetId SheetBark{Guid{1, 2}};

// 그림 하나가 든 띠를 더한다.
PlantBarkStrip& AddStrip(PlantBarkSheetSettings& settings, float width, float padding) noexcept {
    PlantBarkStrip strip(TestAllocator());
    strip.width = width;
    strip.padding = padding;
    CHECK(strip.textures.TryPushBack(PlantBarkTexture(TestAllocator())));
    CHECK(settings.strips.TryPushBack(Move(strip)));
    return settings.strips.Last();
}

bool Fails(const PlantBarkSheetSettings& settings, Span<const PlantImageSize> sizes,
           PlantBarkFault fault, uint32 strip) noexcept {
    Array<PlantBarkArea> areas(TestAllocator());
    PlantBarkProblem problem;
    auto placed = PlacePlantBark(settings, sizes, areas, problem);
    return !placed && placed.Error() == ErrorCode::InvalidArgument && problem.fault == fault &&
           problem.strip == strip;
}

} // namespace

TEST(PlantBarkLayout_PlacesStripsSideBySide) {
    PlantBarkSheetSettings settings(TestAllocator());
    (void)AddStrip(settings, 1.0f, 0.1f);
    (void)AddStrip(settings, 0.5f, 0.0f);
    (void)AddStrip(settings, 1.0f, 0.25f);
    // 너비는 시트의 1/4, 1/4, 1/8이다.
    const PlantImageSize sizes[] = {{256, 1024}, {300, 600}, {64, 512}};
    Array<PlantBarkArea> areas(TestAllocator());
    PlantBarkProblem problem;
    REQUIRE(PlacePlantBark(settings, sizes, areas, problem));
    REQUIRE(areas.Size() == 3 && problem.fault == PlantBarkFault::None);
    CHECK(areas[0].left == 0 && areas[0].right == 256);
    CHECK(areas[0].innerLeft == 26 && areas[0].innerRight == 230);
    CHECK(areas[1].left == 256 && areas[1].right == 512);
    CHECK(areas[1].innerLeft == 256 && areas[1].innerRight == 512);
    CHECK(areas[2].left == 512 && areas[2].right == 640);
    CHECK(areas[2].innerLeft == 544 && areas[2].innerRight == 608);
    const Interval<float> range = areas[1].RangeIn(1024);
    CHECK(range.min == 0.25f && range.max == 0.5f);
}

TEST(PlantBarkLayout_ThirdsFillTheSheet) {
    PlantBarkSheetSettings settings(TestAllocator());
    const PlantImageSize square{512, 512};
    const PlantImageSize sizes[] = {square, square, square, square};
    for (uint32 strip = 0; strip < 3; ++strip) {
        (void)AddStrip(settings, 1.0f / 3.0f, 0.1f);
    }

    Array<PlantBarkArea> areas(TestAllocator());
    PlantBarkProblem problem;
    REQUIRE(PlacePlantBark(settings, sizes, areas, problem));
    CHECK(areas[0].right == 341 && areas[1].right == 683 && areas[2].right == 1024);
    (void)AddStrip(settings, 0.01f, 0.0f);
    CHECK(Fails(settings, sizes, PlantBarkFault::TooWide, 3));
}

TEST(PlantBarkLayout_RefusesStripsThatCannotShow) {
    PlantBarkSheetSettings settings(TestAllocator());
    const PlantImageSize sizes[] = {{512, 512}};
    PlantBarkStrip& strip = AddStrip(settings, 0.001f, 0.0f);
    REQUIRE(PixelsOf(settings.resolution) == 1024);
    Array<PlantBarkArea> areas(TestAllocator());
    PlantBarkProblem problem;
    // 한 픽셀에는 하나만 든다.
    CHECK(PlacePlantBark(settings, sizes, areas, problem));
    strip.tilesAround = 2;
    CHECK(Fails(settings, sizes, PlantBarkFault::TooNarrow, 0));
    const PlantImageSize wide[] = {{16384, 1}};
    strip.width = 100.0f;
    CHECK(Fails(settings, wide, PlantBarkFault::TooWide, 0));
}

TEST(PlantBarkLayout_ChecksTheSettings) {
    PlantBarkSheetSettings settings(TestAllocator());
    CHECK(CheckPlantBark(settings).fault == PlantBarkFault::NoStrips);
    (void)AddStrip(settings, 1.0f, 0.1f);
    PlantBarkStrip& strip = AddStrip(settings, 1.0f, 0.1f);
    CHECK(CheckPlantBark(settings).fault == PlantBarkFault::None);
    REQUIRE(strip.textures.TryPushBack(PlantBarkTexture(TestAllocator())));
    CHECK(CheckPlantBark(settings).fault == PlantBarkFault::RepeatedChannel &&
          CheckPlantBark(settings).strip == 1);
    strip.textures[0].channel = PlantBarkChannel::Custom;
    CHECK(CheckPlantBark(settings).fault == PlantBarkFault::UnnamedChannel);
    strip.textures[1].channel = PlantBarkChannel::Custom;
    REQUIRE(strip.textures[0].customName.TryAssign("Moss") &&
            strip.textures[1].customName.TryAssign("Snow"));
    CHECK(CheckPlantBark(settings).fault == PlantBarkFault::None);
    REQUIRE(strip.textures[1].customName.TryAssign("Moss"));
    CHECK(CheckPlantBark(settings).fault == PlantBarkFault::RepeatedChannel);
    strip.textures.Clear();
    CHECK(CheckPlantBark(settings).fault == PlantBarkFault::EmptyStrip);
}

TEST(PlantBarkSheet_StripsGiveMaterialAndUv) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 2);
    KeepSectionsWhole(skeleton);
    PlantMeshBuilderSettings settings = PlainSettings();
    settings.details.addEndCaps = false;
    PlantMaterialLayer& layer = settings.materials.layers[0];
    REQUIRE(layer.material.TryAssign(LayerBark, StringView()));
    layer.uRange = Interval<float>(0.4f, 0.6f);
    layer.vScale = 2.0f;
    PlantBody plain(TestAllocator());
    layer.uRange = Interval<float>(0.0f, 1.0f);
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, plain));
    layer.uRange = Interval<float>(0.4f, 0.6f);
    layer.usesBarkSheet = true;

    PlantBarkSheet sheet(TestAllocator());
    REQUIRE(sheet.material.TryAssign(SheetBark, StringView()));
    PlantBody body(TestAllocator());
    // 띠가 없으면 항목의 머티리얼을 통째로 쓴다.
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, body, {}, {.sheet = &sheet}));
    CHECK(IsSameMesh(plain.mesh, body.mesh));
    CHECK(body.materials.Size() == 1 && body.materials[0].asset == LayerBark);

    REQUIRE(sheet.slices.TryPushBack(
        PlantBarkSlice{.uRange = Interval<float>(0.25f, 0.75f), .vPerTurn = 3.0f, .heights = {}}));
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, body, {}, {.sheet = &sheet}));
    CHECK(body.materials.Size() == 1 && body.materials[0].asset == SheetBark);
    REQUIRE(body.mesh.vertices.Size() == plain.mesh.vertices.Size());
    for (usize at = 0; at < body.mesh.vertices.Size(); ++at) {
        const PlantTrunkVertex& before = plain.mesh.vertices[at];
        const PlantTrunkVertex& after = body.mesh.vertices[at];
        CHECK(before.position == after.position);
        CHECK(math::IsNearlyEqual(after.uvs[0].x, 0.25f + before.uvs[0].x * 0.5f, 1.0e-6f));
        CHECK(math::IsNearlyEqual(after.uvs[0].y, before.uvs[0].y * 3.0f, 1.0e-4f));
    }

    REQUIRE(sheet.material.TryAssign(AssetId{}, StringView()));
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, body, {}, {.sheet = &sheet}));
    CHECK(body.materials.Size() == 1 && body.materials[0].asset == LayerBark);
}

// 시트의 높이는 그 띠에 보이는 무늬와 같은 자리에서 읽는다. 옆 띠와 섞이지 않는다.
TEST(PlantBarkSheet_HeightsComeFromTheStripOfTheBranch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3);
    const uint32 points[] = {1, AddPoint(skeleton, Vec3(100.0f, 0.0f, 100.0f), 1.0f, 200.0f)};
    AddBranch(skeleton, 2, 1, 1, 2, points);
    KeepSectionsWhole(skeleton);
    auto heights = SharedPtr<PlantHeightMap>::TryMake(TestAllocator(), TestAllocator());
    Array<float> texels(TestAllocator());
    for (uint32 at = 0; at < 64; ++at) {
        REQUIRE(texels.TryPushBack(static_cast<float>(at * 7 % 13) * 0.1f));
    }

    REQUIRE(heights && heights.Value()->Fill(8, 8, Move(texels)));
    // 그림을 통째로 두른 것과 견준다.
    PlantMeshBuilderSettings settings = PlainSettings();
    PlantMaterialLayer& layer = settings.materials.layers[0];
    layer.vScale = 1.5f;
    settings.displacement.uvScale = Vec2(2.0f, 4.0f);
    PlantBody expected(TestAllocator());
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, expected, {},
                           {.heights = heights.Value().Get()}));

    PlantBarkSheet sheet(TestAllocator());
    REQUIRE(sheet.slices.TryPushBack(
        PlantBarkSlice{.uRange = Interval<float>(0.3f, 0.35f),
                       .vPerTurn = 1.5f,
                       .tilesAround = 2.0f,
                       .tilesAlong = 4.0f,
                       .heights = SharedPtr<const PlantHeightMap>(heights.Value())}));
    layer.vScale = 1.0f;
    layer.usesBarkSheet = true;
    settings.displacement.source = PlantDisplacementSource::BarkSheet;
    // 시트에서는 쓰지 않는다.
    settings.displacement.uvScale = Vec2(9.0f, 9.0f);
    PlantBody body(TestAllocator());
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, body, {}, {.sheet = &sheet}));
    REQUIRE(body.mesh.vertices.Size() == expected.mesh.vertices.Size());
    for (usize at = 0; at < body.mesh.vertices.Size(); ++at) {
        const Vec3 moved = body.mesh.vertices[at].position - expected.mesh.vertices[at].position;
        CHECK(moved.Length() < 1.0e-4f);
    }

    // 높이가 없는 띠는 밀지 않는다.
    settings.displacement.midpoint = -5.0f;
    sheet.slices[0].heights = {};
    PlantBody flat(TestAllocator());
    PlantBody plain(TestAllocator());
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, flat, {}, {.sheet = &sheet}));
    settings.displacement.strength = 0.0f;
    REQUIRE(BuildPlantBody(settings, skeleton, nullptr, plain, {}, {.sheet = &sheet}));
    CHECK(IsSameMesh(flat.mesh, plain.mesh));
}

} // namespace rocks::test::plant_bark_layout_file
