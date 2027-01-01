// 단면과 변위를 거는 노드의 시험이다(Docs/Design/Foliage 20.9절 "노드").
#include "PlantBodyTestSupport.h"
#include "PlantNodeTestSupport.h"

#include <PlantGraph/Body/PlantDisplacementSettings.generated.h>
#include <PlantGraph/Body/PlantProfileDetailSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <PlantGraph/Nodes/PlantProfileNodeSettings.generated.h>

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

} // namespace rocks::test::plant_surface_nodes_file
