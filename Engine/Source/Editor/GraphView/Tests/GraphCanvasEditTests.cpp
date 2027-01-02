#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"
#include "GraphViewTestShaper.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvasClipboard.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Text.h>
#include <NodeGraphTools/GraphPaste.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>

#include <Base/InitializerList.h>

// 캔버스 편집 명령 시험이다(Docs/Design/NodeGraph 11.4.8절 NG5f1 GD-V61–GD-V70): 시험 Generic 셋
// 단축키(Ctrl+C·V·X·D·A·Z·Y, Delete·BackSpace)의 실행·켜짐, 조각 JSON 클립보드 왕복(정규 글·붙인
// 노드·평균 자리 격자·조각 간선·바깥 간선·제목·undo 바이트), 거부(조각 아님·깨진 조각·다른
// 도메인·schema 거부와 손으로 만든 복제 금지 조각의 진단·남은 노드 자리·읽기·쓰기 실패·문맥 없음),
// 같은 문서 조건의 바깥 간선, 붙이는 자리 규칙, Cut(쓰기 실패 포함)·Duplicate, 읽기 전용·몸짓 중
// (노드 drag·연결 drag — Undo·Redo는 받아서 버림)·명령 없음, 노드 메뉴 General 항목·단축키, 두
// 캔버스 bracket 소유(Busy).

using namespace rocks;

namespace graph_canvas_edit_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphCanvasClipboard;
using editor::GraphNodeElement;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;
using ui::PointerEventType;

constexpr StringView EditLeftOutLog =
    "Paste left out part of graph node {Node} (code {Code}): {Message}";
constexpr StringView EditIgnoredLog =
    "A graph canvas ignored {Action} while a graph edit is in progress";

// 시험 리플렉션 Registry 문맥 id("EDITTEST")와 문서 에셋 id다.
constexpr Guid EditObjectContext{0x4544495454455354ull, 1};
constexpr Guid EditAsset = Id(0xA55E7);
// 복제만 되는 노드(지울 수 없음)와 지우기만 되는 노드(복제 금지)다.
constexpr Guid EditFixedNode = Id(97);
constexpr Guid EditSingleNode = Id(98);

// 1:1 보기의 노드 자리다(800 × 600 안). 그 밖의 노드는 화면 밖이다.
constexpr Vec2 EditPlaceParamA{64, 64};
constexpr Vec2 EditPlaceParamB{64, 224};
constexpr Vec2 EditPlaceAdd{384, 64};
constexpr Vec2 EditPlaceFixed{384, 288};
constexpr Vec2 EditPlaceSingle{608, 64};
constexpr Vec2 EditFarOrigin{3200, 3200};
constexpr float EditFarSpacing = 400;

Vec2 EditPlace(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return EditPlaceParamA;
    }

    if (node == SampleParamB) {
        return EditPlaceParamB;
    }

    if (node == SampleAdd) {
        return EditPlaceAdd;
    }

    if (node == EditFixedNode) {
        return EditPlaceFixed;
    }

    if (node == EditSingleNode) {
        return EditPlaceSingle;
    }

    return {EditFarOrigin.x + EditFarSpacing * static_cast<float>(index), EditFarOrigin.y};
}

// 메모리 클립보드다(클립보드 함수가 함수 포인터라 파일 정적 버퍼 — 대역 생성자가 비운다).
constexpr usize EditClipboardCapacity = 256 * 1024;
char EditClipboardBytes[EditClipboardCapacity];
usize EditClipboardSize = 0;
bool EditClipboardReadFails = false;
bool EditClipboardWriteFails = false;

Result<void> EditClipboardRead(String& output) noexcept {
    if (EditClipboardReadFails) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    output.Clear();
    return output.TryAppend(StringView(EditClipboardBytes, EditClipboardSize));
}

Result<void> EditClipboardWrite(StringView text) noexcept {
    if (EditClipboardWriteFails) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (text.ByteCount() > EditClipboardCapacity) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize index = 0; index < text.ByteCount(); ++index) {
        EditClipboardBytes[index] = text.Data()[index];
    }

    EditClipboardSize = text.ByteCount();
    return Result<void>::Success();
}

StringView EditClipboardText() noexcept {
    return StringView(EditClipboardBytes, EditClipboardSize);
}

RegistryOptions EditNames(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

// 편집 명령 대역이다: 표본에 복제만·지우기만 노드를 더하고 1:1 보기 캔버스를 전달 모델(제목·
// 실행 수)과 메모리 클립보드로 연다.
struct EditBench {
    explicit EditBench(bool readOnly = false) noexcept
        : types(bench.env.allocator),
          objects(bench.env.allocator, types, EditObjectContext, EditNames(bench.env.names)),
          text(bench.env.allocator, bench.env.names, objects, objects.OwnerAccess()) {
        EditClipboardSize = 0;
        EditClipboardReadFails = false;
        EditClipboardWriteFails = false;
        ok = Setup(readOnly);
    }

    ~EditBench() noexcept {
        if (bench.canvas.Get() != nullptr) {
            bench.canvas->SetClipboard({});
        }

        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(types.Shutdown());
    }

    bool Setup(bool readOnly) noexcept {
        TestEnv& env = bench.env;
        NodeTypeDescriptor fixed;
        fixed.type = env.Intern("Test.EditFixed");
        fixed.capabilities = NodeCapabilities::CanDuplicate;
        NodeTypeDescriptor single;
        single.type = env.Intern("Test.EditSingle");
        single.capabilities = NodeCapabilities::CanDelete;
        if (!env.registry.RegisterNodeType(env.domain, fixed, ModuleLease()) ||
            !env.registry.RegisterNodeType(env.domain, single, ModuleLease()) ||
            !bench.sample.Main().nodes.TryPushBack(MakeNode(env, EditFixedNode, fixed.type)) ||
            !bench.sample.Main().nodes.TryPushBack(MakeNode(env, EditSingleNode, single.type)) ||
            !bench.sample.layout.graphs[0].nodes.TryPushBack(
                MakeLayout(env, EditFixedNode, 0, 0)) ||
            !bench.sample.layout.graphs[0].nodes.TryPushBack(
                MakeLayout(env, EditSingleNode, 0, 0))) {
            return false;
        }

        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position = EditPlace(layout.node, index++);
        }

        if (!bench.Make()) {
            return false;
        }

        auto wrapped =
            SharedPtr<GraphForwardingModel>::TryMake(env.allocator, env.allocator, bench.model);
        if (!wrapped || !wrapped.Value()->Listen()) {
            return false;
        }

        model = wrapped.Value();
        model->readOnly = readOnly;
        bench.canvas->SetOnContextMenu({});
        if (!bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(model))) {
            return false;
        }

        bench.canvas->SetClipboard(MemoryClipboard());
        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    GraphCanvasClipboard MemoryClipboard() noexcept {
        return {.text = &text,
                .sourceAsset = EditAsset,
                .platform = ui::Platform{.readClipboardText = &EditClipboardRead,
                                         .writeClipboardText = &EditClipboardWrite}};
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 키 하나를 캔버스에 보낸다(처리됐으면 true).
    bool Key(input::Key key, bool control = false, bool shift = false) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        chord.control = control;
        chord.shift = shift;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() &&
               bench.Paint();
    }

    bool MoveTo(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left) && bench.Paint();
    }

    void Select(std::initializer_list<Guid> nodes) noexcept {
        Array<Guid> list(bench.env.allocator);
        for (const Guid& node : nodes) {
            (void)list.TryPushBack(Guid(node));
        }

        bench.canvas->SetSelection(list.View());
    }

    bool SelectionIs(std::initializer_list<Guid> nodes) noexcept {
        if (bench.canvas->Selection().Count() != nodes.size()) {
            return false;
        }

        for (const Guid& node : nodes) {
            if (!bench.canvas->IsSelected(node)) {
                return false;
            }
        }

        return true;
    }

    const Graph* Main() noexcept {
        auto read = model->Read();
        if (!read) {
            return nullptr;
        }

        for (const Graph& graph : read.Value().Document().graphs) {
            if (graph.id == SampleMain) {
                return &graph;
            }
        }

        return nullptr;
    }

    usize NodeCount() noexcept {
        const Graph* graph = Main();
        return graph != nullptr ? graph->nodes.Size() : 0;
    }

    bool HasNode(Guid id) noexcept {
        const Graph* graph = Main();
        if (graph == nullptr) {
            return false;
        }

        for (const GraphNode& node : graph->nodes) {
            if (node.id == id) {
                return true;
            }
        }

        return false;
    }

    Optional<Vec2> PositionOf(Guid node) noexcept {
        auto read = model->Read();
        if (!read) {
            return {};
        }

        for (const GraphLayout& graph : read.Value().Layout().graphs) {
            for (const NodeLayout& layout : graph.nodes) {
                if (layout.node == node) {
                    return layout.position;
                }
            }
        }

        return {};
    }

    bool HasEdge(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        const Graph* graph = Main();
        if (graph == nullptr) {
            return false;
        }

        for (const GraphEdge& edge : graph->edges) {
            if (edge.fromNode == from && edge.fromPin == fromPin && edge.toNode == to &&
                edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    Array<uint8> Bytes() noexcept {
        auto read = model->Read();
        return read ? DocumentBytes(bench.env, read.Value().Document(), read.Value().Layout())
                    : Array<uint8>(bench.env.allocator);
    }

    // nodes 조각의 정규 JSON이다(구현과 따로 CopyGraphFragment·WriteGraphFragmentJson로 짓는다).
    String Canonical(std::initializer_list<Guid> nodes, Name domain = Name()) noexcept {
        String out(bench.env.allocator);
        Array<Guid> list(bench.env.allocator);
        for (const Guid& node : nodes) {
            (void)list.TryPushBack(Guid(node));
        }

        auto read = model->Read();
        GraphFragment fragment(bench.env.allocator);
        if (!read || !CopyGraphFragment(read.Value().Document(), &read.Value().Layout(),
                                        read.Value().Registry(), SampleMain, list.View(), {},
                                        EditAsset, fragment)) {
            return out;
        }

        if (!(domain == Name())) {
            fragment.domain = domain;
        }

        StringBuilder<> written(bench.env.allocator);
        if (WriteGraphFragmentJson(text, fragment, {}, written)) {
            (void)out.TryAppend(written.View());
        }

        return out;
    }

    // ParamB와, 복제 금지 종류(Test.EditSingle)로 바꿔 Add 자리(384, 64)에 둔 EditFixed의 조각
    // 글이다(손으로 만든 글 — Copy는 복제 금지 노드를 담지 않는다).
    String HandmadeFragment() noexcept {
        String out(bench.env.allocator);
        Array<Guid> list(bench.env.allocator);
        (void)list.TryPushBack(Guid(SampleParamB));
        (void)list.TryPushBack(Guid(EditFixedNode));
        GraphFragment fragment(bench.env.allocator);
        {
            auto read = model->Read();
            if (!read || !CopyGraphFragment(read.Value().Document(), &read.Value().Layout(),
                                            read.Value().Registry(), SampleMain, list.View(), {},
                                            EditAsset, fragment)) {
                return out;
            }
        }

        for (GraphFragmentNode& entry : fragment.nodes) {
            if (entry.node.id == EditFixedNode) {
                entry.node.type = bench.env.Intern("Test.EditSingle");
                entry.layout.position = EditPlaceAdd;
            }
        }

        StringBuilder<> written(bench.env.allocator);
        if (WriteGraphFragmentJson(text, fragment, {}, written)) {
            (void)out.TryAppend(written.View());
        }

        return out;
    }

    // node의 direction 핀 key 위젯 가운데 패널 점이다(없으면 (-1, -1)).
    Vec2 Pin(Guid node, PinDirection direction, Name key) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const bool input = direction == PinDirection::Input;
        const auto& pins = input ? element->Content().inputs : element->Content().outputs;
        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (pins[index].key == key) {
                return bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                         rows[index].widget.Center());
            }
        }

        return {-1, -1};
    }

    // 지금 그래프에 새로 생긴(before에 없던) 노드 id다(그래프 순서).
    Array<Guid> NewNodes(Span<const Guid> before) noexcept {
        Array<Guid> found(bench.env.allocator);
        const Graph* graph = Main();
        if (graph == nullptr) {
            return found;
        }

        for (const GraphNode& node : graph->nodes) {
            bool old = false;
            for (const Guid& id : before) {
                old = old || id == node.id;
            }

            if (!old) {
                (void)found.TryPushBack(Guid(node.id));
            }
        }

        return found;
    }

    Array<Guid> NodeIds() noexcept {
        Array<Guid> ids(bench.env.allocator);
        const Graph* graph = Main();
        if (graph != nullptr) {
            for (const GraphNode& node : graph->nodes) {
                (void)ids.TryPushBack(Guid(node.id));
            }
        }

        return ids;
    }

    // 열린 문맥 메뉴의 항목들이다(제목·구분선 제외).
    Array<ui::MenuRow*> Rows() noexcept {
        Array<ui::MenuRow*> rows(bench.env.allocator);
        ui::MenuPanel* panel = bench.canvas->OpenedContextMenu();
        if (panel == nullptr) {
            return rows;
        }

        for (usize index = 0; index < panel->ChildCount(); ++index) {
            ui::Element* child = panel->ChildAt(index);
            if (child != nullptr && child->IsA<ui::MenuRow>()) {
                (void)rows.TryPushBack(&ui::StaticElementCast<ui::MenuRow>(*child));
            }
        }

        return rows;
    }

    bool RowsAre(std::initializer_list<StringView> labels) noexcept {
        const Array<ui::MenuRow*> rows = Rows();
        if (rows.Size() != labels.size()) {
            return false;
        }

        usize index = 0;
        for (StringView label : labels) {
            if (rows[index++]->LabelText() != label) {
                return false;
            }
        }

        return true;
    }

    ui::MenuRow* Row(StringView label) noexcept {
        for (ui::MenuRow* row : Rows()) {
            if (row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    // label 항목의 단축키 칸이 chord의 단축키 Text인지다(Docs/Design/Localization 8.5절 LZ3k3b).
    bool RowShortcutIs(StringView label, ui::KeyChord chord) noexcept {
        ui::MenuRow* row = Row(label);
        auto expected = ui::KeyChordText(chord);
        return row != nullptr && expected && !expected.Value().IsEmpty() &&
               row->KeybindingText().IsIdentical(expected.Value());
    }

    CanvasBench bench;
    TypeRegistry types;
    ObjectRegistry objects;
    GraphTextContext text;
    SharedPtr<GraphForwardingModel> model;
    bool ok = false;
};

ui::KeyChord EditControl(input::Key key) noexcept {
    return ui::KeyChord{.key = key, .control = true};
}

// Copy: 선택의 복제할 수 있는 노드를 정규 조각 JSON으로 쓴다(모델은 그대로). 복제할 노드가 없으면
// 꺼지고 키를 넘긴다.
TEST(GraphView_EditCopyText) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    edit.Select({SampleParamA, SampleAdd});
    CHECK(canvas.CanCopySelection());
    CHECK(edit.Key(input::Key::C, true));
    const String expected = edit.Canonical({SampleParamA, SampleAdd});
    CHECK(!expected.View().IsEmpty());
    CHECK(EditClipboardText() == expected.View());
    CHECK(edit.model->executes == 0);
    // 복제 금지 노드만 고르면 꺼진다(클립보드 그대로).
    edit.Select({EditSingleNode});
    CHECK(!canvas.CanCopySelection());
    CHECK(!edit.Key(input::Key::C, true));
    CHECK(!canvas.CopySelection());
    CHECK(EditClipboardText() == expected.View());
    // 섞인 선택은 복제할 수 있는 노드만 담는다.
    edit.Select({EditSingleNode, EditFixedNode});
    CHECK(canvas.CopySelection());
    CHECK(EditClipboardText() == edit.Canonical({EditFixedNode}).View());
    // 선택이 없으면 할 것이 없다.
    canvas.ClearSelection();
    CHECK(!canvas.CopySelection());
}

// 주석: 노드 없이도 복사·잘라내기가 켜지고, 붙인 주석이 붙인 노드와 함께 선택된다(NG6b1 GD-V97).
TEST(GraphView_EditComments) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    const auto comments = [&edit]() noexcept -> usize {
        auto read = edit.model->Read();
        return read ? read.Value().Layout().graphs[0].comments.Size() : 0;
    };
    const Guid nodes[] = {SampleParamA};
    const Guid boxes[] = {SampleComment};
    canvas.SetSelection(nodes, boxes);
    CHECK(edit.Key(input::Key::C, true));
    const usize nodeCount = edit.NodeCount();
    REQUIRE(edit.MoveTo({500, 400}));
    CHECK(edit.Key(input::Key::V, true));
    CHECK(edit.NodeCount() == nodeCount + 1 && comments() == 2);
    CHECK(canvas.Selection().Count() == 1 && !canvas.IsSelected(SampleParamA));
    CHECK(canvas.SelectedComments().Count() == 1 && !canvas.IsCommentSelected(SampleComment));
    // 붙인 상자는 고른 테두리로 보인다.
    for (const Guid& pasted : canvas.SelectedComments()) {
        CHECK(canvas.CommentShownSelected(pasted));
    }

    REQUIRE(edit.model->Undo().IsSuccess() && edit.bench.Paint());
    CHECK(comments() == 1 && !edit.model->CanUndo());

    // 주석만: 잘라내면 안의 노드는 남고, 복제하면 새 주석만 고른다.
    canvas.SetSelection({}, boxes);
    CHECK(canvas.CanCopySelection());
    CHECK(edit.Key(input::Key::D, true));
    CHECK(comments() == 2 && canvas.Selection().IsEmpty());
    CHECK(canvas.SelectedComments().Count() == 1 && !canvas.IsCommentSelected(SampleComment));
    REQUIRE(edit.model->Undo().IsSuccess() && edit.bench.Paint());
    canvas.SetSelection({}, boxes);
    CHECK(edit.Key(input::Key::X, true));
    CHECK(comments() == 0 && edit.NodeCount() == nodeCount && canvas.SelectedComments().IsEmpty());
    REQUIRE(edit.model->Undo().IsSuccess() && edit.bench.Paint());
    CHECK(comments() == 1 && !edit.model->CanUndo());
}

// Paste: 평균 자리가 붙이는 점에 오게 옮기고 옮김 양을 격자에 맞춘다. 붙인 노드만 선택하고 조각
// 간선을 잇고 제목 "Paste" undo 하나다. 바깥 간선은 schema가 허락할 때만 잇는다.
TEST(GraphView_EditPaste) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    GraphCanvas& canvas = edit.Canvas();
    TestEnv& env = edit.bench.env;
    edit.Select({SampleParamA, SampleAdd});
    REQUIRE(canvas.CopySelection());
    const Array<uint8> before = edit.Bytes();
    const Array<Guid> oldIds = edit.NodeIds();
    REQUIRE(edit.MoveTo({500, 400}));
    CHECK(canvas.PastePoint() == Vec2(500, 400));
    CHECK(canvas.CanPasteClipboard());
    CHECK(edit.Key(input::Key::V, true));
    CHECK(edit.model->lastTitle.View() == "Paste");
    const Array<Guid> pasted = edit.NewNodes(oldIds.View());
    REQUIRE(pasted.Size() == 2);
    CHECK(canvas.Selection().Count() == 2 && canvas.IsSelected(pasted[0]) &&
          canvas.IsSelected(pasted[1]));
    // 평균 (224, 64) → (500, 400): 옮김 (276, 336)을 격자 16에 맞춰 (272, 336)이다.
    const Optional<Vec2> first = edit.PositionOf(pasted[0]);
    const Optional<Vec2> second = edit.PositionOf(pasted[1]);
    REQUIRE(first && second);
    const bool firstIsParam = *first == Vec2(336, 400);
    CHECK(firstIsParam ? *second == Vec2(656, 400)
                       : (*first == Vec2(656, 400) && *second == Vec2(336, 400)));
    const Guid newParam = firstIsParam ? pasted[0] : pasted[1];
    const Guid newAdd = firstIsParam ? pasted[1] : pasted[0];
    CHECK(edit.HasEdge(newParam, env.pinValue, newAdd, env.pinA));
    // 바깥 간선(Reroute → Add.B)은 잇지 않는다(시험 schema 기본 — Info).
    CHECK(!edit.HasEdge(SampleReroute, env.pinOut, newAdd, env.pinB));
    CHECK(logs.Count(LogLevel::Info, "Paste did not reconnect an outside link of graph node "
                                     "{Node}: {Message}") > 0);
    CHECK(logs.Count(LogLevel::Warning, "Paste left out part of graph node {Node} (code {Code}): "
                                        "{Message}") == 0);
    const Array<uint8> after = edit.Bytes();
    CHECK(canvas.UndoEdit());
    CHECK(SameBytes(edit.Bytes(), before));
    CHECK(canvas.RedoEdit());
    CHECK(SameBytes(edit.Bytes(), after));
    // schema가 허락하면 같은 문서의 바깥 간선을 다시 잇는다.
    env.schema.reconnectExternal = true;
    const Array<Guid> beforeSecond = edit.NodeIds();
    REQUIRE(canvas.PasteClipboardAt({500, 800}));
    const Array<Guid> again = edit.NewNodes(beforeSecond.View());
    REQUIRE(again.Size() == 2);
    const bool againParam = edit.PositionOf(again[0]) == Optional<Vec2>(Vec2(336, 800));
    CHECK(edit.HasEdge(SampleReroute, env.pinOut, againParam ? again[1] : again[0], env.pinB));
    // 같은 문서가 아니면(대상 AssetId가 조각과 다르거나 0) schema가 허락해도 잇지 않는다.
    GraphCanvasClipboard foreignAsset = edit.MemoryClipboard();
    foreignAsset.sourceAsset = Id(0xB0B);
    canvas.SetClipboard(foreignAsset);
    const Array<Guid> beforeThird = edit.NodeIds();
    REQUIRE(canvas.PasteClipboardAt({500, 1200}));
    const Array<Guid> third = edit.NewNodes(beforeThird.View());
    REQUIRE(third.Size() == 2);
    CHECK(!edit.HasEdge(SampleReroute, env.pinOut, third[0], env.pinB) &&
          !edit.HasEdge(SampleReroute, env.pinOut, third[1], env.pinB));
    GraphCanvasClipboard noAsset = edit.MemoryClipboard();
    noAsset.sourceAsset = Guid();
    canvas.SetClipboard(noAsset);
    edit.Select({SampleParamA, SampleAdd});
    REQUIRE(canvas.CopySelection());
    const Array<Guid> beforeFourth = edit.NodeIds();
    REQUIRE(canvas.PasteClipboardAt({500, 1600}));
    const Array<Guid> fourth = edit.NewNodes(beforeFourth.View());
    REQUIRE(fourth.Size() == 2);
    CHECK(!edit.HasEdge(SampleReroute, env.pinOut, fourth[0], env.pinB) &&
          !edit.HasEdge(SampleReroute, env.pinOut, fourth[1], env.pinB));
}

// 거부: 조각 아닌 글·깨진 조각·다른 도메인은 Info와 변경 없음, schema 거부는 진단 Warning(나머지는
// 붙인다), 읽기·쓰기 실패는 Warning, text 문맥이 없으면 Info와 꺼짐이다.
TEST(GraphView_EditPasteRejects) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    GraphCanvas& canvas = edit.Canvas();
    TestEnv& env = edit.bench.env;
    const usize nodes = edit.NodeCount();

    REQUIRE(EditClipboardWrite("hello"));
    CHECK(!canvas.CanPasteClipboard());
    CHECK(!edit.Key(input::Key::V, true));
    CHECK(!canvas.PasteClipboard());
    CHECK(logs.Count(LogLevel::Info, "The clipboard holds no graph fragment to paste") == 1);

    REQUIRE(EditClipboardWrite("{\"format\": \"rocks.graph-fragment\""));
    CHECK(canvas.CanPasteClipboard());
    CHECK(!canvas.PasteClipboard());
    CHECK(logs.Count(LogLevel::Info, "The clipboard text is not a graph fragment ({Code} at "
                                     "{Line}:{Column}: {Message})") == 1);

    const String foreign = edit.Canonical({SampleParamA}, env.Intern("Other"));
    REQUIRE(!foreign.View().IsEmpty());
    REQUIRE(EditClipboardWrite(foreign.View()));
    CHECK(!canvas.PasteClipboard());
    CHECK(logs.Count(LogLevel::Info, "The graph fragment belongs to another graph domain") == 1);
    CHECK(edit.NodeCount() == nodes && edit.model->executes == 0);

    // schema가 Add를 거부하면 진단 Warning 하나이고 ParamB만 붙는다(둘 사이 간선 없음). 왼쪽 위·
    // 평균은 뺀 Add까지 센다: 평균 (224, 144) → 패널 가운데 (400, 300), 옮김 (176, 156)을 격자에
    // 맞춰 (176, 160)이라 ParamB는 (240, 384)다.
    env.schema.deniedPasteType = env.typeAdd;
    edit.Select({SampleParamB, SampleAdd});
    REQUIRE(canvas.CopySelection());
    const Array<Guid> beforeDenied = edit.NodeIds();
    CHECK(canvas.PasteClipboard());
    CHECK(edit.NodeCount() == nodes + 1);
    const Array<Guid> denied = edit.NewNodes(beforeDenied.View());
    REQUIRE(denied.Size() == 1);
    CHECK(edit.PositionOf(denied[0]) == Optional<Vec2>(Vec2(240, 384)));
    CHECK(logs.Count(LogLevel::Warning, EditLeftOutLog) == 1);
    env.schema.deniedPasteType = Name();

    // 손으로 만든 조각의 복제 금지 노드는 CannotDuplicate 진단으로 빠지고, 남은 ParamB 자리는 같은
    // 규칙(조각 전체 기준)이다.
    const String handmade = edit.HandmadeFragment();
    REQUIRE(!handmade.View().IsEmpty());
    REQUIRE(EditClipboardWrite(handmade.View()));
    const Array<Guid> beforeHandmade = edit.NodeIds();
    CHECK(canvas.PasteClipboardAt({400, 300}));
    const Array<Guid> handmadePasted = edit.NewNodes(beforeHandmade.View());
    REQUIRE(handmadePasted.Size() == 1);
    CHECK(edit.PositionOf(handmadePasted[0]) == Optional<Vec2>(Vec2(240, 384)));
    CHECK(logs.Count(LogLevel::Warning, EditLeftOutLog) == 2);

    // 켜짐 질의의 읽기 실패는 같은 오류마다 Warning 한 번이다(키 경로는 실행이 없다).
    EditClipboardReadFails = true;
    CHECK(!canvas.CanPasteClipboard());
    CHECK(!canvas.CanPasteClipboard());
    CHECK(logs.Count(LogLevel::Warning, "A graph canvas could not read the clipboard to check for "
                                        "a graph fragment ({Error})") == 1);
    CHECK(!canvas.PasteClipboard());
    CHECK(logs.Count(LogLevel::Warning, "A graph canvas could not read the clipboard ({Error})") ==
          1);
    EditClipboardReadFails = false;
    EditClipboardWriteFails = true;
    CHECK(!canvas.CopySelection());
    CHECK(logs.Count(LogLevel::Warning, "A graph canvas could not write the clipboard ({Error})") ==
          1);
    EditClipboardWriteFails = false;

    canvas.SetClipboard({});
    CHECK(logs.Count(LogLevel::Info,
                     "A graph canvas has no clipboard text context; copy and paste are "
                     "unavailable") == 1);
    CHECK(!canvas.CanCopySelection() && !canvas.CanPasteClipboard() && !canvas.CanCutSelection() &&
          !canvas.CanDuplicateSelection());
    CHECK(!edit.Key(input::Key::C, true));
    CHECK(!canvas.CopySelection());
    CHECK(logs.Count(LogLevel::Info, "A graph canvas has no clipboard text context to {Action}") ==
          1);
}

// 붙이는 자리: 처음은 패널 가운데, 포인터 이동은 그 그래프 점, 오른쪽 pan 중이면 패널 가운데,
// SetGraph는 지우고, 커서가 패널 위면 합성 이동이 새 그래프의 커서 점을 다시 알린다.
TEST(GraphView_EditPastePoint) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    const Vec2 center = CanvasViewport * 0.5f;
    CHECK(canvas.PastePoint() == center);
    REQUIRE(edit.MoveTo({100, 120}));
    CHECK(canvas.PastePoint() == Vec2(100, 120));
    REQUIRE(edit.bench.Pointer(PointerEventType::Down, {200, 200}, input::MouseButton::Right));
    REQUIRE(edit.bench.Pointer(PointerEventType::Move, {260, 230}, input::MouseButton::Right));
    CHECK(canvas.Panning());
    CHECK(canvas.PastePoint() == canvas.View().PanelToGraph(center));
    CHECK(!(canvas.PastePoint() == center));
    REQUIRE(edit.bench.Pointer(PointerEventType::Up, {260, 230}, input::MouseButton::Right));
    REQUIRE(edit.MoveTo({150, 50}));
    CHECK(canvas.PastePoint() == canvas.View().PanelToGraph({150, 50}));
    REQUIRE(canvas.SetGraph(SampleCollapsed));
    CHECK(canvas.PastePoint() == canvas.View().PanelToGraph(center));
    // 커서는 그대로 패널 위다. 합성 이동(20.14절)이 새 그래프의 커서 점을 다시 알린다. 합성은 배치
    // 전이라 새 view를 배치한 다음 프레임에 맞는다(UE도 앞 프레임 기준으로 합성한다).
    REQUIRE(edit.bench.Paint());
    REQUIRE(edit.bench.Paint());
    CHECK(canvas.PastePoint() == canvas.View().PanelToGraph({150, 50}));
}

// Cut: 복제할 수 있고 지울 수 있는 노드만 지우고(제목 "Cut"), 남은 노드는 선택에 남는다. 클립보드는
// 복제할 수 있는 노드 조각이다.
TEST(GraphView_EditCut) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    const Array<uint8> before = edit.Bytes();
    const String expected = edit.Canonical({SampleParamA, EditFixedNode});
    edit.Select({SampleParamA, EditFixedNode, EditSingleNode});
    CHECK(canvas.CanCutSelection());
    CHECK(edit.Key(input::Key::X, true));
    CHECK(edit.model->lastTitle.View() == "Cut");
    CHECK(!edit.HasNode(SampleParamA));
    CHECK(edit.HasNode(EditFixedNode) && edit.HasNode(EditSingleNode));
    CHECK(edit.SelectionIs({EditFixedNode, EditSingleNode}));
    CHECK(EditClipboardText() == expected.View());
    CHECK(canvas.UndoEdit());
    CHECK(SameBytes(edit.Bytes(), before));
    // 지울 수 없는 노드·복제 금지 노드만이면 꺼진다.
    edit.Select({EditFixedNode});
    CHECK(!canvas.CanCutSelection());
    CHECK(!edit.Key(input::Key::X, true));
    edit.Select({EditSingleNode});
    CHECK(!canvas.CanCutSelection());
    CHECK(!canvas.CutSelection());
    CHECK(edit.HasNode(EditSingleNode));
    // 클립보드에 쓰지 못하면 지우지 않는다(Warning, 실행 없음 — 노드를 잃지 않는다).
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    const uint32 executes = edit.model->executes;
    EditClipboardWriteFails = true;
    edit.Select({SampleParamA});
    CHECK(canvas.CanCutSelection());
    CHECK(!canvas.CutSelection());
    CHECK(edit.HasNode(SampleParamA) && edit.model->executes == executes);
    CHECK(edit.SelectionIs({SampleParamA}));
    CHECK(logs.Count(LogLevel::Warning, "A graph canvas could not write the clipboard ({Error})") ==
          1);
    EditClipboardWriteFails = false;
}

// Duplicate: 클립보드를 덮고 붙이는 자리에 붙인다(제목 "Duplicate", 새 노드 선택).
TEST(GraphView_EditDuplicate) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    REQUIRE(EditClipboardWrite("hello"));
    const Array<Guid> oldIds = edit.NodeIds();
    edit.Select({SampleParamB});
    REQUIRE(edit.MoveTo({300, 500}));
    CHECK(canvas.CanDuplicateSelection());
    CHECK(edit.Key(input::Key::D, true));
    CHECK(edit.model->lastTitle.View() == "Duplicate");
    CHECK(EditClipboardText() == edit.Canonical({SampleParamB}).View());
    const Array<Guid> added = edit.NewNodes(oldIds.View());
    REQUIRE(added.Size() == 1);
    CHECK(edit.SelectionIs({added[0]}));
    // (64, 224) → (300, 500): 옮김 (236, 276)을 격자에 맞춰 (240, 272)다.
    CHECK(edit.PositionOf(added[0]) == Optional<Vec2>(Vec2(304, 496)));
    CHECK(canvas.UndoEdit());
    CHECK(!edit.HasNode(added[0]));
}

// Delete·BackSpace·Ctrl+A·Ctrl+Z·Ctrl+Y·Ctrl+Shift+Z가 목록으로 실행되고, 할 것이 없으면 키를
// 넘긴다.
TEST(GraphView_EditKeys) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    CHECK(!canvas.CanUndoEdit() && !edit.Key(input::Key::Z, true));
    CHECK(edit.Key(input::Key::A, true));
    CHECK(canvas.Selection().Count() == edit.NodeCount());
    edit.Select({SampleParamA, EditFixedNode});
    CHECK(canvas.CanDeleteSelection());
    CHECK(edit.Key(input::Key::Delete));
    CHECK(!edit.HasNode(SampleParamA) && edit.HasNode(EditFixedNode));
    CHECK(edit.Key(input::Key::Z, true));
    CHECK(edit.HasNode(SampleParamA));
    CHECK(canvas.CanRedoEdit());
    CHECK(edit.Key(input::Key::Y, true));
    CHECK(!edit.HasNode(SampleParamA));
    CHECK(edit.Key(input::Key::Z, true));
    CHECK(edit.Key(input::Key::Z, true, true));
    CHECK(!edit.HasNode(SampleParamA));
    CHECK(canvas.UndoEdit());
    edit.Select({SampleParamB});
    CHECK(edit.Key(input::Key::Backspace));
    CHECK(!edit.HasNode(SampleParamB));
    // 지울 수 있는 노드가 없으면 꺼져 키를 넘긴다.
    edit.Select({EditFixedNode});
    CHECK(!canvas.CanDeleteSelection());
    CHECK(!edit.Key(input::Key::Delete));
}

// 읽기 전용이면 Copy만 켜지고, 몸짓 중이면 Copy 밖의 편집 명령이 꺼진다. 명령 목록이 없으면 편집
// 키를 받지 않는다(공개 함수는 된다). 셋에 없는 명령은 빼고 Warning이다.
TEST(GraphView_EditReadOnlyGestureAndCommands) {
    {
        EditBench edit(true);
        REQUIRE(edit.ok);
        GraphViewTestLogs logs;
        LogInstallScope installed(logs.logs);
        GraphCanvas& canvas = edit.Canvas();
        edit.Select({SampleParamA});
        CHECK(edit.Key(input::Key::C, true));
        CHECK(EditClipboardText() == edit.Canonical({SampleParamA}).View());
        CHECK(!edit.Key(input::Key::X, true) && !edit.Key(input::Key::V, true) &&
              !edit.Key(input::Key::D, true) && !edit.Key(input::Key::Delete));
        CHECK(!canvas.CutSelection());
        CHECK(!canvas.CanUndoEdit() && !canvas.UndoEdit());
        CHECK(logs.Count(LogLevel::Info, "A graph canvas cannot {Action} in a read-only graph") ==
              2);
        CHECK(edit.HasNode(SampleParamA) && edit.model->executes == 0);
    }

    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    edit.Select({SampleParamA});
    REQUIRE(canvas.CopySelection());
    REQUIRE(canvas.DuplicateSelection());
    const usize duplicated = edit.NodeCount();
    {
        GraphViewTestLogs gestureLogs;
        LogInstallScope gestureInstalled(gestureLogs.logs);
        // 노드 drag 중이다. Ctrl+Z·Ctrl+Y는 받아서 버린다(위로 넘기면 다른 문서 Undo — Info).
        const GraphNodeElement* element = canvas.FindNodeElement(SampleParamA);
        REQUIRE(element != nullptr);
        const Vec2 grab =
            canvas.View().GraphToPanel(element->GraphPosition() + element->Layout().title.Center());
        REQUIRE(edit.bench.Pointer(PointerEventType::Down, grab, input::MouseButton::Left));
        REQUIRE(edit.bench.Pointer(PointerEventType::Move, grab + Vec2{64, 0},
                                   input::MouseButton::Left));
        REQUIRE(canvas.NodeDragOpen());
        CHECK(canvas.CanCopySelection());
        CHECK(!canvas.CanPasteClipboard() && !canvas.CanCutSelection() &&
              !canvas.CanDuplicateSelection() && !canvas.CanDeleteSelection() &&
              !canvas.CanUndoEdit() && !canvas.CanRedoEdit());
        CHECK(!edit.Key(input::Key::V, true) && !edit.Key(input::Key::A, true));
        CHECK(edit.Key(input::Key::Z, true) && edit.Key(input::Key::Y, true));
        CHECK(gestureLogs.Count(LogLevel::Info, EditIgnoredLog) == 2);
        CHECK(canvas.NodeDragOpen() && edit.NodeCount() == duplicated);
        REQUIRE(
            edit.bench.Pointer(PointerEventType::Up, grab + Vec2{64, 0}, input::MouseButton::Left));
        CHECK(edit.NodeCount() == duplicated);

        // 연결 drag 중도 같다.
        edit.Select({SampleParamB});
        const Vec2 pin = edit.Pin(SampleParamB, PinDirection::Output, edit.bench.env.pinValue);
        REQUIRE(edit.bench.Pointer(PointerEventType::Down, pin, input::MouseButton::Left));
        REQUIRE(canvas.ConnectDragOpen());
        CHECK(!canvas.CanPasteClipboard() && !canvas.CanCutSelection() &&
              !canvas.CanDuplicateSelection() && !canvas.CanDeleteSelection() &&
              !canvas.CanUndoEdit());
        CHECK(!edit.Key(input::Key::Delete) && !edit.Key(input::Key::D, true));
        CHECK(edit.Key(input::Key::Z, true));
        CHECK(gestureLogs.Count(LogLevel::Info, EditIgnoredLog) == 3);
        CHECK(canvas.CancelInteraction());
        REQUIRE(edit.bench.Pointer(PointerEventType::Up, pin, input::MouseButton::Left));
        CHECK(edit.NodeCount() == duplicated && edit.HasNode(SampleParamB));
    }

    // 명령 목록이 없으면 편집 키를 넘긴다.
    REQUIRE(canvas.SetCommands(nullptr, nullptr, nullptr));
    CHECK(canvas.Commands() == nullptr);
    CHECK(!edit.Key(input::Key::C, true));
    CHECK(canvas.CopySelection());

    // 셋에 없는 명령은 그 명령만 빼고 Warning이다.
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    ui::CommandSet partial(edit.bench.env.allocator);
    REQUIRE(partial.Add(editor::GenericUndoCommand, Text(ui::CommonText::Undo),
                        Text(ui::CommonText::Undo),
                        {.primary = EditControl(input::Key::Z), .secondary = {}}));
    ui::BindingManager bindings(edit.bench.env.allocator);
    REQUIRE(bindings.Register(partial));
    REQUIRE(canvas.SetCommands(&partial, nullptr, &bindings));
    CHECK(canvas.Commands() != nullptr);
    CHECK(logs.Count(LogLevel::Warning,
                     "A graph canvas found no generic command {Command} to map") == 8);
    CHECK(edit.Key(input::Key::Z, true));
    CHECK(!edit.Key(input::Key::C, true));
    REQUIRE(canvas.SetCommands(nullptr, nullptr, nullptr));
    bindings.Unregister(partial);
}

// 노드 메뉴 General: Delete·Cut·Copy·Duplicate와 바인딩 단축키다. 클립보드 문맥이 없으면 복사
// 항목을 숨기고, 읽기 전용이면 Copy와 상하류 선택만 남는다.
TEST(GraphView_EditNodeMenu) {
    {
        EditBench edit;
        REQUIRE(edit.ok);
        GraphCanvas& canvas = edit.Canvas();
        REQUIRE(canvas.OpenNodeContextMenu(SampleParamA, EditPlaceParamA));
        REQUIRE(edit.bench.Paint());
        CHECK(edit.RowsAre({"Break Node Link(s)", "Delete", "Cut", "Copy", "Duplicate",
                            "Select Downstream Nodes", "Select Upstream Nodes", "Collapse Nodes",
                            "Alignment", "Auto Arrange"}));
        CHECK(edit.RowShortcutIs("Delete", ui::KeyChord{.key = input::Key::Delete}));
        CHECK(edit.RowShortcutIs("Cut", EditControl(input::Key::X)));
        CHECK(edit.RowShortcutIs("Copy", EditControl(input::Key::C)));
        CHECK(edit.RowShortcutIs("Duplicate", EditControl(input::Key::D)));
        ui::MenuRow* copy = edit.Row("Copy");
        REQUIRE(copy != nullptr);
        copy->Invoke();
        REQUIRE(edit.bench.Paint());
        CHECK(EditClipboardText() == edit.Canonical({SampleParamA}).View());
        // 클립보드 문맥이 없으면 복사 항목이 없다.
        canvas.SetClipboard({});
        REQUIRE(canvas.OpenNodeContextMenu(SampleParamA, EditPlaceParamA));
        REQUIRE(edit.bench.Paint());
        CHECK(
            edit.RowsAre({"Break Node Link(s)", "Delete", "Select Downstream Nodes",
                          "Select Upstream Nodes", "Collapse Nodes", "Alignment", "Auto Arrange"}));
        canvas.CloseContextMenu();
    }

    EditBench edit(true);
    REQUIRE(edit.ok);
    REQUIRE(edit.Canvas().OpenNodeContextMenu(SampleParamA, EditPlaceParamA));
    REQUIRE(edit.bench.Paint());
    CHECK(edit.RowsAre({"Copy", "Select Downstream Nodes", "Select Upstream Nodes"}));
    edit.Canvas().CloseContextMenu();
}

// bracket 소유: 첫째 캔버스의 노드 drag 동안 같은 모델의 둘째 캔버스 drag는 Busy·Warning으로
// 시작하지 않고, 남의 commit·cancel은 TransactionMismatch이며 첫째 bracket은 그대로다.
TEST(GraphView_EditBracketOwner) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    TestEnv& env = edit.bench.env;
    const GraphNodeElement* element = canvas.FindNodeElement(SampleParamA);
    REQUIRE(element != nullptr);
    const Vec2 grab =
        canvas.View().GraphToPanel(element->GraphPosition() + element->Layout().title.Center());
    REQUIRE(edit.bench.Pointer(PointerEventType::Down, grab, input::MouseButton::Left));
    REQUIRE(
        edit.bench.Pointer(PointerEventType::Move, grab + Vec2{64, 0}, input::MouseButton::Left));
    REQUIRE(canvas.NodeDragOpen());
    CHECK(edit.model->InteractionOwner() == &canvas);

    // 같은 모델의 둘째 캔버스(위에 붙임 — 다른 사용자 포인터).
    auto shaper =
        SharedPtr<editor::test::GraphViewTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<GraphCanvas>::TryMake(env.allocator, env.allocator,
                                                SharedPtr<ui::TextShaper>(shaper.Value()));
    REQUIRE(made);
    GraphCanvas& other = *made.Value();
    REQUIRE(other.SetModel(SharedPtr<editor::GraphViewModel>(edit.model)));
    REQUIRE(edit.bench.root->TryAddChild(made.Value()));
    REQUIRE(edit.bench.Paint());
    other.SetView(GraphViewTransform{});
    REQUIRE(edit.bench.Paint());
    const GraphNodeElement* otherElement = other.FindNodeElement(SampleParamB);
    REQUIRE(otherElement != nullptr);
    const Vec2 otherGrab = other.View().GraphToPanel(otherElement->GraphPosition() +
                                                     otherElement->Layout().title.Center());
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    const auto otherPointer = [&](PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        event.userId = 1;
        return static_cast<bool>(edit.bench.app.RoutePointer(event));
    };
    REQUIRE(otherPointer(PointerEventType::Down, otherGrab));
    REQUIRE(otherPointer(PointerEventType::Move, otherGrab + Vec2{64, 0}));
    CHECK(!other.NodeDragOpen());
    CHECK(logs.Count(LogLevel::Warning,
                     "A graph canvas could not open a node drag ({Error}, issue {Issue})") == 1);
    // 그 실패는 남의 bracket이라 Busy다.
    CHECK(edit.model->BeginInteraction(Text::FromValue("Other"), &other).issue ==
          editor::CommandIssue::Busy);
    CHECK(edit.model->InteractionOwner() == &canvas && canvas.NodeDragOpen());
    CHECK(edit.model->CommitInteraction(&other).issue == editor::CommandIssue::TransactionMismatch);
    CHECK(edit.model->CancelInteraction(&other).issue == editor::CommandIssue::TransactionMismatch);
    CHECK(edit.model->InteractionOwner() == &canvas);
    REQUIRE(otherPointer(PointerEventType::Up, otherGrab + Vec2{64, 0}));
    // 둘째 캔버스는 몸짓이 없어도 남의 bracket 동안 문서를 바꾸는 명령이 꺼진다.
    const Guid otherSelected[] = {SampleParamB};
    other.SetSelection(otherSelected);
    CHECK(!other.CanDeleteSelection() && !other.CanUndoEdit());
    // 첫째 drag는 그대로 끝난다(undo 하나).
    REQUIRE(edit.bench.Pointer(PointerEventType::Up, grab + Vec2{64, 0}, input::MouseButton::Left));
    CHECK(edit.model->InteractionOwner() == nullptr && edit.model->CanUndo());
    CHECK(edit.PositionOf(SampleParamA) == Optional<Vec2>(EditPlaceParamA + Vec2{64, 0}));
    (void)other.SetModel(SharedPtr<editor::GraphViewModel>());
}

// 노드 하나를 복사하면 선택과 보기는 그대로다. 복제할 수 없는 노드는 클립보드를 바꾸지 않는다.
TEST(GraphView_EditCopyNode) {
    EditBench edit;
    REQUIRE(edit.ok);
    edit.Select({SampleAdd});
    CHECK(edit.Canvas().CopyNode(SampleMain, SampleParamA));
    CHECK(EditClipboardText() == edit.Canonical({SampleParamA}).View());
    CHECK(edit.SelectionIs({SampleAdd}));
    CHECK(!edit.Canvas().CopyNode(SampleMain, EditSingleNode));
    CHECK(!edit.Canvas().CopyNode(SampleMain, Id(0xBAD)));
    CHECK(EditClipboardText() == edit.Canonical({SampleParamA}).View());
    // 보고 있지 않은 그래프의 노드도 된다.
    CHECK(edit.Canvas().CopyNode(SampleCollapsed, SampleInner));
    CHECK(edit.Canvas().Graph() == SampleMain);
    CHECK(!(EditClipboardText() == edit.Canonical({SampleParamA}).View()));
}

// 붙이기와 복제는 넣기 직전의 조각을 처리기에 한 번 준다. 고친 속성으로 노드가 생긴다.
TEST(GraphView_EditPreparePaste) {
    EditBench edit;
    REQUIRE(edit.ok);
    uint32 calls = 0;
    usize seen = 0;
    // 끌 수 있는 종류는 Toggle뿐이다.
    edit.Canvas().SetOnPreparePaste(GraphCanvas::PreparePasteHandler::CreateLambda(
        [&calls, &seen, toggle = edit.bench.env.typeToggle](GraphFragment& fragment) noexcept {
            ++calls;
            seen = fragment.nodes.Size();
            for (nodegraph::GraphFragmentNode& each : fragment.nodes) {
                if (each.node.type == toggle) {
                    each.node.enableState = NodeEnableState::Disabled;
                }
            }
        }));
    edit.Select({SampleParamA, SampleToggle});
    REQUIRE(edit.Canvas().CopySelection());
    CHECK(calls == 0);
    const usize before = edit.NodeCount();
    REQUIRE(edit.Canvas().PasteClipboard());
    CHECK(calls == 1 && seen == 2 && edit.NodeCount() == before + 2);
    usize disabled = 0;
    for (const GraphNode& node : edit.Main()->nodes) {
        disabled +=
            edit.Canvas().IsSelected(node.id) && node.enableState == NodeEnableState::Disabled ? 1
                                                                                               : 0;
    }

    CHECK(disabled == 1);
    edit.Select({SampleToggle});
    REQUIRE(edit.Canvas().DuplicateSelection());
    CHECK(calls == 2 && seen == 1);
    edit.Canvas().SetOnPreparePaste({});
    REQUIRE(edit.Canvas().PasteClipboard());
    CHECK(calls == 2);
}

// 여기에 붙이기는 클립보드에 조각이 있을 때 빈 곳의 메뉴에만 있고, 메뉴를 연 자리에 붙인다.
TEST(GraphView_MenuPasteHere) {
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    const Vec2 place{480, 448};
    const auto pasteEntry = [&canvas]() noexcept {
        const editor::GraphActionMenu* menu = canvas.OpenedActionMenu();
        for (usize index = 0; menu != nullptr && index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).kind == GraphActionKind::Paste) {
                return Optional<usize>(index);
            }
        }

        return Optional<usize>();
    };
    REQUIRE(canvas.OpenActionMenu(place, {}));
    CHECK(!pasteEntry());
    canvas.CloseActionMenu();

    edit.Select({SampleAdd});
    REQUIRE(canvas.CopySelection());
    const editor::GraphPinRef pins[] = {
        {SampleParamA, edit.bench.env.pinValue, PinDirection::Output}};
    REQUIRE(canvas.OpenActionMenu(place, pins));
    CHECK(!pasteEntry());
    canvas.CloseActionMenu();

    REQUIRE(canvas.OpenActionMenu(place, {}));
    const Optional<usize> paste = pasteEntry();
    REQUIRE(paste);
    CHECK(canvas.OpenedActionMenu()->EntryAt(*paste).displayName == "Paste Here");
    REQUIRE(canvas.OpenedActionMenu()->ChooseEntry(*paste));
    REQUIRE(edit.bench.Paint());
    CHECK(!canvas.ActionMenuOpen());
    REQUIRE(canvas.Selection().Count() == 1);
    CHECK(!canvas.IsSelected(SampleAdd));
    const Optional<Box2<float>> bounds = canvas.NodeBounds(*canvas.Selection().begin());
    REQUIRE(bounds);
    CHECK(bounds->min == place);
    CHECK(canvas.UndoEdit() && !edit.model->CanUndo());
}

// 지우기 전에 묻는 처리기: 참이면 지우지 않고 proceed가 지운다. 거짓이면 바로 지운다. 고칠 수
// 없는 그래프와 지울 것이 없을 때는 묻지 않는다.
TEST(GraphView_EditConfirmsBeforeDelete) {
    struct Question {
        bool asks = true;
        uint32 count = 0;
        usize doomed = 0;
        Guid first{};
        Delegate<void()> proceed;
    } question;
    const auto listen = [&question](GraphCanvas& canvas) noexcept {
        canvas.SetOnConfirmDelete(GraphCanvas::ConfirmDeleteHandler::CreateLambda(
            [&question](Span<const Guid> doomed, Delegate<void()>&& proceed) noexcept {
                ++question.count;
                question.doomed = doomed.Size();
                question.first = doomed[0];
                question.proceed = Move(proceed);
                return question.asks;
            }));
    };
    EditBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    listen(canvas);

    // Delete: 지울 수 있는 노드만 처리기에 온다.
    edit.Select({SampleParamA, EditFixedNode});
    CHECK(edit.Key(input::Key::Delete));
    CHECK(question.count == 1 && question.doomed == 1 && question.first == SampleParamA);
    CHECK(edit.HasNode(SampleParamA) && edit.model->executes == 0);
    REQUIRE(question.proceed.IsBound());
    question.proceed.Execute();
    CHECK(question.count == 1 && !edit.HasNode(SampleParamA) && edit.HasNode(EditFixedNode));
    CHECK(canvas.UndoEdit() && edit.HasNode(SampleParamA));

    // Cut은 클립보드에 쓴 뒤에 묻는다.
    edit.Select({SampleParamB});
    CHECK(canvas.CutSelection());
    CHECK(question.count == 2 && edit.HasNode(SampleParamB));
    CHECK(EditClipboardText() == edit.Canonical({SampleParamB}).View());
    question.proceed.Execute();
    CHECK(question.count == 2 && !edit.HasNode(SampleParamB));
    CHECK(edit.model->lastTitle.View() == "Cut");
    CHECK(canvas.UndoEdit());

    // 지우고 다시 잇기도 같은 물음을 지난다.
    edit.Select({SampleAdd});
    CHECK(canvas.DeleteSelectionAndReconnect().IsSuccess());
    CHECK(question.count == 3 && edit.HasNode(SampleAdd));
    question.proceed.Execute();
    CHECK(question.count == 3 && !edit.HasNode(SampleAdd));
    CHECK(canvas.UndoEdit());

    // 거짓이면 바로 지우고, 다음 지우기는 다시 묻는다.
    question.asks = false;
    edit.Select({SampleParamA});
    CHECK(canvas.DeleteSelection().IsSuccess());
    CHECK(question.count == 4 && !edit.HasNode(SampleParamA));
    CHECK(canvas.UndoEdit());

    // 지울 노드가 없으면 묻지 않는다.
    question.asks = true;
    edit.Select({EditFixedNode});
    CHECK(canvas.DeleteSelection().IsSuccess());
    CHECK(question.count == 4);

    // 처리기를 떼면 바로 지운다.
    canvas.SetOnConfirmDelete({});
    edit.Select({SampleParamA});
    CHECK(canvas.DeleteSelection().IsSuccess() && !edit.HasNode(SampleParamA));

    EditBench fixed(true);
    REQUIRE(fixed.ok);
    listen(fixed.Canvas());
    fixed.Select({SampleParamA});
    CHECK(!fixed.Canvas().DeleteSelection().IsSuccess());
    CHECK(question.count == 4 && fixed.HasNode(SampleParamA));
    // 모델을 뗀 뒤에 온 답은 아무것도 하지 않는다.
    question.count = 0;
    EditBench late;
    REQUIRE(late.ok);
    listen(late.Canvas());
    late.Select({SampleParamA});
    CHECK(late.Canvas().DeleteSelection().IsSuccess() && question.count == 1);
    REQUIRE(late.Canvas().SetModel({}));
    question.proceed.Execute();
    CHECK(late.HasNode(SampleParamA));
    question.proceed = {};
}

} // namespace graph_canvas_edit_tests_file
