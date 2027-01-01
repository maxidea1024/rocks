// Foliage Palette, Foliage Distributor와 분포 설정 노드의 시험이다(Docs/Design/Foliage 17.16절
// "노드").
#include "PlantGraphToolsTestEnv.h"
#include "PlantNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraph/Distribution/PlantConditionSettings.generated.h>
#include <PlantGraph/Distribution/PlantHormoneSettings.generated.h>
#include <PlantGraph/Distribution/PlantOrientationSettings.generated.h>
#include <PlantGraph/Distribution/PlantParametricSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliageDistributorSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>

namespace rocks::test::plant_foliage_nodes {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// 자란 식물의 메시에 잎을 놓는 문서다.
struct LeafBench {
    explicit LeafBench(PlantToolsEnv& env) noexcept
        : document(env), runner(env.allocator), output(env.allocator) {
        document.meshes = &meshes;
        const Guid grower = document.Add("Plant.Grower");
        SetPlantSettings<PlantGrowerNodeSettings>(
            document, grower,
            [](PlantGrowerNodeSettings& settings) noexcept { settings.grower.growthCycles = 4; });
        builder = document.AddAfter(grower, "Plant.MeshBuilder");
        palette = document.Add("Plant.FoliagePalette");
        SetPalette(Span<const uint64>({1ull, 2ull}));
        distributor = AddDistributor(builder);
    }

    // sides는 변의 길이들이다. 0이면 메시를 고르지 않은 줄이다.
    void SetPalette(Span<const uint64> sides) noexcept {
        SetPlantSettings<PlantFoliagePaletteSettings>(
            document, palette, [&](PlantFoliagePaletteSettings& settings) noexcept {
                for (const uint64 side : sides) {
                    PlantPaletteEntry entry(settings.entries.GetAllocator());
                    CHECK(side == 0 || entry.mesh.TryAssign(SquareOf(side), StringView()));
                    entry.conditions.height = side > 1 ? 1.0f : 0.0f;
                    CHECK(settings.entries.TryPushBack(Move(entry)));
                }
            });
    }

    Guid AddDistributor(Guid mesh) noexcept {
        const Guid added = document.AddAfter(mesh, "Plant.FoliageDistributor", "Mesh");
        document.Connect(palette, "Out", added, "FoliagePalette");
        return added;
    }

    template <class Fill>
    void Set(Guid node, Fill&& fill) noexcept {
        SetPlantSettings<PlantFoliageDistributorSettings>(document, node, fill);
    }

    template <class Settings, class Fill>
    void AddLayer(StringView type, StringView pin, Fill&& fill) noexcept {
        const Guid node = document.Add(type);
        SetPlantSettings<Settings>(document, node, fill);
        document.Connect(node, "Out", distributor, pin);
    }

    Result<void> Run(Guid target) noexcept {
        if (auto built = document.Build(target); !built) {
            return built;
        }

        const CancelToken cancel;
        return runner.Run(document.plan, cancel, output);
    }

    PlantValue Placed(Guid target) noexcept {
        const bool isPlaced =
            Run(target).IsOk() && output.values.Size() == 1 && output.problems.IsEmpty() &&
            output.values[0].Is(PlantPinType::Mesh) && output.values[0].Foliage() != nullptr;
        CHECK(isPlaced);
        return isPlaced ? output.values[0] : PlantValue();
    }

    SquareMeshes meshes;
    PlantTestDocument document;
    PlantGraphRunner runner;
    PlantGraphRunner::Output output;
    Guid builder;
    Guid palette;
    Guid distributor;
};

bool IsSameFoliage(const PlantValue& left, const PlantValue& right) noexcept {
    return left.Foliage() != nullptr && right.Foliage() != nullptr &&
           left.Foliage()->leaves == right.Foliage()->leaves;
}

} // namespace

// 기본 설정으로도 잎이 놓이고, 나무는 복사하지 않고 나눠 쓴다.
TEST(PlantFoliageNodes_PlaceLeavesAndShareTheBody) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    LeafBench bench(env);
    const PlantValue once = bench.Placed(bench.distributor);
    REQUIRE(once.Is(PlantPinType::Mesh));
    CHECK(!once.Foliage()->leaves.IsEmpty() && once.Foliage()->meshes.Size() == 2);
    for (const PlantLeaf& leaf : once.Foliage()->leaves) {
        const PlantSkeleton& skeleton = once.Body().skeleton;
        REQUIRE(leaf.branch < skeleton.branches.Size());
        const PlantBranch& branch = skeleton.branches[leaf.branch];
        REQUIRE(leaf.segment + 1 < branch.pointCount);
        const Span<const uint32> points = skeleton.PointsOf(branch);
        const Vec3 place = Lerp(skeleton.points[points[leaf.segment]].position,
                                skeleton.points[points[leaf.segment + 1]].position, leaf.fraction);
        CHECK(Distance(place, leaf.position) < 0.01f);
    }

    const Guid second = bench.AddDistributor(bench.distributor);
    const PlantValue twice = bench.Placed(second);
    REQUIRE(twice.Is(PlantPinType::Mesh));
    CHECK(&twice.Body() == &once.Body());
    CHECK(twice.Foliage()->leaves.Size() == 2 * once.Foliage()->leaves.Size() &&
          twice.Foliage()->meshes.Size() == 2);
    CHECK(twice.ByteSize() > once.ByteSize());
    // 앞의 값은 그대로다.
    CHECK(once.Foliage()->leaves.Size() * 2 == twice.Foliage()->leaves.Size());

    REQUIRE(bench.Run(bench.builder) && bench.output.values.Size() == 1);
    CHECK(bench.output.values[0].Foliage() == nullptr);

    // 같은 자리에서 조금이라도 떨어지게 하면 둘째는 놓지 못한다.
    bench.Set(second, [](PlantFoliageDistributorSettings& settings) noexcept {
        settings.maskDistance = 0.01f;
    });
    CHECK(IsSameFoliage(once, bench.Placed(second)));
}

// 분포 설정을 노드로 꽂은 것과 안에 적은 것이 같다.
TEST(PlantFoliageNodes_SettingsNodesEqualItsOwnSettings) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    const auto hormone = [](PlantHormoneSettings& settings) noexcept { settings.spacing = 11.0f; };
    const auto parametric = [](PlantParametricSettings& settings) noexcept {
        settings.density = 17;
    };
    const auto orientation = [](PlantOrientationSettings& settings) noexcept {
        PlantTurnEntry turn;
        turn.angle = Interval<float>(20.0f, 70.0f);
        CHECK(settings.turns.TryPushBack(turn));
    };
    const auto conditions = [](PlantConditionSettings& settings) noexcept {
        settings.height.isActive = true;
    };
    for (const auto mode : {PlantDistributionMode::Hormone, PlantDistributionMode::Parametric}) {
        LeafBench plain(env);
        LeafBench inside(env);
        LeafBench outside(env);
        const auto setMode = [&](PlantFoliageDistributorSettings& settings) noexcept {
            settings.distribution.mode = mode;
        };
        plain.Set(plain.distributor, setMode);
        outside.Set(outside.distributor, setMode);
        PlantValue last = plain.Placed(plain.distributor);
        for (uint32 layers = 1; layers <= 3; ++layers) {
            inside.Set(inside.distributor, [&](PlantFoliageDistributorSettings& settings) noexcept {
                setMode(settings);
                hormone(settings.distribution.hormone);
                parametric(settings.distribution.parametric);
                if (layers > 1) {
                    orientation(settings.distribution.orientation);
                }

                if (layers > 2) {
                    conditions(settings.distribution.conditions);
                }
            });
            if (layers == 1) {
                outside.AddLayer<PlantHormoneSettings>("Plant.HormoneDistribution",
                                                       "HormoneDistribution", hormone);
                outside.AddLayer<PlantParametricSettings>("Plant.ParametricDistribution",
                                                          "ParametricDistribution", parametric);
            } else if (layers == 2) {
                outside.AddLayer<PlantOrientationSettings>("Plant.DistributionOrientation",
                                                           "DistributionOrientation", orientation);
            } else {
                outside.AddLayer<PlantConditionSettings>("Plant.DistributionConditions",
                                                         "DistributionConditions", conditions);
            }

            const PlantValue left = inside.Placed(inside.distributor);
            const PlantValue right = outside.Placed(outside.distributor);
            CHECK(IsSameFoliage(left, right) && !IsSameFoliage(left, last));
            last = left;
        }
    }
}

// 설정 노드마다 받는 핀이 하나 있다.
TEST(PlantFoliageNodes_EveryLayerHasAPin) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    const PlantNodeType* distributor = nullptr;
    for (const PlantNodeType& type : PlantNodeTypes()) {
        distributor = type.type == StringView("Plant.FoliageDistributor") ? &type : distributor;
    }

    REQUIRE(distributor != nullptr);
    usize layers = 0;
    for (const PlantNodeType& type : PlantNodeTypes()) {
        if (!IsPlantDistributionPin(type.output)) {
            continue;
        }

        ++layers;
        usize pins = 0;
        for (const PlantNodePin& pin : distributor->inputs) {
            pins += pin.type == type.output && pin.isOptional && !pin.allowsMany ? 1 : 0;
        }

        CHECK(pins == 1 && type.inputs.IsEmpty() && IsPlantSettingsPin(type.output));
        auto work = type.makeWork({env.allocator, env.objects, env.objects.OwnerAccess(), {}});
        REQUIRE(work);
        Array<PlantGraphProblem> warnings(env.allocator);
        const CancelToken cancel;
        PlantNodeCall call{
            .allocator = env.allocator, .inputs = {}, .cancel = cancel, .warnings = warnings};
        auto value = work.Value()->Run(call);
        REQUIRE(value && value.Value().Is(type.output));
        CHECK(value.Value().DistributionLayer().Type() == type.output &&
              value.Value().ByteSize() > 0);
    }

    CHECK(layers == 4 && layers == distributor->inputs.Size() - 2);
}

// 메시의 문제와 빈 팔레트를 알린다.
TEST(PlantFoliageNodes_ReportPaletteProblems) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    LeafBench bench(env);
    PlantTestDocument& document = bench.document;
    // 메시를 고르지 않은 줄은 없는 것으로 본다.
    bench.SetPalette(Span<const uint64>({0ull, 5ull}));
    const PlantValue one = bench.Placed(bench.distributor);
    REQUIRE(one.Is(PlantPinType::Mesh));
    CHECK(one.Foliage()->meshes.Size() == 1);

    bench.SetPalette(Span<const uint64>({0ull}));
    REQUIRE(bench.Run(bench.distributor) && bench.output.values.Size() == 1 &&
            bench.output.problems.Size() == 1);
    CHECK(bench.output.problems[0].kind == PlantGraphProblemKind::EmptyPalette &&
          bench.output.problems[0].IsWarning() &&
          bench.output.problems[0].node == bench.distributor);
    CHECK(bench.output.values[0].Is(PlantPinType::Mesh) &&
          bench.output.values[0].Foliage() == nullptr);

    bench.SetPalette(Span<const uint64>({1ull, 2ull}));
    bench.meshes.failure = ErrorCode::NotFound;
    CHECK(document.FailsWith(bench.distributor, PlantGraphProblemKind::BadMesh, bench.palette));
    bench.meshes.failure = ErrorCode::NotReady;
    CHECK(document.FailsWith(bench.distributor, PlantGraphProblemKind::MeshLoading, bench.palette));
    bench.meshes.failure = ErrorCode::None;
    bench.meshes.squares = 0;
    CHECK(document.FailsWith(bench.distributor, PlantGraphProblemKind::BadMesh, bench.palette));
    bench.meshes.squares = 1;

    // 삼각형을 계산에 쓰지 않으므로 합의 한도가 없다.
    bench.meshes.squares = PlantNodeTriangleLimit / 2;
    CHECK(bench.Run(bench.distributor) && bench.output.problems.IsEmpty());
    bench.meshes.squares = 1;

    // 팔레트만으로는 보일 것이 없고, 팔레트는 꼭 이어야 한다.
    CHECK(document.FailsWith(bench.palette, PlantGraphProblemKind::NoOutput, bench.palette));
    const Guid alone = document.AddAfter(bench.builder, "Plant.FoliageDistributor", "Mesh");
    CHECK(document.FailsWith(alone, PlantGraphProblemKind::MissingInput, alone));
}

} // namespace rocks::test::plant_foliage_nodes
