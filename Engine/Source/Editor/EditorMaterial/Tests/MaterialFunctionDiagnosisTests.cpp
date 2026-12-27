#include "../Private/Functions/MaterialFunctionOutputs.h"
#include "../Private/Functions/MaterialFunctionStandIn.h"
#include "MaterialDiagnosisTestBench.h"

#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>

// 함수 창의 진단 시험이다(Docs/Design/MaterialEditor 15.6절 "창" 4항): 출력마다 본 결과를 합치고,
// 자원 수와 원문은 보이는 출력의 것이며, 출력이 없으면 그 오류 하나다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_function_diagnosis_tests_file {

using namespace material_diagnosis_test;
using editor::MaterialFunctionStandIn;

namespace {

constexpr StringView PlainCode = "return float3(0.25f, 0.5f, 0.75f);";

// 함수 function의 창이 보는 진단이다.
struct FunctionDiagnosisBench {
    explicit FunctionDiagnosisBench(uint64 id) noexcept : function(id) {
        ok = Make();
    }

    ~FunctionDiagnosisBench() {
        diagnosis.Reset();
        standIn.Reset();
    }

    bool Make() noexcept {
        if (!scene.ok) {
            return false;
        }

        NodeAssetsBench& nodes = scene.nodes;
        Allocator& allocator = nodes.env.allocator;
        const ObjectHandle object = RepresentativeOf(*nodes.set, function);
        auto stand = UniquePtr<MaterialFunctionStandIn>::TryMake(
            allocator, MaterialFunctionStandIn::Sources{.packages = *nodes.set,
                                                        .catalog = nodes.catalog,
                                                        .function = object,
                                                        .asset = FixedId(function)});
        if (!stand) {
            return false;
        }

        standIn = Move(stand.Value());
        auto made = UniquePtr<MaterialDiagnosis>::TryMake(
            allocator, allocator,
            MaterialDiagnosis::Sources{.packages = *nodes.set,
                                       .catalog = nodes.catalog,
                                       .material = object,
                                       .titles = scene.titles.Get(),
                                       .edited = FixedId(function),
                                       .standIn = standIn.Get()});
        if (!made) {
            return false;
        }

        diagnosis = Move(made.Value());
        return true;
    }

    // node에 붙은 오류가 있는지다.
    bool Marks(Guid node) const noexcept {
        for (const GraphDiagnostic& item : diagnosis->Marks().items) {
            if (item.node == node) {
                return true;
            }
        }

        return false;
    }

    DiagnosisBench scene;
    UniquePtr<MaterialFunctionStandIn> standIn;
    UniquePtr<MaterialDiagnosis> diagnosis;
    uint64 function = 0;
    bool ok = false;
};

} // namespace

// 이어지지 않은 출력마다 오류가 있고, 이으면 사라진다. 보이지 않는 출력의 오류도 나온다.
TEST(MaterialDiagnosis_FunctionChecksEveryOutput) {
    FunctionDiagnosisBench bench(SecondFunctionId);
    REQUIRE(bench.ok && bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() != 0);
    CHECK(bench.Marks(SecondExtra) && bench.Marks(SecondResult));

    REQUIRE(bench.scene.WireFunction(SecondFunctionId, SecondA, SecondExtra));
    REQUIRE(bench.diagnosis->Update());
    CHECK(!bench.Marks(SecondExtra) && bench.Marks(SecondResult));
    CHECK(!bench.diagnosis->Statistics());

    REQUIRE(bench.scene.WireFunction(SecondFunctionId, SecondC, SecondResult));
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0 && bench.diagnosis->Statistics());
    CHECK(!bench.diagnosis->ShaderSource().IsEmpty());

    // 같은 그래프는 다시 번역하지 않는다.
    const uint32 translations = bench.diagnosis->TranslationCount();
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->TranslationCount() == translations);
}

// 원문은 보이는 출력의 것이다.
TEST(MaterialDiagnosis_FunctionCodeFollowsTheShownOutput) {
    FunctionDiagnosisBench bench(SecondFunctionId);
    REQUIRE(bench.ok);
    REQUIRE(bench.scene.WireFunction(SecondFunctionId, SecondA, SecondExtra) &&
            bench.scene.AddFunctionCustom(SecondFunctionId, PlainCode, SecondResult));
    const auto shows = [&bench](Guid output) noexcept {
        bench.diagnosis->SetViewedNode(output);
        return bench.diagnosis->Update() &&
               bench.diagnosis->ShaderSource().Contains("0.25f, 0.5f, 0.75f");
    };
    CHECK(shows(SecondResult));
    CHECK(!shows(SecondExtra) && !bench.diagnosis->ShaderSource().IsEmpty());
    CHECK(shows(SecondResult));
    CHECK(bench.diagnosis->ErrorCount() == 0);
}

// 출력이 없으면 UE와 같은 오류 하나다. 출력을 되살리면 없어진다.
TEST(MaterialDiagnosis_FunctionNeedsAnOutput) {
    FunctionDiagnosisBench bench(FirstFunctionId);
    REQUIRE(bench.ok);
    NodeAssetsBench& nodes = bench.scene.nodes;
    const auto edit = [&nodes](auto&& change) noexcept {
        return WithBorrow<MaterialFunction>(nodes.set->Registry(),
                                            RepresentativeOf(*nodes.set, FirstFunctionId),
                                            [&](MaterialFunction& value) noexcept {
                                                return change(value.graph.graphs[0]);
                                            }) &&
               nodes.set->MarkDirty(FixedId(FirstFunctionId));
    };
    REQUIRE(edit([](Graph& graph) noexcept {
        for (usize index = 0; index < graph.nodes.Size(); ++index) {
            if (graph.nodes[index].id == FirstResult) {
                return graph.nodes.TryRemoveAt(index).IsOk();
            }
        }

        return false;
    }));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.diagnosis->ErrorCount() == 1);
    CHECK(bench.diagnosis->Diagnostics().items[0].message.View() ==
          editor::MissingFunctionOutputMessage);
    CHECK(bench.diagnosis->ShaderSource().IsEmpty());

    REQUIRE(edit([&nodes](Graph& graph) noexcept {
        return nodes.AddFunctionPin(graph, "Material.FunctionOutput", "outputName",
                                    {FirstResult, "Result"});
    }));
    REQUIRE(bench.scene.WireFunction(FirstFunctionId, FirstA, FirstResult));
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0);
}

} // namespace material_function_diagnosis_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
