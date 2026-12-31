#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Watch/AnimationGraphPoseWatch.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatches.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 자세를 지켜보는 노드의 목록이다(Docs/Design/AnimationGraph 28.3절): 켜고 끄는 규칙, 고른 노드
// 따라가기, 색, 노드가 사라졌다 돌아올 때. 화면은 쓰지 않는다.
namespace animation_graph_pose_watches_tests_file {

using namespace rocks;
using editor::AnimationGraphPoseWatch;
using editor::AnimationGraphPoseWatches;

namespace {

constexpr Guid NodeA{0x9400, 1};
constexpr Guid NodeB{0x9400, 2};
constexpr Guid NodeC{0x9400, 3};
// 이웃한 두 색이 적어도 한 성분에서 이만큼은 다르다.
constexpr float ColorGap = 0.2f;

struct WatchList {
    // 목록이 켠 차례대로 nodes인지다.
    template <usize Count>
    bool Holds(const Guid (&nodes)[Count]) const noexcept {
        const Span<const AnimationGraphPoseWatch> items = watches.Items();
        bool isSame = items.Size() == Count;
        for (usize index = 0; isSame && index < Count; ++index) {
            isSame = items[index].node == nodes[index] &&
                     (index == 0 || items[index - 1].order < items[index].order);
        }

        return isSame;
    }

    bool Toggle(Guid node, bool followsSelection = false) noexcept {
        return watches.Toggle(Span<const Guid>(&node, 1), followsSelection).IsOk();
    }

    template <usize Count>
    bool Follow(const Guid (&nodes)[Count]) noexcept {
        return watches.Follow(Span<const Guid>(nodes, Count)).IsOk();
    }

    bool IsLasting(Guid node) const noexcept {
        const AnimationGraphPoseWatch* const watch = watches.Find(node);
        return watch != nullptr && !watch->isTemporary;
    }

    bool IsTemporary(Guid node) const noexcept {
        const AnimationGraphPoseWatch* const watch = watches.Find(node);
        return watch != nullptr && watch->isTemporary;
    }

    // 마지막으로 물은 뒤에 번호가 올랐는지다.
    bool IsChanged() noexcept {
        const bool changed = watches.Revision() != seen;
        seen = watches.Revision();
        return changed;
    }

    SystemAllocator allocator;
    AnimationGraphPoseWatches watches{allocator};
    uint64 seen = watches.Revision();
};

float Gap(const LinearColor& left, const LinearColor& right) noexcept {
    return math::Max(math::Max(math::Abs(left.r - right.r), math::Abs(left.g - right.g)),
                     math::Abs(left.b - right.b));
}

} // namespace

// 스위치가 꺼졌을 때와 켜졌을 때의 세 상태다.
TEST(EditorAnimation_PoseWatchesToggleEveryState) {
    WatchList list;
    CHECK(list.watches.Items().IsEmpty() && list.watches.Find(NodeA) == nullptr);
    REQUIRE(list.Toggle(NodeA));
    CHECK(list.IsLasting(NodeA) && list.IsChanged());
    REQUIRE(list.Toggle(NodeA));
    CHECK(list.watches.Find(NodeA) == nullptr && list.IsChanged());

    REQUIRE(list.Follow({NodeA}) && list.IsTemporary(NodeA));
    const uint64 first = list.watches.Find(NodeA)->order;
    REQUIRE(list.Toggle(NodeA));
    // 남게 되면 새 차례를 받는다.
    CHECK(list.IsLasting(NodeA) && list.watches.Find(NodeA)->order > first);

    REQUIRE(list.Toggle(NodeA, true));
    CHECK(list.IsTemporary(NodeA));
    REQUIRE(list.Toggle(NodeA, true));
    CHECK(list.IsLasting(NodeA));
    REQUIRE(list.Toggle(NodeB, true));
    CHECK(list.IsLasting(NodeB) && list.Holds({NodeA, NodeB}));
}

// 여럿이면 노드마다 따로 뒤집는다.
TEST(EditorAnimation_PoseWatchesToggleSeparately) {
    WatchList list;
    REQUIRE(list.Toggle(NodeA) && list.Follow({NodeB}));
    const LinearColor color = list.watches.Find(NodeB)->color;
    const Guid nodes[] = {NodeA, NodeB, NodeC};
    REQUIRE(list.watches.Toggle(Span<const Guid>(nodes, 3), false));
    CHECK(list.watches.Find(NodeA) == nullptr && list.IsLasting(NodeB) && list.IsLasting(NodeC));
    CHECK(list.Holds({NodeB, NodeC}) && list.watches.Find(NodeB)->color == color);
}

TEST(EditorAnimation_PoseWatchesFollowSelection) {
    WatchList list;
    REQUIRE(list.Toggle(NodeA) && list.Follow({NodeA, NodeB}));
    // 이미 남는 것은 건드리지 않는다.
    CHECK(list.IsLasting(NodeA) && list.IsTemporary(NodeB));
    list.watches.SetVisible(NodeB, false);
    REQUIRE(list.IsChanged());
    REQUIRE(list.Follow({NodeA, NodeB}));
    CHECK(!list.IsChanged() && !list.watches.Find(NodeB)->isVisible);

    REQUIRE(list.Follow({NodeC}));
    CHECK(list.watches.Find(NodeB) == nullptr && list.Holds({NodeA, NodeC}));
    // 다시 고르면 새로 만든 것이다.
    REQUIRE(list.Follow({NodeB}));
    CHECK(list.IsTemporary(NodeB) && list.watches.Find(NodeB)->isVisible);

    REQUIRE(list.IsChanged());
    list.watches.DropTemporary();
    CHECK(list.IsChanged() && list.Holds({NodeA}));
    list.watches.DropTemporary();
    CHECK(!list.IsChanged());
}

// 같은 차례로 켜면 같은 색이고, 이웃한 것은 서로 다르다.
TEST(EditorAnimation_PoseWatchesColorsAreStable) {
    constexpr usize Count = 24;
    WatchList list;
    WatchList other;
    for (uint64 index = 0; index < Count; ++index) {
        REQUIRE(list.Toggle(Guid{0x9500, index}) && other.Toggle(Guid{0x9600, index}));
    }

    const Span<const AnimationGraphPoseWatch> items = list.watches.Items();
    REQUIRE(items.Size() == Count && other.watches.Items().Size() == Count);
    for (usize index = 0; index < Count; ++index) {
        CHECK(items[index].color == other.watches.Items()[index].color &&
              items[index].color.a == 1.0f);
        CHECK(index == 0 || Gap(items[index - 1].color, items[index].color) > ColorGap);
    }
}

TEST(EditorAnimation_PoseWatchesKeepWhatWasChosen) {
    WatchList list;
    REQUIRE(list.Toggle(NodeA) && list.Toggle(NodeB) && list.IsChanged());
    list.watches.SetColor(NodeA, {0.25f, 0.5f, 0.75f, 0.1f});
    CHECK(list.IsChanged());
    CHECK((list.watches.Find(NodeA)->color == LinearColor{0.25f, 0.5f, 0.75f, 1.0f}));
    list.watches.SetVisible(NodeA, false);
    CHECK(list.IsChanged());

    // 노드가 사라졌다 돌아와도 그대로다.
    list.watches.SetPresent(NodeA, false);
    CHECK(list.IsChanged() && !list.watches.Find(NodeA)->isPresent);
    list.watches.SetPresent(NodeA, true);
    CHECK((list.watches.Find(NodeA)->color == LinearColor{0.25f, 0.5f, 0.75f, 1.0f}));
    CHECK(!list.watches.Find(NodeA)->isVisible && list.Holds({NodeA, NodeB}));

    // 같은 값과 모르는 노드는 바꾸는 것이 없다.
    REQUIRE(list.IsChanged());
    list.watches.SetPresent(NodeA, true);
    list.watches.SetVisible(NodeA, false);
    list.watches.SetColor(NodeA, {0.25f, 0.5f, 0.75f, 0.5f});
    list.watches.SetVisible(NodeC, false);
    list.watches.SetColor(NodeC, {});
    list.watches.SetPresent(NodeC, false);
    list.watches.Remove(Span<const Guid>(&NodeC, 1));
    CHECK(!list.IsChanged() && list.Holds({NodeA, NodeB}));

    list.watches.Remove(Span<const Guid>(&NodeA, 1));
    CHECK(list.IsChanged() && list.Holds({NodeB}));
    list.watches.Clear();
    CHECK(list.IsChanged() && list.watches.Items().IsEmpty());
    list.watches.Clear();
    CHECK(!list.IsChanged());
}

} // namespace animation_graph_pose_watches_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
