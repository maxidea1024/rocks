#include <TestSupport/Test.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>

#include "BasicsBench.h"

// 접근성 트리를 다듬는 규칙과 목록·트리 행이다(Docs/Design/UiToolkit 53.14.3절).

namespace rocks::ui::accessible_tree_tests {

constexpr float TreeFontSize = 12.0f;
constexpr float TreeRowHeight = 10.0f;

SharedPtr<TextLabel> MakeText(BasicsBench& bench, StringView text) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(bench.allocator, bench.allocator);
    if (!label || !bench.shaper->Shape(*label.Value(), Text::FromValue(text), TreeFontSize)) {
        return {};
    }

    return label.Value();
}

const AccessibleNode* FindNode(const Array<AccessibleNode>& nodes,
                               const Element& element) noexcept {
    for (const AccessibleNode& node : nodes) {
        if (node.native.Lock().Get() == &element) {
            return &node;
        }
    }

    return nullptr;
}

Result<void> Name(Element& element, StringView name) noexcept {
    return element.SetAccessibility(Text::FromValue(name), {}, AccessibleBehavior::Custom,
                                    AccessibleBehavior::Auto, true);
}

// 이름 없는 틀은 빠지고 자식이 위로 붙는다. 이름을 정한 묶음은 남는다. 버튼 안 글자는 이름에만
// 있고, 안에 든 조작할 수 있는 요소는 남는다. 구분선은 남는다.
TEST(UiFramework_AccessibleTreeDropsLayoutFrames) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto stack = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    auto group = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto frame = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto button = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    auto content = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    auto inner = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    auto line = SharedPtr<Separator>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bench.shaper && stack && group && frame && button && content && inner && line);
    const SharedPtr<TextLabel> save = MakeText(bench, "Save");
    const SharedPtr<TextLabel> note = MakeText(bench, "Note");
    REQUIRE(save && note);
    REQUIRE(Name(*group.Value(), "Files") && Name(*inner.Value(), "Close"));
    REQUIRE(content.Value()->TryAddSlot(save, {}));
    REQUIRE(content.Value()->TryAddSlot(inner.Value(), {}));
    REQUIRE(button.Value()->TryAddChild(content.Value()));
    REQUIRE(frame.Value()->TryAddChild(button.Value()));
    REQUIRE(group.Value()->TryAddChild(frame.Value()));
    REQUIRE(stack.Value()->TryAddSlot(group.Value(), {}));
    REQUIRE(stack.Value()->TryAddSlot(note, {}));
    REQUIRE(stack.Value()->TryAddSlot(line.Value(), {}));
    REQUIRE(bench.Make(stack.Value()));
    auto tree = bench.app.AccessibleTree();
    REQUIRE(tree && tree.Value().Size() == 5);
    const Array<AccessibleNode>& nodes = tree.Value();
    CHECK(nodes[0].name.View() == "Files" && nodes[0].parent == IndexNone);
    CHECK(nodes[0].role == AccessibleRole::Group);
    CHECK(nodes[1].native.Lock().Get() == button.Value().Get() && nodes[1].parent == 0);
    CHECK(nodes[1].name.View().StartsWith("Save", StringComparison::CaseSensitive));
    CHECK(nodes[1].actions.Contains(AccessibleAction::Invoke));
    CHECK(nodes[1].actions.Contains(AccessibleAction::Focus));
    CHECK(nodes[2].name.View() == "Close" && nodes[2].parent == 1);
    CHECK(nodes[3].name.View() == "Note" && nodes[3].role == AccessibleRole::Text);
    CHECK(nodes[3].parent == IndexNone && !nodes[3].actions.Contains(AccessibleAction::Invoke));
    CHECK(nodes[4].role == AccessibleRole::Separator && nodes[4].name.IsEmpty());
    // 입력을 받지 않는 틀 아래의 버튼은 읽히지만 누를 수 없다.
    group.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto passive = bench.app.AccessibleTree();
    REQUIRE(passive);
    const AccessibleNode* still = FindNode(passive.Value(), *button.Value());
    REQUIRE(still);
    CHECK(!still->actions.Contains(AccessibleAction::Invoke));
}

// 설명은 직접 정한 요약, 없으면 툴팁 문구다. 이름과 같으면 비운다.
TEST(UiFramework_AccessibleTreeDescribes) {
    BasicsBench bench;
    auto button = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(button && Name(*button.Value(), "Save") && bench.Make(button.Value()));
    const auto summary = [&](StringView expected) noexcept {
        auto tree = bench.app.AccessibleTree();
        const AccessibleNode* node = tree ? FindNode(tree.Value(), *button.Value()) : nullptr;
        return node && node->summary.View() == expected;
    };
    CHECK(summary(""));
    REQUIRE(button.Value()->SetToolTipFactory({}, Text::FromValue("Save the level")));
    CHECK(summary("Save the level"));
    REQUIRE(button.Value()->SetToolTipFactory({}, Text::FromValue("Save")));
    CHECK(summary(""));
    REQUIRE(button.Value()->SetAccessibility(Text::FromValue("Save"), Text::FromValue("Ctrl+S"),
                                             AccessibleBehavior::Custom, AccessibleBehavior::Custom,
                                             true));
    CHECK(summary("Ctrl+S"));
}

// 편집 칸은 틀과 안쪽 편집기가 한 노드이고 틀의 이름을 쓴다. 이름이 없으면 안내 문구다.
TEST(UiFramework_AccessibleTreeMergesTextBoxes) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto box = SharedPtr<EditableTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                   Platform{}, false);
    REQUIRE(bench.shaper && box && box.Value()->Initialize("text", TreeFontSize));
    REQUIRE(box.Value()->Editor().SetHintText(Text::FromValue("Type here")));
    REQUIRE(bench.Make(box.Value()));
    const auto only = [&](StringView name) noexcept {
        auto tree = bench.app.AccessibleTree();
        usize edits = 0;
        bool named = false;
        for (usize i = 0; tree && i < tree.Value().Size(); ++i) {
            const AccessibleNode& node = tree.Value()[i];
            if (node.role == AccessibleRole::TextEdit) {
                ++edits;
                named = node.name.View() == name && node.focusable &&
                        node.value.text.View() == "text" &&
                        node.native.Lock().Get() == &box.Value()->Editor();
            }
        }

        return edits == 1 && named;
    };
    CHECK(only("Type here"));
    REQUIRE(Name(*box.Value(), "Search"));
    CHECK(only("Search"));
}

// 1 ─ 10, 1 ─ 11, 2(자식 없음)다. 행은 이름 없는 틀이다.
class RowSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return 2;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    uint32 ChildCount(uint64 key) const noexcept override {
        return key == 1 ? 2u : 0u;
    }

    uint64 ChildKey(uint64, uint32 index) const noexcept override {
        return 10u + index;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<Frame>::TryMake(allocator, allocator);
        return row ? Result<SharedPtr<Element>>::Success(row.Value())
                   : Result<SharedPtr<Element>>::Failure(row.Error());
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        return Result<void>::Success();
    }

    bool IsItemSelectable(TableItem item) const noexcept override {
        return item.key != blocked;
    }

    uint64 blocked = 0;
};

// 붙은 행의 노드를 위에서부터 준다.
Array<AccessibleNode> Rows(BasicsBench& bench, AccessibleRole role) noexcept {
    Array<AccessibleNode> rows(bench.allocator);
    auto tree = bench.app.AccessibleTree();
    for (usize i = 0; tree && i < tree.Value().Size(); ++i) {
        if (tree.Value()[i].role == role) {
            (void)rows.TryPushBack(Move(tree.Value()[i]));
        }
    }

    return rows;
}

TEST(UiFramework_AccessibleListRowsSelect) {
    BasicsBench bench;
    RowSource source;
    source.blocked = 2;
    auto list = SharedPtr<ListView>::TryMake(bench.allocator, bench.allocator, source);
    REQUIRE(list && list.Value()->SetRowHeight(TreeRowHeight) && bench.Make(list.Value()));
    CHECK(list.Value()->GetAccessibleState().multiSelect == Optional<bool>(false));
    Array<AccessibleNode> rows = Rows(bench, AccessibleRole::ListItem);
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].state.position == 1 && rows[0].state.setSize == 2);
    CHECK(rows[0].state.selected == Optional<bool>(false));
    CHECK(rows[0].actions.Contains(AccessibleAction::Select));
    CHECK(!rows[0].actions.Contains(AccessibleAction::AddToSelection));
    CHECK(!rows[0].actions.Contains(AccessibleAction::Invoke));
    // 고를 수 없는 항목은 선택 상태도 동작도 없다.
    CHECK(!rows[1].state.selected && !rows[1].actions.Contains(AccessibleAction::Select));
    Optional<SelectionCause> cause;
    list.Value()->SetOnSelectionChanged(Delegate<void(SelectionCause)>::CreateLambda(
        [&cause](SelectionCause next) noexcept { cause = next; }));
    const SharedPtr<Element> first = rows[0].native.Lock();
    const SharedPtr<Element> second = rows[1].native.Lock();
    CHECK(bench.app.PerformAccessibleAction(first, AccessibleAction::Select));
    CHECK(list.Value()->IsSelected(1) && cause == Optional<SelectionCause>(SelectionCause::Key));
    CHECK(!bench.app.PerformAccessibleAction(second, AccessibleAction::Select));
    CHECK(list.Value()->IsSelected(1));

    source.blocked = 0;
    list.Value()->SetSelectionMode(ListSelectionMode::Multi);
    CHECK(list.Value()->GetAccessibleState().multiSelect == Optional<bool>(true));
    CHECK(bench.app.PerformAccessibleAction(first, AccessibleAction::Select));
    CHECK(bench.app.PerformAccessibleAction(second, AccessibleAction::AddToSelection));
    CHECK(list.Value()->IsSelected(1) && list.Value()->IsSelected(2));
    CHECK(bench.app.PerformAccessibleAction(first, AccessibleAction::RemoveFromSelection));
    CHECK(!list.Value()->IsSelected(1) && list.Value()->IsSelected(2));

    // 두 번 누름을 듣는 목록의 행은 Invoke로 연다(고른 뒤 부른다).
    uint64 opened = 0;
    list.Value()->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([&opened](uint64 key) noexcept { opened = key; }));
    CHECK(bench.app.PerformAccessibleAction(first, AccessibleAction::Invoke));
    CHECK(opened == 1 && list.Value()->IsSelected(1) && !list.Value()->IsSelected(2));

    list.Value()->SetSelectionMode(ListSelectionMode::None);
    CHECK(!list.Value()->GetAccessibleState().multiSelect);
    CHECK(!bench.app.PerformAccessibleAction(first, AccessibleAction::Select));
}

TEST(UiFramework_AccessibleTreeRowsExpand) {
    BasicsBench bench;
    RowSource source;
    auto view = SharedPtr<TreeView>::TryMake(bench.allocator, bench.allocator, source);
    REQUIRE(view && view.Value()->SetRowHeight(TreeRowHeight) && bench.Make(view.Value()));
    CHECK(view.Value()->GetAccessibleRole() == AccessibleRole::Tree);
    Array<AccessibleNode> rows = Rows(bench, AccessibleRole::TreeItem);
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].state.expanded == Optional<bool>(false) && rows[0].state.level == 1);
    CHECK(!rows[1].state.expanded && !rows[1].actions.Contains(AccessibleAction::Expand));
    uint32 notices = 0;
    view.Value()->SetOnExpansionChanged(Delegate<void(uint64, bool)>::CreateLambda(
        [&notices](uint64, bool) noexcept { ++notices; }));
    const SharedPtr<Element> first = rows[0].native.Lock();
    CHECK(bench.app.PerformAccessibleAction(first, AccessibleAction::Expand));
    CHECK(view.Value()->IsExpanded(1) && notices == 1);
    CHECK(bench.app.PerformAccessibleAction(first, AccessibleAction::Expand) && notices == 1);
    REQUIRE(bench.Frame());
    rows = Rows(bench, AccessibleRole::TreeItem);
    REQUIRE(rows.Size() == 4);
    // 순서와 개수는 형제끼리 센다.
    CHECK(rows[0].state.position == 1 && rows[0].state.setSize == 2);
    CHECK(rows[2].state.level == 2 && rows[2].state.position == 2 && rows[2].state.setSize == 2);
    CHECK(rows[3].state.level == 1 && rows[3].state.position == 2);
    CHECK(rows[0].state.expanded == Optional<bool>(true));
    CHECK(bench.app.PerformAccessibleAction(rows[0].native.Lock(), AccessibleAction::Collapse));
    CHECK(!view.Value()->IsExpanded(1) && notices == 2);
    CHECK(!bench.app.PerformAccessibleAction(rows[3].native.Lock(), AccessibleAction::Expand));
}

// 조상 clip에 가려진 노드는 화면 밖이고, 걸친 노드는 보이는 만큼이다. clip을 벗어나 그리는 것은
// 그대로 보인다(hit 판정과 같은 규칙 — 48.2.4절·48.3절).
TEST(UiFramework_AccessibleTreeClipsBounds) {
    BasicsBench bench;
    auto stack = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(stack);
    SharedPtr<Button> rows[3];
    for (SharedPtr<Button>& row : rows) {
        auto made = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
        auto face = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
        REQUIRE(made && face && face.Value()->SetHeightOverride(40.0f));
        REQUIRE(made.Value()->TryAddChild(face.Value()));
        REQUIRE(stack.Value()->TryAddSlot(made.Value(), {}));
        row = made.Value();
    }

    // 묶음의 높이는 창(100)이다. 40씩 세 줄이라 셋째가 걸친다.
    stack.Value()->SetClipToBounds(true);
    REQUIRE(bench.Make(stack.Value()));
    const auto node = [&](const SharedPtr<Button>& row) noexcept -> AccessibleNode {
        auto tree = bench.app.AccessibleTree();
        CHECK(tree);
        for (AccessibleNode& candidate : tree.Value()) {
            if (candidate.native.Lock().Get() == row.Get()) {
                return Move(candidate);
            }
        }

        CHECK(false);
        return AccessibleNode(bench.allocator);
    };
    const AccessibleNode last = node(rows[2]);
    CHECK(!last.offscreen && last.visibleBounds.max.y == EditorBasicsViewport.y);
    CHECK(last.bounds.max.y > EditorBasicsViewport.y);
    // 둘째 줄이 창을 벗어나게 첫 줄을 키우면 셋째는 보이지 않는다.
    REQUIRE(ElementCast<SizeBox>(rows[0]->ChildAt(0))->SetHeightOverride(200.0f));
    REQUIRE(bench.Frame());
    CHECK(!node(rows[0]).offscreen && node(rows[1]).offscreen && node(rows[2]).offscreen);
    // 창 그리기 끝으로 미룬 요소는 조상이 자르지 않는다.
    rows[2]->SetPaintDeferral(PaintDeferral::Content);
    CHECK(!node(rows[2]).offscreen);
}

// 사각형을 낼 수 없는 요소가 있어도 나머지는 읽힌다. 그 요소와 내용만 화면 밖이다.
TEST(UiFramework_AccessibleTreeSkipsBrokenGeometry) {
    BasicsBench bench;
    auto stack = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    auto broken = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    auto face = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    auto inner = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    auto other = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    auto otherFace = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(stack && broken && face && inner && other && otherFace);
    REQUIRE(face.Value()->SetHeightOverride(40.0f) && otherFace.Value()->SetHeightOverride(40.0f));
    REQUIRE(face.Value()->TryAddChild(inner.Value()) && broken.Value()->TryAddChild(face.Value()) &&
            other.Value()->TryAddChild(otherFace.Value()));
    REQUIRE(stack.Value()->TryAddSlot(broken.Value(), {}) &&
            stack.Value()->TryAddSlot(other.Value(), {}));
    broken.Value()->SetClipToBounds(true);
    REQUIRE(bench.Make(stack.Value()));
    // 크기를 곱하면 float 범위를 넘는다. 칠하기는 실패할 수 있고 여기서는 배치만 쓴다.
    constexpr float Huge = 3.0e38f;
    REQUIRE(broken.Value()->SetRenderTransform({Huge, 0, 0, Huge, 0, 0}, {}));
    (void)bench.Frame();
    CHECK(!broken.Value()->GetGeometry().WindowBounds());
    auto tree = bench.app.AccessibleTree();
    REQUIRE(tree);
    usize hidden = 0;
    usize shown = 0;
    for (const AccessibleNode& node : tree.Value()) {
        const Element* element = node.native.Lock().Get();
        hidden +=
            (element == broken.Value().Get() || element == inner.Value().Get()) && node.offscreen
                ? 1
                : 0;
        shown += element == other.Value().Get() && !node.offscreen ? 1 : 0;
    }

    CHECK(hidden == 2 && shown == 1);
}

} // namespace rocks::ui::accessible_tree_tests
