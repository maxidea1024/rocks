// 단면과 변위를 거는 노드의 시험이다(Docs/Design/Foliage 20.9절 "노드").
#include "PlantBodyTestSupport.h"
#include "PlantNodeTestSupport.h"

#include <PlantGraph/Body/PlantDisplacementSettings.generated.h>
#include <PlantGraph/Body/PlantProfileDetailSettings.generated.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <PlantGraph/Nodes/PlantProfileNodeSettings.generated.h>
#include <PlantGraphTools/Export/PlantBarkSheetNodes.h>

namespace rocks::test::plant_surface_nodes_file {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// 번호가 곧 값인 그림과 단면을 준다. 그림은 한 칸이고 높이가 번호다.
class NumberedSurfaces final : public PlantSurfaceSource {
public:
    Result<SharedPtr<const PlantHeightMap>>
    FindHeights(const SoftObjectRef<Texture2D>& texture) noexcept override {
        using Out = Result<SharedPtr<const PlantHeightMap>>;
        ++heightFinds;
        if (failure != ErrorCode::None) {
            return Out::Failure(failure);
        }

        auto made = SharedPtr<PlantHeightMap>::TryMake(allocator, allocator);
        Array<float> values(allocator);
        CHECK(values.TryPushBack(static_cast<float>(texture.asset.value.low) + extraHeight));
        CHECK(made && made.Value()->Fill(1, 1, Move(values), isSrgb));
        return Out::Success(SharedPtr<const PlantHeightMap>(Move(made.Value())));
    }

    // 번호가 가로이고 세로는 64다.
    Result<PlantImageSize> FindSize(const SoftObjectRef<Texture2D>& texture) noexcept override {
        return failure != ErrorCode::None
                   ? Result<PlantImageSize>::Failure(failure)
                   : Result<PlantImageSize>::Success(
                         {.width = static_cast<uint32>(texture.asset.value.low), .height = 64});
    }

    Result<SharedPtr<const PlantProfileShape>>
    FindProfile(const SoftObjectRef<PlantProfile>& profile) noexcept override {
        using Out = Result<SharedPtr<const PlantProfileShape>>;
        if (failure != ErrorCode::None) {
            return Out::Failure(failure);
        }

        auto made = SharedPtr<PlantProfileShape>::TryMake(allocator, allocator);
        Array<float> radii(allocator);
        CHECK(radii.TryResize(4));
        for (float& radius : radii) {
            radius = static_cast<float>(profile.asset.value.low);
        }

        CHECK(made && made.Value()->Fill(Move(radii)));
        return Out::Success(SharedPtr<const PlantProfileShape>(Move(made.Value())));
    }

    Allocator& allocator = plant_skeleton::TestAllocator();
    ErrorCode failure = ErrorCode::None;
    float extraHeight = 0.0f;
    bool isSrgb = false;
    uint32 heightFinds = 0;
};

// 몇 해 자란 식물에 Mesh Builder를 이은 문서다.
struct SurfaceBench {
    explicit SurfaceBench(PlantToolsEnv& env)
        : document(env), runner(env.allocator), output(env.allocator) {
        document.surfaces = &surfaces;
        const Guid grower = document.Add("Plant.Grower");
        SetPlantSettings<PlantGrowerNodeSettings>(
            document, grower,
            [](PlantGrowerNodeSettings& settings) noexcept { settings.grower.growthCycles = 4; });
        builder = document.AddAfter(grower, "Plant.MeshBuilder");
    }

    template <class Settings, class Fill>
    Guid AddLayer(StringView type, StringView pin, Fill&& fill) noexcept {
        const Guid node = document.Add(type);
        SetPlantSettings<Settings>(document, node, fill);
        document.Connect(node, "Out", builder, pin);
        return node;
    }

    PlantValue Built() noexcept {
        const CancelToken cancel;
        const bool isBuilt = document.Build(builder).IsOk() &&
                             runner.Run(document.plan, cancel, output, nullptr).IsOk() &&
                             output.values.Size() == 1 && output.values[0].Is(PlantPinType::Mesh);
        CHECK(isBuilt);
        return isBuilt ? output.values[0] : PlantValue();
    }

    NumberedSurfaces surfaces;
    PlantTestDocument document;
    PlantGraphRunner runner;
    PlantGraphRunner::Output output;
    Guid builder;
};

template <uint64 Number>
void PushBark(PlantDisplacementSettings& settings) noexcept {
    CHECK(settings.texture.TryAssign(AssetId{Guid{0x48454947, Number}}, StringView()));
    settings.lastGeneration = 3;
}

void PickProfile(PlantProfileNodeSettings& settings) noexcept {
    CHECK(settings.profile.TryAssign(AssetId{Guid{0x50524f46, 2}}, StringView()));
}

} // namespace

TEST(PlantSurfaceNodes_DisplacementNodeEqualsOwnSettings) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SurfaceBench plain(env);
    SurfaceBench inside(env);
    SurfaceBench outside(env);
    SetPlantSettings<PlantMeshBuilderSettings>(
        inside.document, inside.builder,
        [](PlantMeshBuilderSettings& settings) noexcept { PushBark<2>(settings.displacement); });
    // 이은 것이 이긴다. 노드에 적은 그림은 읽지도 않는다.
    SetPlantSettings<PlantMeshBuilderSettings>(
        outside.document, outside.builder,
        [](PlantMeshBuilderSettings& settings) noexcept { PushBark<9>(settings.displacement); });
    (void)outside.AddLayer<PlantDisplacementSettings>("Plant.Displacement", "Displacement",
                                                      PushBark<2>);
    const PlantValue bare = plain.Built();
    const PlantValue left = inside.Built();
    const PlantValue right = outside.Built();
    REQUIRE(!bare.IsEmpty() && !left.IsEmpty() && !right.IsEmpty());
    CHECK(plant_body::IsSameMesh(left.Body().mesh, right.Body().mesh));
    CHECK(!plant_body::IsSameMesh(left.Body().mesh, bare.Body().mesh));
    CHECK(plain.surfaces.heightFinds == 0 && outside.surfaces.heightFinds == 1);
}

TEST(PlantSurfaceNodes_ProfileShapesTheTrunk) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SurfaceBench bench(env);
    const PlantValue plain = bench.Built();
    (void)bench.AddLayer<PlantProfileNodeSettings>("Plant.PlantProfile", "Profile", PickProfile);
    const PlantValue shaped = bench.Built();
    (void)bench.AddLayer<PlantProfileDetailSettings>(
        "Plant.ProfileDetails", "ProfileDetails",
        [](PlantProfileDetailSettings& settings) noexcept { settings.scale = 0.5f; });
    const PlantValue halved = bench.Built();
    REQUIRE(!plain.IsEmpty() && !shaped.IsEmpty() && !halved.IsEmpty());
    CHECK(!plant_body::IsSameMesh(plain.Body().mesh, shaped.Body().mesh));
    // 반지름의 배수가 모두 2이고 반으로 걸었으므로 둥근 줄기와 같다.
    REQUIRE(plain.Body().mesh.vertices.Size() == halved.Body().mesh.vertices.Size());
    for (usize at = 0; at < plain.Body().mesh.vertices.Size(); ++at) {
        const Vec3 moved =
            plain.Body().mesh.vertices[at].position - halved.Body().mesh.vertices[at].position;
        CHECK(moved.Length() < 1.0e-3f);
    }
}

TEST(PlantSurfaceNodes_RebuildWhenTheTextureChanges) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SurfaceBench bench(env);
    (void)bench.AddLayer<PlantDisplacementSettings>("Plant.Displacement", "Displacement",
                                                    PushBark<1>);
    const PlantValue before = bench.Built();
    (void)bench.Built();
    CHECK(bench.output.computedSteps == 0);
    bench.surfaces.extraHeight = 1.0f;
    const PlantValue after = bench.Built();
    CHECK(bench.output.computedSteps == 2);
    REQUIRE(!before.IsEmpty() && !after.IsEmpty());
    CHECK(!plant_body::IsSameMesh(before.Body().mesh, after.Body().mesh));
}

TEST(PlantSurfaceNodes_TellWhatIsWrong) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    {
        SurfaceBench bench(env);
        const Guid empty = bench.document.Add("Plant.PlantProfile");
        bench.document.Connect(empty, "Out", bench.builder, "Profile");
        CHECK(bench.document.FailsWith(bench.builder, PlantGraphProblemKind::BadSurface, empty));
    }

    SurfaceBench bench(env);
    SetPlantSettings<PlantMeshBuilderSettings>(
        bench.document, bench.builder,
        [](PlantMeshBuilderSettings& settings) noexcept { PushBark<1>(settings.displacement); });
    bench.surfaces.failure = ErrorCode::NotFound;
    CHECK(
        bench.document.FailsWith(bench.builder, PlantGraphProblemKind::BadSurface, bench.builder));
    CHECK(bench.document.problems.Size() == 1 &&
          bench.document.problems[0].error == ErrorCode::NotFound);
    bench.document.surfaces = nullptr;
    CHECK(
        bench.document.FailsWith(bench.builder, PlantGraphProblemKind::BadSurface, bench.builder));

    bench.document.surfaces = &bench.surfaces;
    bench.surfaces.failure = ErrorCode::None;
    bench.surfaces.isSrgb = true;
    CHECK(!bench.Built().IsEmpty());
    REQUIRE(bench.output.problems.Size() == 1);
    CHECK(bench.output.problems[0].kind == PlantGraphProblemKind::SrgbHeights &&
          bench.output.problems[0].node == bench.builder && bench.output.problems[0].IsWarning());
}

namespace {

// 띠에 폭이 width인 그림을 더한다.
void AddBark(PlantBarkStrip& strip, PlantBarkChannel channel, uint64 width) noexcept {
    PlantBarkTexture texture(strip.textures.GetAllocator());
    texture.channel = channel;
    CHECK(texture.texture.TryAssign(AssetId{Guid{0x4241524b, width}}, StringView()));
    CHECK(strip.textures.TryPushBack(Move(texture)));
}

void OneStrip(PlantBarkSheetSettings& settings) noexcept {
    PlantBarkStrip strip(settings.strips.GetAllocator());
    AddBark(strip, PlantBarkChannel::BaseColor, 32);
    AddBark(strip, PlantBarkChannel::Displacement, 32);
    strip.tilesAround = 3;
    CHECK(settings.strips.TryPushBack(Move(strip)));
}

void UseSheet(PlantMeshBuilderSettings& settings) noexcept {
    settings.materials.layers[0].usesBarkSheet = true;
    settings.displacement.source = PlantDisplacementSource::BarkSheet;
}

} // namespace

TEST(PlantSurfaceNodes_BarkSheetReachesTheMesh) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SurfaceBench bench(env);
    const PlantValue plain = bench.Built();
    SetPlantSettings<PlantMeshBuilderSettings>(bench.document, bench.builder, UseSheet);
    const PlantValue unconnected = bench.Built();
    REQUIRE(!plain.IsEmpty() && !unconnected.IsEmpty());
    CHECK(plant_body::IsSameMesh(plain.Body().mesh, unconnected.Body().mesh));
    REQUIRE(bench.output.problems.Size() == 1);
    CHECK(bench.output.problems[0].kind == PlantGraphProblemKind::MissingBarkSheet &&
          bench.output.problems[0].IsWarning());

    const Guid sheet =
        bench.AddLayer<PlantBarkSheetSettings>("Plant.BarkSheet", "BarkSheet", OneStrip);
    const PlantValue built = bench.Built();
    REQUIRE(!built.IsEmpty() && bench.output.problems.IsEmpty());
    const PlantTrunkMesh& mesh = built.Body().mesh;
    CHECK(!plant_body::IsSameMesh(mesh, plain.Body().mesh));
    // 여유 0.1을 뺀 반 폭이다: 51과 461픽셀.
    CHECK(math::IsNearlyEqual(mesh.vertices[0].uvs[0].x, 461.0f / 1024.0f, 1.0e-6f));
    // 그림이 가로로 세 번 들고 세로가 두 배로 길다.
    usize last = mesh.parts[0].firstVertex + mesh.parts[0].vertexCount - 1;
    CHECK(math::IsNearlyEqual(mesh.vertices[last].uvs[0].y,
                              (mesh.vertices[last].uvs[1].y - 1.0f) * 1.5f, 1.0e-3f));

    // 높이가 바뀌면 다시 계산한다.
    bench.surfaces.extraHeight = 1.0f;
    const PlantValue pushed = bench.Built();
    REQUIRE(!pushed.IsEmpty());
    CHECK(!plant_body::IsSameMesh(pushed.Body().mesh, mesh));

    SetPlantSettings<PlantMeshBuilderSettings>(
        bench.document, bench.builder, [](PlantMeshBuilderSettings& settings) noexcept {
            PlantMaterialLayer layer(settings.materials.layers.GetAllocator());
            layer.usesBarkSheet = true;
            CHECK(settings.materials.layers.TryPushBack(Move(layer)));
        });
    CHECK(!bench.Built().IsEmpty());
    REQUIRE(bench.output.problems.Size() == 1);
    CHECK(bench.output.problems[0].kind == PlantGraphProblemKind::MissingBarkStrip &&
          bench.output.problems[0].count == 2 && bench.output.problems[0].node == bench.builder);

    SetPlantSettings<PlantBarkSheetSettings>(
        bench.document, sheet, [](PlantBarkSheetSettings& settings) noexcept {
            OneStrip(settings);
            OneStrip(settings);
            AddBark(settings.strips[1], PlantBarkChannel::Normal, 40);
        });
    bench.surfaces.isSrgb = true;
    CHECK(!bench.Built().IsEmpty());
    REQUIRE(bench.output.problems.Size() == 3);
    CHECK(bench.output.problems[0].kind == PlantGraphProblemKind::SrgbHeights &&
          bench.output.problems[0].count == 1);
    CHECK(bench.output.problems[1].kind == PlantGraphProblemKind::SrgbHeights &&
          bench.output.problems[1].count == 2);
    CHECK(bench.output.problems[2].kind == PlantGraphProblemKind::BarkMixedShapes &&
          bench.output.problems[2].count == 2 && bench.output.problems[2].node == sheet);
}

TEST(PlantSurfaceNodes_BarkSheetTellsWhichStripIsWrong) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SurfaceBench bench(env);
    const Guid sheet = bench.AddLayer<PlantBarkSheetSettings>(
        "Plant.BarkSheet", "BarkSheet", [](PlantBarkSheetSettings&) noexcept {});
    const auto fails = [&](PlantGraphProblemKind kind, uint32 strip) noexcept {
        return bench.document.FailsWith(bench.builder, kind, sheet) &&
               bench.document.problems[0].count == strip;
    };
    CHECK(fails(PlantGraphProblemKind::BarkNoStrips, 0));
    SetPlantSettings<PlantBarkSheetSettings>(
        bench.document, sheet, [](PlantBarkSheetSettings& settings) noexcept {
            OneStrip(settings);
            CHECK(settings.strips.TryPushBack(PlantBarkStrip(settings.strips.GetAllocator())));
        });
    CHECK(fails(PlantGraphProblemKind::BarkEmptyStrip, 2));
    SetPlantSettings<PlantBarkSheetSettings>(
        bench.document, sheet, [](PlantBarkSheetSettings& settings) noexcept {
            OneStrip(settings);
            OneStrip(settings);
            CHECK(settings.strips[1].textures.TryPushBack(
                PlantBarkTexture(settings.strips.GetAllocator())));
            settings.strips[1].textures[2].channel = PlantBarkChannel::Normal;
        });
    CHECK(fails(PlantGraphProblemKind::BadSurface, 2));
    SetPlantSettings<PlantBarkSheetSettings>(bench.document, sheet,
                                             [](PlantBarkSheetSettings& settings) noexcept {
                                                 OneStrip(settings);
                                                 OneStrip(settings);
                                                 OneStrip(settings);
                                             });
    CHECK(fails(PlantGraphProblemKind::BarkTooWide, 3));
}

// 접힌 노드를 지나, 쓰이는 시트만 찾는다.
TEST(PlantSurfaceNodes_ListsTheSheetsOfATarget) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SurfaceBench bench(env);
    PlantTestDocument& document = bench.document;
    const auto list = [&](Guid target) noexcept {
        Array<PlantBarkSheetNode> sheets(env.allocator);
        CHECK(ListPlantBarkSheets(env.nodes, env.objects, env.objects.OwnerAccess(),
                                  document.document, target, sheets));
        return sheets;
    };
    (void)document.Add("Plant.BarkSheet");
    CHECK(list(bench.builder).IsEmpty());

    const Guid folded = document.Add(nodegraph::CollapsedNodeTypeName);
    document.Connect(folded, "Plants", bench.builder, "BarkSheet");
    const PlantTestDocument::Inside inside = document.AddInside(folded);
    document.document.graphs[inside.graph].outputs[0].type = env.Intern("BarkSheet");
    const Guid sheet = document.Add("Plant.BarkSheet", inside.graph);
    document.Connect(sheet, "Out", inside.exit, "Plants", inside.graph);
    SetPlantSettings<PlantBarkSheetSettings>(document, sheet, OneStrip);
    REQUIRE(document.isReady);
    const Array<PlantBarkSheetNode> found = list(bench.builder);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].node == sheet && found[0].error == ErrorCode::None);
    CHECK(found[0].settings.strips.Size() == 1);

    // 읽을 수 없는 설정도 알린다.
    nodegraph::NodePropertyWriter writer(env.allocator,
                                         GeneratedType<PlantGrowerNodeSettings>::Schema());
    document.SetRecord(sheet, writer.Finish());
    const Array<PlantBarkSheetNode> broken = list(bench.builder);
    REQUIRE(broken.Size() == 1);
    CHECK(broken[0].node == sheet && broken[0].error != ErrorCode::None);
}

} // namespace rocks::test::plant_surface_nodes_file
