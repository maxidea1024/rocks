#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Code/MaterialCodeTab.h"
#include "../Private/MaterialSelfCheckMenus.h"
#include "../Private/PlatformStats/MaterialPlatformCode.h"
#include "MaterialPlatformTestBench.h"

#include <EditorMaterial/MaterialEditorIds.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Code/CodeEditor.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/Accessibility/AccessibleArgument.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>

// HLSL Code 탭에서 형식과 품질을 고르는 시험이다(Docs/Design/MaterialEditor 14.6a절 MED96).
namespace material_platform_code_tests_file {

using namespace material_platform_test;
using editor::FindMenuRow;
using editor::MaterialCodeTab;
using editor::MaterialPlatformCode;
using editor::MaterialPlatformSources;

// Low 품질에서만 쓰는 코드다.
constexpr StringView LowCode = "return 0.125;";
constexpr StringView QualitySwitchType = "Material.QualitySwitch";
constexpr Vec2 PlatformCodeViewport{600, 300};

// 복사한 글이다.
String* platformCodeClipboard = nullptr;

Result<void> PlatformCodeClipboardWrite(StringView text) noexcept {
    return platformCodeClipboard->TryAssign(text);
}

struct PlatformCodeBench {
    PlatformCodeBench() noexcept : clipboard(diagnosed.nodes.env.allocator) {
        platformCodeClipboard = &clipboard;
        ok = Make();
    }

    ~PlatformCodeBench() {
        app.SetRoot({});
        if (tab) {
            tab->Stop();
        }

        platformCodeClipboard = nullptr;
    }

    // Low면 Custom, 아니면 Constant가 Emissive로 간다.
    bool Make() noexcept {
        Allocator& allocator = diagnosed.nodes.env.allocator;
        platforms = MakeTestPlatforms(allocator);
        if (!diagnosed.ok || !platforms) {
            return false;
        }

        const Name result = diagnosed.nodes.Intern("Result");
        if (!diagnosed.Add(DiagnosedConstant, "Material.Constant") ||
            !diagnosed.Add(DiagnosedCustom, "Material.CustomHlsl",
                           diagnosed.CustomRecord(LowCode)) ||
            !diagnosed.Add(DiagnosedLoose, QualitySwitchType) ||
            !diagnosed.Wire(DiagnosedConstant, result, DiagnosedLoose,
                            diagnosed.nodes.Intern("Default")) ||
            !diagnosed.Wire(DiagnosedCustom, result, DiagnosedLoose,
                            diagnosed.nodes.Intern("Low")) ||
            !diagnosed.Wire(DiagnosedLoose, result, DiagnosedOutput,
                            diagnosed.nodes.Intern(EmissivePin))) {
            return false;
        }

        auto text = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto model = UniquePtr<MaterialPlatformCode>::TryMake(
            allocator, allocator,
            MaterialPlatformSources{.packages = *diagnosed.nodes.set,
                                    .index = diagnosed.nodes.project.index,
                                    .catalog = diagnosed.nodes.catalog,
                                    .material = diagnosed.material,
                                    .platforms = platforms,
                                    .titles = diagnosed.titles.Get()});
        auto made = SharedPtr<MaterialCodeTab>::TryMake(allocator, allocator);
        auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
        if (!text || !model || !made || !area) {
            return false;
        }

        shaper = text.Value();
        code = Move(model.Value());
        tab = Move(made.Value());
        docks = Move(area.Value());
        docks->SetTextShaper(shaper);
        if (!tab->Start({.diagnosis = diagnosed.diagnosis.Get(),
                         .platformCode = code.Get(),
                         .shaper = shaper,
                         .platform = {.writeClipboardText = &PlatformCodeClipboardWrite}})) {
            return false;
        }

        tab->SetDocks(docks);
        constexpr TextLiteral Title = Invariant("Code");
        auto spawner = ui::MakeDockTabSpawner(allocator, shaper, Title, tab->Content());
        // 메뉴는 위에 있는 Overlay에 뜬다.
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!overlay || !overlay.Value()->TryAddChild(docks)) {
            return false;
        }

        app.SetRoot(overlay.Value());
        return spawner &&
               docks->RegisterSpawner(editor::MaterialEditorHlslCodeTab, Text(Title), {},
                                      ui::DockRole::Panel, true, true, Move(spawner.Value()));
    }

    // 다시 진단하고 고른 형식의 코드와 탭을 갱신한다.
    bool Refresh() noexcept {
        const bool updated = diagnosed.diagnosis->Update().IsOk();
        ++revision;
        Follow();
        return updated;
    }

    void Follow() noexcept {
        code->Update(revision, true, true);
        tab->Update(true);
    }

    const MaterialPlatform* Platform(StringView id) const noexcept {
        return FindTestPlatform(*platforms, id);
    }

    String Shown() noexcept {
        String text(diagnosed.nodes.env.allocator);
        CHECK(tab->Editor()->View().Document().CopyText(text));
        return text;
    }

    DiagnosisBench diagnosed;
    ui::Application app{diagnosed.nodes.env.allocator};
    String clipboard;
    SharedPtr<const MaterialPlatforms> platforms;
    SharedPtr<ui::TextShaper> shaper;
    UniquePtr<MaterialPlatformCode> code;
    SharedPtr<ui::DockManager> docks;
    SharedPtr<MaterialCodeTab> tab;
    uint64 revision = 0;
    bool ok = false;
};

// 고른 뒤 읽을 수 있고 보일 때 한 번 번역한다. 같은 것을 다시 골라도 다시 번역하지 않는다.
TEST(MaterialPlatformCode_TranslatesTheChoice) {
    PlatformCodeBench bench;
    REQUIRE(bench.ok);
    MaterialPlatformCode& code = *bench.code;
    CHECK(!code.IsPending() && !code.NeedsFrames(1, true, true));
    const uint64 first = code.Revision();
    code.Choose(bench.Platform(PlatformVulkan), MaterialQualityLevel::Low);
    CHECK(code.IsPending());
    CHECK(!code.NeedsFrames(0, true, true) && !code.NeedsFrames(1, false, true) &&
          !code.NeedsFrames(1, true, false));
    code.Update(1, true, false);
    CHECK(code.IsPending() && code.Revision() == first);

    REQUIRE(code.NeedsFrames(1, true, true));
    code.Update(1, true, true);
    CHECK(!code.IsPending() && code.Revision() > first && code.Errors().IsEmpty());
    CHECK(material_shader_result_test::LineOf(code.Source(), LowCode) != 0);
    const uint64 translated = code.Revision();
    code.Choose(bench.Platform(PlatformVulkan), MaterialQualityLevel::Low);
    code.Update(1, true, true);
    CHECK(!code.IsPending() && code.Revision() == translated);

    code.Choose(bench.Platform(PlatformVulkan), MaterialQualityLevel::High);
    code.Update(1, true, true);
    CHECK(!code.Source().IsEmpty() &&
          material_shader_result_test::LineOf(code.Source(), LowCode) == 0);
    REQUIRE(code.NeedsFrames(2, true, true));
    code.Stop();
    CHECK(!code.NeedsFrames(2, true, true));
}

// 콤보에서 고르면 그 코드가 보이고 복사된다. 처음 값으로 돌아오면 오류 줄이 다시 보인다.
TEST(MaterialCodeTab_ChoosesAPlatform) {
    PlatformCodeBench bench;
    REQUIRE(bench.ok && bench.Refresh());
    ui::ActionButton& combo = *bench.tab->PlatformButton();
    CHECK(combo.GetText() == "Same as Stats");
    const StringView source = bench.diagnosed.diagnosis->ShaderSource();
    REQUIRE(bench.Shown().View() == source);
    CHECK(material_shader_result_test::LineOf(source, LowCode) == 0);
    REQUIRE(bench.diagnosed.shaders.Compile(source, "#pragma once") && bench.Refresh());
    REQUIRE(bench.tab->Editor()->View().Diagnostics().Size() == 1);

    REQUIRE(bench.docks->OpenTab(editor::MaterialEditorHlslCodeTab));
    const auto frame = [&bench]() noexcept {
        return static_cast<bool>(
            bench.app.UpdatePaintCache(ui::Geometry::Root(PlatformCodeViewport, {}), 1));
    };
    REQUIRE(frame() && combo.Open() && frame());
    ui::MenuRow* same = FindMenuRow(combo.MenuContent(), "Same as Stats");
    // 이 컴퓨터에서 컴파일할 수 없는 형식도 고를 수 있다.
    ui::MenuRow* platform = FindMenuRow(combo.MenuContent(), "iOS Metal Mobile");
    REQUIRE(same != nullptr && platform != nullptr);
    CHECK(same->IsChecked() && !platform->IsChecked() && platform->IsEnabled());
    REQUIRE(platform->Open());
    ui::MenuRow* low = FindMenuRow(platform->MenuContent(), "Low Quality");
    REQUIRE(low != nullptr);
    CHECK(!low->IsChecked());
    low->Invoke();
    combo.Close();
    CHECK(combo.GetText() == "iOS Metal Mobile, Low Quality");
    // 번역하기 전에는 앞의 코드가 남는다.
    CHECK(!bench.tab->NeedsFrames(true) && bench.Shown().View() == source);
    bench.Follow();
    CHECK(bench.Shown().View() == bench.code->Source());
    CHECK(material_shader_result_test::LineOf(bench.Shown().View(), LowCode) != 0);
    CHECK(bench.tab->Editor()->View().Diagnostics().IsEmpty());
    REQUIRE(bench.tab->CopyButton()->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    CHECK(bench.clipboard.View() == bench.code->Source());

    bench.tab->Choose(nullptr, MaterialQualityLevel::High);
    CHECK(combo.GetText() == "Same as Stats");
    bench.Follow();
    CHECK(bench.Shown().View() == bench.diagnosed.diagnosis->ShaderSource());
    CHECK(bench.tab->Editor()->View().Diagnostics().Size() == 1);

    // 오류의 줄은 처음 값의 코드에 있다.
    bench.tab->Choose(bench.Platform(PlatformVulkan), MaterialQualityLevel::Low);
    bench.Follow();
    bench.tab->ShowLine(1, bench.diagnosed.diagnosis->CodeRevision());
    CHECK(bench.code->Platform() == nullptr);
    CHECK(bench.Shown().View() == bench.diagnosed.diagnosis->ShaderSource());

    bench.tab->Stop();
    CHECK(!combo.IsEnabled());
    bench.tab->Choose(bench.Platform(PlatformVulkan), MaterialQualityLevel::Low);
    CHECK(bench.code->Platform() == nullptr);
}

// 고른 품질에서만 번역하지 못하면 까닭을 그 자리에 적는다. 처음 값의 코드는 그대로다.
TEST(MaterialCodeTab_TellsWhyAPlatformHasNoCode) {
    PlatformCodeBench bench;
    REQUIRE(bench.ok);
    DiagnosisBench& diagnosed = bench.diagnosed;
    // Low로 가는 Custom 대신 입력이 빠진 노드를 잇는다.
    REQUIRE(diagnosed.Remove(DiagnosedCustom) &&
            diagnosed.Change([](nodegraph::Graph& graph) noexcept {
                for (nodegraph::GraphEdge& edge : graph.edges) {
                    if (edge.fromNode == DiagnosedCustom) {
                        edge.fromNode = DiagnosedNormalize;
                    }
                }

                return true;
            }) &&
            diagnosed.Add(DiagnosedNormalize, "Material.Normalize"));
    REQUIRE(bench.Refresh());
    CHECK(!bench.tab->IsShowingNotice());
    bench.tab->Choose(bench.Platform(PlatformD3D12), MaterialQualityLevel::Low);
    bench.Follow();
    REQUIRE(bench.tab->IsShowingNotice());
    CHECK(!bench.tab->CopyButton()->IsEnabled());
    CHECK(bench.tab->Notice()->GetText().StartsWith(
        "This material cannot be translated for DirectX SM6, Low Quality. Normalize: "));

    bench.tab->Choose(nullptr, MaterialQualityLevel::High);
    bench.Follow();
    CHECK(!bench.tab->IsShowingNotice() && bench.tab->CopyButton()->IsEnabled());
}

} // namespace material_platform_code_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
