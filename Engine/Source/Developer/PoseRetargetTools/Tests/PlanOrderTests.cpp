#include "../Private/PlanOrder.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 계획의 줄을 놓는 차례의 시험이다(Docs/Design/PoseRetarget 6.3절).
namespace rocks::test {
namespace plan_order_tests_file {

// 줄의 이름은 글자 하나다. 소문자는 따라온 것이다.
class OrderScene {
public:
    explicit OrderScene(Allocator& allocator) noexcept : items(allocator) {
    }

    // base가 '\0'이면 기준 클립이 없다.
    void Clip(char name, char base = '\0',
              ClipRetargetIssue issue = ClipRetargetIssue::None) noexcept {
        ClipRetargetItem item = Make(name, issue);
        item.baseClip = base == '\0' ? AssetId{} : Id(base);
        CHECK(items.TryPushBack(Move(item)));
    }

    void Composition(char name, StringView clips,
                     ClipRetargetIssue issue = ClipRetargetIssue::None) noexcept {
        ClipRetargetItem item = Make(name, issue);
        item.kind = ClipRetargetKind::Composition;
        for (usize index = 0; index < clips.ByteCount(); ++index) {
            CHECK(item.clips.TryPushBack(Id(clips.Data()[index])));
        }

        CHECK(items.TryPushBack(Move(item)));
    }

    // 놓은 뒤의 차례가 names인지다.
    bool Orders(StringView names) noexcept {
        CHECK(clip_retarget::OrderPlanItems(items, items.GetAllocator()));
        return IsOrder(names);
    }

    bool IsOrder(StringView names) const noexcept {
        bool isSame = items.Size() == names.ByteCount();
        for (usize index = 0; isSame && index < items.Size(); ++index) {
            isSame = items[index].source == Id(names.Data()[index]);
        }

        return isSame;
    }

    ClipRetargetIssue IssueOf(char name) const noexcept {
        for (const ClipRetargetItem& item : items) {
            if (item.source == Id(name)) {
                return item.issue;
            }
        }

        CHECK(false);
        return ClipRetargetIssue::NotFound;
    }

    static AssetId Id(char name) noexcept {
        return AssetId{Guid{0x504c414eull, static_cast<uint64>(name)}};
    }

    Array<ClipRetargetItem> items;

private:
    ClipRetargetItem Make(char name, ClipRetargetIssue issue) noexcept {
        ClipRetargetItem item(items.GetAllocator());
        item.source = Id(name);
        item.isAdded = name >= 'a';
        item.issue = issue;
        return item;
    }
};

} // namespace plan_order_tests_file

// 기준 클립이 앞에, 컴포지션이 맨 뒤에 온다. 나머지는 고른 차례다.
TEST(PlanOrder_PutsWhatIsUsedFirst) {
    using namespace plan_order_tests_file;
    SystemAllocator allocator;
    OrderScene scene(allocator);
    scene.Composition('X', "Ab");
    scene.Clip('A', 'b');
    scene.Clip('B');
    scene.Composition('Y', "");
    scene.Clip('b', 'c');
    scene.Clip('C', 'C');
    scene.Clip('c');
    CHECK(scene.Orders("BCcbAXY"));
    for (const ClipRetargetItem& item : scene.items) {
        CHECK(item.issue == ClipRetargetIssue::None);
    }

    OrderScene empty(allocator);
    CHECK(empty.Orders(""));
}

// 만들 수 없는 것을 쓰는 줄은 끝까지 따라 올라가 막힌다. 까닭이 있는 줄은 남는다.
TEST(PlanOrder_PassesTheFailureOn) {
    using namespace plan_order_tests_file;
    SystemAllocator allocator;
    OrderScene scene(allocator);
    scene.Composition('X', "Ad");
    scene.Composition('Y', "d");
    scene.Clip('A', 'b');
    scene.Clip('b', 'c');
    scene.Clip('c', '\0', ClipRetargetIssue::OtherSkeleton);
    scene.Clip('d');
    CHECK(scene.Orders("cdbAXY"));
    CHECK(scene.IssueOf('c') == ClipRetargetIssue::OtherSkeleton);
    for (const char name : {'b', 'A', 'X'}) {
        CHECK(scene.IssueOf(name) == ClipRetargetIssue::DependencyFailed);
    }

    CHECK(scene.IssueOf('d') == ClipRetargetIssue::None);
    CHECK(scene.IssueOf('Y') == ClipRetargetIssue::None);
}

// 서로를 기준으로 삼는 클립과, 그것을 기준으로 삼는 클립이다.
TEST(PlanOrder_FindsTheCycles) {
    using namespace plan_order_tests_file;
    SystemAllocator allocator;
    OrderScene scene(allocator);
    scene.Clip('A', 'b');
    scene.Clip('b', 'c');
    scene.Clip('c', 'b');
    scene.Clip('D');
    scene.Composition('X', "D");
    scene.Composition('Y', "A");
    CHECK(scene.Orders("AbcDXY"));
    CHECK(scene.IssueOf('A') == ClipRetargetIssue::DependencyFailed);
    CHECK(scene.IssueOf('b') == ClipRetargetIssue::BaseClipCycle);
    CHECK(scene.IssueOf('c') == ClipRetargetIssue::BaseClipCycle);
    CHECK(scene.IssueOf('D') == ClipRetargetIssue::None);
    CHECK(scene.IssueOf('X') == ClipRetargetIssue::None);
    CHECK(scene.IssueOf('Y') == ClipRetargetIssue::DependencyFailed);
}

// 만들지 않는 줄만 쓰던 것은 뺀다. 막은 까닭이 있는 줄과 다른 줄도 쓰는 것은 남긴다.
TEST(PlanOrder_DropsWhatNothingNeeds) {
    using namespace plan_order_tests_file;
    SystemAllocator allocator;
    OrderScene scene(allocator);
    // X는 자리가 막혔고, Y는 b가 막았다.
    scene.Composition('X', "ac", ClipRetargetIssue::AlreadyExists);
    scene.Composition('Y', "bcd");
    scene.Composition('Z', "d");
    scene.Clip('a', 'e');
    scene.Clip('b', '\0', ClipRetargetIssue::TargetSkeleton);
    scene.Clip('c');
    scene.Clip('d', 'f');
    scene.Clip('e');
    scene.Clip('f');
    CHECK(scene.Orders("bfdXYZ"));
    CHECK(scene.IssueOf('Y') == ClipRetargetIssue::DependencyFailed);
    CHECK(scene.IssueOf('X') == ClipRetargetIssue::AlreadyExists);
}

// 메모리가 모자라면 차례가 그대로다.
TEST(PlanOrder_KeepsTheOrderWithoutMemory) {
    using namespace plan_order_tests_file;
    SystemAllocator allocator;
    bool isDone = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !isDone; ++attempt) {
        NFailAllocator failing(allocator);
        OrderScene scene(failing);
        scene.Composition('X', "Ab");
        scene.Clip('A', 'b');
        scene.Clip('b');
        failing.FailOnAttempt(attempt);
        const auto ordered = clip_retarget::OrderPlanItems(scene.items, failing);
        isDone = ordered.IsOk();
        failing.DisableFailure();
        CHECK(ordered || ordered.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.IsOrder(isDone ? "bAX" : "XAb"));
        failures += isDone ? 0 : 1;
    }

    CHECK(failures != 0);
}

} // namespace rocks::test
