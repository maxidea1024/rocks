#include "GraphPinValueTestBench.h"

#include <GraphView/GraphPinValueField.h>
#include <GraphView/GraphPinValueList.h>
#include <Localization/Text.h>
#include <TestSupport/Test.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerButton.h>

// Details에 두는 핀 값 칸 시험이다(Docs/Design/NodeGraph 11.4.22절 GD-V165·GD-V166 — 창 없이). 칸은
// 캔버스 위에 겹쳐 놓고, 주인처럼 바뀐 뒤 Refresh를 부른다.

using namespace rocks;

namespace graph_pin_value_field_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphPinValueEditor;
using editor::GraphPinValueEntry;
using editor::GraphPinValueField;
using editor::GraphPinValuePlace;
using editor::GraphPinValueWriter;
using editor::test::pin_value::PinValueBench;
using editor::test::pin_value::ValuesNode;

constexpr float FieldFontSize = 12.0f;

struct FieldBench : PinValueBench {
    // place의 칸을 만들어 화면에 놓는다.
    bool MakeField(const GraphPinValuePlace& place) noexcept {
        auto shaper =
            SharedPtr<editor::test::GraphViewTestShaper>::TryMake(env.allocator, env.allocator);
        auto made = SharedPtr<GraphPinValueField>::TryMake(env.allocator, env.allocator);
        if (!shaper || !made ||
            !made.Value()->Initialize({.model = SharedPtr<editor::GraphViewModel>(model),
                                       .place = place,
                                       .shaper = SharedPtr<ui::TextShaper>(shaper.Value()),
                                       .platform = {},
                                       .fontSize = FieldFontSize,
                                       .assetField = {}}) ||
            !root->TryAddChild(made.Value())) {
            return false;
        }

        field = made.Value();
        return Paint();
    }

    // 문서가 바뀐 뒤 주인이 하는 일이다.
    bool Update() noexcept {
        return field->Refresh() && Paint();
    }

    GraphPinValueEditor* Shown() const noexcept {
        return static_cast<GraphPinValueEditor*>(field->ValueEditor());
    }

    bool TypeInField(StringView text, input::Key end = input::Key::Enter) noexcept {
        GraphPinValueEditor* const shown = Shown();
        return shown != nullptr && shown->Numeric() != nullptr &&
               Type(*shown->Numeric()->TextBox(), text, end) && Update();
    }

    double Number() const noexcept {
        return Shown()->Numeric()->Value().ValueOr(-1.0);
    }

    SharedPtr<GraphPinValueField> field;
};

// 고치면 실행 취소 하나이고 제목은 노드 위의 칸과 같다. 되돌린 값도 보인다.
TEST(GraphView_PinValueFieldCommit) {
    FieldBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinF}));
    REQUIRE(bench.Shown() != nullptr);
    CHECK(!bench.field->ShowsConnected() && bench.Number() == 0.0);
    const usize undo = bench.inner->UndoCount();
    REQUIRE(bench.TypeInField("2.5"));
    CHECK(bench.model->executes == 1);
    CHECK(bench.model->lastTitle.View() == "Change Number Pin Value");
    CHECK(bench.Stored(ValuesNode, bench.pinF) == Optional<double>(2.5));
    CHECK(bench.inner->UndoCount() == undo + 1 && bench.Number() == 2.5);

    // 같은 값은 명령이 없다.
    REQUIRE(bench.TypeInField("2.5"));
    CHECK(bench.model->executes == 1);

    REQUIRE(bench.app.SetFocus(0, *bench.canvas, ui::FocusCause::Pointer));
    REQUIRE(bench.model->Undo().IsSuccess() && bench.Update());
    CHECK(bench.Number() == 0.0 && !bench.Stored(ValuesNode, bench.pinF));
}

// 캔버스가 보이지 않는 그래프의 노드도 고친다.
TEST(GraphView_PinValueFieldOtherGraph) {
    FieldBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.canvas->Graph() == SampleMain);
    REQUIRE(bench.MakeField({SampleCollapsed, SampleInner, bench.env.pinA}));
    REQUIRE(bench.TypeInField("4"));
    CHECK(bench.Stored(SampleInner, bench.env.pinA) == Optional<double>(4.0));
    CHECK(bench.canvas->Graph() == SampleMain);
}

// 이어진 핀은 "Connected"이고, 끊으면 다시 칸이다.
TEST(GraphView_PinValueFieldConnected) {
    FieldBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinF}));
    const GraphEdge edge = MakeEdge(SampleParamB, bench.env.pinValue, ValuesNode, bench.pinF);
    GraphCommandList link(bench.env.allocator);
    REQUIRE(link.Connect(SampleMain, edge));
    REQUIRE(bench.model->Execute(link, Text::FromValue("Link")).IsSuccess());
    REQUIRE(bench.Update());
    CHECK(bench.field->ShowsConnected() && bench.Shown() == nullptr);
    CHECK(bench.field->GetDesiredSize().x > 0.0f);

    REQUIRE(bench.model->Undo().IsSuccess() && bench.Update());
    CHECK(!bench.field->ShowsConnected() && bench.Shown() != nullptr);
}

// 읽기 전용이면 보이되 꺼진다. 통지 없이 바뀌어도 다음 Refresh가 따른다.
TEST(GraphView_PinValueFieldReadOnly) {
    FieldBench bench;
    REQUIRE(bench.Make(true));
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinF}));
    GraphPinValueEditor* const shown = bench.Shown();
    REQUIRE(shown != nullptr);
    CHECK(!shown->IsEnabled());
    bench.model->readOnly = false;
    REQUIRE(bench.Update());
    CHECK(bench.Shown() == shown && shown->IsEnabled());
}

// 노드나 핀이 없거나 모델을 읽지 못하면 빈다. 되돌아오면 다시 보인다.
TEST(GraphView_PinValueFieldMissing) {
    FieldBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinF}));
    const Guid removed[] = {ValuesNode};
    GraphCommandList remove(bench.env.allocator);
    REQUIRE(remove.RemoveNodes(SampleMain, removed));
    REQUIRE(bench.model->Execute(remove, Text::FromValue("Remove")).IsSuccess());
    REQUIRE(bench.Update());
    CHECK(bench.Shown() == nullptr && !bench.field->ShowsConnected());
    CHECK(bench.field->GetDesiredSize() == Vec2{});

    REQUIRE(bench.model->Undo().IsSuccess() && bench.Update());
    CHECK(bench.Shown() != nullptr);

    bench.model->failReads = true;
    REQUIRE(bench.field->Refresh());
    CHECK(bench.Shown() == nullptr);
    bench.model->failReads = false;

    // 값을 보이지 않는 핀이다.
    FieldBench hidden;
    REQUIRE(hidden.Make());
    REQUIRE(hidden.MakeField({SampleMain, ValuesNode, hidden.pinH}));
    CHECK(hidden.Shown() == nullptr);
}

// 초점이 있는 칸의 친 글은 Refresh가 덮지 않고, Esc는 글을 되돌린다.
TEST(GraphView_PinValueFieldKeepsTyping) {
    FieldBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinF}));
    ui::EditableTextBox& box = *bench.Shown()->Numeric()->TextBox();
    String before(bench.env.allocator);
    REQUIRE(before.TryAppend(box.Editor().GetText()));
    REQUIRE(bench.TypeInField("9", input::Key::None));
    CHECK(box.Editor().GetText() == "9");
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    REQUIRE(bench.Update());
    CHECK(box.Editor().GetText() == before.View());
    CHECK(bench.model->executes == 0);
    CHECK(bench.app.GetFocus(0).Get() != bench.canvas.Get());
}

// 색을 끄는 중에 칸을 떼고 없애면 처음 색으로 돌아간다.
TEST(GraphView_PinValueFieldColorDestroyed) {
    FieldBench bench;
    REQUIRE(bench.Make(false, GraphPinValueKind::Color));
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinV}));
    GraphPinValueEditor* const color = bench.Shown();
    REQUIRE(color != nullptr && color->ColorButton() != nullptr);
    const usize undo = bench.inner->UndoCount();
    REQUIRE(color->ColorButton()->Open());
    REQUIRE(bench.Paint());
    REQUIRE(color->ColorButton()->Picker() != nullptr);
    ui::EditableTextBox* const hex = color->ColorButton()->Picker()->HexBox();
    REQUIRE(hex != nullptr);
    REQUIRE(bench.Type(*hex, "FF0000") && bench.Update());
    CHECK(bench.Shown() == color && color->ColorButton()->Picker() != nullptr);
    CHECK(bench.inner->InteractionOwner() != nullptr);
    CHECK(bench.Stored(ValuesNode, bench.pinV, 0).ValueOr(0.0) > 0.99);

    bench.field->Detach();
    CHECK(bench.root->RemoveChild(*bench.field));
    bench.field = {};
    REQUIRE(bench.Paint());
    CHECK(bench.inner->InteractionOwner() == nullptr);
    CHECK(bench.inner->UndoCount() == undo && !bench.Stored(ValuesNode, bench.pinV));
}

// 뗀 칸은 초점을 잃어도 문서에 쓰지 않는다. 열린 색 고르기는 되돌린다.
TEST(GraphView_PinValueFieldDetached) {
    FieldBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinF}));
    REQUIRE(bench.Shown() != nullptr && bench.Shown()->Numeric() != nullptr);
    ui::EditableTextBox* const number = bench.Shown()->Numeric()->TextBox();
    REQUIRE(number != nullptr);
    const usize undo = bench.inner->UndoCount();
    // 고치던 중에 뗀다.
    REQUIRE(bench.app.SetFocus(0, number->Editor(), ui::FocusCause::Pointer));
    REQUIRE(number->Editor().SetText("7"));
    bench.field->Detach();
    bench.field->Detach();
    CHECK(bench.field->Refresh().Error() == ErrorCode::NotReady);
    CHECK(bench.field->Initialize({}).Error() == ErrorCode::AlreadyExists);
    REQUIRE(bench.Type(*number, "5") && bench.Paint());
    CHECK(bench.inner->UndoCount() == undo && !bench.Stored(ValuesNode, bench.pinF));

    FieldBench colors;
    REQUIRE(colors.Make(false, GraphPinValueKind::Color));
    REQUIRE(colors.MakeField({SampleMain, ValuesNode, colors.pinV}));
    GraphPinValueEditor* const color = colors.Shown();
    REQUIRE(color != nullptr && color->ColorButton() != nullptr && color->ColorButton()->Open());
    REQUIRE(colors.Paint() && color->ColorButton()->Picker() != nullptr);
    ui::EditableTextBox* const hex = color->ColorButton()->Picker()->HexBox();
    REQUIRE(hex != nullptr && colors.Type(*hex, "FF0000") && colors.Update());
    CHECK(colors.inner->InteractionOwner() != nullptr);
    colors.field->Detach();
    CHECK(colors.inner->InteractionOwner() == nullptr);
    CHECK(!colors.Stored(ValuesNode, colors.pinV));
}

// 만들기의 오류다.
TEST(GraphView_PinValueFieldArguments) {
    FieldBench bench;
    REQUIRE(bench.Make());
    auto bare = SharedPtr<GraphPinValueField>::TryMake(bench.env.allocator, bench.env.allocator);
    REQUIRE(bare);
    CHECK(bare.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
    CHECK(bare.Value()->Refresh().Error() == ErrorCode::NotReady);
    REQUIRE(bench.MakeField({SampleMain, ValuesNode, bench.pinF}));
    CHECK(bench.field->Initialize({}).Error() == ErrorCode::AlreadyExists);
}

// 목록은 값을 보일 수 있는 입력 핀을 차례대로 주고, 되돌리기는 저장한 값을 지운다.
TEST(GraphView_PinValueListAndReset) {
    FieldBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.TypeNumber(ValuesNode, bench.pinF, "3"));
    Array<GraphPinValueEntry> pins(bench.env.allocator);
    const auto list = [&](Guid graph, Guid node) noexcept {
        auto read = bench.model->Read();
        return read && editor::CollectGraphPinValues(bench.env.allocator, read.Value().View(),
                                                     graph, node, pins);
    };
    REQUIRE(list(SampleMain, ValuesNode));
    REQUIRE(pins.Size() == 3);
    CHECK(pins[0].pin == bench.pinV && pins[1].pin == bench.pinF && pins[2].pin == bench.pinR);
    CHECK(!pins[0].isStored && pins[1].isStored && !pins[2].isStored);
    CHECK(pins[1].name.SourcePattern() == "F" && !pins[1].isConnected);

    // 이어진 핀도 들고, 고아 핀은 들지 않는다.
    REQUIRE(list(SampleMain, SampleAdd));
    REQUIRE(pins.Size() == 2);
    CHECK(pins[0].isConnected && pins[1].isConnected);
    REQUIRE(list(SampleMain, Id(999)));
    CHECK(pins.IsEmpty());

    GraphPinValueWriter writer(bench.env.allocator, &bench);
    const SharedPtr<editor::GraphViewModel> model(bench.model);
    const GraphPinValuePlace place{SampleMain, ValuesNode, bench.pinF};
    CHECK(writer.Reset(model, place));
    CHECK(bench.model->lastTitle.View() == GraphPinValueWriter::ResetTitle().SourcePattern());
    CHECK(!bench.Stored(ValuesNode, bench.pinF));
    CHECK(!writer.Reset(model, place));
}

// 함께 실행할 명령은 값과 한 묶음이라 되돌리기 한 번에 돌아온다. 그것이 실패하면 값도 쓰지 않는다.
TEST(GraphView_PinValueFollowUpSharesTheUndo) {
    FieldBench bench;
    REQUIRE(bench.Make());
    GraphPinValueWriter writer(bench.env.allocator, &bench);
    const SharedPtr<editor::GraphViewModel> model(bench.model);
    const GraphPinValuePlace place{SampleMain, ValuesNode, bench.pinF};
    usize resets = 0;
    bool fails = false;
    writer.SetFollowUp(editor::GraphPinValueFollowUp::CreateLambda(
        [&](const GraphPinValuePlace& at, const GraphNode& node, const GraphPinValue* value,
            GraphCommandList& out) noexcept {
            CHECK(at.pin == bench.pinF && node.id == ValuesNode);
            resets += value == nullptr ? 1 : 0;
            if (fails) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            return out.RenameGraph(SampleCollapsed, value == nullptr ? "Reset" : "Followed");
        }));
    const auto hasFollowUp = [&]() noexcept {
        for (const GraphLayout& layout : bench.sample.layout.graphs) {
            if (layout.graph == SampleCollapsed) {
                return layout.title.View() == "Followed";
            }
        }

        return false;
    };

    GraphPinValue value;
    value.kind = GraphPinValueKind::Float;
    value.components[0] = 2.0;
    const usize undo = bench.inner->UndoCount();
    CHECK(writer.Commit(model, place, value).accepted);
    CHECK(bench.Stored(ValuesNode, bench.pinF) == Optional<double>(2.0) && hasFollowUp());
    CHECK(bench.inner->UndoCount() == undo + 1);
    REQUIRE(bench.model->Undo().IsSuccess());
    CHECK(!bench.Stored(ValuesNode, bench.pinF) && !hasFollowUp());

    CHECK(writer.Commit(model, place, value).accepted);
    CHECK(writer.Reset(model, place) && resets == 1);
    CHECK(!bench.Stored(ValuesNode, bench.pinF) && !hasFollowUp());

    fails = true;
    CHECK(!writer.Commit(model, place, value).accepted);
    CHECK(!bench.Stored(ValuesNode, bench.pinF));
}

} // namespace graph_pin_value_field_tests_file
