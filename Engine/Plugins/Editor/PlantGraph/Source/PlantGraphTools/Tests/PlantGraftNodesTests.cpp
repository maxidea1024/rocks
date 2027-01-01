// Graft Palette와 Graft Distributor 노드의 시험이다(Docs/Design/Foliage 17.20절 "노드").
#include "PlantGraphToolsTestEnv.h"
#include "PlantNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraph/Distribution/PlantParametricSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliageDistributorSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantGraftDistributorSettings.generated.h>
#include <PlantGraph/Nodes/PlantGraftPaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>

namespace rocks::test::plant_graft_nodes {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// 자란 나무에 자란 작은 나무를 붙이는 문서다.
struct GraftBench {
    explicit GraftBench(PlantToolsEnv& env) noexcept
        : document(env), runner(env.allocator), output(env.allocator) {
        document.meshes = &meshes;
        host = AddGrower(5);
        twig = AddGrower(2);
        palette = document.AddAfter(twig, "Plant.GraftPalette", "Graft1");
        distributor = AddDistributor(host);
    }

    Guid AddGrower(int32 years) noexcept {
        const Guid grower = document.Add("Plant.Grower");
        SetPlantSettings<PlantGrowerNodeSettings>(
            document, grower, [years](PlantGrowerNodeSettings& settings) noexcept {
                settings.grower.growthCycles = years;
            });
        return grower;
    }

    Guid AddDistributor(Guid skeleton) noexcept {
        const Guid added = document.AddAfter(skeleton, "Plant.GraftDistributor");
        document.Connect(palette, "Out", added, "GraftPalette");
        return added;
    }

    // 항목마다 가리개인지다.
    void SetPalette(Span<const bool> masks) noexcept {
        SetPlantSettings<PlantGraftPaletteSettings>(
            document, palette, [&](PlantGraftPaletteSettings& settings) noexcept {
                settings.entries.Clear();
                for (const bool isMask : masks) {
                    PlantGraftEntry entry;
                    entry.isMask = isMask;
                    CHECK(settings.entries.TryPushBack(entry));
                }
            });
    }

    Result<void> Run(Guid target) noexcept {
        if (auto built = document.Build(target); !built) {
            return built;
        }

        const CancelToken cancel;
        return runner.Run(document.plan, cancel, output);
    }

    usize PointsOf(Guid target) noexcept {
        const bool isRun = Run(target).IsOk() && output.values.Size() == 1 &&
                           output.values[0].Is(PlantPinType::Skeleton);
        CHECK(isRun);
        return isRun ? output.values[0].Skeleton().points.Size() : 0;
    }

    // 팔레트에서 지금 보이는 입력 핀의 비트다. Graft1이 가장 낮은 비트다.
    uint32 PinsOfPalette() noexcept {
        constexpr StringView Keys[] = {
            "Graft1", "Graft2",  "Graft3",  "Graft4",  "Graft5",  "Graft6",  "Graft7",  "Graft8",
            "Graft9", "Graft10", "Graft11", "Graft12", "Graft13", "Graft14", "Graft15", "Graft16"};
        const nodegraph::GraphReadView view(document.document, document.env.nodes.Registry());
        const nodegraph::GraphNode* const node = view.FindNode(document.Main(), palette);
        nodegraph::PinList pins(document.env.allocator);
        CHECK(node != nullptr && view.CollectPins(document.Main(), *node, pins));
        uint32 found = 0;
        for (usize at = 0; at < PlantGraftPaletteSettings::MaxEntries; ++at) {
            found |= pins.Find(document.env.Intern(Keys[at])) != nullptr ? 1u << at : 0u;
        }

        CHECK(pins.Find(document.env.Intern("Out")) != nullptr);
        return found;
    }

    SquareMeshes meshes;
    PlantTestDocument document;
    PlantGraphRunner runner;
    PlantGraphRunner::Output output;
    Guid host;
    Guid twig;
    Guid palette;
    Guid distributor;
};

} // namespace

TEST(PlantGraftNodes_JoinPlants) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GraftBench bench(env);
    const usize bare = bench.PointsOf(bench.host);
    const usize once = bench.PointsOf(bench.distributor);
    CHECK(once > bare && bench.output.problems.IsEmpty());
    CHECK(bench.PointsOf(bench.AddDistributor(bench.distributor)) > once);

    // 설정을 노드로 꽂은 것과 안에 적은 것이 같다.
    const Guid layer = bench.document.Add("Plant.ParametricDistribution");
    SetPlantSettings<PlantParametricSettings>(
        bench.document, layer,
        [](PlantParametricSettings& settings) noexcept { settings.density = 3; });
    const Guid outside = bench.AddDistributor(bench.host);
    bench.document.Connect(layer, "Out", outside, "ParametricDistribution");
    const Guid inside = bench.AddDistributor(bench.host);
    SetPlantSettings<PlantGraftDistributorSettings>(
        bench.document, inside, [](PlantGraftDistributorSettings& settings) noexcept {
            settings.distribution.parametric.density = 3;
        });
    REQUIRE(bench.Run(outside));
    const PlantValue left = bench.output.values[0];
    REQUIRE(bench.Run(inside));
    const PlantValue right = bench.output.values[0];
    CHECK(left.Skeleton().points == right.Skeleton().points &&
          left.Skeleton().points.Size() < once);
}

// 핀은 항목을 따르고 가리개에는 없다.
TEST(PlantGraftNodes_PinsFollowTheEntries) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GraftBench bench(env);
    CHECK(bench.PinsOfPalette() == 1);
    bench.SetPalette(Span<const bool>({false}));
    CHECK(bench.PinsOfPalette() == 1);
    bench.SetPalette({});
    CHECK(bench.PinsOfPalette() == 0);
    bench.SetPalette(Span<const bool>({false, true, false}));
    CHECK(bench.PinsOfPalette() == 5);
    bool most[PlantGraftPaletteSettings::MaxEntries] = {};
    bench.SetPalette(most);
    CHECK(bench.PinsOfPalette() == 0xffff);
}

// 닫힌 핀에 남은 연결은 그 앞이 잘못되어도 보지 않는다.
TEST(PlantGraftNodes_ClosedPinsAreNotRead) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GraftBench bench(env);
    bench.SetPalette(Span<const bool>({false, false}));
    const Guid broken = bench.document.Add("Plant.Scale");
    bench.document.Connect(broken, "Out", bench.palette, "Graft2");
    CHECK(bench.document.FailsWith(bench.distributor, PlantGraphProblemKind::MissingInput, broken));
    bench.SetPalette(Span<const bool>({false, true}));
    CHECK(bench.Run(bench.distributor));
    bench.SetPalette(Span<const bool>({false}));
    CHECK(bench.Run(bench.distributor));

    // 접힌 노드에서 온 것도 그렇다. 안의 그래프가 없어 펼 수 없다.
    const Guid collapsed = bench.document.Add(nodegraph::CollapsedNodeTypeName);
    bench.document.Connect(collapsed, "Plants", bench.palette, "Graft3");
    CHECK(bench.Run(bench.distributor));
    bench.SetPalette(Span<const bool>({false, true, false}));
    CHECK(!bench.Run(bench.distributor));
}

TEST(PlantGraftNodes_ReportProblems) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GraftBench bench(env);
    const usize bare = bench.PointsOf(bench.host);
    // 잇지 않은 줄은 없는 것으로 본다.
    bench.SetPalette(Span<const bool>({false, false, false}));
    CHECK(bench.PointsOf(bench.distributor) > bare && bench.output.problems.IsEmpty());

    const auto isEmpty = [&]() noexcept {
        return bench.PointsOf(bench.distributor) == bare && bench.output.problems.Size() == 1 &&
               bench.output.problems[0].kind == PlantGraphProblemKind::EmptyPalette &&
               bench.output.problems[0].node == bench.distributor;
    };
    bench.SetPalette(Span<const bool>({true}));
    CHECK(isEmpty());
    bench.SetPalette({});
    CHECK(isEmpty());

    bench.SetPalette(Span<const bool>({false}));
    CHECK(bench.document.FailsWith(bench.palette, PlantGraphProblemKind::NoOutput, bench.palette));
    const Guid alone = bench.document.AddAfter(bench.host, "Plant.GraftDistributor");
    CHECK(bench.document.FailsWith(alone, PlantGraphProblemKind::MissingInput, alone));
}

// 결과가 뼈대의 한도를 넘으면 그 노드의 문제다.
TEST(PlantGraftNodes_TellWhenTheResultIsTooLarge) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GraftBench bench(env);
    SetPlantSettings<PlantGraftDistributorSettings>(
        bench.document, bench.distributor, [](PlantGraftDistributorSettings& settings) noexcept {
            settings.distribution.parametric.density = 10000;
        });
    for (usize round = 0; round < 3; ++round) {
        const Guid next = bench.document.AddAfter(bench.twig, "Plant.GraftDistributor");
        bench.document.Connect(bench.palette, "Out", next, "GraftPalette");
        bench.twig = next;
    }

    const Guid palette = bench.document.AddAfter(bench.twig, "Plant.GraftPalette", "Graft1");
    const Guid last = bench.document.AddAfter(bench.distributor, "Plant.GraftDistributor");
    bench.document.Connect(palette, "Out", last, "GraftPalette");
    SetPlantSettings<PlantGraftDistributorSettings>(
        bench.document, last, [](PlantGraftDistributorSettings& settings) noexcept {
            settings.distribution.parametric.density = 10000;
        });
    CHECK(!bench.Run(last) && bench.output.problems.Size() == 1 &&
          bench.output.problems[0].kind == PlantGraphProblemKind::TooLarge);
}

// 붙인 나무에 줄기 메시와 잎까지 만든다.
TEST(PlantGraftNodes_FeedTheMeshAndTheFoliage) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    GraftBench bench(env);
    const Guid builder = bench.document.AddAfter(bench.distributor, "Plant.MeshBuilder");
    const Guid leaves = bench.document.Add("Plant.FoliagePalette");
    SetPlantSettings<PlantFoliagePaletteSettings>(
        bench.document, leaves, [](PlantFoliagePaletteSettings& settings) noexcept {
            PlantPaletteEntry entry(settings.entries.GetAllocator());
            CHECK(entry.mesh.TryAssign(SquareOf(1), StringView()));
            CHECK(settings.entries.TryPushBack(Move(entry)));
        });
    const Guid foliage = bench.document.AddAfter(builder, "Plant.FoliageDistributor", "Mesh");
    bench.document.Connect(leaves, "Out", foliage, "FoliagePalette");
    const usize branches = [&]() noexcept {
        CHECK(bench.PointsOf(bench.distributor) > 0);
        return bench.output.values[0].Skeleton().branches.Size();
    }();
    REQUIRE(bench.Run(foliage) && bench.output.problems.IsEmpty());
    const PlantValue& plant = bench.output.values[0];
    REQUIRE(plant.Is(PlantPinType::Mesh) && plant.Foliage() != nullptr);
    CHECK(plant.Body().skeleton.branches.Size() == branches &&
          !plant.Body().mesh.vertices.IsEmpty() && !plant.Foliage()->leaves.IsEmpty());
}

} // namespace rocks::test::plant_graft_nodes
