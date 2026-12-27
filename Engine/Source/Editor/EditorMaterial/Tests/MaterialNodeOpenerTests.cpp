#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/GraphTools/MaterialNodeActions.h"
#include "../Private/GraphTools/MaterialNodeOpener.h"
#include "../Private/GraphTools/MaterialNodeValue.h"
#include "../Private/Parameters/MaterialSameParameters.h"
#include "../Private/MaterialSelfCheckMenus.h"
#include "../Private/MaterialStatsListing.h"
#include "MaterialDiagnosisTestBench.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <GraphView/GraphCanvas.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TestSupport/Test.h>
#include <ToolElements/Colors/ColorArea.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 노드를 두 번 눌렀을 때의 시험이다(Docs/Design/MaterialEditor 13.4절 MED70): 색 선택기, 에셋
// 보이기와 열기, 이름 있는 재경유, 접힌 그래프.
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_opener_tests_file {

using namespace material_graph_tools_test;
using editor::GraphCanvas;
using editor::MaterialNodeActions;
using editor::MaterialNodeOpener;
using editor::MaterialNodeValue;
using editor::MaterialNodeValueFields;

namespace {

constexpr StringView CallType = "Material.FunctionCall";
constexpr StringView InputType = "Material.FunctionInput";

// 앱 안의 캔버스와 두 번 누르기까지 갖춘 시험대다.
struct OpenerBench {
    explicit OpenerBench(GraphToolsBench& tools) noexcept
        : bench(tools), app(tools.nodes.env.allocator), kinds(tools.nodes.env.allocator),
          token(kinds.Register(
              {.type = GeneratedType<MaterialFunction>::Id(),
               .displayName = Text(Invariant("Material Function")),
               .open = editor::AssetOpener::CreateLambda([this](AssetId asset) noexcept {
                   opened = asset;
                   return Result<void>::Success();
               })})) {
        Allocator& allocator = bench.nodes.env.allocator;
        auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay || !token) {
            return;
        }

        text = SharedPtr<ui::TextShaper>(shaper.Value());
        auto shown = SharedPtr<GraphCanvas>::TryMake(allocator, allocator, text);
        auto made = SharedPtr<MaterialNodeActions>::TryMake(allocator, allocator);
        auto maker = SharedPtr<MaterialNodeOpener>::TryMake(allocator, allocator);
        if (!shown || !made || !maker || !overlay.Value()->TryAddChild(shown.Value()) ||
            !shown.Value()->SetModel(bench.model)) {
            return;
        }

        canvas = Move(shown.Value());
        actions = Move(made.Value());
        opener = Move(maker.Value());
        app.SetRoot(overlay.Value());
        const auto& catalog = bench.nodes.catalog.Catalog();
        ok = actions->Start(
                 {.canvas = canvas, .assets = bench.nodes.assets.Get(), .catalog = &catalog}) &&
             opener->Start({.canvas = canvas,
                            .actions = actions,
                            .catalog = &catalog,
                            .adjust = editor::GraphNodeEditing::PropertyChangeHandler::CreateLambda(
                                [this](GraphNodePropertyChange& change) noexcept {
                                    return editor::MatchSameMaterialParameters(
                                        bench.nodes.env.allocator, bench.nodes.catalog.Catalog(),
                                        bench.nodes.ids, change);
                                }),
                            .index = &bench.nodes.project.index,
                            .browsing = &bench.nodes.browsing,
                            .kinds = &kinds,
                            .reveal = &reveal,
                            .shaper = text}) &&
             Paint();
    }

    ~OpenerBench() {
        if (opener) {
            opener->Stop();
        }

        if (actions) {
            actions->Stop();
        }

        if (canvas) {
            (void)canvas->SetModel({});
        }
    }

    bool Paint() noexcept {
        return app.UpdatePaintCache(ui::Geometry::Root({800, 600}, {}), 1).IsOk();
    }

    ui::ColorPicker* Picker() const noexcept {
        ui::Element* shown = canvas->OpenedPopup();
        return shown != nullptr && shown->IsA<ui::ColorPicker>()
                   ? &ui::StaticElementCast<ui::ColorPicker>(*shown)
                   : nullptr;
    }

    // 열린 선택기의 16진 칸에 적는다.
    bool TypeHex(StringView text) noexcept {
        ui::ColorPicker* picker = Picker();
        if (picker == nullptr || picker->HexBox() == nullptr) {
            return false;
        }

        ui::EditableText& editor = picker->HexBox()->Editor();
        if (!app.SetFocus(0, editor, ui::FocusCause::Pointer)) {
            return false;
        }

        editor.SelectAllText();
        for (usize index = 0; index < text.ByteCount(); ++index) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index])));
        }

        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
        return true;
    }

    // listing이 첫 줄에 더하는 메뉴다.
    SharedPtr<ui::MenuPanel> RowMenu(editor::MaterialStatsListing& listing) noexcept {
        Allocator* labels = &bench.nodes.env.allocator;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            *labels, *labels, app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper = text](const Text& label, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, label, style);
                }));
        if (!context) {
            return {};
        }

        ui::MenuBuilder menu(context.Value(), nullptr);
        const usize rows[] = {0};
        listing.AddRowMenuEntries(menu, rows);
        auto panel = menu.MakePanel();
        return panel ? panel.Value() : SharedPtr<ui::MenuPanel>{};
    }

    // 주 그래프 node의 색이다.
    MaterialNodeValue Value(Guid node, StringView type,
                            const MaterialNodeValueFields& fields) noexcept {
        const auto* definition = bench.nodes.catalog.Catalog().Find(bench.nodes.Intern(type));
        MaterialNodeValue value;
        auto reader = nodegraph::NodePropertyReader::Open(
            bench.nodes.env.allocator, bench.Stored(node), definition->propertiesSchema());
        CHECK(reader && editor::ReadMaterialNodeValue(reader.Value(), fields, value));
        return value;
    }

    GraphToolsBench& bench;
    ui::Application app;
    editor::AssetKindRegistry kinds;
    AssetId opened{};
    // 열린 창에서 보이라고 한 노드다.
    AssetId revealedIn{};
    Guid revealed{};
    bool canReveal = true;
    editor::MaterialNodeReveal reveal =
        editor::MaterialNodeReveal::CreateLambda([this](AssetId asset, Guid node) noexcept {
            revealedIn = asset;
            revealed = node;
            return canReveal;
        });
    Result<editor::AssetKindToken> token;
    SharedPtr<ui::TextShaper> text;
    SharedPtr<GraphCanvas> canvas;
    SharedPtr<MaterialNodeActions> actions;
    SharedPtr<MaterialNodeOpener> opener;
    bool ok = false;
};

} // namespace

// 색 노드는 선택기를 연다. 정한 색은 undo 하나이고 선택기는 열린 채 남는다. 취소하면 처음 색이다.
TEST(MaterialNodeOpener_PicksAColor) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid color = ToolNode(1);
    const Guid sum = ToolNode(2);
    REQUIRE(bench.Add(0, color, ColorType) && bench.Add(0, sum, SumType) && bench.Open());
    OpenerBench opening(bench);
    REQUIRE(opening.ok);
    CHECK(!opening.opener->Open(sum) && !opening.canvas->PopupOpen());

    REQUIRE(opening.opener->Open(color) && opening.Paint());
    REQUIRE(opening.Picker() != nullptr && opening.Picker()->HexBox() != nullptr);
    // Constant3에는 알파가 없다.
    CHECK(opening.Picker()->Slider(ui::ColorPickerChannel::Alpha) == nullptr);
    const auto red = [&]() noexcept {
        return opening.Value(color, ColorType, editor::MaterialConstant3Color).channels[0];
    };
    CHECK(red() == 0.0);
    REQUIRE(opening.TypeHex("FF0000"));
    opening.Picker()->Ok();
    CHECK(!opening.canvas->PopupOpen());
    CHECK(red() == 1.0);
    REQUIRE(bench.model->Undo().IsSuccess());
    CHECK(red() == 0.0 && !bench.model->CanUndo());

    // 바꾸지 않고 취소하면 그래프를 고치지 않는다.
    REQUIRE(opening.opener->Open(color) && opening.Paint() && opening.Picker() != nullptr);
    opening.Picker()->Cancel();
    CHECK(!opening.canvas->PopupOpen() && red() == 0.0 && !bench.model->CanUndo());
}

// 이름이 같은 벡터 파라미터의 색을 고르면 나머지 노드의 색도 undo 하나로 바뀐다(MED71).
TEST(MaterialNodeOpener_ColorsSameParameters) {
    constexpr StringView VectorType = "Material.VectorParameter";
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid first = ToolNode(1);
    const Guid second = ToolNode(2);
    NodePropertyWriter writer(
        bench.nodes.env.allocator,
        bench.nodes.catalog.Catalog().Find(bench.nodes.Intern(VectorType))->propertiesSchema());
    REQUIRE(writer.WriteText("parameterName", "Tint") &&
            writer.WriteGuid("parameterId", Guid{0x4f50, 1}));
    const auto properties = writer.Finish();
    REQUIRE(properties &&
            bench.Add(0, first, bench.nodes.Intern(VectorType), properties.Value().View()) &&
            bench.Add(0, second, bench.nodes.Intern(VectorType), properties.Value().View()) &&
            bench.Open());
    OpenerBench opening(bench);
    REQUIRE(opening.ok);
    const auto red = [&](Guid node) noexcept {
        return opening.Value(node, VectorType, editor::MaterialVectorParameterColor).channels[0];
    };
    const double before = red(first);
    REQUIRE(before != 1.0 && opening.opener->Open(second) && opening.Paint());
    REQUIRE(opening.TypeHex("FF0000"));
    opening.Picker()->Ok();
    CHECK(red(first) == 1.0 && red(second) == 1.0);
    REQUIRE(bench.model->Undo().IsSuccess());
    CHECK(red(first) == before && red(second) == before && !bench.model->CanUndo());
}

// 선택기가 보일 수 없는 음수 색을 그대로 정하면 고치지 않는다. 멈춘 뒤에 정한 색도 버린다.
TEST(MaterialNodeOpener_KeepsAnUntouchedColor) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid input = ToolNode(1);
    bench.document.domain = bench.nodes.Intern(rocks::material::MaterialFunctionDomainName);
    const TypeSchema& vector = GeneratedType<Vec4>::Schema();
    NodePropertyWriter channels(bench.nodes.env.allocator, vector);
    REQUIRE(channels.WriteFloat("x", -1.0f) && channels.WriteFloat("w", 1.0f));
    const auto value = channels.Finish();
    NodePropertyWriter writer(
        bench.nodes.env.allocator,
        bench.nodes.catalog.Catalog().Find(bench.nodes.Intern(InputType))->propertiesSchema());
    REQUIRE(value && writer.WriteRecord("previewValue", vector, value.Value().View()));
    const auto properties = writer.Finish();
    REQUIRE(properties &&
            bench.Add(0, input, bench.nodes.Intern(InputType), properties.Value().View()) &&
            bench.Open());
    OpenerBench opening(bench);
    REQUIRE(opening.ok && opening.opener->Open(input) && opening.Paint());
    REQUIRE(opening.Picker() != nullptr);
    opening.Picker()->Ok();
    CHECK(!opening.canvas->PopupOpen() && !bench.model->CanUndo());

    // 끄는 동안 멈추면 선택기가 닫히며 색을 정한다.
    REQUIRE(opening.opener->Open(input) && opening.Paint() && opening.Picker() != nullptr);
    const ui::ColorArea& area = *opening.Picker()->ActiveArea();
    (void)opening.app.RoutePointer(
        {.type = ui::PointerEventType::Down,
         .position = area.GetGeometry().render.Apply(area.GetGeometry().size * 0.4f),
         .button = input::MouseButton::Left});
    REQUIRE(area.IsDragging());
    opening.opener->Stop();
    CHECK(!opening.canvas->PopupOpen() && !bench.model->CanUndo());
}

// 함수 입력의 미리보기 값도 색으로 고친다. 노드가 지워진 뒤에 정한 색은 버린다.
TEST(MaterialNodeOpener_FunctionInputColor) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid input = ToolNode(1);
    // 함수의 입력은 함수의 그래프에만 있는 종류다.
    bench.document.domain = bench.nodes.Intern(rocks::material::MaterialFunctionDomainName);
    REQUIRE(bench.Add(0, input, InputType) && bench.Open());
    OpenerBench opening(bench);
    REQUIRE(opening.ok);
    constexpr MaterialNodeValueFields Preview{editor::MaterialNodeValueForm::Vector,
                                              {"previewValue"}};
    REQUIRE(opening.opener->Open(input) && opening.Paint() && opening.Picker() != nullptr);
    REQUIRE(opening.TypeHex("00FF00FF"));
    opening.Picker()->Ok();
    const MaterialNodeValue value = opening.Value(input, InputType, Preview);
    CHECK(value.channels[0] == 0.0 && value.channels[1] == 1.0 && value.channels[3] == 1.0);

    REQUIRE(opening.opener->Open(input) && opening.Paint() && opening.Picker() != nullptr);
    REQUIRE(bench.Edit([&](const auto& context, GraphCommandList& commands) noexcept {
        return commands.RemoveNodes(context.graph, Span<const Guid>(&input, 1));
    }));
    // 모델이 바뀌어도 닫히지 않는다.
    REQUIRE(opening.Picker() != nullptr);
    REQUIRE(opening.TypeHex("0000FFFF"));
    opening.Picker()->Ok();
    CHECK(!opening.canvas->PopupOpen() && !bench.Has(input));
}

// 텍스처는 Asset Browser에서 보이고 함수는 그 편집기로 연다. 에셋이 비면 아무것도 하지 않는다.
TEST(MaterialNodeOpener_OpensAssets) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid sample = ToolNode(1);
    const Guid empty = ToolNode(2);
    const Guid call = ToolNode(3);
    const Guid lost = ToolNode(4);
    const Array<uint8> texture =
        bench.nodes.Filled(SampleType, {FixedId(MaskTextureId), AssetId{}});
    const Array<uint8> function = bench.nodes.CallRecord(FirstFunctionId);
    Array<uint8> absent(bench.nodes.env.allocator);
    REQUIRE(bench.nodes.WithReference(bench.nodes.Intern(SampleType), texture.View(), TextureField,
                                      FixedId(AbsentAssetId), absent));
    REQUIRE(bench.Add(0, sample, bench.nodes.Intern(SampleType), texture.View()) &&
            bench.Add(0, empty, SampleType) &&
            bench.Add(0, call, bench.nodes.Intern(CallType), function.View()) &&
            bench.Add(0, lost, bench.nodes.Intern(SampleType), absent.View()) && bench.Open());
    OpenerBench opening(bench);
    REQUIRE(opening.ok);
    CHECK(opening.opener->Open(sample));
    CHECK(bench.nodes.browser.shown == FixedId(MaskTextureId) && opening.opened.IsNull());
    CHECK(opening.opener->Open(call));
    CHECK(opening.opened == FixedId(FirstFunctionId));
    bench.nodes.browser.shown = {};
    CHECK(!opening.opener->Open(empty) && !opening.opener->Open(lost));
    CHECK(bench.nodes.browser.shown.IsNull());
    opening.opener->Stop();
    CHECK(!opening.opener->Open(sample));
}

// 함수의 편집기를 연 다음 그 창에서 노드를 보인다. 노드를 보이지 못해도 함수는 열린다. 함수를 열지
// 못하면 노드를 찾지 않는다.
TEST(MaterialNodeOpener_OpensAFunctionNode) {
    GraphToolsBench bench;
    REQUIRE(bench.ok && bench.Open());
    OpenerBench opening(bench);
    REQUIRE(opening.ok);
    const Guid inner = ToolNode(1);
    CHECK(opening.opener->OpenFunctionNode(FixedId(FirstFunctionId), inner));
    CHECK(opening.opened == FixedId(FirstFunctionId) &&
          opening.revealedIn == FixedId(FirstFunctionId) && opening.revealed == inner);

    opening.canReveal = false;
    CHECK(opening.opener->OpenFunctionNode(FixedId(SecondFunctionId), inner));
    CHECK(opening.opened == FixedId(SecondFunctionId));

    opening.revealed = {};
    CHECK(!opening.opener->OpenFunctionNode(FixedId(AbsentAssetId), inner));
    CHECK(opening.revealed == Guid{});
}

// Stats에서 함수 안의 오류를 두 번 누르거나 메뉴를 고르면 그 함수의 노드로 간다. 함수를 열 것이
// 없으면 부른 노드로만 간다. 함수를 부르지 않은 오류에는 메뉴 항목이 없다.
TEST(MaterialStatsListing_OpensTheFunctionNode) {
    using material_diagnosis_test::DiagnosedCall;
    using material_diagnosis_test::DiagnosedOutput;
    GraphToolsBench bench;
    REQUIRE(bench.ok && bench.Open());
    OpenerBench opening(bench);
    material_diagnosis_test::DiagnosisBench diagnosed;
    REQUIRE(opening.ok && diagnosed.ok);
    // 첫 함수의 출력은 잇지 않았다.
    REQUIRE(diagnosed.AddCall(FirstFunctionId, {{FirstA, "A"}, {FirstB, "B"}}, FirstResult) &&
            diagnosed.diagnosis->Update());
    REQUIRE(diagnosed.diagnosis->ErrorCount() == 1);
    const material::MaterialInnerSite inner = diagnosed.diagnosis->InnerSite(0);
    REQUIRE(inner.asset == FixedId(FirstFunctionId).value && !(inner.node == Guid{}));

    editor::MaterialStatsListing listing(opening.canvas);
    listing.Show(*diagnosed.diagnosis);
    const auto menuRow = [&](SharedPtr<ui::MenuPanel>& panel) noexcept -> ui::MenuRow* {
        panel = opening.RowMenu(listing);
        return panel ? editor::FindMenuRow(panel.Get(), "Go to Node in Function") : nullptr;
    };
    SharedPtr<ui::MenuPanel> panel;
    CHECK(menuRow(panel) == nullptr);
    listing.OpenDoubleClicked(0);
    CHECK(opening.opened.IsNull());

    listing.SetOpener(opening.opener);
    REQUIRE(listing.CanOpen(0));
    listing.Open(0);
    CHECK(opening.opened.IsNull());
    listing.OpenDoubleClicked(0);
    CHECK(opening.opened == FixedId(FirstFunctionId) &&
          opening.revealedIn == FixedId(FirstFunctionId) && opening.revealed == inner.node);

    opening.opened = {};
    opening.revealed = {};
    ui::MenuRow* row = menuRow(panel);
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(opening.opened == FixedId(FirstFunctionId) && opening.revealed == inner.node);

    // 부른 함수를 지우면 이 그래프의 오류다.
    material_diagnosis_test::DiagnosisBench local;
    REQUIRE(local.ok &&
            local.Add(material_diagnosis_test::DiagnosedConstant, "Material.Normalize") &&
            local.Wire(material_diagnosis_test::DiagnosedConstant, local.nodes.Intern("Result"),
                       DiagnosedOutput, local.nodes.Intern(material_diagnosis_test::EmissivePin)) &&
            local.diagnosis->Update());
    REQUIRE(local.diagnosis->ErrorCount() == 1);
    CHECK(local.diagnosis->InnerSite(0).IsEmpty());
    listing.Show(*local.diagnosis);
    CHECK(menuRow(panel) == nullptr);
    opening.opened = {};
    listing.OpenDoubleClicked(0);
    CHECK(opening.opened.IsNull());
}

// 이름 있는 재경유의 사용은 선언으로 간다. 접힌 노드는 안을 보이고, 안의 경계 노드는 밖으로
// 돌아간다.
TEST(MaterialNodeOpener_FollowsGraphs) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid declaration = ToolNode(1);
    const Guid usage = ToolNode(2);
    const Guid owner = ToolNode(3);
    const Guid input = ToolNode(4);
    const Guid output = ToolNode(5);
    REQUIRE(bench.Add(0, declaration, DeclarationType) && bench.AddUsage(0, usage, declaration) &&
            bench.AddCollapsed(InnerGraph, owner, input, output) && bench.Open());
    OpenerBench opening(bench);
    REQUIRE(opening.ok);
    CHECK(opening.opener->Open(usage));
    CHECK(opening.canvas->Selection().Count() == 1 &&
          opening.canvas->Selection().Contains(declaration));

    REQUIRE(opening.opener->Open(owner) && opening.Paint());
    CHECK(opening.canvas->Graph() == InnerGraph);
    REQUIRE(opening.opener->Open(output) && opening.Paint());
    CHECK(opening.canvas->Graph() == NodeAssetsGraph &&
          opening.canvas->Selection().Contains(owner));
}

} // namespace material_node_opener_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
