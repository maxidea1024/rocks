#include "../Private/MaterialDiagnosis.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <TestSupport/Test.h>

// 편집 중 진단의 시험이다(Docs/Design/MaterialEditor 11장 MES1–MES3·MES7): 자원 수, 빠진 입력, 함수
// 안의 오류, 결과 노드 없음, 다시 번역하지 않는 변경, 함수 에셋을 고친 뒤의 다시 번역.
#if ROCKS_WITH_EDITOR_DATA

namespace material_diagnosis_tests_file {

using namespace material_node_assets_test;
using editor::MaterialDiagnosis;
using editor::MaterialDiagnosisChange;

namespace {

constexpr uint64 DiagnosedMaterialId = 4320;
constexpr Guid DiagnosedOutput{0x4e46, 1};
constexpr Guid DiagnosedNormalize{0x4e46, 2};
constexpr Guid DiagnosedConstant{0x4e46, 3};
constexpr Guid DiagnosedCall{0x4e46, 4};
constexpr Guid DiagnosedTexture{0x4e46, 5};
constexpr Guid DiagnosedLoose{0x4e46, 6};
constexpr StringView EmissivePin = "EmissiveColor";
constexpr StringView BasePin = "BaseColor";
constexpr uint32 TextureCoordinateComponents = 2;

struct DiagnosisBench {
    DiagnosisBench() noexcept {
        ok = Make();
    }

    ~DiagnosisBench() {
        diagnosis.Reset();
    }

    bool Make() noexcept {
        if (!nodes.ok || !nodes.MakeAsset<Material>("M_Diagnosed", DiagnosedMaterialId)) {
            return false;
        }

        material = RepresentativeOf(*nodes.set, DiagnosedMaterialId);
        const bool filled =
            WithBorrow<Material>(nodes.set->Registry(), material, [&](Material& value) noexcept {
                value.graph.domain = nodes.Intern(rocks::material::MaterialDomainName);
                value.graph.mainGraph = NodeAssetsGraph;
                value.graph.graphs.Clear();
                Graph main(nodes.set->Registry().ObjectAllocator());
                main.id = NodeAssetsGraph;
                return value.graph.graphs.TryPushBack(Move(main)).IsOk();
            });
        auto made = UniquePtr<MaterialDiagnosis>::TryMake(
            nodes.env.allocator, nodes.env.allocator,
            MaterialDiagnosis::Sources{
                .packages = *nodes.set, .catalog = nodes.catalog, .material = material});
        if (!filled || !made) {
            return false;
        }

        diagnosis = Move(made.Value());
        return Add(DiagnosedOutput, rocks::material::MaterialOutputNodeTypeName);
    }

    // 머티리얼의 주 그래프를 고치고 패키지에 알린다.
    template <typename Edit>
    bool Change(Edit&& edit) noexcept {
        return WithBorrow<Material>(
                   nodes.set->Registry(), material,
                   [&](Material& value) noexcept { return edit(value.graph.graphs[0]); }) &&
               nodes.set->MarkDirty(FixedId(DiagnosedMaterialId));
    }

    bool Add(Guid id, StringView type) noexcept {
        return Add(id, type, nodes.Record(type));
    }

    bool Add(Guid id, StringView type, const Array<uint8>& properties) noexcept {
        GraphNode node(nodes.set->Registry().ObjectAllocator());
        node.id = id;
        node.type = nodes.Intern(type);
        node.typeSchemaVersion = 1;
        return node.properties.bytes.TryAppend(properties.View()) &&
               Change([&](Graph& graph) noexcept {
                   return graph.nodes.TryPushBack(Move(node)).IsOk();
               });
    }

    bool Wire(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        return Change([&](Graph& graph) noexcept {
            return graph.edges.TryPushBack(NodeAssetsBench::Edge(from, fromPin, to, toPin)).IsOk();
        });
    }

    bool Remove(Guid id) noexcept {
        return Change([&](Graph& graph) noexcept {
            for (usize index = 0; index < graph.nodes.Size(); ++index) {
                if (graph.nodes[index].id == id) {
                    return graph.nodes.TryRemoveAt(index).IsOk();
                }
            }

            return false;
        });
    }

    // Constant → 함수 입력 둘, 함수 출력 첫째 → Emissive다.
    bool AddCall(uint64 function, const NodeAssetsBench::PinPair& inputs, Guid output) noexcept {
        const Name result = nodes.Intern("Result");
        return Add(DiagnosedConstant, "Material.Constant") &&
               Add(DiagnosedCall, "Material.FunctionCall", nodes.CallRecord(function)) &&
               Wire(DiagnosedConstant, result, DiagnosedCall, nodes.Pin(inputs.first.id)) &&
               Wire(DiagnosedConstant, result, DiagnosedCall, nodes.Pin(inputs.second.id)) &&
               Wire(DiagnosedCall, nodes.Pin(output), DiagnosedOutput, nodes.Intern(EmissivePin));
    }

    // 함수 asset의 입력 from을 출력 to에 잇는다.
    bool WireFunction(uint64 asset, Guid from, Guid to) noexcept {
        return WithBorrow<MaterialFunction>(
                   nodes.set->Registry(), RepresentativeOf(*nodes.set, asset),
                   [&](MaterialFunction& function) noexcept {
                       return function.graph.graphs[0]
                           .edges
                           .TryPushBack(NodeAssetsBench::Edge(from, nodes.Intern("Result"), to,
                                                              nodes.Intern("A")))
                           .IsOk();
                   }) &&
               nodes.set->MarkDirty(FixedId(asset));
    }

    NodeAssetsBench nodes;
    ObjectHandle material;
    UniquePtr<MaterialDiagnosis> diagnosis;
    bool ok = false;
};

} // namespace

// 오류 없는 그래프는 번역 결과에서 센 수를 준다. 같은 그래프는 다시 번역하지 않는다.
TEST(MaterialDiagnosis_CleanGraphStatistics) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Add(DiagnosedTexture, "Material.TextureSample",
                      bench.nodes.Filled("Material.TextureSample",
                                         {FixedId(NormalTextureId), AssetId{}})) &&
            bench.Wire(DiagnosedTexture, bench.nodes.Intern("RGB"), DiagnosedOutput,
                       bench.nodes.Intern(EmissivePin)));
    auto changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().statistics && !changed.Value().diagnostics && !changed.Value().errors);
    CHECK(bench.diagnosis->ErrorCount() == 0 && bench.diagnosis->WarningCount() == 0);
    REQUIRE(bench.diagnosis->Statistics());
    const editor::MaterialStatistics& statistics = *bench.diagnosis->Statistics();
    CHECK(statistics.textures == 1);
    CHECK(statistics.samplers == 1);
    CHECK(statistics.maxSamplers == rocks::material::DefaultMaterialMaxSamplers);
    CHECK(statistics.interpolants == TextureCoordinateComponents);
    CHECK(statistics.constantBytes == 0);
    CHECK(statistics.values != 0);
    CHECK(bench.diagnosis->TranslationCount() == 1);

    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(!changed.Value().IsAny());
    CHECK(bench.diagnosis->TranslationCount() == 1);
}

// 빠진 입력은 그 노드의 오류다. 이으면 사라지고 자원 수가 돌아온다.
TEST(MaterialDiagnosis_MissingInput) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    const Name result = bench.nodes.Intern("Result");
    REQUIRE(
        bench.Add(DiagnosedNormalize, "Material.Normalize") &&
        bench.Wire(DiagnosedNormalize, result, DiagnosedOutput, bench.nodes.Intern(EmissivePin)));
    auto changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().diagnostics && changed.Value().errors);
    REQUIRE(bench.diagnosis->ErrorCount() == 1);
    CHECK(!bench.diagnosis->Statistics());
    const GraphDiagnostic& missing = bench.diagnosis->Diagnostics().items[0];
    CHECK(missing.severity == GraphDiagnosticSeverity::Error);
    CHECK(missing.node == DiagnosedNormalize);
    CHECK(!missing.message.IsEmpty());
    CHECK(bench.diagnosis->NodeTitle(0) == "Normalize");

    // 오류와 상관없는 노드를 더하면 오류는 그대로다.
    REQUIRE(bench.Add(DiagnosedLoose, "Material.Constant"));
    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(!changed.Value().diagnostics && !changed.Value().errors);

    REQUIRE(
        bench.Wire(DiagnosedLoose, result, DiagnosedNormalize, bench.nodes.Intern("VectorInput")));
    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().diagnostics && changed.Value().errors && changed.Value().statistics);
    CHECK(bench.diagnosis->Diagnostics().items.IsEmpty() && bench.diagnosis->Statistics());
}

// 결과 노드가 없으면 그것만 알린다. 되돌리면 다시 번역한다.
TEST(MaterialDiagnosis_MissingOutputNode) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0);
    REQUIRE(bench.Remove(DiagnosedOutput));
    auto changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().errors);
    REQUIRE(bench.diagnosis->ErrorCount() == 1);
    CHECK(bench.diagnosis->Diagnostics().items[0].node == Guid{});
    CHECK(bench.diagnosis->NodeTitle(0).IsEmpty());
    CHECK(!bench.diagnosis->Statistics());
    CHECK(bench.diagnosis->TranslationCount() == 1);

    REQUIRE(bench.Add(DiagnosedOutput, rocks::material::MaterialOutputNodeTypeName));
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0 && bench.diagnosis->Statistics());
    CHECK(bench.diagnosis->TranslationCount() == 2);
}

// 함수 안의 오류는 부르는 노드에 붙는다. 함수 에셋을 고치면 다시 번역해 오류가 사라진다.
TEST(MaterialDiagnosis_FunctionErrorsFollowTheFunction) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCall(FirstFunctionId, {{FirstA, "A"}, {FirstB, "B"}}, FirstResult));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.diagnosis->ErrorCount() != 0);
    CHECK(bench.diagnosis->Diagnostics().items[0].node == DiagnosedCall);
    CHECK(!bench.diagnosis->NodeTitle(0).IsEmpty());
    CHECK(!bench.diagnosis->HasDependencyChanges());

    REQUIRE(bench.WireFunction(FirstFunctionId, FirstA, FirstResult));
    CHECK(bench.diagnosis->HasDependencyChanges());
    auto changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().errors && bench.diagnosis->ErrorCount() == 0);
    CHECK(!bench.diagnosis->HasDependencyChanges());
    CHECK(bench.diagnosis->TranslationCount() == 2);

    // 쓰지 않는 함수의 변경은 보지 않는다.
    REQUIRE(bench.WireFunction(SecondFunctionId, SecondA, SecondExtra));
    CHECK(!bench.diagnosis->HasDependencyChanges());
}

// 노드 하나에 오류가 여럿이면 모두 남는다.
TEST(MaterialDiagnosis_SeveralErrorsOnOneNode) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCall(SecondFunctionId, {{SecondA, "A"}, {SecondC, "C"}}, SecondExtra) &&
            bench.Wire(DiagnosedCall, bench.nodes.Pin(SecondResult), DiagnosedOutput,
                       bench.nodes.Intern(BasePin)));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.diagnosis->ErrorCount() == 2);
    for (const GraphDiagnostic& diagnostic : bench.diagnosis->Diagnostics().items) {
        CHECK(diagnostic.node == DiagnosedCall);
    }
}

} // namespace material_diagnosis_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
