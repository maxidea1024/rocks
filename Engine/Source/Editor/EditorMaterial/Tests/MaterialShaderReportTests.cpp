#include "../Private/MaterialShaderReport.h"
#include "MaterialShaderResultTestBench.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 셰이더 컴파일 결과 읽기의 시험이다(Docs/Design/MaterialEditor 11.6절 MES14–MES16): 원문이 같은
// 묶음만 봄, 줄의 노드, 표에 없는 줄, 같은 글 합치기, 글이 없는 실패, 셰이더가 없는 묶음.
#if ROCKS_WITH_EDITOR_DATA

namespace material_shader_report_tests_file {

using namespace rocks;
using namespace rocks::material_shader_result_test;
using editor::MaterialShaderReport;
using editor::MaterialShaderVerdict;
using shader::ShaderBundleDropReason;

namespace {

constexpr StringView ReportSource = "float a;\nfloat b;\nfloat c;\n";
constexpr Guid FirstNode{0x5352, 1};
constexpr Guid SecondNode{0x5352, 2};
// 둘째 줄은 노드의 값이고 셋째 줄은 Custom 노드 HLSL의 첫 줄이다.
constexpr material::MaterialSourceLocation ReportLines[] = {
    {.line = 2, .node = FirstNode}, {.line = 3, .node = SecondNode, .codeLine = 1}};

struct ReportBench {
    bool Read(StringView source = ReportSource) noexcept {
        report = MaterialShaderReport(shaders.allocator);
        return editor::ReadMaterialShaderReport(shaders.table, source, ReportLines, report).IsOk();
    }

    ShaderResultBench shaders;
    MaterialShaderReport report{shaders.allocator};
};

} // namespace

TEST(MaterialShaderReport_VerdictFollowsTheSource) {
    ReportBench bench;
    REQUIRE(bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Pending);

    // 묶음을 올렸지만 아직 컴파일하지 않았다.
    REQUIRE(bench.shaders.PublishBundle(ReportSource) && bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Pending);
    REQUIRE(bench.shaders.PublishResult(ShaderBundleDropReason::JobFailed, {}, false) &&
            bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Compiled);
    CHECK(bench.report.shaderCount == ResultShaders);

    // 다른 원문의 결과는 모른다.
    REQUIRE(bench.Read("float d;\n"));
    CHECK(bench.report.verdict == MaterialShaderVerdict::Pending);
    CHECK(bench.report.shaderCount == 0);

    // 새 묶음이 올라오면 앞 결과로 판단하지 않는다.
    REQUIRE(bench.shaders.PublishBundle(ReportSource) && bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Pending);
    CHECK(bench.report.shaderCount == 0);
}

// 노드 미리보기 묶음이 올라와도 이 머티리얼의 셰이더는 이미 컴파일했다(MaterialEditor 12.5b절).
TEST(MaterialShaderReport_NodePreviewsDoNotDelayIt) {
    ReportBench bench;
    Allocator& allocator = bench.shaders.allocator;
    REQUIRE(bench.shaders.Compile(ReportSource, {}));
    auto previews =
        SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
    REQUIRE(previews);
    shader::MaterialShaderBundle preview;
    preview.formatId = ResultFormat;
    preview.shaderSetId.bytes[0] = 0xff;
    preview.materialSource = "float4 preview;\n";
    REQUIRE(previews.Value()->Add(preview));
    REQUIRE(bench.shaders.table.Publish(previews.Value(),
                                        shader::DevelopmentMaterialChannel::NodePreviews));
    REQUIRE(bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Compiled);
    CHECK(bench.report.shaderCount == ResultShaders);
}

// 같은 묶음이 표에 다시 올라오면 결과를 기다리는 동안에도 수를 안다. 원문이 같은 묶음이 여럿이면 큰
// 수고, 실패가 섞이면 모른다.
TEST(MaterialShaderReport_CountsShadersOfTheSource) {
    ReportBench bench;
    Allocator& allocator = bench.shaders.allocator;
    auto bundles =
        SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
    REQUIRE(bundles);
    shader::MaterialShaderBundle bundle;
    bundle.formatId = ResultFormat;
    bundle.materialSource = ReportSource;
    Array<shader::ShaderBundleShaderCount> counts(allocator);
    uint64 ids[2] = {};
    for (uint8 index = 0; index < 2; ++index) {
        bundle.shaderSetId.bytes[0] = static_cast<uint8>(index + 1);
        ids[index] = shader::MaterialShaderBundleId(bundle.shaderSetId);
        REQUIRE(bundles.Value()->Add(bundle));
        REQUIRE(counts.TryPushBack({.bundleId = ids[index], .shaders = 10u + index}));
    }

    REQUIRE(bench.shaders.table.Publish(bundles.Value()));
    auto compiled = SharedPtr<shader::DevelopmentMaterialResults>::TryMake(allocator, allocator);
    REQUIRE(compiled && compiled.Value()->AddCompiled(ResultFormat, Move(counts)));
    REQUIRE(bench.shaders.table.PublishResults(compiled.Value(), 1) && bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Compiled);
    CHECK(bench.report.shaderCount == 11);

    REQUIRE(bench.shaders.table.Publish(bundles.Value()) && bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Pending);
    CHECK(bench.report.shaderCount == 11);

    auto broken = SharedPtr<shader::DevelopmentMaterialResults>::TryMake(allocator, allocator);
    Array<shader::ShaderBundleShaderCount> left(allocator);
    REQUIRE(broken && left.TryPushBack({.bundleId = ids[1], .shaders = 11}));
    REQUIRE(broken.Value()->AddCompiled(ResultFormat, Move(left)));
    REQUIRE(broken.Value()->AddFailure(ResultFormat, ids[0], ShaderBundleDropReason::JobFailed,
                                       Array<shader::ShaderDiagnostic>(allocator)));
    REQUIRE(bench.shaders.table.PublishResults(broken.Value(), 2) && bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Failed);
    CHECK(bench.report.shaderCount == 0);
}

TEST(MaterialShaderReport_LinesBecomeNodes) {
    ReportBench bench;
    REQUIRE(bench.shaders.Compile(ReportSource, ShaderBundleDropReason::JobFailed,
                                  "/Engine/Generated/Material.rsh:3:1: error: unknown value\n"
                                  "/Engine/Generated/Material.rsh:3:9: error: unknown value\n"
                                  "/Engine/Generated/Material.rsh:3:1: warning: slow\n"
                                  "/Engine/Generated/Material.rsh:2:1: error: unknown value\n"
                                  "/Engine/Generated/Material.rsh:1:1: error: unknown value\n"
                                  "/Engine/Generated/Material.rsh:4:6: error: unknown value\n"
                                  "/Engine/Lighting.rsh:7:2: error: bad call\n",
                                  true) &&
            bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Failed);
    const auto& errors = bench.report.errors;
    REQUIRE(errors.Size() == 4);
    CHECK(errors[0].node == SecondNode && errors[0].message.View() == "line 1: unknown value");
    CHECK(errors[1].node == FirstNode && errors[1].message.View() == "unknown value");
    CHECK(errors[2].node == Guid{} &&
          errors[2].message.View() == "/Engine/Generated/Material.rsh: unknown value");
    CHECK(errors[3].node == Guid{} &&
          errors[3].message.View() == "/Engine/Lighting.rsh(7): bad call");
    // 생성 원문의 줄이다. 되풀이한 줄은 하나이고, 같은 오류의 다른 줄은 모두 남는다. 엔진 셰이더의
    // 줄은 글에만 있다.
    REQUIRE(errors[0].marks.Size() == 1 && errors[1].marks.Size() == 1 &&
            errors[2].marks.Size() == 2);
    CHECK(errors[0].marks[0].line == 3 && errors[0].marks[0].column == 1);
    CHECK(errors[0].marks[0].message.View() == "unknown value");
    CHECK(errors[1].marks[0].line == 2);
    CHECK(errors[2].marks[0].line == 1 && errors[2].marks[1].line == 4 &&
          errors[2].marks[1].column == 6);
    CHECK(errors[3].marks.IsEmpty());
}

TEST(MaterialShaderReport_FailuresWithoutText) {
    ReportBench bench;
    REQUIRE(bench.shaders.Compile(ReportSource, ShaderBundleDropReason::JobFailed, {}, true) &&
            bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Failed);
    REQUIRE(bench.report.errors.Size() == 1);
    CHECK(bench.report.errors[0].node == Guid{});
    CHECK(!bench.report.errors[0].message.IsEmpty());

    // 켠 정점 입력이 없는 머티리얼은 오류가 아니다.
    REQUIRE(bench.shaders.Compile(ReportSource, ShaderBundleDropReason::NoShaders, {}, true) &&
            bench.Read());
    CHECK(bench.report.verdict == MaterialShaderVerdict::Compiled);
    CHECK(bench.report.errors.IsEmpty());
}

} // namespace material_shader_report_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
