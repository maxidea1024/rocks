#pragma once

#include "../Private/GraphPinValueEditor.h"
#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"

#include <GraphView/GraphNodeElement.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphPinValue.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>

// 핀 값 칸 시험의 장면이다(Docs/Design/NodeGraph 11.4.7절·11.4.22절). 노드 위의 칸과 Details의
// 칸이 함께 쓴다.
namespace rocks::editor::test::pin_value {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

// 시험이 더하는 노드 종류와 id다: Test.Values는 입력 V(Vector)·F(Float)·R(Float, ReadOnly)·
// H(Float, Hidden)와 출력 Result(Float)다.
inline constexpr Guid ValuesNode = Id(70);

struct PinValueBench {
    PinValueBench() noexcept
        : sample(env), ids(TestIdSeed, Id(0xCA7A6)), commands(env.allocator), app(env.allocator),
          title(env.allocator) {
    }

    ~PinValueBench() noexcept {
        app.Shutdown();
    }

    // 표본 문서에 Test.Values 노드를 더해 캔버스로 그린다. readOnly면 모델이 읽기 전용이다.
    bool Make(bool readOnly = false,
              GraphPinValueKind vectorKind = GraphPinValueKind::Vector3) noexcept {
        if (!env.ready || !sample.ok) {
            return false;
        }

        env.schema.pinValues = true;
        env.schema.vectorKind = vectorKind;
        typeValues = env.Intern("Test.Values");
        pinV = env.Intern("V");
        pinF = env.Intern("F");
        pinR = env.Intern("R");
        pinH = env.Intern("H");
        PinDescriptor readOnlyPin = InputPin(pinR, TestFloatType, "R");
        readOnlyPin.valuePolicy = PinValuePolicy::ReadOnly;
        PinDescriptor hiddenPin = InputPin(pinH, TestFloatType, "H");
        hiddenPin.valuePolicy = PinValuePolicy::Hidden;
        const PinDescriptor pins[] = {InputPin(pinV, TestVectorType, "V"),
                                      InputPin(pinF, TestFloatType, "F"), readOnlyPin, hiddenPin,
                                      OutputPin(env.pinResult, TestFloatType, "Result")};
        NodeTypeDescriptor values;
        values.type = typeValues;
        values.staticPins = pins;
        if (!env.Register(values)) {
            return false;
        }

        auto made = editor::GraphMutatorModel::TryMake(env.allocator, sample.document,
                                                       sample.layout, env.registry, ids);
        if (!made) {
            return false;
        }

        inner = made.Value();
        GraphCommandList add(env.allocator);
        if (!add.AddNode(SampleMain, MakeNode(env, ValuesNode, typeValues),
                         MakeLayout(env, ValuesNode, 0, 600)) ||
            !inner->Execute(add, Text::FromValue("Add")).IsSuccess()) {
            return false;
        }

        auto forwarding =
            SharedPtr<GraphForwardingModel>::TryMake(env.allocator, env.allocator, inner);
        auto shaper =
            SharedPtr<editor::test::GraphViewTestShaper>::TryMake(env.allocator, env.allocator);
        if (!forwarding || !shaper || !forwarding.Value()->Listen()) {
            return false;
        }

        model = forwarding.Value();
        model->readOnly = readOnly;
        auto element = SharedPtr<GraphCanvas>::TryMake(env.allocator, env.allocator,
                                                       SharedPtr<ui::TextShaper>(shaper.Value()));
        auto overlay = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        if (!element || !overlay || !overlay.Value()->TryAddChild(element.Value())) {
            return false;
        }

        root = overlay.Value();
        canvas = element.Value();
        canvas->SetAssetFieldFactory(Move(assetFields));
        if (!canvas->SetModel(model) || !commands.ok ||
            !canvas->SetCommands(&commands.generic, &commands.graphEditor, &commands.bindings)) {
            return false;
        }

        app.SetClock(clock.Function());
        app.SetRoot(root);
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(CanvasViewport, {}), 1));
    }

    const GraphNodeElement* Node(Guid node) const noexcept {
        return canvas->FindNodeElement(node);
    }

    // node의 입력 pin 편집기다(없으면 null).
    GraphPinValueEditor* Editor(Guid node, Name pin) const noexcept {
        const GraphNodeElement* element = Node(node);
        if (element == nullptr) {
            return nullptr;
        }

        const auto& inputs = element->Content().inputs;
        for (usize index = 0; index < inputs.Size(); ++index) {
            if (inputs[index].key == pin) {
                return static_cast<GraphPinValueEditor*>(element->PinValueEditorAt(index));
            }
        }

        return nullptr;
    }

    // box에 초점을 주고 글을 바꿔 친 뒤 end 키다(Enter면 commit).
    bool Type(ui::EditableTextBox& box, StringView text,
              input::Key end = input::Key::Enter) noexcept {
        if (!app.SetFocus(0, box.Editor(), ui::FocusCause::Pointer) ||
            !box.Editor().SetText(StringView())) {
            return false;
        }

        for (usize index = 0; index < text.ByteCount(); ++index) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index])))) {
                return false;
            }
        }

        if (end != input::Key::None && !app.RouteKey(0, input::InputEvent::KeyDown(end))) {
            return false;
        }

        return Paint();
    }

    bool TypeNumber(Guid node, Name pin, StringView text) noexcept {
        GraphPinValueEditor* found = Editor(node, pin);
        return found != nullptr && found->Numeric() != nullptr &&
               found->Numeric()->TextBox() != nullptr && Type(*found->Numeric()->TextBox(), text);
    }

    // 저장된 입력 값의 성분이다(저장 값이 없거나 읽지 못하면 비었다).
    Optional<double> Stored(Guid node, Name pin, usize component = 0) noexcept {
        auto read = model->Read();
        if (!read) {
            return {};
        }

        for (const Graph& graph : read.Value().Document().graphs) {
            for (const GraphNode& candidate : graph.nodes) {
                if (!(candidate.id == node)) {
                    continue;
                }

                const PinValueEntry* entry = FindInputDefault(candidate, pin);
                if (entry == nullptr) {
                    return {};
                }

                GraphPinValueQuery query;
                query.allocator = &env.allocator;
                GraphPinValue value;
                if (!env.schema.DecodePinValue(query, entry->value.bytes.View(), value)) {
                    return {};
                }

                return value.components[component];
            }
        }

        return {};
    }

    Vec2 Center(const ui::Element& element) const noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    bool Pointer(ui::PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        return static_cast<bool>(app.RoutePointer(event));
    }

    TestEnv env;
    Sample sample;
    SeededGraphIdSource ids;
    // 캔버스 명령 목록이 참조한다(캔버스보다 먼저 만들어 늦게 부서진다).
    editor::test::GraphViewTestCommands commands;
    // app보다 먼저 만들어 늦게 부서진다(app이 시계 delegate를 쥔다).
    ui::ManualClock clock;
    SharedPtr<editor::GraphMutatorModel> inner;
    SharedPtr<GraphForwardingModel> model;
    // Make가 캔버스에 준다(에셋 칸 시험).
    editor::GraphAssetFieldFactory assetFields;
    SharedPtr<GraphCanvas> canvas;
    SharedPtr<ui::Overlay> root;
    ui::Application app;
    String title;
    Name typeValues;
    Name pinV;
    Name pinF;
    Name pinR;
    Name pinH;
};

} // namespace rocks::editor::test::pin_value
