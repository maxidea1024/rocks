#pragma once

#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "../../../Runtime/UiFramework/Tests/TextInputTestSupport.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphNodeElement.h>
#include <NodeGraph/GraphClone.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 캔버스 주석 상자 시험의 대역이다(Docs/Design/NodeGraph 11.4.12절): 겹친 주석 둘과 그 안팎의 노드,
// 포인터·키 조작, 문서 상태 읽기.
namespace rocks::editor::test::comment {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using ui::PointerEventType;

// 큰 상자(표본 주석)가 작은 상자와 ParamB를 담고, 작은 상자가 ParamA를 담는다. Add는 밖이고 그 밖의
// 노드는 화면 밖이다(1:1 보기).
inline constexpr Guid OuterComment = SampleComment;
inline constexpr Guid InnerComment = Id(41);
inline constexpr Vec2 OuterPlace{32, 32};
inline constexpr Vec2 OuterSize{352, 336};
inline constexpr Vec2 InnerPlace{64, 80};
inline constexpr Vec2 InnerSize{288, 160};
inline constexpr Vec2 CommentPlaceA{96, 128};
inline constexpr Vec2 CommentPlaceB{96, 256};
inline constexpr Vec2 CommentPlaceAdd{496, 96};
inline constexpr Vec2 CommentFarOrigin{3200, 3200};
inline constexpr float CommentFarSpacing = 400;
inline constexpr Vec2 CommentEmptyPoint{700, 560};
// 제목에서 잡는 자리의 x다(가장자리와 글자 시작을 넘은 곳).
inline constexpr float TitleGrabX = 40;
inline constexpr Vec2 CommentNodeInset{12, 6};
// 한 줄 제목 띠의 가장 낮은 높이다(글꼴 18과 위아래 여백 14).
inline constexpr float CommentTitleMinHeight = 28;

inline Vec2 CommentPlaceFor(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return CommentPlaceA;
    }

    if (node == SampleParamB) {
        return CommentPlaceB;
    }

    if (node == SampleAdd) {
        return CommentPlaceAdd;
    }

    return {CommentFarOrigin.x + CommentFarSpacing * static_cast<float>(index), CommentFarOrigin.y};
}

struct CommentBench {
    // nudge는 모든 자리에 더하는 거리다(소수 자리 시험).
    explicit CommentBench(Vec2 nudge = {}) noexcept {
        ok = Setup(nudge);
    }

    bool Setup(Vec2 nudge) noexcept {
        GraphLayout& layout = bench.sample.layout.graphs[0];
        usize index = 0;
        for (NodeLayout& node : layout.nodes) {
            node.position = CommentPlaceFor(node.node, index++) + nudge;
        }

        CommentBox& outer = layout.comments[0];
        outer.position = OuterPlace + nudge;
        outer.size = OuterSize;
        CommentBox inner(bench.env.allocator);
        inner.id = InnerComment;
        inner.position = InnerPlace + nudge;
        inner.size = InnerSize;
        inner.color = LinearColor(0.1f, 0.2f, 0.4f, 0.5f);
        if (!outer.text.TryAssign("Outer") || !inner.text.TryAssign("Inner") ||
            !layout.comments.TryPushBack(Move(inner)) || !bench.Make()) {
            return false;
        }

        auto wrapped = SharedPtr<GraphForwardingModel>::TryMake(bench.env.allocator,
                                                                bench.env.allocator, bench.model);
        if (!wrapped || !wrapped.Value()->Listen()) {
            return false;
        }

        model = wrapped.Value();
        bench.canvas->SetOnContextMenu({});
        if (!bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(model))) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        bench.canvas->SetOnSelectionChanged(
            GraphCanvas::SelectionChangedHandler::CreateLambda([this]() noexcept { ++changes; }));
        return bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 주석 제목 띠에서 잡는 패널 점이다.
    Vec2 Title(Guid comment) noexcept {
        const Optional<Box2<float>> box = bench.canvas->CommentTitleBounds(comment);
        return box ? bench.canvas->View().GraphToPanel(
                         {box->min.x + TitleGrabX, (box->min.y + box->max.y) / 2 + 2})
                   : Vec2{-1, -1};
    }

    // 제목 띠를 두 번 누른다(두 번째 누름의 clickCount가 2).
    bool DoubleClick(Vec2 at) noexcept {
        if (!Click(at)) {
            return false;
        }

        ui::PointerEvent press{PointerEventType::Down, at};
        press.button = input::MouseButton::Left;
        press.clickCount = 2;
        return static_cast<bool>(bench.app.RoutePointer(press)) && Up(at);
    }

    // 초점이 있는 곳으로 키를 보낸다(이름 칸이 열려 있으면 그 칸이다).
    bool Press(input::Key key) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, input::InputEvent::KeyDown(key))) &&
               static_cast<bool>(bench.app.RouteKey(0, input::InputEvent::KeyUp(key))) &&
               bench.Paint();
    }

    bool Type(StringView text) noexcept {
        for (const char character : text) {
            if (!bench.app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(character)))) {
                return false;
            }
        }

        return bench.Paint();
    }

    // 텍스트 입력 서비스를 붙인다. Compose 전에 부른다.
    bool UseTextInput() noexcept {
        auto made = SharedPtr<ui::CompletingTextInput>::TryMake(bench.env.allocator);
        if (!made || !bench.app.SetTextInputService(made.Value())) {
            return false;
        }

        textInput = made.Value();
        return true;
    }

    // 열린 칸의 글을 모두 지우고 "xy"까지 친 뒤 'z'를 조합하는 중으로 둔다.
    bool Compose(ui::EditableTextBox* box) noexcept {
        if (box == nullptr || !Type("xy")) {
            return false;
        }

        ui::EditableText& editor = box->Editor();
        const char16_t composing[] = {u'z'};
        editor.BeginComposition();
        editor.SetText(2, 0, composing);
        editor.UpdateCompositionRange(2, 1);
        return editor.IsComposing() && editor.GetText() == "xy";
    }

    // 문서의 주석 글이 expected인지다.
    bool TextIs(Guid comment, StringView expected) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const CommentBox& entry : read.Value().Layout().graphs[0].comments) {
            if (entry.id == comment) {
                return entry.text.View() == expected;
            }
        }

        return false;
    }

    // 초점이 캔버스 자신에 있는지다.
    bool CanvasFocused() noexcept {
        return bench.app.GetFocus(0).Get() == bench.canvas.Get();
    }

    // 주석의 말풍선 설정을 바꾼다.
    bool SetBubble(Guid comment, bool show) noexcept {
        return Edit(comment, [show](CommentBox& box) noexcept { box.showBubble = show; });
    }

    // 주석 하나를 원래 모델로 바꾼다.
    template <typename Change>
    bool Edit(Guid comment, Change&& change) noexcept {
        GraphCommandList list(bench.env.allocator);
        {
            auto read = model->Read();
            if (!read) {
                return false;
            }

            for (const CommentBox& entry : read.Value().Layout().graphs[0].comments) {
                if (!(entry.id == comment)) {
                    continue;
                }

                CommentBox changed(bench.env.allocator);
                if (!CloneCommentBox(entry, changed)) {
                    return false;
                }

                change(changed);
                if (!list.SetComment(SampleMain, changed)) {
                    return false;
                }
            }
        }

        return bench.model->Execute(list, Invariant("Set")).IsSuccess() && bench.Paint();
    }

    Vec2 Grab(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr
                   ? bench.canvas->View().GraphToPanel(element->GraphPosition() + CommentNodeInset)
                   : Vec2{-1, -1};
    }

    // 노드 핀 위젯 가운데 패널 점이다.
    Vec2 PinPoint(Guid node, bool input) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        return rows.IsEmpty() ? Vec2{-1, -1}
                              : bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                                  rows[0].widget.Center());
    }

    bool Down(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Left);
    }

    bool MoveTo(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Up(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Up, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Click(Vec2 at) noexcept {
        return Down(at) && Up(at);
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Down(from) && MoveTo(to) && Up(to);
    }

    bool RightClick(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Right) &&
               bench.Pointer(PointerEventType::Up, at, input::MouseButton::Right) && bench.Paint();
    }

    bool Modifier(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
    }

    bool Key(input::Key key) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() &&
               bench.Paint();
    }

    bool Undo() noexcept {
        return model->Undo().IsSuccess() && bench.Paint();
    }

    bool SelectionIs(std::initializer_list<Guid> nodes,
                     std::initializer_list<Guid> comments) noexcept {
        if (bench.canvas->Selection().Count() != nodes.size() ||
            bench.canvas->SelectedComments().Count() != comments.size()) {
            return false;
        }

        for (const Guid& node : nodes) {
            if (!bench.canvas->IsSelected(node)) {
                return false;
            }
        }

        for (const Guid& comment : comments) {
            if (!bench.canvas->IsCommentSelected(comment)) {
                return false;
            }
        }

        return true;
    }

    // 문서 배치의 노드 자리다.
    bool NodeAt(Guid node, Vec2 expected) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const NodeLayout& entry : read.Value().Layout().graphs[0].nodes) {
            if (entry.node == node) {
                return entry.position == expected;
            }
        }

        return false;
    }

    // 문서의 주석 상자다(없으면 비었다).
    Optional<Box2<float>> DocumentBox(Guid comment) noexcept {
        auto read = model->Read();
        if (!read) {
            return {};
        }

        for (const CommentBox& entry : read.Value().Layout().graphs[0].comments) {
            if (entry.id == comment) {
                return Box2<float>(entry.position, entry.position + entry.size);
            }
        }

        return {};
    }

    // 문서에 적힌 주석의 크기다(없으면 0).
    Vec2 DocumentSize(Guid comment) noexcept {
        auto read = model->Read();
        if (!read) {
            return {};
        }

        for (const CommentBox& entry : read.Value().Layout().graphs[0].comments) {
            if (entry.id == comment) {
                return entry.size;
            }
        }

        return {};
    }

    bool CommentAt(Guid comment, Vec2 expected) noexcept {
        const Optional<Box2<float>> box = DocumentBox(comment);
        return box && box->min == expected;
    }

    usize DocumentCommentCount() noexcept {
        auto read = model->Read();
        return read ? read.Value().Layout().graphs[0].comments.Size() : 0;
    }

    // 고른 주석 하나의 id다(하나가 아니면 0).
    Guid OnlySelectedComment() noexcept {
        const OrderedSet<Guid>& selected = bench.canvas->SelectedComments();
        if (selected.Count() != 1) {
            return Guid{};
        }

        for (const Guid& comment : selected) {
            return comment;
        }

        return Guid{};
    }

    bool SetComment(Guid comment, Vec2 position, bool moveContents) noexcept {
        return Edit(comment, [position, moveContents](CommentBox& box) noexcept {
            box.position = position;
            box.moveContents = moveContents;
        });
    }

    bool HasEdge(Guid from, Guid to, Name toPin) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& edge : read.Value().Document().graphs[0].edges) {
            if (edge.fromNode == from && edge.toNode == to && edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    // 열린 메뉴에서 이름이 name인 항목이 있으면 실행한다(choose가 거짓이면 있는지만 본다).
    bool MenuEntry(StringView name, bool choose) noexcept {
        GraphActionMenu* menu = bench.canvas->OpenedActionMenu();
        if (menu == nullptr) {
            return false;
        }

        for (usize index = 0; index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).displayName == name) {
                return !choose || (menu->ChooseEntry(index) && bench.Paint());
            }
        }

        return false;
    }

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    SharedPtr<ui::CompletingTextInput> textInput;
    uint32 changes = 0;
    bool ok = false;
};

} // namespace rocks::editor::test::comment
