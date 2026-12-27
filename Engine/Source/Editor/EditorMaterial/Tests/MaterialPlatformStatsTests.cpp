#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/PlatformStats/MaterialPlatformTranslation.h"
#include "MaterialPlatformTestBench.h"

#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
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
using editor::MaterialDerivedInstanceStats;

constexpr uint64 FirstDerivedId = 4330;

// bench의 머티리얼에서 파생한 인스턴스를 만들어 configure(MaterialInstance&)로 고친다. 부모가 없는
// 것도 만든다.
template <typename Configure>
ObjectHandle MakeDerived(DiagnosisBench& bench, StringView name, uint64 id, bool hasParent,
                         Configure&& configure) noexcept {
    if (!bench.nodes.MakeAsset<MaterialInstance>(name, id)) {
        return {};
    }

    ObjectRegistry& objects = bench.nodes.set->Registry();
    const ObjectHandle instance = RepresentativeOf(*bench.nodes.set, id);
    const bool isMade =
        WithBorrow<MaterialInstance>(objects, instance, [&](MaterialInstance& value) noexcept {
            configure(value);
            return !hasParent || objects
                                     .SetReference(bench.nodes.set->Access(), instance,
                                                   value.parent, bench.material)
                                     .IsOk();
        });
    return isMade && bench.nodes.set->MarkDirty(FixedId(id)) ? instance : ObjectHandle{};
}

// 가려 그리는 인스턴스 둘(셰이더가 같다)과 빛을 받지 않는 인스턴스 하나다.
bool AddDerived(PlatformStatsBench& bench) noexcept {
    for (uint64 index = 0; index < 3; ++index) {
        constexpr StringView Names[] = {"MI_First", "MI_Same", "MI_Unlit"};
        const ObjectHandle made = MakeDerived(bench.diagnosed, Names[index], FirstDerivedId + index,
                                              true, [index](MaterialInstance& value) noexcept {
                                                  if (index == 2) {
                                                      value.traitOverrides.shadingModel =
                                                          material::ShadingModelPreset::Unlit;
                                                  } else {
                                                      value.traitOverrides.blendMode =
                                                          BlendMode::Masked;
                                                  }
                                              });
        if (made.IsNull() || !bench.derived.TryPushBack(FixedId(FirstDerivedId + index))) {
            return false;
        }
    }

    return true;
}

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

    CHECK(choice.DerivedInstances() == MaterialDerivedInstanceStats::Ignore);
    const uint64 revision = choice.Revision();
    REQUIRE(choice.SetDerivedInstances(MaterialDerivedInstanceStats::Show));
    CHECK(choice.DerivedInstances() == MaterialDerivedInstanceStats::Show);
    CHECK(choice.Revision() > revision);
    CHECK(choice.SetDerivedInstances(static_cast<MaterialDerivedInstanceStats>(3)).Error() ==
          ErrorCode::InvalidArgument);
    choice.BeginTrial();
    CHECK(choice.DerivedInstances() == MaterialDerivedInstanceStats::Ignore);
    choice.EndTrial();
    CHECK(choice.DerivedInstances() == MaterialDerivedInstanceStats::Show);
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
    CHECK(bench.Columns()[0].materialName.View() == "M_Diagnosed");
    CHECK(bench.stats->View().checked.IsEmpty());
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

// 고르면 파생 인스턴스마다 열이 생긴다. 셰이더가 앞의 인스턴스와 같으면 뺀다. 인스턴스만 쓰는
// 셰이더도 행이 된다.
TEST(MaterialPlatformStats_ShowsDerivedInstances) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok && AddDerived(bench) && bench.Settle());
    CHECK(bench.Columns().Size() == 2 && bench.stats->TranslationCount() == 2);

    REQUIRE(bench.choice.SetDerivedInstances(MaterialDerivedInstanceStats::Show));
    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() == 2 + 8);
    REQUIRE(bench.Columns().Size() == 6 && bench.stats->View().checked.IsEmpty());
    constexpr StringView Names[] = {"M_Diagnosed", "MI_0", "MI_2"};
    for (usize index = 0; index < bench.Columns().Size(); ++index) {
        const MaterialPlatformColumn& column = bench.Columns()[index];
        CHECK(column.materialName.View() == Names[index % 3]);
        CHECK(column.platform->facts.FormatId() == (index < 3 ? PlatformD3D12 : PlatformGles));
        REQUIRE(column.request && !column.HasErrors());
        // 저마다 자기 셰이더만 묻는다. 빛을 받지 않는 인스턴스의 픽셀 셰이더는 다른 행이다.
        CHECK(column.request->slots.Size() == 2);
        REQUIRE(column.rows.Size() == 2);
        CHECK(column.rows[0] == (index % 3 == 2 ? 2 : 0) && column.rows[1] == 1);
    }

    REQUIRE(bench.stats->View().shaders.Size() == 3);
    CHECK(bench.stats->View().shaders[2].name.Source() == "Stationary surface");
    REQUIRE(bench.AnswerAll(70) != 0 && bench.Settle());
    CHECK(!bench.IsWorking());

    // 끄면 머티리얼만 남는다.
    REQUIRE(bench.choice.SetDerivedInstances(MaterialDerivedInstanceStats::Ignore));
    REQUIRE(bench.Settle());
    CHECK(bench.Columns().Size() == 2);
}

// 오류만 알리는 방법이면 파생 인스턴스의 열은 표에 없고 셰이더는 묻는다.
TEST(MaterialPlatformStats_ChecksDerivedInstances) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok && AddDerived(bench));
    REQUIRE(bench.choice.SetDerivedInstances(MaterialDerivedInstanceStats::Compile));
    REQUIRE(bench.Settle());
    REQUIRE(bench.Columns().Size() == 2 && bench.stats->View().checked.Size() == 4);
    CHECK(bench.Columns()[0].subject == 0 && bench.Columns()[1].subject == 0);
    for (const MaterialPlatformColumn& column : bench.stats->View().checked) {
        CHECK(column.subject != 0 && column.IsWaiting());
    }

    REQUIRE(bench.AnswerAll(0, shader::MaterialShaderSlotStatus::Failed) != 0 && bench.Settle());
    for (const MaterialPlatformColumn& column : bench.stats->View().checked) {
        CHECK(!column.shaderErrors.IsEmpty());
    }
}

// 색인이 바뀌면 목록만 다시 읽는다. 목록이 같으면 번역하지 않는다.
TEST(MaterialPlatformStats_RelistsWhenTheIndexChanges) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok && AddDerived(bench));
    REQUIRE(bench.choice.SetDerivedInstances(MaterialDerivedInstanceStats::Show));
    REQUIRE(bench.Settle() && bench.AnswerAll(70) != 0 && bench.Settle());
    REQUIRE(!bench.IsWorking());
    const uint32 before = bench.stats->TranslationCount();
    REQUIRE(bench.diagnosed.nodes.MakeAsset<MaterialInstance>("MI_Other", FirstDerivedId + 10));
    CHECK(bench.IsWorking());
    bench.now += MaterialPlatformStats::RestartIntervalNanoseconds;
    CHECK(bench.stats->NeedsFrames(bench.revision, bench.document, true, true, bench.now));
    bench.Update();
    CHECK(!bench.IsWorking() && bench.stats->TranslationCount() == before);

    REQUIRE(bench.derived.TryRemoveAt(2));
    REQUIRE(bench.diagnosed.nodes.MakeAsset<MaterialInstance>("MI_Another", FirstDerivedId + 11));
    bench.now += MaterialPlatformStats::RestartIntervalNanoseconds;
    REQUIRE(bench.Settle());
    CHECK(bench.stats->TranslationCount() > before);
    CHECK(bench.Columns().Size() == 4 && bench.stats->View().shaders.Size() == 2);
}

// 파생 인스턴스를 고치면 간격 뒤에 다시 한다. 열지 못한 인스턴스는 자기 열의 오류다.
TEST(MaterialPlatformStats_FollowsDerivedInstances) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok && AddDerived(bench));
    REQUIRE(bench.choice.SetDerivedInstances(MaterialDerivedInstanceStats::Show));
    REQUIRE(bench.Settle() && bench.AnswerAll(70) != 0 && bench.Settle());
    REQUIRE(!bench.IsWorking());
    const uint32 before = bench.stats->TranslationCount();
    EditorPackageSet& packages = *bench.diagnosed.nodes.set;
    REQUIRE(WithBorrow<MaterialInstance>(packages.Registry(),
                                         RepresentativeOf(packages, FirstDerivedId + 1),
                                         [](MaterialInstance& value) noexcept {
                                             value.traitOverrides.twoSided = true;
                                             return true;
                                         }));
    REQUIRE(packages.MarkDirty(FixedId(FirstDerivedId + 1)));
    CHECK(bench.IsWorking());
    bench.Update();
    CHECK(bench.stats->TranslationCount() == before);
    bench.now += MaterialPlatformStats::RestartIntervalNanoseconds;
    REQUIRE(bench.Settle());
    // 이제 셰이더가 달라 셋이 모두 보인다.
    CHECK(bench.Columns().Size() == 8);

    REQUIRE(bench.derived.TryPushBack(FixedId(AbsentAssetId)));
    bench.NoteEdit();
    REQUIRE(bench.Settle());
    REQUIRE(bench.Columns().Size() == 10);
    CHECK(bench.Columns()[4].IsBroken() && bench.Columns()[4].HasErrors());
    CHECK(!bench.Columns()[0].HasErrors() && !bench.Columns()[5].HasErrors());
}

// 인스턴스는 부모의 그래프를 자기 속성으로 번역한다. 부모가 없으면 까닭이 오류로 남는다.
TEST(MaterialPlatformTranslation_ReadsInstances) {
    PlatformStatsBench bench;
    REQUIRE(bench.ok);
    DiagnosisBench& diagnosed = bench.diagnosed;
    Allocator& allocator = diagnosed.nodes.env.allocator;
    const ObjectHandle unlit = MakeDerived(
        diagnosed, "MI_Unlit", FirstDerivedId, true, [](MaterialInstance& value) noexcept {
            value.traitOverrides.shadingModel = material::ShadingModelPreset::Unlit;
        });
    const ObjectHandle orphan = MakeDerived(diagnosed, "MI_Orphan", FirstDerivedId + 1, false,
                                            [](MaterialInstance&) noexcept {});
    REQUIRE(!unlit.IsNull() && !orphan.IsNull());
    editor::MaterialPlatformSources sources{.packages = *diagnosed.nodes.set,
                                            .index = diagnosed.nodes.project.index,
                                            .catalog = diagnosed.nodes.catalog,
                                            .material = unlit,
                                            .platforms = bench.platforms};
    const Result<ObjectHandle> root = editor::FindMaterialPlatformRoot(allocator, sources);
    REQUIRE(root);
    CHECK(root.Value() == diagnosed.material);
    rocks::MaterialPlatformStatistics statistics(allocator);
    Array<String> errors(allocator);
    Array<MaterialPlatformShader> shaders(allocator);
    REQUIRE(editor::TranslateMaterialPlatform(allocator, sources, bench.Platform(PlatformD3D12),
                                              MaterialQualityLevel::High, statistics, errors,
                                              &shaders));
    CHECK(statistics.IsReady() && errors.IsEmpty());
    REQUIRE(!shaders.IsEmpty());
    CHECK(shaders[0].name.Source() == "Stationary surface");

    sources.material = orphan;
    CHECK(!editor::FindMaterialPlatformRoot(allocator, sources));
    rocks::MaterialPlatformStatistics none(allocator);
    REQUIRE(editor::TranslateMaterialPlatform(allocator, sources, bench.Platform(PlatformD3D12),
                                              MaterialQualityLevel::High, none, errors));
    CHECK(!none.IsReady() && errors.Size() == 1);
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
