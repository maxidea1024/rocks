#include "../Private/Placement/PlacementRecent.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>

// 최근 배치 목록 시험이다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 15 PA2b): 앞에
// 넣기, 겹치는 이름은 앞으로 옮김(ASCII 대소문자 무시), 상한 20에서 끝 버림, 빈 이름 거부, Assign의
// 빈 이름·겹침 빼기와 상한 자르기.
namespace placement_recent_tests_file {

using namespace rocks;
using editor::PlacementRecent;
using editor::PlacementRecentMax;

namespace {

// 목록의 이름을 순서대로 비교한다.
bool RecentEquals(const PlacementRecent& recent, Span<const StringView> expected) noexcept {
    SystemAllocator allocator;
    Array<StringView> names(allocator);
    if (!recent.Names(names) || names.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (names[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PlacementRecent_PushMovesDuplicateToFront) {
    SystemAllocator allocator;
    PlacementRecent recent(allocator);
    REQUIRE(recent.Push("PointLight"));
    REQUIRE(recent.Push("Actor"));
    REQUIRE(recent.Push("SpotLight"));
    const StringView pushed[] = {"SpotLight", "Actor", "PointLight"};
    CHECK(RecentEquals(recent, pushed));

    // 이미 있는 이름(대소문자만 다름)은 하나로 앞에 온다(새 철자로 — UE AddToRecentlyPlaced).
    REQUIRE(recent.Push("pointlight"));
    const StringView moved[] = {"pointlight", "SpotLight", "Actor"};
    CHECK(RecentEquals(recent, moved));
    CHECK(recent.Count() == 3);

    // 빈 이름은 거부하고 목록은 그대로다.
    auto empty = recent.Push("");
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    CHECK(RecentEquals(recent, moved));
}

TEST(PlacementRecent_PushDropsOldestPastCap) {
    SystemAllocator allocator;
    PlacementRecent recent(allocator);
    for (usize index = 0; index <= PlacementRecentMax; ++index) {
        StringBuilder<> name(allocator);
        REQUIRE(name.TryAppendFormat("Type{}", index));
        REQUIRE(recent.Push(name.View()));
    }

    CHECK(recent.Count() == PlacementRecentMax);
    Array<StringView> names(allocator);
    REQUIRE(recent.Names(names));
    CHECK(names[0] == "Type20");
    // 처음 넣은 Type0이 빠지고 Type1이 끝이다.
    CHECK(names[PlacementRecentMax - 1] == "Type1");
}

TEST(PlacementRecent_AssignSkipsEmptyAndDuplicates) {
    SystemAllocator allocator;
    PlacementRecent recent(allocator);
    REQUIRE(recent.Push("Old"));
    const StringView loaded[] = {"PointLight", "", "Actor", "POINTLIGHT", "SpotLight"};
    REQUIRE(recent.Assign(loaded));
    const StringView kept[] = {"PointLight", "Actor", "SpotLight"};
    CHECK(RecentEquals(recent, kept));

    // 상한을 넘는 설정 값은 뒤를 버린다.
    Array<String> many(allocator);
    Array<StringView> views(allocator);
    for (usize index = 0; index < PlacementRecentMax + 5; ++index) {
        StringBuilder<> name(allocator);
        REQUIRE(name.TryAppendFormat("Many{}", index));
        String copy(allocator);
        REQUIRE(copy.TryAssign(name.View()));
        REQUIRE(many.TryPushBack(Move(copy)));
    }

    for (const String& name : many) {
        REQUIRE(views.TryPushBack(name.View()));
    }

    REQUIRE(recent.Assign(views.View()));
    CHECK(recent.Count() == PlacementRecentMax);
    Array<StringView> names(allocator);
    REQUIRE(recent.Names(names));
    CHECK(names[0] == "Many0");
    CHECK(names[PlacementRecentMax - 1] == "Many19");
}

} // namespace placement_recent_tests_file
