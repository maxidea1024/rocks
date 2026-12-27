#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Code/MaterialCodeTab.h"
#include "../Private/MaterialSelfCheckMenus.h"
#include "../Private/MaterialStatsListing.h"
#include "MaterialDiagnosisTestBench.h"

#include <Base/InitializerList.h>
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
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// HLSL Code 탭의 시험이다(Docs/Design/MaterialEditor 14.4절 MED90·MED94): 보일 때만 번역한 코드를
// 채우고, 보던 자리를 지키고, 번역 오류면 안내를 보이고, 셰이더 오류의 줄에 표시하고, Stats의
// 오류에서 그 줄로 간다.
namespace material_code_tab_tests_file {

using namespace material_diagnosis_test;
using editor::MaterialCodeTab;
using editor::MaterialStatsListing;

constexpr StringView OtherTab = "Test.Other";
constexpr StringView FirstCode = "return 0.25;";
constexpr StringView SecondCode = "return 0.75;";
// 노드의 코드가 아닌 줄이다.
constexpr StringView NodelessLine = "#pragma once";
constexpr StringView ShowInCodeRow = "Show in HLSL Code";
// 코드의 일부만 보이는 크기다.
constexpr Vec2 CodeTabViewport{400, 200};

// 복사한 글이다.
String* codeTabClipboard = nullptr;

Result<void> CodeTabClipboardWrite(StringView text) noexcept {
    return codeTabClipboard->TryAssign(text);
}

struct CodeTabBench {
    CodeTabBench() noexcept : clipboard(diagnosed.nodes.env.allocator) {
        codeTabClipboard = &clipboard;
        ok = Make();
    }

    ~CodeTabBench() {
        if (tab) {
            tab->Stop();
        }

        codeTabClipboard = nullptr;
    }

    bool Make() noexcept {
        Allocator& allocator = diagnosed.nodes.env.allocator;
        auto text = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<MaterialCodeTab>::TryMake(allocator, allocator);
        auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
        auto other = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!diagnosed.ok || !text || !made || !area || !other) {
            return false;
        }

        shaper = text.Value();
        tab = Move(made.Value());
        docks = Move(area.Value());
        docks->SetTextShaper(shaper);
        if (!tab->Start({.diagnosis = diagnosed.diagnosis.Get(),
                         .shaper = shaper,
                         .platform = {.writeClipboardText = &CodeTabClipboardWrite}})) {
            return false;
        }

        tab->SetDocks(docks);
        return Register(editor::MaterialEditorHlslCodeTab, tab->Content()) &&
               Register(OtherTab, other.Value()) && docks->OpenTab(OtherTab);
    }

    bool Register(StringView id, const SharedPtr<ui::Element>& content) noexcept {
        constexpr TextLiteral Title = Invariant("Tab");
        auto spawner =
            ui::MakeDockTabSpawner(diagnosed.nodes.env.allocator, shaper, Title, content);
        return spawner && docks->RegisterSpawner(id, Text(Title), {}, ui::DockRole::Panel, true,
                                                 true, Move(spawner.Value()));
    }

    // 결과를 다시 만들고 보이는 탭을 갱신한다.
    bool Refresh(bool isShown = true) noexcept {
        const bool updated = diagnosed.diagnosis->Update().IsOk();
        tab->Update(isShown);
        return updated;
    }

    ui::CodeView& View() noexcept {
        return tab->Editor()->View();
    }

    // 내용을 화면에 놓는다.
    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(CodeTabViewport, {}), 1));
    }

    // listing이 selected 행에 더하는 메뉴다.
    SharedPtr<ui::MenuPanel> RowMenu(MaterialStatsListing& listing,
                                     Span<const usize> selected) noexcept {
        Allocator* labels = &diagnosed.nodes.env.allocator;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            *labels, *labels, app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, text = shaper](const Text& label, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, text, label, style);
                }));
        if (!context) {
            return {};
        }

        ui::MenuBuilder menu(context.Value(), nullptr);
        listing.AddRowMenuEntries(menu, selected);
        auto panel = menu.MakePanel();
        return panel ? panel.Value() : SharedPtr<ui::MenuPanel>{};
    }

    // 편집기에 든 글이다.
    String Shown() noexcept {
        String text(diagnosed.nodes.env.allocator);
        CHECK(View().Document().CopyText(text));
        return text;
    }

    bool IsShowingSource() noexcept {
        return !tab->IsShowingNotice() && Shown().View() == diagnosed.diagnosis->ShaderSource();
    }

    DiagnosisBench diagnosed;
    ui::Application app{diagnosed.nodes.env.allocator};
    String clipboard;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::DockManager> docks;
    SharedPtr<MaterialCodeTab> tab;
    bool ok = false;
};

// 숨은 동안에는 채우지 않고, 보이면 번역한 코드를 읽기 전용으로 보인다. 바뀐 코드는 다음 갱신에
// 따라온다.
TEST(MaterialCodeTab_ShowsTheTranslatedCode) {
    CodeTabBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.tab->IsShowingNotice());
    CHECK(!bench.tab->CopyButton()->IsEnabled());
    REQUIRE(bench.diagnosed.AddCustom(FirstCode));
    REQUIRE(bench.Refresh(false));
    CHECK(bench.tab->IsShowingNotice());
    CHECK(!bench.tab->NeedsFrames(false));
    CHECK(bench.tab->NeedsFrames(true));

    bench.tab->Update(true);
    CHECK(!bench.tab->NeedsFrames(true));
    REQUIRE(bench.IsShowingSource());
    CHECK(material_shader_result_test::LineOf(bench.Shown().View(), FirstCode) != 0);
    CHECK(bench.tab->CopyButton()->IsEnabled());
    CHECK(bench.View().Diagnostics().IsEmpty());

    REQUIRE(bench.diagnosed.Remove(DiagnosedCustom) && bench.diagnosed.AddCustom(SecondCode));
    REQUIRE(bench.Refresh());
    REQUIRE(bench.IsShowingSource());
    CHECK(material_shader_result_test::LineOf(bench.Shown().View(), SecondCode) != 0);
}

// Copy는 코드 전체를 복사한다. 멈춘 뒤에는 아무 일도 하지 않는다.
TEST(MaterialCodeTab_CopiesAllCode) {
    CodeTabBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.diagnosed.AddCustom(FirstCode) && bench.Refresh());
    ui::ActionButton& copy = *bench.tab->CopyButton();
    REQUIRE(copy.PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    CHECK(bench.clipboard.View() == bench.diagnosed.diagnosis->ShaderSource());

    bench.clipboard.Clear();
    bench.tab->Stop();
    CHECK(!copy.IsEnabled());
    CHECK(!bench.tab->NeedsFrames(true));
    bench.tab->Update(true);
    bench.tab->ShowLine(1, bench.diagnosed.diagnosis->CodeRevision());
    CHECK(bench.clipboard.IsEmpty());
    CHECK(!bench.docks->IsOpen(editor::MaterialEditorHlslCodeTab));
}

// 번역 오류면 코드 대신 안내다. 고치면 코드가 돌아온다.
TEST(MaterialCodeTab_TellsWhyThereIsNoCode) {
    CodeTabBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Refresh() && bench.IsShowingSource());
    const Name result = bench.diagnosed.nodes.Intern("Result");
    REQUIRE(bench.diagnosed.Add(DiagnosedNormalize, "Material.Normalize") &&
            bench.diagnosed.Wire(DiagnosedNormalize, result, DiagnosedOutput,
                                 bench.diagnosed.nodes.Intern(EmissivePin)));
    REQUIRE(bench.Refresh());
    CHECK(bench.diagnosed.diagnosis->ErrorCount() != 0);
    CHECK(bench.tab->IsShowingNotice());
    CHECK(!bench.tab->CopyButton()->IsEnabled());

    REQUIRE(bench.diagnosed.Remove(DiagnosedNormalize) &&
            bench.diagnosed.Change([](nodegraph::Graph& graph) noexcept {
                graph.edges.Clear();
                return true;
            }));
    REQUIRE(bench.Refresh());
    CHECK(bench.IsShowingSource());
    CHECK(bench.tab->CopyButton()->IsEnabled());
}

// 셰이더 오류는 그 줄의 표시다. 같은 코드에서는 보던 자리와 선택이 그대로다. 고치면 표시가 빠진다.
TEST(MaterialCodeTab_MarksShaderErrors) {
    CodeTabBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.diagnosed.AddCustom(BrokenCode) && bench.Refresh());
    CHECK(bench.View().Diagnostics().IsEmpty());
    const ui::CodeSelection selected{.anchor = {.line = 1}, .caret = {.line = 1, .column = 1}};
    bench.View().Select(selected);

    const StringView source = bench.diagnosed.diagnosis->ShaderSource();
    const uint32 line = material_shader_result_test::LineOf(source, BrokenCode);
    REQUIRE(line != 0 && bench.diagnosed.shaders.Compile(source, BrokenCode));
    REQUIRE(bench.Refresh());
    REQUIRE(bench.View().Diagnostics().Size() == 1);
    CHECK(bench.View().Diagnostics()[0].range.begin.line + 1 == line);
    CHECK(bench.View().Diagnostics()[0].message.SourcePattern() == "broken");
    CHECK(bench.View().Selection().caret.line == selected.caret.line);

    REQUIRE(bench.diagnosed.shaders.Compile(bench.diagnosed.diagnosis->ShaderSource(), {}));
    REQUIRE(bench.Refresh());
    CHECK(bench.View().Diagnostics().IsEmpty());
}

// ShowLine은 탭을 앞에 열고 그 줄을 고른다. 끝을 넘으면 마지막 줄이고, 코드가 없으면 탭만 연다.
TEST(MaterialCodeTab_ShowsALine) {
    CodeTabBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.diagnosed.AddCustom(FirstCode) && bench.Refresh(false));
    const uint32 line =
        material_shader_result_test::LineOf(bench.diagnosed.diagnosis->ShaderSource(), FirstCode);
    REQUIRE(line != 0);
    const uint64 revision = bench.diagnosed.diagnosis->CodeRevision();
    bench.tab->ShowLine(line, revision);
    CHECK(bench.docks->IsActive(editor::MaterialEditorHlslCodeTab));
    REQUIRE(bench.IsShowingSource());
    CHECK(bench.View().Selection().anchor.line + 1 == line);
    CHECK(bench.View().Selection().anchor.column == 0);
    CHECK(bench.View().Selection().caret.line + 1 == line);
    CHECK(bench.View().Selection().caret.column ==
          bench.View().Document().Line(line - 1).ByteCount());

    const usize count = bench.View().Document().LineCount();
    bench.tab->ShowLine(static_cast<uint32>(count) + 10, revision);
    CHECK(bench.View().Selection().caret.line + 1 == count);

    // 줄을 읽은 뒤 바뀐 코드에서는 고르지 않는다.
    REQUIRE(bench.diagnosed.Remove(DiagnosedCustom) && bench.diagnosed.AddCustom(SecondCode));
    REQUIRE(bench.Refresh());
    bench.View().Select({});
    bench.tab->ShowLine(line, revision);
    CHECK(bench.View().Selection().IsEmpty());
}

// 코드를 보는 동안 다시 번역해도 보던 자리다. 편집기에 초점이 있어도 같다.
TEST(MaterialCodeTab_KeepsTheView) {
    for (const bool isFocused : {false, true}) {
        CodeTabBench bench;
        REQUIRE(bench.ok);
        REQUIRE(bench.diagnosed.AddCustom(FirstCode) && bench.Refresh());
        bench.app.SetRoot(bench.tab->Content());
        REQUIRE(bench.Paint());
        if (isFocused) {
            // 글 위를 누르면 초점이 간다.
            const Vec2 at{CodeTabViewport.x / 2, CodeTabViewport.y / 2};
            REQUIRE(bench.app.RoutePointer({ui::PointerEventType::Down, at}) &&
                    bench.app.RoutePointer({ui::PointerEventType::Up, at}));
        }

        REQUIRE(bench.Paint() && bench.View().IsFocused() == isFocused);
        const double top = bench.View().LineHeight() * 3.0;
        bench.View().SetScrollTop(top);
        REQUIRE(bench.Paint() && bench.View().ScrollTop() == top);

        REQUIRE(bench.diagnosed.Remove(DiagnosedCustom) && bench.diagnosed.AddCustom(SecondCode));
        REQUIRE(bench.Refresh() && bench.Paint() && bench.IsShowingSource());
        CHECK(bench.View().ScrollTop() == top);
        bench.app.SetRoot({});
    }
}

// Stats의 셰이더 오류는 노드가 있으면 노드로, 없으면 코드의 그 줄로 간다.
TEST(MaterialStatsListing_OpensTheCode) {
    CodeTabBench bench;
    REQUIRE(bench.ok);
    MaterialStatsListing listing({});
    REQUIRE(bench.diagnosed.AddCustom(BrokenCode) && bench.Refresh());
    REQUIRE(
        bench.diagnosed.shaders.Compile(bench.diagnosed.diagnosis->ShaderSource(), NodelessLine) &&
        bench.Refresh());
    listing.Show(*bench.diagnosed.diagnosis);
    REQUIRE(listing.Count() == 1);
    const uint32 line = material_shader_result_test::LineOf(
        bench.diagnosed.diagnosis->ShaderSource(), NodelessLine);
    CHECK(listing.At(0).location.line == line);
    CHECK(!listing.At(0).location.path.IsEmpty());
    // 코드 탭이 없으면 갈 곳이 없다.
    CHECK(!listing.CanOpen(0));
    CHECK(listing.OpenLabel(0).SourcePattern() == ShowInCodeRow);
    listing.SetCodeTab(bench.tab);
    REQUIRE(listing.CanOpen(0));
    StringBuilder<> copied(bench.diagnosed.nodes.env.allocator);
    StringBuilder<> expected(bench.diagnosed.nodes.env.allocator);
    REQUIRE(listing.AppendCopyText(0, copied) &&
            expected.TryAppendFormat("Error: /Engine/Generated/Material.rsh({}): broken", line));
    CHECK(copied.View() == expected.View());
    // 여는 항목이 코드로 가므로 따로 더하지 않는다.
    const usize rows[] = {0};
    SharedPtr<ui::MenuPanel> menu = bench.RowMenu(listing, rows);
    REQUIRE(menu);
    CHECK(editor::FindMenuRow(menu.Get(), ShowInCodeRow) == nullptr);
    listing.Open(0);
    CHECK(bench.docks->IsActive(editor::MaterialEditorHlslCodeTab));
    CHECK(bench.View().Selection().caret.line + 1 == line);

    // 노드가 있는 오류는 캔버스로 간다. 여기에는 캔버스가 없다.
    REQUIRE(
        bench.diagnosed.shaders.Compile(bench.diagnosed.diagnosis->ShaderSource(), BrokenCode) &&
        bench.Refresh());
    listing.Show(*bench.diagnosed.diagnosis);
    REQUIRE(listing.Count() == 1);
    CHECK(listing.At(0).location.line == 0);
    CHECK(!listing.CanOpen(0));
    CHECK(listing.OpenLabel(0).SourcePattern() == "Go to Node");
    // 그 오류도 메뉴로 코드의 줄에 간다.
    bench.View().Select({});
    menu = bench.RowMenu(listing, rows);
    REQUIRE(menu);
    ui::MenuRow* row = editor::FindMenuRow(menu.Get(), ShowInCodeRow);
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(
        bench.View().Selection().caret.line + 1 ==
        material_shader_result_test::LineOf(bench.diagnosed.diagnosis->ShaderSource(), BrokenCode));
}

} // namespace material_code_tab_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
