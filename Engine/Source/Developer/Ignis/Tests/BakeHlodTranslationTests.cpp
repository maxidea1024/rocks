// 실제 그래프를 HLOD 대상으로 번역해 훑는 시험이다(Docs/Design/Ignis 14.9.12절 — CPU 단독): 전환
// 노드가 고르는 입력, 나눠 쓸 수 있는 머티리얼, 평가할 수 없는 값의 노드.
#include "../Private/Material/BakeContextTable.h"
#include "../Private/Material/BakeHlodProgram.h"
#include "../Private/Material/BakeMaterialTarget.h"
#include "../Private/Material/BakeMaterialTranslation.h"
#include "../Private/Material/BakeSupplyInstance.h"
#include "BakeMaterialTestInputs.h"
#include "IgnisMaterialExtractFixture.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Base/InitializerList.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_hlod_translation_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::ignis_test;
using rocks::ignis_extract_test::FirstComponentToBaseColor;
using rocks::ignis_extract_test::Fixture;
using rocks::ignis_extract_test::MakeReadingMaterial;
using rocks::ignis_extract_test::TestMaterialId;

namespace {

constexpr uint64 TestMaterialNumber = 80;
constexpr StringView TestMaterialPath = "/Game/Ignis/M_Hlod";
constexpr LinearColor ChosenColor(0.25f, 0.5f, 0.75f, 1.0f);

// 머티리얼 하나를 번역하는 환경이다. 시험마다 머티리얼을 만든 뒤 Translate를 부른다.
struct HlodTranslation {
    HlodTranslation() noexcept
        : opener(fixture.set, opens), catalog(allocator, *fixture.set.Registry().Names()) {
        ready = fixture.ready && catalog.Initialize().IsOk();
    }

    bool Translate(BakeMaterialUse use = BakeMaterialUse::Hlod) noexcept {
        ObjectRegistry& registry = fixture.set.Registry();
        auto package = fixture.set.Open(Id);
        if (!package) {
            return false;
        }

        auto material = registry.FindChild(fixture.set.Access(), package.Value(), "");
        const MaterialCookGatherContext gather{&registry, fixture.set.Access(), &opener,
                                               &catalog.Nodes()};
        if (!material || !prepared.Prepare(gather, catalog, material.Value())) {
            return false;
        }

        const material::MaterialTranslationTarget target =
            MakeBakeMaterialTarget(use, fixture.Formats()[0], fixture.profile.shaderSettings);
        const Result<void> built = use == BakeMaterialUse::Hlod
                                       ? table.BuildHlod(BakeHlodTargetFacts{})
                                       : table.Build(use);
        BakeTranslationInputs inputs;
        inputs.prepared = &prepared;
        inputs.catalog = &catalog;
        inputs.names = registry.Names();
        inputs.target = &target;
        inputs.table = &table;
        return built && TranslateBakeMaterial(allocator, inputs, out).IsOk();
    }

    static constexpr AssetId Id = TestMaterialId(TestMaterialNumber);

    Fixture fixture;
    Allocator& allocator = fixture.env.allocator;
    uint64 opens = 0;
    EditorDependencyOpener opener;
    MaterialCookCatalog catalog;
    MaterialTranslationPrepared prepared{allocator};
    BakeContextTable table{allocator};
    BakeMaterialTranslation out{allocator};
    bool ready = false;
};

Result<void> AllOf(Span<const Result<void>> steps) noexcept {
    for (const Result<void>& step : steps) {
        if (!step) {
            return Result<void>::Failure(step.Error());
        }
    }

    return Result<void>::Success();
}

// type 전환 노드의 chosen에 상수 색, other에 평가할 수 없는 노드를 잇는 머티리얼이다.
Result<void> MakeSwitchMaterial(HlodTranslation& f, StringView type, StringView chosen,
                                StringView other) noexcept {
    return MakeTestMaterial(f.fixture.set, HlodTranslation::Id, TestMaterialPath,
                            [&](TestMaterialGraph& graph, Material&) noexcept {
                                material::Constant3Properties color;
                                color.constant = ChosenColor;
                                const Guid distance = TestMaterialNode(1);
                                const Guid constant = TestMaterialNode(2);
                                const Guid pass = TestMaterialNode(3);
                                const Result<void> steps[] = {
                                    graph.Add(distance, "Material.DistanceToNearestSurface"),
                                    graph.Add(constant, "Material.Constant3", color),
                                    graph.Add(pass, type),
                                    graph.Connect(constant, "Result", pass, chosen),
                                    graph.Connect(distance, "Result", pass, other),
                                    graph.ToSurface(pass, "BaseColor")};
                                return AllOf(steps);
                            });
}

} // namespace

// HLOD는 대용 메시 굽기 쪽과 화면 쪽 입력을 고른다. 고르지 않은 쪽은 평가할 수 없어도 된다.
TEST(BakeHlodTranslation_SwitchesChooseInputs) {
    const struct {
        StringView type;
        StringView chosen;
        StringView other;
    } cases[] = {{"Material.ProxyBakePassSwitch", "MaterialProxy", "Realtime"},
                 {"Material.LightBakePassSwitch", "Realtime", "Lightmass"}};
    for (const auto& item : cases) {
        HlodTranslation f;
        REQUIRE(f.ready);
        REQUIRE(MakeSwitchMaterial(f, item.type, item.chosen, item.other));
        REQUIRE(f.Translate());
        CHECK(f.out.usable);
        CHECK(f.out.problems.IsEmpty());
    }

    // 반대로 이으면 평가할 수 없는 값이 닿는다.
    for (const auto& item : cases) {
        HlodTranslation f;
        REQUIRE(f.ready);
        REQUIRE(MakeSwitchMaterial(f, item.type, item.other, item.chosen));
        REQUIRE(f.Translate());
        CHECK(!f.out.usable);
        REQUIRE(f.out.problems.Size() == 1);
        CHECK(f.out.problems[0].kind == BakeTranslationProblemKind::Unsupported);
        CHECK(f.out.problems[0].site.context == ContextIndex("DistanceToNearestSurface"));
        CHECK(f.out.problems[0].site.node == TestMaterialNode(1));
    }
}

// 노멀을 잇지 않은 머티리얼과 정점 색은 나눠 쓰고, 자리나 보는 방향이나 인스턴스에 기대는 값은
// 나눠 쓰지 못한다.
TEST(BakeHlodTranslation_Sharing) {
    const struct {
        StringView type;
        StringView pin;
        bool isShared;
    } cases[] = {{"Material.VertexColor", "Result", true},
                 {"Material.TextureCoordinate", "Result", true},
                 {"Material.PixelDepth", "Result", true},
                 {"Material.WorldPosition", "Result", false},
                 {"Material.CameraVector", "Result", false},
                 {"Material.Fresnel", "Result", false},
                 {"Material.PerInstanceRandom", "Result", false}};
    for (const auto& item : cases) {
        HlodTranslation f;
        REQUIRE(f.ready);
        REQUIRE(MakeReadingMaterial(f.fixture, HlodTranslation::Id, TestMaterialPath, item.type,
                                    item.pin));
        REQUIRE(f.Translate());
        REQUIRE(f.out.usable);
        BakeHlodProgram program;
        program.module = &f.out.translation.module;
        program.table = &f.table;
        program.scan = &f.out.scan;
        REQUIRE(LinkBakeHlodProgram(program, f.prepared.Traits()).IsOk());
        CHECK(program.roots.normal == material::NoIrValue);
        CHECK(!program.isUnlit);
        const BakeSupplyInstance instance;
        CHECK(program.CanShare(instance, instance) == item.isShared);
    }
}

} // namespace bake_hlod_translation_tests_file
