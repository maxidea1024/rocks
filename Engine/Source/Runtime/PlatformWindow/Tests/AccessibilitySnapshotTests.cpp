#include "../Private/Common/AccessibilityChanges.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <PlatformWindow/Accessibility/AccessibilitySnapshot.h>
#include <TestSupport/Test.h>

// 접근성 스냅샷과 두 스냅샷의 비교다(Docs/Design/UiToolkit 53.14.4·53.14.5절). OS 호출이 없다.
namespace rocks::platform::accessibilitysnapshottests {

// 이름과 역할만 있는 노드다.
AccessibilityNode MakeNode(Allocator& allocator, uint32 id, StringView name,
                           AccessibilityRole role = AccessibilityRole::Group) noexcept {
    AccessibilityNode node(allocator);
    node.id = id;
    node.role = role;
    CHECK(node.name.TryAssign(name));
    return node;
}

// 노드를 더하고 번째를 돌려준다(더하지 못하면 시험 실패).
usize Add(AccessibilitySnapshot& snapshot, AccessibilityNode&& node, usize parent) noexcept {
    auto added = snapshot.TryAdd(Move(node), parent);
    CHECK(added);
    return added ? added.Value() : IndexNone;
}

bool HasChanges(const Array<AccessibilityChange>& changes,
                std::initializer_list<AccessibilityChange> expected) noexcept {
    if (changes.Size() != expected.size()) {
        return false;
    }

    usize i = 0;
    for (const AccessibilityChange& change : expected) {
        if (!(changes[i++] == change)) {
            return false;
        }
    }

    return true;
}

// 창 > (목록 2 > 항목 3·4·5), 버튼 6이다. selected는 골라진 항목 번호들이다.
void BuildList(Allocator& allocator, AccessibilitySnapshot& snapshot,
               AccessibilitySelectionMode mode, std::initializer_list<uint32> selected) noexcept {
    const usize root =
        Add(snapshot, MakeNode(allocator, 1, "", AccessibilityRole::Window), IndexNone);
    AccessibilityNode list = MakeNode(allocator, 2, "List", AccessibilityRole::List);
    list.selectionMode = mode;
    const usize listIndex = Add(snapshot, Move(list), root);
    for (const uint32 id : {3u, 4u, 5u}) {
        AccessibilityNode item = MakeNode(allocator, id, "Item", AccessibilityRole::ListItem);
        item.selectable = true;
        for (const uint32 each : selected) {
            item.selected = item.selected || each == id;
        }

        Add(snapshot, Move(item), listIndex);
    }

    Add(snapshot, MakeNode(allocator, 6, "Ok", AccessibilityRole::Button), root);
}

TEST(PlatformWindow_AccessibilitySnapshotLinksNodes) {
    SystemAllocator allocator;
    AccessibilitySnapshot snapshot(allocator);
    BuildList(allocator, snapshot, AccessibilitySelectionMode::Single, {4});
    const Span<const AccessibilityNode> nodes = snapshot.Nodes();
    REQUIRE(nodes.Size() == 6);
    CHECK(nodes[0].parent == IndexNone && nodes[0].firstChild == 1 && nodes[0].lastChild == 5);
    CHECK(nodes[1].next == 5 && nodes[1].previous == IndexNone);
    CHECK(nodes[1].firstChild == 2 && nodes[1].lastChild == 4);
    CHECK(nodes[3].previous == 2 && nodes[3].next == 4 && nodes[3].parent == 1);
    CHECK(nodes[5].previous == 1 && nodes[5].next == IndexNone);
    CHECK(snapshot.IndexOf(5) == 4 && snapshot.IndexOf(9) == IndexNone);
    CHECK(snapshot.Find(6) == &nodes[5] && snapshot.Find(0) == nullptr);
    CHECK(snapshot.SelectionOwner(3) == 1 && snapshot.SelectionOwner(5) == IndexNone);
}

TEST(PlatformWindow_AccessibilitySnapshotRejectsBadNodes) {
    SystemAllocator allocator;
    AccessibilitySnapshot snapshot(allocator);
    auto rejects = [&](AccessibilityNode&& node, usize parent) noexcept {
        const usize before = snapshot.Nodes().Size();
        auto added = snapshot.TryAdd(Move(node), parent);
        return !added && added.Error() == ErrorCode::InvalidArgument &&
               snapshot.Nodes().Size() == before;
    };
    // 첫 노드는 번호 1이고 부모가 없다.
    CHECK(rejects(MakeNode(allocator, 2, ""), IndexNone));
    CHECK(rejects(MakeNode(allocator, 1, ""), 0));
    const usize root = Add(snapshot, MakeNode(allocator, 1, ""), IndexNone);
    AccessibilityNode focused = MakeNode(allocator, 2, "A");
    focused.focused = true;
    Add(snapshot, Move(focused), root);
    CHECK(snapshot.FocusedId() == 2);
    CHECK(rejects(MakeNode(allocator, 0, "B"), root));
    CHECK(rejects(MakeNode(allocator, 2, "B"), root));
    CHECK(rejects(MakeNode(allocator, 3, "B"), IndexNone));
    CHECK(rejects(MakeNode(allocator, 3, "B"), 2));
    AccessibilityNode second = MakeNode(allocator, 3, "B");
    second.focused = true;
    CHECK(rejects(Move(second), root));
    AccessibilityNode password = MakeNode(allocator, 3, "B");
    password.password = true;
    CHECK(password.text.TryAssign("secret"));
    CHECK(rejects(Move(password), root));
    // 비밀번호 칸에는 글을 붙일 수 없고, 규칙에 맞지 않는 글도 받지 않는다.
    for (const bool secret : {false, true}) {
        AccessibilityNode edit = MakeNode(allocator, 3, "B");
        auto text = UniquePtr<AccessibilityText>::TryMake(allocator, allocator);
        REQUIRE(text);
        if (secret) {
            REQUIRE(text.Value()->words.TryPushBack(0));
            REQUIRE(text.Value()->lines.TryPushBack({}));
            CHECK(text.Value()->IsValid());
        }

        edit.password = secret;
        edit.document = Move(text.Value());
        CHECK(rejects(Move(edit), root));
    }

    AccessibilityNode number = MakeNode(allocator, 3, "B");
    number.valueKind = AccessibilityValueKind::Number;
    number.minimum = 2.0;
    number.maximum = 1.0;
    CHECK(rejects(Move(number), root));
}

TEST(PlatformWindow_AccessibilitySnapshotFindsTopNodeAtPoint) {
    SystemAllocator allocator;
    AccessibilitySnapshot snapshot(allocator);
    auto add = [&](uint32 id, IntRect bounds, bool offscreen, usize parent) noexcept {
        AccessibilityNode node = MakeNode(allocator, id, "");
        node.bounds = bounds;
        node.offscreen = offscreen;
        return Add(snapshot, Move(node), parent);
    };
    const usize root = add(1, {{0, 0}, {100, 100}}, false, IndexNone);
    const usize panel = add(2, {{10, 10}, {60, 60}}, false, root);
    add(3, {{20, 20}, {30, 30}}, false, panel);
    // 뒤에 그려 위에 놓인 노드와, 자리는 겹치지만 보이지 않는 노드다.
    add(4, {{25, 25}, {80, 80}}, false, root);
    add(5, {{0, 0}, {100, 100}}, true, root);
    CHECK(snapshot.NodeAt({22, 22}) == 3);
    CHECK(snapshot.NodeAt({27, 27}) == 4);
    CHECK(snapshot.NodeAt({12, 12}) == 2);
    // 아래·오른쪽 끝은 들어가지 않는다.
    CHECK(snapshot.NodeAt({80, 80}) == 1);
    CHECK(snapshot.NodeAt({100, 100}) == 0);
}

TEST(PlatformWindow_AccessibilityChangesReportSmallestStructure) {
    SystemAllocator allocator;
    // 창 > 왼쪽(2) > (안쪽 3 > 잎 4), 오른쪽(5) > 잎 6
    auto build = [&](AccessibilitySnapshot& snapshot, bool extra, bool dropRight) noexcept {
        const usize root = Add(snapshot, MakeNode(allocator, 1, ""), IndexNone);
        const usize left = Add(snapshot, MakeNode(allocator, 2, "Left"), root);
        const usize inner = Add(snapshot, MakeNode(allocator, 3, "Inner"), left);
        Add(snapshot, MakeNode(allocator, 4, "Leaf"), inner);
        if (extra) {
            const usize added = Add(snapshot, MakeNode(allocator, 7, "New"), inner);
            Add(snapshot, MakeNode(allocator, 8, "Deep"), added);
        }

        const usize right = Add(snapshot, MakeNode(allocator, 5, "Right"), root);
        if (!dropRight) {
            Add(snapshot, MakeNode(allocator, 6, "Leaf"), right);
        }
    };
    AccessibilitySnapshot before(allocator);
    build(before, false, false);
    Array<AccessibilityChange> changes(allocator);
    REQUIRE(CollectAccessibilityChanges(nullptr, before, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Children, 1}}));
    changes.Clear();
    REQUIRE(CollectAccessibilityChanges(&before, before, changes));
    CHECK(changes.IsEmpty());

    AccessibilitySnapshot grown(allocator);
    build(grown, true, false);
    REQUIRE(CollectAccessibilityChanges(&before, grown, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Children, 3}}));
    changes.Clear();
    // 두 갈래가 바뀌면 둘을 품는 창이다.
    AccessibilitySnapshot both(allocator);
    build(both, true, true);
    REQUIRE(CollectAccessibilityChanges(&before, both, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Children, 1}}));
    changes.Clear();
    REQUIRE(CollectAccessibilityChanges(&grown, before, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Children, 3}}));
}

TEST(PlatformWindow_AccessibilityChangesReportPropertiesInOrder) {
    SystemAllocator allocator;
    auto build = [&](AccessibilitySnapshot& snapshot, bool changed) noexcept {
        const usize root = Add(snapshot, MakeNode(allocator, 1, ""), IndexNone);
        AccessibilityNode check = MakeNode(allocator, 2, changed ? "Muted" : "Mute");
        check.toggle = changed ? AccessibilityToggle::On : AccessibilityToggle::Off;
        check.focused = !changed;
        Add(snapshot, Move(check), root);
        AccessibilityNode slider = MakeNode(allocator, 3, "Volume");
        slider.valueKind = AccessibilityValueKind::Number;
        slider.maximum = 1.0;
        slider.number = changed ? 0.5 : 0.25;
        slider.enabled = !changed;
        Add(snapshot, Move(slider), root);
        AccessibilityNode combo = MakeNode(allocator, 4, "Quality");
        combo.expansion =
            changed ? AccessibilityExpansion::Expanded : AccessibilityExpansion::Collapsed;
        combo.focused = changed;
        Add(snapshot, Move(combo), root);
        if (changed) {
            Add(snapshot, MakeNode(allocator, 5, "Menu", AccessibilityRole::Menu), root);
        }
    };
    AccessibilitySnapshot before(allocator);
    AccessibilitySnapshot after(allocator);
    build(before, false);
    build(after, true);
    Array<AccessibilityChange> changes(allocator);
    REQUIRE(CollectAccessibilityChanges(&before, after, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Children, 1},
                               {AccessibilityChangeKind::Name, 2},
                               {AccessibilityChangeKind::Toggle, 2},
                               {AccessibilityChangeKind::Enabled, 3},
                               {AccessibilityChangeKind::Value, 3},
                               {AccessibilityChangeKind::Expansion, 4},
                               {AccessibilityChangeKind::MenuOpened, 5},
                               {AccessibilityChangeKind::Focus, 4}}));
    changes.Clear();
    REQUIRE(CollectAccessibilityChanges(&after, before, changes));
    CHECK(changes[changes.Size() - 2] ==
          (AccessibilityChange{AccessibilityChangeKind::MenuClosed, 1}));
}

// 편집 칸의 글과 선택은 값 다음에 알린다. 새로 생긴 글은 알리지 않는다.
TEST(PlatformWindow_AccessibilityChangesReportText) {
    SystemAllocator allocator;
    auto build = [&](AccessibilitySnapshot& snapshot, bool hasText, char16_t letter, uint32 caret,
                     uint64 version = 0) noexcept {
        const usize root = Add(snapshot, MakeNode(allocator, 1, ""), IndexNone);
        AccessibilityNode edit = MakeNode(allocator, 2, "Memo", AccessibilityRole::TextEdit);
        if (hasText) {
            auto text = UniquePtr<AccessibilityText>::TryMake(allocator, allocator);
            REQUIRE(text);
            CHECK(text.Value()->text.TryPushBack(letter));
            CHECK(text.Value()->characters.TryPushBack({}));
            CHECK(text.Value()->words.TryPushBack(0));
            CHECK(text.Value()->lines.TryPushBack({}));
            text.Value()->anchor = caret;
            text.Value()->caret = caret;
            text.Value()->selectionVersion = version;
            edit.document = Move(text.Value());
        }

        Add(snapshot, Move(edit), root);
    };
    AccessibilitySnapshot none(allocator);
    AccessibilitySnapshot first(allocator);
    AccessibilitySnapshot moved(allocator);
    AccessibilitySnapshot typed(allocator);
    build(none, false, u'a', 0);
    build(first, true, u'a', 0);
    build(moved, true, u'a', 1);
    build(typed, true, u'b', 0);
    Array<AccessibilityChange> changes(allocator);
    REQUIRE(CollectAccessibilityChanges(&none, first, changes));
    CHECK(changes.IsEmpty());
    REQUIRE(CollectAccessibilityChanges(&first, moved, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::TextSelection, 2}}));
    changes.Clear();
    REQUIRE(CollectAccessibilityChanges(&moved, typed, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Text, 2},
                               {AccessibilityChangeKind::TextSelection, 2}}));
    // 일부만 준 글은 스크롤해서 위치가 달라져도 문서 자리가 같으면 선택은 그대로다. 보이지 않는
    // 곳에서 옮긴 선택은 위치가 같아도 알린다.
    AccessibilitySnapshot part(allocator);
    AccessibilitySnapshot scrolled(allocator);
    AccessibilitySnapshot away(allocator);
    build(part, true, u'a', 0, 7);
    build(scrolled, true, u'b', 1, 7);
    build(away, true, u'b', 1, 8);
    changes.Clear();
    REQUIRE(CollectAccessibilityChanges(&part, scrolled, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Text, 2}}));
    changes.Clear();
    REQUIRE(CollectAccessibilityChanges(&scrolled, away, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::TextSelection, 2}}));
}

TEST(PlatformWindow_AccessibilityChangesReportSelection) {
    SystemAllocator allocator;
    Array<AccessibilityChange> changes(allocator);
    auto compare = [&](AccessibilitySelectionMode mode, std::initializer_list<uint32> old,
                       std::initializer_list<uint32> now) noexcept {
        AccessibilitySnapshot before(allocator);
        AccessibilitySnapshot after(allocator);
        BuildList(allocator, before, mode, old);
        BuildList(allocator, after, mode, now);
        changes.Clear();
        CHECK(CollectAccessibilityChanges(&before, after, changes));
    };
    // 하나에서 다른 하나로 바뀌면 새 항목의 Selected 하나다.
    compare(AccessibilitySelectionMode::Single, {3}, {5});
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Selected, 5}}));
    compare(AccessibilitySelectionMode::Multiple, {5, 4}, {3});
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Selected, 3}}));
    // 더하고 빼는 것은 항목마다 알린다.
    compare(AccessibilitySelectionMode::Multiple, {3}, {3, 5});
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::AddedToSelection, 5}}));
    compare(AccessibilitySelectionMode::Multiple, {3, 5}, {3});
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::RemovedFromSelection, 5}}));
    compare(AccessibilitySelectionMode::Single, {3}, {});
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::RemovedFromSelection, 3}}));
    // 묶음마다 하나씩 골라진 탭 묶음에서 한쪽을 바꾸면 새 탭의 Selected 하나다.
    compare(AccessibilitySelectionMode::Single, {3, 5}, {4, 5});
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Selected, 4}}));
}

// 화면 밖 행은 노드가 없다. 새로 나타난 행이 방금 골라졌으면 알리고, 고른 채 스크롤로 나타났으면
// 알리지 않는다.
TEST(PlatformWindow_AccessibilityChangesReportSelectionOfNewRows) {
    SystemAllocator allocator;
    auto build = [&](AccessibilitySnapshot& snapshot, uint32 version, uint32 row,
                     bool selected) noexcept {
        const usize root =
            Add(snapshot, MakeNode(allocator, 1, "", AccessibilityRole::Window), IndexNone);
        AccessibilityNode list = MakeNode(allocator, 2, "List", AccessibilityRole::List);
        list.selectionMode = AccessibilitySelectionMode::Multiple;
        list.selectionVersion = version;
        const usize owner = Add(snapshot, Move(list), root);
        AccessibilityNode item = MakeNode(allocator, row, "Row", AccessibilityRole::ListItem);
        item.selectable = true;
        item.selected = selected;
        Add(snapshot, Move(item), owner);
    };
    AccessibilitySnapshot start(allocator);
    AccessibilitySnapshot jumped(allocator);
    AccessibilitySnapshot scrolled(allocator);
    build(start, 1, 3, true);
    build(jumped, 2, 9, true);
    build(scrolled, 1, 9, true);
    Array<AccessibilityChange> changes(allocator);
    REQUIRE(CollectAccessibilityChanges(&start, jumped, changes));
    CHECK(HasChanges(
        changes, {{AccessibilityChangeKind::Children, 2}, {AccessibilityChangeKind::Selected, 9}}));
    changes.Clear();
    REQUIRE(CollectAccessibilityChanges(&start, scrolled, changes));
    CHECK(HasChanges(changes, {{AccessibilityChangeKind::Children, 2}}));
}

} // namespace rocks::platform::accessibilitysnapshottests
