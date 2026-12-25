#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformTestBench.h"

#include <MaterialSchema/MaterialTraitEnums.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderType.h>
#include <TestSupport/Test.h>
#include <UiRender/UiShaderTypes.h>

// Platform Stats의 형식, 고르기, 대표 셰이더, 모델의 시험이다(Docs/Design/MaterialEditor 14.6절
// MED93·MED98–MED100).
namespace material_platform_stats_tests_file {

using namespace material_platform_test;

// 갈래의 차례이고 갈래 안은 이름 표의 차례다. 모르는 형식은 id가 이름이고 갈래는 사실에서 정한다.
TEST(MaterialPlatforms_ListsTheFormats) {
    SystemAllocator allocator;
    const SharedPtr<const MaterialPlatforms> platforms = MakeTestPlatforms(allocator);
    REQUIRE(platforms);
    constexpr StringView Expected[] = {PlatformD3D11, PlatformD3D12, PlatformVulkan,
                                       PlatformGles,  PlatformIos,   PlatformConsole};
    constexpr usize Count = sizeof(Expected) / sizeof(Expected[0]);
    REQUIRE(platforms->items.Size() == Count);
    for (usize index = 0; index < Count; ++index) {
        CHECK(platforms->items[index].facts.FormatId() == Expected[index]);
    }

    const MaterialPlatform& d3d12 = platforms->items[1];
    CHECK(d3d12.category == MaterialPlatformCategory::Desktop);
    CHECK(ShownText(allocator, MaterialPlatformLabel(d3d12)).View() == "DirectX SM6");
    const MaterialPlatform& console = platforms->items[5];
    CHECK(console.category == MaterialPlatformCategory::Console);
    CHECK(ShownText(allocator, MaterialPlatformLabel(console)).View() == PlatformConsole);
    CHECK(platforms->items[4].category == MaterialPlatformCategory::Ios);

    // 처음에는 렌더러의 형식과 데스크톱에서 도는 모바일 형식이 보인다.
    for (const MaterialPlatform& platform : platforms->items) {
        const StringView id = platform.facts.FormatId();
        CHECK(platform.isShownByDefault == (id == PlatformD3D12 || id == PlatformGles));
        CHECK(platform.canCompile == (id != PlatformIos && id != PlatformConsole));
    }

    const material::MaterialTranslationTarget mobile =
        platforms->TargetOf(platforms->items[3], MaterialQualityLevel::Low);
    CHECK(mobile.isMobile && mobile.isPc && mobile.quality == MaterialQualityLevel::Low);

    editor::MaterialPlatformsDesc desc;
    desc.renderPaths = PlatformRenderPaths;
    CHECK(!editor::MakeMaterialPlatforms(allocator, desc));
}

// 처음 값과 다른 것만 자기 목록에 든다. 만들 수 없는 형식은 켤 수 없다.
TEST(MaterialPlatformChoice_TogglesFormatsAndQualities) {
    SystemAllocator allocator;
    const SharedPtr<const MaterialPlatforms> platforms = MakeTestPlatforms(allocator);
    REQUIRE(platforms);
    MaterialPlatformChoice choice(allocator);
    const MaterialPlatform& drawn = *FindTestPlatform(*platforms, PlatformD3D12);
    const MaterialPlatform& other = *FindTestPlatform(*platforms, PlatformVulkan);
    const MaterialPlatform& absent = *FindTestPlatform(*platforms, PlatformIos);
    CHECK(choice.IsShown(drawn) && !choice.IsShown(other) && !choice.IsShown(absent));

    const uint64 first = choice.Revision();
    REQUIRE(choice.Show(drawn, true));
    CHECK(choice.Revision() == first);
    REQUIRE(choice.Show(drawn, false) && choice.Show(other, true));
    CHECK(!choice.IsShown(drawn) && choice.IsShown(other));
    CHECK(choice.Revision() > first);
    REQUIRE(choice.Show(drawn, true) && choice.Show(other, false));
    CHECK(choice.IsShown(drawn) && !choice.IsShown(other));
    CHECK(choice.Show(absent, true).Error() == ErrorCode::Unsupported);
    CHECK(!choice.IsShown(absent));

    for (const MaterialQualityLevel quality : editor::MaterialPlatformQualities) {
        CHECK(choice.IsShown(quality) == (quality == MaterialQualityLevel::High));
        REQUIRE(choice.Show(quality, true));
        CHECK(choice.IsShown(quality));
        const uint64 revision = choice.Revision();
        REQUIRE(choice.Show(quality, true));
        CHECK(choice.Revision() == revision);
        REQUIRE(choice.Show(quality, false));
        CHECK(!choice.IsShown(quality));
    }

    CHECK(choice.Show(MaterialQualityLevel::None, true).Error() == ErrorCode::InvalidArgument);
}

// 시험 삼아 고른 것은 처음 값에서 시작하고, 끝나면 앞의 값으로 돌아간다.
TEST(MaterialPlatformChoice_TrialKeepsTheChoice) {
    SystemAllocator allocator;
    const SharedPtr<const MaterialPlatforms> platforms = MakeTestPlatforms(allocator);
    REQUIRE(platforms);
    MaterialPlatformChoice choice(allocator);
    const MaterialPlatform& drawn = *FindTestPlatform(*platforms, PlatformD3D12);
    REQUIRE(choice.Show(drawn, false) && choice.Show(MaterialQualityLevel::High, false));
    const uint64 before = choice.Revision();
    choice.BeginTrial();
    CHECK(choice.Revision() > before);
    CHECK(choice.IsShown(drawn) && choice.IsShown(MaterialQualityLevel::High));
    REQUIRE(choice.Show(MaterialQualityLevel::Low, true) &&
            choice.Show(*FindTestPlatform(*platforms, PlatformVulkan), true));
    CHECK(choice.IsShown(MaterialQualityLevel::Low));
    choice.EndTrial();
    CHECK(!choice.IsShown(drawn) && !choice.IsShown(MaterialQualityLevel::High));
    CHECK(!choice.IsShown(MaterialQualityLevel::Low) &&
          !choice.IsShown(*FindTestPlatform(*platforms, PlatformVulkan)));
    const uint64 ended = choice.Revision();
    choice.EndTrial();
    CHECK(choice.Revision() == ended);
}

// 영역마다의 행이고, 정점 입력은 쓰는 것만 더한다. 행의 모든 타입은 등록부에 있다.
TEST(MaterialPlatformShaders_FollowTheDomain) {
    SystemAllocator allocator;
    Array<MaterialPlatformShader> shaders(allocator);
    const auto isRegistered = [](uint64 type) noexcept {
        for (const Span<const shader::ShaderTypeDesc* const> list :
             {render::RendererShaderTypes(), ui::UiShaderTypes()}) {
            for (const shader::ShaderTypeDesc* desc : list) {
                if (shader::ShaderTypeNameHash(desc->name) == type) {
                    return true;
                }
            }
        }

        return false;
    };

    struct Case {
        MaterialDomain domain;
        usize rows;
    };

    constexpr Case Cases[] = {
        {MaterialDomain::Surface, 2},       {MaterialDomain::DeferredDecal, 2},
        {MaterialDomain::LightFunction, 1}, {MaterialDomain::Volume, 3},
        {MaterialDomain::PostProcess, 1},   {MaterialDomain::UserInterface, 2},
    };
    for (const Case& item : Cases) {
        material::MaterialTraitsDesc traits;
        traits.domain = item.domain;
        REQUIRE(editor::CollectMaterialPlatformShaders(traits, {}, shaders));
        CHECK(shaders.Size() == item.rows);
        for (const MaterialPlatformShader& shader : shaders) {
            CHECK(shader.slot.types[0] != 0);
            for (const uint64 type : shader.slot.types) {
                CHECK(type == 0 || isRegistered(type));
            }
        }
    }

    material::MaterialTraitsDesc traits;
    const shader::VertexInputTypeId skinned[] = {render::SkinnedMeshMorphVertexInputName.hash,
                                                 render::TerrainVertexInputName.hash};
    REQUIRE(editor::CollectMaterialPlatformShaders(traits, skinned, shaders));
    REQUIRE(shaders.Size() == 4);
    CHECK(shaders[0].stage == MaterialPlatformStage::Pixel);
    CHECK(shaders[0].name.Source() == "Dynamically lit object");
    CHECK(shaders[1].name.Source() == "Static Mesh");
    // morph만 쓰는 머티리얼도 스켈레탈 메시의 행이고, 물을 때는 있는 입력을 쓴다.
    CHECK(shaders[2].name.Source() == "Skeletal Mesh");
    CHECK(shaders[2].slot.vertexInputType == render::SkinnedMeshMorphVertexInputName.hash);
    CHECK(shaders[3].name.Source() == "Terrain");

    traits.shadingModel = material::ShadingModelPreset::Unlit;
    REQUIRE(editor::CollectMaterialPlatformShaders(traits, {}, shaders));
    CHECK(shaders[0].name.Source() == "Stationary surface");
}

// 보일 때만 번역하고 프레임마다 열 하나다. 다 번역한 뒤 한꺼번에 바뀌고 요청을 올린다.
TEST(MaterialPlatformStats_TranslatesAColumnEachFrame) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok);
    CHECK(!bench.stats->NeedsFrames(bench.revision, bench.document, true, false, bench.now));
    bench.Update(false);
    CHECK(bench.stats->TranslationCount() == 0);
    // 아직 진단하지 않은 문서와 끄는 중인 문서는 읽지 않는다.
    bench.stats->Update(0, bench.document, true, true, bench.now);
    CHECK(bench.stats->TranslationCount() == 0);
    bench.Update(true, false);
    CHECK(bench.stats->TranslationCount() == 0);

    REQUIRE(bench.stats->NeedsFrames(bench.revision, bench.document, true, true, bench.now));
    const uint64 before = bench.stats->Revision();
    bench.Update();
    CHECK(bench.stats->TranslationCount() == 1);
    CHECK(bench.stats->Revision() == before && bench.Columns().IsEmpty());
    CHECK(!bench.table.Next());
    bench.Update();
    CHECK(bench.stats->TranslationCount() == 2);
    REQUIRE(bench.Columns().Size() == 2);
    CHECK(bench.stats->Revision() > before);
    CHECK(bench.stats->View().materialName == "M_Diagnosed");
    CHECK(bench.stats->View().hasPlatform && bench.stats->View().hasQuality);
    CHECK(bench.stats->View().shaders.Size() == 2);
    CHECK(bench.Columns()[0].platform->facts.FormatId() == PlatformD3D12);
    CHECK(bench.Columns()[1].platform->facts.FormatId() == PlatformGles);
    for (const MaterialPlatformColumn& column : bench.Columns()) {
        CHECK(!column.IsBroken() && !column.HasErrors() && column.IsWaiting());
        CHECK(column.quality == MaterialQualityLevel::High);
        CHECK(column.request->slots.Size() == 2);
        CHECK(column.request->renderPaths == PlatformRenderPaths);
    }

    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == 2 && bench.IsWorking());
}

// 답이 오면 열에 붙는다. 가려지면 요청을 거두고 다시 보이면 올린다.
TEST(MaterialPlatformStats_ReadsTheAnswers) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok && bench.Settle());
    const uint64 waiting = bench.stats->Revision();
    REQUIRE(bench.AnswerAll(70) == 2);
    REQUIRE(bench.Settle());
    CHECK(bench.stats->Revision() > waiting && !bench.IsWorking());
    for (const MaterialPlatformColumn& column : bench.Columns()) {
        REQUIRE(column.answer);
        CHECK(column.answer->report.slots[0].statistics.instructions == 70);
        CHECK(!column.HasErrors());
    }

    REQUIRE(bench.stats->NeedsFrames(bench.revision, bench.document, true, false, bench.now));
    bench.Update(false);
    CHECK(!bench.stats->NeedsFrames(bench.revision, bench.document, true, false, bench.now));
    CHECK(!bench.table.Find(*bench.Columns()[0].request));
    CHECK(bench.Columns()[0].answer);

    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == 2);
    CHECK(bench.AnswerAll(70) == 2);
}

// 편집이 이어지면 간격마다 한 번 시작하고, 고른 것을 바꾸면 바로 시작한다. 바뀌지 않은 셰이더의
// 답은 그대로 쓴다.
TEST(MaterialPlatformStats_RestartsAtIntervals) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok && bench.Settle());
    REQUIRE(bench.AnswerAll(70) == 2 && bench.Settle());
    ++bench.revision;
    bench.now += MaterialPlatformStats::RestartIntervalNanoseconds - 1;
    bench.Update();
    CHECK(bench.stats->TranslationCount() == 2);
    ++bench.now;
    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == 4);
    CHECK(!bench.table.Next() && !bench.IsWorking());

    REQUIRE(bench.choice.Show(bench.Platform(PlatformGles), false));
    REQUIRE(bench.choice.Show(MaterialQualityLevel::Low, true));
    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == 6);
    REQUIRE(bench.Columns().Size() == 2);
    CHECK(bench.Columns()[0].quality == MaterialQualityLevel::Low);
    CHECK(bench.Columns()[1].quality == MaterialQualityLevel::High);
    // 품질을 읽지 않는 머티리얼이라 셰이더가 같다.
    CHECK(bench.Columns()[0].answer && bench.Columns()[1].answer);

    REQUIRE(bench.choice.Show(bench.Platform(PlatformD3D12), false));
    REQUIRE(bench.Settle());
    CHECK(bench.Columns().IsEmpty());
    CHECK(!bench.stats->View().hasPlatform && bench.stats->View().hasQuality);
}

// 번역하는 중에 그래프가 바뀌면 처음부터 다시 한다. 편집이 끊이지 않아도 한도 뒤에는 끝나고, 남은
// 변경은 다음 간격에 읽는다.
TEST(MaterialPlatformStats_RestartsWhenTheGraphChanges) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok);
    bench.Update();
    CHECK(bench.stats->TranslationCount() == 1);
    for (uint32 restart = 0; restart < MaterialPlatformStats::MaximumRestarts; ++restart) {
        ++bench.revision;
        bench.Update();
        CHECK(bench.Columns().IsEmpty());
    }

    CHECK(bench.stats->TranslationCount() == 1 + MaterialPlatformStats::MaximumRestarts);
    ++bench.revision;
    bench.Update();
    CHECK(bench.stats->TranslationCount() == 2 + MaterialPlatformStats::MaximumRestarts);
    REQUIRE(bench.Columns().Size() == 2);
    REQUIRE(bench.AnswerAll(70) == 2 && bench.Settle());
    CHECK(bench.IsWorking());

    bench.now += MaterialPlatformStats::RestartIntervalNanoseconds;
    REQUIRE(bench.Settle());
    CHECK(!bench.IsWorking());
}

// 진단하지 않은 편집(Live Update가 꺼짐)은 새로 시작하게 하지 않지만, 번역하는 중이면 처음부터 다시
// 한다. 한도를 넘겨 섞였을 수 있는 결과는 간격이 지나면 다시 한다.
TEST(MaterialPlatformStats_DoesNotMixGraphs) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok);
    bench.Update();
    CHECK(bench.stats->TranslationCount() == 1);
    ++bench.document;
    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == 3);
    REQUIRE(bench.AnswerAll(70) == 2 && bench.Settle());
    CHECK(!bench.IsWorking());

    ++bench.document;
    bench.now += MaterialPlatformStats::RestartIntervalNanoseconds;
    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == 3 && !bench.IsWorking());

    // 고른 것을 바꾼 것은 다시 시작한 횟수에 들지 않는다.
    REQUIRE(bench.choice.Show(MaterialQualityLevel::Low, true));
    bench.Update();
    REQUIRE(bench.choice.Show(MaterialQualityLevel::Low, false));
    bench.Update();
    uint32 translations = bench.stats->TranslationCount();
    for (uint32 restart = 0; restart < MaterialPlatformStats::MaximumRestarts; ++restart) {
        ++bench.document;
        bench.Update();
    }

    ++bench.document;
    bench.Update();
    translations += MaterialPlatformStats::MaximumRestarts + 1;
    CHECK(bench.stats->TranslationCount() == translations);
    CHECK(bench.IsWorking());

    bench.now += MaterialPlatformStats::RestartIntervalNanoseconds;
    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == translations + 2);
    REQUIRE(bench.AnswerAll(70) == 0 || bench.Settle());
    CHECK(!bench.IsWorking());
}

// 번역 오류는 노드 이름과 함께 열에 남고 셰이더를 묻지 않는다. 셰이더 오류는 답에서 읽는다.
TEST(MaterialPlatformStats_KeepsTheErrors) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok);
    DiagnosisBench& diagnosed = bench.diagnosed;
    REQUIRE(diagnosed.Add(DiagnosedNormalize, "Material.Normalize") &&
            diagnosed.Wire(DiagnosedNormalize, diagnosed.nodes.Intern("Result"), DiagnosedOutput,
                           diagnosed.nodes.Intern(EmissivePin)));
    REQUIRE(bench.Settle());
    REQUIRE(bench.Columns().Size() == 2);
    CHECK(!bench.table.Next() && !bench.IsWorking());
    for (const MaterialPlatformColumn& column : bench.Columns()) {
        CHECK(column.IsBroken() && !column.request);
        REQUIRE(!column.errors.IsEmpty());
        CHECK(column.errors[0].View().StartsWith("Normalize: "));
    }

    REQUIRE(diagnosed.Remove(DiagnosedNormalize) &&
            diagnosed.Change([](nodegraph::Graph& graph) noexcept {
                graph.edges.Clear();
                return true;
            }) &&
            diagnosed.AddCustom(BrokenCode));
    bench.NoteEdit();
    REQUIRE(bench.Settle());
    REQUIRE(bench.Columns().Size() == 2 && !bench.Columns()[0].IsBroken());
    const uint32 line = material_shader_result_test::LineOf(
        bench.Columns()[0].statistics.source.View(), BrokenCode);
    REQUIRE(line != 0);
    StringBuilder<> text(diagnosed.nodes.env.allocator);
    REQUIRE(text.TryAppendFormat("/Engine/Generated/Material.rsh:{}:8: error: broken\n", line));
    REQUIRE(bench.AnswerAll(0, shader::MaterialShaderSlotStatus::Failed, text.View()) == 2);
    REQUIRE(bench.Settle());
    // 두 칸의 같은 오류는 한 줄이다.
    REQUIRE(bench.Columns()[0].shaderErrors.Size() == 1);
    CHECK(bench.Columns()[0].errors.IsEmpty() && bench.Columns()[0].HasErrors());
    CHECK(bench.Columns()[0].shaderErrors[0].View().EndsWith(": broken"));
}

// 까닭을 적지 않은 실패도 알린다. 멈춘 뒤에는 요청도 일도 없고 결과는 남는다.
TEST(MaterialPlatformStats_StopsAndKeepsTheResult) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok && bench.Settle());
    REQUIRE(bench.AnswerAll(0, shader::MaterialShaderSlotStatus::Failed) == 2);
    REQUIRE(bench.Settle());
    CHECK(!bench.Columns()[0].shaderErrors.IsEmpty());

    bench.NoteEdit();
    bench.stats->Stop();
    CHECK(!bench.stats->NeedsFrames(bench.revision, bench.document, true, true, bench.now));
    bench.Update();
    CHECK(bench.stats->TranslationCount() == 2 && bench.Columns().Size() == 2);
    CHECK(!bench.table.Next() && !bench.table.Find(*bench.Columns()[0].request));
    bench.stats->Stop();
}

} // namespace material_platform_stats_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
