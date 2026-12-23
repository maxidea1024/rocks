#include "../Private/GraphPinValueEditor.h"
#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvasClipboard.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeLayout.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/MetricStyles.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/VectorInputBox.h>

// 노드 안 핀 값 편집기 시험이다(Docs/Design/NodeGraph 11.4.7절 NG5e2a GD-V51–GD-V56 — 창 없이):
// 보임 조건(입력·Data·미연결·정책·고아 읽기 전용·읽기 전용 모델), 칸 commit → Execute 하나와 제목,
// 같은 값 명령 없음, 기본값 → Reset, Encode 거부(되돌림·Info·사유), 모델 거부(Warning·되돌림),
// 망가진 값
// "---"·Warning 한 번·덮어쓰기, 성분 하나 commit, 색 bracket(실시간·닫기 undo 하나·취소·팝업 유지),
// Esc 되돌림·캔버스 초점, 편집기 안 Delete가 캔버스 명령이 아님, LOD 숨김(크기 유지·초점 칸 확정),
// 켜진 편집기 누름은 노드 drag가 아니고 꺼진 편집기 누름은 노드 drag, 연결되면 편집기가 사라짐,
// 줄바꿈 배치.

using namespace rocks;

namespace graph_pin_value_editor_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphNodeElement;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeStyle;
using editor::GraphPinRowInput;
using editor::GraphPinValueEditor;
using editor::test::CanvasViewport;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;

// 시험이 더하는 노드 종류와 id다: Test.Values는 입력 V(Vector)·F(Float)·R(Float, ReadOnly)·
// H(Float, Hidden)와 출력 Result(Float)다.
constexpr Guid ValuesNode = Id(70);
constexpr StringView RejectedLog = "Graph node {Node} pin value was rejected (reason {Reason})";
constexpr StringView UnreadLog = "Graph node {Node} pin value could not be read ({Error})";
constexpr StringView ModelRejectLog =
    "A graph canvas could not change a pin value ({Error}, issue {Issue})";
// 편집기 초점 시험의 리플렉션 Registry 문맥 id("PINVALUE")다.
constexpr Guid PinValueObjectContext{0x50494E56414C5545ull, 1};

// 쓰기가 늘 실패하는 빈 클립보드다(복제가 켜지게만 한다 — 실행되면 아무것도 쓰지 않는다).
Result<void> PinValueClipboardRead(String& output) noexcept {
    output.Clear();
    return Result<void>::Success();
}

Result<void> PinValueClipboardWrite(StringView) noexcept {
    return Result<void>::Failure(ErrorCode::NotReady);
}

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

// 편집기는 연결 없는 입력 Data 핀(정책 Hidden 아님)에만 있다. ReadOnly 정책과 고아 핀은 보이되
// 꺼져 있고, 망가진 저장 값은 "---"이며 (노드, 핀)마다 Warning 한 번이다.
TEST(GraphView_PinValueEditorVisibility) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    PinValueBench bench;
    REQUIRE(bench.Make());

    GraphPinValueEditor* f = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(f != nullptr);
    CHECK(f->Kind() == GraphPinValueKind::Float && f->Value().editable && f->IsEnabled());
    CHECK(f->Numeric() != nullptr && f->Numeric()->Value() && *f->Numeric()->Value() == 0.0);
    GraphPinValueEditor* v = bench.Editor(ValuesNode, bench.pinV);
    REQUIRE(v != nullptr);
    CHECK(v->Kind() == GraphPinValueKind::Vector3 && v->Vector() != nullptr &&
          v->Vector()->ComponentCount() == 3);
    GraphPinValueEditor* r = bench.Editor(ValuesNode, bench.pinR);
    REQUIRE(r != nullptr);
    CHECK(!r->Value().editable && !r->IsEnabled());
    CHECK(bench.Editor(ValuesNode, bench.pinH) == nullptr);

    // 연결된 입력·흐름 핀은 편집기가 없다.
    CHECK(bench.Editor(SampleAdd, bench.env.pinA) == nullptr);
    CHECK(bench.Editor(SampleAdd, bench.env.pinB) == nullptr);
    CHECK(bench.Editor(SampleDynamic, bench.env.pinItem1) == nullptr);
    CHECK(bench.Editor(SampleStepA, bench.env.pinIn) == nullptr);
    CHECK(bench.Editor(SampleDynamic, bench.env.pinItem0) != nullptr);

    // 망가진 저장 값(시험 Record가 Vec4가 아님): 미정 "---"이고 고칠 수 있다.
    GraphPinValueEditor* corrupt = bench.Editor(SampleDefaults, bench.env.pinA);
    REQUIRE(corrupt != nullptr);
    CHECK(corrupt->Value().corrupt && corrupt->Value().stored && corrupt->Value().editable);
    CHECK(!corrupt->Numeric()->Value());
    // 고아 입력 핀 Gone(값 있음)은 lastType(Vector) 서술로 읽기 전용이다.
    GraphPinValueEditor* orphan = bench.Editor(SampleAdd, bench.env.pinGone);
    REQUIRE(orphan != nullptr);
    CHECK(orphan->Kind() == GraphPinValueKind::Vector3 && !orphan->Value().editable &&
          !orphan->IsEnabled() && orphan->Value().corrupt);
    CHECK(logs.Count(LogLevel::Warning, UnreadLog) == 2);

    // 전부 다시 만들어도 Warning은 다시 남기지 않는다.
    bench.canvas->SetPinVisibility(editor::GraphPinVisibility::HideNoConnectionNoDefault);
    REQUIRE(bench.Paint());
    CHECK(logs.Count(LogLevel::Warning, UnreadLog) == 2);
    CHECK(bench.Editor(ValuesNode, bench.pinF) != nullptr);
}

// 읽기 전용 모델이면 편집기는 보이되 꺼져 있다.
TEST(GraphView_PinValueEditorReadOnlyModel) {
    PinValueBench bench;
    REQUIRE(bench.Make(true));
    GraphPinValueEditor* f = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(f != nullptr);
    CHECK(!f->Value().editable && !f->IsEnabled());
}

// 칸 commit은 Execute 하나(제목 Change Number Pin Value)이고, 같은 값은 명령이 없고, 기본값은
// Reset이다. 편집기는 다시 채우기에서 다시 쓴다.
TEST(GraphView_PinValueEditorCommit) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    GraphPinValueEditor* f = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(f != nullptr);
    REQUIRE(bench.TypeNumber(ValuesNode, bench.pinF, "2.5"));
    CHECK(bench.model->executes == 1);
    CHECK(bench.model->lastTitle.View() == "Change Number Pin Value");
    CHECK(bench.Stored(ValuesNode, bench.pinF) == Optional<double>(2.5));
    CHECK(bench.inner->UndoCount() == 2);
    CHECK(bench.Editor(ValuesNode, bench.pinF) == f);
    CHECK(f->Value().stored && *f->Numeric()->Value() == 2.5);

    REQUIRE(bench.TypeNumber(ValuesNode, bench.pinF, "2.5"));
    CHECK(bench.model->executes == 1);
    REQUIRE(bench.TypeNumber(ValuesNode, bench.pinF, "0"));
    CHECK(bench.model->executes == 2);
    CHECK(!bench.Stored(ValuesNode, bench.pinF));
    CHECK(!bench.Editor(ValuesNode, bench.pinF)->Value().stored);
}

// 에셋 칸: 호스트 공장이 만들고, 고르면 편집 하나로 반영한다. 읽기 전용이면 칸은 남고 고르기만
// 꺼진다. 핀이 사라진 뒤에 온 고르기는 버린다.
TEST(GraphView_PinValueEditorAsset) {
    PinValueBench bench;
    editor::GraphAssetFieldArgs field;
    uint32 made = 0;
    uint32 refreshed = 0;
    bench.assetFields = editor::GraphAssetFieldFactory::CreateLambda(
        [&](editor::GraphAssetFieldArgs&& args) noexcept {
            using Made = Result<editor::GraphAssetField>;
            auto element = SharedPtr<ui::Overlay>::TryMake(*args.allocator, *args.allocator);
            if (!element) {
                return Made::Failure(element.Error());
            }

            ++made;
            field = Move(args);
            return Made::Success(
                {.element = SharedPtr<ui::Element>(element.Value()),
                 .refresh = Delegate<Result<void>()>::CreateLambda([&refreshed]() noexcept {
                     ++refreshed;
                     return Result<void>::Success();
                 })});
        });
    REQUIRE(bench.Make(false, GraphPinValueKind::Asset));
    GraphPinValueEditor* editor = bench.Editor(ValuesNode, bench.pinV);
    // 표본의 다른 Vector 핀에도 칸이 생긴다. 이 노드는 문서의 마지막이라 field는 이 핀의 것이다.
    REQUIRE(editor != nullptr && made > 0);
    const uint32 initial = made;
    CHECK(editor->HasAssetField() && editor->TextEntry() == nullptr && editor->IsEnabled());
    CHECK(field.assetType == TestPinAssetType && field.current.Execute().IsNull());
    CHECK(field.enabled.Execute());

    const AssetId picked{Guid{0, 77}};
    const uint32 before = refreshed;
    field.onChanged.Execute(picked);
    REQUIRE(bench.Paint());
    CHECK(bench.model->executes == 1 && bench.model->lastTitle.View() == "Change Asset Pin Value");
    CHECK(bench.Stored(ValuesNode, bench.pinV) == Optional<double>(77.0));
    CHECK(field.current.Execute() == picked && refreshed > before && made == initial);
    // 비우면 기본값(없음)이라 저장 값이 사라진다.
    field.onChanged.Execute(AssetId{});
    REQUIRE(bench.Paint());
    CHECK(!bench.Stored(ValuesNode, bench.pinV) && field.current.Execute().IsNull());

    bench.model->readOnly = true;
    REQUIRE(bench.canvas->SetModel(bench.model) && bench.Paint());
    editor = bench.Editor(ValuesNode, bench.pinV);
    REQUIRE(editor != nullptr);
    CHECK(editor->IsEnabled() && !field.enabled.Execute());

    // 통지 없이 바뀐 읽기 전용은 SyncReadOnly가 본다. 그대로면 다시 만들지 않는다.
    const uint64 rebuilds = bench.canvas->NodeRebuildCount();
    bench.canvas->SyncReadOnly();
    REQUIRE(bench.Paint());
    CHECK(bench.canvas->NodeRebuildCount() == rebuilds);
    bench.model->readOnly = false;
    bench.canvas->SyncReadOnly();
    REQUIRE(bench.Paint());
    CHECK(bench.canvas->NodeRebuildCount() == rebuilds + 1 && field.enabled.Execute());

    REQUIRE(bench.canvas->SetModel({}));
    const uint32 executed = bench.model->executes;
    field.onChanged.Execute(picked);
    CHECK(bench.model->executes == executed);
    // 다음 배치가 편집기를 없앤 뒤에는 남은 field가 비어 있고 꺼져 있다.
    REQUIRE(bench.Paint());
    CHECK(field.current.Execute().IsNull() && !field.enabled.Execute());
}

// 공장이 없으면 에셋 id를 읽기 전용 글로 보인다. 공장이 실패해도 같다.
TEST(GraphView_PinValueEditorAssetWithoutHost) {
    for (const bool failing : {false, true}) {
        PinValueBench bench;
        if (failing) {
            bench.assetFields = editor::GraphAssetFieldFactory::CreateLambda(
                [](editor::GraphAssetFieldArgs&&) noexcept {
                    return Result<editor::GraphAssetField>::Failure(ErrorCode::NotFound);
                });
        }

        REQUIRE(bench.Make(false, GraphPinValueKind::Asset));
        GraphPinValueEditor* editor = bench.Editor(ValuesNode, bench.pinV);
        REQUIRE(editor != nullptr && editor->TextEntry() != nullptr);
        CHECK(!editor->HasAssetField() && !editor->IsEnabled());
        CHECK(editor->TextEntry()->Editor().GetText().IsEmpty());
        CHECK(bench.Editor(ValuesNode, bench.pinF) != nullptr);
    }
}

// Encode 거부는 칸을 되돌리고 Info와 사유를 남긴다. 모델 거부는 Warning과 되돌림이다.
TEST(GraphView_PinValueEditorReject) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    PinValueBench bench;
    REQUIRE(bench.Make());
    GraphPinValueEditor* f = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(f != nullptr);
    REQUIRE(bench.TypeNumber(ValuesNode, bench.pinF, "150"));
    CHECK(bench.model->executes == 0);
    CHECK(logs.Count(LogLevel::Info, RejectedLog) == 1);
    CHECK(f->RejectReason().SourcePattern() == TestPinValueMessage);
    CHECK(f->Numeric()->TextBox()->HasError());
    CHECK(*f->Numeric()->Value() == 0.0);

    // 받아들인 반영이 사유를 지운다.
    REQUIRE(bench.TypeNumber(ValuesNode, bench.pinF, "3"));
    CHECK(bench.model->executes == 1 && f->RejectReason().IsEmpty());
    CHECK(!f->Numeric()->TextBox()->HasError());

    bench.model->refuseExecutes = true;
    REQUIRE(bench.TypeNumber(ValuesNode, bench.pinF, "4"));
    CHECK(logs.Count(LogLevel::Warning, ModelRejectLog) == 1);
    CHECK(*f->Numeric()->Value() == 3.0);
    CHECK(bench.Stored(ValuesNode, bench.pinF) == Optional<double>(3.0));
}

// 망가진 저장 값은 새 값이 덮는다(같은 값 비교에서 다름).
TEST(GraphView_PinValueEditorCorruptOverwrite) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.TypeNumber(SampleDefaults, bench.env.pinA, "0"));
    CHECK(bench.model->executes == 1);
    CHECK(bench.Stored(SampleDefaults, bench.env.pinA) == Optional<double>());
    GraphPinValueEditor* fixed = bench.Editor(SampleDefaults, bench.env.pinA);
    REQUIRE(fixed != nullptr);
    CHECK(!fixed->Value().corrupt && !fixed->Value().stored);
}

// 성분 칸은 그 성분만 바꾼 값으로 commit한다(제목 Change Vector Pin Value).
TEST(GraphView_PinValueEditorVectorComponent) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    GraphPinValueEditor* v = bench.Editor(ValuesNode, bench.pinV);
    REQUIRE(v != nullptr && v->Vector() != nullptr);
    ui::NumericEntryBox* y = v->Vector()->Entry(1);
    REQUIRE(y != nullptr && y->TextBox() != nullptr);
    REQUIRE(bench.Type(*y->TextBox(), "7"));
    CHECK(bench.model->executes == 1);
    CHECK(bench.model->lastTitle.View() == "Change Vector Pin Value");
    CHECK(bench.Stored(ValuesNode, bench.pinV, 0) == Optional<double>(0.0));
    CHECK(bench.Stored(ValuesNode, bench.pinV, 1) == Optional<double>(7.0));
    CHECK(bench.Stored(ValuesNode, bench.pinV, 2) == Optional<double>(0.0));
}

// 벡터 성분 칸은 인스펙터 벡터 행과 같은 모양이다(11.4.10절 ME0b): 칸 안 왼쪽 축 색 막대 하나
// (칸 안에 겹친다 — 글자 칸 자리는 칸 왼쪽 그대로), 바깥 이름표 없음, 성분 이름은 툴팁 앞머리다.
TEST(GraphView_PinValueEditorVectorAxisBars) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    GraphPinValueEditor* v = bench.Editor(ValuesNode, bench.pinV);
    REQUIRE(v != nullptr && v->Vector() != nullptr);
    for (uint32 component = 0; component < v->Vector()->ComponentCount(); ++component) {
        ui::NumericEntryBox* entry = v->Vector()->Entry(component);
        REQUIRE(entry != nullptr);
        CHECK(!entry->ToolTipPrefix().IsEmpty());
        const Box2<float> bounds = entry->GetGeometry().WindowBounds().Value();
        CHECK(bounds.Size().x > 0.0f);
        const ui::Element* bar = nullptr;
        usize extra = 0;
        for (usize index = 0; index < entry->ChildCount(); ++index) {
            const ui::Element* child = entry->ChildAt(index);
            if (child != entry->Spin() && child != entry->TextBox() && child != entry->Toggle()) {
                bar = child;
                ++extra;
            }
        }

        REQUIRE(extra == 1);
        REQUIRE(bar != nullptr);
        const Box2<float> barBounds = bar->GetGeometry().WindowBounds().Value();
        // 막대는 칸 안이고 칸 높이보다 좁다(글자 이름표가 아니다).
        CHECK(barBounds.min.x >= bounds.min.x && barBounds.max.x <= bounds.max.x);
        CHECK(barBounds.min.y >= bounds.min.y && barBounds.max.y <= bounds.max.y);
        CHECK(barBounds.Size().x < bounds.Size().y);
        // 글 상자 여백은 다른 값 칸과 같고, 글자는 테마 계산(막대 여백 + 막대 폭 + 간격 —
        // 인스펙터와 같은 식)으로 막대 뒤에서 시작한다(막대를 가리지 않는다).
        REQUIRE(entry->TextBox() != nullptr);
        const Box2<float> textBounds = entry->TextBox()->GetGeometry().WindowBounds().Value();
        CHECK(textBounds.min.x == bounds.min.x);
        CHECK(entry->TextBox()->GetStyle().padding ==
              bench.canvas->NodeStyle().pinValueTextPadding);
        const float barEnd = ui::DefaultMetricValue(ui::VectorInputLabelPaddingMetric).x +
                             ui::NumericNarrowColorLabelWidth;
        const float textLeft = barEnd + ui::DefaultMetricValue(ui::VectorInputAxisBarTextGapMetric);
        CHECK(entry->TextBox()->Editor().ContentPadding().x == textLeft);
        // 막대 끝과 글자 시작 사이는 칸 단위로 테마 간격(기본 5 — UE 3은 그래프 배율에서 붙어
        // 보인다)이다. 창 좌표는 캔버스 배율이 곱해져 있어 칸 단위로 되돌린다.
        const float scale = bounds.Size().x / entry->GetGeometry().size.x;
        const float gap = (textBounds.min.x - barBounds.max.x) / scale +
                          entry->TextBox()->Editor().ContentPadding().x;
        CHECK(math::Abs(gap - ui::VectorInputAxisBarTextGapValue) < 0.001f);
    }
}

// 색은 실시간 bracket 하나다: 바꾸는 동안 다시 채워도 팝업이 남고, 확인은 undo 하나, 취소는 원래
// 색이다.
TEST(GraphView_PinValueEditorColorBracket) {
    PinValueBench bench;
    REQUIRE(bench.Make(false, GraphPinValueKind::Color));
    GraphPinValueEditor* color = bench.Editor(ValuesNode, bench.pinV);
    REQUIRE(color != nullptr && color->ColorButton() != nullptr);
    const usize undo = bench.inner->UndoCount();
    REQUIRE(color->ColorButton()->Open());
    REQUIRE(bench.Paint());
    REQUIRE(color->ColorButton()->Picker() != nullptr);
    ui::EditableTextBox* hex = color->ColorButton()->Picker()->HexBox();
    REQUIRE(hex != nullptr);
    REQUIRE(bench.Type(*hex, "FF0000"));
    CHECK(bench.inner->InteractionOwner() == bench.canvas.Get());
    CHECK(bench.Stored(ValuesNode, bench.pinV, 0).ValueOr(0.0) > 0.99);
    // 실시간 변경 뒤 다시 채우기에도 팝업이 남는다.
    CHECK(color->ColorButton()->Picker() != nullptr);
    CHECK(bench.Editor(ValuesNode, bench.pinV) == color);
    color->ColorButton()->Picker()->Ok();
    REQUIRE(bench.Paint());
    CHECK(bench.inner->InteractionOwner() == nullptr);
    CHECK(bench.inner->UndoCount() == undo + 1);
    CHECK(bench.Stored(ValuesNode, bench.pinV, 0).ValueOr(0.0) > 0.99);

    // 취소는 원래 색이고 기록이 없다.
    REQUIRE(color->ColorButton()->Open());
    REQUIRE(bench.Paint());
    REQUIRE(color->ColorButton()->Picker() != nullptr);
    hex = color->ColorButton()->Picker()->HexBox();
    REQUIRE(hex != nullptr);
    REQUIRE(bench.Type(*hex, "0000FF"));
    CHECK(bench.inner->InteractionOwner() == bench.canvas.Get());
    color->ColorButton()->Picker()->Cancel();
    REQUIRE(bench.Paint());
    CHECK(bench.inner->InteractionOwner() == nullptr);
    CHECK(bench.inner->UndoCount() == undo + 1);
    CHECK(bench.Stored(ValuesNode, bench.pinV, 0).ValueOr(0.0) > 0.99);
    CHECK(bench.Stored(ValuesNode, bench.pinV, 2).ValueOr(1.0) < 0.01);
}

// 바깥이 색 bracket을 닫으면 다음 변경이 Info와 함께 새 bracket을 연다.
TEST(GraphView_PinValueEditorColorBracketClosedOutside) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    PinValueBench bench;
    REQUIRE(bench.Make(false, GraphPinValueKind::Color));
    GraphPinValueEditor* color = bench.Editor(ValuesNode, bench.pinV);
    REQUIRE(color != nullptr && color->ColorButton() != nullptr);
    REQUIRE(color->ColorButton()->Open());
    REQUIRE(bench.Paint());
    REQUIRE(color->ColorButton()->Picker() != nullptr);
    ui::EditableTextBox* hex = color->ColorButton()->Picker()->HexBox();
    REQUIRE(hex != nullptr);
    REQUIRE(bench.Type(*hex, "FF0000"));
    REQUIRE(bench.inner->InteractionOwner() == bench.canvas.Get());
    REQUIRE(bench.inner->CancelInteraction(bench.canvas.Get()).IsSuccess());
    REQUIRE(bench.Paint());
    REQUIRE(color->ColorButton()->Picker() != nullptr);
    hex = color->ColorButton()->Picker()->HexBox();
    REQUIRE(hex != nullptr);
    REQUIRE(bench.Type(*hex, "00FF00"));
    CHECK(bench.inner->InteractionOwner() == bench.canvas.Get());
    CHECK(logs.Count(LogLevel::Info,
                     "Graph node {Node} pin value bracket was closed outside the canvas; a new "
                     "one opens") == 1);
    CHECK(logs.Count(LogLevel::Warning, "Graph node {Node} pin value bracket is not open") == 0);
    color->ColorButton()->Picker()->Ok();
    REQUIRE(bench.Paint());
    CHECK(bench.inner->InteractionOwner() == nullptr);
    CHECK(bench.Stored(ValuesNode, bench.pinV, 1).ValueOr(0.0) > 0.99);
}

// 편집기 안 Esc는 친 글을 되돌리고 초점을 캔버스로 돌린다. 편집기 안 Delete·Shift+BackSpace는
// 캔버스 명령이 아니다.
TEST(GraphView_PinValueEditorKeys) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    GraphPinValueEditor* f = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(f != nullptr);
    const Guid selected[] = {ValuesNode};
    bench.canvas->SetSelection(selected);
    ui::EditableTextBox& box = *f->Numeric()->TextBox();
    String shown(bench.env.allocator);
    REQUIRE(shown.TryAppend(box.Editor().GetText()));
    REQUIRE(bench.Type(box, "9", input::Key::None));
    // 글 상자가 처리하지 않는 Ctrl+D도 캔버스 명령이 아니다(복제가 켜져 있어도 받지 않는다).
    TypeRegistry types(bench.env.allocator);
    RegistryOptions registryOptions;
    registryOptions.names = &bench.env.names;
    ObjectRegistry objects(bench.env.allocator, types, PinValueObjectContext, registryOptions);
    {
        GraphTextContext text(bench.env.allocator, bench.env.names, objects, objects.OwnerAccess());
        bench.canvas->SetClipboard(
            {.text = &text,
             .sourceAsset = Guid(),
             .platform = ui::Platform{.readClipboardText = &PinValueClipboardRead,
                                      .writeClipboardText = &PinValueClipboardWrite}});
        CHECK(bench.canvas->CanDuplicateSelection());
        REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
        const Result<bool> duplicated =
            bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::D));
        REQUIRE(duplicated);
        CHECK(!duplicated.Value());
        REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
        REQUIRE(bench.Paint());
        bench.canvas->SetClipboard({});
    }

    CHECK(objects.Shutdown(objects.OwnerAccess()));
    CHECK(types.Shutdown());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete)));
    REQUIRE(bench.Paint());
    CHECK(bench.Node(ValuesNode) != nullptr);
    // Shift+BackSpace(Delete and Reconnect 보조 키)도 글 상자가 받는다(NG5f2).
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Backspace)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    REQUIRE(bench.Paint());
    CHECK(bench.Node(ValuesNode) != nullptr);
    // 정리 단축키(Shift+W 정렬·Q 곧게 펴기·Shift+Q 자동 배치)도 글 상자가 받는다(NG6a).
    const Guid both[] = {ValuesNode, SampleParamA};
    bench.canvas->SetSelection(both);
    REQUIRE(bench.canvas->CanAlignSelection());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::W)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Q)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Q)));
    REQUIRE(bench.Paint());
    CHECK(bench.model->executes == 0);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    REQUIRE(bench.Paint());
    CHECK(bench.app.GetFocus(0).Get() == bench.canvas.Get());
    CHECK(bench.model->executes == 0);
    CHECK(box.Editor().GetText() == shown.View());
    // 캔버스에 초점이 있으면 Delete는 캔버스 명령이다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete)));
    REQUIRE(bench.Paint());
    CHECK(bench.Node(ValuesNode) == nullptr);
}

// Low 이하에서는 편집기를 숨기되 노드 크기는 그대로이고, 초점 있는 칸은 숨기기 전에 확정한다.
TEST(GraphView_PinValueEditorDetail) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    GraphPinValueEditor* f = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(f != nullptr);
    const Vec2 size = bench.Node(ValuesNode)->Layout().size;
    REQUIRE(bench.Type(*f->Numeric()->TextBox(), "7", input::Key::None));
    editor::GraphViewTransform view = bench.canvas->View();
    view.zoomLevel = 6;
    bench.canvas->SetView(view);
    REQUIRE(bench.Paint());
    CHECK(f->GetVisibility() == ui::Visibility::Hidden);
    CHECK(bench.Node(ValuesNode)->Layout().size == size);
    CHECK(bench.model->executes == 1);
    CHECK(bench.Stored(ValuesNode, bench.pinF) == Optional<double>(7.0));
    // 확정은 배치 전이라 같은 배치에서 노드 내용이 새 값을 보인다.
    GraphPinValueEditor* shown = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(shown != nullptr);
    CHECK(shown->Value().stored && shown->Value().value.components[0] == 7.0);
    CHECK(bench.app.GetFocus(0).Get() == bench.canvas.Get());
}

// 켜진 편집기 누름은 편집기가 받아 노드 drag가 아니고, 꺼진 편집기 누름은 노드 drag다.
TEST(GraphView_PinValueEditorPress) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    GraphPinValueEditor* f = bench.Editor(ValuesNode, bench.pinF);
    REQUIRE(f != nullptr);
    const Vec2 at = bench.Center(*f);
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, at));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, at + Vec2{40, 0}));
    CHECK(!bench.canvas->NodeDragOpen() && !bench.canvas->ConnectDragOpen());
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, at + Vec2{40, 0}));
    REQUIRE(bench.Paint());

    GraphPinValueEditor* r = bench.Editor(ValuesNode, bench.pinR);
    REQUIRE(r != nullptr);
    const Vec2 off = bench.Center(*r);
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, off));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, off + Vec2{40, 0}));
    CHECK(bench.canvas->NodeDragOpen());
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, off + Vec2{40, 0}));
}

// 핀이 연결되면 편집기가 사라진다.
TEST(GraphView_PinValueEditorConnected) {
    PinValueBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Editor(ValuesNode, bench.pinF) != nullptr);
    GraphCommandList link(bench.env.allocator);
    REQUIRE(link.Connect(SampleMain,
                         MakeEdge(SampleParamB, bench.env.pinValue, ValuesNode, bench.pinF)));
    REQUIRE(bench.model->Execute(link, Text::FromValue("Link")).IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(bench.Editor(ValuesNode, bench.pinF) == nullptr);
    CHECK(bench.Editor(ValuesNode, bench.pinV) != nullptr);
}

// 이름 + 간격 + 편집기가 150을 넘으면 편집기를 이름 아래 줄로 내린다(그림·끝점은 첫 줄 가운데).
TEST(GraphView_PinValueLayoutWrap) {
    SystemAllocator allocator;
    const GraphNodeStyle style;
    const GraphPinRowInput rows[] = {{{30, 12}, {64, 18}, PinKind::Data},
                                     {{100, 12}, {64, 18}, PinKind::Data}};
    GraphNodeLayoutInput input;
    input.titleSize = {40, 14};
    input.inputs = rows;
    GraphNodeLayout layout(allocator);
    REQUIRE(editor::ComputeGraphNodeLayout(style, input, layout));
    const editor::GraphPinRowLayout& inline_ = layout.inputs[0];
    CHECK(!inline_.wrapped);
    CHECK(inline_.editor.min.x == inline_.label.max.x + style.pinLabelGap);
    const editor::GraphPinRowLayout& wrapped = layout.inputs[1];
    CHECK(wrapped.wrapped);
    CHECK(wrapped.editor.min.x == wrapped.label.min.x);
    CHECK(wrapped.editor.min.y >= wrapped.label.max.y + style.pinValueWrapGap);
    CHECK(wrapped.endpoint.y == wrapped.icon.Center().y);
    CHECK(wrapped.endpoint.y < wrapped.editor.min.y);
    CHECK(wrapped.slot.Size().y > inline_.slot.Size().y);
}

} // namespace graph_pin_value_editor_tests_file
