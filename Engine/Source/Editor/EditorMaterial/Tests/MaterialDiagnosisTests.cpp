#include "MaterialDiagnosisTestBench.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 편집 중 진단의 시험이다(Docs/Design/MaterialEditor 11장 MES1–MES3·MES7): 자원 수, 빠진 입력, 함수
// 안의 오류, 결과 노드 없음, 다시 번역하지 않는 변경, 함수 에셋을 고친 뒤의 다시 번역. 셰이더
// 컴파일 오류(MES13–MES17)는 노드에 붙고, 편집으로 원문이 바뀌면 빠진다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_diagnosis_tests_file {

using namespace material_diagnosis_test;
using editor::MaterialDiagnosisChange;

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
    CHECK(changed.Value().statistics && !changed.Value().diagnostics && !changed.Value().newErrors);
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

    // 노드를 옮기는 것처럼 그래프 밖만 바뀌면 번역하지 않는다.
    REQUIRE(bench.nodes.set->MarkDirty(FixedId(DiagnosedMaterialId)));
    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(!changed.Value().IsAny());
    CHECK(bench.diagnosis->TranslationCount() == 1);
}

// 코드가 바뀌거나 오류의 줄이 생기고 사라지면 CodeRevision이 오른다. 같은 결과에는 그대로다.
TEST(MaterialDiagnosis_CodeRevision) {
    DiagnosisBench bench;
    REQUIRE(bench.ok && bench.AddCustom(BrokenCode) && bench.diagnosis->Update());
    const uint64 translated = bench.diagnosis->CodeRevision();
    CHECK(translated != 0);
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->CodeRevision() == translated);

    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), BrokenCode) &&
            bench.diagnosis->Update());
    const uint64 marked = bench.diagnosis->CodeRevision();
    CHECK(marked > translated);
    CHECK(bench.diagnosis->SourceLine(0) ==
          material_shader_result_test::LineOf(bench.diagnosis->ShaderSource(), BrokenCode));

    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), {}) &&
            bench.diagnosis->Update());
    CHECK(bench.diagnosis->CodeRevision() > marked);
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
    CHECK(changed.Value().diagnostics && changed.Value().newErrors);
    REQUIRE(bench.diagnosis->ErrorCount() == 1);
    CHECK(!bench.diagnosis->Statistics());
    const GraphDiagnostic& missing = bench.diagnosis->Diagnostics().items[0];
    CHECK(missing.severity == GraphDiagnosticSeverity::Error);
    CHECK(missing.node == DiagnosedNormalize);
    CHECK(missing.message.View() == "Missing input VectorInput");
    CHECK(bench.diagnosis->NodeTitle(0) == "Normalize");

    // 오류와 상관없는 노드를 더하면 오류는 그대로다.
    REQUIRE(bench.Add(DiagnosedLoose, "Material.Constant"));
    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(!changed.Value().diagnostics && !changed.Value().newErrors);

    REQUIRE(
        bench.Wire(DiagnosedLoose, result, DiagnosedNormalize, bench.nodes.Intern("VectorInput")));
    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().diagnostics && !changed.Value().newErrors && changed.Value().statistics);
    CHECK(bench.diagnosis->Diagnostics().items.IsEmpty() && bench.diagnosis->Statistics());

    // 고친 뒤 다시 낸 같은 오류는 새 오류다.
    REQUIRE(bench.Change([](Graph& graph) noexcept {
        return graph.edges.TryRemoveAt(graph.edges.Size() - 1).IsOk();
    }));
    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().newErrors && bench.diagnosis->ErrorCount() == 1);
}

// 뷰포트로 보는 노드의 오류는 노드 표지에만 있다(12.5b절 MED48). 목록과 자원 수는 머티리얼의
// 것이고, 머티리얼에도 있는 오류는 하나다. 멈추면 다시 번역하지 않고 표지를 뗀다.
TEST(MaterialDiagnosis_ViewedNodeMarks) {
    DiagnosisBench bench;
    REQUIRE(bench.ok && bench.Add(DiagnosedNormalize, "Material.Normalize"));
    MaterialDiagnosis& diagnosis = *bench.diagnosis;
    REQUIRE(diagnosis.Update());
    CHECK(diagnosis.Marks().items.IsEmpty() && diagnosis.TranslationCount() == 1);

    diagnosis.SetViewedNode(DiagnosedNormalize);
    CHECK(diagnosis.HasViewChange());
    auto changed = diagnosis.Update();
    REQUIRE(changed);
    CHECK(changed.Value().marks && !changed.Value().diagnostics && !changed.Value().newErrors);
    CHECK(!diagnosis.HasViewChange() && diagnosis.TranslationCount() == 2);
    CHECK(diagnosis.ErrorCount() == 0 && diagnosis.Statistics());
    REQUIRE(diagnosis.Marks().items.Size() == 1);
    CHECK(diagnosis.Marks().items[0].node == DiagnosedNormalize);
    CHECK(diagnosis.Marks().items[0].message.View() == "Missing input VectorInput");

    const Name result = bench.nodes.Intern("Result");
    REQUIRE(
        bench.Wire(DiagnosedNormalize, result, DiagnosedOutput, bench.nodes.Intern(EmissivePin)));
    changed = diagnosis.Update();
    REQUIRE(changed);
    CHECK(changed.Value().newErrors && diagnosis.ErrorCount() == 1);
    CHECK(diagnosis.Marks().items.Size() == 1 && diagnosis.TranslationCount() == 4);

    REQUIRE(bench.Change([](Graph& graph) noexcept {
        return graph.edges.TryRemoveAt(graph.edges.Size() - 1).IsOk();
    }));
    REQUIRE(diagnosis.Update());
    CHECK(diagnosis.ErrorCount() == 0 && diagnosis.Marks().items.Size() == 1);
    diagnosis.SetViewedNode({});
    changed = diagnosis.Update();
    REQUIRE(changed);
    CHECK(changed.Value().marks && diagnosis.Marks().items.IsEmpty());
    CHECK(diagnosis.TranslationCount() == 6);

    // 없는 노드는 볼 것이 없다.
    diagnosis.SetViewedNode(DiagnosedLoose);
    REQUIRE(diagnosis.Update());
    CHECK(diagnosis.Marks().items.IsEmpty() && diagnosis.TranslationCount() == 6);
}

// 결과 노드에 닿지 않는 Custom 노드를 보면 그 셰이더의 오류도 노드에 붙는다.
TEST(MaterialDiagnosis_ViewedNodeShaderErrors) {
    DiagnosisBench bench;
    REQUIRE(bench.ok && bench.AddCustom(BrokenCode));
    REQUIRE(bench.Change([](Graph& graph) noexcept {
        return graph.edges.TryRemoveAt(graph.edges.Size() - 1).IsOk();
    }));
    MaterialDiagnosis& diagnosis = *bench.diagnosis;
    diagnosis.SetViewedNode(DiagnosedCustom);
    REQUIRE(diagnosis.Update());
    CHECK(diagnosis.Marks().items.IsEmpty() && !diagnosis.ViewShaderSource().IsEmpty());
    REQUIRE(bench.shaders.Compile(diagnosis.ViewShaderSource(), BrokenCode));
    CHECK(diagnosis.HasShaderChanges());
    auto changed = diagnosis.UpdateShaderErrors();
    REQUIRE(changed);
    CHECK(changed.Value().marks && !changed.Value().diagnostics && !changed.Value().newErrors);
    CHECK(diagnosis.ErrorCount() == 0 && diagnosis.Statistics());
    REQUIRE(diagnosis.Marks().items.Size() == 1);
    CHECK(diagnosis.Marks().items[0].node == DiagnosedCustom);
    CHECK(diagnosis.Marks().items[0].message.View() == "line 1: broken");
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
    CHECK(changed.Value().newErrors);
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
    CHECK(changed.Value().diagnostics && bench.diagnosis->ErrorCount() == 0);
    CHECK(!bench.diagnosis->HasDependencyChanges());
    CHECK(bench.diagnosis->TranslationCount() == 2);

    // 쓰지 않는 함수의 변경은 보지 않는다.
    REQUIRE(bench.WireFunction(SecondFunctionId, SecondA, SecondExtra));
    CHECK(!bench.diagnosis->HasDependencyChanges());
}

// 함수의 이름이 바뀌면 번역하지 않고 제목만 다시 읽는다.
TEST(MaterialDiagnosis_FollowsAssetNames) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCall(FirstFunctionId, {{FirstA, "A"}, {FirstB, "B"}}, FirstResult));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.diagnosis->ErrorCount() != 0);
    CHECK(bench.diagnosis->NodeTitle(0) == "MF_First");
    CHECK(!bench.diagnosis->HasNameChanges());

    REQUIRE(bench.nodes.ExposeFunction(FirstFunctionId, "Blend Layers"));
    CHECK(bench.diagnosis->HasNameChanges());
    auto changed = bench.diagnosis->UpdateShaderErrors();
    REQUIRE(changed);
    CHECK(changed.Value().diagnostics);
    CHECK(bench.diagnosis->NodeTitle(0) == "Blend Layers");
    CHECK(!bench.diagnosis->HasNameChanges());
    CHECK(bench.diagnosis->TranslationCount() == 1);
}

// 함수 안 Custom 노드의 셰이더 오류는 함수를 부른 노드에 호출 경로와 함께 나온다.
TEST(MaterialDiagnosis_ShaderErrorsInFunctions) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddFunctionCustom(FirstFunctionId, BrokenCode, FirstResult));
    REQUIRE(bench.AddCall(FirstFunctionId, {{FirstA, "A"}, {FirstB, "B"}}, FirstResult));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.diagnosis->ErrorCount() == 0);
    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), BrokenCode));
    REQUIRE(bench.diagnosis->UpdateShaderErrors());
    REQUIRE(bench.diagnosis->ErrorCount() == 1);
    const GraphDiagnostic& error = bench.diagnosis->Diagnostics().items[0];
    CHECK(error.node == DiagnosedCall && error.graph == NodeAssetsGraph);
    CHECK(error.message.View().StartsWith("(Function "));
    CHECK(error.message.View().EndsWith(") (Node CustomHlsl) line 1: broken"));
    CHECK((bench.diagnosis->InnerSite(0) ==
           material::MaterialInnerSite{FixedId(FirstFunctionId).value, DiagnosedCustom}));
    CHECK(!bench.diagnosis->NodeTitle(0).IsEmpty());
}

// 검사하지 못한 뒤에는 셰이더 결과가 와도 오류 없음으로 바뀌지 않는다.
TEST(MaterialDiagnosis_FailedCheckWaitsForTheNextOne) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    MaterialDiagnosis missing(bench.nodes.env.allocator, {.packages = *bench.nodes.set,
                                                          .catalog = bench.nodes.catalog,
                                                          .material = ObjectHandle{},
                                                          .shaders = &bench.shaders.table});
    REQUIRE(!missing.Update());
    REQUIRE(bench.shaders.Compile("float4 unused;", {}));
    CHECK(!missing.HasShaderChanges());
}

// 노드 하나에 오류가 여럿이면 모두 남는다. 픽셀과 정점 출력에 하나씩 둔다.
TEST(MaterialDiagnosis_SeveralErrorsOnOneNode) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCall(SecondFunctionId, {{SecondA, "A"}, {SecondC, "C"}}, SecondExtra) &&
            bench.Wire(DiagnosedCall, bench.nodes.Pin(SecondResult), DiagnosedOutput,
                       bench.nodes.Intern(OffsetPin)));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.diagnosis->ErrorCount() == 2);
    for (usize index = 0; index < 2; ++index) {
        CHECK(bench.diagnosis->Diagnostics().items[index].node == DiagnosedCall);
        // 잇지 않은 출력은 함수의 것이다.
        CHECK(bench.diagnosis->InnerSite(index).asset == FixedId(SecondFunctionId).value);
    }

    CHECK(!(bench.diagnosis->InnerSite(0) == bench.diagnosis->InnerSite(1)));
}

// 함수 인스턴스를 부르면 부모 함수의 변경도 본다.
TEST(MaterialDiagnosis_FunctionInstanceFollowsItsParent) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCall(FunctionInstanceId, {{SecondA, "A"}, {SecondC, "C"}}, SecondExtra));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.diagnosis->ErrorCount() != 0);
    // 그래프는 부모 함수의 것이다.
    CHECK(bench.diagnosis->InnerSite(0).asset == FixedId(SecondFunctionId).value);
    CHECK(!bench.diagnosis->HasDependencyChanges());

    REQUIRE(bench.WireFunction(SecondFunctionId, SecondA, SecondExtra));
    CHECK(bench.diagnosis->HasDependencyChanges());
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0);
    CHECK(!bench.diagnosis->HasDependencyChanges());
}

// 파라미터 기본값은 셰이더에 들지 않아 번역 키가 같지만, 같은 파라미터의 기본값이 다르면 오류다.
TEST(MaterialDiagnosis_ParameterDefaultsAreChecked) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Type = "Material.ScalarParameter";
    const Name result = bench.nodes.Intern("Result");
    REQUIRE(
        bench.Add(DiagnosedConstant, Type, bench.ParameterRecord(1.0f)) &&
        bench.Add(DiagnosedCopy, Type, bench.ParameterRecord(1.0f)) &&
        bench.Add(DiagnosedSum, "Material.Add") &&
        bench.Wire(DiagnosedConstant, result, DiagnosedSum, bench.nodes.Intern("A")) &&
        bench.Wire(DiagnosedCopy, result, DiagnosedSum, bench.nodes.Intern("B")) &&
        bench.Wire(DiagnosedSum, result, DiagnosedOutput, bench.nodes.Intern("AmbientOcclusion")));
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0);

    REQUIRE(bench.SetProperties(DiagnosedCopy, bench.ParameterRecord(2.0f)));
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() != 0);

    REQUIRE(bench.SetProperties(DiagnosedCopy, bench.ParameterRecord(1.0f)));
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0);
    CHECK(bench.diagnosis->TranslationCount() == 3);
}

// Custom 노드의 컴파일 오류는 그 노드의 오류다. 다시 번역하지 않고 고르며, 원문이 바뀌면 빠진다.
TEST(MaterialDiagnosis_ShaderErrorsMarkTheNode) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCustom(BrokenCode));
    REQUIRE(bench.diagnosis->Update());
    CHECK(bench.diagnosis->ErrorCount() == 0 && bench.diagnosis->Statistics());
    CHECK(!bench.diagnosis->HasShaderChanges());

    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), BrokenCode));
    CHECK(bench.diagnosis->HasShaderChanges());
    auto changed = bench.diagnosis->UpdateShaderErrors();
    REQUIRE(changed);
    CHECK(changed.Value().newErrors && changed.Value().statistics);
    CHECK(!bench.diagnosis->HasShaderChanges() && !bench.diagnosis->Statistics());
    REQUIRE(bench.diagnosis->ErrorCount() == 1);
    const GraphDiagnostic& error = bench.diagnosis->Diagnostics().items[0];
    CHECK(error.node == DiagnosedCustom && error.graph == NodeAssetsGraph);
    CHECK(error.message.View() == "line 1: broken");
    CHECK(!bench.diagnosis->NodeTitle(0).IsEmpty());
    CHECK(bench.diagnosis->SourceLine(0) ==
          material_shader_result_test::LineOf(bench.diagnosis->ShaderSource(), BrokenCode));
    CHECK(bench.diagnosis->TranslationCount() == 1);

    // 원문이 바뀌면 아직 결과가 없다. 다시 컴파일해 돌아온 같은 오류는 새 오류가 아니다.
    REQUIRE(bench.Add(DiagnosedConstant, "Material.Constant") &&
            bench.Wire(DiagnosedConstant, bench.nodes.Intern("Result"), DiagnosedOutput,
                       bench.nodes.Intern("AmbientOcclusion")));
    changed = bench.diagnosis->Update();
    REQUIRE(changed);
    CHECK(changed.Value().diagnostics && !changed.Value().newErrors);
    CHECK(bench.diagnosis->ErrorCount() == 0 && bench.diagnosis->Statistics());
    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), BrokenCode));
    changed = bench.diagnosis->UpdateShaderErrors();
    REQUIRE(changed);
    CHECK(changed.Value().diagnostics && !changed.Value().newErrors);
    CHECK(bench.diagnosis->ErrorCount() == 1);

    // 컴파일이 성공하면 잊는다. 그 뒤의 같은 오류는 새 오류다.
    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), {}));
    changed = bench.diagnosis->UpdateShaderErrors();
    REQUIRE(changed);
    CHECK(bench.diagnosis->ErrorCount() == 0 && bench.diagnosis->Statistics());
    CHECK(changed.Value().shaderCount &&
          bench.diagnosis->ShaderCount() == material_shader_result_test::ResultShaders);
    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), BrokenCode));
    changed = bench.diagnosis->UpdateShaderErrors();
    REQUIRE(changed);
    CHECK(changed.Value().newErrors && bench.diagnosis->ErrorCount() == 1);
    CHECK(changed.Value().shaderCount && bench.diagnosis->ShaderCount() == 0);
}

// 다른 노드를 더해 줄만 밀린 같은 오류는 새 오류가 아니다. 줄은 새 자리다.
TEST(MaterialDiagnosis_MovedShaderErrorsAreNotNew) {
    DiagnosisBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCustom(BrokenCode) && bench.diagnosis->Update());
    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), BrokenCode));
    auto changed = bench.diagnosis->UpdateShaderErrors();
    REQUIRE(changed && changed.Value().newErrors);
    const uint32 before = bench.diagnosis->SourceLine(0);

    // 먼저 계산하는 Custom 노드의 함수가 앞에 놓인다.
    const Name result = bench.nodes.Intern("Result");
    REQUIRE(bench.Add(DiagnosedLoose, "Material.CustomHlsl", bench.CustomRecord("return 0.5;")) &&
            bench.Add(DiagnosedSum, "Material.Add") &&
            bench.Change([](nodegraph::Graph& graph) noexcept {
                graph.edges.Clear();
                return true;
            }) &&
            bench.Wire(DiagnosedLoose, result, DiagnosedSum, bench.nodes.Intern("A")) &&
            bench.Wire(DiagnosedCustom, result, DiagnosedSum, bench.nodes.Intern("B")) &&
            bench.Wire(DiagnosedSum, result, DiagnosedOutput, bench.nodes.Intern(EmissivePin)));
    REQUIRE(bench.diagnosis->Update());
    REQUIRE(bench.shaders.Compile(bench.diagnosis->ShaderSource(), BrokenCode));
    changed = bench.diagnosis->UpdateShaderErrors();
    REQUIRE(changed && bench.diagnosis->ErrorCount() == 1);
    CHECK(changed.Value().diagnostics && !changed.Value().newErrors);
    CHECK(bench.diagnosis->SourceLine(0) != before);
    CHECK(bench.diagnosis->SourceLine(0) ==
          material_shader_result_test::LineOf(bench.diagnosis->ShaderSource(), BrokenCode));
}

} // namespace material_diagnosis_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
